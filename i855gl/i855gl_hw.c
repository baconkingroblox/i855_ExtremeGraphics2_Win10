/*
 * i855gl_hw.c — Intel 855GM (Gen 2) Hardware Ring / GTT / State / Present Backend
 * Built directly on our bare-metal-verified i855kmdod v1.2 D3DKMTEscape protocol.
 */
#include "i855gl_internal.h"

/* Minimal D3DKMT interface from gdi32.dll */
typedef LONG NTSTATUS;
typedef UINT D3DKMT_HANDLE;

typedef struct _D3DKMT_OPENADAPTERFROMHDC {
    HDC hDc;
    D3DKMT_HANDLE hAdapter;
    LUID AdapterLuid;
    UINT VidPnSourceId;
} D3DKMT_OPENADAPTERFROMHDC;

typedef struct _D3DKMT_CLOSEADAPTER {
    D3DKMT_HANDLE hAdapter;
} D3DKMT_CLOSEADAPTER;

typedef struct _D3DKMT_ESCAPE {
    D3DKMT_HANDLE hAdapter;
    D3DKMT_HANDLE hDevice;
    UINT Type;
    UINT Flags;
    VOID* pPrivateDriverData;
    UINT PrivateDriverDataSize;
    D3DKMT_HANDLE hContext;
} D3DKMT_ESCAPE;

typedef NTSTATUS (APIENTRY *PFN_OpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC*);
typedef NTSTATUS (APIENTRY *PFN_CloseAdapter)(D3DKMT_CLOSEADAPTER*);
typedef NTSTATUS (APIENTRY *PFN_Escape)(D3DKMT_ESCAPE*);

/* Proven Gen 2 (i830/855GM) hardware commands */
#define CMD_MI (0x0u << 29)
#define CMD_2D (0x2u << 29)
#define CMD_3D (0x3u << 29)

#define MI_NOOP            0u
#define MI_FLUSH_MAP_CACHE (CMD_MI | (0x04u << 23) | 1u)
#define XY_COLOR_BLT_32    (CMD_2D | (0x50u << 22) | (1u << 21) | (1u << 20) | 4u)
#define BR13_8888_PAT      ((3u << 24) | (0xF0u << 16))

#define _3DSTATE_DFLT_DIFFUSE_CMD       (CMD_3D | (0x1du << 24) | (0x99u << 16))
#define _3DSTATE_DFLT_SPEC_CMD          (CMD_3D | (0x1du << 24) | (0x9au << 16))
#define _3DSTATE_DFLT_Z_CMD             (CMD_3D | (0x1du << 24) | (0x98u << 16))
#define _3DSTATE_FOG_MODE_CMD           (CMD_3D | (0x1du << 24) | (0x89u << 16) | 2u)
#define _3DSTATE_MAP_TEX_STREAM_CMD     (CMD_3D | (0x1cu << 24) | (0x05u << 19))
#define _3DSTATE_MAP_COORD_TRANSFORM    (CMD_3D | (0x1du << 24) | (0x8cu << 16))
#define _3DSTATE_VERTEX_TRANSFORM       (CMD_3D | (0x1du << 24) | (0x8bu << 16))
#define _3DSTATE_W_STATE_CMD            (CMD_3D | (0x1du << 24) | (0x8du << 16) | 1u)
#define _3DSTATE_COLOR_FACTOR_CMD       (CMD_3D | (0x1du << 24) | (0x01u << 16))
#define _3DSTATE_COLOR_FACTOR_N_CMD(s)  (CMD_3D | (0x1du << 24) | ((0x90u + (s)) << 16))
#define _3DSTATE_BUF_INFO_CMD           (CMD_3D | (0x1du << 24) | (0x8eu << 16) | 1u)
#define _3DSTATE_DST_BUF_VARS_CMD       (CMD_3D | (0x1du << 24) | (0x85u << 16))
#define _3DSTATE_DRAW_RECT_CMD          (CMD_3D | (0x1du << 24) | (0x80u << 16) | 3u)
#define _3DSTATE_SCISSOR_RECT_0_CMD     (CMD_3D | (0x1du << 24) | (0x81u << 16) | 1u)
#define _3DSTATE_SCISSOR_ENABLE_CMD     (CMD_3D | (0x1cu << 24) | (0x10u << 19))
#define _3DSTATE_ENABLES_1_CMD          (CMD_3D | (0x03u << 24))
#define _3DSTATE_ENABLES_2_CMD          (CMD_3D | (0x04u << 24))
#define _3DSTATE_VFT0_CMD               (CMD_3D | (0x05u << 24))
#define _3DSTATE_AA_CMD                 (CMD_3D | (0x06u << 24))
#define _3DSTATE_RASTER_RULES_CMD       (CMD_3D | (0x07u << 24))
#define _3DSTATE_MODES_1_CMD            (CMD_3D | (0x08u << 24))
#define _3DSTATE_STENCIL_TEST_CMD       (CMD_3D | (0x09u << 24))
#define _3DSTATE_VFT1_CMD               (CMD_3D | (0x0au << 24))
#define _3DSTATE_INDPT_ALPHA_BLEND_CMD  (CMD_3D | (0x0bu << 24))
#define _3DSTATE_MODES_5_CMD            (CMD_3D | (0x0cu << 24))
#define _3DSTATE_MODES_2_CMD            (CMD_3D | (0x0fu << 24))
#define _3DSTATE_MODES_3_CMD            (CMD_3D | (0x02u << 24))
#define _3DSTATE_FOG_COLOR_CMD          (CMD_3D | (0x15u << 24))
#define _3DSTATE_MODES_4_CMD            (CMD_3D | (0x16u << 24))
#define _3DSTATE_CONST_BLEND_COLOR_CMD  (CMD_3D | (0x1du << 24) | (0x88u << 16))
#define _3DSTATE_MAP_COORD_SETBIND_CMD  (CMD_3D | (0x1du << 24) | (0x02u << 16))
#define _3DSTATE_LOAD_STATE_IMM_2       (CMD_3D | (0x1du << 24) | (0x03u << 16))
#define _3DSTATE_MAP_COORD_SET_CMD      (CMD_3D | (0x1cu << 24) | (0x01u << 19))
#define _3DSTATE_MAP_CUBE               (CMD_3D | (0x1cu << 24) | (0x0au << 19))
#define _3DSTATE_STIPPLE                (CMD_3D | (0x1du << 24) | (0x83u << 16))
#define _3DPRIMITIVE                    (CMD_3D | (0x1fu << 24))

static PFN_OpenAdapterFromHdc g_pOpenAdapter = NULL;
static PFN_CloseAdapter       g_pCloseAdapter = NULL;
static PFN_Escape             g_pEscape = NULL;
static HDC                    g_adapterDc = NULL;
static D3DKMT_HANDLE          g_hAdapter = 0;
static int                    g_hwReady = 0;
static uint32_t               g_nativeW = 1024;
static uint32_t               g_nativeH = 768;
static int                    g_forceGdiPresent = 0;
static int                    g_syncBatch = 0;
static unsigned char*         g_ioStaging = NULL;
static unsigned char*         g_execStaging = NULL;
static CRITICAL_SECTION       g_hwCs;
static int                    g_hwCsInited = 0;
static int                    g_ringDirty = 0;
static struct {
    uint32_t ndw;
    uint32_t seq;
    uint32_t head[32];
} g_hist[4];
static int g_histIdx = 0;

int g_residentTexBos = 0;
#define I855GL_MAX_RESIDENT_TEX_BOS 180

static NTSTATUS do_escape(void* data, UINT size) {
    D3DKMT_ESCAPE esc;
    NTSTATUS st;
    if (!g_pEscape || !g_hAdapter) return -1;
    ZeroMemory(&esc, sizeof(esc));
    esc.hAdapter = g_hAdapter;
    esc.Type = 0; /* D3DKMT_ESCAPE_DRIVERPRIVATE */
    esc.pPrivateDriverData = data;
    esc.PrivateDriverDataSize = size;
    if (g_hwCsInited) EnterCriticalSection(&g_hwCs);
    st = g_pEscape(&esc);
    if (g_hwCsInited) LeaveCriticalSection(&g_hwCs);
    return st;
}

int hw_global_init(void) {
    HMODULE hGdi;
    DISPLAY_DEVICEA dd;
    char devName[64] = "\\\\.\\DISPLAY1";
    D3DKMT_OPENADAPTERFROMHDC oa;
    I855_ESC_INFO info;
    char envBuf[16];

    if (g_hwReady) return 1;
    if (!g_hwCsInited) {
        InitializeCriticalSection(&g_hwCs);
        g_hwCsInited = 1;
    }

    if (GetEnvironmentVariableA("I855GL_GDI_PRESENT", envBuf, sizeof(envBuf)) > 0 && envBuf[0] == '1') {
        g_forceGdiPresent = 1;
    }
    if (GetEnvironmentVariableA("I855GL_SYNC_BATCH", envBuf, sizeof(envBuf)) > 0 && envBuf[0] == '1') {
        g_syncBatch = 1;
    }

    hGdi = GetModuleHandleA("gdi32.dll");
    if (!hGdi) hGdi = LoadLibraryA("gdi32.dll");
    if (!hGdi) return 0;

    g_pOpenAdapter  = (PFN_OpenAdapterFromHdc)GetProcAddress(hGdi, "D3DKMTOpenAdapterFromHdc");
    g_pCloseAdapter = (PFN_CloseAdapter)GetProcAddress(hGdi, "D3DKMTCloseAdapter");
    g_pEscape       = (PFN_Escape)GetProcAddress(hGdi, "D3DKMTEscape");
    if (!g_pOpenAdapter || !g_pCloseAdapter || !g_pEscape) return 0;

    ZeroMemory(&dd, sizeof(dd));
    dd.cb = sizeof(dd);
    {
        DWORD idx;
        for (idx = 0; EnumDisplayDevicesA(NULL, idx, &dd, 0); ++idx) {
            if ((dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && dd.DeviceName[0]) {
                lstrcpynA(devName, dd.DeviceName, sizeof(devName));
                break;
            }
        }
    }

    g_adapterDc = CreateDCA(devName, NULL, NULL, NULL);
    if (!g_adapterDc) return 0;

    ZeroMemory(&oa, sizeof(oa));
    oa.hDc = g_adapterDc;
    if (g_pOpenAdapter(&oa) != 0) {
        DeleteDC(g_adapterDc);
        g_adapterDc = NULL;
        return 0;
    }
    g_hAdapter = oa.hAdapter;

    ZeroMemory(&info, sizeof(info));
    info.Hdr.Magic   = I855_ESC_MAGIC;
    info.Hdr.Version = I855_ESC_VERSION;
    info.Hdr.Op      = I855_ESC_GET_INFO;
    if (do_escape(&info, sizeof(info)) != 0 || info.Hdr.Status != I855_ESC_OK || !info.RingReady) {
        D3DKMT_CLOSEADAPTER ca;
        ca.hAdapter = g_hAdapter;
        g_pCloseAdapter(&ca);
        g_hAdapter = 0;
        DeleteDC(g_adapterDc);
        g_adapterDc = NULL;
        return 0;
    }

    g_nativeW = info.NativeWidth ? info.NativeWidth : 1024u;
    g_nativeH = info.NativeHeight ? info.NativeHeight : 768u;

    g_ioStaging   = (unsigned char*)malloc(sizeof(I855_ESC_BO_IO) + I855_MAX_IO_BYTES);
    g_execStaging = (unsigned char*)malloc(sizeof(I855_ESC_EXEC) + I855_MAX_EXEC_DWORDS * sizeof(uint32_t));
    if (!g_ioStaging || !g_execStaging) return 0;

    g_hwReady = 1;
    return 1;
}

void hw_global_shutdown(void) {
    if (g_hAdapter) {
        I855_ESC_HDR req;
        D3DKMT_CLOSEADAPTER ca;
        ZeroMemory(&req, sizeof(req));
        req.Magic   = I855_ESC_MAGIC;
        req.Version = I855_ESC_VERSION;
        req.Op      = I855_ESC_CLEANUP_PID;
        do_escape(&req, sizeof(req));

        ca.hAdapter = g_hAdapter;
        g_pCloseAdapter(&ca);
        g_hAdapter = 0;
    }
    if (g_adapterDc) {
        DeleteDC(g_adapterDc);
        g_adapterDc = NULL;
    }
    if (g_ioStaging)   { free(g_ioStaging);   g_ioStaging = NULL; }
    if (g_execStaging) { free(g_execStaging); g_execStaging = NULL; }
    g_hwReady = 0;
}

int hw_is_ready(void) {
    return g_hwReady;
}

void hw_get_screen_size(uint32_t* w, uint32_t* h) {
    if (w) *w = g_nativeW;
    if (h) *h = g_nativeH;
}

unsigned long hw_alloc_bo(unsigned long size, unsigned long flags, unsigned long* outGtt) {
    I855_ESC_ALLOC req;
    if (!g_hwReady || size == 0) return 0;
    ZeroMemory(&req, sizeof(req));
    req.Hdr.Magic   = I855_ESC_MAGIC;
    req.Hdr.Version = I855_ESC_VERSION;
    req.Hdr.Op      = I855_ESC_ALLOC_BO;
    req.Size        = size;
    req.Flags       = flags;
    if (do_escape(&req, sizeof(req)) != 0 || req.Hdr.Status != I855_ESC_OK) return 0;
    if (outGtt) *outGtt = req.GttOffset;
    return req.Handle;
}

void hw_free_bo(unsigned long handle) {
    I855_ESC_FREE req;
    if (!g_hwReady || !handle) return;
    ZeroMemory(&req, sizeof(req));
    req.Hdr.Magic   = I855_ESC_MAGIC;
    req.Hdr.Version = I855_ESC_VERSION;
    req.Hdr.Op      = I855_ESC_FREE_BO;
    req.Handle      = handle;
    do_escape(&req, sizeof(req));
}

int hw_write_bo(unsigned long handle, unsigned long offset, const void* src, unsigned long size) {
    unsigned long pos = 0;
    int ok = 1;
    if (!g_hwReady || !handle || !g_ioStaging) return 0;
    EnterCriticalSection(&g_hwCs);
    while (pos < size) {
        I855_ESC_BO_IO* io = (I855_ESC_BO_IO*)g_ioStaging;
        unsigned long chunk = size - pos;
        if (chunk > I855_MAX_IO_BYTES) chunk = I855_MAX_IO_BYTES;
        ZeroMemory(io, sizeof(*io));
        io->Hdr.Magic   = I855_ESC_MAGIC;
        io->Hdr.Version = I855_ESC_VERSION;
        io->Hdr.Op      = I855_ESC_WRITE_BO;
        io->Handle      = handle;
        io->Offset      = offset + pos;
        io->Size        = chunk;
        memcpy(io + 1, (const unsigned char*)src + pos, chunk);
        if (do_escape(g_ioStaging, (UINT)(sizeof(*io) + chunk)) != 0 || io->Hdr.Status != I855_ESC_OK) {
            ok = 0;
            break;
        }
        pos += chunk;
    }
    LeaveCriticalSection(&g_hwCs);
    return ok;
}

int hw_read_bo(unsigned long handle, unsigned long offset, void* dst, unsigned long size) {
    unsigned long pos = 0;
    int ok = 1;
    if (!g_hwReady || !handle || !g_ioStaging) return 0;
    EnterCriticalSection(&g_hwCs);
    while (pos < size) {
        I855_ESC_BO_IO* io = (I855_ESC_BO_IO*)g_ioStaging;
        unsigned long chunk = size - pos;
        if (chunk > I855_MAX_IO_BYTES) chunk = I855_MAX_IO_BYTES;
        ZeroMemory(io, sizeof(*io));
        io->Hdr.Magic   = I855_ESC_MAGIC;
        io->Hdr.Version = I855_ESC_VERSION;
        io->Hdr.Op      = I855_ESC_READ_BO;
        io->Handle      = handle;
        io->Offset      = offset + pos;
        io->Size        = chunk;
        if (do_escape(g_ioStaging, (UINT)(sizeof(*io) + chunk)) != 0 || io->Hdr.Status != I855_ESC_OK) {
            ok = 0;
            break;
        }
        memcpy((unsigned char*)dst + pos, io + 1, chunk);
        pos += chunk;
    }
    LeaveCriticalSection(&g_hwCs);
    return ok;
}

static void hw_reset_ring_locked(void) {
    I855_ESC_HDR req;
    ZeroMemory(&req, sizeof(req));
    req.Magic   = I855_ESC_MAGIC;
    req.Version = I855_ESC_VERSION;
    req.Op      = I855_ESC_RESET_RING;
    do_escape(&req, sizeof(req));
}

static void log_gpu_err_locked(
    const char* tag,
    unsigned long status,
    unsigned long completedSeq,
    unsigned long seqno,
    const I855GLContext* ctx
    )
{
    static int loggedErrCount = 0;
    I855_ESC_DUMP_RING_REQ dr;
    FILE* ef;
    if (loggedErrCount >= 3) return;
    loggedErrCount++;

    ZeroMemory(&dr, sizeof(dr));
    dr.Hdr.Magic   = I855_ESC_MAGIC;
    dr.Hdr.Version = I855_ESC_VERSION;
    dr.Hdr.Op      = I855_ESC_DUMP_RING;
    do_escape(&dr, sizeof(dr));

    ef = fopen("C:\\Users\\user\\i855gl_err.log", "a");
    if (ef) {
        uint32_t i;
        int h;
        fprintf(ef, "=== %s pid=%lu status=%lu ndw=%u seq=%lu/%lu head=0x%08lX tail=0x%08lX instdone=0x%08lX eir=0x%08lX esr=0x%08lX ipeir=0x%08lX ipehr=0x%08lX ===\n",
                tag, (unsigned long)GetCurrentProcessId(),
                status, ctx ? ctx->batchCount : 0u, completedSeq, seqno,
                dr.PrbHead, dr.PrbTail, dr.InstDone, dr.Eir, dr.Esr,
                dr.Ipeir, dr.Ipehr);
        fprintf(ef, "RING_DUMP start=0x%05lX (HEAD=0x%05lX):\n", dr.StartByteOff, dr.PrbHead & 0x1FFFFu);
        for (i = 0; i < 64u; ++i) {
            unsigned long off = (dr.StartByteOff + i * 4u) & 0x1FFFFu;
            fprintf(ef, "  %s0x%05lX: 0x%08lX%s",
                    (off == (dr.PrbHead & 0x1FFFFu)) ? ">>" : "  ",
                    off, dr.Dwords[i], ((i & 3u) == 3u) ? "\n" : "");
        }
        fprintf(ef, "RECENT_BATCHES (histIdx=%d):\n", g_histIdx);
        for (h = 0; h < 4; ++h) {
            int s = (g_histIdx - 4 + h) & 3;
            uint32_t n = g_hist[s].ndw < 32u ? g_hist[s].ndw : 32u;
            fprintf(ef, "  [hist %d] seq=%u ndw=%u:", h, g_hist[s].seq, g_hist[s].ndw);
            for (i = 0; i < n; ++i) {
                fprintf(ef, "%s0x%08X", ((i & 7u) == 0u) ? "\n    " : " ", g_hist[s].head[i]);
            }
            fprintf(ef, "\n");
        }
        if (ctx && ctx->batchCount > 0) {
            fprintf(ef, "CUR_BATCH (%u dwords):\n", ctx->batchCount);
            for (i = 0; i < ctx->batchCount && i < 128u; ++i) {
                fprintf(ef, "  [%03u] 0x%08X%s", i, ctx->batch[i], ((i & 7u) == 7u) ? "\n" : "");
            }
            fprintf(ef, "\n");
        }
        fclose(ef);
    }
}

void hw_flush_batch(I855GLContext* ctx, int waitIdle) {
    I855_ESC_EXEC* ex;
    UINT total;
    int slot;
    if (!ctx || !g_hwReady || !g_execStaging) return;
    if (ctx->batchCount == 0 && !waitIdle) return;
    if (g_syncBatch) waitIdle = 1;

    EnterCriticalSection(&g_hwCs);
    if (ctx->batchCount == 0 && !g_ringDirty) {
        LeaveCriticalSection(&g_hwCs);
        return;
    }
    slot = g_histIdx & 3;
    g_hist[slot].ndw = ctx->batchCount;
    g_hist[slot].seq = 0;
    {
        uint32_t k, n = ctx->batchCount < 32u ? ctx->batchCount : 32u;
        for (k = 0; k < n; ++k) g_hist[slot].head[k] = ctx->batch[k];
    }

    ex = (I855_ESC_EXEC*)g_execStaging;
    ZeroMemory(ex, sizeof(*ex));
    ex->Hdr.Magic   = I855_ESC_MAGIC;
    ex->Hdr.Version = I855_ESC_VERSION;
    ex->Hdr.Op      = I855_ESC_EXEC_RING;
    ex->NumDwords   = ctx->batchCount;
    ex->Flags       = I855_EXEC_FLUSH | (waitIdle ? I855_EXEC_WAIT_IDLE : 0u);
    if (ctx->batchCount > 0) {
        memcpy(ex + 1, ctx->batch, ctx->batchCount * sizeof(uint32_t));
        g_ringDirty = 1;
    }
    total = (UINT)(sizeof(I855_ESC_EXEC) + ctx->batchCount * sizeof(uint32_t));
    do_escape(g_execStaging, total);
    if (waitIdle && ex->Hdr.Status == I855_ESC_OK) {
        g_ringDirty = 0;
    }
    g_hist[slot].seq = ex->Seqno;
    g_histIdx++;

    if (ex->Hdr.Status != I855_ESC_OK || ex->Eir != 0) {
        log_gpu_err_locked("GPU_ERR", ex->Hdr.Status, ex->CompletedSeqno, ex->Seqno, ctx);
        hw_reset_ring_locked();
        g_ringDirty = 0;
        ctx->hwStateDirty = 1;
    }
    ctx->batchCount = 0;
    LeaveCriticalSection(&g_hwCs);
}

static __forceinline void batch_ensure(I855GLContext* ctx, uint32_t needed) {
    if (ctx->batchCount + needed >= I855GL_BATCH_MAX) {
        hw_flush_batch(ctx, 0);
    }
}

static __forceinline void batch_emit(I855GLContext* ctx, uint32_t dw) {
    ctx->batch[ctx->batchCount++] = dw;
}

static void emit_gen2_invariant(I855GLContext* ctx) {
    int i;
    batch_ensure(ctx, 64);
    for (i = 0; i < 4; ++i) batch_emit(ctx, _3DSTATE_MAP_CUBE | ((uint32_t)i << 16));
    batch_emit(ctx, _3DSTATE_DFLT_DIFFUSE_CMD); batch_emit(ctx, 0xFFFFFFFFu);
    batch_emit(ctx, _3DSTATE_DFLT_SPEC_CMD);    batch_emit(ctx, 0xFF000000u); /* fog=255 (no fog), spec=0 */
    batch_emit(ctx, _3DSTATE_DFLT_Z_CMD);       batch_emit(ctx, 0u);
    /* Vertex fog mode (Mesa i830_vtbl.c:314: FOGFUNC_VERTEX=0 so VFT0_SPEC alpha drives fog!) */
    batch_emit(ctx, _3DSTATE_FOG_MODE_CMD);
    batch_emit(ctx, (1u << 31) | (0u << 28) | (1u << 27) | (1u << 24) | (1u << 23));
    batch_emit(ctx, 0u);
    batch_emit(ctx, 0u);
    for (i = 0; i < 4; ++i) {
        batch_emit(ctx, _3DSTATE_MAP_TEX_STREAM_CMD | ((uint32_t)i << 16) |
                   (1u << 12) | (1u << 7) | ((uint32_t)i << 4) | (1u << 3) | (uint32_t)i);
    }
    for (i = 0; i < 4; ++i) {
        batch_emit(ctx, _3DSTATE_MAP_COORD_TRANSFORM);
        batch_emit(ctx, (1u << 28) | ((uint32_t)i << 29));
    }
    batch_emit(ctx, _3DSTATE_RASTER_RULES_CMD | (1u<<15) | (1u<<13) | (1u<<8) | (1u<<5) | (1u<<2) | (1u<<6) | (2u<<3) | 2u);
    batch_emit(ctx, _3DSTATE_VERTEX_TRANSFORM); batch_emit(ctx, (1u << 31) | (1u << 29));
    batch_emit(ctx, _3DSTATE_W_STATE_CMD); batch_emit(ctx, 0x00000008u); batch_emit(ctx, 0x3F800000u);
    batch_emit(ctx, _3DSTATE_COLOR_FACTOR_CMD); batch_emit(ctx, 0x80808080u);
    batch_emit(ctx, _3DSTATE_MAP_COORD_SETBIND_CMD); batch_emit(ctx, 0x0000BA98u);
    batch_emit(ctx, _3DSTATE_STENCIL_TEST_CMD | (1u<<23) | (1u<<13) | (1u<<8));
    batch_emit(ctx, _3DSTATE_STIPPLE); batch_emit(ctx, 0u);
    batch_emit(ctx, _3DSTATE_CONST_BLEND_COLOR_CMD); batch_emit(ctx, 0u);
    ctx->hwInitedFrame = 1;
}

void hw_destroy_fb(I855GLContext* ctx) {
    if (!ctx) return;
    hw_flush_batch(ctx, 1);
    if (ctx->boColor) { hw_free_bo(ctx->boColor); ctx->boColor = 0; ctx->gttColor = 0; }
    if (ctx->boDepth) { hw_free_bo(ctx->boDepth); ctx->boDepth = 0; ctx->gttDepth = 0; }
    ctx->fbWidth = 0;
    ctx->fbHeight = 0;
    ctx->fbPitch = 0;
}

void hw_ensure_fb(I855GLContext* ctx, int w, int h) {
    uint32_t pitch, bytes;
    if (!ctx || !g_hwReady) return;
    if (w < 16) w = 16;
    if (h < 16) h = 16;
    if (w > 2048) w = 2048;
    if (h > 2048) h = 2048;
    if (ctx->boColor && ctx->fbWidth == w && ctx->fbHeight == h) return;

    hw_destroy_fb(ctx);

    /* Align pitch to 64 bytes (optimal 855GM cacheline stride) */
    pitch = ((uint32_t)w * 4u + 63u) & ~63u;
    bytes = pitch * (uint32_t)h;

    ctx->boColor = hw_alloc_bo(bytes, 0, &ctx->gttColor);
    ctx->boDepth = hw_alloc_bo(bytes, 0, &ctx->gttDepth);
    if (!ctx->boColor || !ctx->boDepth) {
        hw_destroy_fb(ctx);
        return;
    }

    ctx->fbWidth  = w;
    ctx->fbHeight = h;
    ctx->fbPitch  = pitch;
    ctx->hwStateDirty = 1;
    ctx->hwInitedFrame = 0;
}

static uint32_t pack_bgra_f(float r, float g, float b, float a) {
    int ir = (int)(r * 255.0f + 0.5f);
    int ig = (int)(g * 255.0f + 0.5f);
    int ib = (int)(b * 255.0f + 0.5f);
    int ia = (int)(a * 255.0f + 0.5f);
    if (ir < 0) ir = 0; if (ir > 255) ir = 255;
    if (ig < 0) ig = 0; if (ig > 255) ig = 255;
    if (ib < 0) ib = 0; if (ib > 255) ib = 255;
    if (ia < 0) ia = 0; if (ia > 255) ia = 255;
    return ((uint32_t)ia << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
}

void hw_clear(I855GLContext* ctx, GLbitfield mask) {
    int x1 = 0, y1 = 0, x2, y2;
    if (!ctx || !ctx->boColor || !ctx->boDepth) return;
    x2 = ctx->fbWidth;
    y2 = ctx->fbHeight;

    if (ctx->scissorTest) {
        x1 = ctx->scX;
        y1 = ctx->fbHeight - (ctx->scY + ctx->scH);
        x2 = x1 + ctx->scW;
        y2 = y1 + ctx->scH;
        if (x1 < 0) x1 = 0;
        if (y1 < 0) y1 = 0;
        if (x2 > ctx->fbWidth)  x2 = ctx->fbWidth;
        if (y2 > ctx->fbHeight) y2 = ctx->fbHeight;
        if (x2 <= x1 || y2 <= y1) return;
    }

    batch_ensure(ctx, 16);
    if (mask & GL_COLOR_BUFFER_BIT) {
        uint32_t col = pack_bgra_f(ctx->clearColor[0], ctx->clearColor[1], ctx->clearColor[2], ctx->clearColor[3]);
        batch_emit(ctx, XY_COLOR_BLT_32);
        batch_emit(ctx, BR13_8888_PAT | (ctx->fbPitch & 0xFFFFu));
        batch_emit(ctx, ((uint32_t)y1 << 16) | (uint32_t)x1);
        batch_emit(ctx, ((uint32_t)y2 << 16) | (uint32_t)x2);
        batch_emit(ctx, ctx->gttColor);
        batch_emit(ctx, col);
    }
    if (mask & GL_DEPTH_BUFFER_BIT) {
        double cd = ctx->clearDepth;
        uint32_t zval;
        if (cd < 0.0) cd = 0.0;
        if (cd > 1.0) cd = 1.0;
        zval = (uint32_t)(cd * 16777215.0 + 0.5) & 0x00FFFFFFu;
        batch_emit(ctx, XY_COLOR_BLT_32);
        batch_emit(ctx, BR13_8888_PAT | (ctx->fbPitch & 0xFFFFu));
        batch_emit(ctx, ((uint32_t)y1 << 16) | (uint32_t)x1);
        batch_emit(ctx, ((uint32_t)y2 << 16) | (uint32_t)x2);
        batch_emit(ctx, ctx->gttDepth);
        batch_emit(ctx, zval);
    }
    batch_emit(ctx, MI_FLUSH_MAP_CACHE);
}

static void evict_lru_texture(I855GLContext* ctx, GLTexObj* protectTex) {
    int i, bestIdx = -1;
    uint64_t bestSeq = (uint64_t)-1;
    for (i = 1; i < I855GL_MAX_TEXTURES; ++i) {
        GLTexObj* t = &g_textures[i];
        if (t->used && t->boHandle && t != protectTex && t->lastUsedSeq < bestSeq) {
            /* Don't evict currently bound textures */
            if (ctx->texUnits[0].boundTex == (GLuint)i || ctx->texUnits[1].boundTex == (GLuint)i) continue;
            bestSeq = t->lastUsedSeq;
            bestIdx = i;
        }
    }
    if (bestIdx >= 0) {
        hw_flush_batch(ctx, 1);
        hw_free_bo(g_textures[bestIdx].boHandle);
        g_textures[bestIdx].boHandle = 0;
        g_textures[bestIdx].gttOffset = 0;
        g_textures[bestIdx].boDirty = 1;
        if (g_residentTexBos > 0) g_residentTexBos--;
    }
}

void hw_free_tex_bo(I855GLContext* ctx, GLTexObj* tex) {
    if (!tex || !tex->boHandle) return;
    if (ctx) hw_flush_batch(ctx, 1);
    hw_free_bo(tex->boHandle);
    tex->boHandle = 0;
    tex->gttOffset = 0;
    tex->boDirty = 1;
    if (g_residentTexBos > 0) g_residentTexBos--;
}

void hw_ensure_tex_resident(I855GLContext* ctx, GLTexObj* tex) {
    uint32_t bytes;
    if (!tex || !tex->pixels || tex->width == 0 || tex->height == 0) return;
    tex->lastUsedSeq = ++ctx->texUseClock;
    bytes = tex->pitch * tex->height;

    if (!tex->boHandle) {
        while (g_residentTexBos >= I855GL_MAX_RESIDENT_TEX_BOS) {
            evict_lru_texture(ctx, tex);
            if (g_residentTexBos >= I855GL_MAX_RESIDENT_TEX_BOS) break;
        }
        tex->boHandle = hw_alloc_bo(bytes, 0, &tex->gttOffset);
        if (!tex->boHandle) {
            evict_lru_texture(ctx, tex);
            tex->boHandle = hw_alloc_bo(bytes, 0, &tex->gttOffset);
        }
        if (tex->boHandle) {
            g_residentTexBos++;
            tex->boDirty = 1;
            tex->dirtyBandCount = 1;
            tex->dirtyBandY0[0] = 0;
            tex->dirtyBandY1[0] = (int)tex->height;
        }
    }

    if (tex->boHandle && tex->boDirty) {
        int b;
        hw_flush_batch(ctx, 1);
        if (tex->dirtyBandCount <= 0) {
            hw_write_bo(tex->boHandle, 0, tex->pixels, bytes);
        } else {
            for (b = 0; b < tex->dirtyBandCount; ++b) {
                int y0 = tex->dirtyBandY0[b];
                int y1 = tex->dirtyBandY1[b];
                unsigned long byteOff, byteLen;
                if (y0 < 0) y0 = 0;
                if (y1 > (int)tex->height) y1 = (int)tex->height;
                if (y0 < y1) {
                    byteOff = (unsigned long)y0 * tex->pitch;
                    byteLen = (unsigned long)(y1 - y0) * tex->pitch;
                    hw_write_bo(tex->boHandle, byteOff, (const unsigned char*)tex->pixels + byteOff, byteLen);
                }
            }
        }
        tex->boDirty = 0;
        tex->dirtyBandCount = 0;
        batch_ensure(ctx, 2);
        batch_emit(ctx, MI_FLUSH_MAP_CACHE);
    }
}

static uint32_t gl_to_hw_cmp(GLenum func) {
    switch (func) {
    case GL_ALWAYS:   return 0u;
    case GL_NEVER:    return 1u;
    case GL_LESS:     return 2u;
    case GL_EQUAL:    return 3u;
    case GL_LEQUAL:   return 4u;
    case GL_GREATER:  return 5u;
    case GL_NOTEQUAL: return 6u;
    case GL_GEQUAL:   return 7u;
    default:          return 2u;
    }
}

static uint32_t gl_to_hw_blend(GLenum factor) {
    switch (factor) {
    case GL_ZERO:                return 0x01u;
    case GL_ONE:                 return 0x02u;
    case GL_SRC_COLOR:           return 0x03u;
    case GL_ONE_MINUS_SRC_COLOR: return 0x04u;
    case GL_SRC_ALPHA:           return 0x05u;
    case GL_ONE_MINUS_SRC_ALPHA: return 0x06u;
    case GL_DST_ALPHA:           return 0x07u;
    case GL_ONE_MINUS_DST_ALPHA: return 0x08u;
    case GL_DST_COLOR:           return 0x09u;
    case GL_ONE_MINUS_DST_COLOR: return 0x0Au;
    case GL_SRC_ALPHA_SATURATE:  return 0x0Bu;
    case GL_CONSTANT_COLOR:      return 0x0Cu;
    case GL_ONE_MINUS_CONSTANT_COLOR: return 0x0Du;
    case GL_CONSTANT_ALPHA:      return 0x0Eu;
    case GL_ONE_MINUS_CONSTANT_ALPHA: return 0x0Fu;
    default:                     return 0x02u;
    }
}

static uint32_t gl_to_hw_logicop(GLenum op) {
    switch (op) {
    case GL_CLEAR:         return 0x0u;
    case GL_NOR:           return 0x1u;
    case GL_AND_INVERTED:  return 0x2u;
    case GL_COPY_INVERTED: return 0x3u;
    case GL_AND_REVERSE:   return 0x4u;
    case GL_INVERT:        return 0x5u;
    case GL_XOR:           return 0x6u;
    case GL_NAND:          return 0x7u;
    case GL_AND:           return 0x8u;
    case GL_EQUIV:         return 0x9u;
    case GL_NOOP:          return 0xAu;
    case GL_OR_INVERTED:   return 0xBu;
    case GL_COPY:          return 0xCu;
    case GL_OR_REVERSE:    return 0xDu;
    case GL_OR:            return 0xEu;
    case GL_SET:           return 0xFu;
    default:               return 0xCu;
    }
}

static uint32_t gl_to_hw_wrap(GLenum w) {
    switch (w) {
    case GL_REPEAT:        return 0u; /* TEXCOORDMODE_WRAP */
    case GL_CLAMP:
    case GL_CLAMP_TO_EDGE: return 2u; /* TEXCOORDMODE_CLAMP */
    default:               return 0u;
    }
}

static void emit_tex_unit_hw(I855GLContext* ctx, int unit, GLTexObj* tex) {
    uint32_t magF = (tex->magFilter == GL_NEAREST) ? 0u : 1u;
    uint32_t minF = (tex->minFilter == GL_NEAREST || tex->minFilter == GL_NEAREST_MIPMAP_NEAREST || tex->minFilter == GL_NEAREST_MIPMAP_LINEAR) ? 0u : 1u;
    uint32_t wrapU = gl_to_hw_wrap(tex->wrapS);
    uint32_t wrapV = gl_to_hw_wrap(tex->wrapT);
    uint32_t tw = tex->width  ? tex->width  : 1u;
    uint32_t th = tex->height ? tex->height : 1u;
    uint32_t tp = (tex->pitch >= 4u) ? (tex->pitch / 4u) : 1u;
    if (tw > 2048u) tw = 2048u;
    if (th > 2048u) th = 2048u;
    if (tp > 2048u) tp = 2048u;

    batch_ensure(ctx, 12);
    batch_emit(ctx, _3DSTATE_LOAD_STATE_IMM_2 | (1u << (11 + unit)) | 4u);
    batch_emit(ctx, tex->gttOffset & ~3u);
    batch_emit(ctx, ((th - 1u) << 21) | ((tw - 1u) << 10) | (3u << 6) | (0u << 3)); /* 32BIT ARGB8888 */
    batch_emit(ctx, ((tp - 1u) << 21) | 0u); /* TM0S2_MAP_2D */
    batch_emit(ctx, (0u << 30) | (magF << 28) | (minF << 26)); /* MIP=NONE */
    batch_emit(ctx, 0u); /* border color */

    batch_emit(ctx, _3DSTATE_MAP_COORD_SET_CMD | ((uint32_t)unit << 16) |
               (1u << 15) | (1u << 14) |
               (1u << 7) | (wrapV << 4) |
               (1u << 3) | wrapU);
    batch_emit(ctx, _3DSTATE_MAP_CUBE | ((uint32_t)unit << 16));
}

void hw_emit_state_if_needed(I855GLContext* ctx, int needTexMask, int needFogSpec) {
    int texActive[I855GL_MAX_TEX_UNITS] = { 0, 0 };
    GLTexObj* texObj[I855GL_MAX_TEX_UNITS] = { NULL, NULL };
    int u, numTex = 0;
    uint32_t vft0;

    if (!ctx || !ctx->boColor || !ctx->boDepth) return;

    /* Make sure any enabled bound textures are resident in GTT */
    for (u = 0; u < I855GL_MAX_TEX_UNITS; ++u) {
        if ((needTexMask & (1 << u)) && ctx->texUnits[u].enabled) {
            GLuint id = ctx->texUnits[u].boundTex;
            if (id < I855GL_MAX_TEXTURES && g_textures[id].used && g_textures[id].pixels) {
                hw_ensure_tex_resident(ctx, &g_textures[id]);
                if (g_textures[id].boHandle) {
                    texActive[u] = 1;
                    texObj[u] = &g_textures[id];
                    numTex++;
                }
            }
        }
    }

    /* Vertex format: XYZW (4f) + DIFFUSE (1u) + optional SPEC/FOG (1u) + 2D texcoords per active unit */
    vft0 = _3DSTATE_VFT0_CMD | (2u << 1) | (1u << 6) |
           (needFogSpec ? (1u << 7) : 0u) |
           ((uint32_t)numTex << 8);

    if (!ctx->hwStateDirty && ctx->hwInitedFrame &&
        vft0 == ctx->hwCurVft0 &&
        texActive[0] == ctx->hwCurTexActive[0] &&
        texActive[1] == ctx->hwCurTexActive[1] &&
        (!texActive[0] || texObj[0]->gttOffset == ctx->hwCurTexGtt[0]) &&
        (!texActive[1] || texObj[1]->gttOffset == ctx->hwCurTexGtt[1])) {
        return;
    }

    if (!ctx->hwInitedFrame) {
        emit_gen2_invariant(ctx);
    }

    batch_ensure(ctx, 72);

    /* Render target & 32-bit Z24S8 depth buffer */
    batch_emit(ctx, _3DSTATE_BUF_INFO_CMD);
    batch_emit(ctx, (3u << 24) | ((ctx->fbPitch / 4u) << 2));
    batch_emit(ctx, ctx->gttColor);

    batch_emit(ctx, _3DSTATE_BUF_INFO_CMD);
    batch_emit(ctx, (7u << 24) | ((ctx->fbPitch / 4u) << 2));
    batch_emit(ctx, ctx->gttDepth);

    batch_emit(ctx, _3DSTATE_DST_BUF_VARS_CMD);
    batch_emit(ctx, (8u << 20) | (8u << 16) | (3u << 8) | (0u << 6) | (2u << 2)); /* ARGB8888 + Z24S8 */

    /* Drawing rectangle */
    batch_emit(ctx, _3DSTATE_DRAW_RECT_CMD);
    batch_emit(ctx, 0u);
    batch_emit(ctx, 0u);
    batch_emit(ctx, (((uint32_t)ctx->fbHeight - 1u) << 16) | ((uint32_t)ctx->fbWidth - 1u));
    batch_emit(ctx, 0u);
    batch_emit(ctx, MI_NOOP);

    /* Scissor rectangle (Y-flipped from OpenGL bottom-left to HW top-left) */
    if (ctx->scissorTest) {
        int sx1 = ctx->scX;
        int sy1 = ctx->fbHeight - (ctx->scY + ctx->scH);
        int sx2 = sx1 + ctx->scW - 1;
        int sy2 = sy1 + ctx->scH - 1;
        if (sx1 < 0) sx1 = 0; if (sx1 >= ctx->fbWidth)  sx1 = ctx->fbWidth - 1;
        if (sy1 < 0) sy1 = 0; if (sy1 >= ctx->fbHeight) sy1 = ctx->fbHeight - 1;
        if (sx2 < 0) sx2 = 0; if (sx2 >= ctx->fbWidth)  sx2 = ctx->fbWidth - 1;
        if (sy2 < 0) sy2 = 0; if (sy2 >= ctx->fbHeight) sy2 = ctx->fbHeight - 1;
        if (sx2 < sx1) sx2 = sx1;
        if (sy2 < sy1) sy2 = sy1;
        batch_emit(ctx, _3DSTATE_SCISSOR_RECT_0_CMD);
        batch_emit(ctx, ((uint32_t)sy1 << 16) | (uint32_t)sx1);
        batch_emit(ctx, ((uint32_t)sy2 << 16) | (uint32_t)sx2);
        batch_emit(ctx, _3DSTATE_SCISSOR_ENABLE_CMD | (1u << 1) | 1u);
    } else {
        batch_emit(ctx, _3DSTATE_SCISSOR_ENABLE_CMD | (1u << 1));
    }

    /* ENABLES_1: LogicOp, Stencil(off), DepthBias, SpecAdd(off), Fog, AlphaTest, Blend, DepthTest */
    {
        uint32_t e1 = _3DSTATE_ENABLES_1_CMD |
                      (1u << 23) | (ctx->logicOpEnabled ? (1u << 22) : 0u) |
                      (1u << 21) | /* DISABLE_STENCIL_TEST */
                      (1u << 11) | (ctx->polyOffsetFill ? (1u << 10) : 0u) |
                      (1u << 9)  | /* DISABLE_SPEC_ADD */
                      (1u << 7)  | ((ctx->fog && needFogSpec) ? (1u << 6) : 0u) |
                      (1u << 5)  | (ctx->alphaTest ? (1u << 4) : 0u) |
                      (1u << 3)  | ((ctx->blend && !ctx->logicOpEnabled) ? (1u << 2) : 0u) |
                      (1u << 1)  | (ctx->depthTest ? 1u : 0u);
        batch_emit(ctx, e1);
    }

    /* ENABLES_2: StencilWrite(off), TexCache(on), Dither, ColorMask (1=disable!), ColorWrite, DepthWrite */
    {
        int dw = (ctx->depthTest && ctx->depthMask) ? 1 : 0;
        uint32_t e2 = _3DSTATE_ENABLES_2_CMD |
                      (1u << 21) | /* DISABLE_STENCIL_WRITE */
                      (1u << 17) | (1u << 16) | /* ENABLE_TEX_CACHE */
                      (1u << 10) | /* ENABLE_COLOR_MASK */
                      (ctx->colorMask[3] ? 0u : (1u << 7)) |
                      (ctx->colorMask[0] ? 0u : (1u << 6)) |
                      (ctx->colorMask[1] ? 0u : (1u << 5)) |
                      (ctx->colorMask[2] ? 0u : (1u << 4)) |
                      (1u << 9) | (ctx->dither ? (1u << 8) : 0u) |
                      (1u << 3) | (1u << 2) | /* ENABLE_COLOR_WRITE */
                      (1u << 1) | (dw ? 1u : 0u);
        batch_emit(ctx, e2);
    }

    /* MODES_1 + INDPT_ALPHA_BLEND */
    {
        uint32_t sRgb = gl_to_hw_blend(ctx->blendSrcRgb);
        uint32_t dRgb = gl_to_hw_blend(ctx->blendDstRgb);
        uint32_t sA   = gl_to_hw_blend(ctx->blendSrcA);
        uint32_t dA   = gl_to_hw_blend(ctx->blendDstA);
        batch_emit(ctx, _3DSTATE_MODES_1_CMD | (1u << 21) | (1u << 11) | (sRgb << 6) | (1u << 5) | dRgb);
        if (sA != sRgb || dA != dRgb) {
            batch_emit(ctx, _3DSTATE_INDPT_ALPHA_BLEND_CMD | (1u << 23) | (1u << 22) |
                       (1u << 21) | (1u << 11) | (sA << 6) | (1u << 5) | dA);
        } else {
            batch_emit(ctx, _3DSTATE_INDPT_ALPHA_BLEND_CMD | (1u << 23) | (1u << 21));
        }
    }

    /* MODES_2: Global depth bias + Alpha test func + Alpha ref (0..255) */
    {
        int aref = (int)(ctx->alphaRef * 255.0f + 0.5f);
        int bias = 0;
        if (aref < 0) aref = 0; if (aref > 255) aref = 255;
        if (ctx->polyOffsetFill) {
            bias = (int)(ctx->polyOffsetUnits);
            if (bias < -128) bias = -128;
            if (bias > 127)  bias = 127;
        }
        batch_emit(ctx, _3DSTATE_MODES_2_CMD |
                   (1u << 22) | (((uint32_t)bias & 0xFFu) << 14) |
                   (1u << 13) | (gl_to_hw_cmp(ctx->alphaFunc) << 9) |
                   (1u << 8)  | ((uint32_t)aref & 0xFFu));
    }

    /* MODES_3: Depth func + Shade model + Cull NONE (T&L handles culling) */
    {
        uint32_t sh = (ctx->shadeModel == GL_FLAT) ? 1u : 0u;
        batch_emit(ctx, _3DSTATE_MODES_3_CMD |
                   (1u << 20) | (gl_to_hw_cmp(ctx->depthFunc) << 16) |
                   (1u << 11) | (sh << 10) |
                   (1u << 9)  | (sh << 8) |
                   (1u << 7)  | (sh << 6) |
                   (1u << 5)  | (sh << 4) |
                   (1u << 3)  | 1u); /* CULLMODE_NONE */
    }

    /* MODES_4: LogicOp */
    batch_emit(ctx, _3DSTATE_MODES_4_CMD | (1u << 23) | (gl_to_hw_logicop(ctx->logicOp) << 18) |
               (1u << 17) | (0xFFu << 8) | (1u << 16) | 0xFFu);

    /* MODES_5: Line width (half-pixels, 1..15) + Point width (1..255) */
    {
        int lw = (int)(ctx->lineWidth * 2.0f + 0.5f);
        int pw = (int)(ctx->pointSize + 0.5f);
        if (lw < 1) lw = 1; if (lw > 15) lw = 15;
        if (pw < 1) pw = 1; if (pw > 255) pw = 255;
        batch_emit(ctx, _3DSTATE_MODES_5_CMD | (1u << 23) |
                   (1u << 15) | ((uint32_t)lw << 10) |
                   (1u << 9)  | (uint32_t)pw);
    }

    /* AA_CMD */
    batch_emit(ctx, _3DSTATE_AA_CMD | (1u<<16) | (1u<<14) | (1u<<8) | (1u<<6) | (1u<<1) | (ctx->lineSmooth ? 1u : 0u));

    /* Fog color */
    {
        uint32_t fc = pack_bgra_f(ctx->fogColor[0], ctx->fogColor[1], ctx->fogColor[2], 0.0f) & 0x00FFFFFFu;
        batch_emit(ctx, _3DSTATE_FOG_COLOR_CMD | fc);
    }

    /* Vertex format & coord bindings */
    batch_emit(ctx, vft0);
    batch_emit(ctx, _3DSTATE_VFT1_CMD | 0u); /* All 2D texcoords */
    {
        uint32_t bind = 0;
        int vtxIdx = 0;
        for (u = 0; u < I855GL_MAX_TEX_UNITS; ++u) {
            if (texActive[u]) {
                bind |= ((uint32_t)(vtxIdx + 8) << (u * 4));
                vtxIdx++;
            } else {
                bind |= (0x01u << (u * 4)); /* TEXCOORDSRC_DEFAULT */
            }
        }
        batch_emit(ctx, _3DSTATE_MAP_COORD_SETBIND_CMD);
        batch_emit(ctx, bind);
    }

    /* Emit active texture samplers & combiner stages */
    if (numTex == 0) {
        /* Untextured: stage 0 outputs DIFFUSE */
        batch_emit(ctx, _3DSTATE_LOAD_STATE_IMM_2 | (1u << 7) | 1u);
        batch_emit(ctx, (1u << 31) | (1u << 25) | (3u << 6)); /* LAST_STAGE | ARG1 | DIFFUSE */
        batch_emit(ctx, (1u << 25) | (3u << 6));              /* ARG1 | DIFFUSE */
    } else {
        int stage = 0;
        for (u = 0; u < I855GL_MAX_TEX_UNITS; ++u) {
            uint32_t cblend, ablend;
            uint32_t prevSel = (stage == 0) ? 3u : 5u; /* DIFFUSE on stage 0, CURRENT on stage 1+ */
            uint32_t texSel  = (u == 0) ? 6u : 7u;     /* TEXEL0 or TEXEL1 */
            int isLast;
            if (!texActive[u]) continue;

            emit_tex_unit_hw(ctx, u, texObj[u]);
            isLast = (stage == numTex - 1);

            switch (ctx->texUnits[u].envMode) {
            case GL_REPLACE:
                cblend = (1u << 25) | (texSel << 6);  /* ARG1 = TEXEL */
                ablend = (1u << 25) | (texSel << 6);
                break;
            case GL_ADD:
                cblend = (6u << 25) | (prevSel << 12) | (texSel << 6); /* ADD */
                ablend = (3u << 25) | (prevSel << 12) | (texSel << 6); /* MODULATE */
                break;
            case GL_DECAL:
                /* BLEND(ARG0=TEXEL_ALPHA, ARG1=TEXEL, ARG2=PREV) -> simple MODULATE fallback if no arg0 */
                cblend = (8u << 25) | (prevSel << 12) | (texSel << 6) | (1u << 5) | texSel; /* BLEND */
                ablend = (1u << 25) | (prevSel << 6);
                break;
            case GL_COMBINE:
                /* Minecraft damage flash uses GL_COMBINE + INTERPOLATE or MODULATE with envColor */
                if (ctx->texUnits[u].combineRgb == GL_INTERPOLATE) {
                    uint32_t envCol = pack_bgra_f(ctx->texUnits[u].envColor[0], ctx->texUnits[u].envColor[1],
                                                  ctx->texUnits[u].envColor[2], ctx->texUnits[u].envColor[3]);
                    batch_ensure(ctx, 4);
                    batch_emit(ctx, _3DSTATE_COLOR_FACTOR_N_CMD(stage));
                    batch_emit(ctx, envCol);
                    /* BLEND(arg1=FACTOR_N(0xE), arg2=PREV, arg0=FACTOR_N_ALPHA) */
                    cblend = (8u << 25) | (prevSel << 12) | (0x0Eu << 6) | (1u << 5) | 0x0Eu;
                    ablend = (1u << 25) | (prevSel << 6);
                    break;
                }
                /* Fallthrough to MODULATE */
            case GL_MODULATE:
            default:
                cblend = (3u << 25) | (prevSel << 12) | (texSel << 6); /* MODULATE */
                ablend = (3u << 25) | (prevSel << 12) | (texSel << 6); /* MODULATE */
                break;
            }
            if (isLast) cblend |= (1u << 31); /* TB0C_LAST_STAGE */

            batch_ensure(ctx, 4);
            batch_emit(ctx, _3DSTATE_LOAD_STATE_IMM_2 | (1u << (7 + stage)) | 1u);
            batch_emit(ctx, cblend);
            batch_emit(ctx, ablend);
            stage++;
        }
    }

    ctx->hwStateDirty = 0;
    ctx->hwCurVft0 = vft0;
    for (u = 0; u < I855GL_MAX_TEX_UNITS; ++u) {
        ctx->hwCurTexActive[u] = texActive[u];
        ctx->hwCurTexGtt[u] = texActive[u] ? texObj[u]->gttOffset : 0u;
    }
}

void hw_emit_prim_triangles(I855GLContext* ctx, const uint32_t* vtxDwords, uint32_t numVerts, uint32_t dwordsPerVert, uint32_t primType) {
    uint32_t vertsPerChunk, emitted = 0;
    uint32_t step = (primType == 0u) ? 3u : ((primType == 5u) ? 2u : 1u); /* TRILIST=3, LINELIST=2, POINTLIST=1 */

    if (!ctx || numVerts == 0 || dwordsPerVert == 0) return;

    while (emitted < numVerts) {
        uint32_t remain = numVerts - emitted;
        uint32_t availDwords;
        if (remain < step) break;
        if (ctx->batchCount + 64u >= I855GL_BATCH_MAX) {
            hw_flush_batch(ctx, 0);
        }
        availDwords = I855GL_BATCH_MAX - ctx->batchCount - 4u;
        if (availDwords > 8192u) availDwords = 8192u;
        vertsPerChunk = availDwords / dwordsPerVert;
        /* Gen 2 inline _3DPRIMITIVE length field is 16 bits (max 65535 dwords) */
        if (vertsPerChunk > remain) vertsPerChunk = remain;
        vertsPerChunk = (vertsPerChunk / step) * step;
        if (vertsPerChunk == 0) {
            hw_flush_batch(ctx, 0);
            continue;
        }
        {
            uint32_t ndw = vertsPerChunk * dwordsPerVert;
            batch_emit(ctx, _3DPRIMITIVE | (0u << 23) | (primType << 18) | (ndw - 1u));
            memcpy(&ctx->batch[ctx->batchCount], vtxDwords + (emitted * dwordsPerVert), ndw * sizeof(uint32_t));
            ctx->batchCount += ndw;
            emitted += vertsPerChunk;
        }
    }
}

void hw_invalidate_last_present(I855GLContext* ctx) {
    if (!ctx || !ctx->hadDirectPresent) return;
    InvalidateRect(NULL, &ctx->lastPresentRect, TRUE);
    RedrawWindow(NULL, &ctx->lastPresentRect, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    ctx->hadDirectPresent = 0;
}

static int can_direct_present(HWND hwnd, RECT* outScreenRect, int* outSrcX, int* outSrcY) {
    RECT cr;
    POINT tl = {0, 0};
    HWND fg;
    int sx = 0, sy = 0, dx, dy, w, h;

    if (g_forceGdiPresent || !hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return 0;

    fg = GetForegroundWindow();
    if (fg && fg != hwnd && GetAncestor(hwnd, GA_ROOT) != fg) {
        /* Only direct-blit when our top-level window is foreground so we never draw over other windows! */
        return 0;
    }

    if (!GetClientRect(hwnd, &cr)) return 0;
    w = cr.right - cr.left;
    h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0) return 0;
    ClientToScreen(hwnd, &tl);
    dx = tl.x;
    dy = tl.y;

    int maxW = GetSystemMetrics(SM_CXSCREEN);
    int maxH = GetSystemMetrics(SM_CYSCREEN);
    if (maxW <= 0) maxW = (int)g_nativeW;
    if (maxH <= 0) maxH = (int)g_nativeH;

    if (dx < 0) { sx = -dx; w += dx; dx = 0; }
    if (dy < 0) { sy = -dy; h += dy; dy = 0; }
    if (dx >= maxW || dy >= maxH) return 0;
    if (dx + w > maxW) w = maxW - dx;
    if (dy + h > maxH) h = maxH - dy;
    if (w <= 0 || h <= 0) return 0;

    outScreenRect->left   = dx;
    outScreenRect->top    = dy;
    outScreenRect->right  = dx + w;
    outScreenRect->bottom = dy + h;
    *outSrcX = sx;
    *outSrcY = sy;
    return 1;
}

void hw_present(I855GLContext* ctx, HDC hdc) {
    HWND hwnd;
    RECT sr;
    int srcX = 0, srcY = 0;
    int usedDirect = 0;

    if (!ctx || !ctx->boColor) return;

    hwnd = hdc ? WindowFromDC(hdc) : ctx->hwnd;
    if (!hwnd) hwnd = ctx->hwnd;

    if (can_direct_present(hwnd, &sr, &srcX, &srcY)) {
        /* Async flush: FIFO ring + MI_FLUSH_ALL orders 3D ahead of XY_SRC_COPY_BLT */
        hw_flush_batch(ctx, 0);
        usedDirect = 1;
        I855_ESC_PRESENT pr;
        int w = sr.right - sr.left;
        int h = sr.bottom - sr.top;
        if (srcX + w > ctx->fbWidth)  w = ctx->fbWidth - srcX;
        if (srcY + h > ctx->fbHeight) h = ctx->fbHeight - srcY;

        /* If window moved/shrunk since last direct present, invalidate old region so DWM clears it! */
        if (ctx->hadDirectPresent && !EqualRect(&ctx->lastPresentRect, &sr)) {
            InvalidateRect(NULL, &ctx->lastPresentRect, TRUE);
        }

        if (w > 0 && h > 0) {
            ZeroMemory(&pr, sizeof(pr));
            pr.Hdr.Magic   = I855_ESC_MAGIC;
            pr.Hdr.Version = I855_ESC_VERSION;
            pr.Hdr.Op      = I855_ESC_PRESENT_BO;
            pr.SrcHandle   = ctx->boColor;
            pr.SrcPitch    = ctx->fbPitch;
            pr.SrcX        = (unsigned long)srcX;
            pr.SrcY        = (unsigned long)srcY;
            pr.DstX        = (unsigned long)sr.left;
            pr.DstY        = (unsigned long)sr.top;
            pr.Width       = (unsigned long)w;
            pr.Height      = (unsigned long)h;
            pr.Flags       = I855_PRESENT_WAIT_IDLE | ((ctx->swapInterval > 0) ? I855_PRESENT_WAIT_VSYNC : 0u);
            EnterCriticalSection(&g_hwCs);
            g_ringDirty = 1;
            do_escape(&pr, sizeof(pr));
            if (pr.Hdr.Status == I855_ESC_OK && (pr.Flags & I855_PRESENT_WAIT_IDLE)) {
                g_ringDirty = 0;
            } else if (pr.Hdr.Status != I855_ESC_OK) {
                log_gpu_err_locked("PRESENT_ERR", pr.Hdr.Status, 0u, pr.Seqno, ctx);
                hw_reset_ring_locked();
                g_ringDirty = 0;
                ctx->hwStateDirty = 1;
            }
            if (pr.Flags & I855_PRESENT_3D_CLOBBERED) {
                ctx->hwStateDirty = 1;
                ctx->hwInitedFrame = 0;
            }
            LeaveCriticalSection(&g_hwCs);
            ctx->lastPresentRect = sr;
            ctx->hadDirectPresent = 1;
        }
    } else {
        /* Occluded or background window -> 100% DWM-composited GDI fallback */
        size_t need = (size_t)ctx->fbPitch * (size_t)ctx->fbHeight;
        hw_flush_batch(ctx, 1);
        if (ctx->hadDirectPresent) {
            hw_invalidate_last_present(ctx);
        }
        if (hdc && need > 0) {
            if (ctx->readbackCap < need) {
                free(ctx->readbackBuf);
                ctx->readbackBuf = (uint32_t*)malloc(need);
                ctx->readbackCap = ctx->readbackBuf ? need : 0;
            }
            if (ctx->readbackBuf && hw_read_bo(ctx->boColor, 0, ctx->readbackBuf, (unsigned long)need)) {
                BITMAPINFO bmi;
                ZeroMemory(&bmi, sizeof(bmi));
                bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth       = (LONG)(ctx->fbPitch / 4u);
                bmi.bmiHeader.biHeight      = -(LONG)ctx->fbHeight; /* Top-down DIB */
                bmi.bmiHeader.biPlanes      = 1;
                bmi.bmiHeader.biBitCount    = 32;
                bmi.bmiHeader.biCompression = BI_RGB;
                SetDIBitsToDevice(hdc, 0, 0, (DWORD)ctx->fbWidth, (DWORD)ctx->fbHeight,
                                  0, 0, 0, (UINT)ctx->fbHeight, ctx->readbackBuf, &bmi, DIB_RGB_COLORS);
            }
        }
    }

    if (ctx->frameCounter < 5) {
        uint32_t samplePx = 0;
        FILE* tf = fopen("C:\\Users\\user\\i855gl_trace.log", ctx->frameCounter == 0 ? "w" : "a");
        if (tf) {
            hw_read_bo(ctx->boColor, ((unsigned long)(ctx->fbHeight / 2) * ctx->fbPitch) + (unsigned long)(ctx->fbWidth / 2) * 4u, &samplePx, 4);
            fprintf(tf, "frame=%llu direct=%d fb=%dx%d hwnd=%p hdc=%p centerPx=0x%08X sr=(%ld,%ld,%ld,%ld)\n",
                    (unsigned long long)ctx->frameCounter, usedDirect, ctx->fbWidth, ctx->fbHeight,
                    (void*)hwnd, (void*)hdc, samplePx,
                    usedDirect ? sr.left : 0L, usedDirect ? sr.top : 0L,
                    usedDirect ? sr.right : 0L, usedDirect ? sr.bottom : 0L);
            fclose(tf);
        }
    }

    ctx->frameCounter++;

    /* Resize backbuffer smoothly if window size changed */
    if (hwnd) {
        RECT cr;
        if (GetClientRect(hwnd, &cr)) {
            int cw = cr.right - cr.left;
            int ch = cr.bottom - cr.top;
            if (cw >= 16 && ch >= 16 && (cw != ctx->fbWidth || ch != ctx->fbHeight)) {
                hw_ensure_fb(ctx, cw, ch);
            }
        }
    }
}

void hw_read_pixels(I855GLContext* ctx, int x, int y, int w, int h, GLenum format, GLenum type, void* outPixels) {
    size_t need;
    int row, col;
    unsigned char* dst = (unsigned char*)outPixels;
    if (!ctx || !ctx->boColor || !outPixels || w <= 0 || h <= 0) return;

    hw_flush_batch(ctx, 1);
    need = (size_t)ctx->fbPitch * (size_t)ctx->fbHeight;
    if (ctx->readbackCap < need) {
        free(ctx->readbackBuf);
        ctx->readbackBuf = (uint32_t*)malloc(need);
        ctx->readbackCap = ctx->readbackBuf ? need : 0;
    }
    if (!ctx->readbackBuf || !hw_read_bo(ctx->boColor, 0, ctx->readbackBuf, (unsigned long)need)) return;

    (void)type;
    for (row = 0; row < h; ++row) {
        int glY = y + row;
        int fbY = ctx->fbHeight - 1 - glY;
        const uint32_t* srcRow = (fbY >= 0 && fbY < ctx->fbHeight)
            ? (const uint32_t*)((const unsigned char*)ctx->readbackBuf + (size_t)fbY * ctx->fbPitch)
            : NULL;
        int bpp = (format == GL_RGB || format == GL_BGR) ? 3 : 4;
        int rowStride = ((w * bpp) + (ctx->packAlignment - 1)) & ~(ctx->packAlignment - 1);
        unsigned char* outRow = dst + (size_t)row * (size_t)rowStride;

        for (col = 0; col < w; ++col) {
            int fbX = x + col;
            uint32_t px = (srcRow && fbX >= 0 && fbX < ctx->fbWidth) ? srcRow[fbX] : 0u;
            unsigned char b = (unsigned char)(px & 0xFFu);
            unsigned char g = (unsigned char)((px >> 8) & 0xFFu);
            unsigned char r = (unsigned char)((px >> 16) & 0xFFu);
            unsigned char a = (unsigned char)((px >> 24) & 0xFFu);
            if (format == GL_RGBA) {
                outRow[col * 4 + 0] = r; outRow[col * 4 + 1] = g; outRow[col * 4 + 2] = b; outRow[col * 4 + 3] = a;
            } else if (format == GL_BGRA) {
                outRow[col * 4 + 0] = b; outRow[col * 4 + 1] = g; outRow[col * 4 + 2] = r; outRow[col * 4 + 3] = a;
            } else if (format == GL_RGB) {
                outRow[col * 3 + 0] = r; outRow[col * 3 + 1] = g; outRow[col * 3 + 2] = b;
            } else if (format == GL_BGR) {
                outRow[col * 3 + 0] = b; outRow[col * 3 + 1] = g; outRow[col * 3 + 2] = r;
            }
        }
    }
}
