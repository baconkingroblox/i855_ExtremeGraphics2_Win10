/*
 * i855play.c — Lightweight Intel 855GM Pipe B Hardware YUV Overlay Video Player
 *
 * Drives i855kmdod v1.3+ directly via gdi32.dll!D3DKMTEscape (I855_ESC_OVERLAY_PUT, I420).
 * The 855GM hardware overlay performs YUV->RGB conversion and scaling to 1024x768 for free.
 *
 * Usage:
 *   i855play.exe --demo                      60 FPS animated I420 hardware overlay test
 *   i855play.exe --raw <W> <H> <FPS>         Read planar I420 frames from stdin
 *   i855play.exe [--res 360|480] <file|url>  Decode via ffmpeg (+ yt-dlp for YouTube URLs)
 *
 * Controls:
 *   F / Double-click : Toggle fullscreen (1024x768)
 *   Space            : Pause / Resume
 *   Esc / Q          : Quit cleanly (turns overlay off & frees BOs)
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <io.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../i855kmdod/i855_esc.h"

#define OVL_COLORKEY_RGB 0x0008040Cu
#define OVL_COLORKEY_WIN RGB(0x08, 0x04, 0x0C)

/* Minimal D3DKMT definitions for gdi32.dll (avoids WDK dependency) */
typedef UINT D3DKMT_HANDLE;
typedef struct {
    HDC           hDc;
    D3DKMT_HANDLE hAdapter;
    LUID          AdapterLuid;
    UINT          VidPnSourceId;
} KMT_OPEN_ADAPTER_HDC;

typedef struct {
    D3DKMT_HANDLE hAdapter;
} KMT_CLOSE_ADAPTER;

typedef struct {
    D3DKMT_HANDLE hAdapter;
    D3DKMT_HANDLE hDevice;
    UINT          Type;
    UINT          Flags;
    void*         pPrivateDriverData;
    UINT          PrivateDriverDataSize;
    D3DKMT_HANDLE hContext;
} KMT_ESCAPE;

typedef LONG (APIENTRY *PFN_D3DKMTOpenAdapterFromHdc)(KMT_OPEN_ADAPTER_HDC*);
typedef LONG (APIENTRY *PFN_D3DKMTCloseAdapter)(const KMT_CLOSE_ADAPTER*);
typedef LONG (APIENTRY *PFN_D3DKMTEscape)(const KMT_ESCAPE*);

static PFN_D3DKMTOpenAdapterFromHdc g_pfnOpen   = NULL;
static PFN_D3DKMTCloseAdapter       g_pfnClose  = NULL;
static PFN_D3DKMTEscape             g_pfnEscape = NULL;
static D3DKMT_HANDLE                g_hAdapter  = 0;
static unsigned long                g_nativeW   = 1024;
static unsigned long                g_nativeH   = 768;
static unsigned char*               g_ioStage   = NULL;

/* Player runtime state */
static HWND     g_hwnd       = NULL;
static int      g_running    = 1;
static int      g_paused     = 0;
static int      g_fullscreen = 0;
static int      g_winInvalid = 0;
static RECT     g_savedRect  = {0};
static DWORD    g_savedStyle = 0;
static int      g_vidW       = 640;
static int      g_vidH       = 360;
static int      g_ovlVisible = 0;
static unsigned long g_bo[2] = {0, 0};
static int      g_boIdx      = 0;
static unsigned long g_boBytes = 0;
static unsigned long g_strideY = 0;
static unsigned long g_strideUV = 0;
static unsigned long g_offU = 0;
static unsigned long g_offV = 0;

/* Audio state (waveOut 44.1 kHz stereo S16LE) */
#define AUD_BUFS     8
#define AUD_BUF_SIZE 8192
static HWAVEOUT      g_hWaveOut = NULL;
static HANDLE        g_hAudPipe = INVALID_HANDLE_VALUE;
static HANDLE        g_hAudThread = NULL;
static volatile int  g_audActive = 0;
static volatile int  g_audStop   = 0;
static volatile long g_audQueued = 0;
static WAVEHDR       g_audHdr[AUD_BUFS];
static unsigned char g_audData[AUD_BUFS][AUD_BUF_SIZE];
static HANDLE        g_audEvent  = NULL;
static CRITICAL_SECTION g_audCs;

static int esc_send(void* buf, UINT size) {
    KMT_ESCAPE e;
    if (!g_pfnEscape || !g_hAdapter) return -1;
    ZeroMemory(&e, sizeof(e));
    e.hAdapter = g_hAdapter;
    e.Type = 0; /* D3DKMT_ESCAPE_DRIVERPRIVATE */
    e.pPrivateDriverData = buf;
    e.PrivateDriverDataSize = size;
    return (int)g_pfnEscape(&e);
}

static int hw_init(void) {
    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    KMT_OPEN_ADAPTER_HDC oa;
    I855_ESC_INFO info;
    if (!gdi) return 0;
    g_pfnOpen   = (PFN_D3DKMTOpenAdapterFromHdc)GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc");
    g_pfnClose  = (PFN_D3DKMTCloseAdapter)GetProcAddress(gdi, "D3DKMTCloseAdapter");
    g_pfnEscape = (PFN_D3DKMTEscape)GetProcAddress(gdi, "D3DKMTEscape");
    if (!g_pfnOpen || !g_pfnClose || !g_pfnEscape) {
        fprintf(stderr, "i855play: D3DKMT exports missing from gdi32.dll\n");
        return 0;
    }

    ZeroMemory(&oa, sizeof(oa));
    oa.hDc = CreateDCA("DISPLAY", "\\\\.\\DISPLAY1", NULL, NULL);
    if (!oa.hDc) oa.hDc = GetDC(NULL);
    if (g_pfnOpen(&oa) != 0 || !oa.hAdapter) {
        if (oa.hDc) DeleteDC(oa.hDc);
        fprintf(stderr, "i855play: D3DKMTOpenAdapterFromHdc failed\n");
        return 0;
    }
    g_hAdapter = oa.hAdapter;
    DeleteDC(oa.hDc);

    ZeroMemory(&info, sizeof(info));
    info.Hdr.Magic   = I855_ESC_MAGIC;
    info.Hdr.Version = I855_ESC_VERSION;
    info.Hdr.Op      = I855_ESC_GET_INFO;
    if (esc_send(&info, sizeof(info)) != 0 || info.Hdr.Status != I855_ESC_OK) {
        fprintf(stderr, "i855play: i855kmdod not active or escape failed\n");
        return 0;
    }
    if (!info.RingReady || !info.OverlayReady) {
        fprintf(stderr, "i855play: GPU overlay not ready (RingReady=%lu OverlayReady=%lu ESR=0x%lX)\n",
                info.RingReady, info.OverlayReady, info.Esr);
        return 0;
    }
    if (info.NativeWidth > 0 && info.NativeHeight > 0) {
        g_nativeW = info.NativeWidth;
        g_nativeH = info.NativeHeight;
    }
    g_ioStage = (unsigned char*)malloc(sizeof(I855_ESC_BO_IO) + I855_MAX_IO_BYTES);
    return (g_ioStage != NULL);
}

static unsigned long hw_alloc_bo(unsigned long bytes) {
    I855_ESC_ALLOC req;
    ZeroMemory(&req, sizeof(req));
    req.Hdr.Magic   = I855_ESC_MAGIC;
    req.Hdr.Version = I855_ESC_VERSION;
    req.Hdr.Op      = I855_ESC_ALLOC_BO;
    req.Size        = bytes;
    if (esc_send(&req, sizeof(req)) != 0 || req.Hdr.Status != I855_ESC_OK) return 0;
    return req.Handle;
}

static void hw_free_bo(unsigned long handle) {
    I855_ESC_FREE req;
    if (!handle) return;
    ZeroMemory(&req, sizeof(req));
    req.Hdr.Magic   = I855_ESC_MAGIC;
    req.Hdr.Version = I855_ESC_VERSION;
    req.Hdr.Op      = I855_ESC_FREE_BO;
    req.Handle      = handle;
    esc_send(&req, sizeof(req));
}

static int hw_write_bo(unsigned long handle, unsigned long offset, const void* src, unsigned long size) {
    unsigned long pos = 0;
    if (!handle || !g_ioStage) return 0;
    while (pos < size) {
        I855_ESC_BO_IO* io = (I855_ESC_BO_IO*)g_ioStage;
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
        if (esc_send(g_ioStage, (UINT)(sizeof(*io) + chunk)) != 0 || io->Hdr.Status != I855_ESC_OK) {
            return 0;
        }
        pos += chunk;
    }
    return 1;
}

static void hw_overlay_off(void) {
    I855_ESC_HDR req;
    if (!g_ovlVisible) return;
    ZeroMemory(&req, sizeof(req));
    req.Magic   = I855_ESC_MAGIC;
    req.Version = I855_ESC_VERSION;
    req.Op      = I855_ESC_OVERLAY_OFF;
    esc_send(&req, sizeof(req));
    g_ovlVisible = 0;
}

static void hw_shutdown(void) {
    hw_overlay_off();
    if (g_bo[0]) { hw_free_bo(g_bo[0]); g_bo[0] = 0; }
    if (g_bo[1]) { hw_free_bo(g_bo[1]); g_bo[1] = 0; }
    if (g_hAdapter && g_pfnClose) {
        KMT_CLOSE_ADAPTER ca;
        ca.hAdapter = g_hAdapter;
        g_pfnClose(&ca);
        g_hAdapter = 0;
    }
    free(g_ioStage);
    g_ioStage = NULL;
}

static int alloc_video_bos(int w, int h) {
    unsigned long yBytes, uvBytes;
    g_vidW = w & ~1;
    g_vidH = h & ~1;
    if (g_vidW < 20) g_vidW = 20;
    if (g_vidH < 12) g_vidH = 12;

    g_strideY  = ((unsigned long)g_vidW + 63u) & ~63u;
    g_strideUV = ((unsigned long)(g_vidW / 2) + 63u) & ~63u;
    yBytes     = g_strideY * (unsigned long)g_vidH;
    uvBytes    = g_strideUV * (unsigned long)(g_vidH / 2);
    g_offU     = (yBytes + 4095u) & ~4095u;
    g_offV     = (g_offU + uvBytes + 4095u) & ~4095u;
    g_boBytes  = (g_offV + uvBytes + 4095u) & ~4095u;

    g_bo[0] = hw_alloc_bo(g_boBytes);
    g_bo[1] = hw_alloc_bo(g_boBytes);
    if (!g_bo[0] || !g_bo[1]) {
        fprintf(stderr, "i855play: failed to allocate ping-pong YUV BOs (%lu B each)\n", g_boBytes);
        return 0;
    }
    return 1;
}

static int calc_dest_rect(int* dx, int* dy, int* dw, int* dh) {
    RECT cr;
    POINT tl = {0, 0};
    int cw, ch, tw, th, tx, ty;
    if (!g_hwnd || !IsWindowVisible(g_hwnd) || IsIconic(g_hwnd)) return 0;
    if (!GetClientRect(g_hwnd, &cr)) return 0;
    cw = cr.right - cr.left;
    ch = cr.bottom - cr.top;
    if (cw < 16 || ch < 16) return 0;
    ClientToScreen(g_hwnd, &tl);

    /* Aspect-preserving fit inside client rect */
    tw = cw;
    th = (int)(((long long)cw * g_vidH) / g_vidW);
    if (th > ch) {
        th = ch;
        tw = (int)(((long long)ch * g_vidW) / g_vidH);
    }
    tx = tl.x + (cw - tw) / 2;
    ty = tl.y + (ch - th) / 2;

    /* Clamp safely to Pipe B native scanout */
    if (tx < 0) { tw += tx; tx = 0; }
    if (ty < 0) { th += ty; ty = 0; }
    if (tx >= (int)g_nativeW || ty >= (int)g_nativeH) return 0;
    if (tx + tw > (int)g_nativeW) tw = (int)g_nativeW - tx;
    if (ty + th > (int)g_nativeH) th = (int)g_nativeH - ty;
    if (tw < 2 || th < 2) return 0;
    /* Keep within 855GM 8x downscale limit */
    if ((g_vidW / tw) > 7 || (g_vidH / th) > 7) return 0;

    *dx = tx; *dy = ty; *dw = tw; *dh = th;
    return 1;
}

static int present_i420(const unsigned char* ySrc, const unsigned char* uSrc, const unsigned char* vSrc,
                        unsigned char* stageBuf) {
    unsigned long bo = g_bo[g_boIdx];
    int dx, dy, dw, dh;
    I855_ESC_OVERLAY ovl;

    if (!calc_dest_rect(&dx, &dy, &dw, &dh)) {
        hw_overlay_off();
        return 1;
    }

    /* Fast path when width matches 64-byte aligned stride (e.g. 640x360, 640x480, 512x288) */
    if ((unsigned long)g_vidW == g_strideY && (unsigned long)(g_vidW / 2) == g_strideUV &&
        uSrc == ySrc + (size_t)g_vidW * g_vidH &&
        vSrc == uSrc + (size_t)(g_vidW / 2) * (g_vidH / 2)) {
        unsigned long yBytes  = (unsigned long)g_vidW * g_vidH;
        unsigned long uvBytes = (unsigned long)(g_vidW / 2) * (g_vidH / 2);
        if (!hw_write_bo(bo, 0,      ySrc, yBytes))  return 0;
        if (!hw_write_bo(bo, g_offU, uSrc, uvBytes)) return 0;
        if (!hw_write_bo(bo, g_offV, vSrc, uvBytes)) return 0;
    } else {
        int r, uvW = g_vidW / 2, uvH = g_vidH / 2;
        for (r = 0; r < g_vidH; ++r) {
            memcpy(stageBuf + (size_t)r * g_strideY, ySrc + (size_t)r * g_vidW, (size_t)g_vidW);
        }
        for (r = 0; r < uvH; ++r) {
            memcpy(stageBuf + g_offU + (size_t)r * g_strideUV, uSrc + (size_t)r * uvW, (size_t)uvW);
            memcpy(stageBuf + g_offV + (size_t)r * g_strideUV, vSrc + (size_t)r * uvW, (size_t)uvW);
        }
        if (!hw_write_bo(bo, 0, stageBuf, g_boBytes)) return 0;
    }

    ZeroMemory(&ovl, sizeof(ovl));
    ovl.Hdr.Magic   = I855_ESC_MAGIC;
    ovl.Hdr.Version = I855_ESC_VERSION;
    ovl.Hdr.Op      = I855_ESC_OVERLAY_PUT;
    ovl.BoHandle    = bo;
    ovl.Format      = I855_OVL_FMT_I420;
    ovl.Flags       = I855_OVL_FLAG_COLORKEY;
    ovl.SrcWidth    = (unsigned long)g_vidW;
    ovl.SrcHeight   = (unsigned long)g_vidH;
    ovl.StrideY     = g_strideY;
    ovl.StrideUV    = g_strideUV;
    ovl.OffsetY     = 0;
    ovl.OffsetU     = g_offU;
    ovl.OffsetV     = g_offV;
    ovl.DstX        = (unsigned long)dx;
    ovl.DstY        = (unsigned long)dy;
    ovl.DstWidth    = (unsigned long)dw;
    ovl.DstHeight   = (unsigned long)dh;
    ovl.ColorKey    = OVL_COLORKEY_RGB;

    if (esc_send(&ovl, sizeof(ovl)) != 0 || ovl.Hdr.Status != I855_ESC_OK) {
        fprintf(stderr, "i855play: OVERLAY_PUT failed status=%lu dovsta=0x%08lX\n",
                ovl.Hdr.Status, ovl.Dovsta);
        return 0;
    }
    g_ovlVisible = 1;
    g_boIdx ^= 1;
    return 1;
}

static void toggle_fullscreen(void) {
    if (!g_hwnd) return;
    if (!g_fullscreen) {
        g_savedStyle = (DWORD)GetWindowLongA(g_hwnd, GWL_STYLE);
        GetWindowRect(g_hwnd, &g_savedRect);
        SetWindowLongA(g_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_hwnd, HWND_TOP, 0, 0, (int)g_nativeW, (int)g_nativeH,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        g_fullscreen = 1;
    } else {
        SetWindowLongA(g_hwnd, GWL_STYLE, (LONG)g_savedStyle);
        SetWindowPos(g_hwnd, HWND_NOTOPMOST,
                     g_savedRect.left, g_savedRect.top,
                     g_savedRect.right - g_savedRect.left,
                     g_savedRect.bottom - g_savedRect.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        g_fullscreen = 0;
    }
    g_winInvalid = 1;
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT cr, vr;
        HBRUSH keyBr = CreateSolidBrush(OVL_COLORKEY_WIN);
        HBRUSH blkBr = (HBRUSH)GetStockObject(BLACK_BRUSH);
        GetClientRect(hwnd, &cr);
        FillRect(hdc, &cr, blkBr);
        {
            int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
            if (cw > 0 && ch > 0) {
                int tw = cw, th = (int)(((long long)cw * g_vidH) / g_vidW);
                if (th > ch) { th = ch; tw = (int)(((long long)ch * g_vidW) / g_vidH); }
                vr.left   = (cw - tw) / 2;
                vr.top    = (ch - th) / 2;
                vr.right  = vr.left + tw;
                vr.bottom = vr.top + th;
                FillRect(hdc, &vr, keyBr);
            }
        }
        DeleteObject(keyBr);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        g_winInvalid = 1;
        if (wp == SIZE_MINIMIZED) hw_overlay_off();
        return 0;
    case WM_MOVE:
        g_winInvalid = 1;
        return 0;
    case WM_LBUTTONDBLCLK:
        toggle_fullscreen();
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE || wp == 'Q') {
            g_running = 0;
        } else if (wp == 'F') {
            toggle_fullscreen();
        } else if (wp == VK_SPACE) {
            g_paused = !g_paused;
            if (g_hWaveOut) {
                if (g_paused) waveOutPause(g_hWaveOut);
                else waveOutRestart(g_hWaveOut);
            }
        }
        return 0;
    case WM_CLOSE:
    case WM_DESTROY:
        g_running = 0;
        hw_overlay_off();
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

static HWND create_player_window(int w, int h, const char* title) {
    WNDCLASSA wc;
    RECT wr;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    ZeroMemory(&wc, sizeof(wc));
    wc.style         = CS_DBLCLKS;
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "I855PlayWnd";
    RegisterClassA(&wc);

    wr.left = 0; wr.top = 0; wr.right = w; wr.bottom = h;
    AdjustWindowRect(&wr, style, FALSE);
    return CreateWindowA("I855PlayWnd", title, style,
                         CW_USEDEFAULT, CW_USEDEFAULT,
                         wr.right - wr.left, wr.bottom - wr.top,
                         NULL, NULL, wc.hInstance, NULL);
}

static void pump_messages(void) {
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) g_running = 0;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

/* =========================================================================
 * Audio thread (waveOut S16LE 44100 Hz stereo fed from named pipe)
 * ========================================================================= */
static void CALLBACK wave_cb(HWAVEOUT hwo, UINT uMsg, DWORD_PTR dwInst, DWORD_PTR dw1, DWORD_PTR dw2) {
    (void)hwo; (void)dwInst; (void)dw1; (void)dw2;
    if (uMsg == WOM_DONE) {
        InterlockedDecrement(&g_audQueued);
        if (g_audEvent) SetEvent(g_audEvent);
    }
}

static DWORD WINAPI audio_thread_proc(LPVOID param) {
    int idx = 0;
    WAVEFORMATEX wfx;
    (void)param;

    if (!ConnectNamedPipe(g_hAudPipe, NULL)) {
        if (GetLastError() != ERROR_PIPE_CONNECTED) return 0;
    }

    ZeroMemory(&wfx, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = 44100;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = 4;
    wfx.nAvgBytesPerSec = 44100 * 4;

    if (waveOutOpen(&g_hWaveOut, WAVE_MAPPER, &wfx, (DWORD_PTR)wave_cb, 0, CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
        g_hWaveOut = NULL;
        return 0;
    }
    ZeroMemory(g_audHdr, sizeof(g_audHdr));
    g_audActive = 1;

    while (!g_audStop) {
        DWORD got = 0, total = 0;
        while (InterlockedCompareExchange(&g_audQueued, 0, 0) >= AUD_BUFS && !g_audStop) {
            WaitForSingleObject(g_audEvent, 20);
        }
        if (g_audStop) break;
        while (total < AUD_BUF_SIZE && !g_audStop) {
            if (!ReadFile(g_hAudPipe, g_audData[idx] + total, AUD_BUF_SIZE - total, &got, NULL) || got == 0) {
                break;
            }
            total += got;
        }
        if (total == 0) break;
        total &= ~3u; /* align to stereo 16-bit sample */
        if (total == 0) break;

        EnterCriticalSection(&g_audCs);
        if (g_audHdr[idx].dwFlags & WHDR_PREPARED) {
            waveOutUnprepareHeader(g_hWaveOut, &g_audHdr[idx], sizeof(WAVEHDR));
        }
        g_audHdr[idx].lpData = (LPSTR)g_audData[idx];
        g_audHdr[idx].dwBufferLength = total;
        g_audHdr[idx].dwFlags = 0;
        waveOutPrepareHeader(g_hWaveOut, &g_audHdr[idx], sizeof(WAVEHDR));
        InterlockedIncrement(&g_audQueued);
        waveOutWrite(g_hWaveOut, &g_audHdr[idx], sizeof(WAVEHDR));
        LeaveCriticalSection(&g_audCs);
        idx = (idx + 1) % AUD_BUFS;
    }
    return 0;
}

static double audio_clock_sec(void) {
    MMTIME mt;
    if (!g_audActive || !g_hWaveOut) return -1.0;
    ZeroMemory(&mt, sizeof(mt));
    mt.wType = TIME_BYTES;
    if (waveOutGetPosition(g_hWaveOut, &mt, sizeof(mt)) != MMSYSERR_NOERROR) return -1.0;
    return (double)mt.u.cb / (44100.0 * 4.0);
}

static void audio_stop_and_close(void) {
    int i;
    g_audStop = 1;
    if (g_audEvent) SetEvent(g_audEvent);
    if (g_hAudPipe != INVALID_HANDLE_VALUE) {
        CancelIoEx(g_hAudPipe, NULL);
        DisconnectNamedPipe(g_hAudPipe);
        CloseHandle(g_hAudPipe);
        g_hAudPipe = INVALID_HANDLE_VALUE;
    }
    if (g_hAudThread) {
        WaitForSingleObject(g_hAudThread, 1500);
        CloseHandle(g_hAudThread);
        g_hAudThread = NULL;
    }
    if (g_hWaveOut) {
        waveOutReset(g_hWaveOut);
        for (i = 0; i < AUD_BUFS; ++i) {
            if (g_audHdr[i].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(g_hWaveOut, &g_audHdr[i], sizeof(WAVEHDR));
            }
        }
        waveOutClose(g_hWaveOut);
        g_hWaveOut = NULL;
    }
    if (g_audEvent) {
        CloseHandle(g_audEvent);
        g_audEvent = NULL;
    }
    g_audActive = 0;
}

/* =========================================================================
 * Tool lookup & subprocess helpers
 * ========================================================================= */
static int find_tool(const char* name, char* outPath, size_t outCap) {
    char selfDir[MAX_PATH];
    char cand[MAX_PATH];
    char* slash;
    DWORD attr;
    GetModuleFileNameA(NULL, selfDir, MAX_PATH);
    slash = strrchr(selfDir, '\\');
    if (slash) *(slash + 1) = '\0';
    _snprintf(cand, MAX_PATH, "%s%s", selfDir, name);
    cand[MAX_PATH - 1] = '\0';
    attr = GetFileAttributesA(cand);
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        strncpy(outPath, cand, outCap - 1);
        outPath[outCap - 1] = '\0';
        return 1;
    }
    if (SearchPathA(NULL, name, NULL, (DWORD)outCap, outPath, NULL) > 0) {
        return 1;
    }
    return 0;
}

static int run_capture_all(const char* cmdLine, char* outBuf, size_t outCap, DWORD* outExitCode) {
    SECURITY_ATTRIBUTES sa;
    HANDLE hRd = NULL, hWr = NULL, hNul = INVALID_HANDLE_VALUE, hErr = INVALID_HANDLE_VALUE;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char cmdMut[10240];
    DWORD total = 0, got = 0, exitCode = 1;
    DWORD createFlags = (GetConsoleWindow() != NULL) ? 0 : CREATE_NO_WINDOW;

    if (outExitCode) *outExitCode = 1;
    strncpy(cmdMut, cmdLine, sizeof(cmdMut) - 1);
    cmdMut[sizeof(cmdMut) - 1] = '\0';

    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;
    if (!CreatePipe(&hRd, &hWr, &sa, 0)) return 0;
    SetHandleInformation(hRd, HANDLE_FLAG_INHERIT, 0);

    hNul = CreateFileA("NUL", GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    hErr = GetStdHandle(STD_ERROR_HANDLE);
    if (hErr == NULL || hErr == INVALID_HANDLE_VALUE) {
        hErr = hNul;
    }

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    if (createFlags != 0) {
        si.dwFlags |= STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
    }
    si.hStdOutput = hWr;
    si.hStdError  = hErr;
    si.hStdInput  = hNul;

    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessA(NULL, cmdMut, NULL, NULL, TRUE, createFlags, NULL, NULL, &si, &pi)) {
        CloseHandle(hRd);
        CloseHandle(hWr);
        if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);
        return 0;
    }
    CloseHandle(hWr);
    if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);

    while (total + 1 < outCap && ReadFile(hRd, outBuf + total, (DWORD)(outCap - 1 - total), &got, NULL) && got > 0) {
        total += got;
    }
    outBuf[total] = '\0';
    CloseHandle(hRd);
    WaitForSingleObject(pi.hProcess, 90000);
    if (GetExitCodeProcess(pi.hProcess, &exitCode) && outExitCode) {
        *outExitCode = exitCode;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (total > 0);
}

static int run_capture_line(const char* cmdLine, char* outBuf, size_t outCap) {
    char* nl;
    if (!run_capture_all(cmdLine, outBuf, outCap, NULL)) return 0;
    nl = strpbrk(outBuf, "\r\n");
    if (nl) *nl = '\0';
    return (outBuf[0] != '\0');
}

static int read_exact_handle(HANDLE h, unsigned char* dst, size_t n) {
    size_t got = 0;
    while (got < n && g_running) {
        DWORD chunk = (n - got > 65536u) ? 65536u : (DWORD)(n - got);
        DWORD rd = 0;
        if (!ReadFile(h, dst + got, chunk, &rd, NULL) || rd == 0) return 0;
        got += rd;
    }
    return (got == n);
}

/* =========================================================================
 * Built-in 60 FPS animated I420 demo pattern
 * ========================================================================= */
static void fill_demo_frame(unsigned char* y, unsigned char* u, unsigned char* v, int w, int h, int frame) {
    static const unsigned char barY[8] = {235, 210, 170, 145, 106, 81, 41, 16};
    static const unsigned char barU[8] = {128,  16, 166,  54, 202, 90, 240, 128};
    static const unsigned char barV[8] = {128, 146,  16,  34, 222, 240, 110, 128};
    int r, c, bx, by, bw = 80, bh = 50;
    for (r = 0; r < h; ++r) {
        unsigned char* yr = y + (size_t)r * w;
        for (c = 0; c < w; ++c) {
            int bi = (c * 8) / w;
            int val = barY[bi];
            if (r > (h * 3) / 4) {
                val = ((c + frame * 4) * 255) / w;
            }
            yr[c] = (unsigned char)val;
        }
    }
    for (r = 0; r < h / 2; ++r) {
        unsigned char* ur = u + (size_t)r * (w / 2);
        unsigned char* vr = v + (size_t)r * (w / 2);
        for (c = 0; c < w / 2; ++c) {
            if (r > (h * 3) / 8) {
                ur[c] = 128; vr[c] = 128;
            } else {
                int bi = (c * 8) / (w / 2);
                ur[c] = barU[bi];
                vr[c] = barV[bi];
            }
        }
    }
    /* Smooth moving white highlight box */
    bx = (frame * 5) % (w - bw);
    by = (h / 2) + (int)(sinf((float)frame * 0.08f) * (float)(h / 5)) - bh / 2;
    if (by < 0) by = 0;
    if (by + bh > h) by = h - bh;
    for (r = by; r < by + bh; ++r) {
        memset(y + (size_t)r * w + bx, 235, (size_t)bw);
    }
    for (r = by / 2; r < (by + bh) / 2; ++r) {
        memset(u + (size_t)r * (w / 2) + bx / 2, 128, (size_t)(bw / 2));
        memset(v + (size_t)r * (w / 2) + bx / 2, 220, (size_t)(bw / 2));
    }
}

static void run_demo(void) {
    size_t frameBytes = (size_t)640 * 360 * 3 / 2;
    unsigned char* frameBuf = (unsigned char*)malloc(frameBytes);
    unsigned char* stageBuf = NULL;
    LARGE_INTEGER freq, t0, tNow, fpsT0;
    int frame = 0, fpsCount = 0;
    char title[128];

    if (!frameBuf || !alloc_video_bos(640, 360)) {
        free(frameBuf);
        return;
    }
    stageBuf = (unsigned char*)calloc(1, g_boBytes);
    g_hwnd = create_player_window(640, 360, "i855play — Hardware YUV Overlay Demo");
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    fpsT0 = t0;

    while (g_running) {
        pump_messages();
        if (!g_running) break;
        if (!g_paused) {
            fill_demo_frame(frameBuf, frameBuf + 640 * 360, frameBuf + 640 * 360 + 320 * 180, 640, 360, frame);
            present_i420(frameBuf, frameBuf + 640 * 360, frameBuf + 640 * 360 + 320 * 180, stageBuf);
            frame++;
            fpsCount++;
        } else if (g_winInvalid) {
            g_winInvalid = 0;
            present_i420(frameBuf, frameBuf + 640 * 360, frameBuf + 640 * 360 + 320 * 180, stageBuf);
        }
        QueryPerformanceCounter(&tNow);
        if ((double)(tNow.QuadPart - fpsT0.QuadPart) / (double)freq.QuadPart >= 0.5) {
            double fps = (double)fpsCount / ((double)(tNow.QuadPart - fpsT0.QuadPart) / (double)freq.QuadPart);
            _snprintf(title, sizeof(title), "i855play — 855GM HW YUV Demo (640x360, %.1f FPS) [F=Full Space=Pause Esc=Quit]", fps);
            SetWindowTextA(g_hwnd, title);
            fpsCount = 0;
            fpsT0 = tNow;
        }
        /* Pace to ~60 FPS */
        {
            double target = (double)frame / 60.0;
            double elapsed = (double)(tNow.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
            if (!g_paused && elapsed < target) {
                DWORD ms = (DWORD)((target - elapsed) * 1000.0);
                if (ms > 0) Sleep(ms);
            } else {
                Sleep(1);
            }
        }
    }
    free(stageBuf);
    free(frameBuf);
}

static uint64_t run_raw_handle(HANDLE hIn, int w, int h, double fps, const char* label) {
    size_t ySize, uvSize, frameBytes;
    unsigned char* frameBuf;
    unsigned char* stageBuf;
    LARGE_INTEGER freq, tStart, tNow, fpsT0;
    uint64_t frameIdx = 0;
    int fpsCount = 0;
    char title[192];

    if (!alloc_video_bos(w, h)) return 0;
    ySize = (size_t)g_vidW * g_vidH;
    uvSize = (size_t)(g_vidW / 2) * (g_vidH / 2);
    frameBytes = ySize + uvSize * 2;
    frameBuf = (unsigned char*)malloc(frameBytes);
    stageBuf = (unsigned char*)calloc(1, g_boBytes);
    if (!frameBuf || !stageBuf) {
        free(frameBuf); free(stageBuf);
        return 0;
    }

    _snprintf(title, sizeof(title), "i855play — %s (%dx%d)", label, g_vidW, g_vidH);
    g_hwnd = create_player_window(g_vidW, g_vidH, title);
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&tStart);
    fpsT0 = tStart;

    while (g_running) {
        pump_messages();
        if (!g_running) break;
        if (g_paused) {
            if (g_winInvalid) {
                g_winInvalid = 0;
                present_i420(frameBuf, frameBuf + ySize, frameBuf + ySize + uvSize, stageBuf);
            }
            Sleep(15);
            continue;
        }
        if (!read_exact_handle(hIn, frameBuf, frameBytes)) break;

        {
            double audSec = audio_clock_sec();
            double vidSec = (double)frameIdx / (fps > 1.0 ? fps : 30.0);
            double clockSec;
            QueryPerformanceCounter(&tNow);
            clockSec = (audSec >= 0.0) ? audSec : ((double)(tNow.QuadPart - tStart.QuadPart) / (double)freq.QuadPart);

            if (vidSec + 0.100 < clockSec) {
                /* Drop late frame (>100ms behind) to maintain A/V sync */
                frameIdx++;
                continue;
            }
            if (vidSec > clockSec) {
                double waitMs = (vidSec - clockSec) * 1000.0;
                while (waitMs > 1.0 && g_running && !g_paused) {
                    DWORD sl = (waitMs > 15.0) ? 15 : (DWORD)waitMs;
                    Sleep(sl);
                    pump_messages();
                    audSec = audio_clock_sec();
                    QueryPerformanceCounter(&tNow);
                    clockSec = (audSec >= 0.0) ? audSec : ((double)(tNow.QuadPart - tStart.QuadPart) / (double)freq.QuadPart);
                    waitMs = (vidSec - clockSec) * 1000.0;
                }
            }
        }

        if (!present_i420(frameBuf, frameBuf + ySize, frameBuf + ySize + uvSize, stageBuf)) break;
        frameIdx++;
        fpsCount++;

        QueryPerformanceCounter(&tNow);
        if ((double)(tNow.QuadPart - fpsT0.QuadPart) / (double)freq.QuadPart >= 1.0) {
            double rf = (double)fpsCount / ((double)(tNow.QuadPart - fpsT0.QuadPart) / (double)freq.QuadPart);
            _snprintf(title, sizeof(title), "i855play — %s (%dx%d, %.1f FPS) [F=Full Space=Pause Esc=Quit]",
                      label, g_vidW, g_vidH, rf);
            SetWindowTextA(g_hwnd, title);
            fpsCount = 0;
            fpsT0 = tNow;
        }
    }

    free(stageBuf);
    free(frameBuf);
    return frameIdx;
}

static int run_media(const char* input, int targetH) {
    char ffmpegPath[MAX_PATH] = {0};
    char ffprobePath[MAX_PATH] = {0};
    char ytdlpPath[MAX_PATH] = {0};
    char cleanInput[4096];
    char resolvedUrl[4096];
    char resolvedAudUrl[4096] = {0};
    char pipeName[128];
    char cmdLine[10240];
    int isUrl;
    int isYt;
    int w = (targetH >= 480) ? 832 : 640;
    int h = (targetH >= 480) ? 480 : 360;
    int probedW = 0, probedH = 0;
    double fps = 30.0;

    {
        const char* s = input;
        size_t len;
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n' || *s == '"') s++;
        strncpy(cleanInput, s, sizeof(cleanInput) - 1);
        cleanInput[sizeof(cleanInput) - 1] = '\0';
        len = strlen(cleanInput);
        while (len > 0 && (cleanInput[len - 1] == ' ' || cleanInput[len - 1] == '\t' ||
                           cleanInput[len - 1] == '\r' || cleanInput[len - 1] == '\n' ||
                           cleanInput[len - 1] == '"')) {
            cleanInput[--len] = '\0';
        }
    }
    if (cleanInput[0] == '\0') {
        fprintf(stderr, "i855play: empty input path or URL.\n");
        return 1;
    }

    isUrl = (strncmp(cleanInput, "http://", 7) == 0 || strncmp(cleanInput, "https://", 8) == 0);
    isYt  = isUrl && (strstr(cleanInput, "youtube.com") || strstr(cleanInput, "youtu.be"));

    if (!find_tool("ffmpeg.exe", ffmpegPath, sizeof(ffmpegPath))) {
        fprintf(stderr, "i855play: ffmpeg.exe not found.\n"
                        "Place 32-bit ffmpeg.exe (and optional yt-dlp.exe) in the same folder as i855play.exe\n"
                        "or on PATH, then re-run: i855play.exe \"%s\"\n", cleanInput);
        return 1;
    }

    strncpy(resolvedUrl, cleanInput, sizeof(resolvedUrl) - 1);
    resolvedUrl[sizeof(resolvedUrl) - 1] = '\0';

    if (isYt) {
        char rawOut[8192];
        char* p;
        char* lineEnd;
        DWORD ytExit = 1;
        const char* fmt = (targetH >= 480)
            ? "231+bestaudio[protocol^=m3u8][format_note*=original]/231+bestaudio[protocol^=m3u8]/135+140/230+bestaudio[protocol^=m3u8][format_note*=original]/230+bestaudio[protocol^=m3u8]/134+140/bestvideo[vcodec^=avc1][height<=480][protocol^=m3u8]+bestaudio[protocol^=m3u8]/bestvideo[vcodec^=avc1][height<=480]+bestaudio/bestvideo[height<=480]+bestaudio/best[height<=480]/best"
            : "230+bestaudio[protocol^=m3u8][format_note*=original]/230+bestaudio[protocol^=m3u8]/134+140/229+bestaudio[protocol^=m3u8]/bestvideo[vcodec^=avc1][height<=360][protocol^=m3u8]+bestaudio[protocol^=m3u8]/bestvideo[vcodec^=avc1][height<=360]+bestaudio/bestvideo[height<=360]+bestaudio/best[height<=360]/best";
        if (!find_tool("yt-dlp.exe", ytdlpPath, sizeof(ytdlpPath))) {
            fprintf(stderr, "i855play: yt-dlp.exe not found next to i855play.exe or on PATH.\n");
            return 1;
        }
        _snprintf(cmdLine, sizeof(cmdLine),
                  "\"%s\" --no-playlist --no-warnings -f \"%s\" -g \"%s\"",
                  ytdlpPath, fmt, cleanInput);
        printf("i855play: resolving YouTube stream via yt-dlp (15-25s)...\n");
        fflush(stdout);
        if (!run_capture_all(cmdLine, rawOut, sizeof(rawOut), &ytExit)) {
            fprintf(stderr, "i855play: yt-dlp failed to resolve YouTube stream (exit=%lu).\n"
                            "Tip: if passing a URL with '&' on the command line, wrap it in quotes.\n",
                    (unsigned long)ytExit);
            return 1;
        }
        /* Extract first http(s) URL as video, second (if present) as audio */
        resolvedUrl[0] = '\0';
        p = rawOut;
        while (*p) {
            while (*p == '\r' || *p == '\n' || *p == ' ') p++;
            if (!*p) break;
            lineEnd = strpbrk(p, "\r\n");
            if (lineEnd) *lineEnd = '\0';
            if (strncmp(p, "http://", 7) == 0 || strncmp(p, "https://", 8) == 0) {
                if (resolvedUrl[0] == '\0') {
                    strncpy(resolvedUrl, p, sizeof(resolvedUrl) - 1);
                    resolvedUrl[sizeof(resolvedUrl) - 1] = '\0';
                } else if (resolvedAudUrl[0] == '\0') {
                    strncpy(resolvedAudUrl, p, sizeof(resolvedAudUrl) - 1);
                    resolvedAudUrl[sizeof(resolvedAudUrl) - 1] = '\0';
                    break;
                }
            }
            if (!lineEnd) break;
            p = lineEnd + 1;
        }
        if (resolvedUrl[0] == '\0') {
            fprintf(stderr, "i855play: no stream URLs returned by yt-dlp.\n");
            return 1;
        }
        w = (targetH >= 480) ? 854 : 640;
        h = (targetH >= 480) ? 480 : 360;
        fps = 30.0;
    }

    if (find_tool("ffprobe.exe", ffprobePath, sizeof(ffprobePath))) {
        char probeOut[256];
        _snprintf(cmdLine, sizeof(cmdLine),
                  "\"%s\" -v error -select_streams v:0 -show_entries stream=width,height,r_frame_rate -of csv=p=0:s=x \"%s\"",
                  ffprobePath, resolvedUrl);
        if (run_capture_line(cmdLine, probeOut, sizeof(probeOut))) {
            int pw = 0, ph = 0, num = 0, den = 0;
            if (sscanf(probeOut, "%dx%dx%d/%d", &pw, &ph, &num, &den) >= 3 && pw >= 20 && ph >= 12) {
                probedW = pw;
                probedH = ph;
                if (ph > targetH) {
                    h = targetH & ~1;
                    w = (int)(((long long)pw * h) / ph) & ~1;
                } else {
                    w = pw & ~1;
                    h = ph & ~1;
                }
                if (w > 1024) { h = (int)(((long long)h * 1024) / w) & ~1; w = 1024; }
                if (den > 0 && num > 0) {
                    double pfps = (double)num / (double)den;
                    if (pfps >= 5.0 && pfps <= 120.0) fps = pfps;
                }
            }
        }
    }

    /* Set up named pipe for audio + stdout anonymous pipe for video */
    _snprintf(pipeName, sizeof(pipeName), "\\\\.\\pipe\\i855play_aud_%lu", (unsigned long)GetCurrentProcessId());
    g_hAudPipe = CreateNamedPipeA(pipeName, PIPE_ACCESS_INBOUND,
                                  PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                  1, 0, AUD_BUF_SIZE * 4, 5000, NULL);
    g_audEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    InitializeCriticalSection(&g_audCs);
    g_audStop = 0;
    if (g_hAudPipe != INVALID_HANDLE_VALUE) {
        g_hAudThread = CreateThread(NULL, 0, audio_thread_proc, NULL, 0, NULL);
    }

    {
        SECURITY_ATTRIBUTES sa;
        HANDLE hVidRd = NULL, hVidWr = NULL;
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;

        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        sa.lpSecurityDescriptor = NULL;
        if (!CreatePipe(&hVidRd, &hVidWr, &sa, 0)) {
            audio_stop_and_close();
            DeleteCriticalSection(&g_audCs);
            return 1;
        }
        SetHandleInformation(hVidRd, HANDLE_FLAG_INHERIT, 0);

        {
            char scaleArg[48] = "";
            const char* reconnArg = (isUrl && !isYt) ? "-reconnect 1 -reconnect_streamed 1 -reconnect_delay_max 5 " : "";
            const char* httpArg   = isYt ? "-http_persistent 0 " : "";
            if (probedW > 0 && (probedW != w || probedH != h)) {
                _snprintf(scaleArg, sizeof(scaleArg), "-s %dx%d ", w, h);
            } else if (probedW == 0 && isYt) {
                _snprintf(scaleArg, sizeof(scaleArg), "-s %dx%d ", w, h);
            }
            if (resolvedAudUrl[0] != '\0') {
                _snprintf(cmdLine, sizeof(cmdLine),
                          "\"%s\" -y -hide_banner -loglevel error -threads 1 %s-i \"%s\" %s-i \"%s\" "
                          "-map 0:v:0 -f rawvideo -pix_fmt yuv420p %s- "
                          "-map 1:a:0 -f s16le -ac 2 -ar 44100 \"%s\"",
                          ffmpegPath, httpArg, resolvedUrl, httpArg, resolvedAudUrl, scaleArg, pipeName);
            } else {
                _snprintf(cmdLine, sizeof(cmdLine),
                          "\"%s\" -y -hide_banner -loglevel error -threads 1 %s%s-i \"%s\" "
                          "-map 0:v:0 -f rawvideo -pix_fmt yuv420p %s- "
                          "-map 0:a:0? -f s16le -ac 2 -ar 44100 \"%s\"",
                          ffmpegPath, reconnArg, httpArg, resolvedUrl, scaleArg, pipeName);
            }
            printf("i855play: starting %dx%d @ %.1f fps%s...\n", w, h, fps,
                   resolvedAudUrl[0] ? " (with audio)" : "");
            fflush(stdout);
        }

        {
            HANDLE hNul = CreateFileA("NUL", GENERIC_READ | GENERIC_WRITE,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
            DWORD createFlags = (GetConsoleWindow() != NULL) ? 0 : CREATE_NO_WINDOW;
            if (hErr == NULL || hErr == INVALID_HANDLE_VALUE) {
                hErr = hNul;
            }

            ZeroMemory(&si, sizeof(si));
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES;
            if (createFlags != 0) {
                si.dwFlags |= STARTF_USESHOWWINDOW;
                si.wShowWindow = SW_HIDE;
            }
            si.hStdOutput = hVidWr;
            si.hStdError  = hErr;
            si.hStdInput  = hNul;

            ZeroMemory(&pi, sizeof(pi));
            if (!CreateProcessA(NULL, cmdLine, NULL, NULL, TRUE, createFlags, NULL, NULL, &si, &pi)) {
                fprintf(stderr, "i855play: failed to launch ffmpeg.exe\n");
                if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);
                CloseHandle(hVidRd);
                CloseHandle(hVidWr);
                audio_stop_and_close();
                DeleteCriticalSection(&g_audCs);
                return 1;
            }
            if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);
            CloseHandle(hVidWr);
        }

        if (run_raw_handle(hVidRd, w, h, fps, isYt ? "YouTube HW YUV" : "Video HW YUV") == 0) {
            fprintf(stderr, "i855play: no video frames received from ffmpeg.\n");
        }

        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 1000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        CloseHandle(hVidRd);
    }

    audio_stop_and_close();
    DeleteCriticalSection(&g_audCs);
    return 0;
}

int main(int argc, char** argv) {
    int targetH = 360;
    const char* mediaInput = NULL;
    int i;

    if (argc < 2) {
        printf("i855play — Intel 855GM Pipe B Hardware YUV Overlay Player\n"
               "Usage:\n"
               "  i855play.exe --demo\n"
               "  i855play.exe --raw <W> <H> <FPS>\n"
               "  i855play.exe [--res 360|480] <file_or_youtube_url>\n");
        return 1;
    }

    if (strcmp(argv[1], "--demo") == 0) {
        if (!hw_init()) { hw_shutdown(); return 1; }
        run_demo();
        hw_shutdown();
        return 0;
    }
    if (strcmp(argv[1], "--raw") == 0 && argc > 4) {
        int w = atoi(argv[2]);
        int h = atoi(argv[3]);
        double fps = atof(argv[4]);
        if (!hw_init()) { hw_shutdown(); return 1; }
        _setmode(_fileno(stdin), _O_BINARY);
        run_raw_handle(GetStdHandle(STD_INPUT_HANDLE), w, h, (fps > 1.0) ? fps : 30.0, "RAW I420");
        hw_shutdown();
        return 0;
    }

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--res") == 0 && i + 1 < argc) {
            targetH = atoi(argv[++i]);
            if (targetH != 360 && targetH != 480) targetH = 360;
        } else if (strcmp(argv[i], "--res") == 0) {
            fprintf(stderr, "i855play: --res requires 360 or 480.\n");
            return 1;
        } else if (!mediaInput) {
            mediaInput = argv[i];
        }
    }

    if (!mediaInput) {
        printf("i855play — Intel 855GM Pipe B Hardware YUV Overlay Player\n"
               "Usage:\n"
               "  i855play.exe --demo\n"
               "  i855play.exe --raw <W> <H> <FPS>\n"
               "  i855play.exe [--res 360|480] <file_or_youtube_url>\n");
        return 1;
    }

    if (!hw_init()) {
        hw_shutdown();
        return 1;
    }

    run_media(mediaInput, targetH);

    hw_shutdown();
    return 0;
}
