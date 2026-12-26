#!/bin/sh
set -e
DTB="/boot/rk3326-rg351mp-linux.dtb"
HOST="/boot/rk3326-rg351mp-linux.host.dtb"
PERIPH="/boot/rk3326-rg351mp-linux.peripheral.dtb"

[ -s "$HOST" ] && [ -s "$PERIPH" ] || exit 1

if [ -f /proc/device-tree/usb@ff300000/dr_mode ] && \
   grep -aq "peripheral" /proc/device-tree/usb@ff300000/dr_mode; then
    /opt/amaori/usb-composite.sh stop >/dev/null 2>&1 || true
    cp "$HOST" "$DTB"
else
    cp "$PERIPH" "$DTB"
fi
sync
