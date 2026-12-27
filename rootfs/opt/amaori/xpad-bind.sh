#!/bin/sh
# Bind an unbound USB X-Input interface to kernel 4.4's xpad driver.
dev="/sys${1:-$DEVPATH}"
[ -r "$dev/../idVendor" ] && [ -r "$dev/../idProduct" ] || exit 0
v="$(cat "$dev/../idVendor")"
p="$(cat "$dev/../idProduct")"
/sbin/modprobe xpad >/dev/null 2>&1 || true
[ -w /sys/bus/usb/drivers/xpad/new_id ] && \
    printf '%s %s ff\n' "$v" "$p" > /sys/bus/usb/drivers/xpad/new_id 2>/dev/null || true
exit 0
