# Amaori OS (`amaori-so`)

Minimal Debian 12 (`bookworm`, `aarch64`, `sysvinit`) OS layer, hardware daemon, native apps, and deployment scripts for the **R36H (RK3326 / Mali-G31 / 640x480 DSI)** running the [Amaori](https://github.com/auanK/amaori) launcher.

## Layout

- `src/` — native C++23 components:
  - `amaori-hw.cpp` — volume, brightness, headphone jack, OSD, power button (suspend-to-RAM / screen-off / poweroff), low-battery shutdown, and USB composite watchdog.
  - `amaori-retro.cpp` — lightweight SDL2 KMSDRM 60 Hz VSync libretro runner (SNES, GBA/GBC/GB, NES, Mega Drive/SMS/GG, PS1).
  - `amaori-music.cpp` — folder-based SDL2 audio player (MP3/OGG/FLAC/WAV, album art, Lucide icons, 0% GPU screen-off mode).
- `rootfs/` — 1:1 system configuration overlay (`/boot/boot.ini`, `/etc/*`, `/opt/amaori/*`).
- `apps/` — native app entries installed to `/data/apps/`.
- `toolchain/` — Zig ARM64 (`cortex_a35`, glibc 2.36) cross-compilation wrappers and CMake toolchain.
- `scripts/` — `build.sh`, `patch-dtb.py`, `make-logo.py`, `deploy-usb.sh`, `install-sd.sh`, `add-rom.sh`, `verify.sh`.

## Usage

```sh
# 1. Build native binaries (and Amaori frontend if ~/amaori exists)
./scripts/build.sh

# 2. Deploy live to R36H over USB-A<->C (RNDIS + SSH at 10.42.0.2)
./scripts/deploy-usb.sh

# Or install to a mounted microSD card (BOOT / root / AMAORI)
sudo ./scripts/install-sd.sh

# 3. Verify everything (syntax, clean cross-build, unit tests, and 1:1 parity on live R36H)
./scripts/verify.sh --live
```
