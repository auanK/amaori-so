#!/bin/sh
set -e

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
HOST="${1:-root@10.42.0.2}"
OUT_DIR="${OUT_DIR:-$ROOT_DIR/build}"
AMAORI_DIR="${AMAORI_DIR:-$(dirname "$ROOT_DIR")/amaori}"
PORTS_DIR="${PORTS_DIR:-$HOME/ports}"

[ -x "$OUT_DIR/amaori-hw" ] || "$ROOT_DIR/scripts/build.sh"

echo ">>> Deploying Amaori OS overlay & binaries to $HOST via USB SSH..."
scp -o BatchMode=yes \
    "$OUT_DIR/amaori-hw" \
    "$OUT_DIR/amaori-retro" \
    "$OUT_DIR/amaori-music" \
    "$ROOT_DIR/rootfs/opt/amaori/run.sh" \
    "$ROOT_DIR/rootfs/opt/amaori/gamecontrollerdb.txt" \
    "$ROOT_DIR/rootfs/opt/amaori/usb-composite.sh" \
    "$ROOT_DIR/rootfs/opt/amaori/usb-switch.sh" \
    "$ROOT_DIR/rootfs/opt/amaori/xpad-bind.sh" \
    "$ROOT_DIR/rootfs/etc/rc.local" \
    "$ROOT_DIR/rootfs/etc/asound.conf" \
    "$ROOT_DIR/rootfs/etc/fstab" \
    "$ROOT_DIR/rootfs/etc/init.d/amaori-usb" \
    "$ROOT_DIR/rootfs/etc/profile.d/utf8.sh" \
    "$ROOT_DIR/rootfs/etc/sysctl.d/99-amaori.conf" \
    "$ROOT_DIR/rootfs/etc/udev/rules.d/99-xinput-gamepads.rules" \
    "$ROOT_DIR/rootfs/etc/umtprd/umtprd.conf" \
    "$ROOT_DIR/rootfs/boot/boot.ini" \
    "$HOST:/tmp/"

[ -f "$OUT_DIR/amaori" ] && scp -o BatchMode=yes "$OUT_DIR/amaori" "$HOST:/tmp/amaori"
[ -d "$AMAORI_DIR/assets/icons/lucide" ] && \
    scp -o BatchMode=yes "$AMAORI_DIR"/assets/icons/lucide/*.svg "$HOST:/opt/amaori/assets/icons/lucide/"

for extra in \
    "$PORTS_DIR/351Files/351Files" \
    "$PORTS_DIR/build-onsyuri/onsyuri" \
    "$PORTS_DIR/snes9x2010/snes9x2010_libretro.so" \
    "$PORTS_DIR/build-mgba/mgba_libretro.so" \
    "$PORTS_DIR/libretro-fceumm/fceumm_libretro.so" \
    "$PORTS_DIR/Genesis-Plus-GX/genesis_plus_gx_libretro.so" \
    "$PORTS_DIR/pcsx_rearmed/pcsx_rearmed_libretro.so"
do
    [ -f "$extra" ] && scp -o BatchMode=yes "$extra" "$HOST:/tmp/$(basename "$extra")"
done

ssh -o BatchMode=yes "$HOST" 'mkdir -p /data/apps /data/music /data/bios /data/wallpapers /opt/amaori/engines'
scp -r -o BatchMode=yes "$ROOT_DIR"/apps/* "$HOST:/data/apps/"

ssh -o BatchMode=yes "$HOST" '
set -e
[ -f /tmp/amaori ] && install -m 755 /tmp/amaori /opt/amaori/amaori.new && mv /opt/amaori/amaori.new /opt/amaori/amaori && rm -f /tmp/amaori
install -m 755 /tmp/amaori-hw /opt/amaori/amaori-hw.new && mv /opt/amaori/amaori-hw.new /opt/amaori/amaori-hw
install -m 755 /tmp/run.sh /opt/amaori/run.sh
install -m 644 /tmp/gamecontrollerdb.txt /opt/amaori/gamecontrollerdb.txt
install -m 755 /tmp/usb-composite.sh /opt/amaori/usb-composite.sh
install -m 755 /tmp/usb-switch.sh /opt/amaori/usb-switch.sh
install -m 755 /tmp/xpad-bind.sh /opt/amaori/xpad-bind.sh
install -m 755 /tmp/rc.local /etc/rc.local
install -m 644 /tmp/asound.conf /etc/asound.conf
install -m 644 /tmp/fstab /etc/fstab
install -m 755 /tmp/amaori-usb /etc/init.d/amaori-usb
ln -snf ../init.d/amaori-usb /etc/rc0.d/K00amaori-usb
ln -snf ../init.d/amaori-usb /etc/rc6.d/K00amaori-usb
install -m 644 /tmp/utf8.sh /etc/profile.d/utf8.sh
install -m 644 /tmp/99-amaori.conf /etc/sysctl.d/99-amaori.conf
mkdir -p /etc/udev/rules.d
install -m 644 /tmp/99-xinput-gamepads.rules /etc/udev/rules.d/99-xinput-gamepads.rules
udevadm control --reload-rules >/dev/null 2>&1 || true
install -m 644 /tmp/umtprd.conf /etc/umtprd/umtprd.conf
install -m 644 /tmp/boot.ini /boot/boot.ini

for bin in amaori-retro amaori-music 351Files onsyuri snes9x2010_libretro.so mgba_libretro.so fceumm_libretro.so genesis_plus_gx_libretro.so pcsx_rearmed_libretro.so; do
    if [ -f "/tmp/$bin" ]; then
        install -m 755 "/tmp/$bin" "/opt/amaori/engines/$bin.new" && mv "/opt/amaori/engines/$bin.new" "/opt/amaori/engines/$bin"
        rm -f "/tmp/$bin"
    fi
done

rm -f /tmp/amaori-hw /tmp/run.sh /tmp/gamecontrollerdb.txt /tmp/usb-composite.sh /tmp/usb-switch.sh /tmp/xpad-bind.sh \
      /tmp/rc.local /tmp/asound.conf /tmp/fstab /tmp/amaori-usb /tmp/utf8.sh \
      /tmp/99-amaori.conf /tmp/99-xinput-gamepads.rules /tmp/umtprd.conf /tmp/boot.ini
sync
echo "Deploy concluido!"
'
