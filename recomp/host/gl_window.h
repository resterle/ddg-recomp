#pragma once
#include <SDL3/SDL.h>
#include <string>
#if defined(RECOMP_GL) && !defined(__APPLE__)
#include <unistd.h>
#endif

#if defined(RECOMP_GL) && !defined(__APPLE__)
// SDL loads libGLESv2.so.2 / libEGL.so.1. On handheld firmwares those can be the wrong library:
// ArkOS (RK3326) has libEGL.so.1 as the glvnd dispatcher, which ends up in Mesa and fails on the
// Mali GPU, while libEGL.so / libGLESv2.so point at the vendor driver libMali.so. So the vendor
// driver is tried first, then the usual names; the first library that loads and has the entry
// point is passed to SDL (unless SDL_OPENGL_LIBRARY / SDL_EGL_LIBRARY are set).
static void PickGLLibraries()
{
    // Desktop sessions (X11, Wayland) have consistent libraries, and SDL's X11 GLX path needs
    // libGL, not libGLESv2: only the console (KMSDRM) handhelds need the choice below.
    if ((getenv("DISPLAY") && *getenv("DISPLAY")) || (getenv("WAYLAND_DISPLAY") && *getenv("WAYLAND_DISPLAY"))) return;
    static const char *const dirs[] = {"", "/usr/lib/aarch64-linux-gnu/", "/usr/lib64/", "/usr/lib/",
                                       "/usr/local/lib/", "/usr/lib/mali/"};
    auto pick = [&](const char *hint, std::initializer_list<const char *> names, const char *symbol) {
        if (SDL_GetHint(hint)) { fprintf(stderr, "gl: %s=%s (from environment)\n", hint, SDL_GetHint(hint)); return; }
        for (const char *dir : dirs)
            for (const char *name : names) {
                std::string path = std::string(dir) + name;
                if (*dir && access(path.c_str(), F_OK) != 0) continue;
                SDL_SharedObject *h = SDL_LoadObject(path.c_str());
                if (!h) { if (*dir) fprintf(stderr, "gl: %s: %s\n", path.c_str(), SDL_GetError()); continue; }
                bool ok = SDL_LoadFunction(h, symbol) != nullptr;
                SDL_UnloadObject(h);
                if (!ok) { fprintf(stderr, "gl: %s has no %s\n", path.c_str(), symbol); continue; }
                SDL_SetHint(hint, path.c_str());
                fprintf(stderr, "gl: %s=%s\n", hint, path.c_str());
                return;
            }
        fprintf(stderr, "gl: no library with %s found\n", symbol);
    };
    pick(SDL_HINT_OPENGL_LIBRARY, {"libMali.so", "libmali.so", "libmali.so.1", "libGLESv2.so.2", "libGLESv2.so"},
         "glDrawArrays");
    pick(SDL_HINT_EGL_LIBRARY, {"libMali.so", "libmali.so", "libmali.so.1", "libEGL.so.1", "libEGL.so"},
         "eglChooseConfig");
}
#endif

static inline SDL_WindowFlags RendererWindowFlags()
{
    SDL_WindowFlags wflags = 0;
#ifdef RECOMP_GL
    // GraphicGL.cpp: OpenGL ES 3.0 (desktop GL 3.3 core on macOS, for testing)
#ifdef __APPLE__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);      // the scene has its own depth buffer
    wflags |= SDL_WINDOW_OPENGL;
#ifndef __APPLE__
    PickGLLibraries();
#endif
#endif
    return wflags;
}
