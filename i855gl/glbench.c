/*
 * glbench.c — Real Win32 OpenGL 1.3 Benchmark & Minecraft-Style Pipeline Verifier
 * Exercises WGL, Display Lists, Vertex Arrays (GL_QUADS), Lighting, Fog, Alpha Test,
 * Textures, Backface Culling, Z-Buffer, and glReadPixels.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

typedef struct {
    float x, y, z;
    float u, v;
    uint8_t r, g, b, a;
    int8_t nx, ny, nz, pad;
} McVtx;

static McVtx g_chunkVerts[10 * 10 * 6 * 4];
static int   g_chunkCount = 0;

static void add_quad(float x0, float y0, float z0, float x1, float y1, float z1,
                     float x2, float y2, float z2, float x3, float y3, float z3,
                     int8_t nx, int8_t ny, int8_t nz, uint8_t r, uint8_t g, uint8_t b)
{
    McVtx* v = &g_chunkVerts[g_chunkCount];
    v[0].x=x0; v[0].y=y0; v[0].z=z0; v[0].u=0; v[0].v=1; v[0].r=r; v[0].g=g; v[0].b=b; v[0].a=255; v[0].nx=nx; v[0].ny=ny; v[0].nz=nz;
    v[1].x=x1; v[1].y=y1; v[1].z=z1; v[1].u=1; v[1].v=1; v[1].r=r; v[1].g=g; v[1].b=b; v[1].a=255; v[1].nx=nx; v[1].ny=ny; v[1].nz=nz;
    v[2].x=x2; v[2].y=y2; v[2].z=z2; v[2].u=1; v[2].v=0; v[2].r=r; v[2].g=g; v[2].b=b; v[2].a=255; v[2].nx=nx; v[2].ny=ny; v[2].nz=nz;
    v[3].x=x3; v[3].y=y3; v[3].z=z3; v[3].u=0; v[3].v=0; v[3].r=r; v[3].g=g; v[3].b=b; v[3].a=255; v[3].nx=nx; v[3].ny=ny; v[3].nz=nz;
    g_chunkCount += 4;
}

static void build_voxel_grid(void) {
    int gx, gz;
    g_chunkCount = 0;
    for (gz = -4; gz <= 4; ++gz) {
        for (gx = -4; gx <= 4; ++gx) {
            float x = (float)gx * 1.15f;
            float z = (float)gz * 1.15f;
            float h = 0.5f + 0.6f * sinf((float)gx * 0.7f) * cosf((float)gz * 0.7f);
            float x0 = x - 0.5f, x1 = x + 0.5f;
            float y0 = -0.5f,    y1 = y0 + h;
            float z0 = z - 0.5f, z1 = z + 0.5f;
            /* +Y top (grass green) */
            add_quad(x0,y1,z1, x1,y1,z1, x1,y1,z0, x0,y1,z0, 0,127,0, 110,210,90);
            /* +Z front (dirt/stone) */
            add_quad(x0,y0,z1, x1,y0,z1, x1,y1,z1, x0,y1,z1, 0,0,127, 175,140,105);
            /* -Z back */
            add_quad(x1,y0,z0, x0,y0,z0, x0,y1,z0, x1,y1,z0, 0,0,-127, 160,125,95);
            /* +X right */
            add_quad(x1,y0,z1, x1,y0,z0, x1,y1,z0, x1,y1,z1, 127,0,0, 155,120,90);
            /* -X left */
            add_quad(x0,y0,z0, x0,y0,z1, x0,y1,z1, x0,y1,z0, -127,0,0, 155,120,90);
        }
    }
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h, m, w, l);
}

int main(int argc, char** argv) {
    const char* logPath = (argc > 1) ? argv[1] : "C:\\Users\\user\\glbench.log";
    FILE* logf = fopen(logPath, "w");
    WNDCLASSA wc;
    HWND hwnd;
    HDC hdc;
    PIXELFORMATDESCRIPTOR pfd;
    int pf;
    HGLRC hrc;
    GLuint texId = 0, listId = 0;
    uint32_t texPx[64 * 64];
    int x, y, f;
    LARGE_INTEGER freq, t0, t1;
    uint8_t centerPx[4] = {0, 0, 0, 0};

    if (!logf) logf = stdout;

    ZeroMemory(&wc, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "I855GLBenchWnd";
    RegisterClassA(&wc);

    hwnd = CreateWindowA("I855GLBenchWnd", "i855gl OpenGL 1.3 Benchmark",
                         WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                         180, 120, 656, 518, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    UpdateWindow(hwnd);

    hdc = GetDC(hwnd);
    ZeroMemory(&pfd, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pf = ChoosePixelFormat(hdc, &pfd);
    DescribePixelFormat(hdc, pf, sizeof(pfd), &pfd);
    SetPixelFormat(hdc, pf, &pfd);
    hrc = wglCreateContext(hdc);
    wglMakeCurrent(hdc, hrc);

    fprintf(logf, "GL_VENDOR:   %s\n", (const char*)glGetString(GL_VENDOR));
    fprintf(logf, "GL_RENDERER: %s\n", (const char*)glGetString(GL_RENDERER));
    fprintf(logf, "GL_VERSION:  %s\n", (const char*)glGetString(GL_VERSION));
    fprintf(logf, "PFD flags=0x%08lX (generic=%d) color=%d depth=%d\n",
            pfd.dwFlags, (pfd.dwFlags & PFD_GENERIC_FORMAT) ? 1 : 0, pfd.cColorBits, pfd.cDepthBits);
    fflush(logf);

    /* Create 64x64 pixel-art Minecraft-style block texture */
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int bx = x >> 2, by = y >> 2;
            int border = (bx == 0 || bx == 15 || by == 0 || by == 15);
            int noise = ((bx * 37 + by * 73) & 31) - 16;
            int v = (border ? 190 : 230) + noise;
            if (v < 60) v = 60; if (v > 255) v = 255;
            texPx[y * 64 + x] = 0xFF000000u | ((uint32_t)v << 16) | ((uint32_t)v << 8) | (uint32_t)v;
        }
    }
    glGenTextures(1, &texId);
    glBindTexture(GL_TEXTURE_2D, texId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, texPx);

    /* Compile voxel terrain grid into a Display List via Vertex Arrays (exact Minecraft b1.7.3 pattern!) */
    build_voxel_grid();
    listId = glGenLists(1);
    glNewList(listId, GL_COMPILE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(McVtx), &g_chunkVerts[0].x);
    glTexCoordPointer(2, GL_FLOAT, sizeof(McVtx), &g_chunkVerts[0].u);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(McVtx), &g_chunkVerts[0].r);
    glNormalPointer(GL_BYTE, sizeof(McVtx), &g_chunkVerts[0].nx);
    glDrawArrays(GL_QUADS, 0, g_chunkCount);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glEndList();

    /* Setup Minecraft-like projection, fog, lighting, depth, culling */
    glViewport(0, 0, 640, 480);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-0.66, 0.66, -0.5, 0.5, 0.5, 60.0);
    glMatrixMode(GL_MODELVIEW);

    glClearColor(0.55f, 0.72f, 0.96f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.1f);

    {
        float fogCol[4] = { 0.55f, 0.72f, 0.96f, 1.0f };
        float lPos[4]   = { 0.4f, 1.0f, 0.5f, 0.0f };
        float lDif[4]   = { 0.85f, 0.85f, 0.80f, 1.0f };
        float lAmb[4]   = { 0.35f, 0.35f, 0.40f, 1.0f };
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 6.0f);
        glFogf(GL_FOG_END, 22.0f);
        glFogfv(GL_FOG_COLOR, fogCol);

        glEnable(GL_LIGHTING);
        glEnable(GL_LIGHT0);
        glEnable(GL_COLOR_MATERIAL);
        glLightfv(GL_LIGHT0, GL_POSITION, lPos);
        glLightfv(GL_LIGHT0, GL_DIFFUSE, lDif);
        glLightfv(GL_LIGHT0, GL_AMBIENT, lAmb);
    }

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    for (f = 0; f < 120; ++f) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glLoadIdentity();
        glTranslatef(0.0f, -1.2f, -11.0f);
        glRotatef(26.0f, 1.0f, 0.0f, 0.0f);
        glRotatef((float)f * 2.5f, 0.0f, 1.0f, 0.0f);
        glBindTexture(GL_TEXTURE_2D, texId);
        glCallList(listId);
        SwapBuffers(hdc);
    }

    QueryPerformanceCounter(&t1);
    glReadPixels(320, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, centerPx);

    {
        double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
        double fps = (ms > 0.0) ? (120.0 * 1000.0 / ms) : 0.0;
        fprintf(logf, "VOXEL_BENCH: 120 frames (%d quads/frame = %d tris/frame) in %.2f ms -> %.1f FPS (%.2f ms/frame)\n",
                g_chunkCount / 4, g_chunkCount / 2, ms, fps, ms / 120.0);
        fprintf(logf, "  CenterPixelRGBA=(%u,%u,%u,%u) glError=0x%X\n",
                centerPx[0], centerPx[1], centerPx[2], centerPx[3], glGetError());
        fflush(logf);
    }

    glDeleteLists(listId, 1);
    glDeleteTextures(1, &texId);
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(hrc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    if (logf != stdout) fclose(logf);
    return 0;
}
