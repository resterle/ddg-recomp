#pragma once
#include <SDL3/SDL.h>
#include <cstdlib>

static inline uint8_t VirtualKey(SDL_Scancode s)
{
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return (uint8_t)('A' + (s - SDL_SCANCODE_A));
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return (uint8_t)('1' + (s - SDL_SCANCODE_1));
    if (s == SDL_SCANCODE_0) return '0';
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return (uint8_t)(0x70 + (s - SDL_SCANCODE_F1));
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) return (uint8_t)(0x61 + (s - SDL_SCANCODE_KP_1));
    switch (s) {
    case SDL_SCANCODE_KP_0: return 0x60;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return 0x0d;
    case SDL_SCANCODE_ESCAPE: return 0x1b;
    case SDL_SCANCODE_SPACE: return 0x20;
    case SDL_SCANCODE_TAB: return 0x09;
    case SDL_SCANCODE_BACKSPACE: return 0x08;
    case SDL_SCANCODE_LEFT: return 0x25;
    case SDL_SCANCODE_UP: return 0x26;
    case SDL_SCANCODE_RIGHT: return 0x27;
    case SDL_SCANCODE_DOWN: return 0x28;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return 0x10;
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return 0x11;
    case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return 0x12;
    case SDL_SCANCODE_INSERT: return 0x2d;
    case SDL_SCANCODE_DELETE: return 0x2e;
    case SDL_SCANCODE_HOME: return 0x24;
    case SDL_SCANCODE_END: return 0x23;
    case SDL_SCANCODE_PAGEUP: return 0x21;
    case SDL_SCANCODE_PAGEDOWN: return 0x22;
    case SDL_SCANCODE_COMMA: return 0xbc;
    case SDL_SCANCODE_PERIOD: return 0xbe;
    case SDL_SCANCODE_MINUS: return 0xbd;
    case SDL_SCANCODE_EQUALS: return 0xbb;
    case SDL_SCANCODE_SEMICOLON: return 0xba;
    case SDL_SCANCODE_SLASH: return 0xbf;
    default: return 0;
    }
}

static inline void ApplyScriptedKeys(uint8_t keys[256], uint64_t now)
{
    // test hook: RECOMP_KEYS="ms:vk[:dur],..." presses virtual key vk (hex) at tick time ms for dur ms (100)
    static const char *script = getenv("RECOMP_KEYS");
    if (script) {
        for (const char *p = script; *p;) {
            unsigned long at = strtoul(p, (char **)&p, 10), vk = 0, dur = 100;
            if (*p == ':') vk = strtoul(p + 1, (char **)&p, 16);
            if (*p == ':') dur = strtoul(p + 1, (char **)&p, 10);
            if (vk < 256 && now >= at && now < at + dur) keys[vk] = 0x80;
            while (*p && *p != ',') p++;
            if (*p == ',') p++;
        }
    }
}

// Gamepads act as keyboards (the game's keyboard layout, see docs/DEVELOPMENT.md): d-pad/left stick =
// arrows, A/Start = Return, B/Back = Escape, X = Space, shoulders = PageUp/PageDown,
// triggers = Home/End. Start+Back quits (handhelds have no keyboard), R3 takes a screenshot, Y
// (unused by the game's layout) opens the options menu (*menu, host/overlay.cpp).
static inline bool GamepadKeys(uint8_t *keys, bool *menu, bool &shot, bool tram = false)
{
    bool quit = false, r3 = false;
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; i++) {
        SDL_Gamepad *pad = SDL_GetGamepadFromID(ids[i]);
        if (!pad) continue;
        auto btn = [pad](SDL_GamepadButton b) { return SDL_GetGamepadButton(pad, b); };
        auto axis = [pad](SDL_GamepadAxis a) { return SDL_GetGamepadAxis(pad, a); };
        struct { bool on; uint8_t vk; } map[] = {
            {btn(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || axis(SDL_GAMEPAD_AXIS_LEFTX) < -16000, 0x25},
            {btn(SDL_GAMEPAD_BUTTON_DPAD_UP) || axis(SDL_GAMEPAD_AXIS_LEFTY) < -16000, 0x26},
            {btn(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || axis(SDL_GAMEPAD_AXIS_LEFTX) > 16000, 0x27},
            {btn(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || axis(SDL_GAMEPAD_AXIS_LEFTY) > 16000, 0x28},
            {btn(SDL_GAMEPAD_BUTTON_SOUTH) || btn(SDL_GAMEPAD_BUTTON_START), 0x0d},
            {btn(SDL_GAMEPAD_BUTTON_EAST) || btn(SDL_GAMEPAD_BUTTON_BACK), 0x1b},
            {btn(SDL_GAMEPAD_BUTTON_WEST), 0x20},
            {btn(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), uint8_t(tram ? 'Q' : 0x21)},
            {btn(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER), uint8_t(tram ? 'W' : 0x22)},
            {axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000, uint8_t(tram ? 'V' : 0x24)},
            {axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000, uint8_t(tram ? 'C' : 0x23)},
        };
        for (auto &m : map) if (m.on) keys[m.vk] = 0x80;
        if (btn(SDL_GAMEPAD_BUTTON_NORTH)) *menu = true;
        // right stick click: one screenshot (snapshot/*.bmp next to the program), like F12
        r3 |= btn(SDL_GAMEPAD_BUTTON_RIGHT_STICK);
        quit |= btn(SDL_GAMEPAD_BUTTON_START) && btn(SDL_GAMEPAD_BUTTON_BACK);
    }
    SDL_free(ids);
    static bool r3Prev;
    if (r3 && !r3Prev) shot = true;
    r3Prev = r3;
    return quit;
}
