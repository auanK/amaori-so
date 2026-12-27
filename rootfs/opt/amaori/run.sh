#!/bin/sh
cd /opt/amaori || exit 1
export LANG=C.UTF-8
export LC_ALL=C.UTF-8
export SDL_VIDEODRIVER=kmsdrm
export SDL_ASSERT=always_ignore
export SDL_GAMECONTROLLERCONFIG_FILE=/opt/amaori/gamecontrollerdb.txt
export SDL_GAMECONTROLLERCONFIG="1900bb3e4b4800000011000000010000,GO-Super Gamepad,a:b0,b:b1,x:b2,y:b3,back:b12,start:b13,dpleft:b10,dpdown:b9,dpright:b11,dpup:b8,leftshoulder:b4,lefttrigger:b6,rightshoulder:b5,righttrigger:b7,leftstick:b14,rightstick:b15,leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,
190000004b4800000011000000010000,GO-Super Gamepad,a:b0,b:b1,x:b2,y:b3,back:b12,start:b13,dpleft:b10,dpdown:b9,dpright:b11,dpup:b8,leftshoulder:b4,lefttrigger:b6,rightshoulder:b5,righttrigger:b7,leftstick:b14,rightstick:b15,leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,"

set_perf() {
    local cpu_gov="ondemand" gpu_gov="simple_ondemand" dmc_gov="dmc_ondemand"
    [ "$1" = "1" ] && cpu_gov="performance" && gpu_gov="performance" && dmc_gov="performance"
    for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
        [ -w "$g" ] && echo "$cpu_gov" > "$g" 2>/dev/null || true
    done
    [ -w /sys/class/devfreq/ff400000.gpu/governor ] && \
        echo "$gpu_gov" > /sys/class/devfreq/ff400000.gpu/governor 2>/dev/null || true
    [ -w /sys/class/devfreq/dmc/governor ] && \
        echo "$dmc_gov" > /sys/class/devfreq/dmc/governor 2>/dev/null || true
}

while true; do
    printf '\033c' > /dev/tty1 2>/dev/null || true
    ./amaori --pt-BR --swap-ab --root /data > /run/amaori.log 2>&1
    rc=$?
    echo "amaori exit code: $rc" >> /run/amaori.log
    sync
    if [ "$rc" -eq 10 ]; then
        /sbin/poweroff
        sleep 30
        exit 0
    elif [ "$rc" -eq 11 ]; then
        /sbin/reboot
        sleep 30
        exit 0
    elif [ "$rc" -eq 20 ] && [ -s /run/amaori-launch ]; then
        target="$(sed -n '1p' /run/amaori-launch)"
        arg="$(sed -n '2p' /run/amaori-launch)"
        rm -f /run/amaori-launch
        dir="$(dirname "$target")"
        t0="$(date +%s)"
        printf '\033c' > /dev/tty1 2>/dev/null || true
        if grep -q '"flip_screen"[[:space:]]*:[[:space:]]*true' /data/settings.json 2>/dev/null; then
            export AMAORI_FLIP=1
        else
            unset AMAORI_FLIP
        fi
        if [ -n "$arg" ]; then
            "$target" "$arg" > /run/amaori-game.log 2>&1
        else
            case "$dir" in
                /data/games/*)
                    grep -qE 'pcsx_rearmed|ppsspp|flycast|mupen64|ua_host64' "$target" 2>/dev/null && set_perf 1
                    ;;
            esac
            (cd "$dir" && /bin/sh "$target") > /run/amaori-game.log 2>&1
            set_perf 0
            t1="$(date +%s)"
            elapsed=$((t1 - t0))
            [ "$elapsed" -lt 0 ] && elapsed=0
            printf '%s\n%s\n' "$elapsed" "$dir" > /run/amaori-played
        fi
        sync
    elif [ "$rc" -eq 0 ]; then
        printf '\033c=== Amaori Shell ===\nDigite "exit" no teclado ou segure SELECT + START para voltar.\n\n' > /dev/tty1 2>/dev/null || true
        setsid /bin/sh -l < /dev/tty1 > /dev/tty1 2>&1 &
        sh_pid=$!
        (./amaori --wait-return >/dev/null 2>&1 && kill -HUP -"$sh_pid" "$sh_pid" 2>/dev/null && sleep 0.2 && kill -TERM -"$sh_pid" "$sh_pid" 2>/dev/null) &
        watch_pid=$!
        wait "$sh_pid" 2>/dev/null
        kill "$watch_pid" 2>/dev/null
        wait "$watch_pid" 2>/dev/null
    else
        sleep 3
        exec /sbin/getty --noclear 38400 tty1
    fi
done
