/*
 * hzdemo3d.c — Hardware-Accelerated OpenGL 1.3 (i855gl) 3D Refresh Rate Demo
 *
 * Uses core OpenGL 1.3 + wglSwapIntervalEXT locked directly to i855kmdod v1.3.0.7's
 * Pipe B hardware VSync IRQ. Designed to hit locked 100.45 FPS on Intel 855GM.
 *
 * Modes:
 *   Default : Single 3D Showcase (scrolling ground grid, sweeping bar, spinning cube + octahedron + 4 orbiting cubes)
 *   [C]     : 3-Lane Simultaneous 3D Comparison (FULL Hz / 60 FPS / 30 FPS side by side!)
 *
 * Controls:
 *   1           : 30 FPS cap (on current refresh rate)
 *   2 / 3 / 4   : Switch live to 60 Hz / 85 Hz / 100 Hz (VSync ON)
 *   0           : Uncapped Max FPS (VSync OFF — raw 855GM benchmark)
 *   C           : Toggle Single 3D Showcase <-> 3-Lane (Full / 60 / 30) Compare
 *   F / DblClk  : Toggle borderless 1024x768 fullscreen
 *   + / - (Up/Dn): Adjust motion speed (0.5x .. 2.5x)
 *   Space       : Pause / Resume
 *   Esc / Q     : Quit
 *
 * CLI:
 *   hzdemo3d.exe --bench [output.txt]   Verify GL_RENDERER + measure VSync & uncapped FPS at 800x600
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef BOOL (APIENTRY *PFN_wglSwapIntervalEXT)(int interval);
static PFN_wglSwapIntervalEXT g_swapInterval = NULL;

static HWND  g_hwnd        = NULL;
static int   g_running     = 1;
static int   g_paused      = 0;
static int   g_fullscreen  = 0;
static int   g_compareMode = 0;
static int   g_winW        = 800;
static int   g_winH        = 600;
static RECT  g_savedRect   = {0};
static DWORD g_savedStyle  = 0;

static float g_speedMult   = 1.0f;
static int   g_capMode     = 0; /* 0=VSync, 30=30 FPS cap, -1=Uncapped */
static int   g_displayHz   = 60;
static int   g_pendingCmd  = 0; /* 1=30cap, 2=60Hz, 3=85Hz, 4=100Hz, 10=uncapped */

static int get_current_hz(void) {
    DEVMODEA dm;
    ZeroMemory(&dm, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 0) {
        return (int)dm.dmDisplayFrequency;
    }
    return 60;
}

static void apply_swap_interval(int v) {
    if (g_swapInterval) g_swapInterval(v);
}

static void switch_display_hz(int targetHz) {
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
        g_displayHz = get_current_hz();
    }
    g_capMode = 0;
    apply_swap_interval(1);
}

static void set_perspective(float fovYDeg, float aspect, float zNear, float zFar) {
    float top   = zNear * tanf(fovYDeg * 0.5f * 3.14159265f / 180.0f);
    float right = top * aspect;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-right, right, -top, top, zNear, zFar);
    glMatrixMode(GL_MODELVIEW);
}

static void draw_colored_cube(float s, float r, float g, float b) {
    glBegin(GL_QUADS);
    /* +Z front */
    glColor3f(r * 1.00f, g * 1.00f, b * 1.00f);
    glVertex3f(-s, -s,  s); glVertex3f( s, -s,  s); glVertex3f( s,  s,  s); glVertex3f(-s,  s,  s);
    /* -Z back */
    glColor3f(r * 0.65f, g * 0.65f, b * 0.65f);
    glVertex3f( s, -s, -s); glVertex3f(-s, -s, -s); glVertex3f(-s,  s, -s); glVertex3f( s,  s, -s);
    /* +X right */
    glColor3f(r * 0.85f, g * 0.85f, b * 0.85f);
    glVertex3f( s, -s,  s); glVertex3f( s, -s, -s); glVertex3f( s,  s, -s); glVertex3f( s,  s,  s);
    /* -X left */
    glColor3f(r * 0.55f, g * 0.55f, b * 0.55f);
    glVertex3f(-s, -s, -s); glVertex3f(-s, -s,  s); glVertex3f(-s,  s,  s); glVertex3f(-s,  s, -s);
    /* +Y top */
    glColor3f(r * 1.05f > 1.0f ? 1.0f : r * 1.05f,
              g * 1.05f > 1.0f ? 1.0f : g * 1.05f,
              b * 1.05f > 1.0f ? 1.0f : b * 1.05f);
    glVertex3f(-s,  s,  s); glVertex3f( s,  s,  s); glVertex3f( s,  s, -s); glVertex3f(-s,  s, -s);
    /* -Y bottom */
    glColor3f(r * 0.42f, g * 0.42f, b * 0.42f);
    glVertex3f(-s, -s, -s); glVertex3f( s, -s, -s); glVertex3f( s, -s,  s); glVertex3f(-s, -s,  s);
    glEnd();
}

static void draw_rainbow_cube(float s) {
    glBegin(GL_QUADS);
    /* +Z front (bright cyan) */
    glColor3f(0.15f, 0.90f, 1.00f);
    glVertex3f(-s, -s,  s); glVertex3f( s, -s,  s); glVertex3f( s,  s,  s); glVertex3f(-s,  s,  s);
    /* -Z back (magenta) */
    glColor3f(0.95f, 0.25f, 0.85f);
    glVertex3f( s, -s, -s); glVertex3f(-s, -s, -s); glVertex3f(-s,  s, -s); glVertex3f( s,  s, -s);
    /* +X right (amber) */
    glColor3f(1.00f, 0.78f, 0.15f);
    glVertex3f( s, -s,  s); glVertex3f( s, -s, -s); glVertex3f( s,  s, -s); glVertex3f( s,  s,  s);
    /* -X left (emerald) */
    glColor3f(0.20f, 0.95f, 0.45f);
    glVertex3f(-s, -s, -s); glVertex3f(-s, -s,  s); glVertex3f(-s,  s,  s); glVertex3f(-s,  s, -s);
    /* +Y top (crisp white) */
    glColor3f(0.95f, 0.98f, 1.00f);
    glVertex3f(-s,  s,  s); glVertex3f( s,  s,  s); glVertex3f( s,  s, -s); glVertex3f(-s,  s, -s);
    /* -Y bottom (coral) */
    glColor3f(1.00f, 0.35f, 0.35f);
    glVertex3f(-s, -s, -s); glVertex3f( s, -s, -s); glVertex3f( s, -s,  s); glVertex3f(-s, -s,  s);
    glEnd();
}

static void draw_octahedron(float s) {
    glBegin(GL_TRIANGLES);
    /* Top pyramid */
    glColor3f(1.00f, 0.95f, 0.45f); glVertex3f(0,  s, 0); glVertex3f(-s, 0,  s); glVertex3f( s, 0,  s);
    glColor3f(0.55f, 0.95f, 1.00f); glVertex3f(0,  s, 0); glVertex3f( s, 0,  s); glVertex3f( s, 0, -s);
    glColor3f(0.85f, 0.55f, 1.00f); glVertex3f(0,  s, 0); glVertex3f( s, 0, -s); glVertex3f(-s, 0, -s);
    glColor3f(0.45f, 1.00f, 0.65f); glVertex3f(0,  s, 0); glVertex3f(-s, 0, -s); glVertex3f(-s, 0,  s);
    /* Bottom pyramid */
    glColor3f(0.90f, 0.50f, 0.25f); glVertex3f(0, -s, 0); glVertex3f( s, 0,  s); glVertex3f(-s, 0,  s);
    glColor3f(0.25f, 0.65f, 0.90f); glVertex3f(0, -s, 0); glVertex3f( s, 0, -s); glVertex3f( s, 0,  s);
    glColor3f(0.65f, 0.30f, 0.85f); glVertex3f(0, -s, 0); glVertex3f(-s, 0, -s); glVertex3f( s, 0, -s);
    glColor3f(0.25f, 0.75f, 0.45f); glVertex3f(0, -s, 0); glVertex3f(-s, 0,  s); glVertex3f(-s, 0, -s);
    glEnd();
}

/* Crisp 7-segment vector digit rendered via GL_QUADS (zero GDI mixing!) */
static void draw_7seg_digit(int d, float x, float y, float w, float h, float t) {
    static const unsigned char mask[10] = {
        0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
    };
    unsigned char m;
    float ym = y + h * 0.5f;
    if (d < 0 || d > 9) return;
    m = mask[d];
    if (m & 0x01) { glVertex2f(x, y);          glVertex2f(x + w, y);          glVertex2f(x + w, y + t);          glVertex2f(x, y + t); }          /* a top */
    if (m & 0x02) { glVertex2f(x + w - t, y);  glVertex2f(x + w, y);          glVertex2f(x + w, ym);             glVertex2f(x + w - t, ym); }     /* b TR */
    if (m & 0x04) { glVertex2f(x + w - t, ym); glVertex2f(x + w, ym);         glVertex2f(x + w, y + h);          glVertex2f(x + w - t, y + h); }  /* c BR */
    if (m & 0x08) { glVertex2f(x, y + h - t);  glVertex2f(x + w, y + h - t);  glVertex2f(x + w, y + h);          glVertex2f(x, y + h); }          /* d bot */
    if (m & 0x10) { glVertex2f(x, ym);         glVertex2f(x + t, ym);         glVertex2f(x + t, y + h);          glVertex2f(x, y + h); }          /* e BL */
    if (m & 0x20) { glVertex2f(x, y);          glVertex2f(x + t, y);          glVertex2f(x + t, ym);             glVertex2f(x, ym); }             /* f TL */
    if (m & 0x40) { glVertex2f(x, ym - t * 0.5f); glVertex2f(x + w, ym - t * 0.5f); glVertex2f(x + w, ym + t * 0.5f); glVertex2f(x, ym + t * 0.5f); } /* g mid */
}

static void draw_fps_number(int fps, float x, float y, float h, float r, float g, float b) {
    char buf[16];
    int i, len;
    float dw = h * 0.55f, t = h * 0.14f, gap = h * 0.18f;
    if (fps < 0) fps = 0;
    if (fps > 9999) fps = 9999;
    _snprintf(buf, sizeof(buf), "%d", fps);
    len = (int)strlen(buf);

    /* Subtle dark backing pad */
    glColor3f(0.05f, 0.08f, 0.13f);
    glBegin(GL_QUADS);
    glVertex2f(x - 8, y - 6);
    glVertex2f(x + (float)len * (dw + gap) + 4, y - 6);
    glVertex2f(x + (float)len * (dw + gap) + 4, y + h + 6);
    glVertex2f(x - 8, y + h + 6);
    glEnd();

    glColor3f(r, g, b);
    glBegin(GL_QUADS);
    for (i = 0; i < len; ++i) {
        draw_7seg_digit(buf[i] - '0', x + (float)i * (dw + gap), y, dw, h, t);
    }
    glEnd();
}

static void draw_2d_hud_and_skip_strip(int w, int h, int shownFps, int frameIdx) {
    float r, g, b;
    int i;
    float stripH = 26.0f, stripY = (float)h - stripH - 6.0f;
    float boxW = ((float)w - 24.0f) / 16.0f;
    int activeBox = frameIdx % 16;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (double)w, (double)h, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    if (shownFps >= 80)      { r = 0.20f; g = 1.00f; b = 0.45f; }
    else if (shownFps >= 55) { r = 1.00f; g = 0.85f; b = 0.20f; }
    else                     { r = 1.00f; g = 0.35f; b = 0.35f; }
    draw_fps_number(shownFps, 16.0f, 14.0f, 34.0f, r, g, b);

    /* Bottom 16-box frame-skipping checker strip */
    glBegin(GL_QUADS);
    glColor3f(0.04f, 0.06f, 0.10f);
    glVertex2f(0.0f, stripY - 5.0f);
    glVertex2f((float)w, stripY - 5.0f);
    glVertex2f((float)w, (float)h);
    glVertex2f(0.0f, (float)h);
    for (i = 0; i < 16; ++i) {
        float x0 = 12.0f + (float)i * boxW;
        float x1 = x0 + boxW - 4.0f;
        if (i == activeBox) glColor3f(0.18f, 1.00f, 0.42f);
        else                glColor3f(0.11f, 0.15f, 0.22f);
        glVertex2f(x0, stripY);
        glVertex2f(x1, stripY);
        glVertex2f(x1, stripY + stripH);
        glVertex2f(x0, stripY + stripH);
    }
    glEnd();
}

static void render_single_scene(int w, int h, float t) {
    float aspect = (h > 0) ? ((float)w / (float)h) : 1.333f;
    float sweepX = sinf(t * 2.4f) * 3.8f;
    float gridOff = fmodf(t * 6.0f, 1.0f);
    int i;

    glViewport(0, 0, w, h);
    glClearColor(0.055f, 0.078f, 0.125f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    set_perspective(55.0f, aspect, 0.5f, 50.0f);
    glLoadIdentity();
    glTranslatef(0.0f, -0.15f, -7.2f);

    /* Crisp scrolling perspective floor grid */
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBegin(GL_LINES);
    for (i = -12; i <= 12; ++i) {
        float x = (float)i * 1.1f;
        glColor3f(0.12f, 0.36f, 0.48f);
        glVertex3f(x, -2.0f,  5.0f);
        glColor3f(0.04f, 0.10f, 0.16f);
        glVertex3f(x, -2.0f, -26.0f);
    }
    for (i = 0; i < 28; ++i) {
        float z = 4.0f - (float)i + gridOff;
        float shade = 1.0f - (float)i / 30.0f;
        if (shade < 0.1f) shade = 0.1f;
        glColor3f(0.10f * shade, 0.42f * shade, 0.55f * shade);
        glVertex3f(-13.2f, -2.0f, z);
        glVertex3f( 13.2f, -2.0f, z);
    }
    glEnd();

    /* Crisp vertical white motion-clarity sweep bar behind the hero 3D object */
    glBegin(GL_QUADS);
    glColor3f(0.95f, 0.98f, 1.00f);
    glVertex3f(sweepX - 0.045f, -2.0f, -1.6f);
    glVertex3f(sweepX + 0.045f, -2.0f, -1.6f);
    glVertex3f(sweepX + 0.045f,  2.5f, -1.6f);
    glVertex3f(sweepX - 0.045f,  2.5f, -1.6f);
    glEnd();

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    /* Main spinning rainbow cube gliding laterally with vertical bar */
    glPushMatrix();
    glTranslatef(sweepX, 0.25f + sinf(t * 4.8f) * 0.22f, 0.0f);
    glRotatef(t * 165.0f, 0.0f, 1.0f, 0.0f);
    glRotatef(t * 95.0f,  1.0f, 0.0f, 0.3f);
    draw_rainbow_cube(0.88f);
    glPopMatrix();

    /* Orbiting secondary octahedron + 4 bright satellite cubes */
    for (i = 0; i < 4; ++i) {
        float ang = t * 3.1f + (float)i * 1.5707963f;
        float ox = sweepX + cosf(ang) * 2.1f;
        float oz = sinf(ang) * 2.1f;
        float oy = 0.25f + sinf(ang * 2.0f) * 0.65f;
        glPushMatrix();
        glTranslatef(ox, oy, oz);
        glRotatef(t * 240.0f + (float)i * 90.0f, 1.0f, 1.0f, 0.0f);
        if (i & 1) {
            draw_octahedron(0.38f);
        } else {
            draw_colored_cube(0.28f, (i == 0) ? 0.2f : 1.0f, (i == 0) ? 1.0f : 0.7f, (i == 0) ? 0.9f : 0.15f);
        }
        glPopMatrix();
    }
}

static void render_compare_3lanes(int w, int h, float tFull, float t60, float t30) {
    int stripSpace = 36;
    int topSpace   = 56;
    int usableH    = h - topSpace - stripSpace;
    int laneH      = (usableH > 90) ? (usableH / 3) : 30;
    float times[3];
    float cols[3][3] = {
        { 0.10f, 0.90f, 1.00f }, /* Top: Full Hz (cyan) */
        { 1.00f, 0.76f, 0.18f }, /* Mid: 60 FPS (amber) */
        { 1.00f, 0.36f, 0.42f }, /* Bot: 30 FPS (coral) */
    };
    int i;
    times[0] = tFull; times[1] = t60; times[2] = t30;

    glViewport(0, 0, w, h);
    glClearColor(0.04f, 0.06f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    for (i = 0; i < 3; ++i) {
        int vy = stripSpace + (2 - i) * laneH; /* i=0 top, i=1 mid, i=2 bot */
        float lt = times[i];
        float sweepX = sinf(lt * 2.4f) * 6.0f;
        float aspect = (laneH > 0) ? ((float)w / (float)laneH) : 4.0f;

        glViewport(0, vy + 2, w, laneH - 4);
        set_perspective(38.0f, aspect, 0.5f, 40.0f);
        glLoadIdentity();
        glTranslatef(0.0f, 0.0f, -6.5f);

        /* Subtle lane backdrop + vertical bar */
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glBegin(GL_QUADS);
        glColor3f(cols[i][0] * 0.07f, cols[i][1] * 0.07f, cols[i][2] * 0.07f);
        glVertex3f(-12.0f, -2.5f, -2.0f); glVertex3f( 12.0f, -2.5f, -2.0f);
        glVertex3f( 12.0f,  2.5f, -2.0f); glVertex3f(-12.0f,  2.5f, -2.0f);
        glColor3f(1.0f, 1.0f, 1.0f);
        glVertex3f(sweepX - 0.06f, -2.2f, -1.0f); glVertex3f(sweepX + 0.06f, -2.2f, -1.0f);
        glVertex3f(sweepX + 0.06f,  2.2f, -1.0f); glVertex3f(sweepX - 0.06f,  2.2f, -1.0f);
        glEnd();

        /* Spinning colored 3D cube */
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glPushMatrix();
        glTranslatef(sweepX, 0.0f, 0.0f);
        glRotatef(lt * 220.0f, 0.0f, 1.0f, 0.0f);
        glRotatef(lt * 130.0f, 1.0f, 0.0f, 0.2f);
        draw_colored_cube(0.85f, cols[i][0], cols[i][1], cols[i][2]);
        glPopMatrix();

        /* Secondary fast-spinning octahedron trailing behind */
        glPushMatrix();
        glTranslatef(sweepX - cosf(lt * 2.4f) * 2.0f, 0.0f, -0.4f);
        glRotatef(lt * 320.0f, 1.0f, 1.0f, 0.0f);
        draw_octahedron(0.45f);
        glPopMatrix();
    }

    glViewport(0, 0, w, h);
    /* Vector FPS badges for each lane inside compare mode */
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (double)w, (double)h, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    draw_fps_number(g_displayHz, 16.0f, (float)topSpace + 12.0f, 22.0f, 0.10f, 0.90f, 1.00f);
    draw_fps_number(60,          16.0f, (float)(topSpace + laneH) + 12.0f, 22.0f, 1.00f, 0.76f, 0.18f);
    draw_fps_number(30,          16.0f, (float)(topSpace + laneH * 2) + 12.0f, 22.0f, 1.00f, 0.36f, 0.42f);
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
    case WM_SIZE:
        g_winW = LOWORD(lp);
        g_winH = HIWORD(lp);
        if (g_winW < 64) g_winW = 64;
        if (g_winH < 64) g_winH = 64;
        return 0;
    case WM_LBUTTONDBLCLK:
        toggle_fullscreen();
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE || wp == 'Q') g_running = 0;
        else if (wp == 'F') toggle_fullscreen();
        else if (wp == 'C') g_compareMode = !g_compareMode;
        else if (wp == VK_SPACE) g_paused = !g_paused;
        else if (wp == '1') g_pendingCmd = 1;
        else if (wp == '2') g_pendingCmd = 2;
        else if (wp == '3') g_pendingCmd = 3;
        else if (wp == '4') g_pendingCmd = 4;
        else if (wp == '0') g_pendingCmd = 10;
        else if (wp == VK_OEM_PLUS || wp == VK_ADD || wp == VK_UP) {
            g_speedMult += 0.25f;
            if (g_speedMult > 2.5f) g_speedMult = 2.5f;
        } else if (wp == VK_OEM_MINUS || wp == VK_SUBTRACT || wp == VK_DOWN) {
            g_speedMult -= 0.25f;
            if (g_speedMult < 0.5f) g_speedMult = 0.5f;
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

static void run_bench_and_log(HDC hdc, const char* outPath) {
    FILE* f = fopen(outPath, "w");
    LARGE_INTEGER freq, t0, t1;
    double elapsed, vsyncFps = 0.0, uncappedFps = 0.0;
    int i, nFrames = 100;
    if (!f) return;

    fprintf(f, "GL_VENDOR:   %s\n", (const char*)glGetString(GL_VENDOR));
    fprintf(f, "GL_RENDERER: %s\n", (const char*)glGetString(GL_RENDERER));
    fprintf(f, "GL_VERSION:  %s\n", (const char*)glGetString(GL_VERSION));
    fprintf(f, "DISPLAY_HZ:  %d\n", g_displayHz);
    fprintf(f, "SIZE:        %dx%d\n", g_winW, g_winH);
    fflush(f);

    QueryPerformanceFrequency(&freq);

    /* VSync ON benchmark */
    apply_swap_interval(1);
    for (i = 0; i < 5; ++i) { render_single_scene(g_winW, g_winH, (float)i * 0.01f); draw_2d_hud_and_skip_strip(g_winW, g_winH, g_displayHz, i); SwapBuffers(hdc); }
    QueryPerformanceCounter(&t0);
    for (i = 0; i < nFrames; ++i) {
        render_single_scene(g_winW, g_winH, (float)i * 0.01f);
        draw_2d_hud_and_skip_strip(g_winW, g_winH, g_displayHz, i);
        SwapBuffers(hdc);
    }
    QueryPerformanceCounter(&t1);
    elapsed = (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
    if (elapsed > 0.0) vsyncFps = (double)nFrames / elapsed;

    /* Uncapped benchmark */
    apply_swap_interval(0);
    QueryPerformanceCounter(&t0);
    for (i = 0; i < nFrames; ++i) {
        render_single_scene(g_winW, g_winH, (float)i * 0.01f);
        draw_2d_hud_and_skip_strip(g_winW, g_winH, (int)uncappedFps, i);
        SwapBuffers(hdc);
    }
    QueryPerformanceCounter(&t1);
    elapsed = (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
    if (elapsed > 0.0) uncappedFps = (double)nFrames / elapsed;

    fprintf(f, "VSYNC_FPS:    %.2f (%.2f ms/frame)\n", vsyncFps, vsyncFps > 0.1 ? 1000.0 / vsyncFps : 0.0);
    fprintf(f, "UNCAPPED_FPS: %.2f (%.2f ms/frame)\n", uncappedFps, uncappedFps > 0.1 ? 1000.0 / uncappedFps : 0.0);
    fclose(f);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int showCmd) {
    WNDCLASSA wc;
    RECT wr, cr;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    HDC hdc;
    HGLRC hrc;
    PIXELFORMATDESCRIPTOR pfd;
    int pf, sx, sy, benchMode = 0;
    const char* benchPath = "C:\\Users\\user\\hzdemo3d_bench.txt";
    LARGE_INTEGER freq, qPrev, qNow, qHud, qCap;
    double animT = 0.0, t60 = 0.0, t30 = 0.0, acc60 = 0.0, acc30 = 0.0;
    double measFps = 0.0;
    int hudFrames = 0, frameIdx = 0;
    char title[220];

    (void)hPrev; (void)showCmd;

    if (cmdLine && strstr(cmdLine, "--bench")) {
        const char* p = strstr(cmdLine, "--bench");
        benchMode = 1;
        p += 7;
        while (*p == ' ' || *p == '"') p++;
        if (*p) {
            static char customPath[MAX_PATH];
            strncpy(customPath, p, MAX_PATH - 1);
            customPath[MAX_PATH - 1] = '\0';
            {
                char* e = customPath + strlen(customPath);
                while (e > customPath && (e[-1] == ' ' || e[-1] == '"' || e[-1] == '\r' || e[-1] == '\n')) *--e = '\0';
            }
            if (customPath[0]) benchPath = customPath;
        }
    }

    ZeroMemory(&wc, sizeof(wc));
    wc.style         = CS_OWNDC | CS_DBLCLKS;
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "I855HzDemo3DWnd";
    RegisterClassA(&wc);

    wr.left = 0; wr.top = 0; wr.right = 800; wr.bottom = 600;
    AdjustWindowRect(&wr, style, FALSE);
    sx = (GetSystemMetrics(SM_CXSCREEN) - (wr.right - wr.left)) / 2;
    sy = (GetSystemMetrics(SM_CYSCREEN) - (wr.bottom - wr.top)) / 2;
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;

    g_hwnd = CreateWindowA("I855HzDemo3DWnd",
                           "i855gl 3D Refresh Rate Demo [1=30 2=60 3=85 4=100 0=Max C=Compare F=Full]",
                           style, sx, sy, wr.right - wr.left, wr.bottom - wr.top,
                           NULL, NULL, hInst, NULL);
    if (!g_hwnd) return 1;
    GetClientRect(g_hwnd, &cr);
    g_winW = cr.right - cr.left;
    g_winH = cr.bottom - cr.top;

    hdc = GetDC(g_hwnd);
    ZeroMemory(&pfd, sizeof(pfd));
    pfd.nSize        = sizeof(pfd);
    pfd.nVersion     = 1;
    pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType   = PFD_TYPE_RGBA;
    pfd.cColorBits   = 32;
    pfd.cDepthBits   = 24;
    pf = ChoosePixelFormat(hdc, &pfd);
    SetPixelFormat(hdc, pf, &pfd);
    hrc = wglCreateContext(hdc);
    wglMakeCurrent(hdc, hrc);

    g_swapInterval = (PFN_wglSwapIntervalEXT)wglGetProcAddress("wglSwapIntervalEXT");
    g_displayHz = get_current_hz();
    apply_swap_interval(1);

    if (benchMode) {
        run_bench_and_log(hdc, benchPath);
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(hrc);
        ReleaseDC(g_hwnd, hdc);
        DestroyWindow(g_hwnd);
        return 0;
    }

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&qPrev);
    qHud = qPrev;
    qCap = qPrev;

    while (g_running) {
        MSG msg;
        double dt;

        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) break;

        if (g_pendingCmd != 0) {
            int cmd = g_pendingCmd;
            g_pendingCmd = 0;
            if (cmd == 1)       { g_capMode = 30; apply_swap_interval(1); }
            else if (cmd == 2)  { switch_display_hz(60); }
            else if (cmd == 3)  { switch_display_hz(85); }
            else if (cmd == 4)  { switch_display_hz(100); }
            else if (cmd == 10) { g_capMode = -1; apply_swap_interval(0); }
            QueryPerformanceCounter(&qPrev);
            qHud = qPrev;
            qCap = qPrev;
            hudFrames = 0;
        }

        if (g_capMode == 30) {
            /* Clean 30 FPS pacing on top of hardware VSync */
            for (;;) {
                double e;
                QueryPerformanceCounter(&qNow);
                e = (double)(qNow.QuadPart - qCap.QuadPart) / (double)freq.QuadPart;
                if (e >= (1.0 / 30.0) - 0.002) break;
                Sleep(1);
            }
            qCap = qNow;
        }

        QueryPerformanceCounter(&qNow);
        dt = (double)(qNow.QuadPart - qPrev.QuadPart) / (double)freq.QuadPart;
        qPrev = qNow;
        if (dt < 0.0 || dt > 0.25) dt = 1.0 / (double)(g_displayHz > 0 ? g_displayHz : 60);

        if (!g_paused) {
            double sdt = dt * (double)g_speedMult;
            animT += sdt;
            acc60 += dt;
            if (acc60 >= (1.0 / 60.0)) {
                while (acc60 >= (1.0 / 60.0)) acc60 -= (1.0 / 60.0);
                t60 = animT;
            }
            acc30 += dt;
            if (acc30 >= (1.0 / 30.0)) {
                while (acc30 >= (1.0 / 30.0)) acc30 -= (1.0 / 30.0);
                t30 = animT;
            }
            frameIdx++;
        }

        if (g_compareMode) {
            render_compare_3lanes(g_winW, g_winH, (float)animT, (float)t60, (float)t30);
            draw_2d_hud_and_skip_strip(g_winW, g_winH, (int)(measFps + 0.5), frameIdx);
        } else {
            render_single_scene(g_winW, g_winH, (float)animT);
            draw_2d_hud_and_skip_strip(g_winW, g_winH, (int)(measFps + 0.5), frameIdx);
        }

        SwapBuffers(hdc);

        hudFrames++;
        {
            double el = (double)(qNow.QuadPart - qHud.QuadPart) / (double)freq.QuadPart;
            if (el >= 0.4) {
                measFps = (double)hudFrames / el;
                hudFrames = 0;
                qHud = qNow;
                _snprintf(title, sizeof(title),
                          "i855gl 3D Hz Demo | %s | %dx%d @ %d Hz | %.1f FPS (%.2f ms) | %s | [1=30 2=60 3=85 4=100 0=Max C=Cmp F=Full]",
                          g_compareMode ? "3-Lane Compare" : "3D Showcase",
                          g_winW, g_winH, g_displayHz, measFps,
                          (measFps > 0.1) ? (1000.0 / measFps) : 0.0,
                          (g_capMode == 30) ? "30fps cap" : ((g_capMode < 0) ? "Uncapped" : "VSync"));
                SetWindowTextA(g_hwnd, title);
            }
        }
    }

    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(hrc);
    ReleaseDC(g_hwnd, hdc);
    DestroyWindow(g_hwnd);
    return 0;
}
