#!/bin/sh
set -e

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
HOST="${HOST:-root@10.42.0.2}"
AMAORI_DIR="${AMAORI_DIR:-$(dirname "$ROOT_DIR")/amaori}"
REQUIRE_LIVE=0
[ "${1:-}" = "--live" ] && REQUIRE_LIVE=1

PASS=0
FAIL=0

ok()   { PASS=$((PASS + 1)); printf "  [OK]   %s\n" "$1"; }
fail() { FAIL=$((FAIL + 1)); printf "  [FAIL] %s\n" "$1" >&2; }

echo "=== 1. Host syntax & static checks ==="
for shf in "$ROOT_DIR"/scripts/*.sh "$ROOT_DIR"/toolchain/*.sh \
           "$ROOT_DIR"/rootfs/opt/amaori/*.sh "$ROOT_DIR"/rootfs/etc/rc.local \
           "$ROOT_DIR"/rootfs/etc/init.d/amaori-usb "$ROOT_DIR"/rootfs/etc/profile.d/utf8.sh \
           "$ROOT_DIR"/apps/*/launch.sh; do
    if sh -n "$shf" 2>/dev/null; then
        ok "sh -n $(basename "$shf")"
    else
        fail "sh -n $shf"
    fi
done

for pyf in "$ROOT_DIR"/scripts/*.py; do
    if python3 -m py_compile "$pyf" 2>/dev/null; then
        ok "py_compile $(basename "$pyf")"
    else
        fail "py_compile $pyf"
    fi
done

if command -v udevadm >/dev/null 2>&1; then
    for rf in "$ROOT_DIR"/rootfs/etc/udev/rules.d/*.rules; do
        if udevadm verify "$rf" >/dev/null 2>&1; then
            ok "udevadm verify $(basename "$rf")"
        else
            fail "udevadm verify $rf"
        fi
    done
fi

echo "=== 2. Clean cross-build from scratch ==="
OUT_DIR="$ROOT_DIR/build/verify"
rm -rf "$OUT_DIR"
OUT_DIR="$OUT_DIR" SKIP_FRONTEND=1 "$ROOT_DIR/scripts/build.sh" >/dev/null
for bin in amaori-hw amaori-retro amaori-music; do
    if file "$OUT_DIR/$bin" | grep -q "ARM aarch64"; then
        ok "ELF aarch64: $bin ($(du -h "$OUT_DIR/$bin" | awk '{print $1}'))"
    else
        fail "ELF aarch64: $bin"
    fi
done

LOGO_SZ="$(stat -c %s "$OUT_DIR/logo.bmp" 2>/dev/null || echo 0)"
if [ "$LOGO_SZ" -eq 921654 ] && head -c 2 "$OUT_DIR/logo.bmp" | grep -q "^BM$"; then
    ok "make-logo.py: 640x480 24-bit BMP ($LOGO_SZ bytes)"
else
    fail "make-logo.py invalid BMP (size=$LOGO_SZ)"
fi

if [ -f "$AMAORI_DIR/tests/desktop.cpp" ]; then
    echo "=== 3. Frontend unit tests ==="
    if c++ -std=c++23 -Wall -Wextra -I"$AMAORI_DIR/include" \
           -idirafter "${SYSROOT:-$HOME/r36h-sysroot}/usr/include" \
           "$AMAORI_DIR/src/desktop.cpp" "$AMAORI_DIR/src/library.cpp" \
           "$AMAORI_DIR/src/theme.cpp" "$AMAORI_DIR/tests/desktop.cpp" \
           -o "$OUT_DIR/amaori_tests" && \
       (cd "$AMAORI_DIR" && "$OUT_DIR/amaori_tests"); then
        ok "amaori unit tests passed"
    else
        fail "amaori unit tests failed"
    fi
fi

echo "=== 4. Live R36H verification ($HOST) ==="
if ssh -o BatchMode=yes -o ConnectTimeout=2 "$HOST" 'true' 2>/dev/null; then
    # 4a. Verify 1:1 parity between repo rootfs/ and live R36H
    for rel in \
        boot/boot.ini \
        etc/asound.conf \
        etc/fstab \
        etc/init.d/amaori-usb \
        etc/profile.d/utf8.sh \
        etc/rc.local \
        etc/sysctl.d/99-amaori.conf \
        etc/udev/rules.d/99-xinput-gamepads.rules \
        etc/umtprd/umtprd.conf \
        opt/amaori/gamecontrollerdb.txt \
        opt/amaori/run.sh \
        opt/amaori/usb-composite.sh \
        opt/amaori/usb-switch.sh \
        opt/amaori/xpad-bind.sh
    do
        if ssh -o BatchMode=yes "$HOST" "cat /$rel" | cmp -s - "$ROOT_DIR/rootfs/$rel"; then
            ok "live parity: /$rel"
        else
            fail "live parity drift: /$rel"
        fi
    done

    # 4b. Test patch-dtb.py against real R36H stock DTB
    if ssh -o BatchMode=yes "$HOST" 'test -f /boot/rk3326-rg351mp-linux.dtb.78hz.bak' 2>/dev/null; then
        scp -q -o BatchMode=yes "$HOST:/boot/rk3326-rg351mp-linux.dtb.78hz.bak" "$OUT_DIR/stock.dtb"
        python3 "$ROOT_DIR/scripts/patch-dtb.py" "$OUT_DIR/stock.dtb" "$OUT_DIR/host.dtb" "$OUT_DIR/periph.dtb"
        if python3 -c "
import importlib.util, struct, sys
spec = importlib.util.spec_from_file_location('p', '$ROOT_DIR/scripts/patch-dtb.py')
m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
for mode, path in [('host', '$OUT_DIR/host.dtb'), ('peripheral', '$OUT_DIR/periph.dtb')]:
    r, _ = m.parse_fdt(open(path, 'rb').read())
    assert m.find_node(r, '/usb@ff300000').props['dr_mode'] == mode.encode() + b'\x00'
    def has_445(n):
        if n.name == '60Hz' and n.props.get('clock-frequency') == struct.pack('>I', 44500000): return True
        return any(has_445(c) for c in n.children)
    assert has_445(r)
    cpu_names = {c.name for c in m.find_node(r, '/cpu0-opp-table').children}
    gpu_names = {c.name for c in m.find_node(r, '/gpu-opp-table').children}
    assert {'opp-408000000', 'opp-600000000', 'opp-816000000'}.issubset(cpu_names)
    assert {'opp-200000000', 'opp-300000000'}.issubset(gpu_names)
" 2>/dev/null; then
            ok "patch-dtb.py: 60Hz (44.5MHz), low-power OPP (408MHz/200MHz), host/peripheral verified"
        else
            fail "patch-dtb.py verification failed"
        fi
    fi

    # 4c. Live hardware, services, libs, and smoke tests
    if ssh -o BatchMode=yes "$HOST" '
set -e
grep -qx "640x480p60" /sys/class/drm/card0-DSI-1/modes
ldconfig -p | grep -q "/usr/lib/mali/libEGL.so.1"
grep -q "\[noop\]" /sys/block/mmcblk0/queue/scheduler
[ "$(cat /sys/block/mmcblk0/queue/read_ahead_kb)" = "512" ]
[ "$(sysctl -n vm.page-cluster)" = "0" ]
grep -q "/dev/zram0" /proc/swaps
[ "$(cat /sys/devices/platform/ff300000.usb/power/control)" = "on" ]
findfs LABEL=root >/dev/null && findfs LABEL=BOOT >/dev/null && findfs LABEL=AMAORI >/dev/null
pgrep -x amaori >/dev/null
pgrep -x amaori-hw >/dev/null
pgrep -x umtprd >/dev/null
pgrep -x dropbear >/dev/null
grep -q "ff300000.usb" /sys/kernel/config/usb_gadget/g_multi/UDC
for f in /opt/amaori/amaori /opt/amaori/amaori-hw /opt/amaori/engines/*; do
    ! ldd "$f" 2>/dev/null | grep -q "not found"
done
for c in snes9x2010_libretro.so mgba_libretro.so fceumm_libretro.so genesis_plus_gx_libretro.so pcsx_rearmed_libretro.so; do
    test -x "/opt/amaori/engines/$c"
done
'; then
        ok "live R36H health: 60Hz, Mali, noop/512KB, ZRAM, USB, daemons, libs & 5 cores"
    else
        fail "live R36H health check failed"
    fi
else
    if [ "$REQUIRE_LIVE" -eq 1 ]; then
        fail "R36H unreachable at $HOST"
    else
        printf "  [SKIP] R36H offline at %s (pass --live to require it)\n" "$HOST"
    fi
fi

rm -rf "$OUT_DIR"
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
