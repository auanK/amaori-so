#!/usr/bin/env bash
SYSROOT="${SYSROOT:-$HOME/r36h-sysroot}"
args=()
compiling=0
while [ $# -gt 0 ]; do
    [ "$1" = "-c" ] && compiling=1
    if { [ "$1" = "-isystem" ] || [ "$1" = "-I" ]; } && [ "${2:-}" = "$SYSROOT/usr/include" ]; then
        args+=("-idirafter" "$2")
        shift 2
    elif [ "$1" = "-I$SYSROOT/usr/include" ]; then
        args+=("-idirafter" "$SYSROOT/usr/include")
        shift
    elif [ "$1" = "-Wl,-no-undefined" ] || [ "$1" = "-Wl,--no-undefined" ] || [ "$1" = "-no-undefined" ]; then
        shift
    else
        args+=("$1")
        shift
    fi
done
if [ "$compiling" -eq 1 ]; then
    args+=("-idirafter" "$SYSROOT/usr/include/aarch64-linux-gnu")
fi
exec zig c++ -target aarch64-linux-gnu.2.36 -mcpu=cortex_a35 "${args[@]}"
