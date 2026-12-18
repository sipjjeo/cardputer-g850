#!/usr/bin/env python3
"""On-device keymap verification for g850zero (Cardputer Zero TCA8418 keycode emulation).

Stops APPLaunch, starts a virtual keyboard that emits exactly the keycodes the real
TCA8418 driver produces (KEY_CD + symbol placeholder codes for the SYM layer, Fn keys),
runs the installed g850zero against it, captures /dev/fb0 after each phase.

Credentials come from environment variables (no hardcoded host/IP/password):
  CZ_HOST  device IP / hostname (required)
  CZ_USER  SSH user (default: daxiong)
  CZ_PASS  SSH / sudo password (required)
"""
import os, sys, time
import paramiko

HOST = os.environ.get("CZ_HOST")
USER = os.environ.get("CZ_USER", "daxiong")
PASS = os.environ.get("CZ_PASS")
if not HOST or not PASS:
    sys.exit("Set CZ_HOST and CZ_PASS (and CZ_USER if needed) before running km_live_test.py")

HERE = os.path.dirname(os.path.abspath(__file__))
ZERO = os.path.dirname(HERE)
OUT = os.path.join(ZERO, "docs", "screenshots", "device")

sys.path.insert(0, HERE)
from raw2png import convert


def connect():
    c = paramiko.SSHClient()
    c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
    c.connect(HOST, username=USER, password=PASS, timeout=8, look_for_keys=False, allow_agent=False)
    return c


def sudo(sh_cmd):
    return "echo %s | sudo -S -p '' sh -c %s" % (PASS, __import__("shlex").quote(sh_cmd))


def run(c, cmd, t=60, quiet=False):
    stdin, o, e = c.exec_command(cmd, timeout=t)
    out = o.read().decode(errors="replace")
    err = e.read().decode(errors="replace")
    if not quiet:
        print("$", cmd[:120])
        if out.strip():
            print(out.strip()[:1200])
        if err.strip():
            print("ERR:", err.strip()[:400])
    return out + err


def wait_file(c, path, secs=20):
    for _ in range(int(secs / 0.1)):
        if "YES" in run(c, "test -f %s && echo YES || echo NO" % path, quiet=True):
            return True
        time.sleep(0.1)
    return False


def grab(c, sftp, tag):
    run(c, "dd if=/dev/fb0 bs=640 count=170 of=/tmp/km_fb_%s.raw 2>/dev/null" % tag, quiet=True)
    raw = os.path.join(OUT, "km_%s.raw" % tag)
    png = os.path.join(OUT, "km_%s.png" % tag)
    sftp.get("/tmp/km_fb_%s.raw" % tag, raw)
    convert(raw, png)
    os.remove(raw)


def main():
    c = connect()
    sftp = c.open_sftp()
    os.makedirs(OUT, exist_ok=True)
    run(c, sudo("pkill -f \"[k]m_uinput\" 2>/dev/null; pkill -x g850zero 2>/dev/null; rm -f /tmp/km_* /tmp/km_g850*; true"))
    sftp.put(os.path.join(HERE, "km_uinput.py"), "/tmp/km_uinput.py")
    run(c, "XDG_RUNTIME_DIR=/run/user/1000 systemctl --user stop APPLaunch; sleep 1; pgrep -x g850zero && pkill -x g850zero; echo stopped")
    run(c, sudo("nohup python3 /tmp/km_uinput.py > /tmp/km_uinput.log 2>&1 < /dev/null &"); )
    time.sleep(1.5)
    run(c, "cat /tmp/km_uinput.log; cat /tmp/km_path")
    path = run(c, "cat /tmp/km_path", quiet=True).strip()
    print("vkeyboard:", path)
    run(c, "nohup /usr/share/APPLaunch/bin/run-g850zero --evdev %s > /tmp/km_g850.log 2>&1 < /dev/null & echo $! > /tmp/km_g850.pid; sleep 2.5; cat /tmp/km_g850.log | head -20; pgrep -x g850zero" % path)
    phases = [(1, "boot"), (2, "print_symbols1"), (3, "print_symbols2"), (4, "fn_m_speed_plus"), (5, "fn_l_speed_minus"),
              (6, "keymap_base"), (7, "keymap_sym"), (8, "keymap_fn"), (9, "keymap_alt"), (10, "keymap_ctrl"),
              (11, "menu_root"), (12, "menu_closed"), (13, "after_exit")]
    for n, tag in phases:
        run(c, "touch /tmp/km_go%d" % n, quiet=True)
        ok = wait_file(c, "/tmp/km_done%d" % n, 25)
        print("phase", n, tag, "done=", ok)
        time.sleep(0.5)
        if n == 13:
            for _ in range(40):
                if "EXITED" in run(c, "pgrep -x g850zero >/dev/null && echo RUNNING || echo EXITED", quiet=True):
                    break
                time.sleep(0.2)
        grab(c, sftp, "%d_%s" % (n, tag))
    run(c, "cat /tmp/km_g850.log | tail -8; echo ---; cat /tmp/km_uinput.log; echo ---; cat ~/.config/g850zero/g850zero.conf")
    # cleanup + restore APPLaunch
    run(c, sudo("pkill -f \"[k]m_uinput\" 2>/dev/null; rm -f /tmp/km_*; true"))
    run(c, "XDG_RUNTIME_DIR=/run/user/1000 systemctl --user start APPLaunch; sleep 1; XDG_RUNTIME_DIR=/run/user/1000 systemctl --user is-active APPLaunch; pgrep -x g850zero || echo no-g850zero")
    sftp.close()
    c.close()


if __name__ == "__main__":
    main()
