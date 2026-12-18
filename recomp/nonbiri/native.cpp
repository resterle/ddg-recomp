// SDL host for Densha de GO! Ryojohen.
#include "host/runtime.h"
#include "Graphic.h"
#include "host/keyboard.h"
#include "host/gl_window.h"
#include <stdio.h>
#include <stdlib.h>
#include "host/launcher.h"
#include "host/overlay.h"
#include "host/frame_clock.h"
#ifdef _WIN32
extern "C" void rt_win_init(void);
#endif

extern "C" int rt_init(const char *exe, const char *game_dir);
#ifdef RECOMP_PGO_GEN
extern "C" int __llvm_profile_write_file(void);
#endif
static SDL_Window *window;
void init_guest_renderer(float aspectX, float aspectY);
void sync_guest_renderer();
uint64_t render_load_ns();
double dma_wait_ms();
void request_snapshot();
void trace_render_tick(uint64_t start, uint64_t ms, uint32_t flips, uint32_t skipped);
static LauncherSettings settings;
static std::string preferences;
static unsigned drawInterval = 1;
static uint64_t lateNs, periodNs;
static uint32_t skippedFrames;
static float distanceScale = 0.5f;
static void set_distance(float value)
{
    WRF32(0x7ffc0008, value);
    WRF32(0x7ffc000c, settings.drawDistance > 0 ? settings.okiDist : value * 0.8f);
}

static void update_distance(uint64_t workNs)
{
    if (settings.drawDistance != 0) return;
    uint32_t raw;
    uint64_t game;
    auto stage = render_load_ns();
    float load = FrameLoad(workNs, periodNs, drawInterval, stage, raw, game) / float(kLoadFrame);
    // The tram has no dynamic controller. Use FINAL's load budget and steps.
    float error = settings.ddLoad - load;
    float step = error < 0 ? -0.006f : error > 0.1f ? 0.002f : 0.0008f;
    distanceScale = SDL_clamp(distanceScale + step, settings.ddMin, settings.ddMax);
    set_distance(distanceScale);
    if (getenv("RECOMP_TRACE_DD"))
        fprintf(stderr, "distance %.3f load %.3f game %.2f render %.2f ms\n",
                distanceScale, load, game / 1e6, stage / 1e6);
}

static void apply_options(const OverlayOptions &options)
{
    settings.ddMax = SDL_max(settings.ddMin, options.ddMax);
    settings.drawDistance = options.drawDistance;
    if (options.drawDistance > 0) distanceScale = SDL_clamp(options.drawDistance, 0.2f, 2.0f);
    else distanceScale = SDL_min(distanceScale, settings.ddMax);
    set_distance(options.drawDistance < 0 ? 0 : distanceScale);
    int fps = options.maxfps;
    drawInterval = fps > 0 && fps < 60 ? SDL_clamp((60 + fps / 2) / fps, 1, 6) : 1;
    sync_guest_renderer();
    CGraphic::SetFpsCounter(options.fpsCounter);
}

static constexpr uint32_t guestHwnd = 0x4b3bcc;
static constexpr uint32_t guestWidth = 0x4b2120, guestHeight = 0x4b2124;

extern "C" void N_create_window(void)
{
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    flags |= RendererWindowFlags();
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

extern "C" void N_init_graphics(void)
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
    init_guest_renderer(aspect, settings.aspectY);
    OverlayHost overlay{};
    overlay.current.scrWidth = config.scrwidth;
    overlay.current.scrHeight = config.scrheight;
    overlay.current.drawDistance = settings.drawDistance;
    overlay.current.ddMax = settings.ddMax;
    overlay.drawDistanceNow = [] { return distanceScale; };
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
static int skipped;
static uint32_t flips;
extern "C" void N_frame_due(void)
{
    ++flips;
    bool draw = FrameDue(drawInterval, settings.frameskip, periodNs, lateNs, skipped, skippedFrames);
    RT_RETURN(draw, 0);
}

extern "C" void N_game_loop(void)
{
    const char *speed = getenv("RECOMP_TICK_HZ");
    double hz = speed ? atof(speed) : 60.0;
    periodNs = hz > 0 ? (uint64_t)(1e9 / hz) : 0;
    uint64_t nextTick = SDL_GetTicksNS();
    uint64_t tick = 0, busy = 0;
    const char *shots = getenv("RECOMP_SHOT_AFTER");
    const char *dumps = getenv("RECOMP_MEMDUMP");
    unsigned dump = 0;
    const char *spikes = getenv("RECOMP_TRACE_SPIKES");
    bool tracePad = getenv("RECOMP_TRACE_PAD") != nullptr;
    bool tracePresent = getenv("RECOMP_TRACE_PRESENT") != nullptr;
    const char *limit = getenv("RECOMP_EXIT_AFTER");
    bool lastShot = false;
    for (;;) {
        if (limit && tick >= atof(limit) * 60) break;
        uint64_t started = SDL_GetTicksNS();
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
        uint64_t ms = tick++ * 1000 / 60;
        ApplyScriptedKeys(g_asyncKeys, ms);
        if (shots && *shots && ms >= atof(shots) * 1000) {
            shot = true;
            shots = strchr(shots, ',');
            if (shots) ++shots;
        }
        if (dumps && *dumps && ms >= atof(dumps) * 1000) {
            char path[64];
            snprintf(path, sizeof(path), "build/mem%u.bin", dump++);
            SDL_CreateDirectory("build");
            if (FILE *f = fopen(path, "wb")) {
                fwrite(MEM + 0x4b2000, 1, 0x860000 - 0x4b2000, f);
                fwrite(MEM + 0x10000000, 1, 0x2000000, f);
                fclose(f);
            } else perror(path);
            dumps = strchr(dumps, ',');
            if (dumps) ++dumps;
        }
        if (shot || (g_asyncKeys[0x7b] && !lastShot)) request_snapshot();
        lastShot = g_asyncKeys[0x7b] != 0;
        menu |= g_asyncKeys[0x79] != 0;
        g_asyncKeys[0x79] = 0;
        OverlayUpdate(g_asyncKeys, menu);
        if (tracePad && tick % 15 == 0) {
            uint32_t mode = RD32(0x605dd8);
            float speed = (mode & 0xffff) == 10 ? RDF32(0x7d5aec) * 3.6f : 0;
            fprintf(stderr, "pad t=%llu mode=%u enter=%u brake=%u power=%u speed=%.2f\n",
                    (unsigned long long)ms, mode, g_asyncKeys[13], RD32(0x7d34c0), RD32(0x7d34c4), speed);
        }
        memcpy(MEM + 0x605c70, g_asyncKeys, 256);
        rt_call(0x414ef0, 0, nullptr);
        bool presented = CGraphic::PresentPending();
        if (tracePresent && presented)
            fprintf(stderr, "present tick=%llu\n", (unsigned long long)tick);
        trace_render_tick(started, ms, flips, skipped);
        flips = 0;
        uint64_t work = SDL_GetTicksNS() - started;
        update_distance(work);
        busy += work;
        if (spikes && work > atof(spikes) * 1e6)
            fprintf(stderr, "spike at %llu ms: %.2f ms\n", (unsigned long long)ms, work / 1e6);
        if (tick % 600 == 0) {
            if (getenv("RECOMP_TRACE_TICKS"))
                fprintf(stderr, "ticks: %.2f ms/tick, DMA wait %.2f ms, %u skipped, distance %.3f\n",
                        busy / 600e6, dma_wait_ms(), skippedFrames, distanceScale);
            busy = skippedFrames = 0;
        }
        rt_leave();
        nextTick += periodNs;
        uint64_t now = SDL_GetTicksNS();
        if (nextTick > now) DelayTick(nextTick - now);
        rt_enter();
        now = SDL_GetTicksNS();
        lateNs = now > nextTick ? now - nextTick : 0;
        if (lateNs > (settings.frameskip ? 250000000ull : 4 * periodNs)) nextTick = now;
    }
    sync_guest_renderer();
    rt_call(0x401470, 0, nullptr);  // stop the guest file worker
    rt_call(0x405540, 0, nullptr);  // release input devices
    rt_call(0x408c50, 0, nullptr);  // CSound::Term posts WM_QUIT and waits for the workers
    if (RD32(0x6065ac) || RD32(0x6065b0))
        RT_Fatal("CSound::Term did not release its device and buffer", 0x408c50);
    puts("CSound::Term returned after shutting down three sound workers");
    CGraphic::Term();
    SDL_DestroyWindow(window);
    rt_profile_dump();
#ifdef RECOMP_PGO_GEN
    fprintf(stderr, "profile written: %d\n", __llvm_profile_write_file());
#endif
    fflush(nullptr);
    _Exit(0);  // the process owns the detached DirectSound mixer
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

// Early Linux builds used the preference directory itself as AppData.
// Copy the old memory card once. Never replace a newer card or remove the old one.
static bool prepare_saves()
{
    const std::string app = preferences + "/AppData";
    const std::string folder = "/TAITO/nonbiri/BISLPM-65148ryojou";
    const std::string card = folder + "/BISLPM-65148ryojou";
    const std::string dest = app + card;
    SDL_PathInfo info;
    if (!SDL_CreateDirectory(app.c_str())) return false;
    if (!SDL_GetPathInfo(dest.c_str(), &info) && SDL_GetPathInfo((preferences + card).c_str(), &info)) {
        if (!SDL_CreateDirectory((app + folder).c_str()) ||
            !SDL_CopyFile((preferences + card).c_str(), (dest + ".tmp").c_str()) ||
            !SDL_RenamePath((dest + ".tmp").c_str(), dest.c_str())) return false;
        fprintf(stderr, "Imported legacy save into %s\n", dest.c_str());
    }
    rt_set_appdata_dir(app.c_str());
    return true;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    rt_win_init();
#endif
    rt_install_crash_handler();
    rt_profile_start();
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
    bool play = false, choose = false, windowed = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--play") play = true;
        else if (arg == "--settings" || arg == "--choose-folder") choose = true;
        else if (arg == "W" || arg == "w") windowed = true;
        else if (dir.empty()) dir = arg;
        else if (exe.empty()) exe = arg;
        else return 2;
    }
    // Preserve the original developer command with the executable first.
    if (!exe.empty() && dir.size() >= 4 && !SDL_strcasecmp(dir.c_str() + dir.size() - 4, ".exe")) {
        dir.swap(exe);
        play = !choose;
    }
    if (dir.empty()) {
        if (const char *folder = getenv("DENGO_RYOJOHEN_DIR")) dir = folder;
    }
    if (dir.empty()) dir = LoadSavedGameDir(preferences);
    settings = LoadLauncherSettings(preferences, dir);
    settings.title = "DENSHA DE GO! RYOJOHEN";
    settings.exeName = "nonbiri.exe";
    settings.hasFpsCounter = CGraphic::HasFpsCounter();
    if (const char *override = getenv("DENGO_RYOJOHEN_EXE"))
        if (*override) settings.exePath = override;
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
    if (windowed) settings.fullscreen = false;
    if (!prepare_saves()) {
        fprintf(stderr, "Cannot prepare Ryojohen saves: %s\n", SDL_GetError());
        return 1;
    }
    if (!rt_init(ExeFor(settings.gameDir, settings.exePath).c_str(), settings.gameDir.c_str())) return 1;
    rt_call(0x4929b7, 0, nullptr);
    return 1;
}
