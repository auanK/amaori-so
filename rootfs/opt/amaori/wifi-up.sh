#!/bin/sh
IFACE="${1:-wlan0}"
CONF="/etc/wpa_supplicant/wpa_supplicant.conf"
rfkill unblock wifi >/dev/null 2>&1 || true
ip link set "$IFACE" up >/dev/null 2>&1 || true
[ -f "$CONF" ] && grep -q 'network=' "$CONF" || exit 0
pkill -f "wpa_supplicant.*$IFACE" 2>/dev/null || true
wpa_supplicant -B -i "$IFACE" -c "$CONF" -P "/run/wpa_supplicant-$IFACE.pid" >/dev/null 2>&1 || exit 0
pkill -f "dhclient.*$IFACE" 2>/dev/null || true
dhclient -nw -pf "/run/dhclient-$IFACE.pid" "$IFACE" >/dev/null 2>&1 || true
