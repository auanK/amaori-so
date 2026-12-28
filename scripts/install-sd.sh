#!/bin/sh
set -e

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${OUT_DIR:-$ROOT_DIR/build}"
AMAORI_DIR="${AMAORI_DIR:-$(dirname "$ROOT_DIR")/amaori}"
PORTS_DIR="${PORTS_DIR:-$HOME/ports}"

ROOT="${SD_ROOT:-/run/media/$USER/root}"
BOOT="${SD_BOOT:-/run/media/$USER/BOOT}"
DATA="${SD_DATA:-/run/media/$USER/AMAORI}"

if [ ! -d "$ROOT/opt/amaori" ]; then
    echo "ERRO: $ROOT/opt/amaori nao encontrado (o cartao SD esta montado?)" >&2
    exit 1
fi

[ -x "$OUT_DIR/amaori-hw" ] || "$ROOT_DIR/scripts/build.sh"

# Core binaries & scripts
[ -f "$OUT_DIR/amaori" ] && install -m 755 "$OUT_DIR/amaori" "$ROOT/opt/amaori/amaori"
install -m 755 "$OUT_DIR/amaori-hw"                     "$ROOT/opt/amaori/amaori-hw"
install -m 755 "$ROOT_DIR/rootfs/opt/amaori/run.sh"               "$ROOT/opt/amaori/run.sh"
install -m 644 "$ROOT_DIR/rootfs/opt/amaori/gamecontrollerdb.txt" "$ROOT/opt/amaori/gamecontrollerdb.txt"
install -m 755 "$ROOT_DIR/rootfs/opt/amaori/usb-composite.sh"     "$ROOT/opt/amaori/usb-composite.sh"
install -m 755 "$ROOT_DIR/rootfs/opt/amaori/usb-switch.sh"        "$ROOT/opt/amaori/usb-switch.sh"
install -m 755 "$ROOT_DIR/rootfs/opt/amaori/xpad-bind.sh"         "$ROOT/opt/amaori/xpad-bind.sh"

# Frontend icons
if [ -d "$AMAORI_DIR/assets/icons/lucide" ]; then
    mkdir -p "$ROOT/opt/amaori/assets/icons/lucide"
    install -m 644 "$AMAORI_DIR"/assets/icons/lucide/*.svg "$ROOT/opt/amaori/assets/icons/lucide/"
fi

# Engines & libretro cores
mkdir -p "$ROOT/opt/amaori/engines"
install -m 755 "$OUT_DIR/amaori-retro" "$ROOT/opt/amaori/engines/amaori-retro"
install -m 755 "$OUT_DIR/amaori-music" "$ROOT/opt/amaori/engines/amaori-music"

for extra in \
    "$PORTS_DIR/351Files/351Files" \
    "$PORTS_DIR/build-onsyuri/onsyuri" \
    "$PORTS_DIR/snes9x2010/snes9x2010_libretro.so" \
    "$PORTS_DIR/build-mgba/mgba_libretro.so" \
    "$PORTS_DIR/libretro-fceumm/fceumm_libretro.so" \
    "$PORTS_DIR/Genesis-Plus-GX/genesis_plus_gx_libretro.so" \
    "$PORTS_DIR/pcsx_rearmed/pcsx_rearmed_libretro.so"
do
    [ -f "$extra" ] && install -m 755 "$extra" "$ROOT/opt/amaori/engines/$(basename "$extra")"
done

if [ -d "$PORTS_DIR/351Files/res" ]; then
    mkdir -p "$ROOT/opt/amaori/351files/res/24" "$ROOT/opt/amaori/351files/res/32"
    install -m 644 "$PORTS_DIR/351Files/res/NotoSans-Regular.ttf"     "$ROOT/opt/amaori/351files/res/"
    install -m 644 "$PORTS_DIR/351Files/res/NotoSansMono-Regular.ttf" "$ROOT/opt/amaori/351files/res/"
    install -m 644 "$PORTS_DIR"/351Files/res/24/*.png "$ROOT/opt/amaori/351files/res/24/"
    install -m 644 "$PORTS_DIR"/351Files/res/32/*.png "$ROOT/opt/amaori/351files/res/32/"
fi

# MTP gadget kernel module & daemon (if present)
MTP="$PORTS_DIR/rk3326-darkos-mtp/rk3326-mtp-files"
if [ -d "$MTP" ]; then
    mkdir -p "$ROOT/lib/modules/4.4.189/kernel/drivers/usb/gadget/function" \
             "$ROOT/usr/local/bin" "$ROOT/etc/umtprd"
    install -m 644 "$MTP/usb_f_fs.ko" "$ROOT/lib/modules/4.4.189/kernel/drivers/usb/gadget/function/usb_f_fs.ko"
    install -m 755 "$MTP/umtprd"      "$ROOT/usr/local/bin/umtprd"
fi
mkdir -p "$ROOT/etc/umtprd"
install -m 644 "$ROOT_DIR/rootfs/etc/umtprd/umtprd.conf" "$ROOT/etc/umtprd/umtprd.conf"

# System configs
install -m 644 "$ROOT_DIR/rootfs/etc/asound.conf"          "$ROOT/etc/asound.conf"
install -m 644 "$ROOT_DIR/rootfs/etc/fstab"                "$ROOT/etc/fstab"
install -m 755 "$ROOT_DIR/rootfs/etc/rc.local"             "$ROOT/etc/rc.local"
install -m 755 "$ROOT_DIR/rootfs/etc/init.d/amaori-usb"    "$ROOT/etc/init.d/amaori-usb"
ln -snf ../init.d/amaori-usb "$ROOT/etc/rc0.d/K00amaori-usb"
ln -snf ../init.d/amaori-usb "$ROOT/etc/rc6.d/K00amaori-usb"
mkdir -p "$ROOT/etc/sysctl.d" "$ROOT/etc/default" "$ROOT/etc/profile.d" "$ROOT/etc/udev/rules.d"
install -m 644 "$ROOT_DIR/rootfs/etc/sysctl.d/99-amaori.conf"                  "$ROOT/etc/sysctl.d/99-amaori.conf"
install -m 644 "$ROOT_DIR/rootfs/etc/udev/rules.d/99-xinput-gamepads.rules"    "$ROOT/etc/udev/rules.d/99-xinput-gamepads.rules"
install -m 644 "$ROOT_DIR/rootfs/etc/profile.d/utf8.sh"                        "$ROOT/etc/profile.d/utf8.sh"
printf 'LANG=C.UTF-8\nLC_ALL=C.UTF-8\n' > "$ROOT/etc/default/locale"
echo "America/Sao_Paulo" > "$ROOT/etc/timezone"
ln -snf /usr/share/zoneinfo/America/Sao_Paulo "$ROOT/etc/localtime"

# SysVinit hygiene
sed -i -E 's|^1:2345:respawn:.*|1:2345:respawn:/opt/amaori/run.sh|' "$ROOT/etc/inittab"
sed -i -E 's/^([3-6]:23:respawn:)/#\1/' "$ROOT/etc/inittab"
rm -f "$ROOT/etc/rc2.d/S01rsync" "$ROOT/etc/rc3.d/S01rsync" "$ROOT/etc/rc4.d/S01rsync" "$ROOT/etc/rc5.d/S01rsync"
rm -f "$ROOT/etc/rcS.d/S11mountnfs.sh" "$ROOT/etc/rcS.d/S12mountnfs-bootclean.sh" \
      "$ROOT/etc/rcS.d/S13x11-common" "$ROOT/etc/rcS.d/S09brightness"

# Boot partition: clean black logo, boot.ini, and 60Hz Host + Peripheral DTBs
if [ -d "$BOOT" ]; then
    install -m 644 "$OUT_DIR/logo.bmp"               "$BOOT/logo.bmp"
    install -m 644 "$ROOT_DIR/rootfs/boot/boot.ini"  "$BOOT/boot.ini"
    rm -f "$BOOT/error.log" "$BOOT/boot.ini.bak"
    if [ -f "$BOOT/rk3326-rg351mp-linux.dtb" ]; then
        [ -f "$BOOT/rk3326-rg351mp-linux.dtb.78hz.bak" ] || \
            cp "$BOOT/rk3326-rg351mp-linux.dtb" "$BOOT/rk3326-rg351mp-linux.dtb.78hz.bak"
        python3 "$ROOT_DIR/scripts/patch-dtb.py" \
            "$BOOT/rk3326-rg351mp-linux.dtb.78hz.bak" \
            "$BOOT/rk3326-rg351mp-linux.host.dtb" \
            "$BOOT/rk3326-rg351mp-linux.peripheral.dtb"
        cp "$BOOT/rk3326-rg351mp-linux.peripheral.dtb" "$BOOT/rk3326-rg351mp-linux.dtb"
    fi
fi

# Data partition apps & directories
if [ -d "$DATA" ]; then
    mkdir -p "$DATA/novels" "$DATA/games" "$DATA/apps" "$DATA/bios" "$DATA/music" "$DATA/wallpapers"
    cp -r "$ROOT_DIR"/apps/* "$DATA/apps/"
fi

sync
umount "$BOOT" "$ROOT" "$DATA" 2>/dev/null || true
echo "OK! Cartao SD atualizado e desmontado com seguranca."
