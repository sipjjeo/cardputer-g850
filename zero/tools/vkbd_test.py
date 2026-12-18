#!/usr/bin/env python3
# Virtual keyboard for on-device end-to-end testing (run as root via sudo).
# Creates /dev/uinput EV_KEY device, then runs key phases gated by /tmp/vkbd_goN files.
import fcntl, os, struct, sys, time, glob

UI_SET_EVBIT = 0x40045564
UI_SET_KEYBIT = 0x40045565
UI_DEV_CREATE = 0x5501
UI_DEV_DESTROY = 0x5502

KEYS = [1, 21, 28, 29, 30, 31, 32, 42, 59, 103, 104, 105, 106, 108]

def make_uinput():
    before = set(glob.glob('/dev/input/event*'))
    fd = os.open('/dev/uinput', os.O_WRONLY | os.O_NONBLOCK)
    fcntl.ioctl(fd, UI_SET_EVBIT, 1)  # EV_KEY
    for k in KEYS:
        fcntl.ioctl(fd, UI_SET_KEYBIT, k)
    name = b'g850test kbd'
    dev = name.ljust(80, b'\0') + struct.pack('<HHHH', 0x03, 0x1234, 0x5678, 0) + struct.pack('<I', 0)
    dev += b'\0' * (64 * 4 * 4)
    assert len(dev) == 1116, len(dev)
    os.write(fd, dev)
    fcntl.ioctl(fd, UI_DEV_CREATE)
    for _ in range(50):
        time.sleep(0.05)
        now = set(glob.glob('/dev/input/event*'))
        new = now - before
        if new:
            path = sorted(new)[-1]
            with open('/tmp/vkbd_path', 'w') as f:
                f.write(path)
            return fd
    raise RuntimeError('no event node created')

def send(fd, evs):
    for typ, code, val in evs:
        os.write(fd, struct.pack('<qqHHi', 0, 0, typ, code, val))

def key(fd, code, down):
    send(fd, [(1, code, 1 if down else 0), (0, 0, 0)])

def tap(fd, code, hold=0.06):
    key(fd, code, True); time.sleep(hold); key(fd, code, False); time.sleep(0.08)

def sync_wait(fd):
    send(fd, [(0, 0, 0)])

def main():
    fd = make_uinput()
    path = open('/tmp/vkbd_path').read().strip()
    print('READY', path, flush=True)
    # wait for app start gate
    while not os.path.exists('/tmp/vkbd_go1'):
        time.sleep(0.05)
    # Phase 1: Y then ENTER after MEMORY CLEAR prompt
    tap(fd, 21)       # KEY_Y
    time.sleep(0.3)
    tap(fd, 28)       # KEY_ENTER
    time.sleep(1.2)
    open('/tmp/vkbd_done1', 'w').write('ok')
    while not os.path.exists('/tmp/vkbd_go2'):
        time.sleep(0.05)
    # Phase 2: LCtrl+ENTER -> menu ROOT, DOWN, DOWN -> DISPLAY, ENTER -> DISPLAY page
    key(fd, 29, True); time.sleep(0.05); tap(fd, 28); key(fd, 29, False); time.sleep(0.4)
    tap(fd, 108); time.sleep(0.15); tap(fd, 108); time.sleep(0.15); tap(fd, 28); time.sleep(0.5)
    open('/tmp/vkbd_done2', 'w').write('ok')
    while not os.path.exists('/tmp/vkbd_go3'):
        time.sleep(0.05)
    # Phase 3: DOWN (to LCD STRIPES), ENTER -> stripes off
    tap(fd, 108); time.sleep(0.15); tap(fd, 28); time.sleep(0.5)
    open('/tmp/vkbd_done3', 'w').write('ok')
    while not os.path.exists('/tmp/vkbd_go4'):
        time.sleep(0.05)
    # Phase 4: hold ESC 0.9s -> exit
    key(fd, 1, True); time.sleep(0.9); key(fd, 1, False); time.sleep(0.5)
    open('/tmp/vkbd_done4', 'w').write('ok')
    time.sleep(0.5)
    fcntl.ioctl(fd, UI_DEV_DESTROY)
    os.close(fd)
    print('DONE', flush=True)

if __name__ == '__main__':
    main()