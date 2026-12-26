"""D.1 ESP32-C3 USB monitor. No PWM, tool or lock supply pulses."""
from machine import Pin


class Board:
    def __init__(self):
        self.outputs = [Pin(n, Pin.OUT, value=0) for n in (4, 5, 6, 7)]
        self.inputs = [Pin(n, Pin.IN) for n in (10, 0, 1, 3)]
        self.latched = False

    def stop(self):
        for p in self.outputs:
            p.value(0)
        self.latched = True

    def sample(self):
        fault_n, seated, locked, key_n = [p.value() for p in self.inputs]
        if not fault_n or (locked and not seated):
            self.stop()
        return dict(driver_fault=not fault_n, seated=bool(seated),
                    locked=bool(locked), key_pressed=not key_n,
                    fault_latched=self.latched)

BOARD_ID = 'Wrist-D1'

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
