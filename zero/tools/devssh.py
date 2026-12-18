#!/usr/bin/env python3
"""Run commands / transfer files on a Cardputer Zero over SSH.

Credentials come from environment variables — no host, IP or password is
hardcoded in this script:

  CZ_HOST   device IP / hostname (required)
  CZ_USER   SSH user (default: daxiong)
  CZ_PASS   SSH / sudo password (required)

Usage:
  python devssh.py run "cmd"            execute a shell command
  python devssh.py sudo "cmd"           execute with sudo (password piped on stdin)
  python devssh.py put <local> <remote>
  python devssh.py get <remote> <local>
"""
import sys, os, shlex
import paramiko

HOST = os.environ.get("CZ_HOST")
USER = os.environ.get("CZ_USER", "daxiong")
PASS = os.environ.get("CZ_PASS")

if not HOST or not PASS:
    sys.exit("Set CZ_HOST and CZ_PASS (and CZ_USER if needed) before running devssh.py")


def conn():
    c = paramiko.SSHClient()
    c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
    c.connect(HOST, username=USER, password=PASS, timeout=20, look_for_keys=False)
    return c


def run(cli, cmd, sudo=False, timeout=120, stdin_data=None, quiet=False):
    if sudo:
        cmd = "sudo -S -p '' bash -c " + shlex.quote(cmd)
        stdin_data = (PASS + "\n").encode() if stdin_data is None else stdin_data
    if not quiet:
        print(f"\n$ {cmd}")
    stdin, stdout, stderr = cli.exec_command(cmd, timeout=timeout)
    if stdin_data is not None:
        stdin.write(stdin_data)
        stdin.flush()
        stdin.channel.shutdown_write()
    out = stdout.read().decode(errors="replace")
    err = stderr.read().decode(errors="replace")
    rc = stdout.channel.recv_exit_status()
    if out and not quiet:
        print(out.rstrip())
    if err.strip() and not quiet:
        print("[stderr]", err.rstrip())
    if not quiet:
        print(f"[rc={rc}]")
    return rc, out, err


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    mode = sys.argv[1]
    cli = conn()
    try:
        if mode == "run":
            rc, out, err = run(cli, sys.argv[2], timeout=int(sys.argv[3]) if len(sys.argv) > 3 else 120)
            sys.exit(rc)
        elif mode == "sudo":
            rc, out, err = run(cli, sys.argv[2], sudo=True, timeout=int(sys.argv[3]) if len(sys.argv) > 3 else 180)
            sys.exit(rc)
        elif mode == "put":
            sftp = cli.open_sftp()
            sftp.put(sys.argv[2], sys.argv[3])
            if len(sys.argv) > 4:
                try:
                    sftp.chmod(sys.argv[3], int(sys.argv[4], 8))
                except Exception:
                    pass
            sftp.close()
            print("put ok")
        elif mode == "get":
            sftp = cli.open_sftp()
            sftp.get(sys.argv[2], sys.argv[3])
            sftp.close()
            print("get ok")
        elif mode == "putstr":
            sftp = cli.open_sftp()
            with sftp.open(sys.argv[3], "wb") as fh:
                fh.write(sys.argv[2].encode())
            sftp.close()
            print("putstr ok")
        else:
            print(__doc__)
            sys.exit(2)
    finally:
        cli.close()


if __name__ == "__main__":
    main()
