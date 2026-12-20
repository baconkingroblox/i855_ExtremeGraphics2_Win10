/*
 * i855yuv.c — Intel 855GM Hardware YUV Video Overlay Selftest & Raw I420 Player
 * Uses i855kmdod v1.3 D3DKMTEscape (I855_ESC_OVERLAY_PUT / I855_ESC_OVERLAY_OFF)
 * to perform zero-CPU YUV->RGB conversion and hardware polyphase scaling on Pipe B!
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "i855_esc.h"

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

typedef NTSTATUS (APIENTRY *PFN_OA)(D3DKMT_OPENADAPTERFROMHDC*);
typedef NTSTATUS (APIENTRY *PFN_CA)(D3DKMT_CLOSEADAPTER*);
typedef NTSTATUS (APIENTRY *PFN_ES)(D3DKMT_ESCAPE*);

static PFN_OA g_oa;
static PFN_CA g_ca;
static PFN_ES g_es;
static D3DKMT_HANDLE g_hAdapter;
static unsigned char* g_ioBuf;

static int esc(void* data, UINT size) {
    D3DKMT_ESCAPE e;
    ZeroMemory(&e, sizeof(e));
    e.hAdapter = g_hAdapter;
    e.pPrivateDriverData = data;
    e.PrivateDriverDataSize = size;
    return (g_es(&e) == 0);
}

static unsigned long bo_alloc(unsigned long size) {
    I855_ESC_ALLOC a;
    ZeroMemory(&a, sizeof(a));
    a.Hdr.Magic   = I855_ESC_MAGIC;
    a.Hdr.Version = I855_ESC_VERSION;
    a.Hdr.Op      = I855_ESC_ALLOC_BO;
    a.Size        = size;
    if (!esc(&a, sizeof(a)) || a.Hdr.Status != I855_ESC_OK) return 0;
    return a.Handle;
}

static void bo_free(unsigned long handle) {
    I855_ESC_FREE f;
    if (!handle) return;
    ZeroMemory(&f, sizeof(f));
    f.Hdr.Magic   = I855_ESC_MAGIC;
    f.Hdr.Version = I855_ESC_VERSION;
    f.Hdr.Op      = I855_ESC_FREE_BO;
    f.Handle      = handle;
    esc(&f, sizeof(f));
}

static int bo_write(unsigned long handle, unsigned long offset, const void* src, unsigned long size) {
    unsigned long pos = 0;
    while (pos < size) {
        I855_ESC_BO_IO* io = (I855_ESC_BO_IO*)g_ioBuf;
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
        if (!esc(g_ioBuf, (UINT)(sizeof(*io) + chunk)) || io->Hdr.Status != I855_ESC_OK) return 0;
        pos += chunk;
    }
    return 1;
}

static void overlay_off(void) {
    I855_ESC_HDR h;
    ZeroMemory(&h, sizeof(h));
    h.Magic   = I855_ESC_MAGIC;
    h.Version = I855_ESC_VERSION;
    h.Op      = I855_ESC_OVERLAY_OFF;
    esc(&h, sizeof(h));
}

static void gen_test_i420_frame(unsigned char* buf, unsigned long w, unsigned long h,
                                unsigned long strideY, unsigned long strideUV,
                                unsigned long offU, unsigned long offV, int frame)
{
    /* Classic SMPTE-inspired color bars (top 65%) + animated plasma sweep (bottom 35%) */
    static const unsigned char barY[8] = { 235, 210, 170, 145, 106,  81,  41,  16 };
    static const unsigned char barU[8] = { 128,  16, 166,  54, 202,  90, 240, 128 };
    static const unsigned char barV[8] = { 128, 146,  16,  34, 222, 240, 110, 128 };
    unsigned long y, x;
    unsigned long splitY = (h * 65u) / 100u;

    for (y = 0; y < h; ++y) {
        unsigned char* rowY = buf + y * strideY;
        if (y < splitY) {
            for (x = 0; x < w; ++x) {
                unsigned long bar = (((x + (unsigned long)(frame * 3)) % w) * 8u) / w;
                rowY[x] = barY[bar & 7u];
            }
        } else {
            for (x = 0; x < w; ++x) {
                int v = 128 + (int)(90.0f * sinf((float)(x + frame * 4) * 0.045f + (float)y * 0.03f));
                if (v < 16) v = 16; if (v > 235) v = 235;
                rowY[x] = (unsigned char)v;
            }
        }
    }

    for (y = 0; y < h / 2u; ++y) {
        unsigned char* rowU = buf + offU + y * strideUV;
        unsigned char* rowV = buf + offV + y * strideUV;
        if (y * 2u < splitY) {
            for (x = 0; x < w / 2u; ++x) {
                unsigned long bar = ((((x * 2u) + (unsigned long)(frame * 3)) % w) * 8u) / w;
                rowU[x] = barU[bar & 7u];
                rowV[x] = barV[bar & 7u];
            }
        } else {
            for (x = 0; x < w / 2u; ++x) {
                int u = 128 + (int)(80.0f * cosf((float)(x * 2u - frame * 3) * 0.04f));
                int v = 128 + (int)(80.0f * sinf((float)(y * 2u + frame * 5) * 0.05f));
                if (u < 16) u = 16; if (u > 240) u = 240;
                if (v < 16) v = 16; if (v > 240) v = 240;
                rowU[x] = (unsigned char)u;
                rowV[x] = (unsigned char)v;
            }
        }
    }
}

int main(int argc, char** argv) {
    HMODULE hGdi;
    HDC hdc;
    D3DKMT_OPENADAPTERFROMHDC oa;
    I855_ESC_INFO info;
    int selftest = (argc < 2 || strcmp(argv[1], "--selftest") == 0);

    hGdi = GetModuleHandleA("gdi32.dll");
    g_oa = (PFN_OA)GetProcAddress(hGdi, "D3DKMTOpenAdapterFromHdc");
    g_ca = (PFN_CA)GetProcAddress(hGdi, "D3DKMTCloseAdapter");
    g_es = (PFN_ES)GetProcAddress(hGdi, "D3DKMTEscape");
    if (!g_oa || !g_ca || !g_es) { printf("Missing D3DKMT exports\n"); return 1; }

    {
        DISPLAY_DEVICEA dd;
        char devName[64] = "\\\\.\\DISPLAY1";
        DWORD idx;
        ZeroMemory(&dd, sizeof(dd)); dd.cb = sizeof(dd);
        for (idx = 0; EnumDisplayDevicesA(NULL, idx, &dd, 0); ++idx) {
            if ((dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && dd.DeviceName[0]) {
                lstrcpynA(devName, dd.DeviceName, sizeof(devName));
                break;
            }
        }
        hdc = CreateDCA(devName, NULL, NULL, NULL);
    }
    ZeroMemory(&oa, sizeof(oa));
    oa.hDc = hdc;
    if (g_oa(&oa) != 0) { printf("D3DKMTOpenAdapterFromHdc failed\n"); DeleteDC(hdc); return 1; }
    g_hAdapter = oa.hAdapter;
    g_ioBuf = (unsigned char*)malloc(sizeof(I855_ESC_BO_IO) + I855_MAX_IO_BYTES);

    ZeroMemory(&info, sizeof(info));
    info.Hdr.Magic   = I855_ESC_MAGIC;
    info.Hdr.Version = I855_ESC_VERSION;
    info.Hdr.Op      = I855_ESC_GET_INFO;
    if (!esc(&info, sizeof(info)) || info.Hdr.Status != I855_ESC_OK) {
        printf("GET_INFO failed (status=%lu)\n", info.Hdr.Status);
        goto cleanup;
    }

    printf("i855yuv: Native=%lux%lu RingReady=%lu OverlayReady=%lu ESR=0x%08lX DOVSTA=0x%08lX\n",
           info.NativeWidth, info.NativeHeight, info.RingReady, info.OverlayReady, info.Esr, info.Dovsta);
    if (!info.RingReady || !info.OverlayReady) {
        printf("ERROR: Hardware overlay not ready (upgrade to i855kmdod v1.3 and reboot)\n");
        goto cleanup;
    }

    if (selftest) {
        unsigned long srcW = 320u, srcH = 240u;
        unsigned long strideY = (srcW + 63u) & ~63u;          /* 320 */
        unsigned long strideUV = ((srcW / 2u) + 63u) & ~63u;  /* 192 */
        unsigned long offY = 0u;
        unsigned long offU = strideY * srcH;                  /* 76800 */
        unsigned long offV = offU + strideUV * (srcH / 2u);   /* 99840 */
        unsigned long totalBytes = offV + strideUV * (srcH / 2u);
        unsigned long bo = bo_alloc(totalBytes);
        unsigned char* frameBuf = (unsigned char*)malloc(totalBytes);
        LARGE_INTEGER freq, t0, t1;
        int f, numFrames = 90, underruns = 0, failures = 0;
        unsigned long lastDovsta = 0;

        if (!bo || !frameBuf) { printf("Alloc failed\n"); free(frameBuf); bo_free(bo); goto cleanup; }

        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);

        for (f = 0; f < numFrames; ++f) {
            I855_ESC_OVERLAY ovl;
            gen_test_i420_frame(frameBuf, srcW, srcH, strideY, strideUV, offU, offV, f);
            bo_write(bo, 0, frameBuf, totalBytes);

            ZeroMemory(&ovl, sizeof(ovl));
            ovl.Hdr.Magic   = I855_ESC_MAGIC;
            ovl.Hdr.Version = I855_ESC_VERSION;
            ovl.Hdr.Op      = I855_ESC_OVERLAY_PUT;
            ovl.BoHandle    = bo;
            ovl.Format      = I855_OVL_FMT_I420;
            ovl.Flags       = 0u;
            ovl.SrcWidth    = srcW;
            ovl.SrcHeight   = srcH;
            ovl.StrideY     = strideY;
            ovl.StrideUV    = strideUV;
            ovl.OffsetY     = offY;
            ovl.OffsetU     = offU;
            ovl.OffsetV     = offV;
            ovl.DstX        = (info.NativeWidth  > 800u) ? (info.NativeWidth  - 800u) / 2u : 0u;
            ovl.DstY        = (info.NativeHeight > 600u) ? (info.NativeHeight - 600u) / 2u : 0u;
            ovl.DstWidth    = (info.NativeWidth  >= 800u) ? 800u : info.NativeWidth;
            ovl.DstHeight   = (info.NativeHeight >= 600u) ? 600u : info.NativeHeight;
            if (!esc(&ovl, sizeof(ovl)) || ovl.Hdr.Status != I855_ESC_OK) {
                printf("Frame %d OVERLAY_PUT failed (status=%lu)\n", f, ovl.Hdr.Status);
                failures++;
                break;
            }
            lastDovsta = ovl.Dovsta;
            if (ovl.Dovsta & (1u << 17)) underruns++;
        }

        QueryPerformanceCounter(&t1);
        overlay_off();
        bo_free(bo);
        free(frameBuf);

        ZeroMemory(&info, sizeof(info));
        info.Hdr.Magic = I855_ESC_MAGIC; info.Hdr.Version = I855_ESC_VERSION; info.Hdr.Op = I855_ESC_GET_INFO;
        esc(&info, sizeof(info));

        {
            double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            double fps = (ms > 0.0) ? ((double)f * 1000.0 / ms) : 0.0;
            printf("OVERLAY_SELFTEST: %s (%d/%d frames in %.2f ms = %.1f FPS, underruns=%d, DOVSTA=0x%08lX, ESR=0x%08lX)\n",
                   (failures == 0 && info.Esr == 0) ? "PASS" : "FAIL",
                   f, numFrames, ms, fps, underruns, lastDovsta, info.Esr);
        }
    } else {
        /* Raw I420 player: i855yuv.exe <file.yuv> <W> <H> [fps] [dstX dstY dstW dstH] */
        FILE* fp;
        unsigned long srcW, srcH, fps = 30u, dstX, dstY, dstW, dstH;
        unsigned long strideY, strideUV, offU, offV, totalBytes, bo;
        unsigned char* frameBuf;
        unsigned char* rawRow;
        DWORD frameMs;

        if (argc < 4) {
            printf("Usage:\n  i855yuv.exe --selftest\n  i855yuv.exe <file.yuv> <W> <H> [fps] [dstX dstY dstW dstH]\n");
            goto cleanup;
        }
        srcW = (unsigned long)atoi(argv[2]);
        srcH = (unsigned long)atoi(argv[3]);
        if (argc >= 5) fps = (unsigned long)atoi(argv[4]);
        if (fps == 0u) fps = 30u;
        dstX = (argc >= 9) ? (unsigned long)atoi(argv[5]) : 0u;
        dstY = (argc >= 9) ? (unsigned long)atoi(argv[6]) : 0u;
        dstW = (argc >= 9) ? (unsigned long)atoi(argv[7]) : info.NativeWidth;
        dstH = (argc >= 9) ? (unsigned long)atoi(argv[8]) : info.NativeHeight;

        fp = fopen(argv[1], "rb");
        if (!fp) { printf("Cannot open %s\n", argv[1]); goto cleanup; }

        strideY  = (srcW + 63u) & ~63u;
        strideUV = ((srcW / 2u) + 63u) & ~63u;
        offU     = strideY * srcH;
        offV     = offU + strideUV * (srcH / 2u);
        totalBytes = offV + strideUV * (srcH / 2u);
        bo = bo_alloc(totalBytes);
        frameBuf = (unsigned char*)calloc(1, totalBytes);
        rawRow   = (unsigned char*)malloc(srcW);
        frameMs  = 1000u / fps;

        printf("Playing %s (%lux%lu I420 -> %lux%lu @ %lu FPS). Press ESC to stop.\n",
               argv[1], srcW, srcH, dstW, dstH, fps);

        while (!(GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
            DWORD tStart = GetTickCount();
            unsigned long y;
            I855_ESC_OVERLAY ovl;

            for (y = 0; y < srcH; ++y) {
                if (fread(frameBuf + y * strideY, 1, srcW, fp) != srcW) goto eof;
            }
            for (y = 0; y < srcH / 2u; ++y) {
                if (fread(frameBuf + offU + y * strideUV, 1, srcW / 2u, fp) != srcW / 2u) goto eof;
            }
            for (y = 0; y < srcH / 2u; ++y) {
                if (fread(frameBuf + offV + y * strideUV, 1, srcW / 2u, fp) != srcW / 2u) goto eof;
            }
            bo_write(bo, 0, frameBuf, totalBytes);

            ZeroMemory(&ovl, sizeof(ovl));
            ovl.Hdr.Magic   = I855_ESC_MAGIC;
            ovl.Hdr.Version = I855_ESC_VERSION;
            ovl.Hdr.Op      = I855_ESC_OVERLAY_PUT;
            ovl.BoHandle    = bo;
            ovl.Format      = I855_OVL_FMT_I420;
            ovl.SrcWidth    = srcW;
            ovl.SrcHeight   = srcH;
            ovl.StrideY     = strideY;
            ovl.StrideUV    = strideUV;
            ovl.OffsetY     = 0u;
            ovl.OffsetU     = offU;
            ovl.OffsetV     = offV;
            ovl.DstX        = dstX;
            ovl.DstY        = dstY;
            ovl.DstWidth    = dstW;
            ovl.DstHeight   = dstH;
            if (!esc(&ovl, sizeof(ovl)) || ovl.Hdr.Status != I855_ESC_OK) break;

            {
                DWORD elapsed = GetTickCount() - tStart;
                if (elapsed < frameMs) Sleep(frameMs - elapsed);
            }
        }
    eof:
        overlay_off();
        bo_free(bo);
        free(rawRow);
        free(frameBuf);
        fclose(fp);
    }

cleanup:
    free(g_ioBuf);
    { D3DKMT_CLOSEADAPTER ca; ca.hAdapter = g_hAdapter; g_ca(&ca); }
    DeleteDC(hdc);
    return 0;
}
