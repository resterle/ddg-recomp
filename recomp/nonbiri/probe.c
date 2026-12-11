// Linux host boundaries for the Ryojohen startup probe.
#include "host/runtime.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

int rt_init(const char *exe, const char *game_dir);
static SDL_Window *window;

void probe_window(void)
{
    window = SDL_CreateWindow("Ryojohen startup probe", 640, 480, SDL_WINDOW_HIDDEN);
    if (!window) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        exit(1);
    }
    WR32(0x4b3bc8, ARG(0));  // hInstance
    WR32(0x4b3bcc, SDL_GetWindowID(window));
    RT_RETURN(1, 0);
}

void probe_graphics(void)
{
    uint32_t hwnd = ARG(0);
    uint32_t caller = RD32(R.esp);
    if (caller != 0x406e82 || !hwnd || hwnd != RD32(0x4b3bcc) ||
        SDL_GetWindowFromID(hwnd) != window) {
        RT_Fatal("unexpected CGraphic::Init call", caller);
    }
    printf("CGraphic::Init at 00401e90: return=%08x hwnd=%08x windowed=%u size=%ux%u\n",
           caller, hwnd, RD32(0x4b2118), RD32(0x4b2120), RD32(0x4b2124));
    SDL_DestroyWindow(window);
    SDL_Quit();
    exit(0);
}

// The headless host exposes the local game directory on a single fixed drive.
static void logical_drives(void)
{
    if (ARG(0) < 5 || !ARG(1)) RT_RETURN(5, 8);
    memcpy(MEM + ARG(1), "C:\\\0", 5);
    RT_RETURN(4, 8);
}

static void drive_type(void) { RT_RETURN(3, 4); }

RecompFn probe_extra_import(const char *name)
{
    if (!strcasecmp(name, "KERNEL32.DLL!GetLogicalDriveStringsA")) return logical_drives;
    if (!strcasecmp(name, "KERNEL32.DLL!GetDriveTypeA")) return drive_type;
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s nonbiri.exe game-directory\n", argv[0]);
        return 2;
    }
    if (!rt_init(argv[1], argv[2])) return 1;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    rt_install_crash_handler();
    rt_call(0x4929b7, 0, NULL);
    fprintf(stderr, "guest returned before CGraphic::Init\n");
    return 1;
}
