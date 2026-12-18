#pragma once
#include <cerrno>
#include <ctime>
#include <cstdlib>
#include "../../port/src/unb/Graphic.h"

static constexpr int kLoadFrame = 525;

// Measure work over one drawn frame, including any intervening logic ticks.
static uint32_t FrameLoad(uint64_t busyNs, uint64_t periodNs, unsigned interval,
                          uint64_t stage, uint32_t &load, uint64_t &game)
{
    if (!periodNs) periodNs = 16666667;
    static uint64_t ring[6];
    static uint32_t n;
    uint32_t k = SDL_min(interval, 6u);
    ring[n++ % 6] = busyNs;
    game = 0;
    for (uint32_t i = 0; i < k; i++) game += ring[(n - 1 - i) % 6];
    uint64_t frameNs = periodNs * k;
    uint64_t worst = SDL_max(game, stage);
    load = (uint32_t)SDL_min(worst * kLoadFrame / frameNs, (uint64_t)(8 * kLoadFrame));
    // smoothed over ~16 ticks: single frames vary by a factor of two or more
    static uint32_t smooth16;           // 16 x the smoothed load
    smooth16 = smooth16 ? smooth16 - smooth16 / 16 + load : load * 16;
    return smooth16 / 16;
}

static bool FrameDue(unsigned interval, int limit, uint64_t period, uint64_t late,
                     int &skipped, uint32_t &totalSkipped)
{
    static uint32_t sinceDraw;
    if (++sinceDraw < interval) return false;     // between maxfps frames: logic only
    bool draw = !(limit > 0 && period && late > period && skipped < limit);
    // test hook: RECOMP_FORCE_SKIP=<n> skips n frames after every drawn one (a slow device's pattern)
    static const int forced = getenv("RECOMP_FORCE_SKIP") ? atoi(getenv("RECOMP_FORCE_SKIP")) : 0;
    if (forced > 0) draw = skipped >= forced;
#ifdef RECOMP_GL
    // GL render thread still drawing the previous frame: skip this one unless it should be done by
    // the time this frame is built (the game thread then waits a few ms at EndFrame, which keeps
    // the render thread busy: frames every ~37 ms instead of every third tick, 50 ms). Long waits
    // (a scenery change's uploads take a few hundred ms on Mali) are skipped however long they
    // last; nothing in the game reads the skip counter but this limiter.
    else if (draw && limit > 0) {
        static const uint64_t aheadNs = (uint64_t)((getenv("RECOMP_GL_AHEAD_MS") ? atof(getenv("RECOMP_GL_AHEAD_MS")) : 10.0) * 1e6);
        if (CGraphic::FrameBusyNs() > aheadNs) draw = false;
    }
#endif
    if (draw) { skipped = 0; sinceDraw = 0; }
    else { skipped++; totalSkipped++; }
    return draw;
}

// Waits until the next tick. SDL_DelayPrecise sleeps in 1 ms steps and spins through the last
// one: on the handhelds that was most of the main thread's CPU time (heat, and the RK3326 then
// clocks down). One sleep is accurate to ~0.1 ms on Linux, which is plenty (the display paces
// the frames); elsewhere SDL's precise delay.
static void DelayTick(uint64_t ns)
{
#ifdef __linux__
    struct timespec ts = {(time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull)};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
#else
    SDL_DelayPrecise(ns);
#endif
}
