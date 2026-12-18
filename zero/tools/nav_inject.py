import fcntl, os, struct, time, glob, sys
UI_SET_EVBIT=0x40045564; UI_SET_KEYBIT=0x40045565; UI_DEV_CREATE=0x5501
moves=[int(x) for x in sys.argv[1:]]
before=set(glob.glob('/dev/input/event*'))
fd=os.open('/dev/uinput', os.O_WRONLY|os.O_NONBLOCK)
fcntl.ioctl(fd,UI_SET_EVBIT,1)
for k in (103,105,106,108,28):
    fcntl.ioctl(fd,UI_SET_KEYBIT,k)
name=b'nav injector'
dev=name.ljust(80,b'\0')+struct.pack('<HHHH',0x03,0x1234,0x5670,0)+struct.pack('<I',0)+b'\0'*1024
os.write(fd,dev); fcntl.ioctl(fd,UI_DEV_CREATE)
time.sleep(1.2)
def ev(code,val):
    os.write(fd,struct.pack('<qqHHi',0,0,1,code,val)); os.write(fd,struct.pack('<qqHHi',0,0,0,0,0))
for m in moves:
    ev(m,1); time.sleep(0.12); ev(m,0); time.sleep(0.7)
time.sleep(0.5)
os.close(fd)
print('sent',moves)
