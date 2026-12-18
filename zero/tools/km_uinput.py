#!/usr/bin/env python3
# Device-side virtual keyboard that reproduces the keycodes emitted by the real
# Cardputer Zero TCA8418 driver (incl. its SYM=KEY_CD / FN=KEY_DVD layer keys and
# the symbol placeholder keycodes from DT linux,keymap1). Run as root via sudo.
import fcntl, os, struct, time, glob

UI_SET_EVBIT = 0x40045564
UI_SET_KEYBIT = 0x40045565
UI_DEV_CREATE = 0x5501
UI_DEV_DESTROY = 0x5502

KEYS = [1, 14, 15, 19, 20, 21, 23, 25, 26, 27, 28, 29, 30, 31, 32, 34, 39, 40, 41, 42, 43, 49,
        51, 52, 53, 55, 57, 59, 69, 70, 73, 74, 75, 76, 77, 79, 80, 81, 82, 83, 85, 86, 89, 90,
        91, 92, 93, 94, 103, 104, 106, 108, 109, 383, 389]


def make():
    before = set(glob.glob('/dev/input/event*'))
    fd = os.open('/dev/uinput', os.O_WRONLY | os.O_NONBLOCK)
    fcntl.ioctl(fd, UI_SET_EVBIT, 1)
    for k in KEYS:
        fcntl.ioctl(fd, UI_SET_KEYBIT, k)
    name = b'g850keymap kbd'
    dev = name.ljust(80, b'\0') + struct.pack('<HHHH', 0x03, 0x1234, 0x5679, 0) + struct.pack('<I', 0) + b'\0' * 1024
    assert len(dev) == 1116
    os.write(fd, dev)
    fcntl.ioctl(fd, UI_DEV_CREATE)
    for _ in range(50):
        time.sleep(0.05)
        new = set(glob.glob('/dev/input/event*')) - before
        if new:
            open('/tmp/km_path', 'w').write(sorted(new)[-1])
            return fd
    raise RuntimeError('no event node')


def ev(fd, code, val):
    os.write(fd, struct.pack('<qqHHi', 0, 0, 1, code, val))
    os.write(fd, struct.pack('<qqHHi', 0, 0, 0, 0, 0))


def down(fd, code):
    ev(fd, code, 1); time.sleep(0.04)


def up(fd, code):
    ev(fd, code, 0); time.sleep(0.06)


def tap(fd, code):
    down(fd, code); up(fd, code)


def sym(fd, code):
    down(fd, 383); time.sleep(0.03); tap(fd, code); up(fd, 383); time.sleep(0.05)


def fn(fd, code):
    down(fd, 389); time.sleep(0.03); tap(fd, code); up(fd, 389); time.sleep(0.05)


def gate(n):
    for _ in range(1200):
        if os.path.exists('/tmp/km_go%d' % n):
            return
        time.sleep(0.05)
    raise RuntimeError('gate timeout %d' % n)


def done(n):
    open('/tmp/km_done%d' % n, 'w').write('ok')


def main():
    fd = make()
    print('READY', open('/tmp/km_path').read(), flush=True)
    # 1: boot (Y, ENTER)
    gate(1)
    tap(fd, 21); time.sleep(0.25); tap(fd, 28)
    time.sleep(3.0)
    done(1)
    # 2: PRINT "!@#$%^&*()" ENTER
    gate(2)
    for c in (25, 19, 23, 49, 20, 57):
        tap(fd, c)
    sym(fd, 82)  # "
    for c in (26, 27, 39, 40, 41, 43, 51, 52, 53, 94):
        sym(fd, c)
    sym(fd, 82)
    tap(fd, 28)
    time.sleep(1.5)
    done(2)
    # 3: PRINT "[]{}<>_=:;,./?|~\ ' " ENTER  (\\ = sym 86 -> yen glyph)
    gate(3)
    for c in (25, 19, 23, 49, 20, 57):
        tap(fd, c)
    sym(fd, 82)
    for c in (74, 75, 76, 77, 83, 85, 70, 73, 80, 79, 90, 91, 92, 93, 89, 55, 86, 81):
        sym(fd, c)
    sym(fd, 82)
    tap(fd, 28)
    time.sleep(1.5)
    done(3)
    # 4: FN+M (KEY_PAGEDOWN) on the BASIC screen -> speed + (HUD 3.00X)
    gate(4)
    fn(fd, 109)
    time.sleep(0.5)
    done(4)
    # 5: FN+L (KEY_PAGEUP) -> speed - (HUD 2.00X)
    gate(5)
    fn(fd, 104)
    time.sleep(0.5)
    done(5)
    # 6: CTRL+ENTER menu, DOWN x3, ENTER -> KEYMAP page
    gate(6)
    down(fd, 29); tap(fd, 28); up(fd, 29); time.sleep(0.4)
    for _ in range(3):
        tap(fd, 108); time.sleep(0.1)
    tap(fd, 28); time.sleep(0.5)
    done(6)
    # 7..10: RIGHT -> SYM / FN / ALT / CTRL tab on the KEYMAP page
    for idx in range(4):
        gate(7 + idx)
        tap(fd, 106); time.sleep(0.35)
        done(7 + idx)
    # 11: ESC tap -> KEYMAP page back to ROOT
    gate(11)
    tap(fd, 1); time.sleep(0.4)
    done(11)
    # 12: ESC tap -> close menu
    gate(12)
    tap(fd, 1); time.sleep(0.4)
    done(12)
    # 13: long ESC -> exit app
    gate(13)
    down(fd, 1); time.sleep(0.95); up(fd, 1)
    done(13)
    time.sleep(0.6)
    fcntl.ioctl(fd, UI_DEV_DESTROY)
    os.close(fd)


if __name__ == '__main__':
    main()