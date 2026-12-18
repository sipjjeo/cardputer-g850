
import os, struct, select, time
fd = os.open('/dev/input/event3', os.O_RDONLY | os.O_NONBLOCK)
print('opened', fd)
t0 = time.time()
n = 0
while time.time() - t0 < 4:
    r,_,_ = select.select([fd], [], [], 0.5)
    if not r: continue
    try:
        data = os.read(fd, 24*64)
    except BlockingIOError:
        continue
    for off in range(0, len(data), 24):
        sec, usec, typ, code, val = struct.unpack('<qqHHi', data[off:off+24])
        print(typ, code, val, flush=True); n += 1
print('total events in 4s:', n)
os.close(fd)
