# Seizo Rev D.1 · bench firmware

**Use an oscilloscope and dummy loads only. Disconnect the arm, both servos and all tools.** Leave a physical power disconnect within reach. Both channels are disabled in this build. No flashing, BLE link test, scope measurement or motor test has been performed.

## Confirm the board revision first

This sketch targets U5 **SN74LV123ADR**, R17 and R18 **220 kΩ**, and C8 and C9 **100 nF**. Verify the fitted parts on both channels before any fixture test. The original Rev D uses a different U5 and 1 µF capacitors. Do not mix those parts with this timing plan. C1 remains 1 µF on the ESP32 enable circuit.

Under the [TI data sheet](https://www.ti.com/lit/ds/symlink/sn74lv123a.pdf) sections 10.2.1.2 and 10.2.1.3, nominal pulse width is 220 kΩ × 100 nF = 22 ms. The estimated minimum retrigger interval is 0.30 × 22 ms = 6.6 ms. The firmware targets a 10 ms gap and stops if it observes a gap over 12.5 ms. It checks timing again before issuing a new command and never queues missed pulses. A TIMING fault requires inspection before clearing. These software guards cannot stop a pulse already in progress or guarantee real-time deadlines.

Measure both channels at the intended voltage and temperature limits. Allow margin for part tolerances, capacitor voltage derating and firmware jitter. Verify that the actual minimum retrigger interval remains below 10 ms, the shortest output pulse exceeds 12.5 ms, and the longest rail hold time is acceptable. Confirm both rails stay off throughout power-up and reset. Check the 3.3 V ramp against TI section 7.3 and discharge against section 10.2.1.1. At nominal 3.3 V and 100 nF, TI's power-down calculation gives 11 µs minimum fall time. Use actual worst-case values and reject fast collapses that violate this limit.

## Start with outputs off

1. In Arduino IDE use the Espressif ESP32 board package 3.3.12, ESP32C3 Dev Module and the built-in BLE library. Open SeizoBench/SeizoBench.ino. The default ALLOW_FIXTURE_OUTPUTS setting is false.
2. Compile first. Before trying the fixture, use a current-limited bench supply at the POWER port. The DATA port is for programming. Check the 3.3 V rail, heating and all connector polarities. If either servo supply turns on at startup, stop.
3. Run `python3 -B test_offline.py -v` from this folder for six offline checks of packet handling, operator feedback, safe defaults and nominal timing. They use only the Python standard library. For the optional Pi link, use Python 3.10+ with Bleak installed in a virtual environment. Locate Seizo-D-Bench using the Pi's Bluetooth scan. Use its address in place of ADDRESS.
4. Run python3 pi_client.py status --address ADDRESS. Press ARM and operate the test contacts separately. Status should show the local button and contact states. Both power outputs must stay off.

## Optional scope test after inspection

1. On the Pi run python3 pi_client.py init --folder ~/seizo-private. This makes a new private folder. Keep private.bin on the Pi. Securely copy only bench_key.h to the local SeizoBench sketch folder. Never publish or send either file to a fabricator. A copy of the key is in the resulting firmware binary. This is a bench arrangement with no secure key storage.
2. For a disconnected fixture only, set ALLOW_FIXTURE_OUTPUTS to true in a private sketch copy, compile and program it. Keep the local button released and let both outputs rest for at least one second.
3. Close the seat contact on J3 pins 1 and 2. Hold it in place mechanically. For the tool test also close the lock contact on pins 3 and 4. These must be dry contacts with no external voltage.
4. Run python3 pi_client.py lock --address ADDRESS --key ~/seizo-private/private.bin. Type FIXTURE, wait for WAIT_LOCK, wait one more second and hold the local ARM button until OFF. Repeat separately with tool instead of lock. Each action needs a new authenticated request and a new button press. Never use these pulse widths on a real servo. Even 1500 microseconds can cause large travel from an unknown starting position.
5. Measure both rails and both signal outputs. Check 10 ms watchdog triggers on only the selected channel, at least 40 ms of startup muting, single pulses around 1500 microseconds every 20 ms and a roughly 340 ms test window. Pulse widths are limited to 1470 through 1530 microseconds. This limits the command, not physical travel. Both rails must never be on together. The final pulse may finish and the supply can stay on until the external timer expires and the rail discharges.
6. Without motors, repeat while releasing ARM, opening a tool contact, disconnecting BLE, resetting, and interrupting power. Observe the actual turn-off delay. Verify idle after every recovery. For a latch check, use an open-drain test point to pull FAULT_N low. Never drive it high. After inspection and removal of the fault, release ARM, wait one second, then run python3 pi_client.py clear --address ADDRESS --key ~/seizo-private/private.bin. This only clears a software fault. It cannot initiate movement. A driver error requires reinitialization.

## What still needs proving

The Pi signs each command with the first 16 bytes of HMAC-SHA256 over a fresh 20-byte status packet and a 4-byte command header. Each challenge is single-use and expires in 220 ms. Status reads are public. This does not encrypt telemetry, authenticate the device to the Pi or prevent radio denial of service. A failed message, packet starvation or late loop can end a test. Remove power physically if anything is unexpected.

GPIO4 and GPIO5 send short watchdog triggers in software. GPIO6 and GPIO7 use one-shot RMT pulses without a repeating waveform. GPIO10 captures the active-low fault, GPIO3 the active-low ARM key, GPIO0 the seat contact and GPIO1 the lock contact. GPIO0 and GPIO1 intentionally fall during lock power, so the lock test can only require a seated fixture before starting. Tool power requires both contacts throughout. The mechanical fixture must retain the tool even if power disappears.

The fault interrupt latches detected failures until explicitly cleared. It cannot prevent hardware from retrying during the remaining timer interval, close a broken contact, measure servo voltage or dissipate regenerative energy. Firmware imposes 750 ms between test requests. Verify analog timing, startup glitches, actual power and overlap, overshoot and fault recovery with instruments. Nothing here qualifies the board for a loaded arm.

Arduino API references
- https://github.com/espressif/arduino-esp32/blob/3.3.12/cores/esp32/esp32-hal-rmt.h
- https://github.com/espressif/arduino-esp32/tree/3.3.12/libraries/BLE
- https://bleak.readthedocs.io/en/latest/api/client.html
