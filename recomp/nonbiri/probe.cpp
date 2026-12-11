// Linux host boundaries for the Ryojohen startup probe.
#include "host/runtime.h"
#include "Graphic.h"
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

extern "C" int rt_init(const char *exe, const char *game_dir);
static SDL_Window *window;

static constexpr uint32_t guestHwnd = 0x4b3bcc;
static constexpr uint32_t guestWidth = 0x4b2120, guestHeight = 0x4b2124;

extern "C" void probe_window(void)
{
    window = SDL_CreateWindow("Ryojohen startup probe", RD32(guestWidth), RD32(guestHeight), 0);
    if (!window) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        exit(1);
    }
    WR32(0x4b3bc8, ARG(0));  // hInstance
    WR32(guestHwnd, SDL_GetWindowID(window));
    RT_RETURN(1, 0);
}

static void check_window_argument(uint32_t returnAddress)
{
    uint32_t hwnd = ARG(0);
    if (RD32(R.esp) != returnAddress || !window || !hwnd || hwnd != RD32(guestHwnd) ||
        SDL_GetWindowFromID(hwnd) != window) {
        RT_Fatal("unexpected window or return address", RD32(R.esp));
    }
}

extern "C" void probe_graphics(void)
{
    check_window_argument(0x406e82);
    auto &config = CGraphic::m_Config;
    config.windowed = 1;  // keep the diagnostic in its own window
    config.scrwidth = RD32(guestWidth);
    config.scrheight = RD32(guestHeight);
    config.texformat = RD32(0x4b2134);
    config.texmodulate = RD32(0x4b2138);
    config.texsize = RD32(0x4b213c);
    config.texpack = 0;
    config.crop = 0;

    if (!CGraphic::Init(window)) {
        fprintf(stderr, "CGraphic::Init failed: %s\n", CGraphic::GetLastError());
        exit(1);
    }
    // Nonbiri's slot layout differs from FINAL's. Mirror only the two fields
    // its original initialization loop writes. GPU resources live on the host.
    for (uint32_t i = 0; i < CGraphic::kMaxTextures; ++i) {
        uint32_t slot = 0x5a5b98 + i * 24;
        WR32(slot, 0);
        WR32(slot + 20, CGraphic::kNoPalette);
    }

    uint32_t before = CGraphic::GetDebugStats().presentedFrames;
    if (!CGraphic::BeginFrame() ||
        !CGraphic::Clear(d3d::CLEAR_TARGET | d3d::CLEAR_ZBUFFER, 0xff28649c, 1.0f) ||
        !CGraphic::EndFrame() || CGraphic::GetDebugStats().presentedFrames == before) {
        fprintf(stderr, "Diagnostic frame did not reach the swapchain: %s\n", CGraphic::GetLastError());
        exit(1);
    }
    if (!SDL_WaitForGPUIdle(CGraphic::GetDevice())) {
        fprintf(stderr, "GPU wait failed: %s\n", SDL_GetError());
        exit(1);
    }
    WR32(0x6077d0, 0);  // last graphics HRESULT, S_OK
    printf("CGraphic::Init hwnd=%08x: presented %dx%d diagnostic frame\n",
           ARG(0), config.scrwidth, config.scrheight);
    RT_RETURN(1, 0);  // cdecl: WinMain removes the HWND
}

extern "C" void probe_input(void)
{
    check_window_argument(0x406f18);
    const uint32_t device = RD32(0x6065ac), buffer = RD32(0x6065b0);
    if (!device || !buffer || RD32(0x6077d0) != 0)
        RT_Fatal("CSound::Init returned without its device and buffer", 0x4088c0);
    for (uint32_t addr = 0x606590; addr <= 0x6065a0; addr += 8) {
        if (!rt_thread_from_handle(RD32(addr)) || !RD32(addr + 4))
            RT_Fatal("missing sound worker handle or thread ID", addr);
    }
    printf("CInput::Init at 004053e0: return=%08x hwnd=%08x sound device=%08x buffer=%08x\n",
           RD32(R.esp), ARG(0), device, buffer);
    rt_call(0x408c50, 0, nullptr);  // CSound::Term posts WM_QUIT and waits for the workers
    if (RD32(0x6065ac) || RD32(0x6065b0))
        RT_Fatal("CSound::Term did not release its device and buffer", 0x408c50);
    puts("CSound::Term returned after shutting down three sound workers");
    CGraphic::Term();
    SDL_DestroyWindow(window);
    fflush(nullptr);
    _Exit(0);  // the process owns the detached DirectSound mixer
}

// The headless host exposes the local game directory on a single fixed drive.
static void logical_drives(void)
{
    if (ARG(0) < 5 || !ARG(1)) RT_RETURN(5, 8);
    memcpy(MEM + ARG(1), "C:\\\0", 5);
    RT_RETURN(4, 8);
}

static void drive_type(void) { RT_RETURN(3, 4); }

extern "C" RecompFn probe_extra_import(const char *name)
{
    if (!strcasecmp(name, "KERNEL32.DLL!GetLogicalDriveStringsA")) return logical_drives;
    if (!strcasecmp(name, "KERNEL32.DLL!GetDriveTypeA")) return drive_type;
    return rt_import_sound(name);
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
    fprintf(stderr, "guest returned before CInput::Init\n");
    return 1;
}
