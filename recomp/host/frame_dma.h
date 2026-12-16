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
