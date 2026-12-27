#include <SDL.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// Minimal libretro ABI definitions (zero external header dependency).
namespace {
constexpr unsigned RETRO_ENVIRONMENT_SET_PIXEL_FORMAT = 10;
constexpr unsigned RETRO_ENVIRONMENT_GET_CAN_DUPE = 3;
constexpr unsigned RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY = 9;
constexpr unsigned RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY = 31;
constexpr unsigned RETRO_PIXEL_FORMAT_0RGB1555 = 0;
constexpr unsigned RETRO_PIXEL_FORMAT_XRGB8888 = 1;
constexpr unsigned RETRO_PIXEL_FORMAT_RGB565 = 2;
constexpr unsigned RETRO_DEVICE_JOYPAD = 1;
constexpr unsigned RETRO_DEVICE_ANALOG = 5;
constexpr unsigned RETRO_DEVICE_INDEX_ANALOG_LEFT = 0;
constexpr unsigned RETRO_DEVICE_INDEX_ANALOG_RIGHT = 1;
constexpr unsigned RETRO_DEVICE_ID_ANALOG_X = 0;
constexpr unsigned RETRO_DEVICE_ID_ANALOG_Y = 1;
constexpr unsigned RETRO_MEMORY_SAVE_RAM = 0;

constexpr unsigned RETRO_ID_B = 0;
constexpr unsigned RETRO_ID_Y = 1;
constexpr unsigned RETRO_ID_SELECT = 2;
constexpr unsigned RETRO_ID_START = 3;
constexpr unsigned RETRO_ID_UP = 4;
constexpr unsigned RETRO_ID_DOWN = 5;
constexpr unsigned RETRO_ID_LEFT = 6;
constexpr unsigned RETRO_ID_RIGHT = 7;
constexpr unsigned RETRO_ID_A = 8;
constexpr unsigned RETRO_ID_X = 9;
constexpr unsigned RETRO_ID_L = 10;
constexpr unsigned RETRO_ID_R = 11;
constexpr unsigned RETRO_ID_L2 = 12;
constexpr unsigned RETRO_ID_R2 = 13;
constexpr unsigned RETRO_ID_L3 = 14;
constexpr unsigned RETRO_ID_R3 = 15;

struct retro_system_info {
    const char* library_name;
    const char* library_version;
    const char* valid_extensions;
    bool need_fullpath;
    bool block_extract;
};

struct retro_game_info {
    const char* path;
    const void* data;
    size_t size;
    const char* meta;
};
struct retro_game_geometry {
    unsigned base_width, base_height, max_width, max_height;
    float aspect_ratio;
};
struct retro_system_timing {
    double fps;
    double sample_rate;
};
struct retro_system_av_info {
    retro_game_geometry geometry;
    retro_system_timing timing;
};

using retro_environment_t = bool (*)(unsigned, void*);
using retro_video_refresh_t = void (*)(const void*, unsigned, unsigned, size_t);
using retro_audio_sample_t = void (*)(int16_t, int16_t);
using retro_audio_sample_batch_t = size_t (*)(const int16_t*, size_t);
using retro_input_poll_t = void (*)(void);
using retro_input_state_t = int16_t (*)(unsigned, unsigned, unsigned, unsigned);

SDL_Renderer* g_renderer = nullptr;
SDL_Texture* g_texture = nullptr;
unsigned g_tex_w = 0, g_tex_h = 0;
unsigned g_pixel_format = RETRO_PIXEL_FORMAT_0RGB1555;

SDL_AudioDeviceID g_audio_dev = 0;
SDL_AudioStream* g_audio_stream = nullptr;
std::vector<int16_t> g_audio_buf;

std::array<SDL_GameController*, 4> g_pads{};
bool g_keys[16]{};
bool g_flip = false;
SDL_Texture* g_flip_tex = nullptr;
std::string g_save_dir;
std::string g_system_dir;
bool g_show_fps = false;
int g_current_fps = 0;
int g_scale_mode = 1; // 0 = Integer sharp, 1 = Aspect-correct Full sharp, 2 = Aspect-correct Full smooth
float g_aspect = 4.0f / 3.0f;
int g_toast_kind = 0; // 1 = saved (green), 2 = loaded (cyan)
Uint64 g_toast_until = 0;

void draw_digit(int x, int y, int d) {
    static constexpr uint8_t glyphs[10][5] = {
        {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7},
        {5, 5, 7, 1, 1}, {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 2, 2, 2},
        {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
    };
    if (d < 0 || d > 9)
        return;
    for (int r = 0; r < 5; ++r)
        for (int c = 0; c < 3; ++c)
            if (glyphs[d][r] & (4 >> c)) {
                SDL_Rect px{x + c * 3, y + r * 3, 3, 3};
                SDL_RenderFillRect(g_renderer, &px);
            }
}

void draw_fps_overlay() {
    if (!g_renderer)
        return;
    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_BLEND);
    if (g_show_fps) {
        SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 170);
        SDL_Rect bg{8, 8, 52, 23};
        SDL_RenderFillRect(g_renderer, &bg);
        SDL_SetRenderDrawColor(g_renderer, 120, 255, 140, 255);
        int v = std::clamp(g_current_fps, 0, 999);
        if (v >= 100)
            draw_digit(12, 12, (v / 100) % 10);
        if (v >= 10)
            draw_digit(25, 12, (v / 10) % 10);
        draw_digit(38, 12, v % 10);
    }
    if (g_toast_kind != 0 && SDL_GetTicks64() < g_toast_until) {
        SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 180);
        SDL_Rect bg{596, 8, 36, 20};
        SDL_RenderFillRect(g_renderer, &bg);
        if (g_toast_kind == 1)
            SDL_SetRenderDrawColor(g_renderer, 90, 235, 120, 255);
        else
            SDL_SetRenderDrawColor(g_renderer, 90, 195, 255, 255);
        SDL_Rect bar{602, 14, 24, 8};
        SDL_RenderFillRect(g_renderer, &bar);
    }
}

bool env_cb(unsigned cmd, void* data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *static_cast<bool*>(data) = true;
            return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            unsigned fmt = *static_cast<unsigned*>(data);
            if (fmt <= RETRO_PIXEL_FORMAT_RGB565) {
                g_pixel_format = fmt;
                return true;
            }
            return false;
        }
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
            *static_cast<const char**>(data) = g_system_dir.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *static_cast<const char**>(data) = g_save_dir.c_str();
            return true;
        default:
            return false;
    }
}

void video_cb(const void* data, unsigned w, unsigned h, size_t pitch) {
    if (!data || !g_renderer)
        return;
    Uint32 sdl_fmt = SDL_PIXELFORMAT_RGB555;
    if (g_pixel_format == RETRO_PIXEL_FORMAT_RGB565)
        sdl_fmt = SDL_PIXELFORMAT_RGB565;
    else if (g_pixel_format == RETRO_PIXEL_FORMAT_XRGB8888)
        sdl_fmt = SDL_PIXELFORMAT_ARGB8888;

    if (!g_texture || g_tex_w != w || g_tex_h != h) {
        if (g_texture)
            SDL_DestroyTexture(g_texture);
        g_texture = SDL_CreateTexture(
            g_renderer, sdl_fmt, SDL_TEXTUREACCESS_STREAMING, int(w), int(h));
        g_tex_w = w;
        g_tex_h = h;
    }
    SDL_UpdateTexture(g_texture, nullptr, data, int(pitch));
    if (g_flip && !g_flip_tex) {
        g_flip_tex = SDL_CreateTexture(
            g_renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, 640, 480);
        if (g_flip_tex)
            SDL_SetTextureBlendMode(g_flip_tex, SDL_BLENDMODE_NONE);
    }
    const bool use_flip = g_flip && g_flip_tex;
    if (use_flip)
        SDL_SetRenderTarget(g_renderer, g_flip_tex);

    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    if (g_scale_mode == 0) {
        int mult = std::max(1, std::min(640 / int(w), 480 / int(h)));
        int dw = int(w) * mult;
        int dh = int(h) * mult;
        SDL_Rect dst{(640 - dw) / 2, (480 - dh) / 2, dw, dh};
        SDL_RenderCopy(g_renderer, g_texture, nullptr, &dst);
    } else {
        float aspect = (g_aspect > 0.5f && g_aspect < 3.0f) ? g_aspect : (float(w) / float(h));
        int dw = 640;
        int dh = int(640.0f / aspect + 0.5f);
        if (dh > 480) {
            dh = 480;
            dw = int(480.0f * aspect + 0.5f);
        }
        SDL_Rect dst{(640 - dw) / 2, (480 - dh) / 2, dw, dh};
        SDL_RenderCopy(g_renderer, g_texture, nullptr, &dst);
    }
    draw_fps_overlay();
    if (use_flip) {
        SDL_SetRenderTarget(g_renderer, nullptr);
        SDL_RenderCopyEx(g_renderer, g_flip_tex, nullptr, nullptr, 180.0, nullptr, SDL_FLIP_NONE);
    }
    SDL_RenderPresent(g_renderer);
}

size_t audio_batch_cb(const int16_t* data, size_t frames) {
    if (!g_audio_dev || !g_audio_stream || !data || frames == 0)
        return frames;
    // Prevent audio queue latency from growing beyond ~100ms.
    if (SDL_GetQueuedAudioSize(g_audio_dev) > 48000 * 4 / 10)
        return frames;
    SDL_AudioStreamPut(g_audio_stream, data, int(frames * 2 * sizeof(int16_t)));
    int avail = SDL_AudioStreamAvailable(g_audio_stream);
    if (avail > 0) {
        g_audio_buf.resize(size_t(avail) / sizeof(int16_t));
        int got = SDL_AudioStreamGet(g_audio_stream, g_audio_buf.data(), avail);
        if (got > 0)
            SDL_QueueAudio(g_audio_dev, g_audio_buf.data(), Uint32(got));
    }
    return frames;
}

void audio_sample_cb(int16_t left, int16_t right) {
    int16_t pair[2] = {left, right};
    audio_batch_cb(pair, 1);
}

void input_poll_cb() {}

bool is_local_pad(SDL_GameController* pad) {
    if (!pad)
        return false;
    const char* name = SDL_GameControllerName(pad);
    return name && std::strstr(name, "GO-Super") != nullptr;
}

int16_t neg_axis(int16_t v) {
    return v == -32768 ? int16_t(32767) : int16_t(-v);
}

int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (port >= g_pads.size())
        return 0;
    SDL_GameController* pad = g_pads[port];
    const bool local_flip = g_flip && is_local_pad(pad);
    if (device == RETRO_DEVICE_ANALOG) {
        if (!pad)
            return 0;
        if (local_flip) {
            // Left/Right sticks swap sides and invert both axes.
            if (index == RETRO_DEVICE_INDEX_ANALOG_LEFT) {
                if (id == RETRO_DEVICE_ID_ANALOG_X) return neg_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX));
                if (id == RETRO_DEVICE_ID_ANALOG_Y) return neg_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY));
            } else if (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT) {
                if (id == RETRO_DEVICE_ID_ANALOG_X) return neg_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX));
                if (id == RETRO_DEVICE_ID_ANALOG_Y) return neg_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY));
            }
            return 0;
        }
        if (index == RETRO_DEVICE_INDEX_ANALOG_LEFT) {
            if (id == RETRO_DEVICE_ID_ANALOG_X) return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
            if (id == RETRO_DEVICE_ID_ANALOG_Y) return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
        } else if (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT) {
            if (id == RETRO_DEVICE_ID_ANALOG_X) return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX);
            if (id == RETRO_DEVICE_ID_ANALOG_Y) return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY);
        }
        return 0;
    }
    if (device != RETRO_DEVICE_JOYPAD || index != 0 || id >= 16)
        return 0;
    if (port == 0 && g_keys[id])
        return 1;
    if (!pad)
        return 0;
    auto btn = [&](SDL_GameControllerButton b) {
        return SDL_GameControllerGetButton(pad, b) != 0;
    };
    if (local_flip) {
        // Console held 180° upside down: D-pad becomes ABXY, ABXY becomes D-pad,
        // right stick becomes left stick (negated), L/R/L2/R2/L3/R3/SELECT/START swap.
        const int rx = neg_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX));
        const int ry = neg_axis(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY));
        switch (id) {
            case RETRO_ID_UP:     return btn(SDL_CONTROLLER_BUTTON_A) || ry < -14000;
            case RETRO_ID_DOWN:   return btn(SDL_CONTROLLER_BUTTON_X) || ry > 14000;
            case RETRO_ID_LEFT:   return btn(SDL_CONTROLLER_BUTTON_B) || rx < -14000;
            case RETRO_ID_RIGHT:  return btn(SDL_CONTROLLER_BUTTON_Y) || rx > 14000;
            case RETRO_ID_B:      return btn(SDL_CONTROLLER_BUTTON_DPAD_UP);
            case RETRO_ID_X:      return btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            case RETRO_ID_A:      return btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
            case RETRO_ID_Y:      return btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
            case RETRO_ID_L:      return btn(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
            case RETRO_ID_R:      return btn(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
            case RETRO_ID_L2:     return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000;
            case RETRO_ID_R2:     return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8000;
            case RETRO_ID_L3:     return btn(SDL_CONTROLLER_BUTTON_RIGHTSTICK);
            case RETRO_ID_R3:     return btn(SDL_CONTROLLER_BUTTON_LEFTSTICK);
            case RETRO_ID_SELECT: return btn(SDL_CONTROLLER_BUTTON_START);
            case RETRO_ID_START:  return btn(SDL_CONTROLLER_BUTTON_BACK);
            default:              return 0;
        }
    }
    const int ax = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
    const int ay = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
    switch (id) {
        case RETRO_ID_B:      return btn(SDL_CONTROLLER_BUTTON_A);
        case RETRO_ID_A:      return btn(SDL_CONTROLLER_BUTTON_B);
        case RETRO_ID_X:      return btn(SDL_CONTROLLER_BUTTON_X);
        case RETRO_ID_Y:      return btn(SDL_CONTROLLER_BUTTON_Y);
        case RETRO_ID_L:      return btn(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        case RETRO_ID_R:      return btn(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
        case RETRO_ID_L2:     return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8000;
        case RETRO_ID_R2:     return SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000;
        case RETRO_ID_L3:     return btn(SDL_CONTROLLER_BUTTON_LEFTSTICK);
        case RETRO_ID_R3:     return btn(SDL_CONTROLLER_BUTTON_RIGHTSTICK);
        case RETRO_ID_SELECT: return btn(SDL_CONTROLLER_BUTTON_BACK);
        case RETRO_ID_START:  return btn(SDL_CONTROLLER_BUTTON_START);
        case RETRO_ID_UP:     return btn(SDL_CONTROLLER_BUTTON_DPAD_UP) || ay < -14000;
        case RETRO_ID_DOWN:   return btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ay > 14000;
        case RETRO_ID_LEFT:   return btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || ax < -14000;
        case RETRO_ID_RIGHT:  return btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > 14000;
        default:              return 0;
    }
}

void save_file(const std::filesystem::path& p, const void* data, size_t size) {
    if (!data || size == 0)
        return;
    std::ofstream f(p, std::ios::binary);
    if (f)
        f.write(static_cast<const char*>(data), std::streamsize(size));
}

bool load_file(const std::filesystem::path& p, void* data, size_t size) {
    if (!data || size == 0)
        return false;
    std::ifstream f(p, std::ios::binary);
    if (!f)
        return false;
    f.read(static_cast<char*>(data), std::streamsize(size));
    return f.gcount() > 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: %s <core.so> <rom> [save_dir]\n", argv[0]);
        return 1;
    }
    const char* core_path = argv[1];
    const std::filesystem::path rom_path = argv[2];
    g_save_dir = (argc >= 4) ? argv[3] : (rom_path.parent_path() / "saves").string();
    std::error_code ec;
    std::filesystem::create_directories(g_save_dir, ec);
    g_system_dir = "/data/bios";
    std::filesystem::create_directories(g_system_dir, ec);
    if (!std::filesystem::is_directory(g_system_dir, ec))
        g_system_dir = g_save_dir;

    void* lib = dlopen(core_path, RTLD_LAZY);
    if (!lib) {
        std::fprintf(stderr, "dlopen: %s\n", dlerror());
        return 1;
    }
    auto load_sym = [&](auto& fn, const char* name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
    };
    void (*retro_init)(void) = nullptr;
    void (*retro_deinit)(void) = nullptr;
    void (*retro_set_environment)(retro_environment_t) = nullptr;
    void (*retro_set_video_refresh)(retro_video_refresh_t) = nullptr;
    void (*retro_set_audio_sample)(retro_audio_sample_t) = nullptr;
    void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t) = nullptr;
    void (*retro_set_input_poll)(retro_input_poll_t) = nullptr;
    void (*retro_set_input_state)(retro_input_state_t) = nullptr;
    bool (*retro_load_game)(const retro_game_info*) = nullptr;
    void (*retro_unload_game)(void) = nullptr;
    void (*retro_get_system_info)(retro_system_info*) = nullptr;
    void (*retro_get_system_av_info)(retro_system_av_info*) = nullptr;
    void (*retro_run)(void) = nullptr;
    void (*retro_reset)(void) = nullptr;
    void* (*retro_get_memory_data)(unsigned) = nullptr;
    size_t (*retro_get_memory_size)(unsigned) = nullptr;
    size_t (*retro_serialize_size)(void) = nullptr;
    bool (*retro_serialize)(void*, size_t) = nullptr;
    bool (*retro_unserialize)(const void*, size_t) = nullptr;

    load_sym(retro_init, "retro_init");
    load_sym(retro_deinit, "retro_deinit");
    load_sym(retro_set_environment, "retro_set_environment");
    load_sym(retro_set_video_refresh, "retro_set_video_refresh");
    load_sym(retro_set_audio_sample, "retro_set_audio_sample");
    load_sym(retro_set_audio_sample_batch, "retro_set_audio_sample_batch");
    load_sym(retro_set_input_poll, "retro_set_input_poll");
    load_sym(retro_set_input_state, "retro_set_input_state");
    load_sym(retro_load_game, "retro_load_game");
    load_sym(retro_unload_game, "retro_unload_game");
    load_sym(retro_get_system_info, "retro_get_system_info");
    load_sym(retro_get_system_av_info, "retro_get_system_av_info");
    load_sym(retro_run, "retro_run");
    load_sym(retro_reset, "retro_reset");
    load_sym(retro_get_memory_data, "retro_get_memory_data");
    load_sym(retro_get_memory_size, "retro_get_memory_size");
    load_sym(retro_serialize_size, "retro_serialize_size");
    load_sym(retro_serialize, "retro_serialize");
    load_sym(retro_unserialize, "retro_unserialize");

    retro_system_info sys_info{};
    if (retro_get_system_info)
        retro_get_system_info(&sys_info);

    std::vector<uint8_t> rom_data;
    if (!sys_info.need_fullpath) {
        std::ifstream rom_file(rom_path, std::ios::binary | std::ios::ate);
        if (!rom_file) {
            std::fprintf(stderr, "Cannot open ROM: %s\n", rom_path.c_str());
            return 1;
        }
        const auto rom_size = size_t(rom_file.tellg());
        rom_file.seekg(0);
        rom_data.resize(rom_size);
        rom_file.read(reinterpret_cast<char*>(rom_data.data()), std::streamsize(rom_size));
    } else if (!std::filesystem::exists(rom_path, ec)) {
        std::fprintf(stderr, "Cannot find ROM: %s\n", rom_path.c_str());
        return 1;
    }

    g_flip = (std::getenv("AMAORI_FLIP") && std::strcmp(std::getenv("AMAORI_FLIP"), "1") == 0);
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window* win = SDL_CreateWindow(
        "Amaori Retro", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 480, 0);
    g_renderer = SDL_CreateRenderer(
        win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_RenderSetLogicalSize(g_renderer, 640, 480);

    retro_set_environment(env_cb);
    retro_set_video_refresh(video_cb);
    retro_set_audio_sample(audio_sample_cb);
    retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(input_poll_cb);
    retro_set_input_state(input_state_cb);
    retro_init();

    const std::string rom_str = rom_path.string();
    retro_game_info info{rom_str.c_str(),
                         rom_data.empty() ? nullptr : rom_data.data(),
                         rom_data.size(),
                         nullptr};
    if (!retro_load_game(&info)) {
        std::fprintf(stderr, "retro_load_game failed\n");
        return 1;
    }

    retro_system_av_info av{};
    retro_get_system_av_info(&av);
    if (av.geometry.aspect_ratio > 0.5f)
        g_aspect = av.geometry.aspect_ratio;
    else if (av.geometry.base_width > 0 && av.geometry.base_height > 0)
        g_aspect = float(av.geometry.base_width) / float(av.geometry.base_height);
    const double fps = (av.timing.fps > 10.0) ? av.timing.fps : 60.0;
    const int src_rate = (av.timing.sample_rate > 8000.0) ? int(av.timing.sample_rate) : 32040;

    SDL_AudioSpec want{}, have{};
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    g_audio_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (g_audio_dev) {
        g_audio_stream = SDL_NewAudioStream(
            AUDIO_S16SYS, 2, src_rate, have.format, have.channels, have.freq);
        SDL_PauseAudioDevice(g_audio_dev, 0);
    }

    const auto stem = rom_path.stem().string();
    const auto srm_path = std::filesystem::path(g_save_dir) / (stem + ".srm");
    const auto state_path = std::filesystem::path(g_save_dir) / (stem + ".state");
    if (retro_get_memory_data && retro_get_memory_size) {
        load_file(srm_path,
                  retro_get_memory_data(RETRO_MEMORY_SAVE_RAM),
                  retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
    }

    bool running = true;
    bool hotkey_latch = false;
    const double freq = double(SDL_GetPerformanceFrequency());
    const double frame_time = 1.0 / fps;
    Uint64 next_frame = SDL_GetPerformanceCounter();
    Uint64 fps_timer = next_frame;
    int fps_frames = 0;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                for (SDL_GameController*& slot : g_pads) {
                    if (!slot) {
                        slot = SDL_GameControllerOpen(ev.cdevice.which);
                        break;
                    }
                }
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                for (SDL_GameController*& slot : g_pads) {
                    if (slot && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(slot)) == ev.cdevice.which) {
                        SDL_GameControllerClose(slot);
                        slot = nullptr;
                        break;
                    }
                }
            } else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
                bool down = (ev.type == SDL_KEYDOWN);
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE: if (down) running = false; break;
                    case SDLK_UP: g_keys[RETRO_ID_UP] = down; break;
                    case SDLK_DOWN: g_keys[RETRO_ID_DOWN] = down; break;
                    case SDLK_LEFT: g_keys[RETRO_ID_LEFT] = down; break;
                    case SDLK_RIGHT: g_keys[RETRO_ID_RIGHT] = down; break;
                    case SDLK_z: g_keys[RETRO_ID_B] = down; break;
                    case SDLK_x: g_keys[RETRO_ID_A] = down; break;
                    case SDLK_a: g_keys[RETRO_ID_Y] = down; break;
                    case SDLK_s: g_keys[RETRO_ID_X] = down; break;
                    case SDLK_q: g_keys[RETRO_ID_L] = down; break;
                    case SDLK_w: g_keys[RETRO_ID_R] = down; break;
                    case SDLK_RETURN: g_keys[RETRO_ID_START] = down; break;
                    case SDLK_RSHIFT: g_keys[RETRO_ID_SELECT] = down; break;
                    default: break;
                }
            }
        }

        SDL_GameController* hk_pad = nullptr;
        bool hk_flip = false;
        for (SDL_GameController* pad : g_pads) {
            if (!pad) continue;
            bool lf = g_flip && is_local_pad(pad);
            SDL_GameControllerButton sel_b = lf ? SDL_CONTROLLER_BUTTON_START : SDL_CONTROLLER_BUTTON_BACK;
            if (SDL_GameControllerGetButton(pad, sel_b)) {
                hk_pad = pad;
                hk_flip = lf;
                break;
            }
        }
        if (hk_pad) {
            auto hbtn = [&](SDL_GameControllerButton b) {
                return SDL_GameControllerGetButton(hk_pad, b) != 0;
            };
            const bool h_start = hbtn(hk_flip ? SDL_CONTROLLER_BUTTON_BACK : SDL_CONTROLLER_BUTTON_START);
            const bool h_l1    = hbtn(hk_flip ? SDL_CONTROLLER_BUTTON_RIGHTSHOULDER : SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
            const bool h_r1    = hbtn(hk_flip ? SDL_CONTROLLER_BUTTON_LEFTSHOULDER : SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
            const bool h_a     = hbtn(hk_flip ? SDL_CONTROLLER_BUTTON_DPAD_LEFT : SDL_CONTROLLER_BUTTON_B);
            const bool h_x     = hbtn(hk_flip ? SDL_CONTROLLER_BUTTON_DPAD_DOWN : SDL_CONTROLLER_BUTTON_X);
            const bool h_y     = hbtn(hk_flip ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_Y);
            if (h_start) {
                running = false;
            } else if (h_l1) {
                if (!hotkey_latch && retro_serialize_size && retro_serialize) {
                    size_t sz = retro_serialize_size();
                    std::vector<uint8_t> buf(sz);
                    if (sz > 0 && retro_serialize(buf.data(), sz)) {
                        save_file(state_path, buf.data(), sz);
                        g_toast_kind = 1;
                        g_toast_until = SDL_GetTicks64() + 1000;
                    }
                    hotkey_latch = true;
                }
            } else if (h_r1) {
                if (!hotkey_latch && retro_serialize_size && retro_unserialize) {
                    size_t sz = retro_serialize_size();
                    std::vector<uint8_t> buf(sz);
                    if (sz > 0 && load_file(state_path, buf.data(), sz) &&
                        retro_unserialize(buf.data(), sz)) {
                        g_toast_kind = 2;
                        g_toast_until = SDL_GetTicks64() + 1000;
                    }
                    hotkey_latch = true;
                }
            } else if (h_a) {
                if (!hotkey_latch && retro_reset) {
                    retro_reset();
                    hotkey_latch = true;
                }
            } else if (h_x) {
                if (!hotkey_latch) {
                    g_show_fps = !g_show_fps;
                    hotkey_latch = true;
                }
            } else if (h_y) {
                if (!hotkey_latch) {
                    g_scale_mode = (g_scale_mode + 1) % 3;
                    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY,
                                g_scale_mode == 2 ? "1" : "0");
                    if (g_texture) {
                        SDL_DestroyTexture(g_texture);
                        g_texture = nullptr;
                    }
                    hotkey_latch = true;
                }
            } else {
                hotkey_latch = false;
            }
        } else {
            hotkey_latch = false;
        }

        if (!running)
            break;

        retro_run();

        ++fps_frames;
        Uint64 now = SDL_GetPerformanceCounter();
        double fps_elapsed = double(now - fps_timer) / freq;
        if (fps_elapsed >= 0.5) {
            g_current_fps = int(double(fps_frames) / fps_elapsed + 0.5);
            fps_frames = 0;
            fps_timer = now;
        }
        // VSync on 60 Hz panel paces frames 1:1; guard against runaway if VSync is unavailable.
        next_frame += Uint64(frame_time * freq);
        if (next_frame > now) {
            double rem_ms = double(next_frame - now) * 1000.0 / freq;
            if (rem_ms > 5.0)
                SDL_Delay(Uint32(rem_ms - 4.0));
        } else if (double(now - next_frame) > frame_time * 2.0 * freq) {
            next_frame = now;
        }
    }

    if (retro_get_memory_data && retro_get_memory_size) {
        save_file(srm_path,
                  retro_get_memory_data(RETRO_MEMORY_SAVE_RAM),
                  retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
    }

    retro_unload_game();
    retro_deinit();
    if (g_audio_stream) SDL_FreeAudioStream(g_audio_stream);
    if (g_audio_dev) SDL_CloseAudioDevice(g_audio_dev);
    for (SDL_GameController*& pad : g_pads) {
        if (pad) SDL_GameControllerClose(pad);
        pad = nullptr;
    }
    if (g_flip_tex) SDL_DestroyTexture(g_flip_tex);
    if (g_texture) SDL_DestroyTexture(g_texture);
    if (g_renderer) SDL_DestroyRenderer(g_renderer);
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
    dlclose(lib);
    return 0;
}
