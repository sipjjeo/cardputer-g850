#!/usr/bin/env python3
"""Generic virtual-keyboard event sender (run as root via sudo on the device).

Usage: uinput_seq.py "tap:1" "sleep:0.5" "hold:1:0.9" "down:29" "up:29"
Creates a uinput EV_KEY device, sends the scripted events, then destroys it.
"""
import fcntl, os, struct, sys, time, glob

UI_SET_EVBIT, UI_SET_KEYBIT, UI_DEV_CREATE, UI_DEV_DESTROY = 0x40045564, 0x40045565, 0x5501, 0x5502
KEYS = [1, 21, 28, 29, 30, 31, 32, 42, 59, 103, 104, 105, 106, 108, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 22, 23, 24, 25, 26, 27, 33, 34, 35, 36, 37, 38, 39, 40, 41, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 107, 109, 110, 111, 113, 114, 115, 116, 117, 118, 119, 119]


def create():
    fd = os.open('/dev/uinput', os.O_WRONLY | os.O_NONBLOCK)
    fcntl.ioctl(fd, UI_SET_EVBIT, 1)
    for k in set(KEYS):
        fcntl.ioctl(fd, UI_SET_KEYBIT, k)
    name = b'g850seq kbd'
    dev = name.ljust(80, b'\0') + struct.pack('<HHHH', 0x03, 0x1234, 0x5678, 0) + struct.pack('<I', 0) + b'\0' * 1024
    assert len(dev) == 1116
    os.write(fd, dev)
    fcntl.ioctl(fd, UI_DEV_CREATE)
    time.sleep(0.4)
    return fd


def ev(fd, typ, code, val):
    os.write(fd, struct.pack('<qqHHi', 0, 0, typ, code, val))
    if typ != 0:
        os.write(fd, struct.pack('<qqHHi', 0, 0, 0, 0, 0))


def main():
    fd = create()
    try:
        for tok in sys.argv[1:]:
            p = tok.split(':')
            if p[0] == 'sleep':
                time.sleep(float(p[1]))
            elif p[0] == 'tap':
                code = int(p[1]); hold = float(p[2]) if len(p) > 2 else 0.06
                ev(fd, 1, code, 1); time.sleep(hold); ev(fd, 1, code, 0); time.sleep(0.08)
            elif p[0] == 'hold':
                code = int(p[1]); dur = float(p[2])
                ev(fd, 1, code, 1); time.sleep(dur); ev(fd, 1, code, 0); time.sleep(0.08)
            elif p[0] == 'down':
                ev(fd, 1, int(p[1]), 1)
            elif p[0] == 'up':
                ev(fd, 1, int(p[1]), 0)
            elif p[0] == 'sync':
                ev(fd, 0, 0, 0)
            print('did', tok, flush=True)
    finally:
        time.sleep(0.2)
        fcntl.ioctl(fd, UI_DEV_DESTROY)
        os.close(fd)


if __name__ == '__main__':
    main()