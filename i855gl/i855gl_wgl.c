/*
 * i855gl_wgl.c — WGL, Pixel Format, Extensions, TLS Context Management & DllMain
 */
#include "i855gl_internal.h"
#pragma warning(disable: 4273)

static DWORD g_tlsCtx = TLS_OUT_OF_INDEXES;
static HMODULE g_hSelfDll = NULL;

I855GLContext* i855gl_ctx(void) {
    if (g_tlsCtx == TLS_OUT_OF_INDEXES) return NULL;
    return (I855GLContext*)TlsGetValue(g_tlsCtx);
}

void i855gl_set_ctx(I855GLContext* ctx) {
    if (g_tlsCtx != TLS_OUT_OF_INDEXES) {
        TlsSetValue(g_tlsCtx, ctx);
    }
}

static void init_context_defaults(I855GLContext* ctx) {
    int i;
    ZeroMemory(ctx, sizeof(*ctx));
    ctx->swapInterval = 0;
    ctx->depthNear = 0.0f;
    ctx->depthFar  = 1.0f;
    ctx->clearDepth = 1.0;
    ctx->depthMask = 1;
    ctx->depthFunc = GL_LESS;
    ctx->blendSrcRgb = ctx->blendSrcA = GL_ONE;
    ctx->blendDstRgb = ctx->blendDstA = GL_ZERO;
    ctx->alphaFunc = GL_ALWAYS;
    ctx->alphaRef  = 0.0f;
    ctx->cullMode  = GL_BACK;
    ctx->frontFace = GL_CCW;
    ctx->shadeModel = GL_SMOOTH;
    ctx->logicOp = GL_COPY;
    ctx->colorMask[0] = ctx->colorMask[1] = ctx->colorMask[2] = ctx->colorMask[3] = 1;
    ctx->dither = 1;
    ctx->lineWidth = 1.0f;
    ctx->pointSize = 1.0f;

    ctx->fogMode = GL_EXP;
    ctx->fogDensity = 1.0f;
    ctx->fogStart = 0.0f;
    ctx->fogEnd = 1.0f;

    ctx->colorMatFace = GL_FRONT_AND_BACK;
    ctx->colorMatMode = GL_AMBIENT_AND_DIFFUSE;
    ctx->lightModelAmbient[0] = 0.2f; ctx->lightModelAmbient[1] = 0.2f;
    ctx->lightModelAmbient[2] = 0.2f; ctx->lightModelAmbient[3] = 1.0f;
    ctx->matAmbient[0] = 0.2f; ctx->matAmbient[1] = 0.2f; ctx->matAmbient[2] = 0.2f; ctx->matAmbient[3] = 1.0f;
    ctx->matDiffuse[0] = 0.8f; ctx->matDiffuse[1] = 0.8f; ctx->matDiffuse[2] = 0.8f; ctx->matDiffuse[3] = 1.0f;
    ctx->matEmission[3] = 1.0f;

    for (i = 0; i < I855GL_MAX_LIGHTS; ++i) {
        ctx->lights[i].ambient[3] = 1.0f;
        ctx->lights[i].position[2] = 1.0f;
        if (i == 0) {
            ctx->lights[i].diffuse[0] = ctx->lights[i].diffuse[1] = ctx->lights[i].diffuse[2] = ctx->lights[i].diffuse[3] = 1.0f;
            ctx->lights[i].specular[0] = ctx->lights[i].specular[1] = ctx->lights[i].specular[2] = ctx->lights[i].specular[3] = 1.0f;
        }
    }

    ctx->matrixMode = GL_MODELVIEW;
    mat4_identity(ctx->mvStack[0]);
    mat4_identity(ctx->pjStack[0]);
    for (i = 0; i < I855GL_MAX_TEX_UNITS; ++i) {
        mat4_identity(ctx->txStack[i][0]);
        ctx->texUnits[i].envMode = GL_MODULATE;
        ctx->texUnits[i].combineRgb = GL_MODULATE;
        ctx->texUnits[i].combineAlpha = GL_MODULATE;
    }
    ctx->mvpDirty = 1;

    ctx->curColor[0] = ctx->curColor[1] = ctx->curColor[2] = ctx->curColor[3] = 1.0f;
    ctx->curColorBgra = 0xFFFFFFFFu;
    ctx->curNormal[2] = 1.0f;
    ctx->unpackAlignment = 4;
    ctx->packAlignment = 4;
    ctx->hwStateDirty = 1;
}

/* Pixel format storage per HWND/HDC (simple ring cache) */
static struct {
    HDC hdc;
    int pf;
} g_dcPixelFormats[64];

static void fill_pfd(LPPIXELFORMATDESCRIPTOR pfd) {
    ZeroMemory(pfd, sizeof(*pfd));
    pfd->nSize        = sizeof(PIXELFORMATDESCRIPTOR);
    pfd->nVersion     = 1;
    /* No PFD_GENERIC_FORMAT => LWJGL 2 & OpenGL apps recognize full HW acceleration! */
    pfd->dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd->iPixelType   = PFD_TYPE_RGBA;
    pfd->cColorBits   = 32;
    pfd->cRedBits     = 8;  pfd->cRedShift   = 16;
    pfd->cGreenBits   = 8;  pfd->cGreenShift = 8;
    pfd->cBlueBits    = 8;  pfd->cBlueShift  = 0;
    pfd->cAlphaBits   = 8;  pfd->cAlphaShift = 24;
    pfd->cDepthBits   = 24;
    pfd->cStencilBits = 8;
    pfd->iLayerType   = PFD_MAIN_PLANE;
}

int APIENTRY wglChoosePixelFormat(HDC hdc, const PIXELFORMATDESCRIPTOR* ppfd) {
    (void)hdc; (void)ppfd;
    hw_global_init();
    return 1;
}

int APIENTRY wglDescribePixelFormat(HDC hdc, int iPixelFormat, UINT nBytes, LPPIXELFORMATDESCRIPTOR ppfd) {
    (void)hdc;
    if (ppfd && nBytes >= sizeof(PIXELFORMATDESCRIPTOR) && iPixelFormat == 1) {
        fill_pfd(ppfd);
    }
    return 1; /* 1 hardware accelerated 32bpp RGBA + 24-bit Z + 8-bit S double-buffered pixel format */
}

BOOL APIENTRY wglSetPixelFormat(HDC hdc, int iPixelFormat, const PIXELFORMATDESCRIPTOR* ppfd) {
    int i, freeSlot = -1;
    (void)ppfd;
    if (iPixelFormat < 1) return FALSE;
    for (i = 0; i < 64; ++i) {
        if (g_dcPixelFormats[i].hdc == hdc) {
            g_dcPixelFormats[i].pf = iPixelFormat;
            return TRUE;
        }
        if (freeSlot < 0 && g_dcPixelFormats[i].hdc == NULL) freeSlot = i;
    }
    if (freeSlot >= 0) {
        g_dcPixelFormats[freeSlot].hdc = hdc;
        g_dcPixelFormats[freeSlot].pf  = iPixelFormat;
    }
    return TRUE;
}

int APIENTRY wglGetPixelFormat(HDC hdc) {
    int i;
    for (i = 0; i < 64; ++i) {
        if (g_dcPixelFormats[i].hdc == hdc) return g_dcPixelFormats[i].pf;
    }
    return 1;
}

HGLRC APIENTRY wglCreateContext(HDC hdc) {
    I855GLContext* ctx;
    if (!hw_global_init()) return NULL;
    ctx = (I855GLContext*)calloc(1, sizeof(I855GLContext));
    if (!ctx) return NULL;
    init_context_defaults(ctx);
    ctx->hdc  = hdc;
    ctx->hwnd = hdc ? WindowFromDC(hdc) : NULL;
    return (HGLRC)ctx;
}

HGLRC APIENTRY wglCreateLayerContext(HDC hdc, int iLayerPlane) {
    (void)iLayerPlane;
    return wglCreateContext(hdc);
}

BOOL APIENTRY wglDeleteContext(HGLRC hglrc) {
    I855GLContext* ctx = (I855GLContext*)hglrc;
    if (!ctx) return FALSE;
    if (i855gl_ctx() == ctx) i855gl_set_ctx(NULL);
    hw_invalidate_last_present(ctx);
    hw_destroy_fb(ctx);
    free(ctx->readbackBuf);
    free(ctx->immVerts);
    free(ctx);
    return TRUE;
}

BOOL APIENTRY wglMakeCurrent(HDC hdc, HGLRC hglrc) {
    I855GLContext* ctx = (I855GLContext*)hglrc;
    if (!ctx) {
        i855gl_set_ctx(NULL);
        return TRUE;
    }
    ctx->hdc  = hdc;
    ctx->hwnd = hdc ? WindowFromDC(hdc) : NULL;
    i855gl_set_ctx(ctx);

    {
        int w = 640, h = 480;
        RECT cr;
        if (ctx->hwnd && GetClientRect(ctx->hwnd, &cr)) {
            if (cr.right - cr.left >= 16 && cr.bottom - cr.top >= 16) {
                w = cr.right - cr.left;
                h = cr.bottom - cr.top;
            }
        }
        if (!ctx->boColor) {
            hw_ensure_fb(ctx, w, h);
            ctx->vpX = 0; ctx->vpY = 0; ctx->vpW = ctx->fbWidth; ctx->vpH = ctx->fbHeight;
            ctx->scX = 0; ctx->scY = 0; ctx->scW = ctx->fbWidth; ctx->scH = ctx->fbHeight;
        }
    }
    return TRUE;
}

HGLRC APIENTRY wglGetCurrentContext(void) {
    return (HGLRC)i855gl_ctx();
}

HDC APIENTRY wglGetCurrentDC(void) {
    I855GLContext* ctx = i855gl_ctx();
    return ctx ? ctx->hdc : NULL;
}

BOOL APIENTRY wglSwapBuffers(HDC hdc) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return TRUE;
    hw_present(ctx, hdc ? hdc : ctx->hdc);
    return TRUE;
}

BOOL APIENTRY wglSwapLayerBuffers(HDC hdc, UINT fuPlanes) {
    (void)fuPlanes;
    return wglSwapBuffers(hdc);
}

BOOL APIENTRY wglShareLists(HGLRC hglrc1, HGLRC hglrc2) {
    /* Textures, display lists, and VBOs are already shared process-wide! */
    (void)hglrc1; (void)hglrc2;
    return TRUE;
}

BOOL APIENTRY wglCopyContext(HGLRC src, HGLRC dst, UINT mask) {
    (void)src; (void)dst; (void)mask;
    return TRUE;
}

BOOL APIENTRY wglUseFontBitmapsA(HDC hdc, DWORD first, DWORD count, DWORD listBase) { (void)hdc;(void)first;(void)count;(void)listBase; return TRUE; }
BOOL APIENTRY wglUseFontBitmapsW(HDC hdc, DWORD first, DWORD count, DWORD listBase) { (void)hdc;(void)first;(void)count;(void)listBase; return TRUE; }
BOOL APIENTRY wglUseFontOutlinesA(HDC a, DWORD b, DWORD c, DWORD d, FLOAT e, FLOAT f, int g, LPGLYPHMETRICSFLOAT h) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; return FALSE; }
BOOL APIENTRY wglUseFontOutlinesW(HDC a, DWORD b, DWORD c, DWORD d, FLOAT e, FLOAT f, int g, LPGLYPHMETRICSFLOAT h) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; return FALSE; }

/* =========================================================================
 * WGL Extensions (for LWJGL 2 / BetaCraft / ClassiCube / modern GL 1.3 apps)
 * ========================================================================= */

static const char* APIENTRY wglGetExtensionsStringARB_impl(HDC hdc) {
    (void)hdc;
    return "WGL_ARB_extensions_string WGL_ARB_pixel_format WGL_EXT_swap_control";
}

static const char* APIENTRY wglGetExtensionsStringEXT_impl(void) {
    return "WGL_ARB_extensions_string WGL_ARB_pixel_format WGL_EXT_swap_control";
}

static BOOL APIENTRY wglSwapIntervalEXT_impl(int interval) {
    I855GLContext* ctx = i855gl_ctx();
    if (ctx) ctx->swapInterval = (interval > 0) ? 1 : 0;
    return TRUE;
}

static int APIENTRY wglGetSwapIntervalEXT_impl(void) {
    I855GLContext* ctx = i855gl_ctx();
    return ctx ? ctx->swapInterval : 0;
}

static BOOL APIENTRY wglChoosePixelFormatARB_impl(
    HDC hdc, const int* piAttribIList, const FLOAT* pfAttribFList,
    UINT nMaxFormats, int* piFormats, UINT* nNumFormats)
{
    (void)hdc; (void)piAttribIList; (void)pfAttribFList;
    if (nMaxFormats >= 1 && piFormats) piFormats[0] = 1;
    if (nNumFormats) *nNumFormats = (nMaxFormats >= 1) ? 1u : 0u;
    return TRUE;
}

static BOOL APIENTRY wglGetPixelFormatAttribivARB_impl(
    HDC hdc, int iPixelFormat, int iLayerPlane, UINT nAttributes,
    const int* piAttributes, int* piValues)
{
    UINT i;
    (void)hdc; (void)iPixelFormat; (void)iLayerPlane;
    if (!piAttributes || !piValues) return FALSE;
    for (i = 0; i < nAttributes; ++i) {
        switch (piAttributes[i]) {
        case 0x2000: piValues[i] = 1; break;      /* WGL_NUMBER_PIXEL_FORMATS_ARB */
        case 0x2001: piValues[i] = 1; break;      /* WGL_DRAW_TO_WINDOW_ARB */
        case 0x2003: piValues[i] = 0x2027; break; /* WGL_ACCELERATION_ARB = WGL_FULL_ACCELERATION_ARB */
        case 0x2010: piValues[i] = 1; break;      /* WGL_SUPPORT_OPENGL_ARB */
        case 0x2011: piValues[i] = 1; break;      /* WGL_DOUBLE_BUFFER_ARB */
        case 0x2012: piValues[i] = 0; break;      /* WGL_STEREO_ARB */
        case 0x2013: piValues[i] = 0x202B; break; /* WGL_PIXEL_TYPE_ARB = WGL_TYPE_RGBA_ARB */
        case 0x2014: piValues[i] = 32; break;     /* WGL_COLOR_BITS_ARB */
        case 0x2015: piValues[i] = 8; break;      /* WGL_RED_BITS_ARB */
        case 0x2017: piValues[i] = 8; break;      /* WGL_GREEN_BITS_ARB */
        case 0x2019: piValues[i] = 8; break;      /* WGL_BLUE_BITS_ARB */
        case 0x201B: piValues[i] = 8; break;      /* WGL_ALPHA_BITS_ARB */
        case 0x2022: piValues[i] = 24; break;     /* WGL_DEPTH_BITS_ARB */
        case 0x2023: piValues[i] = 8; break;      /* WGL_STENCIL_BITS_ARB */
        case 0x2041: piValues[i] = 0; break;      /* WGL_SAMPLE_BUFFERS_ARB */
        case 0x2042: piValues[i] = 0; break;      /* WGL_SAMPLES_ARB */
        default:     piValues[i] = 0; break;
        }
    }
    return TRUE;
}

static BOOL APIENTRY wglGetPixelFormatAttribfvARB_impl(
    HDC hdc, int iPixelFormat, int iLayerPlane, UINT nAttributes,
    const int* piAttributes, FLOAT* pfValues)
{
    UINT i;
    if (!piAttributes || !pfValues) return FALSE;
    for (i = 0; i < nAttributes; ++i) {
        int v = 0;
        wglGetPixelFormatAttribivARB_impl(hdc, iPixelFormat, iLayerPlane, 1, &piAttributes[i], &v);
        pfValues[i] = (FLOAT)v;
    }
    return TRUE;
}

/* Forward extern declarations for GL extension procs */
extern void APIENTRY glActiveTextureARB(GLenum);
extern void APIENTRY glClientActiveTextureARB(GLenum);
extern void APIENTRY glMultiTexCoord2fARB(GLenum, GLfloat, GLfloat);
extern void APIENTRY glGenBuffersARB(GLsizei, GLuint*);
extern void APIENTRY glDeleteBuffersARB(GLsizei, const GLuint*);
extern void APIENTRY glBindBufferARB(GLenum, GLuint);
extern void APIENTRY glBufferDataARB(GLenum, GLsizeiptr, const GLvoid*, GLenum);
extern void APIENTRY glBufferSubDataARB(GLenum, GLintptr, GLsizeiptr, const GLvoid*);
extern GLboolean APIENTRY glIsBufferARB(GLuint);
extern void* APIENTRY glMapBufferARB(GLenum, GLenum);
extern GLboolean APIENTRY glUnmapBufferARB(GLenum);
extern void APIENTRY glBlendFuncSeparateEXT(GLenum, GLenum, GLenum, GLenum);
extern void APIENTRY glLockArraysEXT(GLint, GLsizei);
extern void APIENTRY glUnlockArraysEXT(void);
extern void APIENTRY glFogCoordfEXT(GLfloat);
extern void APIENTRY glSecondaryColor3fEXT(GLfloat, GLfloat, GLfloat);

PROC APIENTRY wglGetProcAddress(LPCSTR lpszProc) {
    if (!lpszProc) return NULL;
    if (strcmp(lpszProc, "wglGetExtensionsStringARB") == 0)     return (PROC)wglGetExtensionsStringARB_impl;
    if (strcmp(lpszProc, "wglGetExtensionsStringEXT") == 0)     return (PROC)wglGetExtensionsStringEXT_impl;
    if (strcmp(lpszProc, "wglSwapIntervalEXT") == 0)            return (PROC)wglSwapIntervalEXT_impl;
    if (strcmp(lpszProc, "wglGetSwapIntervalEXT") == 0)         return (PROC)wglGetSwapIntervalEXT_impl;
    if (strcmp(lpszProc, "wglChoosePixelFormatARB") == 0)       return (PROC)wglChoosePixelFormatARB_impl;
    if (strcmp(lpszProc, "wglGetPixelFormatAttribivARB") == 0)  return (PROC)wglGetPixelFormatAttribivARB_impl;
    if (strcmp(lpszProc, "wglGetPixelFormatAttribfvARB") == 0)  return (PROC)wglGetPixelFormatAttribfvARB_impl;

    if (strcmp(lpszProc, "glActiveTexture") == 0 || strcmp(lpszProc, "glActiveTextureARB") == 0)
        return (PROC)glActiveTextureARB;
    if (strcmp(lpszProc, "glClientActiveTexture") == 0 || strcmp(lpszProc, "glClientActiveTextureARB") == 0)
        return (PROC)glClientActiveTextureARB;
    if (strcmp(lpszProc, "glMultiTexCoord2f") == 0 || strcmp(lpszProc, "glMultiTexCoord2fARB") == 0)
        return (PROC)glMultiTexCoord2fARB;

    if (strcmp(lpszProc, "glGenBuffers") == 0 || strcmp(lpszProc, "glGenBuffersARB") == 0)
        return (PROC)glGenBuffersARB;
    if (strcmp(lpszProc, "glDeleteBuffers") == 0 || strcmp(lpszProc, "glDeleteBuffersARB") == 0)
        return (PROC)glDeleteBuffersARB;
    if (strcmp(lpszProc, "glBindBuffer") == 0 || strcmp(lpszProc, "glBindBufferARB") == 0)
        return (PROC)glBindBufferARB;
    if (strcmp(lpszProc, "glBufferData") == 0 || strcmp(lpszProc, "glBufferDataARB") == 0)
        return (PROC)glBufferDataARB;
    if (strcmp(lpszProc, "glBufferSubData") == 0 || strcmp(lpszProc, "glBufferSubDataARB") == 0)
        return (PROC)glBufferSubDataARB;
    if (strcmp(lpszProc, "glIsBuffer") == 0 || strcmp(lpszProc, "glIsBufferARB") == 0)
        return (PROC)glIsBufferARB;
    if (strcmp(lpszProc, "glMapBuffer") == 0 || strcmp(lpszProc, "glMapBufferARB") == 0)
        return (PROC)glMapBufferARB;
    if (strcmp(lpszProc, "glUnmapBuffer") == 0 || strcmp(lpszProc, "glUnmapBufferARB") == 0)
        return (PROC)glUnmapBufferARB;

    if (strcmp(lpszProc, "glBlendFuncSeparate") == 0 || strcmp(lpszProc, "glBlendFuncSeparateEXT") == 0)
        return (PROC)glBlendFuncSeparateEXT;
    if (strcmp(lpszProc, "glLockArraysEXT") == 0)               return (PROC)glLockArraysEXT;
    if (strcmp(lpszProc, "glUnlockArraysEXT") == 0)             return (PROC)glUnlockArraysEXT;
    if (strcmp(lpszProc, "glFogCoordfEXT") == 0)                return (PROC)glFogCoordfEXT;
    if (strcmp(lpszProc, "glSecondaryColor3fEXT") == 0)         return (PROC)glSecondaryColor3fEXT;

    /* Fallback: resolve any exported GL 1.1/1.2/1.3 function directly from our own DLL! */
    if (g_hSelfDll) {
        PROC p = GetProcAddress(g_hSelfDll, lpszProc);
        if (p) return p;
    }

    return NULL;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_hSelfDll = hinstDLL;
        g_tlsCtx = TlsAlloc();
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        I855GLContext* ctx = i855gl_ctx();
        if (ctx) hw_invalidate_last_present(ctx);
        dl_free_all();
        hw_global_shutdown();
        if (g_tlsCtx != TLS_OUT_OF_INDEXES) {
            TlsFree(g_tlsCtx);
            g_tlsCtx = TLS_OUT_OF_INDEXES;
        }
    }
    return TRUE;
}
