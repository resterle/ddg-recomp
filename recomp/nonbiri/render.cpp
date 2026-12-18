// Ryojohen's PC implementation of the PS2 graphics interface.
#include "host/runtime.h"
#include "Dma.h"
#include "Gs.h"
#include "Vertex.h"

static CVertex g_vertex;
#include "host/frame_dma.h"
static CTexture textures;

static bool pendingShot;
static uint32_t framesThisTick;

void trace_render_tick(uint64_t start, uint64_t ms, uint32_t flips, uint32_t skipped)
{
    static const char *seq = getenv("RECOMP_TRACE_TICKSEQ");
    if (seq) TraceTickSequence(seq, start, framesThisTick, flips, skipped);
    framesThisTick = 0;
    TraceGpuTexture(ms);
}

void request_snapshot() { pendingShot = true; }

void init_guest_renderer(float aspectX, float aspectY)
{
    if (getenv("RECOMP_TRACE_VIEWPORT"))
        fprintf(stderr, "viewport aspect %.3f x %.3f\n", aspectX, aspectY);
    DmaStart();
    CGs::Reset();
    textures.Init();
    g_vertex.Init(/*fixedFunctionLighting=*/true, aspectX, aspectY);
    CDma::SetVu1Handler(&g_vertex);
    CGraphic::SetDeferredPresent(true); // the guest renders on its task thread
}

extern "C" void N_dma_chain(void)
{
    uint32_t channel = ARG(0);
    if (channel >= CDma::kChannels) RT_Fatal("invalid DMA channel", channel);
    uint32_t regs = 0x60aa90 + channel * 0x90;
    DmaSync();
    if (channel == dma::VIF1) {
        ++framesThisTick;
        TraceFrameStats();
    }
    bool snapshot = channel == dma::VIF1 && pendingShot;
    if (snapshot) {
        if (getenv("RECOMP_SHOT_TRACE")) CGs::traceKicks = 2000;
        pendingShot = false;
        CGraphic::m_Config.snapshot = 1;
    }
    SubmitChain(channel, RD32(regs + 0x30), RD32(regs), snapshot);
    WR32(regs + 0x30, 0);
    WR32(regs, RD32(regs) & ~dma::CHCR_STR);
    RT_RETURN(0, 0);
}

// sceGsSwapDBuffDc copies both contexts' environments to register globals.
// The second set also updates the shared PRMODECONT, COLCLAMP and DTHE registers.
extern "C" void N_swap_draw_env(void)
{
    DmaSync();
    uint32_t dc = ARG(0), field = ARG(1);
    const uint32_t displayRegs[] = {0x607a08, 0x607a10, 0x607a28, 0x607a30, 0x607a50};
    for (unsigned i = 0; i < 5; ++i)
        memcpy(MEM + displayRegs[i], MEM + dc + field * 0x28 + i * 8, 8);
    static constexpr struct { uint32_t addr, reg; } env[] = {
        {0x607988, gs::FRAME_1}, {0x607998, gs::ZBUF_1}, {0x607880, gs::XYOFFSET_1},
        {0x607928, gs::SCISSOR_1}, {0x607890, gs::PRMODECONT}, {0x607958, gs::COLCLAMP},
        {0x607950, gs::DTHE}, {0x607960, gs::TEST_1}, {0x607990, gs::FRAME_2},
        {0x6079a0, gs::ZBUF_2}, {0x607888, gs::XYOFFSET_2}, {0x607930, gs::SCISSOR_2},
        {0x607890, gs::PRMODECONT}, {0x607958, gs::COLCLAMP}, {0x607950, gs::DTHE},
        {0x607968, gs::TEST_2}
    };
    uint32_t src = dc + (field ? 0x170 : 0) + 0x60;
    for (const auto &r : env) {
        memcpy(MEM + r.addr, MEM + src, 8);
        CGs::WriteReg(r.reg, uint64_t(RD32(src + 4)) << 32 | RD32(src));
        src += 16;
    }
    RT_RETURN(0, 0);
}

extern "C" void N_texture_load(void)
{
    DmaSync();
    if (getenv("RECOMP_TRACE_TEX")) fprintf(stderr, "texture load %08x\n", ARG(0));
    RT_RETURN(textures.Load(reinterpret_cast<TXMHEADER *>(MEM + ARG(0)), ARG(1) != 0), 8);
}

extern "C" void N_texture_unload(void)
{
    DmaSync();
    if (getenv("RECOMP_TRACE_TEX")) fprintf(stderr, "texture unload %08x\n", ARG(0));
    if (ARG(0)) textures.Unload(reinterpret_cast<TXMHEADER *>(MEM + ARG(0)));
    RT_RETURN(0, 4);
}

extern "C" void N_texture_update(void)
{
    DmaSync();
    RT_RETURN(textures.Update(reinterpret_cast<TXMHEADER *>(MEM + ARG(0)), MEM + ARG(1),
                              (int)ARG(2), (int)ARG(3)), 16);
}

extern "C" void N_model_register(void)
{
    DmaSync();
    uint8_t *model = MEM + ARG(0);
    uint32_t list = ARG(1);
    std::vector<TXMHEADER *> records;
    for (unsigned i = 0; list && i < model[1]; ++i) {
        uint16_t index = RD16(ARG(0) + 2 + i * 6);
        if (records.size() <= index) records.resize(index + 1);
        records[index] = reinterpret_cast<TXMHEADER *>(MEM + RD32(list + 8 * index));
    }
    RT_RETURN(g_vertex.RegisterModel(model, records.data(), records.size(), &textures), 12);
}

extern "C" void N_model_unregister(void)
{
    DmaSync();
    if (ARG(0)) g_vertex.UnregisterModel(MEM + ARG(0));
    RT_RETURN(1, 4);
}

// CGraphic::SetGamma is cdecl. Keep the guest's saved value in sync.
extern "C" void N_gamma()
{
    DmaSync();
    float gamma = RDF32(R.esp + 4);
    if (gamma > 0 && ARG(1)) WRF32(0x4b2100, gamma);
    RT_RETURN(CGraphic::SetGamma(gamma, ARG(1) != 0), 0);
}

// D3DXVec2Transform, including the SSE implementation's addition order.
// Read all input before writing because the result may alias the source.
extern "C" void N_transform_vec2()
{
    uint32_t dst = ARG(0), src = ARG(1), matrix = ARG(2);
    float x = RDF32(src), y = RDF32(src + 4), result[4];
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t p = matrix + 4 * i;
        result[i] = (x * RDF32(p) + RDF32(p + 48)) + y * RDF32(p + 16);
    }
    memcpy(MEM + dst, result, sizeof(result));
    RT_RETURN(dst, 12);
}

void sync_guest_renderer() { DmaSync(); }
uint64_t render_load_ns() { return RenderLoadNs(); }
double dma_wait_ms() { return DmaWaitMs(); }
