#!/bin/sh
export PATH="/sbin:/usr/sbin:/bin:/usr/bin:/usr/local/bin:$PATH"

GADGET_DIR="/sys/kernel/config/usb_gadget/g_multi"
FFS_DIR="/dev/ffs-mtp"
UDC_NAME="ff300000.usb"
FFS_KO="/lib/modules/4.4.189/kernel/drivers/usb/gadget/function/usb_f_fs.ko"
LOCK_DIR="/run/amaori-usb.lock"
PID_FILE="/run/umtprd.pid"

acquire_lock() {
    local tries=0
    while ! mkdir "$LOCK_DIR" 2>/dev/null; do
        # Clear stale lock if owner process no longer exists
        if [ -f "$LOCK_DIR/pid" ]; then
            local owner
            owner="$(cat "$LOCK_DIR/pid" 2>/dev/null)"
            if [ -n "$owner" ] && ! kill -0 "$owner" 2>/dev/null; then
                rm -rf "$LOCK_DIR" 2>/dev/null || true
                continue
            fi
        fi
        tries=$((tries + 1))
        [ "$tries" -ge 50 ] && return 1
        sleep 0.1
    done
    echo "$$" > "$LOCK_DIR/pid"
    trap 'rm -rf "$LOCK_DIR" 2>/dev/null || true' EXIT INT TERM
    return 0
}

is_peripheral_mode() {
    [ -f /proc/device-tree/usb@ff300000/dr_mode ] && \
        grep -aq "peripheral" /proc/device-tree/usb@ff300000/dr_mode
}

stop_composite() {
    [ -d "$GADGET_DIR" ] && echo "" > "$GADGET_DIR/UDC" 2>/dev/null || true
    pkill -x umtprd 2>/dev/null || true
    local w=0
    while pgrep -x umtprd >/dev/null 2>&1 && [ "$w" -lt 10 ]; do
        sleep 0.05
        w=$((w + 1))
    done
    if pgrep -x umtprd >/dev/null 2>&1; then
        pkill -9 -x umtprd 2>/dev/null || true
        sleep 0.1
    fi
    rm -f "$PID_FILE"
    if mountpoint -q "$FFS_DIR" 2>/dev/null; then
        umount "$FFS_DIR" 2>/dev/null || umount -l "$FFS_DIR" 2>/dev/null || true
    fi
    rmdir "$FFS_DIR" 2>/dev/null || true
    if [ -d "$GADGET_DIR" ]; then
        rm -f "$GADGET_DIR/os_desc/c.1" \
              "$GADGET_DIR/configs/c.1/rndis.usb0" \
              "$GADGET_DIR/configs/c.1/ffs.mtp" 2>/dev/null || true
        rmdir "$GADGET_DIR/configs/c.1/strings/0x409" \
              "$GADGET_DIR/configs/c.1" \
              "$GADGET_DIR/functions/rndis.usb0" \
              "$GADGET_DIR/functions/ffs.mtp" \
              "$GADGET_DIR/strings/0x409" \
              "$GADGET_DIR" 2>/dev/null || true
    fi
}

start_composite() {
    if ! is_peripheral_mode; then
        echo "USB is in Host mode; skipping MTP + RNDIS."
        exit 0
    fi

    # Wait briefly for UDC & configfs
    local i=0
    while [ ! -e "/sys/class/udc/$UDC_NAME" ] && [ "$i" -lt 30 ]; do
        sleep 0.1
        i=$((i + 1))
    done
    [ -e "/sys/class/udc/$UDC_NAME" ] || { echo "UDC $UDC_NAME not ready"; exit 1; }

    # Prevent dwc2 runtime autosuspend (RK3326 DTB lacks VBUS wakeup regulator)
    [ -w "/sys/devices/platform/$UDC_NAME/power/control" ] && \
        echo on > "/sys/devices/platform/$UDC_NAME/power/control" 2>/dev/null || true

    mountpoint -q /sys/kernel/config 2>/dev/null || \
        mount -t configfs none /sys/kernel/config 2>/dev/null || true

    stop_composite

    modprobe libcomposite 2>/dev/null || true
    modprobe usb_f_rndis 2>/dev/null || true
    if ! lsmod | grep -q "^usb_f_fs "; then
        modprobe usb_f_fs 2>/dev/null || insmod "$FFS_KO" 2>/dev/null || true
    fi

    mkdir -p "$GADGET_DIR"
    cd "$GADGET_DIR" || exit 1

    echo 0x1d6b > idVendor
    echo 0x0104 > idProduct
    echo 0x0100 > bcdDevice
    echo 0x0200 > bcdUSB
    echo 0xEF   > bDeviceClass
    echo 0x02   > bDeviceSubClass
    echo 0x01   > bDeviceProtocol

    mkdir -p strings/0x409
    echo "AMAORI-R36H-0001" > strings/0x409/serialnumber
    echo "Amaori OS"        > strings/0x409/manufacturer
    echo "Amaori R36H"      > strings/0x409/product

    echo 1         > os_desc/use
    echo 0xcd      > os_desc/b_vendor_code
    echo "MSFT100" > os_desc/qw_sign

    mkdir -p configs/c.1/strings/0x409
    echo "RNDIS + MTP" > configs/c.1/strings/0x409/configuration
    echo 500 > configs/c.1/MaxPower
    ln -sf configs/c.1 os_desc/c.1

    mkdir -p functions/rndis.usb0
    echo "02:C3:D9:B8:00:01" > functions/rndis.usb0/host_addr
    echo "02:C3:D9:B8:00:02" > functions/rndis.usb0/dev_addr
    echo "RNDIS"   > functions/rndis.usb0/os_desc/interface.rndis/compatible_id
    echo "5162001" > functions/rndis.usb0/os_desc/interface.rndis/sub_compatible_id
    ln -sf functions/rndis.usb0 configs/c.1/rndis.usb0

    mkdir -p functions/ffs.mtp
    ln -sf functions/ffs.mtp configs/c.1/ffs.mtp

    mkdir -p "$FFS_DIR"
    mountpoint -q "$FFS_DIR" || mount -t functionfs mtp "$FFS_DIR"

    /usr/local/bin/umtprd >/run/umtprd.log 2>&1 &
    echo "$!" > "$PID_FILE"
    i=0
    while [ ! -e "$FFS_DIR/ep1" ] && [ "$i" -lt 40 ]; do
        sleep 0.1
        i=$((i + 1))
    done
    [ -e "$FFS_DIR/ep1" ] || { echo "umtprd failed to create ep1"; exit 1; }

    echo "$UDC_NAME" > "$GADGET_DIR/UDC"
    sleep 0.4
    ip addr flush dev usb0 2>/dev/null || true
    ip addr add 10.42.0.2/24 dev usb0 2>/dev/null || true
    ip link set usb0 up 2>/dev/null || true
    ip route replace default via 10.42.0.1 dev usb0 2>/dev/null || true

    mkdir -p /etc/dropbear
    if ! pgrep -x dropbear >/dev/null 2>&1; then
        if [ -x /etc/init.d/dropbear ]; then
            /etc/init.d/dropbear start >/dev/null 2>&1 || /usr/sbin/dropbear -R >/dev/null 2>&1 || true
        elif [ -x /usr/sbin/dropbear ]; then
            /usr/sbin/dropbear -R >/dev/null 2>&1 || true
        fi
    fi
    echo "Amaori Composite MTP + RNDIS + SSH active!"
}

reset_dwc2() {
    stop_composite
    rmmod usb_f_fs usb_f_rndis u_ether libcomposite 2>/dev/null || true
    rmmod dwc2 2>/dev/null || true
    sleep 0.4
    modprobe dwc2 2>/dev/null || true
    sleep 0.5
    start_composite
}

acquire_lock || exit 0
case "${1:-start}" in
    start|restart) start_composite ;;
    stop) stop_composite ;;
    reset-dwc2) reset_dwc2 ;;
    *) exit 1 ;;
esac
