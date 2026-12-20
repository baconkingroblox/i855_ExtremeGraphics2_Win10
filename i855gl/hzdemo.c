/*
 * hzdemo.c — Hardware-VSync Refresh Rate & Frame-Skipping Demo for Intel 855GM (i855kmdod v1.3.0.7+)
 *
 * Usage:
 *   hzdemo.exe          Launch interactive 3-lane UFO + frame-skipping test
 *   hzdemo.exe --list   Print active mode and available 1024x768x32 refresh rates
 *
 * Controls:
 *   1 / 2 / 3       : Switch live to 60 Hz / 85 Hz / 100 Hz (1024x768x32)
 *   F / Double-click: Toggle borderless fullscreen
 *   Space           : Pause / Resume
 *   + / - (Up/Down) : Adjust scroll speed (240..1680 px/s)
 *   Esc / Q         : Quit
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    UINT          VidPnSourceId;
} KMT_WAIT_VBLANK;

typedef LONG (APIENTRY *PFN_D3DKMTOpenAdapterFromHdc)(KMT_OPEN_ADAPTER_HDC*);
typedef LONG (APIENTRY *PFN_D3DKMTCloseAdapter)(const KMT_CLOSE_ADAPTER*);
typedef LONG (APIENTRY *PFN_D3DKMTWaitForVerticalBlankEvent)(const KMT_WAIT_VBLANK*);

/* Global state */
static PFN_D3DKMTOpenAdapterFromHdc         g_pfnOpen   = NULL;
static PFN_D3DKMTCloseAdapter               g_pfnClose  = NULL;
static PFN_D3DKMTWaitForVerticalBlankEvent  g_pfnWaitVb = NULL;
static D3DKMT_HANDLE                        g_hAdapter  = 0;
static UINT                                 g_vidPnSrc  = 0;

static HWND     g_hwnd       = NULL;
static int      g_running    = 1;
static int      g_paused     = 0;
static int      g_fullscreen = 0;
static RECT     g_savedRect  = {0};
static DWORD    g_savedStyle = 0;
static int      g_speed      = 720;
static int      g_curModeHz  = 60;
static int      g_pendingHz  = 0;
static char     g_statusMsg[128] = "";
static DWORD    g_statusUntil = 0;

/* Backbuffer DIB */
static HDC      g_memDc  = NULL;
static HBITMAP  g_dib    = NULL;
static HBITMAP  g_oldBmp = NULL;
static uint32_t* g_pixels = NULL;
static int      g_bufW   = 0;
static int      g_bufH   = 0;
static HFONT    g_fontBig = NULL;
static HFONT    g_fontSm  = NULL;

static void vsync_close(void) {
    if (g_hAdapter && g_pfnClose) {
        KMT_CLOSE_ADAPTER ca;
        ca.hAdapter = g_hAdapter;
        g_pfnClose(&ca);
        g_hAdapter = 0;
    }
}

static void vsync_open(void) {
    HMODULE gdi;
    KMT_OPEN_ADAPTER_HDC oa;
    vsync_close();
    gdi = GetModuleHandleA("gdi32.dll");
    if (!gdi) return;
    if (!g_pfnOpen)   g_pfnOpen   = (PFN_D3DKMTOpenAdapterFromHdc)GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc");
    if (!g_pfnClose)  g_pfnClose  = (PFN_D3DKMTCloseAdapter)GetProcAddress(gdi, "D3DKMTCloseAdapter");
    if (!g_pfnWaitVb) g_pfnWaitVb = (PFN_D3DKMTWaitForVerticalBlankEvent)GetProcAddress(gdi, "D3DKMTWaitForVerticalBlankEvent");
    if (!g_pfnOpen || !g_pfnClose || !g_pfnWaitVb) return;

    ZeroMemory(&oa, sizeof(oa));
    oa.hDc = CreateDCA("DISPLAY", "\\\\.\\DISPLAY1", NULL, NULL);
    if (!oa.hDc) oa.hDc = GetDC(NULL);
    if (g_pfnOpen(&oa) == 0 && oa.hAdapter != 0) {
        g_hAdapter = oa.hAdapter;
        g_vidPnSrc = oa.VidPnSourceId;
    }
    if (oa.hDc) DeleteDC(oa.hDc);
}

static int vsync_wait(void) {
    if (g_hAdapter && g_pfnWaitVb) {
        KMT_WAIT_VBLANK vb;
        vb.hAdapter      = g_hAdapter;
        vb.hDevice       = 0;
        vb.VidPnSourceId = g_vidPnSrc;
        if (g_pfnWaitVb(&vb) == 0) return 1;
    }
    Sleep(1);
    return 0;
}

static int get_current_hz(void) {
    DEVMODEA dm;
    ZeroMemory(&dm, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 0) {
        return (int)dm.dmDisplayFrequency;
    }
    if (EnumDisplaySettingsA("\\\\.\\DISPLAY1", ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 0) {
        return (int)dm.dmDisplayFrequency;
    }
    return 60;
}

static int list_modes_cli(void) {
    DEVMODEA dm;
    const char* dev = NULL;
    int hzList[32];
    int nHz = 0, i, j, found;

    ZeroMemory(&dm, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm)) {
        dev = "\\\\.\\DISPLAY1";
        ZeroMemory(&dm, sizeof(dm));
        dm.dmSize = sizeof(dm);
        if (!EnumDisplaySettingsA(dev, ENUM_CURRENT_SETTINGS, &dm)) {
            printf("EnumDisplaySettingsA failed.\n");
            return 1;
        }
    }
    printf("ACTIVE: %lux%lux%lu @ %lu Hz\n",
           (unsigned long)dm.dmPelsWidth,
           (unsigned long)dm.dmPelsHeight,
           (unsigned long)dm.dmBitsPerPel,
           (unsigned long)dm.dmDisplayFrequency);

    for (i = 0; ; ++i) {
        ZeroMemory(&dm, sizeof(dm));
        dm.dmSize = sizeof(dm);
        if (!EnumDisplaySettingsA(dev, (DWORD)i, &dm)) break;
        if (dm.dmPelsWidth == 1024 && dm.dmPelsHeight == 768 && dm.dmBitsPerPel == 32) {
            int hz = (int)dm.dmDisplayFrequency;
            found = 0;
            for (j = 0; j < nHz; ++j) {
                if (hzList[j] == hz) { found = 1; break; }
            }
            if (!found && nHz < 32) hzList[nHz++] = hz;
        }
    }
    /* Sort ascending */
    for (i = 0; i < nHz; ++i) {
        for (j = i + 1; j < nHz; ++j) {
            if (hzList[j] < hzList[i]) {
                int t = hzList[i]; hzList[i] = hzList[j]; hzList[j] = t;
            }
        }
    }
    printf("1024x768x32_HZ:");
    for (i = 0; i < nHz; ++i) {
        printf(" %d", hzList[i]);
    }
    printf("\n");
    return 0;
}

static void switch_refresh_rate(int targetHz) {
    DEVMODEA dm;
    LONG rc;
    ZeroMemory(&dm, sizeof(dm));
    dm.dmSize             = sizeof(dm);
    dm.dmPelsWidth        = 1024;
    dm.dmPelsHeight       = 768;
    dm.dmBitsPerPel       = 32;
    dm.dmDisplayFrequency = (DWORD)targetHz;
    dm.dmFields           = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;

    rc = ChangeDisplaySettingsA(&dm, 0);
    if (rc == DISP_CHANGE_SUCCESSFUL) {
        g_curModeHz = get_current_hz();
        vsync_open();
        _snprintf(g_statusMsg, sizeof(g_statusMsg), "Switched to 1024x768 @ %d Hz", g_curModeHz);
    } else {
        _snprintf(g_statusMsg, sizeof(g_statusMsg), "Switch to %d Hz failed (rc=%ld)", targetHz, rc);
    }
    g_statusMsg[sizeof(g_statusMsg) - 1] = '\0';
    g_statusUntil = GetTickCount() + 2500;
}

static void ensure_dib(HDC hdc, int w, int h) {
    BITMAPINFO bi;
    void* bits = NULL;
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (g_memDc && g_dib && g_bufW == w && g_bufH == h) return;

    if (!g_memDc) {
        g_memDc = CreateCompatibleDC(hdc);
    }
    if (g_dib) {
        if (g_oldBmp) SelectObject(g_memDc, g_oldBmp);
        DeleteObject(g_dib);
        g_dib = NULL;
        g_oldBmp = NULL;
        g_pixels = NULL;
    }

    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h; /* top-down */
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    g_dib = CreateDIBSection(g_memDc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (g_dib && bits) {
        g_oldBmp = (HBITMAP)SelectObject(g_memDc, g_dib);
        g_pixels = (uint32_t*)bits;
        g_bufW   = w;
        g_bufH   = h;
    }
}

static void fill_rect_px(int x0, int y0, int w, int h, uint32_t col) {
    int x1 = x0 + w, y1 = y0 + h, y, x;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_bufW) x1 = g_bufW;
    if (y1 > g_bufH) y1 = g_bufH;
    for (y = y0; y < y1; ++y) {
        uint32_t* row = g_pixels + (size_t)y * g_bufW;
        for (x = x0; x < x1; ++x) row[x] = col;
    }
}

static void draw_ufo(int cx, int cy, uint32_t bodyCol, uint32_t domeCol, uint32_t barCol, int laneTop, int laneH) {
    /* Sharp vertical reference bar makes persistence blur immediately obvious */
    fill_rect_px(cx - 1, laneTop + 4, 2, laneH - 8, barCol);

    /* Saucer body */
    fill_rect_px(cx - 16, cy - 10, 32, 6, domeCol);
    fill_rect_px(cx - 12, cy - 14, 24, 4, domeCol);
    fill_rect_px(cx - 28, cy - 4,  56, 8, bodyCol);
    fill_rect_px(cx - 22, cy + 4,  44, 5, bodyCol);
    /* Bright cockpit windows */
    fill_rect_px(cx - 14, cy - 2,  5, 4, 0x00FFFFFF);
    fill_rect_px(cx - 2,  cy - 2,  5, 4, 0x00FFFFFF);
    fill_rect_px(cx + 10, cy - 2,  5, 4, 0x00FFFFFF);
    /* Crisp bottom light dots */
    fill_rect_px(cx - 18, cy + 5,  4, 2, 0x00FFEE66);
    fill_rect_px(cx + 14, cy + 5,  4, 2, 0x00FFEE66);
}

static void toggle_fullscreen(void) {
    if (!g_hwnd) return;
    if (!g_fullscreen) {
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        g_savedStyle = (DWORD)GetWindowLongA(g_hwnd, GWL_STYLE);
        GetWindowRect(g_hwnd, &g_savedRect);
        SetWindowLongA(g_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_hwnd, HWND_TOP, 0, 0, sw, sh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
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
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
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
        } else if (wp == '1') {
            g_pendingHz = 60;
        } else if (wp == '2') {
            g_pendingHz = 85;
        } else if (wp == '3') {
            g_pendingHz = 100;
        } else if (wp == VK_OEM_PLUS || wp == VK_ADD || wp == VK_UP) {
            g_speed += 120;
            if (g_speed > 1680) g_speed = 1680;
        } else if (wp == VK_OEM_MINUS || wp == VK_SUBTRACT || wp == VK_DOWN) {
            g_speed -= 120;
            if (g_speed < 240) g_speed = 240;
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
    case WM_DESTROY:
        g_running = 0;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int showCmd) {
    WNDCLASSA wc;
    RECT wr, cr;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    LARGE_INTEGER freq, qPrev, qNow, qHud;
    int winW = 860, winH = 480;
    int sx, sy;
    double posFull = 0.0, posHalf = 0.0, pos30 = 0.0, acc30 = 0.0;
    double measHz = 60.0, measMs = 16.67;
    int frameCount = 0, hudFrames = 0;
    char line1[200], line2[200], lbl[64];

    (void)hPrev; (void)showCmd;

    if (cmdLine && strstr(cmdLine, "--list")) {
        /* If launched as GUI subsystem from console/redirection, write via stdout */
        return list_modes_cli();
    }

    ZeroMemory(&wc, sizeof(wc));
    wc.style         = CS_DBLCLKS;
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "I855HzDemoWnd";
    RegisterClassA(&wc);

    wr.left = 0; wr.top = 0; wr.right = winW; wr.bottom = winH;
    AdjustWindowRect(&wr, style, FALSE);
    sx = (GetSystemMetrics(SM_CXSCREEN) - (wr.right - wr.left)) / 2;
    sy = (GetSystemMetrics(SM_CYSCREEN) - (wr.bottom - wr.top)) / 2;
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;

    g_hwnd = CreateWindowA("I855HzDemoWnd",
                           "i855 Refresh Rate Demo [1=60Hz  2=85Hz  3=100Hz  F=Full  Esc=Quit]",
                           style, sx, sy, wr.right - wr.left, wr.bottom - wr.top,
                           NULL, NULL, hInst, NULL);
    if (!g_hwnd) return 1;

    g_fontBig = CreateFontA(16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fontSm  = CreateFontA(14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Consolas");

    g_curModeHz = get_current_hz();
    vsync_open();

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&qPrev);
    qHud = qPrev;

    while (g_running) {
        MSG msg;
        HDC hdc;
        double dt;
        int cw, ch, hdrH, skipH, availH, laneH, labelW, trackX, trackW, i;

        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) break;

        if (g_pendingHz != 0) {
            int req = g_pendingHz;
            g_pendingHz = 0;
            switch_refresh_rate(req);
            QueryPerformanceCounter(&qPrev);
            qHud = qPrev;
            hudFrames = 0;
        }

        /* Lock each rendered frame cleanly to real hardware Pipe B VBlank */
        vsync_wait();

        QueryPerformanceCounter(&qNow);
        dt = (double)(qNow.QuadPart - qPrev.QuadPart) / (double)freq.QuadPart;
        qPrev = qNow;
        if (dt < 0.0 || dt > 0.25) dt = 1.0 / (double)(g_curModeHz > 0 ? g_curModeHz : 60);

        hudFrames++;
        {
            double el = (double)(qNow.QuadPart - qHud.QuadPart) / (double)freq.QuadPart;
            if (el >= 0.5) {
                measHz = (double)hudFrames / el;
                measMs = (measHz > 0.1) ? (1000.0 / measHz) : 0.0;
                hudFrames = 0;
                qHud = qNow;
            }
        }

        GetClientRect(g_hwnd, &cr);
        cw = cr.right - cr.left;
        ch = cr.bottom - cr.top;
        if (cw < 64 || ch < 64) {
            Sleep(10);
            continue;
        }

        hdc = GetDC(g_hwnd);
        if (!hdc) continue;
        ensure_dib(hdc, cw, ch);
        if (!g_pixels) { ReleaseDC(g_hwnd, hdc); continue; }

        hdrH   = 58;
        skipH  = (ch >= 420) ? 74 : 56;
        availH = ch - hdrH - skipH - 8;
        laneH  = availH / 3;
        if (laneH < 48) laneH = 48;
        labelW = 148;
        trackX = labelW;
        trackW = cw - labelW - 12;
        if (trackW < 100) trackW = 100;

        if (!g_paused) {
            double step = (double)g_speed * dt;
            posFull += step;
            while (posFull >= (double)trackW) posFull -= (double)trackW;

            if ((frameCount & 1) == 0) {
                posHalf = posFull;
            }
            acc30 += dt;
            if (acc30 >= (1.0 / 30.0)) {
                while (acc30 >= (1.0 / 30.0)) acc30 -= (1.0 / 30.0);
                pos30 = posFull;
            }
            frameCount++;
        }

        /* Background */
        fill_rect_px(0, 0, cw, ch, 0x00101622);
        /* Header panel */
        fill_rect_px(0, 0, cw, hdrH, 0x00172030);
        fill_rect_px(0, hdrH - 2, cw, 2, 0x002B3B55);

        /* 3 horizontal lanes + vertical grid markers */
        for (i = 0; i < 3; ++i) {
            int ly = hdrH + i * laneH;
            int gx;
            uint32_t laneBg = (i & 1) ? 0x00131C2B : 0x000E1520;
            fill_rect_px(0, ly, cw, laneH - 2, laneBg);
            fill_rect_px(0, ly + laneH - 2, cw, 2, 0x0026334A);
            for (gx = trackX; gx < cw - 12; gx += 64) {
                fill_rect_px(gx, ly + 2, 1, laneH - 6, 0x001D293D);
            }
            /* Left label rail */
            fill_rect_px(0, ly, labelW - 4, laneH - 2, 0x00151E2E);
            fill_rect_px(labelW - 4, ly, 2, laneH - 2, 0x002B3B55);
        }

        /* Draw UFOs in each lane */
        draw_ufo(trackX + (int)posFull, hdrH + laneH / 2,
                 0x0000D4FF, 0x00C8F6FF, 0x00FFFFFF, hdrH, laneH - 2);
        draw_ufo(trackX + (int)posHalf, hdrH + laneH + laneH / 2,
                 0x00FFB830, 0x00FFE8A8, 0x00FFE082, hdrH + laneH, laneH - 2);
        draw_ufo(trackX + (int)pos30,   hdrH + 2 * laneH + laneH / 2,
                 0x00FF5E6C, 0x00FFD0D6, 0x00FF9AA2, hdrH + 2 * laneH, laneH - 2);

        /* Frame-skipping checker strip (16 boxes, 1 lit bright green per VBlank) */
        {
            int sy0 = hdrH + 3 * laneH + 4;
            int boxAreaW = cw - labelW - 18;
            int boxW = boxAreaW / 16 - 4;
            int boxH = skipH - 24;
            int activeIdx = frameCount % 16;
            if (boxW < 8) boxW = 8;
            if (boxH < 18) boxH = 18;
            fill_rect_px(0, sy0, cw, ch - sy0, 0x000B0F17);
            for (i = 0; i < 16; ++i) {
                int bx = trackX + i * (boxW + 4);
                uint32_t col = (i == activeIdx) ? 0x0033FF66 : 0x001E2633;
                fill_rect_px(bx, sy0 + 10, boxW, boxH, col);
            }
        }

        /* Text overlays */
        SetBkMode(g_memDc, TRANSPARENT);
        if (g_fontBig) SelectObject(g_memDc, g_fontBig);
        SetTextColor(g_memDc, RGB(230, 245, 255));
        _snprintf(line1, sizeof(line1),
                  "i855 Refresh Rate Demo   |   Mode: 1024x768 @ %d Hz   |   Measured VSync: %.2f Hz (%.2f ms)   |   Speed: %d px/s",
                  g_curModeHz, measHz, measMs, g_speed);
        TextOutA(g_memDc, 14, 8, line1, (int)strlen(line1));

        if (g_fontSm) SelectObject(g_memDc, g_fontSm);
        if (g_statusMsg[0] && GetTickCount() < g_statusUntil) {
            SetTextColor(g_memDc, RGB(110, 255, 160));
            TextOutA(g_memDc, 14, 32, g_statusMsg, (int)strlen(g_statusMsg));
        } else {
            SetTextColor(g_memDc, RGB(150, 180, 210));
            _snprintf(line2, sizeof(line2),
                      "[1]=60Hz   [2]=85Hz   [3]=100Hz   [F]=Fullscreen   [Space]=Pause   [+/-]=Speed   [Esc]=Quit");
            TextOutA(g_memDc, 14, 32, line2, (int)strlen(line2));
        }

        /* Lane labels */
        SetTextColor(g_memDc, RGB(0, 225, 255));
        _snprintf(lbl, sizeof(lbl), "FULL (%.0f FPS)", measHz);
        TextOutA(g_memDc, 12, hdrH + laneH / 2 - 14, lbl, (int)strlen(lbl));
        SetTextColor(g_memDc, RGB(130, 165, 195));
        TextOutA(g_memDc, 12, hdrH + laneH / 2 + 4, "Every VBlank", 12);

        SetTextColor(g_memDc, RGB(255, 195, 70));
        _snprintf(lbl, sizeof(lbl), "HALF (%.0f FPS)", measHz * 0.5);
        TextOutA(g_memDc, 12, hdrH + laneH + laneH / 2 - 14, lbl, (int)strlen(lbl));
        SetTextColor(g_memDc, RGB(130, 165, 195));
        TextOutA(g_memDc, 12, hdrH + laneH + laneH / 2 + 4, "1/2 VBlank", 10);

        SetTextColor(g_memDc, RGB(255, 105, 120));
        TextOutA(g_memDc, 12, hdrH + 2 * laneH + laneH / 2 - 14, "30 FPS REF", 10);
        SetTextColor(g_memDc, RGB(130, 165, 195));
        TextOutA(g_memDc, 12, hdrH + 2 * laneH + laneH / 2 + 4, "30 Hz fixed", 11);

        SetTextColor(g_memDc, RGB(80, 255, 130));
        TextOutA(g_memDc, 12, hdrH + 3 * laneH + 18, "FRAME SKIP", 10);
        SetTextColor(g_memDc, RGB(130, 165, 195));
        TextOutA(g_memDc, 12, hdrH + 3 * laneH + 36, "1 box / VBlank", 14);

        BitBlt(hdc, 0, 0, cw, ch, g_memDc, 0, 0, SRCCOPY);
        ReleaseDC(g_hwnd, hdc);
    }

    vsync_close();
    if (g_dib) {
        if (g_oldBmp && g_memDc) SelectObject(g_memDc, g_oldBmp);
        DeleteObject(g_dib);
    }
    if (g_memDc) DeleteDC(g_memDc);
    if (g_fontBig) DeleteObject(g_fontBig);
    if (g_fontSm)  DeleteObject(g_fontSm);
    return 0;
}

int main(int argc, char** argv) {
    int i;
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--list") == 0) {
            return list_modes_cli();
        }
    }
    return WinMain(GetModuleHandleA(NULL), NULL, GetCommandLineA(), SW_SHOWNORMAL);
}
