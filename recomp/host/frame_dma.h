#pragma once
#include <cstdio>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "../../port/src/unb/Dma.h"
#include "../../port/src/unb/Vertex.h"

// Asynchronous frame chains (GL renderer with its render thread). The frame driver task sends the
// frame built during the previous tick (sceDmaSend from the flip, 0x419270) and the other tasks
// then build the next one into the other half of the game's double-buffered packet memory (PS2
// heritage: DMA ran beside the CPU there). Walking the chain (VIF, VU1 packets, GS, recording
// the draws) took about as long as the game logic on the R36H, one after the other on the game
// thread; the DMA thread now walks it while the game computes the next tick. The game reuses the
// chain's memory right after the send (black frames when it was walked in place), so the send
// copies the chain first (CDma::Flatten). Data that ref tags point to inside registered model
// packets (most of the chain's bytes) is read in place, as those change only with model
// (un)registration; RECOMP_DMA_COPYREFS=1 copies them too. Everything from game
// code that reaches the packet path's state (CGs, CVertex, CTexture, CGraphic) waits for the
// chain first (DmaSync), so it happens in the original order: the next send, the GS draw
// environment swap, texture and model (un)loading, viewport and gamma. RECOMP_ASYNC_DMA=0 turns
// it off.
#ifdef RECOMP_GL
static bool g_asyncDma;
static std::mutex g_dmaLock;
static std::condition_variable g_dmaCv;
static bool g_dmaPending;                           // a chain is queued or being walked
static struct { uint32_t chcr; bool shot; } g_dmaJob;
static std::vector<CDma::Segment> g_dmaSegs;       // the chain at the send (CDma::Flatten)
static std::vector<uint8_t> g_dmaCopy;
static uint64_t g_dmaWaitNs, g_dmaCopyNs;          // game thread: waiting for the DMA thread, copying chains (RECOMP_TRACE_TICKS)
static std::atomic<uint64_t> g_dmaChainNs;         // DMA thread: time of the last chain (DrawLoadTick)

static void DmaMain()
{
    for (;;) {
        std::unique_lock<std::mutex> lk(g_dmaLock);
        g_dmaCv.wait(lk, [] { return g_dmaPending; });
        auto job = g_dmaJob;
        lk.unlock();
        uint64_t t0 = SDL_GetTicksNS();
        CDma::SendSegments(g_dmaSegs, g_dmaCopy, job.chcr, job.shot);
        g_dmaChainNs = SDL_GetTicksNS() - t0;
        lk.lock();
        g_dmaPending = false;
        g_dmaCv.notify_all();
    }
}

static void DmaSync()
{
    if (!g_asyncDma) return;
    uint64_t t0 = SDL_GetTicksNS();
    std::unique_lock<std::mutex> lk(g_dmaLock);
    g_dmaCv.wait(lk, [] { return !g_dmaPending; });
    g_dmaWaitNs += SDL_GetTicksNS() - t0;
}

static double DmaWaitMs()                           // per tick of the last 600, then reset
{
    double ms = g_dmaWaitNs / 600 / 1e6;
    if (g_asyncDma) fprintf(stderr, "dma thread: game thread waited %.2f ms/tick, copied chains %.2f ms/tick\n", ms, g_dmaCopyNs / 600 / 1e6);
    g_dmaWaitNs = g_dmaCopyNs = 0;
    return ms;
}

static void DmaStart()
{
    const char *e = getenv("RECOMP_ASYNC_DMA");
    g_asyncDma = CGraphic::Threaded() && !(e && atoi(e) == 0);
    if (g_asyncDma) std::thread([] {
#if defined(__linux__)
        pthread_setname_np(pthread_self(), "dma");
#elif defined(__APPLE__)
        pthread_setname_np("dma");
#endif
        DmaMain();
    }).detach();
}
#else
static void DmaSync() {}
static void DmaStart() {}
static double DmaWaitMs() { return 0; }
#endif

// Call DmaSync before touching guest graphics state or submitting a new chain.
static void SubmitChain(int idx, uint32_t address, uint32_t control, bool shot)
{
#ifdef RECOMP_GL
    if (idx == 1 && g_asyncDma) {
        std::lock_guard<std::mutex> lk(g_dmaLock);
        uint64_t c0 = SDL_GetTicksNS();
        static const bool copyRefs = getenv("RECOMP_DMA_COPYREFS") && atoi(getenv("RECOMP_DMA_COPYREFS"));
        CDma::Flatten(MEM, address, g_dmaSegs, g_dmaCopy, [](const uint8_t *p, size_t n) {
            return !copyRefs && g_vertex.InModelPackets(p, n);
        });
        g_dmaCopyNs += SDL_GetTicksNS() - c0;
        g_dmaJob = {control, shot};
        g_dmaPending = true;
        g_dmaCv.notify_all();
    } else
#endif
    CDma::Send(idx, MEM, address, control, shot);
}

static inline uint64_t RenderLoadNs()
{
#ifdef RECOMP_GL
    return SDL_max((uint64_t)g_dmaChainNs, CGraphic::FrameLoadNs());
#else
    return 0;
#endif
}

#include <string>

// Call after the previous chain has completed, before submitting VIF1.
static void TraceFrameStats()
{
    static uint32_t frames;
    // RECOMP_TRACE_STATS: DMA/GS counters every 120 frames
    static const bool stats = getenv("RECOMP_TRACE_STATS") != nullptr;
    if ((++frames % 120) == 0 && stats) {
        fprintf(stderr, "frames %u: per 120 frames dma tags %u, direct qw %u, gs regs %u, kicks %u, images %u, unpacks %u, mscnt %u, max tex alpha %02x\n",
                frames, CDma::stats.tags, CDma::stats.directQw, CGs::stats.regs, CGs::stats.kicks, CGs::stats.images,
                CDma::stats.unpacks, CDma::stats.mscnt, CGs::stats.maxAlpha);
        CDma::stats = DmaStats();
        CGs::stats = GsStats();
    }
}

static void TraceGpuTexture(uint64_t ms)
{
    static const char *spec = getenv("RECOMP_GPUTEX");
    if (!spec || ms < atof(spec) * 1000) return;
    const char *handle = strchr(spec, ':');
    spec = nullptr;
    if (!handle || !handle[1]) return;
    DmaSync();
    SDL_CreateDirectory("build");
    uint32_t h = (uint32_t)strtoul(handle + 1, nullptr, 0);
    fprintf(stderr, "gputex %u: %d texels differ (frame serial %u)\n", h,
            CGraphic::DebugCompareManagedTexture(h, "build/gputex"), CGraphic::GetFrameSerial());
}

// One digit per tick, or frames / limiter calls / consecutive skips in verbose mode.
static void TraceTickSequence(const char *seq, uint64_t start, uint32_t frames, uint32_t flips, uint32_t skipped)
{
    static std::string line;
    static uint64_t prev;
    uint64_t elapsed = SDL_GetTicksNS() - start;
    if (prev && start - prev > 20000000) line += "[" + std::to_string((start - prev) / 1000000) + "]";
    prev = start;
    if (*seq == '2')
        line += std::to_string(frames) + "/" + std::to_string(flips) + "/" + std::to_string(skipped) + " ";
    else
        line += (char)('0' + SDL_min(frames, 9u));
    if (elapsed > 8000000) line += "+" + std::to_string(elapsed / 1000000);
    if (line.size() >= 120) { fprintf(stderr, "ticks %s\n", line.c_str()); line.clear(); }
}
