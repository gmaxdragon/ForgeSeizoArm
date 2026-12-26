"""Offline checks only. No imports of Bleak, scans, keys on disk or peripheral operations."""
import re
import unittest
from pathlib import Path
from pi_client import frame, describe


class CheckPacket(unittest.TestCase):
    key = bytes(range(32))
    status = bytes(range(16)) + bytes((0, 19, 0, 1))

    def test_fixed_vector(self):
        self.assertEqual(frame(self.key, self.status, "tool", 1500).hex(),
                         "0301dc0573fbb53346b174a7c8b521e8af5326ea")
        self.assertIn("fixture_enabled=1", describe(self.status))

    def test_challenge_and_command_bound(self):
        tag = frame(self.key, self.status, "lock", 1500)[4:]
        changes = [
            (self.key[::-1], self.status, "lock", 1500),
            (self.key, bytes([99]) + self.status[1:], "lock", 1500),
            (self.key, self.status[:16] + bytes([1]) + self.status[17:], "lock", 1500),
            (self.key, self.status, "tool", 1500),
            (self.key, self.status, "lock", 1501),
        ]
        for args in changes:
            self.assertNotEqual(tag, frame(*args)[4:])

    def test_limits(self):
        for width in (1469, 1531):
            with self.assertRaises(ValueError):
                frame(self.key, self.status, "lock", width)
        for width in (1470, 1530):
            self.assertEqual(len(frame(self.key, self.status, "tool", width)), 20)
        for key in (b"", bytes(32), self.key[:-1]):
            with self.assertRaises(ValueError):
                frame(key, self.status, "stop")
        for status in (b"", self.status[:-1], self.status[:-1] + b"\x02"):
            with self.assertRaises(ValueError):
                frame(self.key, status, "stop")

    def test_guard_faults_are_visible_to_the_operator(self):
        for code, text in ((4, "TIMING"), (5, "DRIVER"), (8, "BUTTON_RELEASED")):
            self.assertIn("FAULT / " + text, describe(bytes(16) + bytes((5, 0, code, 1))))
        self.assertIn("fixture_enabled=0", describe(bytes(16) + bytes((0, 0, 9, 1))))


class CheckFixtureDesign(unittest.TestCase):
    # Arithmetic review only. Compiling the sketch tests the C++ boundary cases.
    folder = Path(__file__).resolve().parent / "SeizoBench"

    def test_safe_default(self):
        sketch = (self.folder / "SeizoBench.ino").read_text(encoding="utf-8")
        self.assertRegex(sketch, r"constexpr bool ALLOW_FIXTURE_OUTPUTS\s*=\s*false;")

    def test_timing_budget(self):
        header = (self.folder / "Timing.h").read_text(encoding="utf-8")
        timing = {k: int(v) for k, v in re.findall(r"constexpr uint32_t (\w+) = (\d+);", header)}
        self.assertEqual(timing["TICK_US"], 10_000)
        self.assertEqual(timing["MAX_TICK_GAP_US"], 12_500)
        # SN74LV123ADR section 10.2.1.2. K=1, 220 kΩ x 100 nF gives 22000 µs.
        nominal_us = 220 * 100
        self.assertLess(0.30 * nominal_us, timing["TICK_US"])
        self.assertLess(timing["MAX_TICK_GAP_US"], nominal_us)
        self.assertGreaterEqual(timing["MUTE_US"], 40_000)
        self.assertLess(timing["MUTE_US"], timing["BURST_US"])
        self.assertEqual(timing["PWM_US"], 20_000)


if __name__ == "__main__":
    unittest.main()
