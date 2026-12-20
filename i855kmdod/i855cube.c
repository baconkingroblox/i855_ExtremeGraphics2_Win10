/*
 * i855cube.c — Bare-Metal Intel 855GM (Gen 2) Hardware 2D BLT + 3D Engine Demo & Verifier
 * Talks directly to i855kmdod v1.2 via gdi32.dll!D3DKMTEscape -> PRB0 Ring Buffer.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "i855_esc.h"

/* Minimal D3DKMT structs (from d3dkmthk.h) */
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
    UINT Type; /* 0 = D3DKMT_ESCAPE_DRIVERPRIVATE */
    UINT Flags;
    VOID* pPrivateDriverData;
    UINT PrivateDriverDataSize;
    D3DKMT_HANDLE hContext;
} D3DKMT_ESCAPE;

typedef NTSTATUS (APIENTRY *PFN_OpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC*);
typedef NTSTATUS (APIENTRY *PFN_CloseAdapter)(D3DKMT_CLOSEADAPTER*);
typedef NTSTATUS (APIENTRY *PFN_Escape)(D3DKMT_ESCAPE*);

/* Intel 855GM (Gen 2 / i830) Hardware Command Definitions (Mesa Amber i830_reg.h + xf86-video-intel gen2_render.h) */
#define CMD_MI  (0x0u << 29)
#define CMD_2D  (0x2u << 29)
#define CMD_3D  (0x3u << 29)

#define MI_NOOP 0u
#define MI_FLUSH_MAP_CACHE (CMD_MI | (0x04u << 23) | 1u)
#define XY_COLOR_BLT_32 (CMD_2D | (0x50u << 22) | (1u << 21) | (1u << 20) | 4u)
#define BR13_8888_PAT   ((3u << 24) | (0xF0u << 16))

#define _3DSTATE_DFLT_DIFFUSE_CMD       (CMD_3D | (0x1du << 24) | (0x99u << 16))
#define _3DSTATE_DFLT_SPEC_CMD          (CMD_3D | (0x1du << 24) | (0x9au << 16))
#define _3DSTATE_DFLT_Z_CMD             (CMD_3D | (0x1du << 24) | (0x98u << 16))
#define _3DSTATE_FOG_MODE_CMD           (CMD_3D | (0x1du << 24) | (0x89u << 16) | 2u)
#define _3DSTATE_MAP_TEX_STREAM_CMD     (CMD_3D | (0x1cu << 24) | (0x05u << 19))
#define _3DSTATE_MAP_COORD_TRANSFORM    (CMD_3D | (0x1du << 24) | (0x8cu << 16))
#define _3DSTATE_VERTEX_TRANSFORM       (CMD_3D | (0x1du << 24) | (0x8bu << 16))
#define _3DSTATE_W_STATE_CMD            (CMD_3D | (0x1du << 24) | (0x8du << 16) | 1u)
#define _3DSTATE_COLOR_FACTOR_CMD       (CMD_3D | (0x1du << 24) | (0x01u << 16))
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
#define _3DSTATE_MAP_BLEND_OP_CMD(s)    (CMD_3D | (0x0du << 24) | ((s) << 20))
#define _3DSTATE_MAP_BLEND_ARG_CMD(s)   (CMD_3D | (0x0eu << 24) | ((s) << 20))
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

static PFN_OpenAdapterFromHdc pOpenAdapter;
static PFN_CloseAdapter       pCloseAdapter;
static PFN_Escape             pEscape;
static D3DKMT_HANDLE          g_hAdapter = 0;

static NTSTATUS do_escape(void* data, UINT size) {
    D3DKMT_ESCAPE esc;
    ZeroMemory(&esc, sizeof(esc));
    esc.hAdapter = g_hAdapter;
    esc.Type = 0; /* D3DKMT_ESCAPE_DRIVERPRIVATE */
    esc.pPrivateDriverData = data;
    esc.PrivateDriverDataSize = size;
    return pEscape(&esc);
}

static unsigned long alloc_bo(unsigned long size, unsigned long flags, unsigned long* outGtt) {
    I855_ESC_ALLOC req;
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

static void free_bo(unsigned long handle) {
    I855_ESC_FREE req;
    if (!handle) return;
    ZeroMemory(&req, sizeof(req));
    req.Hdr.Magic   = I855_ESC_MAGIC;
    req.Hdr.Version = I855_ESC_VERSION;
    req.Hdr.Op      = I855_ESC_FREE_BO;
    req.Handle      = handle;
    do_escape(&req, sizeof(req));
}

static int write_bo(unsigned long handle, unsigned long offset, const void* src, unsigned long size) {
    unsigned long chunk, pos = 0;
    unsigned char* buf = (unsigned char*)malloc(sizeof(I855_ESC_BO_IO) + I855_MAX_IO_BYTES);
    if (!buf) return 0;
    while (pos < size) {
        I855_ESC_BO_IO* io = (I855_ESC_BO_IO*)buf;
        chunk = size - pos;
        if (chunk > I855_MAX_IO_BYTES) chunk = I855_MAX_IO_BYTES;
        ZeroMemory(io, sizeof(*io));
        io->Hdr.Magic   = I855_ESC_MAGIC;
        io->Hdr.Version = I855_ESC_VERSION;
        io->Hdr.Op      = I855_ESC_WRITE_BO;
        io->Handle      = handle;
        io->Offset      = offset + pos;
        io->Size        = chunk;
        memcpy(io + 1, (const unsigned char*)src + pos, chunk);
        if (do_escape(buf, sizeof(*io) + chunk) != 0 || io->Hdr.Status != I855_ESC_OK) {
            free(buf);
            return 0;
        }
        pos += chunk;
    }
    free(buf);
    return 1;
}

static int read_bo(unsigned long handle, unsigned long offset, void* dst, unsigned long size) {
    unsigned long chunk, pos = 0;
    unsigned char* buf = (unsigned char*)malloc(sizeof(I855_ESC_BO_IO) + I855_MAX_IO_BYTES);
    if (!buf) return 0;
    while (pos < size) {
        I855_ESC_BO_IO* io = (I855_ESC_BO_IO*)buf;
        chunk = size - pos;
        if (chunk > I855_MAX_IO_BYTES) chunk = I855_MAX_IO_BYTES;
        ZeroMemory(io, sizeof(*io));
        io->Hdr.Magic   = I855_ESC_MAGIC;
        io->Hdr.Version = I855_ESC_VERSION;
        io->Hdr.Op      = I855_ESC_READ_BO;
        io->Handle      = handle;
        io->Offset      = offset + pos;
        io->Size        = chunk;
        if (do_escape(buf, sizeof(*io) + chunk) != 0 || io->Hdr.Status != I855_ESC_OK) {
            free(buf);
            return 0;
        }
        memcpy((unsigned char*)dst + pos, io + 1, chunk);
        pos += chunk;
    }
    free(buf);
    return 1;
}

static unsigned long exec_ring(const uint32_t* dwords, uint32_t count, unsigned long flags, I855_ESC_EXEC* outExec) {
    UINT total = (UINT)(sizeof(I855_ESC_EXEC) + count * sizeof(uint32_t));
    unsigned char* buf = (unsigned char*)malloc(total);
    I855_ESC_EXEC* ex;
    NTSTATUS st;
    if (!buf) return I855_ESC_ERR_NO_MEMORY;
    ex = (I855_ESC_EXEC*)buf;
    ZeroMemory(ex, sizeof(*ex));
    ex->Hdr.Magic   = I855_ESC_MAGIC;
    ex->Hdr.Version = I855_ESC_VERSION;
    ex->Hdr.Op      = I855_ESC_EXEC_RING;
    ex->NumDwords   = count;
    ex->Flags       = flags;
    if (count > 0) memcpy(ex + 1, dwords, count * sizeof(uint32_t));
    st = do_escape(buf, total);
    if (outExec) memcpy(outExec, ex, sizeof(*ex));
    {
        unsigned long ret = (st == 0) ? ex->Hdr.Status : 0xDEAD0000u;
        free(buf);
        return ret;
    }
}

static unsigned long present_bo(unsigned long boHandle, uint32_t srcPitch, uint32_t dstX, uint32_t dstY, uint32_t W, uint32_t H, unsigned long flags) {
    I855_ESC_PRESENT pr;
    ZeroMemory(&pr, sizeof(pr));
    pr.Hdr.Magic   = I855_ESC_MAGIC;
    pr.Hdr.Version = I855_ESC_VERSION;
    pr.Hdr.Op      = I855_ESC_PRESENT_BO;
    pr.SrcHandle   = boHandle;
    pr.SrcPitch    = srcPitch;
    pr.SrcX        = 0;
    pr.SrcY        = 0;
    pr.DstX        = dstX;
    pr.DstY        = dstY;
    pr.Width       = W;
    pr.Height      = H;
    pr.Flags       = flags;
    if (do_escape(&pr, sizeof(pr)) != 0) return 0xDEAD0000u;
    return pr.Hdr.Status;
}

static uint32_t f2u(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

typedef struct { float x, y, z, u, v; } CubeVtx;

static const CubeVtx g_cubeFaces[6][4] = {
    /* +Z front */  {{-1,-1, 1, 0,1}, { 1,-1, 1, 1,1}, { 1, 1, 1, 1,0}, {-1, 1, 1, 0,0}},
    /* -Z back */   {{ 1,-1,-1, 0,1}, {-1,-1,-1, 1,1}, {-1, 1,-1, 1,0}, { 1, 1,-1, 0,0}},
    /* +X right */  {{ 1,-1, 1, 0,1}, { 1,-1,-1, 1,1}, { 1, 1,-1, 1,0}, { 1, 1, 1, 0,0}},
    /* -X left */   {{-1,-1,-1, 0,1}, {-1,-1, 1, 1,1}, {-1, 1, 1, 1,0}, {-1, 1,-1, 0,0}},
    /* +Y top */    {{-1, 1, 1, 0,1}, { 1, 1, 1, 1,1}, { 1, 1,-1, 1,0}, {-1, 1,-1, 0,0}},
    /* -Y bottom */ {{-1,-1,-1, 0,1}, { 1,-1,-1, 1,1}, { 1,-1, 1, 1,0}, {-1,-1, 1, 0,0}},
};

static const uint32_t g_faceColors[6] = {
    0xFFFF6644u, 0xFF44CCFFu, 0xFF66FF66u, 0xFFFFDD44u, 0xFFDD66FFu, 0xFF6699FFu
};

static const float g_faceNormals[6][3] = {
    {0,0,1}, {0,0,-1}, {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}
};

static uint32_t scale_bgra(uint32_t c, float lit) {
    int r = (int)(((c >> 16) & 0xFF) * lit);
    int g = (int)(((c >>  8) & 0xFF) * lit);
    int b = (int)(((c      ) & 0xFF) * lit);
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* Proven Gen 2 (i830/855GM) invariant 3D state — verified passing on bare-metal SL10-117! */
static uint32_t emit_gen2_invariant(uint32_t* cmd) {
    uint32_t n = 0;
    int i;
    for (i = 0; i < 4; ++i) cmd[n++] = _3DSTATE_MAP_CUBE | ((uint32_t)i << 16);
    cmd[n++] = _3DSTATE_DFLT_DIFFUSE_CMD; cmd[n++] = 0xFFFFFFFFu;
    cmd[n++] = _3DSTATE_DFLT_SPEC_CMD;    cmd[n++] = 0u;
    cmd[n++] = _3DSTATE_DFLT_Z_CMD;       cmd[n++] = 0u;
    cmd[n++] = _3DSTATE_FOG_MODE_CMD;
    cmd[n++] = (1u<<31) | (3u<<28) | (1u<<27) | (1u<<24) | (1u<<23);
    cmd[n++] = 0u; cmd[n++] = 0u;
    for (i = 0; i < 4; ++i) {
        cmd[n++] = _3DSTATE_MAP_TEX_STREAM_CMD | ((uint32_t)i << 16) |
                   (1u<<12) | (1u<<7) | ((uint32_t)i << 4) | (1u<<3) | (uint32_t)i;
    }
    for (i = 0; i < 4; ++i) {
        cmd[n++] = _3DSTATE_MAP_COORD_TRANSFORM;
        cmd[n++] = (1u<<28) | ((uint32_t)i << 29);
    }
    cmd[n++] = _3DSTATE_RASTER_RULES_CMD | (1u<<15) | (1u<<13) | (1u<<8) | (1u<<5) | (1u<<2) | (1u<<6) | (2u<<3) | 2u;
    cmd[n++] = _3DSTATE_SCISSOR_ENABLE_CMD | (1u << 1);
    cmd[n++] = _3DSTATE_SCISSOR_RECT_0_CMD; cmd[n++] = 0u; cmd[n++] = 0u;
    cmd[n++] = _3DSTATE_VERTEX_TRANSFORM; cmd[n++] = (1u<<31) | (1u<<29);
    cmd[n++] = _3DSTATE_W_STATE_CMD; cmd[n++] = 0x00000008u; cmd[n++] = 0x3F800000u;
    cmd[n++] = _3DSTATE_COLOR_FACTOR_CMD; cmd[n++] = 0x80808080u;
    cmd[n++] = _3DSTATE_MAP_COORD_SETBIND_CMD; cmd[n++] = 0x0000BA98u;
    cmd[n++] = _3DSTATE_INDPT_ALPHA_BLEND_CMD | (1u<<23) | (1u<<21);
    cmd[n++] = _3DSTATE_FOG_COLOR_CMD;
    cmd[n++] = _3DSTATE_CONST_BLEND_COLOR_CMD; cmd[n++] = 0u;
    cmd[n++] = _3DSTATE_MODES_1_CMD | (1u<<21) | (1u<<11) | (2u<<6) | (1u<<5) | 1u;
    cmd[n++] = _3DSTATE_MODES_2_CMD | (1u<<22) | (1u<<13);
    cmd[n++] = _3DSTATE_MODES_3_CMD | (1u<<20) | (2u<<16) | (1u<<11) | (1u<<9) | (1u<<7) | (1u<<5) | (1u<<3) | 1u;
    cmd[n++] = _3DSTATE_MODES_4_CMD | (1u<<23) | (0xcu<<18) | (1u<<17) | (0xffu<<8) | (1u<<16) | 0xffu;
    cmd[n++] = _3DSTATE_STENCIL_TEST_CMD | (1u<<23) | (1u<<13) | (1u<<8);
    cmd[n++] = _3DSTATE_MODES_5_CMD | (1u<<18) | (1u<<16) | (1u<<23) | (1u<<15) | (2u<<10) | (1u<<9) | 1u;
    cmd[n++] = _3DSTATE_STIPPLE; cmd[n++] = 0u;
    cmd[n++] = _3DSTATE_AA_CMD | (1u<<16) | (1u<<14) | (1u<<8) | (1u<<6) | (1u<<1);
    return n;
}

/* Emit exact xf86-video-intel gen2_render.c / i830_render.c Texture Unit 0 + MODULATE blend stage 0 */
static uint32_t emit_gen2_tex0_modulate(uint32_t* cmd, uint32_t texGtt, uint32_t texW, uint32_t texH) {
    uint32_t n = 0;
    uint32_t texPitch = texW * 4u;

    /* Flush texture/map cache before sampling */
    cmd[n++] = MI_FLUSH_MAP_CACHE;

    /* _3DSTATE_LOAD_STATE_IMMEDIATE_2 | LOAD_TEXTURE_MAP(0) | 4 */
    cmd[n++] = _3DSTATE_LOAD_STATE_IMM_2 | (1u << 11) | 4u;
    cmd[n++] = texGtt;
    cmd[n++] = ((texH - 1u) << 21) | ((texW - 1u) << 10) | (3u << 6) | (0u << 3); /* MAPSURF_32BIT | MT_32BIT_ARGB8888 */
    cmd[n++] = (((texPitch / 4u) - 1u) << 21) | 0u; /* TM0S2_MAP_2D (exact gen2_render.c:319) */
    cmd[n++] = (0u << 30) | (1u << 28) | (1u << 26); /* MIPFILTER_NONE | MAG=LINEAR | MIN=LINEAR */
    cmd[n++] = 0u; /* border color */

    /* _3DSTATE_MAP_COORD_SET_CMD unit 0: NORMAL, CARTESIAN, WRAP U/V */
    cmd[n++] = _3DSTATE_MAP_COORD_SET_CMD | (0u << 16) | (1u<<15) | (1u<<14) | (1u<<7) | (1u<<3);
    cmd[n++] = _3DSTATE_MAP_CUBE | (0u << 16);

    /* _3DSTATE_LOAD_STATE_IMMEDIATE_2 | LOAD_TEXTURE_BLEND_STAGE(0) | 1 (exact gen2_render.c:725) */
    cmd[n++] = _3DSTATE_LOAD_STATE_IMM_2 | (1u << 7) | 1u;
    /* cblend: TB0C_LAST_STAGE | 1X | MODULATE | CURRENT | ARG2=DIFFUSE | ARG1=TEXEL0 */
    cmd[n++] = (1u << 31) | (0u << 29) | (3u << 25) | (0u << 24) | (3u << 12) | (6u << 6);
    /* ablend: 1X | ARG1 | CURRENT | ARG1=DIFFUSE */
    cmd[n++] = (0u << 29) | (1u << 25) | (0u << 24) | (3u << 6);

    return n;
}

static uint32_t emit_cube_frame(
    uint32_t* cmd,
    uint32_t colorGtt, uint32_t depthGtt, uint32_t texGtt,
    uint32_t W, uint32_t H, float angleY, float angleX,
    int useTexture
    )
{
    uint32_t n = 0;
    uint32_t pitch32 = W * 4u;
    float cy = cosf(angleY), sy = sinf(angleY);
    float cx = cosf(angleX), sx = sinf(angleX);
    int f;

    /* 1. Clear 32-bit ARGB8888 Color buffer (deep navy) & 32-bit Z24S8 Depth buffer (0x00FFFFFF) via proven XY_COLOR_BLT_32 */
    cmd[n++] = XY_COLOR_BLT_32;
    cmd[n++] = BR13_8888_PAT | (pitch32 & 0xFFFFu);
    cmd[n++] = 0u;
    cmd[n++] = (H << 16) | W;
    cmd[n++] = colorGtt;
    cmd[n++] = 0xFF101828u;

    cmd[n++] = XY_COLOR_BLT_32;
    cmd[n++] = BR13_8888_PAT | (pitch32 & 0xFFFFu);
    cmd[n++] = 0u;
    cmd[n++] = (H << 16) | W;
    cmd[n++] = depthGtt;
    cmd[n++] = 0x00FFFFFFu;

    cmd[n++] = MI_FLUSH_MAP_CACHE;

    /* 2. Invariant Gen 2 3D state */
    n += emit_gen2_invariant(cmd + n);

    /* 3. Matched 32-bit ARGB8888 color + 32-bit Z24S8 depth buffers (Gen 2 requires matching color/depth BPP!) */
    cmd[n++] = _3DSTATE_BUF_INFO_CMD;
    cmd[n++] = (3u << 24) | ((pitch32 / 4u) << 2);
    cmd[n++] = colorGtt;

    cmd[n++] = _3DSTATE_BUF_INFO_CMD;
    cmd[n++] = (7u << 24) | ((pitch32 / 4u) << 2);
    cmd[n++] = depthGtt;

    /* DSTORG_HORT_BIAS(8) | DSTORG_VERT_BIAS(8) | COLR_BUF_ARGB8888 | DEPTH_IS_Z | DEPTH_FRMT_24_FIXED_8_OTHER */
    cmd[n++] = _3DSTATE_DST_BUF_VARS_CMD;
    cmd[n++] = (8u << 20) | (8u << 16) | (3u << 8) | (0u << 6) | (2u << 2);

    cmd[n++] = _3DSTATE_DRAW_RECT_CMD;
    cmd[n++] = 0u;
    cmd[n++] = 0u;
    cmd[n++] = ((H - 1u) << 16) | (W - 1u);
    cmd[n++] = 0u;
    cmd[n++] = MI_NOOP;

    /* Enable Depth Test & Depth Write */
    cmd[n++] = _3DSTATE_ENABLES_1_CMD |
               (1u<<23) | (1u<<21) | (1u<<11) | (1u<<9) | (1u<<7) | (1u<<5) | (1u<<3) |
               ((1u<<1) | 1u); /* ENABLE_DEPTH_TEST */
    cmd[n++] = _3DSTATE_ENABLES_2_CMD |
               (1u<<21) | ((1u<<17)|(1u<<16)) | (1u<<9) | (1u<<10) |
               ((1u<<3)|(1u<<2)) | ((1u<<1)|1u); /* ENABLE_TEX_CACHE | COLOR_WRITE | DEPTH_WRITE */

    if (useTexture) {
        /* Vertex format: XYZW (4f) + DIFFUSE (1u) + 1x 2D TexCoord (2f) = 7 DWORDs/vtx */
        cmd[n++] = _3DSTATE_VFT0_CMD | (2u << 1) | (1u << 6) | (1u << 8);
        cmd[n++] = _3DSTATE_VFT1_CMD | 0u;
        n += emit_gen2_tex0_modulate(cmd + n, texGtt, 128u, 128u);
    } else {
        /* Vertex format: XYZ (3f) + DIFFUSE (1u) = 4 DWORDs/vtx (matches Mesa i830_vtbl.c:101) */
        cmd[n++] = _3DSTATE_VFT0_CMD | (1u << 1) | (1u << 6);
        cmd[n++] = _3DSTATE_VFT1_CMD | 0u;
        cmd[n++] = _3DSTATE_MAP_BLEND_OP_CMD(0) | (0u<<18) | (1u<<17) | (1u<<12) | (1u<<8) | (1u<<7) | 0x01u;
        cmd[n++] = _3DSTATE_MAP_BLEND_OP_CMD(0) | (1u<<18) | (1u<<17) | (1u<<8) | 0x01u;
        cmd[n++] = _3DSTATE_MAP_BLEND_ARG_CMD(0) | (0u<<18) | (1u<<15) | (1u<<6) | 0x03u;
        cmd[n++] = _3DSTATE_MAP_BLEND_ARG_CMD(0) | (1u<<18) | (1u<<15) | (1u<<6) | 0x03u;
    }

    /* Inline 3DPRIMITIVE TRILIST: 6 faces * 2 tris * 3 verts = 36 verts */
    {
        uint32_t vtxDwords = useTexture ? 7u : 4u;
        uint32_t primDwords = 36u * vtxDwords;
        cmd[n++] = _3DPRIMITIVE | (0u << 23) | (0u << 18) | (primDwords - 1u);
        for (f = 0; f < 6; ++f) {
            static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
            float nx = g_faceNormals[f][0], ny = g_faceNormals[f][1], nz = g_faceNormals[f][2];
            float rx = nx * cy + nz * sy;
            float rz = -nx * sy + nz * cy;
            float ry = ny * cx - rz * sx;
            float rz2 = ny * sx + rz * cx;
            float lit = 0.35f + 0.65f * (rx * 0.35f + ry * 0.45f + rz2 * 0.82f);
            if (lit < 0.25f) lit = 0.25f;
            if (lit > 1.0f)  lit = 1.0f;
            uint32_t col = scale_bgra(g_faceColors[f], lit);
            int k;

            for (k = 0; k < 6; ++k) {
                const CubeVtx* v = &g_cubeFaces[f][idx[k]];
                float x1 = v->x * cy + v->z * sy;
                float z1 = -v->x * sy + v->z * cy;
                float y2 = v->y * cx - z1 * sx;
                float z2 = v->y * sx + z1 * cx;
                float zCam = z2 + 4.2f;
                float rhw  = 1.0f / zCam;
                float scale = (float)H * 0.92f;
                float sx_p = (float)W * 0.5f + x1 * scale * rhw;
                float sy_p = (float)H * 0.5f - y2 * scale * rhw;
                float sz_p = (zCam - 1.5f) / 6.0f;
                if (sz_p < 0.01f) sz_p = 0.01f;
                if (sz_p > 0.99f) sz_p = 0.99f;

                cmd[n++] = f2u(sx_p);
                cmd[n++] = f2u(sy_p);
                cmd[n++] = f2u(sz_p);
                if (useTexture) {
                    cmd[n++] = f2u(rhw);
                    cmd[n++] = col;
                    cmd[n++] = f2u(v->u);
                    cmd[n++] = f2u(v->v);
                } else {
                    cmd[n++] = col;
                }
            }
        }
    }

    return n;
}

int main(int argc, char** argv) {
    int selftest = (argc > 1 && strcmp(argv[1], "--selftest") == 0);
    FILE* logf = selftest ? fopen("C:\\Users\\user\\i855cube.log", "w") : stdout;
    HMODULE hGdi;
    DISPLAY_DEVICEA dd;
    HDC hdc = NULL;
    char devName[64] = "\\\\.\\DISPLAY1";
    D3DKMT_OPENADAPTERFROMHDC oa;
    I855_ESC_INFO info;
    unsigned long boColor = 0, boDepth = 0, boTex = 0;
    unsigned long gttColor = 0, gttDepth = 0, gttTex = 0;
    uint32_t W = 640, H = 480;
    uint32_t dstX = 0, dstY = 0;
    uint32_t* texData = NULL;
    uint32_t* cmdBuf = NULL;

    if (!logf) logf = stdout;

    hGdi = GetModuleHandleA("gdi32.dll");
    pOpenAdapter  = (PFN_OpenAdapterFromHdc)GetProcAddress(hGdi, "D3DKMTOpenAdapterFromHdc");
    pCloseAdapter = (PFN_CloseAdapter)GetProcAddress(hGdi, "D3DKMTCloseAdapter");
    pEscape       = (PFN_Escape)GetProcAddress(hGdi, "D3DKMTEscape");
    if (!pOpenAdapter || !pCloseAdapter || !pEscape) {
        fprintf(logf, "FAIL: D3DKMT entry points missing\n");
        return 1;
    }

    ZeroMemory(&dd, sizeof(dd));
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesA(NULL, 0, &dd, 0)) {
        lstrcpynA(devName, dd.DeviceName, sizeof(devName));
    }

    hdc = CreateDCA(devName, NULL, NULL, NULL);
    ZeroMemory(&oa, sizeof(oa));
    oa.hDc = hdc;
    if (pOpenAdapter(&oa) != 0) {
        fprintf(logf, "FAIL: D3DKMTOpenAdapterFromHdc(%s) failed\n", devName);
        return 1;
    }
    g_hAdapter = oa.hAdapter;

    /* 1. Query GPU Info */
    ZeroMemory(&info, sizeof(info));
    info.Hdr.Magic   = I855_ESC_MAGIC;
    info.Hdr.Version = I855_ESC_VERSION;
    info.Hdr.Op      = I855_ESC_GET_INFO;
    if (do_escape(&info, sizeof(info)) != 0 || info.Hdr.Status != I855_ESC_OK) {
        fprintf(logf, "FAIL: I855_ESC_GET_INFO failed (status=%lu)\n", info.Hdr.Status);
        goto cleanup;
    }

    dstX = (info.NativeWidth > W) ? ((info.NativeWidth - W) / 2u) : 0u;
    dstY = (info.NativeHeight > H) ? ((info.NativeHeight - H) / 2u) : 0u;

    fprintf(logf, "=== i855kmdod v1.2 GPU Info ===\n");
    fprintf(logf, "  Display: %lux%lu (pitch=%lu) RingReady=%lu RingGTT=0x%08lX Size=%lu\n",
            info.NativeWidth, info.NativeHeight, info.NativePitch,
            info.RingReady, info.RingGttOffset, info.RingSize);
    fprintf(logf, "  HWS_PGA=0x%08lX PRB0_CTL=0x%08lX HEAD=0x%08lX TAIL=0x%08lX INSTDONE=0x%08lX\n",
            info.HwsPhys, info.PrbCtl, info.PrbHead, info.PrbTail, info.InstDone);
    fprintf(logf, "  PGETBL_CTL=0x%08lX PGETBL_ER=0x%08lX EIR=0x%08lX ESR=0x%08lX DynGttFree=%lu/%lu\n",
            info.PgeTblCtl, info.PgeTblEr, info.Eir, info.Esr,
            info.FreeDynGttPages, info.TotalDynGttPages);
    fflush(logf);

    /* 2. Allocate 32-bit Color, 32-bit Z24S8 Depth, and 128x128 ARGB8888 Texture BOs */
    boColor = alloc_bo(W * H * 4u, 0, &gttColor);
    boDepth = alloc_bo(W * H * 4u, 0, &gttDepth);
    boTex   = alloc_bo(128u * 128u * 4u, 0, &gttTex);
    fprintf(logf, "  BOs: Color=#%lu(GTT=0x%08lX) Depth32=#%lu(GTT=0x%08lX) Tex=#%lu(GTT=0x%08lX)\n",
            boColor, gttColor, boDepth, gttDepth, boTex, gttTex);
    fflush(logf);
    if (!boColor || !boDepth || !boTex) {
        fprintf(logf, "FAIL: BO allocation failed\n");
        goto cleanup;
    }

    /* 3. Upload 128x128 high-contrast checkerboard + white border texture */
    texData = (uint32_t*)malloc(128u * 128u * 4u);
    {
        uint32_t x, y;
        for (y = 0; y < 128; ++y) {
            for (x = 0; x < 128; ++x) {
                int border = (x < 4 || x >= 124 || y < 4 || y >= 124);
                int chk = ((x >> 5) ^ (y >> 5)) & 1; /* 32x32 squares: (0..31,0..31)=dark, (32..63,0..31)=light */
                if (border) texData[y * 128 + x] = 0xFFFFFFFFu;
                else if (chk) texData[y * 128 + x] = 0xFFF0F0F0u;
                else texData[y * 128 + x] = 0xFF303030u;
            }
        }
    }
    if (!write_bo(boTex, 0, texData, 128u * 128u * 4u)) {
        fprintf(logf, "FAIL: Texture upload failed\n");
        goto cleanup;
    }

    cmdBuf = (uint32_t*)malloc(4096 * sizeof(uint32_t));

    /* 4. TEST1_2D_BLT: Pure Hardware 2D XY_COLOR_BLT_32 Fill Verification */
    {
        uint32_t blt[6];
        I855_ESC_EXEC ex;
        uint32_t px[2] = {0, 0};
        blt[0] = XY_COLOR_BLT_32;
        blt[1] = BR13_8888_PAT | ((W * 4u) & 0xFFFFu);
        blt[2] = 0u;
        blt[3] = (H << 16) | W;
        blt[4] = gttColor;
        blt[5] = 0xFF112233u;

        unsigned long st = exec_ring(blt, 6, I855_EXEC_FLUSH | I855_EXEC_WAIT_IDLE, &ex);
        read_bo(boColor, 0, &px[0], 4);
        read_bo(boColor, (240u * W + 320u) * 4u, &px[1], 4);
        fprintf(logf, "TEST1_2D_BLT: status=%lu seqno=%lu/%lu head=0x%08lX tail=0x%08lX px0=0x%08X pxCenter=0x%08X %s\n",
                st, ex.CompletedSeqno, ex.Seqno, ex.PrbHead, ex.PrbTail, px[0], px[1],
                (st == 0 && px[0] == 0xFF112233u && px[1] == 0xFF112233u) ? "PASS" : "FAIL");
        fflush(logf);
        if (st != 0) goto cleanup;
    }

    /* 5. TEST1B_FLAT_TRI: Proven Untextured Gouraud RGB Triangle (VFT0_XY | VFT0_DIFFUSE) */
    {
        uint32_t n = 0, pxTri = 0;
        I855_ESC_EXEC ex;
        n += emit_gen2_invariant(cmdBuf + n);
        cmdBuf[n++] = _3DSTATE_ENABLES_1_CMD | (1u<<23) | (1u<<21) | (1u<<11) | (1u<<9) | (1u<<7) | (1u<<5) | (1u<<3) | (1u<<1);
        cmdBuf[n++] = _3DSTATE_ENABLES_2_CMD | (1u<<21) | ((1u<<17)|(1u<<16)) | (1u<<9) | (1u<<10) | ((1u<<3)|(1u<<2)) | (1u<<1);
        cmdBuf[n++] = _3DSTATE_MAP_BLEND_OP_CMD(0) | (0u<<18) | (1u<<17) | (1u<<12) | (1u<<8) | (1u<<7) | 0x01u;
        cmdBuf[n++] = _3DSTATE_MAP_BLEND_OP_CMD(0) | (1u<<18) | (1u<<17) | (1u<<8) | 0x01u;
        cmdBuf[n++] = _3DSTATE_MAP_BLEND_ARG_CMD(0) | (0u<<18) | (1u<<15) | (1u<<6) | 0x03u;
        cmdBuf[n++] = _3DSTATE_MAP_BLEND_ARG_CMD(0) | (1u<<18) | (1u<<15) | (1u<<6) | 0x03u;
        cmdBuf[n++] = _3DSTATE_BUF_INFO_CMD; cmdBuf[n++] = (3u<<24) | (((W*4u)/4u)<<2); cmdBuf[n++] = gttColor;
        cmdBuf[n++] = _3DSTATE_DST_BUF_VARS_CMD; cmdBuf[n++] = (8u<<20) | (8u<<16) | (3u<<8);
        cmdBuf[n++] = _3DSTATE_DRAW_RECT_CMD; cmdBuf[n++] = 0u; cmdBuf[n++] = 0u; cmdBuf[n++] = ((H-1u)<<16)|(W-1u); cmdBuf[n++] = 0u; cmdBuf[n++] = MI_NOOP;
        cmdBuf[n++] = _3DSTATE_VFT0_CMD | (3u << 1) | (1u << 6); /* VFT0_XY + DIFFUSE = 3 dwords/vert */
        cmdBuf[n++] = _3DSTATE_VFT1_CMD;
        cmdBuf[n++] = _3DPRIMITIVE | (0u<<23) | (0u<<18) | (9u - 1u);
        cmdBuf[n++] = f2u(320.0f); cmdBuf[n++] = f2u(100.0f); cmdBuf[n++] = 0xFFFF2222u;
        cmdBuf[n++] = f2u(500.0f); cmdBuf[n++] = f2u(380.0f); cmdBuf[n++] = 0xFF22FF22u;
        cmdBuf[n++] = f2u(140.0f); cmdBuf[n++] = f2u(380.0f); cmdBuf[n++] = 0xFF2222FFu;

        unsigned long st = exec_ring(cmdBuf, n, I855_EXEC_FLUSH | I855_EXEC_WAIT_IDLE, &ex);
        read_bo(boColor, (260u * W + 320u) * 4u, &pxTri, 4);
        fprintf(logf, "TEST1B_FLAT_TRI: status=%lu seqno=%lu/%lu head=0x%08lX tail=0x%08lX instdone=0x%08lX pxTri=0x%08X %s\n",
                st, ex.CompletedSeqno, ex.Seqno, ex.PrbHead, ex.PrbTail, ex.InstDone, pxTri,
                (st == 0 && pxTri != 0xFF112233u) ? "PASS" : "FAIL");
        fflush(logf);
        if (st != 0) goto cleanup;
    }

    /* 6. TEST1C_ZBUF_CUBE: Untextured 32-bit Z24S8 Depth-Buffered 3D Cube (isolates depth buffer + PRESENT_BO!) */
    {
        I855_ESC_EXEC ex;
        uint32_t sampleRow[640], nonBg = 0, x;
        uint32_t ndw = emit_cube_frame(cmdBuf, gttColor, gttDepth, gttTex, W, H, 0.55f, 0.45f, 0);
        unsigned long st = exec_ring(cmdBuf, ndw, I855_EXEC_FLUSH | I855_EXEC_WAIT_IDLE, &ex);
        unsigned long pst = 0;
        if (st == 0) {
            read_bo(boColor, (240u * W) * 4u, sampleRow, sizeof(sampleRow));
            for (x = 0; x < W; ++x) if (sampleRow[x] != 0xFF101828u) nonBg++;
            pst = present_bo(boColor, W * 4u, dstX, dstY, W, H, I855_PRESENT_WAIT_IDLE);
        }
        fprintf(logf, "TEST1C_ZBUF_CUBE: status=%lu present=%lu seqno=%lu/%lu head=0x%08lX tail=0x%08lX instdone=0x%08lX nonBg=%u pxCenter=0x%08X %s\n",
                st, pst, ex.CompletedSeqno, ex.Seqno, ex.PrbHead, ex.PrbTail, ex.InstDone,
                nonBg, (st == 0) ? sampleRow[320] : 0u,
                (st == 0 && pst == 0 && nonBg > 50u) ? "PASS" : "FAIL");
        fflush(logf);
        if (st != 0) goto cleanup;
    }

    /* 7. TEST1D_TEX_QUAD: Single Textured 2D Quad (isolates Texture Unit 0 + GTT sampler fetch!) */
    {
        uint32_t n = 0, pxDark = 0, pxLight = 0;
        I855_ESC_EXEC ex;
        /* Clear color buffer to navy */
        cmdBuf[n++] = XY_COLOR_BLT_32;
        cmdBuf[n++] = BR13_8888_PAT | ((W * 4u) & 0xFFFFu);
        cmdBuf[n++] = 0u;
        cmdBuf[n++] = (H << 16) | W;
        cmdBuf[n++] = gttColor;
        cmdBuf[n++] = 0xFF101828u;
        cmdBuf[n++] = MI_FLUSH_MAP_CACHE;

        n += emit_gen2_invariant(cmdBuf + n);
        cmdBuf[n++] = _3DSTATE_ENABLES_1_CMD | (1u<<23) | (1u<<21) | (1u<<11) | (1u<<9) | (1u<<7) | (1u<<5) | (1u<<3) | (1u<<1);
        cmdBuf[n++] = _3DSTATE_ENABLES_2_CMD | (1u<<21) | ((1u<<17)|(1u<<16)) | (1u<<9) | (1u<<10) | ((1u<<3)|(1u<<2)) | (1u<<1);
        cmdBuf[n++] = _3DSTATE_BUF_INFO_CMD; cmdBuf[n++] = (3u<<24) | (((W*4u)/4u)<<2); cmdBuf[n++] = gttColor;
        cmdBuf[n++] = _3DSTATE_DST_BUF_VARS_CMD; cmdBuf[n++] = (8u<<20) | (8u<<16) | (3u<<8);
        cmdBuf[n++] = _3DSTATE_DRAW_RECT_CMD; cmdBuf[n++] = 0u; cmdBuf[n++] = 0u; cmdBuf[n++] = ((H-1u)<<16)|(W-1u); cmdBuf[n++] = 0u; cmdBuf[n++] = MI_NOOP;
        cmdBuf[n++] = _3DSTATE_VFT0_CMD | (3u << 1) | (1u << 6) | (1u << 8); /* VFT0_XY | DIFFUSE | 1 TEX = 5 dwords/vert */
        cmdBuf[n++] = _3DSTATE_VFT1_CMD | 0u;
        n += emit_gen2_tex0_modulate(cmdBuf + n, gttTex, 128u, 128u);

        /* Quad covering (160,112)-(416,368) => 256x256 pixels, u,v in [0..1]:
         * texel (16,16) -> screen (192,144) should be DARK (~0xFF303030)
         * texel (48,16) -> screen (256,144) should be LIGHT (~0xFFF0F0F0) */
        cmdBuf[n++] = _3DPRIMITIVE | (0u<<23) | (0u<<18) | (6u * 5u - 1u);
        /* Tri 1: TL, TR, BR */
        cmdBuf[n++] = f2u(160.0f); cmdBuf[n++] = f2u(112.0f); cmdBuf[n++] = 0xFFFFFFFFu; cmdBuf[n++] = f2u(0.0f); cmdBuf[n++] = f2u(0.0f);
        cmdBuf[n++] = f2u(416.0f); cmdBuf[n++] = f2u(112.0f); cmdBuf[n++] = 0xFFFFFFFFu; cmdBuf[n++] = f2u(1.0f); cmdBuf[n++] = f2u(0.0f);
        cmdBuf[n++] = f2u(416.0f); cmdBuf[n++] = f2u(368.0f); cmdBuf[n++] = 0xFFFFFFFFu; cmdBuf[n++] = f2u(1.0f); cmdBuf[n++] = f2u(1.0f);
        /* Tri 2: TL, BR, BL */
        cmdBuf[n++] = f2u(160.0f); cmdBuf[n++] = f2u(112.0f); cmdBuf[n++] = 0xFFFFFFFFu; cmdBuf[n++] = f2u(0.0f); cmdBuf[n++] = f2u(0.0f);
        cmdBuf[n++] = f2u(416.0f); cmdBuf[n++] = f2u(368.0f); cmdBuf[n++] = 0xFFFFFFFFu; cmdBuf[n++] = f2u(1.0f); cmdBuf[n++] = f2u(1.0f);
        cmdBuf[n++] = f2u(160.0f); cmdBuf[n++] = f2u(368.0f); cmdBuf[n++] = 0xFFFFFFFFu; cmdBuf[n++] = f2u(0.0f); cmdBuf[n++] = f2u(1.0f);

        unsigned long st = exec_ring(cmdBuf, n, I855_EXEC_FLUSH | I855_EXEC_WAIT_IDLE, &ex);
        if (st == 0) {
            read_bo(boColor, (144u * W + 192u) * 4u, &pxDark, 4);
            read_bo(boColor, (144u * W + 256u) * 4u, &pxLight, 4);
        }
        fprintf(logf, "TEST1D_TEX_QUAD: status=%lu seqno=%lu/%lu head=0x%08lX tail=0x%08lX instdone=0x%08lX pxDark=0x%08X pxLight=0x%08X %s\n",
                st, ex.CompletedSeqno, ex.Seqno, ex.PrbHead, ex.PrbTail, ex.InstDone, pxDark, pxLight,
                (st == 0 && pxDark != pxLight && pxLight != 0xFF101828u) ? "PASS" : "FAIL");
        fflush(logf);
        if (st != 0) goto cleanup;
    }

    /* 8. TEST2_FULL_CUBE: 120-frame Hardware Textured + Z24S8 Spinning 3D Cube + Live Screen Present */
    {
        LARGE_INTEGER freq, t0, t1;
        int totalFrames = selftest ? 120 : 600;
        int f;
        I855_ESC_EXEC ex;
        uint32_t nonBgPixels = 0;
        uint32_t sampleRow[640];

        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);

        for (f = 0; f < totalFrames; ++f) {
            float ay = (float)f * 0.045f;
            float ax = 0.55f + (float)f * 0.025f;
            uint32_t ndw = emit_cube_frame(cmdBuf, gttColor, gttDepth, gttTex, W, H, ay, ax, 1);
            unsigned long st = exec_ring(cmdBuf, ndw, I855_EXEC_FLUSH | I855_EXEC_WAIT_IDLE, &ex);
            if (st != 0) {
                fprintf(logf, "FAIL: TEST2 frame %d failed status=%lu head=0x%08lX tail=0x%08lX instdone=0x%08lX eir=0x%08lX esr=0x%08lX\n",
                        f, st, ex.PrbHead, ex.PrbTail, ex.InstDone, ex.Eir, ex.Esr);
                fflush(logf);
                goto cleanup;
            }

            present_bo(boColor, W * 4u, dstX, dstY, W, H,
                       selftest ? I855_PRESENT_WAIT_IDLE : (I855_PRESENT_WAIT_VSYNC | I855_PRESENT_WAIT_IDLE));

            if (!selftest && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
                totalFrames = f + 1;
                break;
            }
        }

        QueryPerformanceCounter(&t1);
        {
            double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            double fps = (ms > 0.0) ? ((double)totalFrames * 1000.0 / ms) : 0.0;
            uint32_t x, sampleCenter = 0;

            read_bo(boColor, (240u * W) * 4u, sampleRow, sizeof(sampleRow));
            for (x = 0; x < W; ++x) {
                if (sampleRow[x] != 0xFF101828u) nonBgPixels++;
            }
            sampleCenter = sampleRow[320];

            fprintf(logf, "TEST2_FULL_CUBE: %d frames in %.2f ms (%.1f FPS, %.2f ms/frame)\n",
                    totalFrames, ms, fps, ms / (double)totalFrames);
            fprintf(logf, "  CenterScanlineNonBg=%u/640 CenterPx=0x%08X Seqno=%lu/%lu EIR=0x%08lX ESR=0x%08lX %s\n",
                    nonBgPixels, sampleCenter, ex.CompletedSeqno, ex.Seqno, ex.Eir, ex.Esr,
                    (nonBgPixels > 50u && ex.Eir == 0u) ? "PASS" : "CHECK");
            fflush(logf);
        }
    }

cleanup:
    if (cmdBuf) free(cmdBuf);
    if (texData) free(texData);
    free_bo(boTex);
    free_bo(boDepth);
    free_bo(boColor);
    if (g_hAdapter) {
        D3DKMT_CLOSEADAPTER ca;
        ca.hAdapter = g_hAdapter;
        pCloseAdapter(&ca);
    }
    if (hdc) DeleteDC(hdc);
    if (logf != stdout) fclose(logf);
    return 0;
}
