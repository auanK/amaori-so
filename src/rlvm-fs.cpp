// Force KMSDRM fullscreen + OpenGL ES 2.0 EGL profile for sdl12-compat + gl4es on Mali Bifrost.
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

using create_win_t = void* (*)(const char*, int, int, int, int, uint32_t);
using gl_attr_t = int (*)(int, int);
static create_win_t g_real_create_win = nullptr;
static gl_attr_t g_real_gl_attr = nullptr;

static void* hooked_create_win(const char* title, int x, int y, int, int, uint32_t flags) {
    if (g_real_gl_attr) {
        g_real_gl_attr(17, 2); // SDL_GL_CONTEXT_MAJOR_VERSION = 2
        g_real_gl_attr(18, 0); // SDL_GL_CONTEXT_MINOR_VERSION = 0
        g_real_gl_attr(21, 4); // SDL_GL_CONTEXT_PROFILE_MASK = SDL_GL_CONTEXT_PROFILE_ES
    }
    return g_real_create_win(title, x, y, 640, 480, (flags & 0x0003u) | 0x0003u);
}

extern "C" void* dlsym(void* handle, const char* symbol) {
    using dlsym_t = void* (*)(void*, const char*);
    static dlsym_t real_dlsym = nullptr;
    if (!real_dlsym)
        real_dlsym = reinterpret_cast<dlsym_t>(dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.17"));
    if (!real_dlsym)
        return nullptr;
    void* res = real_dlsym(handle, symbol);
    if (!res)
        return nullptr;
    if (strcmp(symbol, "SDL_CreateWindow") == 0) {
        g_real_create_win = reinterpret_cast<create_win_t>(res);
        return reinterpret_cast<void*>(hooked_create_win);
    }
    if (strcmp(symbol, "SDL_GL_SetAttribute") == 0)
        g_real_gl_attr = reinterpret_cast<gl_attr_t>(res);
    return res;
}
