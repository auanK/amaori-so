#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace {
constexpr const char* kPowerDev   = "/dev/input/by-path/platform-ff180000.i2c-event";
constexpr const char* kJackDev    = "/dev/input/by-path/platform-rk817-sound-event";
constexpr const char* kPadDev     = "/dev/input/by-path/platform-odroidgo3-joypad-event-joystick";
constexpr const char* kVolDev     = "/dev/input/by-path/platform-odroidgo3-keys-event";
constexpr const char* kBrightPath = "/sys/class/backlight/backlight/brightness";
constexpr const char* kBrightMax  = "/sys/class/backlight/backlight/max_brightness";
constexpr const char* kBrightSave = "/var/lib/amaori-brightness";
constexpr const char* kVolSave    = "/var/lib/amaori-volume";
constexpr const char* kOsdPath    = "/run/amaori-osd";
constexpr const char* kOsdTmp     = "/run/amaori-osd.tmp";
constexpr int kAlsaMax            = 237;

int64_t now_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void run_cmd(const char* const argv[]) {
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp(argv[0], const_cast<char* const*>(argv));
        _exit(127);
    } else if (pid > 0) {
        waitpid(pid, nullptr, 0);
    }
}

void write_osd(const char* kind, int pct) {
    FILE* f = std::fopen(kOsdTmp, "w");
    if (!f)
        return;
    std::fprintf(f, "%s %d %lld\n", kind, std::clamp(pct, 0, 100),
                 static_cast<long long>(now_ms()));
    std::fclose(f);
    std::rename(kOsdTmp, kOsdPath);
}

void set_audio_path(bool headphone) {
    const char* const argv[] = {
        "/usr/bin/amixer", "-q", "-c", "0", "cset",
        "iface=MIXER,name=Playback Path",
        headphone ? "HP" : "SPK_HP",
        nullptr
    };
    run_cmd(argv);
}

int read_int(const char* path, int fallback) {
    FILE* f = std::fopen(path, "r");
    if (!f)
        return fallback;
    int val = fallback;
    if (std::fscanf(f, "%d", &val) != 1)
        val = fallback;
    std::fclose(f);
    return val;
}

void write_int(const char* path, int value) {
    FILE* f = std::fopen(path, "w");
    if (!f)
        return;
    std::fprintf(f, "%d\n", value);
    std::fclose(f);
}

void set_volume_pct(int pct, bool notify) {
    pct = std::clamp(pct, 0, 100);
    int raw = (pct == 0) ? 0 : (157 + (pct * (kAlsaMax - 157) + 50) / 100);
    char arg[32];
    std::snprintf(arg, sizeof(arg), "%d,%d", raw, raw);
    const char* const argv[] = {
        "/usr/bin/amixer", "-q", "-c", "0", "cset",
        "iface=MIXER,name=Playback Volume",
        arg,
        nullptr
    };
    run_cmd(argv);
    write_int(kVolSave, pct);
    if (notify)
        write_osd("VOL", pct);
}

void set_brightness(int value, int max_val, bool notify) {
    value = std::clamp(value, 8, max_val);
    write_int(kBrightPath, value);
    write_int(kBrightSave, value);
    if (notify)
        write_osd("BRI", (value * 100 + max_val / 2) / max_val);
}

void run_cmd_bg(const char* const argv[]) {
    pid_t pid = fork();
    if (pid == 0) {
        if (fork() == 0) {
            int devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                close(devnull);
            }
            execvp(argv[0], const_cast<char* const*>(argv));
            _exit(127);
        }
        _exit(0);
    } else if (pid > 0) {
        waitpid(pid, nullptr, 0);
    }
}

bool is_usb_peripheral_mode() {
    if (FILE* f = std::fopen("/proc/device-tree/usb@ff300000/dr_mode", "r")) {
        char buf[32]{};
        size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
        std::fclose(f);
        return n > 0 && std::strstr(buf, "peripheral") != nullptr;
    }
    return false;
}

static void read_usb_state(char* out, size_t n) {
    if (n == 0)
        return;
    out[0] = '\0';
    if (FILE* f = std::fopen("/sys/class/udc/ff300000.usb/state", "r")) {
        if (std::fgets(out, static_cast<int>(n), f)) {
            size_t len = std::strlen(out);
            while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r'))
                out[--len] = '\0';
        }
        std::fclose(f);
    }
}

static void log_usb_event(const char* tag, const char* state) {
    constexpr const char* kUsbLog = "/var/lib/amaori-usb.log";
    FILE* f = std::fopen(kUsbLog, "a");
    if (!f)
        return;
    if (std::ftell(f) > 65536) {
        std::fclose(f);
        f = std::fopen(kUsbLog, "w");
        if (!f)
            return;
    }
    std::fprintf(f, "[%lld] %s state=%s\n", static_cast<long long>(now_ms()), tag, state ? state : "");
    std::fflush(f);
    std::fclose(f);
}

bool is_usb_configured() {
    char st[32]{};
    read_usb_state(st, sizeof(st));
    return std::strcmp(st, "configured") == 0;
}

bool is_usb_gadget_healthy() {
    // 1. Check UDC is bound
    bool bound = false;
    if (FILE* f = std::fopen("/sys/kernel/config/usb_gadget/g_multi/UDC", "r")) {
        char buf[64]{};
        if (std::fscanf(f, "%63s", buf) == 1 && std::strstr(buf, "ff300000.usb") != nullptr)
            bound = true;
        std::fclose(f);
    }
    if (!bound)
        return false;
    // 2. Check umtprd is alive (if pidfile exists)
    if (FILE* pf = std::fopen("/run/umtprd.pid", "r")) {
        int pid = 0;
        bool ok = (std::fscanf(pf, "%d", &pid) == 1 && pid > 1 && kill(pid, 0) == 0);
        std::fclose(pf);
        return ok;
    }
    return true;
}

bool keep_awake() {
    if (access("/run/amaori-music-playing", F_OK) == 0)
        return true;
    return is_usb_configured();
}

bool suspend_to_ram() {
    const bool usb_periph = is_usb_peripheral_mode();
    if (usb_periph) {
        log_usb_event("suspend_enter", "");
        const char* const stop_usb[] = {"/opt/amaori/usb-composite.sh", "stop", nullptr};
        run_cmd(stop_usb);
    }
    sync();
    int fd = open("/sys/power/state", O_WRONLY);
    if (fd < 0) {
        if (usb_periph) {
            const char* const start_usb[] = {"/opt/amaori/usb-composite.sh", "start", nullptr};
            run_cmd_bg(start_usb);
        }
        return false;
    }
    ssize_t n = write(fd, "mem\n", 4);
    close(fd);
    if (usb_periph) {
        log_usb_event("suspend_exit", "");
        const char* const start_usb[] = {"/opt/amaori/usb-composite.sh", "start", nullptr};
        run_cmd_bg(start_usb);
    }
    return n > 0;
}

bool is_select_key(uint16_t code) {
    return code == BTN_SELECT || code == BTN_MODE ||
           code == BTN_TRIGGER_HAPPY1 ||
           code == BTN_TRIGGER_HAPPY5 || code == BTN_TRIGGER_HAPPY6;
}

bool is_r3_key(uint16_t code) {
    return code == BTN_TRIGGER_HAPPY4 || code == BTN_THUMBR;
}

// Minimal Linux DRM structs for zero-dep KMS/DRM live framebuffer capture.
struct DrmCardRes {
    uint64_t fb_id_ptr, crtc_id_ptr, connector_id_ptr, encoder_id_ptr;
    uint32_t count_fbs, count_crtcs, count_connectors, count_encoders;
    uint32_t min_width, max_width, min_height, max_height;
};
struct DrmModeInfo {
    uint32_t clock;
    uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
    uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
    uint32_t vrefresh, flags, type;
    char name[32];
};
struct DrmCrtc {
    uint64_t set_connectors_ptr;
    uint32_t count_connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
    DrmModeInfo mode;
};
struct DrmFbCmd {
    uint32_t fb_id, width, height, pitch, bpp, depth, handle;
};
struct DrmPrimeHandle {
    uint32_t handle, flags;
    int32_t fd;
};
struct DrmGemClose {
    uint32_t handle, pad;
};

constexpr unsigned long kDrmPrimeToFd = _IOWR('d', 0x2d, DrmPrimeHandle);
constexpr unsigned long kDrmGetRes    = _IOWR('d', 0xA0, DrmCardRes);
constexpr unsigned long kDrmGetCrtc   = _IOWR('d', 0xA1, DrmCrtc);
constexpr unsigned long kDrmGetFb     = _IOWR('d', 0xAD, DrmFbCmd);
constexpr unsigned long kDrmGemClose  = _IOW('d', 0x09, DrmGemClose);

uint32_t png_crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

void write_be32(FILE* f, uint32_t v) {
    uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
    std::fwrite(b, 1, 4, f);
}

void write_png_chunk(FILE* f, const char type[4], const uint8_t* data, uint32_t len) {
    write_be32(f, len);
    std::vector<uint8_t> buf(4 + len);
    std::memcpy(buf.data(), type, 4);
    if (len && data)
        std::memcpy(buf.data() + 4, data, len);
    std::fwrite(buf.data(), 1, buf.size(), f);
    write_be32(f, png_crc32(buf.data(), buf.size()));
}

bool write_rgb_png(const char* path, const uint8_t* rgb, uint32_t w, uint32_t h) {
    FILE* f = std::fopen(path, "wb");
    if (!f)
        return false;
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    std::fwrite(sig, 1, 8, f);

    uint8_t ihdr[13] = {
        uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w),
        uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h),
        8, 2, 0, 0, 0 // 8-bit RGB, no interlace
    };
    write_png_chunk(f, "IHDR", ihdr, sizeof(ihdr));

    // Uncompressed zlib stream (stored deflate blocks): zero external deps, ~15 ms write.
    const size_t row_bytes = 1 + size_t(w) * 3;
    std::vector<uint8_t> raw(row_bytes * h);
    uint32_t s1 = 1, s2 = 0;
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t* dst = raw.data() + y * row_bytes;
        dst[0] = 0; // filter: None
        std::memcpy(dst + 1, rgb + size_t(y) * w * 3, size_t(w) * 3);
        for (size_t i = 0; i < row_bytes; ++i) {
            s1 = (s1 + dst[i]) % 65521u;
            s2 = (s2 + s1) % 65521u;
        }
    }
    std::vector<uint8_t> zbuf;
    zbuf.reserve(raw.size() + (raw.size() / 65535 + 2) * 5 + 6);
    zbuf.push_back(0x78); // zlib CMF
    zbuf.push_back(0x01); // zlib FLG (no preset dict, fastest)
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t chunk = std::min<size_t>(65535, raw.size() - pos);
        uint8_t last = (pos + chunk == raw.size()) ? 1 : 0;
        zbuf.push_back(last);
        zbuf.push_back(uint8_t(chunk & 0xFF));
        zbuf.push_back(uint8_t((chunk >> 8) & 0xFF));
        uint16_t nlen = uint16_t(~chunk);
        zbuf.push_back(uint8_t(nlen & 0xFF));
        zbuf.push_back(uint8_t((nlen >> 8) & 0xFF));
        zbuf.insert(zbuf.end(), raw.data() + pos, raw.data() + pos + chunk);
        pos += chunk;
    }
    uint32_t adler = (s2 << 16) | s1;
    zbuf.push_back(uint8_t(adler >> 24));
    zbuf.push_back(uint8_t(adler >> 16));
    zbuf.push_back(uint8_t(adler >> 8));
    zbuf.push_back(uint8_t(adler));
    write_png_chunk(f, "IDAT", zbuf.data(), static_cast<uint32_t>(zbuf.size()));
    write_png_chunk(f, "IEND", nullptr, 0);
    bool ok = (std::ferror(f) == 0);
    std::fclose(f);
    return ok;
}

bool take_screenshot(int cur_bright, int max_bright) {
    int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return false;
    uint32_t crtcs[16]{}, fbs[16]{}, conns[16]{}, encs[16]{};
    DrmCardRes res{};
    res.fb_id_ptr = reinterpret_cast<uint64_t>(fbs); res.count_fbs = 16;
    res.crtc_id_ptr = reinterpret_cast<uint64_t>(crtcs); res.count_crtcs = 16;
    res.connector_id_ptr = reinterpret_cast<uint64_t>(conns); res.count_connectors = 16;
    res.encoder_id_ptr = reinterpret_cast<uint64_t>(encs); res.count_encoders = 16;
    uint32_t fb_id = 0;
    if (ioctl(fd, kDrmGetRes, &res) == 0) {
        for (uint32_t i = 0; i < res.count_crtcs; ++i) {
            DrmCrtc c{};
            c.crtc_id = crtcs[i];
            if (ioctl(fd, kDrmGetCrtc, &c) == 0 && c.fb_id) {
                fb_id = c.fb_id;
                break;
            }
        }
    }
    if (!fb_id) {
        close(fd);
        return false;
    }
    DrmFbCmd fb{};
    fb.fb_id = fb_id;
    if (ioctl(fd, kDrmGetFb, &fb) != 0 || !fb.handle || fb.bpp != 32 || !fb.width || !fb.height) {
        close(fd);
        return false;
    }
    DrmPrimeHandle ph{fb.handle, O_RDONLY, -1};
    size_t map_sz = size_t(fb.pitch) * fb.height;
    void* map = MAP_FAILED;
    if (ioctl(fd, kDrmPrimeToFd, &ph) == 0 && ph.fd >= 0)
        map = mmap(nullptr, map_sz, PROT_READ, MAP_SHARED, ph.fd, 0);

    bool ok = false;
    if (map != MAP_FAILED) {
        std::vector<uint8_t> rgb(size_t(fb.width) * fb.height * 3);
        const auto* base = static_cast<const uint8_t*>(map);
        for (uint32_t y = 0; y < fb.height; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(base + size_t(y) * fb.pitch);
            uint8_t* dst = rgb.data() + size_t(y) * fb.width * 3;
            for (uint32_t x = 0; x < fb.width; ++x) {
                uint32_t px = row[x]; // XRGB8888 little-endian
                dst[x * 3 + 0] = uint8_t((px >> 16) & 0xFF);
                dst[x * 3 + 1] = uint8_t((px >> 8) & 0xFF);
                dst[x * 3 + 2] = uint8_t(px & 0xFF);
            }
        }
        munmap(map, map_sz);

        ::mkdir("/data/screenshots", 0755);
        time_t now = time(nullptr);
        tm t{};
        localtime_r(&now, &t);
        char path[128];
        std::snprintf(path, sizeof(path), "/data/screenshots/%04d%02d%02d-%02d%02d%02d.png",
                      t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                      t.tm_hour, t.tm_min, t.tm_sec);
        ok = write_rgb_png(path, rgb.data(), fb.width, fb.height);
    }
    if (ph.fd >= 0)
        close(ph.fd);
    DrmGemClose gc{fb.handle, 0};
    ioctl(fd, kDrmGemClose, &gc);
    close(fd);

    if (ok) {
        write_osd("SHOT", 100);
        // Subtle shutter dip so screenshots also give instant feedback inside fullscreen games.
        int b = std::clamp(cur_bright, 8, max_bright);
        write_int(kBrightPath, std::max(8, b / 2));
        usleep(55000);
        write_int(kBrightPath, b);
    }
    return ok;
}

volatile sig_atomic_t g_shot_requested = 0;
void on_sigusr1(int) { g_shot_requested = 1; }
} // namespace

int main() {
    const int max_bright = std::max(16, read_int(kBrightMax, 160));
    int cur_bright = read_int(kBrightSave, read_int(kBrightPath, 100));
    set_brightness(cur_bright, max_bright, false);

    int cur_vol = read_int(kVolSave, 75);
    set_volume_pct(cur_vol, false);
    {
        const char* const mute_rec[] = {
            "/usr/bin/amixer", "-q", "-c", "0", "cset",
            "iface=MIXER,name=Record Volume", "0,0", nullptr
        };
        run_cmd(mute_rec);
    }

    const char* paths[4] = {kPowerDev, kJackDev, kPadDev, kVolDev};
    pollfd fds[4]{};
    for (int i = 0; i < 4; ++i) {
        fds[i].fd = open(paths[i], O_RDONLY | O_NONBLOCK);
        fds[i].events = POLLIN;
    }

    if (FILE* log = std::fopen("/run/amaori-hw.log", "w")) {
        std::fprintf(log, "fds: power=%d jack=%d pad=%d vol=%d bright=%d/%d vol=%d%%\n",
                     fds[0].fd, fds[1].fd, fds[2].fd, fds[3].fd,
                     cur_bright, max_bright, cur_vol);
        std::fclose(log);
    }

    // Sync initial headphone jack state on boot.
    if (fds[1].fd >= 0) {
        uint8_t sw[(SW_MAX + 7) / 8]{};
        if (ioctl(fds[1].fd, EVIOCGSW(sizeof(sw)), sw) >= 0) {
            bool hp = (sw[SW_HEADPHONE_INSERT / 8] >> (SW_HEADPHONE_INSERT % 8)) & 1;
            set_audio_path(hp);
        } else {
            set_audio_path(false);
        }
    }

    signal(SIGUSR1, on_sigusr1);
    bool select_held = false;
    bool screen_off = false;
    int saved_bright = cur_bright;
    int64_t power_down_at = -1;
    int64_t ignore_power_until = 0;
    int64_t last_bat_check = now_ms();
    int64_t last_shot_at = 0;
    int low_bat_strikes = 0;
    const bool usb_periph = is_usb_peripheral_mode();
    char last_usb_state[32]{};
    if (usb_periph) {
        read_usb_state(last_usb_state, sizeof(last_usb_state));
        log_usb_event("boot", last_usb_state);
    }
    int64_t last_usb_check = now_ms();
    int64_t last_usb_restart = now_ms();

    while (true) {
        int timeout = (power_down_at >= 0) ? 100 : (usb_periph ? 2000 : 30000);
        int ret = poll(fds, 4, timeout);
        const int64_t now = now_ms();
        if (g_shot_requested) {
            g_shot_requested = 0;
            if (!screen_off && now - last_shot_at >= 400) {
                last_shot_at = now;
                take_screenshot(read_int(kBrightPath, cur_bright), max_bright);
            }
        }
        // Self-heal USB composite gadget only if umtprd crashed or UDC was unbound.
        // Do NOT tear down dwc2/functionfs on normal cable unplugs (umtprd uses Loop on disconnect=1;
        // repeated configfs teardowns destabilize RK3326 4.4.189 dwc2 endpoints).
        if (usb_periph && now - last_usb_check >= 2000) {
            last_usb_check = now;
            char cur_state[32]{};
            read_usb_state(cur_state, sizeof(cur_state));
            if (std::strcmp(cur_state, last_usb_state) != 0) {
                std::strncpy(last_usb_state, cur_state, sizeof(last_usb_state) - 1);
                log_usb_event("change", cur_state);
            }
            const bool lock_busy = (access("/run/amaori-usb.lock", F_OK) == 0);
            if (!lock_busy && !is_usb_gadget_healthy() && now - last_usb_restart >= 6000) {
                last_usb_restart = now;
                log_usb_event("heal_restart", cur_state);
                if (FILE* log = std::fopen("/run/amaori-hw.log", "a")) {
                    std::fprintf(log, "usb heal restart at %lld ms\n", static_cast<long long>(now));
                    std::fclose(log);
                }
                const char* const restart_usb[] = {"/opt/amaori/usb-composite.sh", "restart", nullptr};
                run_cmd_bg(restart_usb);
            }
        }
        if (power_down_at >= 0 && now - power_down_at >= 1500) {
            sync();
            const char* const off[] = {"/sbin/poweroff", nullptr};
            run_cmd(off);
            power_down_at = -1;
        }
        if (now - last_bat_check >= 30000) {
            last_bat_check = now;
            int cap = read_int("/sys/class/power_supply/battery/capacity", 100);
            int uv = read_int("/sys/class/power_supply/battery/voltage_now", 4000000);
            bool charging = false;
            if (FILE* sf = std::fopen("/sys/class/power_supply/battery/status", "r")) {
                char st[32]{};
                if (std::fscanf(sf, "%31s", st) == 1 && st[0] == 'C')
                    charging = true;
                std::fclose(sf);
            }
            if (!charging && ((cap >= 0 && cap <= 2) || (uv >= 2500000 && uv < 3300000))) {
                if (++low_bat_strikes >= 3) {
                    sync();
                    const char* const off[] = {"/sbin/poweroff", nullptr};
                    run_cmd(off);
                    low_bat_strikes = 0;
                }
            } else {
                low_bat_strikes = 0;
            }
        }
        if (ret <= 0)
            continue;

        for (int i = 0; i < 4; ++i) {
            if (fds[i].fd < 0 || !(fds[i].revents & POLLIN))
                continue;
            input_event ev{};
            while (read(fds[i].fd, &ev, sizeof(ev)) == sizeof(ev)) {
                if (i == 0 && ev.type == EV_KEY && ev.code == KEY_POWER) {
                    if (now_ms() < ignore_power_until)
                        continue;
                    if (ev.value == 1) {
                        power_down_at = now_ms();
                    } else if (ev.value == 0 && power_down_at >= 0) {
                        int64_t held = now_ms() - power_down_at;
                        power_down_at = -1;
                        if (held < 1500) {
                            if (!screen_off) {
                                int cur = read_int(kBrightPath, cur_bright);
                                if (cur >= 8)
                                    saved_bright = cur;
                                write_int(kBrightPath, 0);
                                if (!keep_awake() && suspend_to_ram()) {
                                    write_int(kBrightPath, std::clamp(saved_bright, 8, max_bright));
                                    ignore_power_until = now_ms() + 500;
                                    input_event drain{};
                                    while (read(fds[0].fd, &drain, sizeof(drain)) == sizeof(drain)) {}
                                } else {
                                    screen_off = true;
                                }
                            } else {
                                write_int(kBrightPath, std::clamp(saved_bright, 8, max_bright));
                                screen_off = false;
                            }
                        }
                    }
                } else if (i == 1 && ev.type == EV_SW && ev.code == SW_HEADPHONE_INSERT) {
                    set_audio_path(ev.value != 0);
                } else if (i == 2 && ev.type == EV_KEY && is_select_key(ev.code)) {
                    select_held = (ev.value != 0);
                } else if (i == 2 && ev.type == EV_KEY && is_r3_key(ev.code) &&
                           ev.value == 1 && select_held && !screen_off &&
                           now_ms() - last_shot_at >= 400) {
                    last_shot_at = now_ms();
                    take_screenshot(read_int(kBrightPath, cur_bright), max_bright);
                } else if (i == 3 && ev.type == EV_KEY &&
                           (ev.value == 1 || ev.value == 2)) {
                    if (ev.code == KEY_VOLUMEUP || ev.code == KEY_VOLUMEDOWN) {
                        bool up = (ev.code == KEY_VOLUMEUP);
                        if (select_held && !screen_off) {
                            cur_bright = read_int(kBrightPath, cur_bright);
                            cur_bright = std::clamp(cur_bright + (up ? 12 : -12),
                                                    8, max_bright);
                            saved_bright = cur_bright;
                            set_brightness(cur_bright, max_bright, true);
                        } else if (!select_held) {
                            cur_vol = read_int(kVolSave, cur_vol);
                            cur_vol = std::clamp(cur_vol + (up ? 5 : -5), 0, 100);
                            set_volume_pct(cur_vol, true);
                        }
                    }
                }
            }
        }
    }
}
