// Lightweight SDL2 GameController -> Linux uinput mouse/keyboard bridge for rlvm.
// Usage: amaori-rlvm-pad <target_pid>
#include <SDL.h>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/uinput.h>
#include <map>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
volatile sig_atomic_t g_stop = 0;
void on_sig(int) { g_stop = 1; }

void emit(int fd, __u16 type, __u16 code, __s32 value) {
    input_event ev{};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    (void)write(fd, &ev, sizeof(ev));
}

void sync_ev(int fd) { emit(fd, EV_SYN, SYN_REPORT, 0); }

int setup_uinput() {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0)
        return -1;
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_RELBIT, REL_X);
    ioctl(fd, UI_SET_RELBIT, REL_Y);
    for (int k : {BTN_LEFT, BTN_RIGHT, KEY_ESC, KEY_ENTER, KEY_UP, KEY_DOWN, KEY_LEFTCTRL})
        ioctl(fd, UI_SET_KEYBIT, k);

    uinput_user_dev dev{};
    std::strncpy(dev.name, "amaori-rlvm-pad", UINPUT_MAX_NAME_SIZE - 1);
    dev.id.bustype = BUS_USB;
    dev.id.vendor = 0x1209;
    dev.id.product = 0xaa01;
    dev.id.version = 1;
    if (write(fd, &dev, sizeof(dev)) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}
} // namespace

int main(int argc, char** argv) {
    pid_t target = (argc >= 2) ? static_cast<pid_t>(std::atoi(argv[1])) : 0;
    std::signal(SIGTERM, on_sig);
    std::signal(SIGINT, on_sig);

    int ufd = setup_uinput();
    if (ufd < 0)
        return 1;

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_GAMECONTROLLER) != 0) {
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
        return 1;
    }

    std::map<SDL_JoystickID, SDL_GameController*> pads;
    auto open_pad = [&](int idx) {
        if (!SDL_IsGameController(idx))
            return;
        if (auto* c = SDL_GameControllerOpen(idx)) {
            SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c));
            pads[id] = c;
        }
    };
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        open_pad(i);

    bool ctrl_held = false;
    bool combo_sent = false;
    bool d_up = false, d_down = false, d_left = false, d_right = false;
    int lx = 0, ly = 0, rx = 0, ry = 0;
    float frac_x = 0.0f, frac_y = 0.0f;

    while (!g_stop) {
        if (target > 0 && kill(target, 0) != 0)
            break;
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                open_pad(ev.cdevice.which);
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                if (auto it = pads.find(ev.cdevice.which); it != pads.end()) {
                    SDL_GameControllerClose(it->second);
                    pads.erase(it);
                }
            } else if (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP) {
                const int val = (ev.type == SDL_CONTROLLERBUTTONDOWN) ? 1 : 0;
                if (val == 1) {
                    if (auto it = pads.find(ev.cbutton.which); it != pads.end()) {
                        if (SDL_GameControllerGetButton(it->second, SDL_CONTROLLER_BUTTON_BACK) &&
                            SDL_GameControllerGetButton(it->second, SDL_CONTROLLER_BUTTON_START)) {
                            if (target > 0 && !combo_sent) {
                                combo_sent = true;
                                kill(target, SIGTERM);
                                usleep(500000);
                                if (kill(target, 0) == 0)
                                    kill(target, SIGKILL);
                            }
                            g_stop = 1;
                            break;
                        }
                    }
                }
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_A:             emit(ufd, EV_KEY, BTN_LEFT, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_B:             emit(ufd, EV_KEY, BTN_RIGHT, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_Y:             emit(ufd, EV_KEY, KEY_ENTER, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_X:             emit(ufd, EV_KEY, KEY_LEFTCTRL, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  emit(ufd, EV_KEY, KEY_UP, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: emit(ufd, EV_KEY, KEY_DOWN, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_BACK:          emit(ufd, EV_KEY, KEY_ESC, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_START:         emit(ufd, EV_KEY, KEY_ENTER, val); sync_ev(ufd); break;
                    case SDL_CONTROLLER_BUTTON_DPAD_UP:       d_up = val != 0; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     d_down = val != 0; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     d_left = val != 0; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    d_right = val != 0; break;
                    default: break;
                }
            } else if (ev.type == SDL_CONTROLLERAXISMOTION) {
                switch (ev.caxis.axis) {
                    case SDL_CONTROLLER_AXIS_LEFTX:  lx = ev.caxis.value; break;
                    case SDL_CONTROLLER_AXIS_LEFTY:  ly = ev.caxis.value; break;
                    case SDL_CONTROLLER_AXIS_RIGHTX: rx = ev.caxis.value; break;
                    case SDL_CONTROLLER_AXIS_RIGHTY: ry = ev.caxis.value; break;
                    case SDL_CONTROLLER_AXIS_TRIGGERLEFT: {
                        bool hold = ev.caxis.value > 12000;
                        if (hold != ctrl_held) {
                            ctrl_held = hold;
                            emit(ufd, EV_KEY, KEY_LEFTCTRL, hold ? 1 : 0);
                            sync_ev(ufd);
                        }
                        break;
                    }
                    default: break;
                }
            }
        }

        // Smooth virtual mouse movement from D-pad + either analog stick
        float vx = 0.0f, vy = 0.0f;
        if (d_left) vx -= 1.0f;
        if (d_right) vx += 1.0f;
        if (d_up) vy -= 1.0f;
        if (d_down) vy += 1.0f;
        auto stick = [](int v) -> float {
            if (v > -4000 && v < 4000) return 0.0f;
            return static_cast<float>(v) / 32767.0f;
        };
        vx += stick(lx) + stick(rx);
        vy += stick(ly) + stick(ry);
        if (vx != 0.0f || vy != 0.0f) {
            constexpr float speed = 7.0f;
            frac_x += vx * speed;
            frac_y += vy * speed;
            int dx = static_cast<int>(frac_x);
            int dy = static_cast<int>(frac_y);
            frac_x -= dx;
            frac_y -= dy;
            if (dx != 0 || dy != 0) {
                if (dx != 0) emit(ufd, EV_REL, REL_X, dx);
                if (dy != 0) emit(ufd, EV_REL, REL_Y, dy);
                sync_ev(ufd);
            }
        }
        usleep(16000);
    }

    for (auto& [_, c] : pads)
        SDL_GameControllerClose(c);
    SDL_Quit();
    ioctl(ufd, UI_DEV_DESTROY);
    close(ufd);
    return 0;
}
