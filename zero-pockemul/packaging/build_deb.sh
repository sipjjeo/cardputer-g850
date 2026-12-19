#!/bin/sh
# Build the arm64 .deb for Cardputer Zero APPLaunch (run on Linux with dpkg-deb).
# Usage: ./packaging/build_deb.sh [path/to/aarch64/pockemul-zero]
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ZERO=$(CDPATH= cd -- "$HERE/.." && pwd)
BIN="${1:-$ZERO/build/arm64/pockemul-zero}"
PKG=pockemul-zero
VER=0.8.0
ARCH=arm64
ROOT="$ZERO/build/debroot"

[ -f "$BIN" ] || { echo "binary not found: $BIN" >&2; exit 1; }
[ -f "$ZERO/assets/pockemul-zero.png" ] || { echo "icon missing: run tools/make_icon.py" >&2; exit 1; }
# make sure we are not packaging a host binary by accident
if command -v file >/dev/null 2>&1; then
    file "$BIN" | grep -q "ARM aarch64" || { echo "not an aarch64 ELF: $BIN" >&2; file "$BIN" >&2; exit 1; }
fi

rm -rf "$ROOT"
mkdir -p "$ROOT/DEBIAN" \
         "$ROOT/usr/share/APPLaunch/applications" \
         "$ROOT/usr/share/APPLaunch/bin" \
         "$ROOT/usr/share/APPLaunch/share/images" \
         "$ROOT/usr/share/APPLaunch/share/pockemul-zero/ROM"

install -m 755 "$BIN"                        "$ROOT/usr/share/APPLaunch/bin/pockemul-zero"
install -m 755 "$HERE/run-pockemul-zero"     "$ROOT/usr/share/APPLaunch/bin/run-pockemul-zero"
install -m 644 "$HERE/pockemul-zero.desktop" "$ROOT/usr/share/APPLaunch/applications/pockemul-zero.desktop"
install -m 644 "$ZERO/assets/pockemul-zero.png"   "$ROOT/usr/share/APPLaunch/share/images/pockemul-zero.png"
printf 'Place ROM images here (ROMs are NOT included in this package for copyright reasons).\n\n  PC-G850V : PC-G850V.ROM  (360448 bytes, 22 banks)\n  PC-1500  : SYS1500.ROM   (16384 bytes)\n  X-07     : X-07.ROM or rom_xo7.bin  (20480 or 20481 bytes)\n  PC-1600  : PC-1600.ROM  (16384 bytes = romI-0) + the other 5 chips next to it:\n             romII-0.bin, rom3b.bin, romIII-3.bin, romIV-6.bin, rom1500.bin (16384 B each)\n  PC-E500  : PC-E500.ROM  (262144 bytes = PockEmul s3.rom or s3-8.3-E500S.rom)\n  PC-1211  : char-1211.rom  (15340 bytes character ROM, no CPU ROM)\n  PB-1000  : rom0.bin (6144 B) + rom1.bin (32768 B) + chr.bin (2048 B)  [PREVIEW, WIP]\n\nThe app scans ~/.local/share/pockemul-zero/, /media/* (SD card) and this ROM folder.\n' \
    > "$ROOT/usr/share/APPLaunch/share/pockemul-zero/ROM/README.txt"
chmod 644 "$ROOT/usr/share/APPLaunch/share/pockemul-zero/ROM/README.txt"

cat > "$ROOT/DEBIAN/control" <<EOF
Package: $PKG
Version: $VER
Architecture: $ARCH
Maintainer: sipjjeo <sipjjeo@users.noreply.github.com>
Section: APPLaunch
Priority: optional
Installed-Size: $(du -sk "$ROOT/usr" | cut -f1)
Description: PockEmul core port for M5Stack Cardputer Zero: SHARP PC-G850V + PC-1500 + PC-1600 + PC-E500 + PC-1211 + CANON X-07, multi-machine selector (native fbdev + evdev, 320x170)
EOF

cat > "$ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
PID=$(pgrep -f M5CardputerZero-APPLaunch 2>/dev/null | head -n1 || true)
if [ -n "$PID" ]; then
    UID_MAIN=$(stat -c %u "/proc/$PID" 2>/dev/null || true)
    if [ -n "$UID_MAIN" ] && [ -n "$(getent passwd "$UID_MAIN" 2>/dev/null || true)" ]; then
        USER_MAIN=$(getent passwd "$UID_MAIN" | cut -d: -f1)
        runuser -u "$USER_MAIN" -- env XDG_RUNTIME_DIR="/run/user/$UID_MAIN" \
            systemctl --user restart APPLaunch.service >/dev/null 2>&1 || true
        # also try the system unit if APPLaunch runs under systemd system scope
        systemctl restart APPLaunch.service >/dev/null 2>&1 || true
    fi
fi
exit 0
EOF
chmod 755 "$ROOT/DEBIAN/postinst"

OUT="$ZERO/build/${PKG}_${VER}_${ARCH}.deb"
mkdir -p "$ZERO/build"
dpkg-deb --root-owner-group -Zxz -b "$ROOT" "$OUT"
echo "Package: $OUT"
dpkg-deb -I "$OUT" | sed -n '1,20p'
echo "--- contents ---"
dpkg-deb -c "$OUT"