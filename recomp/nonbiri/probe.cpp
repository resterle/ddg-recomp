// SDL host for Densha de GO! Ryojohen.
#include "host/runtime.h"
#include "Graphic.h"
#include "host/keyboard.h"
#include <stdio.h>
#include <stdlib.h>
#include "host/launcher.h"
#include "host/overlay.h"
#ifdef _WIN32
extern "C" void rt_win_init(void);
#endif

extern "C" int rt_init(const char *exe, const char *game_dir);
static SDL_Window *window;
void init_guest_renderer(float aspectX);
void request_snapshot();
static LauncherSettings settings;
static std::string preferences;
static unsigned drawInterval = 1;
static bool late;

static void apply_options(const OverlayOptions &options)
{
    int fps = options.maxfps;
    drawInterval = fps > 0 && fps < 60 ? SDL_clamp((60 + fps / 2) / fps, 1, 6) : 1;
    CGraphic::SetFpsCounter(options.fpsCounter);
}

static constexpr uint32_t guestHwnd = 0x4b3bcc;
static constexpr uint32_t guestWidth = 0x4b2120, guestHeight = 0x4b2124;

extern "C" void N_probe_window(void)
{
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef RECOMP_GL
    flags |= SDL_WINDOW_OPENGL;
#ifdef __APPLE__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#endif
    WR32(guestWidth, settings.scrWidth);
    WR32(guestHeight, settings.scrHeight);
    window = SDL_CreateWindow("Densha de GO! Ryojohen", settings.scrWidth, settings.scrHeight, flags);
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

extern "C" void N_probe_graphics(void)
{
    check_window_argument(0x406e82);
    auto &config = CGraphic::m_Config;
    config.texformat = RD32(0x4b2134);
    config.texmodulate = RD32(0x4b2138);
    config.texsize = RD32(0x4b213c);
    CGraphic::LoadConfig(0, nullptr, preferences.c_str());
    config.scrwidth = settings.scrWidth;
    config.scrheight = settings.scrHeight;
    // Keep the tram controls and speedometer inside the visible area.
    config.cropX = 12;
    config.cropY = 8;
    config.windowed = 1;
    config.crop = settings.crop;
    if (settings.fullscreen) SDL_SetWindowFullscreen(window, true);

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

    float aspect = settings.aspect > 0 ? settings.aspect : 4.0f * config.scrheight / (3.0f * config.scrwidth);
    init_guest_renderer(aspect);
    OverlayHost overlay{};
    overlay.current.scrWidth = config.scrwidth;
    overlay.current.scrHeight = config.scrheight;
    overlay.current.maxfps = settings.maxfps;
    overlay.current.fpsCounter = settings.fpsCounter;
    overlay.iniPath = preferences + "/graphics.ini";
    overlay.apply = apply_options;
    apply_options(overlay.current);
    OverlayInit(overlay);
    WR32(0x6077d0, 0);
    RT_RETURN(1, 0);  // cdecl: WinMain removes the HWND
}

// The movie task waits on its caller-owned completion flag, then tests the
// DirectShow object. A completed open with a null object takes its skip path.
extern "C" void N_open_movie(void)
{
    WR32(0x605df4, 0);
    if (ARG(1)) WR32(ARG(1), 1);
    RT_RETURN(0, 0);
}

extern "C" uint8_t g_asyncKeys[256];

// The SDL loop paces each guest tick. The original flip path asks whether to draw it.
extern "C" void N_frame_due(void)
{
    static unsigned elapsed, skipped;
    if (++elapsed < drawInterval) RT_RETURN(0, 0);
    if (late && skipped < (unsigned)settings.frameskip) {
        ++skipped;
        RT_RETURN(0, 0);
    }
    elapsed = skipped = 0;
    RT_RETURN(1, 0);
}

extern "C" void N_game_loop(void)
{
    const char *speed = getenv("RECOMP_TICK_HZ");
    double hz = speed ? atof(speed) : 60.0;
    uint64_t period = hz > 0 ? (uint64_t)(1e9 / hz) : 0;
    uint64_t nextTick = SDL_GetTicksNS();
    uint64_t tick = 0;
    const char *limit = getenv("RECOMP_EXIT_AFTER");
    bool lastShot = false;
    for (;;) {
        if (limit && tick >= atof(limit) * 60) break;
        SDL_Event event;
        bool quit = false;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) quit = true;
            if (event.type == SDL_EVENT_GAMEPAD_ADDED) SDL_OpenGamepad(event.gdevice.which);
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                if (auto *pad = SDL_GetGamepadFromID(event.gdevice.which)) SDL_CloseGamepad(pad);
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                (event.key.scancode == SDL_SCANCODE_F11 ||
                 (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT))))
                SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
        }
        if (quit) break;
        int count;
        const bool *keys = SDL_GetKeyboardState(&count);
        memset(g_asyncKeys, 0, 256);
        for (int scan = 0; scan < count; ++scan) {
            uint8_t vk = VirtualKey((SDL_Scancode)scan);
            if (vk && keys[scan]) g_asyncKeys[vk] = 0x80;
        }
        bool menu = false, shot = false;
        if (GamepadKeys(g_asyncKeys, &menu, shot, true)) break;
        ApplyScriptedKeys(g_asyncKeys, tick++ * 1000 / 60);
        if (shot || (g_asyncKeys[0x7b] && !lastShot)) request_snapshot();
        lastShot = g_asyncKeys[0x7b] != 0;
        OverlayUpdate(g_asyncKeys, menu || g_asyncKeys[0x79]);
        memcpy(MEM + 0x605c70, g_asyncKeys, 256);
        rt_call(0x414ef0, 0, nullptr);
        CGraphic::PresentPending();
        rt_leave();
        nextTick += period;
        uint64_t now = SDL_GetTicksNS();
        if (nextTick > now) SDL_DelayNS(nextTick - now);
        late = period && now > nextTick + period;
        if (now > nextTick + period * (settings.frameskip + 1)) nextTick = now;
        rt_enter();
    }
    rt_call(0x401470, 0, nullptr);  // stop the guest file worker
    rt_call(0x405540, 0, nullptr);  // release input devices
    rt_call(0x408c50, 0, nullptr);  // CSound::Term posts WM_QUIT and waits for the workers
    if (RD32(0x6065ac) || RD32(0x6065b0))
        RT_Fatal("CSound::Term did not release its device and buffer", 0x408c50);
    puts("CSound::Term returned after shutting down three sound workers");
    CGraphic::Term();
    SDL_DestroyWindow(window);
    fflush(nullptr);
    _Exit(0);  // the process owns the detached DirectSound mixer
}

// The host exposes the local game directory on a single fixed drive.
static void logical_drives(void)
{
    if (ARG(0) < 5 || !ARG(1)) RT_RETURN(5, 8);
    memcpy(MEM + ARG(1), "C:\\\0", 5);
    RT_RETURN(4, 8);
}

static void drive_type(void) { RT_RETURN(3, 4); }

// Keyboard input uses Win32 virtual keys. DirectInput enumerates optional game controllers.
static void enum_controllers(void) { RT_RETURN(0, 20); }
static void release_input(void)
{
    uint32_t object = ARG(0);
    rt_heap_free(RD32(object));
    rt_heap_free(object);
    RT_RETURN(0, 4);
}
static void create_input(void)
{
    uint32_t table = rt_heap_alloc(5 * 4, 1);
    uint32_t object = rt_heap_alloc(4, 1);
    WR32(table + 8, rt_host_fn(release_input));
    WR32(table + 16, rt_host_fn(enum_controllers));
    WR32(object, table);
    WR32(ARG(3), object);
    RT_RETURN(0, 20);
}

extern "C" RecompFn probe_extra_import(const char *name)
{
    if (!SDL_strcasecmp(name, "KERNEL32.DLL!GetLogicalDriveStringsA")) return logical_drives;
    if (!SDL_strcasecmp(name, "KERNEL32.DLL!GetDriveTypeA")) return drive_type;
    if (!SDL_strcasecmp(name, "DINPUT8.DLL!DirectInput8Create")) return create_input;
    return rt_import_sound(name);
}

static std::string ExeFor(const std::string &dir, const std::string &exe)
{
    return exe.empty() ? dir + "/nonbiri.exe" : exe;
}

#include "host/prepare.h"

static std::string check_install(const std::string &dir, const std::string &exe)
{
    SDL_PathInfo info;
    if (dir.empty() || !SDL_GetPathInfo((dir + "/cddata").c_str(), &info) || info.type != SDL_PATHTYPE_DIRECTORY)
        return "Choose the Ryojohen installation folder containing cddata.";
    int status = rt_check_exe(ExeFor(dir, exe).c_str());
    if (status == RT_EXE_MISSING) return "Cannot find nonbiri.exe in the selected folder.";
    if (status != RT_EXE_OK) return "This build requires the matching Ryojohen executable.";
    return "";
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    rt_win_init();
#endif
    rt_install_crash_handler();
    rt_reserve_guest_memory();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    if (const char *dir = getenv("RECOMP_PREF_DIR")) preferences = dir;
    else if (char *pref = SDL_GetPrefPath("TAITO", "DengoRyojohen")) {
        preferences = pref;
        SDL_free(pref);
    }
    if (preferences.empty() || !SDL_CreateDirectory(preferences.c_str())) return 1;
    std::string dir, exe;
    bool play = false, choose = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--play") play = true;
        else if (arg == "--settings" || arg == "--choose-folder") choose = true;
        else if (dir.empty()) dir = arg;
        else if (exe.empty()) exe = arg;
        else return 2;
    }
    // Preserve the original developer command with the executable first.
    if (!exe.empty() && dir.size() >= 4 && !SDL_strcasecmp(dir.c_str() + dir.size() - 4, ".exe")) {
        dir.swap(exe);
        play = !choose;
    }
    if (dir.empty()) dir = LoadSavedGameDir(preferences);
    settings = LoadLauncherSettings(preferences, dir);
    settings.title = "DENSHA DE GO! RYOJOHEN";
    settings.exeName = "nonbiri.exe";
    settings.hasDrawDistance = false;
    settings.hasFpsCounter = CGraphic::HasFpsCounter();
    if (!exe.empty()) settings.exePath = exe;
    SDL_PumpEvents();
    bool show = choose || settings.showLauncher || (SDL_GetModState() & SDL_KMOD_SHIFT) ||
                !check_install(dir, settings.exePath).empty();
    const LauncherPrepare *prep = nullptr;
#ifdef RECOMP_JIT
    prep = &kPrepare;
    if (!show && !rt_jit_cached(ExeFor(dir, settings.exePath).c_str())) show = true;
#endif
    if (!play && show) {
        if (!RunLauncher(settings, check_install, prep)) return 0;
        SaveLauncherSettings(preferences, settings);
        SaveGameDir(preferences, settings.gameDir);
    }
    std::string error = check_install(settings.gameDir, settings.exePath);
    if (!error.empty()) {
        fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
#ifdef RECOMP_JIT
    if (!rt_jit_ensure(ExeFor(settings.gameDir, settings.exePath).c_str())) return 1;
#endif
    rt_set_appdata_dir(preferences.c_str());
    if (!rt_init(ExeFor(settings.gameDir, settings.exePath).c_str(), settings.gameDir.c_str())) return 1;
    rt_call(0x4929b7, 0, nullptr);
    return 1;
}
