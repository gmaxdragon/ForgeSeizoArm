"""Pi bench client. No BLE activity unless an explicit device action is selected."""
import argparse
import asyncio
import hashlib
import hmac
import os
from pathlib import Path
import secrets
import struct
import time

READ = "e203df51-fd8c-4312-92f5-eecb31b4d3d9"
WRITE = "e203df52-fd8c-4312-92f5-eecb31b4d3d9"
OPS = {"stop": 0, "clear": 1, "lock": 2, "tool": 3, "alive": 4}
STATES = ("OFF", "WAIT_LOCK", "WAIT_TOOL", "RUN_LOCK", "RUN_TOOL", "FAULT")
REASONS = ("OK", "SWITCH_FAULT", "CONTACT_LOST", "LINK_LOST", "TIMING",
           "DRIVER", "AUTH", "ARM_EXPIRED", "BUTTON_RELEASED", "DISABLED")


def frame(key, status, action, us=0):
    if len(key) != 32 or not any(key):
        raise ValueError("Expected a private 32-byte key")
    if len(status) != 20 or status[19] != 1:
        raise ValueError("Invalid device response or protocol version")
    if action in ("lock", "tool") and not 1470 <= us <= 1530:
        raise ValueError("Pulse width outside the fixture test window")
    header = struct.pack("<BBH", OPS[action], 1, us)
    return header + hmac.digest(key, status + header, hashlib.sha256)[:16]


def describe(status):
    if len(status) != 20 or status[19] != 1 or status[16] >= len(STATES) or status[18] >= len(REASONS):
        raise ValueError("Unknown response. Check firmware version.")
    bits = status[17]
    return (f"{STATES[status[16]]} / {REASONS[status[18]]}   "
            f"seat={bits & 1} locked={(bits >> 1) & 1} button={(bits >> 2) & 1} "
            f"fault={(bits >> 3) & 1} fixture_enabled={(bits >> 4) & 1}")


def generate(folder):
    folder.mkdir(mode=0o700, parents=True, exist_ok=False)
    key = secrets.token_bytes(32)
    header = "#pragma once\nstatic const uint8_t BENCH_KEY[32] = {" + ",".join(map(str, key)) + "};\n"
    for name, data in (("private.bin", key), ("bench_key.h", header.encode("ascii"))):
        with os.fdopen(os.open(folder / name, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600), "wb") as f:
            f.write(data)
    print("Keep both files private. Do not include either in uploads or design files.")


async def test(args):
    from bleak import BleakClient, BleakScanner
    device = await BleakScanner.find_device_by_address(args.address, timeout=10)
    if device is None:
        raise RuntimeError("Device not found")
    key = args.key.read_bytes() if args.action != "status" else b""
    async with BleakClient(device) as client:
        async def read():
            status = bytes(await client.read_gatt_char(READ))
            describe(status)
            return status

        async def send(status, action, width=0):
            await client.write_gatt_char(WRITE, frame(key, status, action, width), response=True)

        status = await read()
        print(describe(status))
        if args.action == "status":
            return
        if args.action in ("stop", "clear"):
            await send(status, args.action)
            await asyncio.sleep(0.1)
            print(describe(await read()))
            return
        required = 1 if args.action == "lock" else 3
        if status[16] != 0 or status[17] & 0x0C or not status[17] & 16 or status[17] & required != required:
            raise RuntimeError("Not ready. Check the displayed state and fixture inputs.")
        await send(status, args.action, args.us)
        deadline = time.monotonic() + 7
        previous = None
        saw_run = False
        try:
            while time.monotonic() < deadline:
                await asyncio.sleep(0.045)
                status = await read()
                state = status[16]
                if state != previous:
                    print(describe(status), flush=True)
                    previous = state
                    if state in (1, 2):
                        print("After WAIT appears, wait a second, press and hold the local button.", flush=True)
                if state == 0:
                    if not saw_run:
                        raise RuntimeError("Request not accepted. Check the key, quiet time and contacts.")
                    print("Burst ended. Release the button. Verify actual timing with the scope.")
                    return
                if state == 5:
                    raise RuntimeError("Latched fault. Inspect the fixture before clearing.")
                saw_run |= state in (3, 4)
                await send(status, "alive")
            raise TimeoutError("No end state received. Check the fixture.")
        finally:
            if client.is_connected:
                try:
                    await asyncio.wait_for(send(await read(), "stop"), timeout=0.35)
                except Exception:
                    print("STOP was not confirmed. Remove power at the bench.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("action", choices=("init", "status", "stop", "clear", "lock", "tool"))
    p.add_argument("--address", help="BLE address from your own Pi scan")
    p.add_argument("--key", type=Path, help="Path to private.bin")
    p.add_argument("--folder", type=Path, help="New private folder for init")
    p.add_argument("--us", type=int, default=1500)
    args = p.parse_args()
    if args.action == "init":
        if args.folder is None:
            p.error("init requires --folder")
        generate(args.folder)
        return
    if not args.address or (args.action != "status" and args.key is None):
        p.error("Provide --address and, for commands, --key")
    if args.action in ("lock", "tool"):
        if input("Only a scope and dummy loads connected? Type FIXTURE to proceed: ") != "FIXTURE":
            return
    asyncio.run(test(args))


if __name__ == "__main__":
    main()
