// Win32 services specific to the Ryojohen PC layer.
#include "host/runtime.h"
#include <SDL3/SDL.h>
#include <string>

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

// Only icon resources exist in the supported image. Handles point at the
// IMAGE_RESOURCE_DATA_ENTRY in the mapped .rsrc, never a host pointer.
static bool resource(uint32_t h) { return h == 0x7d90a0 || h == 0x7d90b0 || h == 0x7d90c0; }
static void find_resource()
{
    uint32_t id = ARG(1), type = ARG(2);
    if (type == 3 && (id == 1 || id == 2)) RT_RETURN(0x7d9090 + 16 * id, 12);
    RT_RETURN(type == 14 && id == 101 ? 0x7d90c0 : 0, 12);
}
static void load_resource() { RT_RETURN(resource(ARG(1)) ? 0x400000 + RD32(ARG(1)) : 0, 8); }
static void resource_size() { RT_RETURN(resource(ARG(1)) ? RD32(ARG(1) + 4) : 0, 8); }
static void lock_resource() { RT_RETURN(ARG(0), 4); }

static uint32_t copy_text(uint32_t dest, uint32_t capacity, const char *text)
{
    if (!dest || !capacity) return 0;
    return (uint32_t)SDL_min(SDL_strlcpy((char *)MEM + dest, text, capacity), capacity - 1);
}

// The CD search asks for one key in autorun.ini. The virtual install
// exposes a fixed drive only, so no removable-media profile exists.
static void cd_profile()
{
    const char *fallback = ARG(2) ? (const char *)MEM + ARG(2) : "";
    RT_RETURN(copy_text(ARG(3), ARG(4), fallback), 24);
}

static SDL_Window *lookup() { return SDL_GetWindowFromID(ARG(0)); }
static void active_window()
{
    SDL_Window *w = SDL_GetKeyboardFocus();
    RT_RETURN(w ? SDL_GetWindowID(w) : 0, 0);
}
static void window_text()
{
    SDL_Window *w = lookup();
    RT_RETURN(copy_text(ARG(1), ARG(2), w ? SDL_GetWindowTitle(w) : ""), 12);
}
static void send_message()
{
    // Both WinMain error exits send WM_CLOSE synchronously.
    if (ARG(1) == 0x10 && lookup()) {
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }
    RT_RETURN(0, 16);
}
static void set_rect()
{
    if (!ARG(0)) RT_RETURN(0, 20);
    for (unsigned i = 0; i < 4; ++i) WR32(ARG(0) + i * 4, ARG(i + 1));
    RT_RETURN(1, 20);
}
static void offset_rect()
{
    if (!ARG(0)) RT_RETURN(0, 12);
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t addr = ARG(0) + i * 4;
        WR32(addr, RD32(addr) + ARG(1 + i % 2));
    }
    RT_RETURN(1, 12);
}

RecompFn nonbiri_import(const char *name)
{
    // SDL owns the window and graphics context. APIs that request an
    // unsupported Windows object report failure with the correct stack pop.
    static const struct { const char *name; RecompFn fn; } imports[] = {
        {"DINPUT8.DLL!DirectInput8Create", create_input},
        {"D3D8.DLL!Direct3DCreate8", [] { RT_RETURN(0, 4); }},
        {"IMM32.DLL!ImmDisableIME", [] { RT_RETURN(0, 4); }},
        {"GDI32.DLL!GetDeviceCaps", [] { RT_RETURN(0, 8); }},
        {"GDI32.DLL!GetStockObject", [] { RT_RETURN(0, 4); }},
        {"KERNEL32.DLL!GetLogicalDriveStringsA", logical_drives},
        {"KERNEL32.DLL!GetDriveTypeA", drive_type},
        {"KERNEL32.DLL!GetPrivateProfileStringA", cd_profile},
        {"KERNEL32.DLL!FindResourceA", find_resource},
        {"KERNEL32.DLL!LoadResource", load_resource},
        {"KERNEL32.DLL!SizeofResource", resource_size},
        {"KERNEL32.DLL!LockResource", lock_resource},
        {"USER32.DLL!GetActiveWindow", active_window},
        {"USER32.DLL!GetWindowTextA", window_text},
        {"USER32.DLL!SendMessageA", send_message},
        {"USER32.DLL!DefWindowProcA", send_message},
        {"USER32.DLL!SetRect", set_rect},
        {"USER32.DLL!OffsetRect", offset_rect},
        {"USER32.DLL!IsWindow", [] { RT_RETURN(lookup() != nullptr, 4); }},
        {"USER32.DLL!IsWindowEnabled", [] { RT_RETURN(lookup() != nullptr, 4); }},
        {"USER32.DLL!IsWindowVisible", [] { RT_RETURN(lookup() && !(SDL_GetWindowFlags(lookup()) & SDL_WINDOW_HIDDEN), 4); }},
        {"USER32.DLL!IsIconic", [] { RT_RETURN(lookup() && (SDL_GetWindowFlags(lookup()) & SDL_WINDOW_MINIMIZED), 4); }},
        {"USER32.DLL!SetForegroundWindow", [] { RT_RETURN(lookup() && SDL_RaiseWindow(lookup()), 4); }},
        {"USER32.DLL!ShowWindow", [] {
            SDL_Window *w = lookup();
            bool visible = w && !(SDL_GetWindowFlags(w) & SDL_WINDOW_HIDDEN);
            if (w) { if (ARG(1)) SDL_ShowWindow(w); else SDL_HideWindow(w); }
            RT_RETURN(visible, 8);
        }},
        {"USER32.DLL!PostQuitMessage", [] { SDL_Event e{}; e.type = SDL_EVENT_QUIT; SDL_PushEvent(&e); RT_RETURN(0, 4); }},
        {"USER32.DLL!GetWindow", [] { RT_RETURN(0, 8); }},
        {"USER32.DLL!GetDesktopWindow", [] { RT_RETURN(0, 0); }},
        {"USER32.DLL!LoadCursorA", [] { RT_RETURN(0, 8); }},
        {"USER32.DLL!LoadIconA", [] { RT_RETURN(0, 8); }},
        {"USER32.DLL!GetDC", [] { RT_RETURN(0, 4); }},
        {"USER32.DLL!ReleaseDC", [] { RT_RETURN(0, 8); }},
        {"USER32.DLL!BeginPaint", [] { RT_RETURN(0, 8); }},
        {"USER32.DLL!EndPaint", [] { RT_RETURN(0, 8); }},
        {"USER32.DLL!AdjustWindowRect", [] { RT_RETURN(0, 12); }},
        {"USER32.DLL!RegisterClassExA", [] { RT_RETURN(0, 4); }},
        {"USER32.DLL!UnregisterClassA", [] { RT_RETURN(0, 8); }},
        {"USER32.DLL!CreateWindowExA", [] { RT_RETURN(0, 48); }},
        {"USER32.DLL!DestroyWindow", [] { RT_RETURN(0, 4); }},
        {"USER32.DLL!UpdateWindow", [] { RT_RETURN(0, 4); }},
        {"USER32.DLL!CallNextHookEx", [] { RT_RETURN(0, 16); }},
        {"USER32.DLL!SetWindowsHookExA", [] { RT_RETURN(0, 16); }},
        {"USER32.DLL!UnhookWindowsHookEx", [] { RT_RETURN(0, 4); }},
    };
    for (const auto &entry : imports)
        if (!SDL_strcasecmp(name, entry.name)) return entry.fn;
    return nullptr;
}
