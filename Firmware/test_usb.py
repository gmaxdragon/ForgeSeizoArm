"""Offline tests for USB monitors. No board or serial port is opened."""
import runpy
import sys
import time
import unittest
from pathlib import Path
from unittest.mock import patch
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent


class Pin:
    OUT, IN = 1, 0
    pins = {}

    def __init__(self, n, mode=None, value=0):
        self.mode = mode
        self.level = value
        Pin.pins[n] = self

    def value(self, new=None):
        if new is not None:
            self.level = new
        return self.level


class Bus:
    def __init__(self, port, sda, scl, freq):
        assert (port, sda, scl, freq) == (0, Pin.pins[20], Pin.pins[21], 100000)
        self.reg = {0: bytes([255, 255]), 18: bytes([0, 0])}

    def readfrom_mem(self, addr, reg, count):
        assert addr == 32 and count == 2
        if self.reg is None:
            raise OSError()
        return self.reg[reg]


def load(name):
    Pin.pins.clear()
    with patch.dict(sys.modules, machine=SimpleNamespace(Pin=Pin, I2C=Bus)), \
         patch.object(time, 'sleep_ms', lambda ms: None, create=True):
        return runpy.run_path(str(ROOT / (name + '-USB') / 'main.py'))['Board']()


class Tests(unittest.TestCase):
    def test_reset_levels(self):
        load('MainArm')
        self.assertEqual({n for n, p in Pin.pins.items() if p.level}, {10, 11, 12, 13, 27})
        self.assertEqual({n for n, p in Pin.pins.items() if p.mode == Pin.OUT},
                         set(range(20)) - {1} | {27})

    def test_all_inputs(self):
        board = load('MainArm')
        axes = ['yaw', 'shoulder', 'middle', 'elbow', 'roll', 'tilt']
        for bit in range(6):
            board.bus.reg[18] = bytes([1 << bit, 1 << (5 - bit)])
            result = board.sample()
            for i, key in enumerate(axes):
                self.assertEqual(result['home_raw'][key], i == bit)
                self.assertEqual(result['tag_raw'][key], i == 5 - bit)

    def test_io_failure(self):
        for regs in (None, {0: bytes(2)}, {0: bytes([255,255]), 18: bytes(1)}):
            board = load('MainArm')
            board.bus.reg = regs
            self.assertIn('fault', board.sample())
            self.assertEqual(Pin.pins[27].value(), 0)
            self.assertIn('fault', board.sample())

    def test_unexpected_arm(self):
        board = load('MainArm')
        Pin.pins[26].value(1)
        self.assertIn('fault', board.sample())
        Pin.pins[26].value(0)
        self.assertIn('fault', board.sample())
        self.assertEqual(Pin.pins[27].value(), 0)

    def test_wrist(self):
        for code in range(16):
            board = load('Wrist')
            for bit, pin in enumerate((10, 0, 1, 3)):
                Pin.pins[pin].value((code >> bit) & 1)
            status = board.sample()
            self.assertEqual(status['key_pressed'], not code & 8)
            self.assertEqual(status['fault_latched'], not code & 1 or (code & 6) == 4)
            if status['fault_latched']:
                Pin.pins[10].value(1)
                Pin.pins[0].value(1)
                self.assertTrue(board.sample()['fault_latched'])
            self.assertEqual({n: p.level for n, p in Pin.pins.items() if p.mode},
                             {4: 0, 5: 0, 6: 0, 7: 0})


if __name__ == '__main__':
    unittest.main()
