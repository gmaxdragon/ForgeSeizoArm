"""Rev H Pico. Logic-only inspection with drivers and motor power disconnected."""
from machine import Pin, I2C
from time import sleep_ms

AXES = ('yaw', 'shoulder', 'middle', 'elbow', 'roll', 'tilt')
# M1..M4 OFF high. External requests, heartbeat, commands and directions low.
OFF = (10, 11, 12, 13)
LOW = (0, 16, 19, 2, 4, 6, 8, 14, 17, 3, 5, 7, 9, 15, 18)


class Board:
    def __init__(self):
        self.run = Pin(27, Pin.OUT, value=0)
        self.outputs = [Pin(n, Pin.OUT, value=1) for n in OFF]
        self.outputs.extend(Pin(n, Pin.OUT, value=0) for n in LOW)
        self.inputs = [Pin(n, Pin.IN) for n in (1, 22, 26, 28)]
        self.bus = I2C(0, sda=Pin(20), scl=Pin(21), freq=100000)
        self.run.value(1)  # release MCP23017 reset, no heartbeat
        sleep_ms(5)
        self.latched = False

    def stop(self):
        self.run.value(0)
        self.latched = True

    def sample(self):
        alert, seen, armed, ready = [p.value() for p in self.inputs]
        if armed:
            self.stop()
        data = dict(armed=armed, ready=ready, both_seen=seen, alert_n=alert)
        if self.latched:
            data['fault'] = 'latched, inspect and reset'
            return data
        try:
            # BANK=0 after reset. Verify both direction registers before reading.
            if self.bus.readfrom_mem(0x20, 0, 2) != b'\xff\xff':
                raise ValueError('expander direction')
            a, b = self.bus.readfrom_mem(0x20, 0x12, 2)
        except (OSError, ValueError):
            self.stop()
            data['fault'] = 'expander unavailable'
            return data
        data['home_raw'] = {k: (a >> i) & 1 for i, k in enumerate(AXES)}
        data['tag_raw'] = {k: (b >> i) & 1 for i, k in enumerate(AXES)}
        data['middle_ok_n'] = (a >> 6) & 1
        data['shoulder_ok_n'] = (b >> 6) & 1
        return data

BOARD_ID = 'MainArm-H'

def monitor():
    import json
    import time
    board = Board()
    previous = None
    count = 0
    try:
        while True:
            sample = board.sample()
            if sample != previous or count >= 20:
                print(json.dumps({'board': BOARD_ID, 'ms': time.ticks_ms(),
                                  'motion': False, 'inputs': sample}))
                previous = sample
                count = 0
            time.sleep_ms(50)
            count += 1
    finally:
        board.stop()


if __name__ == '__main__':
    monitor()
