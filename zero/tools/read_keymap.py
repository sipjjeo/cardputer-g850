
import os, struct
base='/sys/bus/i2c/devices/1-0034/of_node/'
def prop(name):
    return open(base+name,'rb').read()
for n in ['keypad,num-rows','keypad,num-columns','fn-button-code','shift-button-code','sym-button-code','capslock-led-mode','fn-led-mode','tables-sel-led-mode','compatible','name']:
    try:
        d=prop(n); print(n, '=>', d.hex(), struct.unpack('>%dI'%(len(d)//4), d) if len(d)%4==0 else d)
    except Exception as ex: print(n, ex)
for n in ['linux,keymap','linux,keymap1','linux,keymap2']:
    d=prop(n); vals=struct.unpack('>%dI'%(len(d)//4), d)
    print('==',n, len(vals))
    for v in vals:
        r=(v>>24)&0xff; col=(v>>16)&0xff; kc=v&0xffff
        print('  row=%d col=%d keycode=%d (0x%x)'%(r,col,kc,kc))
