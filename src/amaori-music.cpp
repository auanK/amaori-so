#include <SDL.h>
#include <SDL_image.h>
#include <SDL_mixer.h>
#include <SDL_ttf.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {
constexpr int W = 640, H = 480;
constexpr const char* kKeepAwake = "/run/amaori-music-playing";
constexpr const char* kBrightPath = "/sys/class/backlight/backlight/brightness";

void set_keep_awake(bool active) {
    if (active) {
        std::ofstream f(kKeepAwake);
        f << "1\n";
    } else {
        std::remove(kKeepAwake);
    }
}

bool is_screen_off() {
    if (FILE* f = std::fopen(kBrightPath, "r")) {
        int v = 1;
        if (std::fscanf(f, "%d", &v) != 1)
            v = 1;
        std::fclose(f);
        return v == 0;
    }
    return false;
}

bool is_audio(const fs::path& p) {
    auto ext = p.extension().string();
    for (char& c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".mp3" || ext == ".ogg" || ext == ".flac" || ext == ".wav";
}

struct Entry {
    enum class Kind { Parent, Dir, Track };
    Kind kind;
    std::string label;
    fs::path path;
};

std::vector<Entry> list_dir(const fs::path& root, const fs::path& dir) {
    std::vector<Entry> out, dirs, tracks;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (dir != root && dir.has_parent_path())
        out.push_back({Entry::Kind::Parent, "..", dir.parent_path()});
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        auto u8 = it->path().filename().u8string();
        std::string name(u8.begin(), u8.end());
        if (name.empty() || name[0] == '.')
            continue;
        std::error_code st;
        if (it->is_directory(st)) {
            dirs.push_back({Entry::Kind::Dir, name, it->path()});
        } else if (it->is_regular_file(st) && is_audio(it->path())) {
            auto s8 = it->path().stem().u8string();
            tracks.push_back({Entry::Kind::Track, std::string(s8.begin(), s8.end()), it->path()});
        }
    }
    auto by_label = [](const Entry& a, const Entry& b) { return a.label < b.label; };
    std::ranges::sort(dirs, by_label);
    std::ranges::sort(tracks, by_label);
    out.insert(out.end(), dirs.begin(), dirs.end());
    out.insert(out.end(), tracks.begin(), tracks.end());
    return out;
}

fs::path find_cover(const fs::path& track_dir, const fs::path& root) {
    static constexpr const char* names[] = {
        "Cover.jpg", "cover.jpg", "Cover.png", "cover.png",
        "Folder.jpg", "folder.jpg", "front.jpg", "Front.jpg",
    };
    std::error_code ec;
    fs::path dir = track_dir;
    for (int up = 0; up < 2; ++up) {
        for (const char* n : names) {
            fs::path p = dir / n;
            if (fs::is_regular_file(p, ec))
                return p;
        }
        if (dir == root || !dir.has_parent_path())
            break;
        dir = dir.parent_path();
    }
    return {};
}

SDL_Texture* load_thumb(SDL_Renderer* ren, const fs::path& file, int sz) {
    if (file.empty())
        return nullptr;
    auto u8 = file.u8string();
    SDL_Surface* img = IMG_Load(reinterpret_cast<const char*>(u8.c_str()));
    if (!img)
        return nullptr;
    if (img->format->format != SDL_PIXELFORMAT_RGBA32) {
        SDL_Surface* conv = SDL_ConvertSurfaceFormat(img, SDL_PIXELFORMAT_RGBA32, 0);
        SDL_FreeSurface(img);
        img = conv;
        if (!img)
            return nullptr;
    }
    int side = std::min(img->w, img->h);
    SDL_Rect crop{(img->w - side) / 2, (img->h - side) / 2, side, side};
    SDL_Surface* small = SDL_CreateRGBSurfaceWithFormat(0, sz, sz, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture* tex = nullptr;
    if (small) {
        if (SDL_SoftStretchLinear(img, &crop, small, nullptr) == 0)
            tex = SDL_CreateTextureFromSurface(ren, small);
        SDL_FreeSurface(small);
    }
    SDL_FreeSurface(img);
    return tex;
}

void draw_box(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_Rect rc{x, y, w, h};
    SDL_RenderFillRect(r, &rc);
}

SDL_Texture* load_lucide(SDL_Renderer* ren, const std::string& name, int sz) {
    std::ifstream file("/opt/amaori/assets/icons/lucide/" + name + ".svg");
    if (!file)
        return nullptr;
    std::string svg(std::istreambuf_iterator<char>{file}, {});
    constexpr std::string_view token = "currentColor";
    for (auto pos = svg.find(token); pos != std::string::npos;
         pos = svg.find(token))
        svg.replace(pos, token.size(), "#ffffff");
    SDL_RWops* rw = SDL_RWFromConstMem(svg.data(), int(svg.size()));
    if (!rw)
        return nullptr;
    SDL_Surface* surf = IMG_LoadSizedSVG_RW(rw, sz, sz);
    SDL_RWclose(rw);
    if (!surf)
        return nullptr;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
    SDL_FreeSurface(surf);
    return tex;
}

void draw_icon(SDL_Renderer* r, SDL_Texture* tex, int x, int y, int sz, SDL_Color c) {
    if (!tex)
        return;
    SDL_SetTextureColorMod(tex, c.r, c.g, c.b);
    SDL_Rect dst{x, y, sz, sz};
    SDL_RenderCopy(r, tex, nullptr, &dst);
}

void draw_text(SDL_Renderer* r, TTF_Font* f, const std::string& s,
               int x, int y, int maxw, SDL_Color c, int align = -1) {
    if (s.empty() || !f || maxw <= 0)
        return;
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), c);
    if (!surf)
        return;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
    if (tex) {
        SDL_Rect src{0, 0, std::min(surf->w, maxw), surf->h};
        int dx = x;
        if (align == 0) dx = x + (maxw - src.w) / 2;
        else if (align == 1) dx = x + (maxw - src.w);
        SDL_Rect dst{dx, y, src.w, src.h};
        SDL_RenderCopy(r, tex, &src, &dst);
        SDL_DestroyTexture(tex);
    }
    SDL_FreeSurface(surf);
}
} // namespace

int main(int argc, char** argv) {
    fs::path target = (argc >= 2) ? argv[1] : "/data/music";
    std::error_code ec;
    bool direct_file = fs::is_regular_file(target, ec);
    fs::path root = direct_file ? target.parent_path() : target;
    fs::create_directories(root, ec);
    if (auto c = fs::weakly_canonical(root, ec); !ec)
        root = c;
    fs::path cur_dir = root;

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0)
        return 1;
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG);
    if (TTF_Init() != 0)
        return 1;
    if (Mix_OpenAudio(48000, MIX_DEFAULT_FORMAT, 2, 2048) != 0)
        return 1;
    Mix_Init(MIX_INIT_MP3 | MIX_INIT_OGG | MIX_INIT_FLAC);

    SDL_Window* win = SDL_CreateWindow("Music", SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED, W, H, 0);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, 0);
    SDL_RenderSetLogicalSize(ren, W, H);
    SDL_ShowCursor(SDL_DISABLE);

    const char* f_jp = "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf";
    const char* f_en = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    auto open_font = [&](int sz) {
        TTF_Font* f = TTF_OpenFont(f_jp, sz);
        return f ? f : TTF_OpenFont(f_en, sz);
    };
    TTF_Font* f_head = open_font(19);
    TTF_Font* f_body = open_font(16);
    TTF_Font* f_small = open_font(13);

    std::map<std::string, SDL_Texture*> icons;
    for (auto name : {"music", "folder", "corner-left-up", "play", "pause", "repeat-1"})
        icons[name] = load_lucide(ren, name, 18);
    SDL_Texture* ic_disc = load_lucide(ren, "disc", 40);

    auto entries = list_dir(root, cur_dir);
    int selected = 0, top = 0;

    std::vector<fs::path> playlist;
    int playing = -1;
    bool paused = false;
    bool repeat_one = false;
    bool flip = (std::getenv("AMAORI_FLIP") && std::string(std::getenv("AMAORI_FLIP")) == "1");
    SDL_Texture* flip_tex = nullptr;
    if (flip) {
        flip_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, W, H);
        if (flip_tex)
            SDL_SetTextureBlendMode(flip_tex, SDL_BLENDMODE_NONE);
    }
    double elapsed_base = 0.0;
    Uint64 started_ms = 0, paused_ms = 0;
    Mix_Music* mus = nullptr;
    SDL_Texture* cover_tex = nullptr;
    fs::path cover_path;
    SDL_GameController* pad = nullptr;

    auto update_cover = [&](const fs::path& track) {
        fs::path next_cover = find_cover(track.parent_path(), root);
        if (next_cover == cover_path)
            return;
        if (cover_tex) {
            SDL_DestroyTexture(cover_tex);
            cover_tex = nullptr;
        }
        cover_path = next_cover;
        if (!cover_path.empty())
            cover_tex = load_thumb(ren, cover_path, 84);
    };

    auto play_idx = [&](int idx) {
        if (idx < 0 || idx >= int(playlist.size()))
            return;
        Mix_HaltMusic();
        if (mus) {
            Mix_FreeMusic(mus);
            mus = nullptr;
        }
        auto u8 = playlist[idx].u8string();
        mus = Mix_LoadMUS(reinterpret_cast<const char*>(u8.c_str()));
        if (mus && Mix_PlayMusic(mus, 1) == 0) {
            playing = idx;
            paused = false;
            elapsed_base = 0.0;
            started_ms = SDL_GetTicks64();
            set_keep_awake(true);
            update_cover(playlist[idx]);
        } else {
            playing = -1;
            set_keep_awake(false);
        }
    };

    auto start_from_current_dir = [&](const fs::path& track) {
        playlist.clear();
        int idx = -1;
        for (const auto& e : entries) {
            if (e.kind == Entry::Kind::Track) {
                if (e.path == track)
                    idx = int(playlist.size());
                playlist.push_back(e.path);
            }
        }
        if (idx >= 0)
            play_idx(idx);
    };

    auto open_dir = [&](const fs::path& next_dir, const fs::path& focus = {}) {
        cur_dir = next_dir;
        entries = list_dir(root, cur_dir);
        selected = 0;
        top = 0;
        if (!focus.empty()) {
            for (int i = 0; i < int(entries.size()); ++i) {
                if (entries[i].path == focus) {
                    selected = i;
                    if (selected >= 8)
                        top = selected - 7;
                    break;
                }
            }
        }
    };

    if (direct_file) {
        if (auto c = fs::weakly_canonical(target, ec); !ec)
            target = c;
        start_from_current_dir(target);
        for (int i = 0; i < int(entries.size()); ++i) {
            if (entries[i].path == target) {
                selected = i;
                if (selected >= 8) top = selected - 7;
                break;
            }
        }
    }

    const SDL_Color bg{18, 20, 26, 255}, card{28, 32, 42, 255},
        accent{230, 178, 92, 255}, fg{240, 240, 244, 255},
        muted{155, 165, 180, 255}, dark{18, 20, 26, 255};

    bool running = true;
    bool was_screen_off = false;
    int dirty = 3;
    Uint64 last_sec = 0;
    constexpr int visible = 8;

    while (running) {
        if (playing >= 0 && !paused && !Mix_PlayingMusic()) {
            if (!playlist.empty()) {
                int next = repeat_one ? playing : (playing + 1) % int(playlist.size());
                play_idx(next);
                dirty = 3;
            }
        }
        const bool screen_off = is_screen_off();
        if (was_screen_off && !screen_off)
            dirty = 3;
        was_screen_off = screen_off;

        Uint64 now = SDL_GetTicks64();
        if (!screen_off && playing >= 0 && !paused && now / 1000 != last_sec) {
            last_sec = now / 1000;
            dirty = 3;
        }

        if (!screen_off && dirty > 0) {
            if (flip && flip_tex)
                SDL_SetRenderTarget(ren, flip_tex);
            draw_box(ren, 0, 0, W, H, bg);
            draw_box(ren, 0, 0, W, 44, card);
            draw_icon(ren, icons["music"], 18, 13, 18, accent);
            draw_text(ren, f_head, "Music Player", 44, 11, 200, fg);
            std::string rel = (cur_dir == root)
                                  ? "/data/music"
                                  : cur_dir.lexically_relative(root).generic_string();
            draw_text(ren, f_small, rel, 220, 15, 402, muted, 1);

            if (entries.empty()) {
                draw_text(ren, f_head, "No audio files found", 20, 186, W - 40, fg, 0);
                draw_text(ren, f_body, "Add albums or .mp3 / .ogg / .flac / .wav to /data/music",
                          20, 222, W - 40, muted, 0);
            } else {
                const fs::path cur_playing =
                    (playing >= 0 && playing < int(playlist.size())) ? playlist[playing] : fs::path{};
                int end = std::min(int(entries.size()), top + visible);
                for (int i = top; i < end; ++i) {
                    int y = 54 + (i - top) * 38;
                    bool sel = (i == selected);
                    if (sel) draw_box(ren, 16, y, W - 32, 34, accent);
                    const auto& e = entries[i];
                    const char* ic_name = "music";
                    if (e.kind == Entry::Kind::Parent) ic_name = "corner-left-up";
                    else if (e.kind == Entry::Kind::Dir) ic_name = "folder";
                    else if (e.path == cur_playing) ic_name = paused ? "pause" : "play";
                    SDL_Color ic_col = sel ? dark : (e.kind == Entry::Kind::Dir || e.path == cur_playing ? accent : muted);
                    SDL_Color tx_col = sel ? dark : (e.kind == Entry::Kind::Dir ? accent : fg);
                    draw_icon(ren, icons[ic_name], 26, y + 8, 18, ic_col);
                    draw_text(ren, f_body, e.label, 52, y + 7, W - 76, tx_col);
                }
            }

            // Now playing bar
            draw_box(ren, 0, 366, W, 114, card);
            draw_box(ren, 0, 366, W, 2, accent);
            constexpr int tx = 114;
            if (cover_tex) {
                SDL_Rect dst{16, 381, 84, 84};
                SDL_RenderCopy(ren, cover_tex, nullptr, &dst);
            } else {
                draw_box(ren, 16, 381, 84, 84, bg);
                draw_icon(ren, ic_disc, 38, 403, 40, playing >= 0 ? accent : muted);
            }
            if (playing >= 0 && playing < int(playlist.size())) {
                double cur_sec = elapsed_base + double((paused ? paused_ms : now) - started_ms) / 1000.0;
                unsigned long long el = static_cast<unsigned long long>(std::max(0.0, cur_sec));
                char tbuf[32];
                std::snprintf(tbuf, sizeof(tbuf), "%02llu:%02llu", el / 60, el % 60);
                auto s8 = playlist[playing].stem().u8string();
                std::string tname(s8.begin(), s8.end());
                auto a8 = playlist[playing].parent_path().filename().u8string();
                std::string album(a8.begin(), a8.end());
                draw_text(ren, f_body, tname, tx, 382, W - tx - 16, fg);
                draw_icon(ren, icons[paused ? "pause" : "play"], tx, 412, 16, accent);
                std::string status = std::string(tbuf) + "  ·  " + album;
                draw_text(ren, f_small, status, tx + 22, 413, W - tx - (repeat_one ? 64 : 38), accent);
                if (repeat_one)
                    draw_icon(ren, icons["repeat-1"], W - 36, 411, 18, accent);
            } else {
                draw_text(ren, f_body, "Stopped", tx, 392, W - tx - 16, muted);
            }
            draw_text(ren, f_small,
                      "B Open/Play  ·  ←/→ Seek  ·  L1/R1 Track  ·  X Repeat  ·  Y Stop  ·  A Back",
                      tx, 446, W - tx - 16, muted);
            if (flip && flip_tex) {
                SDL_SetRenderTarget(ren, nullptr);
                SDL_RenderCopyEx(ren, flip_tex, nullptr, nullptr, 180.0, nullptr, SDL_FLIP_NONE);
            }
            SDL_RenderPresent(ren);
            --dirty;
        }

        SDL_Event ev;
        int wait_ms = screen_off ? 500 : (dirty > 0 ? 14 : 250);
        if (!SDL_WaitEventTimeout(&ev, wait_ms))
            continue;
        do {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                if (!pad) pad = SDL_GameControllerOpen(ev.cdevice.which);
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                if (pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) == ev.cdevice.which) {
                    SDL_GameControllerClose(pad);
                    pad = nullptr;
                }
            } else if (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_KEYDOWN) {
                auto move = [&](int d) {
                    if (entries.empty()) return;
                    selected = std::clamp(selected + d, 0, int(entries.size()) - 1);
                    if (selected < top) top = selected;
                    else if (selected >= top + visible) top = selected - visible + 1;
                };
                if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                    if (pad &&
                        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_BACK) &&
                        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_START)) {
                        running = false;
                        break;
                    }
                    if (screen_off)
                        continue; // Ignore pocket presses while screen is off
                    Uint8 btn = ev.cbutton.button;
                    if (flip) {
                        SDL_GameController* src = SDL_GameControllerFromInstanceID(ev.cbutton.which);
                        const char* name = src ? SDL_GameControllerName(src) : nullptr;
                        if (name && std::strstr(name, "GO-Super") != nullptr) {
                            switch (btn) {
                                case SDL_CONTROLLER_BUTTON_DPAD_UP:       btn = SDL_CONTROLLER_BUTTON_A; break;
                                case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     btn = SDL_CONTROLLER_BUTTON_X; break;
                                case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     btn = SDL_CONTROLLER_BUTTON_B; break;
                                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    btn = SDL_CONTROLLER_BUTTON_Y; break;
                                case SDL_CONTROLLER_BUTTON_A:             btn = SDL_CONTROLLER_BUTTON_DPAD_UP; break;
                                case SDL_CONTROLLER_BUTTON_X:             btn = SDL_CONTROLLER_BUTTON_DPAD_DOWN; break;
                                case SDL_CONTROLLER_BUTTON_B:             btn = SDL_CONTROLLER_BUTTON_DPAD_LEFT; break;
                                case SDL_CONTROLLER_BUTTON_Y:             btn = SDL_CONTROLLER_BUTTON_DPAD_RIGHT; break;
                                case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  btn = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER; break;
                                case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: btn = SDL_CONTROLLER_BUTTON_LEFTSHOULDER; break;
                                default: break;
                            }
                        }
                    }
                    switch (btn) {
                        case SDL_CONTROLLER_BUTTON_DPAD_UP: move(-1); break;
                        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: move(1); break;
                        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
                        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
                            if (playing >= 0) {
                                Uint64 t = paused ? paused_ms : SDL_GetTicks64();
                                double pos = elapsed_base + double(t - started_ms) / 1000.0;
                                pos = std::max(0.0, pos + (btn == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? 10.0 : -10.0));
                                if (Mix_SetMusicPosition(pos) == 0) {
                                    elapsed_base = pos;
                                    started_ms = t;
                                }
                            }
                            break;
                        case SDL_CONTROLLER_BUTTON_A: // Physical B (Confirm)
                            if (!entries.empty()) {
                                const auto e = entries[selected];
                                if (e.kind == Entry::Kind::Parent) {
                                    open_dir(e.path, cur_dir);
                                } else if (e.kind == Entry::Kind::Dir) {
                                    open_dir(e.path);
                                } else {
                                    if (playing >= 0 && playing < int(playlist.size()) &&
                                        playlist[playing] == e.path) {
                                        if (paused) {
                                            Mix_ResumeMusic();
                                            started_ms += (SDL_GetTicks64() - paused_ms);
                                            paused = false;
                                            set_keep_awake(true);
                                        } else {
                                            Mix_PauseMusic();
                                            paused_ms = SDL_GetTicks64();
                                            paused = true;
                                            set_keep_awake(false);
                                        }
                                    } else {
                                        start_from_current_dir(e.path);
                                    }
                                }
                            }
                            break;
                        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
                            if (!playlist.empty()) {
                                int prev = (playing > 0 ? playing - 1 : int(playlist.size()) - 1);
                                play_idx(prev);
                            }
                            break;
                        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
                            if (!playlist.empty()) {
                                int next = (playing >= 0 ? (playing + 1) % int(playlist.size()) : 0);
                                play_idx(next);
                            }
                            break;
                        case SDL_CONTROLLER_BUTTON_X:
                            repeat_one = !repeat_one;
                            break;
                        case SDL_CONTROLLER_BUTTON_Y:
                            Mix_HaltMusic();
                            playing = -1;
                            paused = false;
                            set_keep_awake(false);
                            break;
                        case SDL_CONTROLLER_BUTTON_B: // Physical A (Back)
                            if (cur_dir != root && cur_dir.has_parent_path()) {
                                open_dir(cur_dir.parent_path(), cur_dir);
                            } else {
                                running = false;
                            }
                            break;
                        default: break;
                    }
                } else {
                    if (ev.key.keysym.sym == SDLK_ESCAPE) running = false;
                    else if (ev.key.keysym.sym == SDLK_UP) move(-1);
                    else if (ev.key.keysym.sym == SDLK_DOWN) move(1);
                }
                dirty = 3;
            }
        } while (running && SDL_PollEvent(&ev));
    }

    set_keep_awake(false);
    Mix_HaltMusic();
    if (mus) Mix_FreeMusic(mus);
    if (cover_tex) SDL_DestroyTexture(cover_tex);
    if (flip_tex) SDL_DestroyTexture(flip_tex);
    if (ic_disc) SDL_DestroyTexture(ic_disc);
    for (auto& [k, t] : icons) if (t) SDL_DestroyTexture(t);
    if (pad) SDL_GameControllerClose(pad);
    if (f_head) TTF_CloseFont(f_head);
    if (f_body) TTF_CloseFont(f_body);
    if (f_small) TTF_CloseFont(f_small);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    Mix_CloseAudio();
    Mix_Quit();
    TTF_Quit();
    IMG_Quit();
    SDL_Quit();
    return 0;
}
