/*
 * i855gl_api.c — OpenGL 1.1–1.3 Core & Extension API, Textures, Vertex Arrays, VBOs, Display Lists
 */
#include "i855gl_internal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

GLTexObj       g_textures[I855GL_MAX_TEXTURES];
GLDisplayList* g_lists = NULL;
uint32_t       g_listsCap = 0;
static uint32_t g_nextListHint = 1;
GLVboObj       g_vbos[I855GL_MAX_VBOS];

static int dl_ensure_cap(uint32_t needed) {
    uint32_t nc;
    GLDisplayList* p;
    if (needed > I855GL_MAX_LISTS) return 0;
    if (needed <= g_listsCap) return 1;
    nc = g_listsCap ? (g_listsCap * 2u) : 4096u;
    while (nc < needed) {
        if (nc >= I855GL_MAX_LISTS) { nc = I855GL_MAX_LISTS; break; }
        nc *= 2u;
    }
    if (nc > I855GL_MAX_LISTS) nc = I855GL_MAX_LISTS;
    p = (GLDisplayList*)realloc(g_lists, (size_t)nc * sizeof(GLDisplayList));
    if (!p) return 0;
    memset(p + g_listsCap, 0, (size_t)(nc - g_listsCap) * sizeof(GLDisplayList));
    g_lists = p;
    g_listsCap = nc;
    return 1;
}

/* =========================================================================
 * Display List Recording & Playback
 * ========================================================================= */

typedef struct {
    uint32_t op;
    uint32_t bytes;
} DLHeader;

void dl_record_bytes(I855GLContext* ctx, uint32_t op, const void* payload, uint32_t bytes) {
    GLDisplayList* dl;
    size_t need;
    DLHeader hdr;
    if (!ctx || !ctx->compilingList || !g_lists || ctx->compilingList >= g_listsCap) return;
    dl = &g_lists[ctx->compilingList];
    need = dl->size + sizeof(DLHeader) + bytes;
    if (need > dl->cap) {
        size_t nc = dl->cap ? dl->cap * 2u : 1024u;
        while (nc < need) nc *= 2u;
        {
            unsigned char* p = (unsigned char*)realloc(dl->stream, nc);
            if (!p) return;
            dl->stream = p;
            dl->cap = nc;
        }
    }
    hdr.op = op;
    hdr.bytes = bytes;
    memcpy(dl->stream + dl->size, &hdr, sizeof(hdr));
    dl->size += sizeof(hdr);
    if (bytes > 0 && payload) {
        memcpy(dl->stream + dl->size, payload, bytes);
        dl->size += bytes;
    }
}

void dl_free_all(void) {
    uint32_t i;
    if (g_lists) {
        for (i = 0; i < g_listsCap; ++i) {
            if (g_lists[i].stream) {
                free(g_lists[i].stream);
                g_lists[i].stream = NULL;
            }
        }
        free(g_lists);
        g_lists = NULL;
    }
    g_listsCap = 0;
    g_nextListHint = 1;
}

static __forceinline uint32_t api_pack_bgra_f(float r, float g, float b, float a) {
    int ir = (int)(r * 255.0f + 0.5f);
    int ig = (int)(g * 255.0f + 0.5f);
    int ib = (int)(b * 255.0f + 0.5f);
    int ia = (int)(a * 255.0f + 0.5f);
    if (ir < 0) ir = 0; else if (ir > 255) ir = 255;
    if (ig < 0) ig = 0; else if (ig > 255) ig = 255;
    if (ib < 0) ib = 0; else if (ib > 255) ib = 255;
    if (ia < 0) ia = 0; else if (ia > 255) ia = 255;
    return ((uint32_t)ia << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
}

static __forceinline int api_is_finite_f(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return (u & 0x7F800000u) != 0x7F800000u;
}

typedef struct {
    uint32_t mode;
    uint32_t count;
    uint32_t hasColor;
    uint32_t hasBbox;
    float bbox[6];
} DLVertsMeta;

static void dl_record_verts(I855GLContext* ctx, GLenum mode, const GLInputVtx* verts, uint32_t count, uint32_t hasColor) {
    uint32_t payloadBytes = (uint32_t)(sizeof(DLVertsMeta) + count * sizeof(GLInputVtx));
    GLDisplayList* dl;
    size_t need;
    DLHeader hdr;
    DLVertsMeta meta;
    if (!ctx || !ctx->compilingList || !g_lists || ctx->compilingList >= g_listsCap || count == 0) return;
    dl = &g_lists[ctx->compilingList];
    need = dl->size + sizeof(DLHeader) + payloadBytes;
    if (need > dl->cap) {
        size_t nc = dl->cap ? dl->cap * 2u : 4096u;
        while (nc < need) nc *= 2u;
        {
            unsigned char* p = (unsigned char*)realloc(dl->stream, nc);
            if (!p) return;
            dl->stream = p;
            dl->cap = nc;
        }
    }
    hdr.op = DL_OP_DRAW_VERTS;
    hdr.bytes = payloadBytes;
    meta.mode = (uint32_t)mode;
    meta.count = count;
    meta.hasColor = hasColor;
    meta.hasBbox = 0u;
    memset(meta.bbox, 0, sizeof(meta.bbox));
    if (count >= 16u && verts[0].w == 1.0f &&
        api_is_finite_f(verts[0].x) && api_is_finite_f(verts[0].y) && api_is_finite_f(verts[0].z)) {
        float minX = verts[0].x, maxX = verts[0].x;
        float minY = verts[0].y, maxY = verts[0].y;
        float minZ = verts[0].z, maxZ = verts[0].z;
        uint32_t k;
        int ok = 1;
        for (k = 1; k < count; ++k) {
            float vx = verts[k].x, vy = verts[k].y, vz = verts[k].z;
            if (verts[k].w != 1.0f || !api_is_finite_f(vx) || !api_is_finite_f(vy) || !api_is_finite_f(vz)) {
                ok = 0;
                break;
            }
            if (vx < minX) minX = vx; else if (vx > maxX) maxX = vx;
            if (vy < minY) minY = vy; else if (vy > maxY) maxY = vy;
            if (vz < minZ) minZ = vz; else if (vz > maxZ) maxZ = vz;
        }
        if (ok) {
            meta.hasBbox = 1u;
            meta.bbox[0] = minX; meta.bbox[1] = minY; meta.bbox[2] = minZ;
            meta.bbox[3] = maxX; meta.bbox[4] = maxY; meta.bbox[5] = maxZ;
        }
    }
    memcpy(dl->stream + dl->size, &hdr, sizeof(hdr)); dl->size += sizeof(hdr);
    memcpy(dl->stream + dl->size, &meta, sizeof(meta)); dl->size += sizeof(meta);
    memcpy(dl->stream + dl->size, verts, count * sizeof(GLInputVtx)); dl->size += count * sizeof(GLInputVtx);
}

static void dl_record_compact(
    I855GLContext* ctx, GLenum mode, uint32_t count,
    uint32_t hasColor, uint32_t hasTex0,
    const unsigned char* pv, size_t strideV,
    const unsigned char* pc, size_t strideC,
    const unsigned char* pt, size_t strideT0
    )
{
    uint32_t payloadBytes = (uint32_t)(sizeof(DLVertsMeta) + count * sizeof(GLCompactVtx));
    GLDisplayList* dl;
    size_t need;
    DLHeader hdr;
    DLVertsMeta meta;
    GLCompactVtx* dst;
    uint32_t ccBgra = ctx->curColorBgra;
    float cu0 = ctx->curTexCoord[0][0], cv0 = ctx->curTexCoord[0][1];
    float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f, minZ = 0.0f, maxZ = 0.0f;
    int bboxOk = (count >= 16u) ? 1 : 0;
    uint32_t k;

    if (!ctx || !ctx->compilingList || !g_lists || ctx->compilingList >= g_listsCap || count == 0) return;
    dl = &g_lists[ctx->compilingList];
    need = dl->size + sizeof(DLHeader) + payloadBytes;
    if (need > dl->cap) {
        size_t nc = dl->cap ? dl->cap * 2u : 4096u;
        while (nc < need) nc *= 2u;
        {
            unsigned char* p = (unsigned char*)realloc(dl->stream, nc);
            if (!p) return;
            dl->stream = p;
            dl->cap = nc;
        }
    }

    hdr.op = DL_OP_DRAW_COMPACT;
    hdr.bytes = payloadBytes;
    meta.mode = (uint32_t)mode;
    meta.count = count;
    meta.hasColor = (hasColor ? 1u : 0u) | (hasTex0 ? 2u : 0u);
    meta.hasBbox = 0u;
    memset(meta.bbox, 0, sizeof(meta.bbox));

    memcpy(dl->stream + dl->size, &hdr, sizeof(hdr));
    dst = (GLCompactVtx*)(dl->stream + dl->size + sizeof(DLHeader) + sizeof(DLVertsMeta));

    for (k = 0; k < count; ++k) {
        const float* vf = (const float*)pv;
        float vx = vf[0], vy = vf[1], vz = vf[2];
        dst[k].x = vx;
        dst[k].y = vy;
        dst[k].z = vz;
        if (bboxOk) {
            if (!api_is_finite_f(vx) || !api_is_finite_f(vy) || !api_is_finite_f(vz)) {
                bboxOk = 0;
            } else if (k == 0u) {
                minX = maxX = vx;
                minY = maxY = vy;
                minZ = maxZ = vz;
            } else {
                if (vx < minX) minX = vx; else if (vx > maxX) maxX = vx;
                if (vy < minY) minY = vy; else if (vy > maxY) maxY = vy;
                if (vz < minZ) minZ = vz; else if (vz > maxZ) maxZ = vz;
            }
        }
        if (pc) {
            dst[k].bgra = ((uint32_t)pc[3] << 24) | ((uint32_t)pc[0] << 16) | ((uint32_t)pc[1] << 8) | (uint32_t)pc[2];
            pc += strideC;
        } else {
            dst[k].bgra = ccBgra;
        }
        if (pt) {
            const float* tf = (const float*)pt;
            dst[k].u = tf[0];
            dst[k].v = tf[1];
            pt += strideT0;
        } else {
            dst[k].u = cu0;
            dst[k].v = cv0;
        }
        pv += strideV;
    }

    if (bboxOk) {
        meta.hasBbox = 1u;
        meta.bbox[0] = minX; meta.bbox[1] = minY; meta.bbox[2] = minZ;
        meta.bbox[3] = maxX; meta.bbox[4] = maxY; meta.bbox[5] = maxZ;
    }
    memcpy(dl->stream + dl->size + sizeof(DLHeader), &meta, sizeof(meta));
    dl->size += sizeof(DLHeader) + payloadBytes;
}

/* Forward declarations for display-list playback */
void APIENTRY glBindTexture(GLenum target, GLuint texture);
void APIENTRY glEnable(GLenum cap);
void APIENTRY glDisable(GLenum cap);
void APIENTRY glPushMatrix(void);
void APIENTRY glPopMatrix(void);
void APIENTRY glLoadIdentity(void);
void APIENTRY glLoadMatrixf(const GLfloat* m);
void APIENTRY glMultMatrixf(const GLfloat* m);
void APIENTRY glTranslatef(GLfloat x, GLfloat y, GLfloat z);
void APIENTRY glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z);
void APIENTRY glScalef(GLfloat x, GLfloat y, GLfloat z);
void APIENTRY glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void APIENTRY glNormal3f(GLfloat nx, GLfloat ny, GLfloat nz);
void APIENTRY glTexCoord2f(GLfloat s, GLfloat t);
void APIENTRY glBlendFunc(GLenum sfactor, GLenum dfactor);
void APIENTRY glAlphaFunc(GLenum func, GLclampf ref);
void APIENTRY glDepthFunc(GLenum func);
void APIENTRY glDepthMask(GLboolean flag);
void APIENTRY glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
void APIENTRY glShadeModel(GLenum mode);
void APIENTRY glCullFace(GLenum mode);
void APIENTRY glFrontFace(GLenum mode);
void APIENTRY glMatrixMode(GLenum mode);
void APIENTRY glCallList(GLuint list);
void APIENTRY glTexEnvi(GLenum target, GLenum pname, GLint param);
void APIENTRY glTexEnvfv(GLenum target, GLenum pname, const GLfloat* params);
void APIENTRY glFogi(GLenum pname, GLint param);
void APIENTRY glFogf(GLenum pname, GLfloat param);
void APIENTRY glFogfv(GLenum pname, const GLfloat* params);
void APIENTRY glPushAttrib(GLbitfield mask);
void APIENTRY glPopAttrib(void);
void APIENTRY glLineWidth(GLfloat width);
void APIENTRY glPolygonOffset(GLfloat factor, GLfloat units);

/* =========================================================================
 * Helper: Active matrix pointer
 * ========================================================================= */

static float* current_matrix(I855GLContext* ctx) {
    switch (ctx->matrixMode) {
    case GL_PROJECTION: return ctx->pjStack[ctx->pjTop];
    case GL_TEXTURE:    return ctx->txStack[ctx->activeTexUnit][ctx->txTop[ctx->activeTexUnit]];
    case GL_MODELVIEW:
    default:            return ctx->mvStack[ctx->mvTop];
    }
}

/* =========================================================================
 * Matrix Stack Operations
 * ========================================================================= */

void APIENTRY glMatrixMode(GLenum mode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_MATRIX_MODE, &mode, sizeof(mode));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (mode == GL_MODELVIEW || mode == GL_PROJECTION || mode == GL_TEXTURE) {
        ctx->matrixMode = mode;
    }
}

void APIENTRY glPushMatrix(void) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_PUSH_MATRIX, NULL, 0);
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (ctx->matrixMode == GL_MODELVIEW) {
        if (ctx->mvTop + 1 < I855GL_MV_STACK_DEPTH) {
            memcpy(ctx->mvStack[ctx->mvTop + 1], ctx->mvStack[ctx->mvTop], 16 * sizeof(float));
            ctx->mvTop++;
        } else ctx->lastError = GL_STACK_OVERFLOW;
    } else if (ctx->matrixMode == GL_PROJECTION) {
        if (ctx->pjTop + 1 < I855GL_PJ_STACK_DEPTH) {
            memcpy(ctx->pjStack[ctx->pjTop + 1], ctx->pjStack[ctx->pjTop], 16 * sizeof(float));
            ctx->pjTop++;
        } else ctx->lastError = GL_STACK_OVERFLOW;
    } else if (ctx->matrixMode == GL_TEXTURE) {
        int u = ctx->activeTexUnit;
        if (ctx->txTop[u] + 1 < I855GL_TX_STACK_DEPTH) {
            memcpy(ctx->txStack[u][ctx->txTop[u] + 1], ctx->txStack[u][ctx->txTop[u]], 16 * sizeof(float));
            ctx->txTop[u]++;
        } else ctx->lastError = GL_STACK_OVERFLOW;
    }
}

void APIENTRY glPopMatrix(void) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_POP_MATRIX, NULL, 0);
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (ctx->matrixMode == GL_MODELVIEW) {
        if (ctx->mvTop > 0) { ctx->mvTop--; ctx->mvpDirty = 1; }
        else ctx->lastError = GL_STACK_UNDERFLOW;
    } else if (ctx->matrixMode == GL_PROJECTION) {
        if (ctx->pjTop > 0) { ctx->pjTop--; ctx->mvpDirty = 1; }
        else ctx->lastError = GL_STACK_UNDERFLOW;
    } else if (ctx->matrixMode == GL_TEXTURE) {
        int u = ctx->activeTexUnit;
        if (ctx->txTop[u] > 0) ctx->txTop[u]--;
        else ctx->lastError = GL_STACK_UNDERFLOW;
    }
}

void APIENTRY glLoadIdentity(void) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_LOAD_IDENTITY, NULL, 0);
        if (ctx->compileMode == GL_COMPILE) return;
    }
    mat4_identity(current_matrix(ctx));
    if (ctx->matrixMode != GL_TEXTURE) ctx->mvpDirty = 1;
}

void APIENTRY glLoadMatrixf(const GLfloat* m) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || !m) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_LOAD_MATRIX, m, 16 * sizeof(float));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    memcpy(current_matrix(ctx), m, 16 * sizeof(float));
    if (ctx->matrixMode != GL_TEXTURE) ctx->mvpDirty = 1;
}

void APIENTRY glLoadMatrixd(const GLdouble* m) {
    float mf[16];
    int i;
    if (!m) return;
    for (i = 0; i < 16; ++i) mf[i] = (float)m[i];
    glLoadMatrixf(mf);
}

void APIENTRY glMultMatrixf(const GLfloat* m) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || !m) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_MULT_MATRIX, m, 16 * sizeof(float));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    mat4_mul(current_matrix(ctx), current_matrix(ctx), m);
    if (ctx->matrixMode != GL_TEXTURE) ctx->mvpDirty = 1;
}

void APIENTRY glMultMatrixd(const GLdouble* m) {
    float mf[16];
    int i;
    if (!m) return;
    for (i = 0; i < 16; ++i) mf[i] = (float)m[i];
    glMultMatrixf(mf);
}

void APIENTRY glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    I855GLContext* ctx = i855gl_ctx();
    float* m;
    if (!ctx) return;
    if (ctx->compilingList) {
        float v[3] = { x, y, z };
        dl_record_bytes(ctx, DL_OP_TRANSLATE, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    m = current_matrix(ctx);
    m[12] += m[0] * x + m[4] * y + m[8]  * z;
    m[13] += m[1] * x + m[5] * y + m[9]  * z;
    m[14] += m[2] * x + m[6] * y + m[10] * z;
    m[15] += m[3] * x + m[7] * y + m[11] * z;
    if (ctx->matrixMode != GL_TEXTURE) ctx->mvpDirty = 1;
}

void APIENTRY glTranslated(GLdouble x, GLdouble y, GLdouble z) {
    glTranslatef((float)x, (float)y, (float)z);
}

void APIENTRY glScalef(GLfloat x, GLfloat y, GLfloat z) {
    I855GLContext* ctx = i855gl_ctx();
    float* m;
    if (!ctx) return;
    if (ctx->compilingList) {
        float v[3] = { x, y, z };
        dl_record_bytes(ctx, DL_OP_SCALE, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    m = current_matrix(ctx);
    m[0] *= x; m[1] *= x; m[2]  *= x; m[3]  *= x;
    m[4] *= y; m[5] *= y; m[6]  *= y; m[7]  *= y;
    m[8] *= z; m[9] *= z; m[10] *= z; m[11] *= z;
    if (ctx->matrixMode != GL_TEXTURE) ctx->mvpDirty = 1;
}

void APIENTRY glScaled(GLdouble x, GLdouble y, GLdouble z) {
    glScalef((float)x, (float)y, (float)z);
}

void APIENTRY glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
    I855GLContext* ctx = i855gl_ctx();
    float rad, c, s, omc, len;
    float r[16];
    if (!ctx) return;
    if (ctx->compilingList) {
        float v[4] = { angle, x, y, z };
        dl_record_bytes(ctx, DL_OP_ROTATE, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    len = sqrtf(x * x + y * y + z * z);
    if (len < 1e-6f) return;
    x /= len; y /= len; z /= len;
    rad = angle * (float)(M_PI / 180.0);
    c = cosf(rad);
    s = sinf(rad);
    omc = 1.0f - c;
    mat4_identity(r);
    r[0]  = x * x * omc + c;     r[4] = x * y * omc - z * s; r[8]  = x * z * omc + y * s;
    r[1]  = y * x * omc + z * s; r[5] = y * y * omc + c;     r[9]  = y * z * omc - x * s;
    r[2]  = x * z * omc - y * s; r[6] = y * z * omc + x * s; r[10] = z * z * omc + c;
    mat4_mul(current_matrix(ctx), current_matrix(ctx), r);
    if (ctx->matrixMode != GL_TEXTURE) ctx->mvpDirty = 1;
}

void APIENTRY glRotated(GLdouble angle, GLdouble x, GLdouble y, GLdouble z) {
    glRotatef((float)angle, (float)x, (float)y, (float)z);
}

void APIENTRY glOrtho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar) {
    float m[16];
    if (right == left || top == bottom || zFar == zNear) return;
    memset(m, 0, sizeof(m));
    m[0]  = (float)(2.0 / (right - left));
    m[5]  = (float)(2.0 / (top - bottom));
    m[10] = (float)(-2.0 / (zFar - zNear));
    m[12] = (float)(-(right + left) / (right - left));
    m[13] = (float)(-(top + bottom) / (top - bottom));
    m[14] = (float)(-(zFar + zNear) / (zFar - zNear));
    m[15] = 1.0f;
    glMultMatrixf(m);
}

void APIENTRY glFrustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar) {
    float m[16];
    if (right == left || top == bottom || zFar == zNear || zNear <= 0.0 || zFar <= 0.0) return;
    memset(m, 0, sizeof(m));
    m[0]  = (float)((2.0 * zNear) / (right - left));
    m[5]  = (float)((2.0 * zNear) / (top - bottom));
    m[8]  = (float)((right + left) / (right - left));
    m[9]  = (float)((top + bottom) / (top - bottom));
    m[10] = (float)(-(zFar + zNear) / (zFar - zNear));
    m[11] = -1.0f;
    m[14] = (float)(-(2.0 * zFar * zNear) / (zFar - zNear));
    glMultMatrixf(m);
}

/* =========================================================================
 * Viewport, Scissor, Clear, DepthRange
 * ========================================================================= */

void APIENTRY glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (width < 0 || height < 0) return;
    ctx->vpX = x; ctx->vpY = y; ctx->vpW = width; ctx->vpH = height;
    /* Ensure FB is large enough if window grew before first SwapBuffers */
    if (x == 0 && y == 0 && width >= 16 && height >= 16 && (width > ctx->fbWidth || height > ctx->fbHeight)) {
        hw_ensure_fb(ctx, width, height);
    }
}

void APIENTRY glDepthRange(GLclampd zNear, GLclampd zFar) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (zNear < 0.0) zNear = 0.0; if (zNear > 1.0) zNear = 1.0;
    if (zFar  < 0.0) zFar  = 0.0; if (zFar  > 1.0) zFar  = 1.0;
    ctx->depthNear = (float)zNear;
    ctx->depthFar  = (float)zFar;
}

void APIENTRY glScissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->scX = x; ctx->scY = y; ctx->scW = width; ctx->scH = height;
    ctx->hwStateDirty = 1;
}

void APIENTRY glClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->clearColor[0] = r; ctx->clearColor[1] = g; ctx->clearColor[2] = b; ctx->clearColor[3] = a;
}

void APIENTRY glClearDepth(GLclampd depth) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->clearDepth = depth;
}

void APIENTRY glClear(GLbitfield mask) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    hw_clear(ctx, mask);
}

/* =========================================================================
 * Render State
 * ========================================================================= */

static void set_cap(I855GLContext* ctx, GLenum cap, int val) {
    switch (cap) {
    case GL_DEPTH_TEST:          if (ctx->depthTest == val) return; ctx->depthTest = val; break;
    case GL_BLEND:               if (ctx->blend == val) return; ctx->blend = val; break;
    case GL_ALPHA_TEST:          if (ctx->alphaTest == val) return; ctx->alphaTest = val; break;
    case GL_CULL_FACE:           ctx->cullFace = val; return;
    case GL_FOG:                 if (ctx->fog == val) return; ctx->fog = val; break;
    case GL_SCISSOR_TEST:        if (ctx->scissorTest == val) return; ctx->scissorTest = val; break;
    case GL_COLOR_LOGIC_OP:      if (ctx->logicOpEnabled == val) return; ctx->logicOpEnabled = val; break;
    case GL_DITHER:              if (ctx->dither == val) return; ctx->dither = val; break;
    case GL_LINE_SMOOTH:         if (ctx->lineSmooth == val) return; ctx->lineSmooth = val; break;
    case GL_POLYGON_OFFSET_FILL: if (ctx->polyOffsetFill == val) return; ctx->polyOffsetFill = val; break;
    case GL_TEXTURE_2D:          if (ctx->texUnits[ctx->activeTexUnit].enabled == val) return; ctx->texUnits[ctx->activeTexUnit].enabled = val; break;
    case GL_LIGHTING:            ctx->lighting = val; return;
    case GL_COLOR_MATERIAL:      ctx->colorMaterial = val; return;
    case GL_NORMALIZE:           ctx->normalize = val; return;
    case GL_RESCALE_NORMAL:      ctx->rescaleNormal = val; return;
    default:
        if (cap >= GL_LIGHT0 && cap < GL_LIGHT0 + I855GL_MAX_LIGHTS) {
            ctx->lights[cap - GL_LIGHT0].enabled = val;
            return;
        }
        return;
    }
    ctx->hwStateDirty = 1;
}

void APIENTRY glEnable(GLenum cap) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_ENABLE, &cap, sizeof(cap));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    set_cap(ctx, cap, 1);
}

void APIENTRY glDisable(GLenum cap) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_DISABLE, &cap, sizeof(cap));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    set_cap(ctx, cap, 0);
}

GLboolean APIENTRY glIsEnabled(GLenum cap) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return GL_FALSE;
    switch (cap) {
    case GL_DEPTH_TEST:          return (GLboolean)ctx->depthTest;
    case GL_BLEND:               return (GLboolean)ctx->blend;
    case GL_ALPHA_TEST:          return (GLboolean)ctx->alphaTest;
    case GL_CULL_FACE:           return (GLboolean)ctx->cullFace;
    case GL_FOG:                 return (GLboolean)ctx->fog;
    case GL_SCISSOR_TEST:        return (GLboolean)ctx->scissorTest;
    case GL_COLOR_LOGIC_OP:      return (GLboolean)ctx->logicOpEnabled;
    case GL_DITHER:              return (GLboolean)ctx->dither;
    case GL_TEXTURE_2D:          return (GLboolean)ctx->texUnits[ctx->activeTexUnit].enabled;
    case GL_LIGHTING:            return (GLboolean)ctx->lighting;
    case GL_COLOR_MATERIAL:      return (GLboolean)ctx->colorMaterial;
    case GL_NORMALIZE:           return (GLboolean)ctx->normalize;
    case GL_RESCALE_NORMAL:      return (GLboolean)ctx->rescaleNormal;
    default:
        if (cap >= GL_LIGHT0 && cap < GL_LIGHT0 + I855GL_MAX_LIGHTS) {
            return (GLboolean)ctx->lights[cap - GL_LIGHT0].enabled;
        }
        return GL_FALSE;
    }
}

void APIENTRY glDepthFunc(GLenum func) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_DEPTH_FUNC, &func, sizeof(func));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->depthFunc = func;
    ctx->hwStateDirty = 1;
}

void APIENTRY glDepthMask(GLboolean flag) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        uint32_t v = flag ? 1u : 0u;
        dl_record_bytes(ctx, DL_OP_DEPTH_MASK, &v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->depthMask = flag ? 1 : 0;
    ctx->hwStateDirty = 1;
}

void APIENTRY glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        uint8_t m[4] = { r ? 1 : 0, g ? 1 : 0, b ? 1 : 0, a ? 1 : 0 };
        dl_record_bytes(ctx, DL_OP_COLOR_MASK, m, sizeof(m));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->colorMask[0] = r ? 1 : 0;
    ctx->colorMask[1] = g ? 1 : 0;
    ctx->colorMask[2] = b ? 1 : 0;
    ctx->colorMask[3] = a ? 1 : 0;
    ctx->hwStateDirty = 1;
}

void APIENTRY glBlendFunc(GLenum sfactor, GLenum dfactor) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        GLenum v[2] = { sfactor, dfactor };
        dl_record_bytes(ctx, DL_OP_BLEND_FUNC, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->blendSrcRgb = ctx->blendSrcA = sfactor;
    ctx->blendDstRgb = ctx->blendDstA = dfactor;
    ctx->hwStateDirty = 1;
}

void APIENTRY glBlendFuncSeparateEXT(GLenum sRgb, GLenum dRgb, GLenum sA, GLenum dA) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->blendSrcRgb = sRgb; ctx->blendDstRgb = dRgb;
    ctx->blendSrcA   = sA;   ctx->blendDstA   = dA;
    ctx->hwStateDirty = 1;
}

void APIENTRY glAlphaFunc(GLenum func, GLclampf ref) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        struct { GLenum f; float r; } p = { func, ref };
        dl_record_bytes(ctx, DL_OP_ALPHA_FUNC, &p, sizeof(p));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->alphaFunc = func;
    ctx->alphaRef  = ref;
    ctx->hwStateDirty = 1;
}

void APIENTRY glCullFace(GLenum mode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_CULL_FACE, &mode, sizeof(mode));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->cullMode = mode;
}

void APIENTRY glFrontFace(GLenum mode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_FRONT_FACE, &mode, sizeof(mode));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->frontFace = mode;
}

void APIENTRY glShadeModel(GLenum mode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_SHADE_MODEL, &mode, sizeof(mode));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->shadeModel = mode;
    ctx->hwStateDirty = 1;
}

void APIENTRY glLogicOp(GLenum opcode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->logicOp = opcode;
    ctx->hwStateDirty = 1;
}

void APIENTRY glLineWidth(GLfloat width) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_LINE_WIDTH, &width, sizeof(width));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->lineWidth = (width > 0.0f) ? width : 1.0f;
    ctx->hwStateDirty = 1;
}

void APIENTRY glPointSize(GLfloat size) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->pointSize = (size > 0.0f) ? size : 1.0f;
    ctx->hwStateDirty = 1;
}

void APIENTRY glPolygonOffset(GLfloat factor, GLfloat units) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        float v[2] = { factor, units };
        dl_record_bytes(ctx, DL_OP_POLYGON_OFFSET, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->polyOffsetFactor = factor;
    ctx->polyOffsetUnits  = units;
    ctx->hwStateDirty = 1;
}

void APIENTRY glPolygonMode(GLenum face, GLenum mode) { (void)face; (void)mode; }
void APIENTRY glHint(GLenum target, GLenum mode) { (void)target; (void)mode; }
void APIENTRY glStencilFunc(GLenum func, GLint ref, GLuint mask) { (void)func; (void)ref; (void)mask; }
void APIENTRY glStencilOp(GLenum fail, GLenum zfail, GLenum zpass) { (void)fail; (void)zfail; (void)zpass; }
void APIENTRY glStencilMask(GLuint mask) { (void)mask; }
void APIENTRY glClearStencil(GLint s) { (void)s; }

/* =========================================================================
 * Fog & Lighting
 * ========================================================================= */

void APIENTRY glFogi(GLenum pname, GLint param) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        struct { GLenum p; GLint v; } d = { pname, param };
        dl_record_bytes(ctx, DL_OP_FOG_I, &d, sizeof(d));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (pname == GL_FOG_MODE) ctx->fogMode = (GLenum)param;
    else if (pname == GL_FOG_DENSITY) ctx->fogDensity = (float)param;
    else if (pname == GL_FOG_START) ctx->fogStart = (float)param;
    else if (pname == GL_FOG_END) ctx->fogEnd = (float)param;
}

void APIENTRY glFogf(GLenum pname, GLfloat param) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        struct { GLenum p; float v; } d = { pname, param };
        dl_record_bytes(ctx, DL_OP_FOG_F, &d, sizeof(d));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (pname == GL_FOG_MODE) ctx->fogMode = (GLenum)(int)param;
    else if (pname == GL_FOG_DENSITY) ctx->fogDensity = param;
    else if (pname == GL_FOG_START) ctx->fogStart = param;
    else if (pname == GL_FOG_END) ctx->fogEnd = param;
}

void APIENTRY glFogfv(GLenum pname, const GLfloat* params) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || !params) return;
    if (ctx->compilingList) {
        struct { GLenum p; float v[4]; } d;
        d.p = pname;
        if (pname == GL_FOG_COLOR) memcpy(d.v, params, 16);
        else { d.v[0] = params[0]; d.v[1] = d.v[2] = d.v[3] = 0.0f; }
        dl_record_bytes(ctx, DL_OP_FOG_FV, &d, sizeof(d));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (pname == GL_FOG_COLOR) {
        memcpy(ctx->fogColor, params, 4 * sizeof(float));
        ctx->hwStateDirty = 1;
    } else {
        glFogf(pname, params[0]);
    }
}

void APIENTRY glFogiv(GLenum pname, const GLint* params) {
    if (!params) return;
    if (pname == GL_FOG_COLOR) {
        float c[4] = { (float)params[0] / 2147483647.0f, (float)params[1] / 2147483647.0f,
                       (float)params[2] / 2147483647.0f, (float)params[3] / 2147483647.0f };
        glFogfv(pname, c);
    } else glFogi(pname, params[0]);
}

void APIENTRY glLightfv(GLenum light, GLenum pname, const GLfloat* params) {
    I855GLContext* ctx = i855gl_ctx();
    int idx;
    if (!ctx || !params) return;
    idx = (int)(light - GL_LIGHT0);
    if (idx < 0 || idx >= I855GL_MAX_LIGHTS) return;
    if (pname == GL_AMBIENT)  memcpy(ctx->lights[idx].ambient,  params, 16);
    else if (pname == GL_DIFFUSE)  memcpy(ctx->lights[idx].diffuse,  params, 16);
    else if (pname == GL_SPECULAR) memcpy(ctx->lights[idx].specular, params, 16);
    else if (pname == GL_POSITION) {
        /* OpenGL spec: transform light position by current MODELVIEW matrix immediately! */
        const float* mv = ctx->mvStack[ctx->mvTop];
        float x = params[0], y = params[1], z = params[2], w = params[3];
        ctx->lights[idx].position[0] = mv[0]*x + mv[4]*y + mv[8]*z  + mv[12]*w;
        ctx->lights[idx].position[1] = mv[1]*x + mv[5]*y + mv[9]*z  + mv[13]*w;
        ctx->lights[idx].position[2] = mv[2]*x + mv[6]*y + mv[10]*z + mv[14]*w;
        ctx->lights[idx].position[3] = mv[3]*x + mv[7]*y + mv[11]*z + mv[15]*w;
    }
}

void APIENTRY glLightf(GLenum light, GLenum pname, GLfloat param) { (void)light; (void)pname; (void)param; }
void APIENTRY glLighti(GLenum light, GLenum pname, GLint param) { (void)light; (void)pname; (void)param; }
void APIENTRY glLightModelfv(GLenum pname, const GLfloat* params) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || !params) return;
    if (pname == GL_LIGHT_MODEL_AMBIENT) memcpy(ctx->lightModelAmbient, params, 16);
}
void APIENTRY glLightModelf(GLenum pname, GLfloat param) { (void)pname; (void)param; }
void APIENTRY glLightModeli(GLenum pname, GLint param) { (void)pname; (void)param; }

void APIENTRY glMaterialfv(GLenum face, GLenum pname, const GLfloat* params) {
    I855GLContext* ctx = i855gl_ctx();
    (void)face;
    if (!ctx || !params) return;
    if (pname == GL_AMBIENT) memcpy(ctx->matAmbient, params, 16);
    else if (pname == GL_DIFFUSE) memcpy(ctx->matDiffuse, params, 16);
    else if (pname == GL_AMBIENT_AND_DIFFUSE) { memcpy(ctx->matAmbient, params, 16); memcpy(ctx->matDiffuse, params, 16); }
    else if (pname == GL_SPECULAR) memcpy(ctx->matSpecular, params, 16);
    else if (pname == GL_EMISSION) memcpy(ctx->matEmission, params, 16);
    else if (pname == GL_SHININESS) ctx->matShininess = params[0];
}
void APIENTRY glMaterialf(GLenum face, GLenum pname, GLfloat param) {
    I855GLContext* ctx = i855gl_ctx();
    (void)face;
    if (ctx && pname == GL_SHININESS) ctx->matShininess = param;
}
void APIENTRY glColorMaterial(GLenum face, GLenum mode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->colorMatFace = face;
    ctx->colorMatMode = mode;
}

/* =========================================================================
 * Textures
 * ========================================================================= */

void APIENTRY glPixelStorei(GLenum pname, GLint param) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (pname == GL_UNPACK_ALIGNMENT) ctx->unpackAlignment = (param > 0) ? param : 4;
    else if (pname == GL_UNPACK_ROW_LENGTH) ctx->unpackRowLength = (param >= 0) ? param : 0;
    else if (pname == GL_UNPACK_SKIP_ROWS) ctx->unpackSkipRows = (param >= 0) ? param : 0;
    else if (pname == GL_UNPACK_SKIP_PIXELS) ctx->unpackSkipPixels = (param >= 0) ? param : 0;
    else if (pname == GL_PACK_ALIGNMENT) ctx->packAlignment = (param > 0) ? param : 4;
}

void APIENTRY glActiveTextureARB(GLenum texture) {
    I855GLContext* ctx = i855gl_ctx();
    int u;
    if (!ctx) return;
    u = (int)(texture - GL_TEXTURE0);
    if (u >= 0 && u < I855GL_MAX_TEX_UNITS) ctx->activeTexUnit = u;
}

void APIENTRY glClientActiveTextureARB(GLenum texture) {
    I855GLContext* ctx = i855gl_ctx();
    int u;
    if (!ctx) return;
    u = (int)(texture - GL_TEXTURE0);
    if (u >= 0 && u < I855GL_MAX_TEX_UNITS) ctx->clientActiveTexUnit = u;
}

void APIENTRY glGenTextures(GLsizei n, GLuint* textures) {
    int i, id = 1;
    if (!textures || n <= 0) return;
    for (i = 0; i < n; ++i) {
        textures[i] = 0;
        while (id < I855GL_MAX_TEXTURES && g_textures[id].used) id++;
        if (id < I855GL_MAX_TEXTURES) {
            GLTexObj* t = &g_textures[id];
            memset(t, 0, sizeof(*t));
            t->used = 1;
            t->minFilter = GL_LINEAR;
            t->magFilter = GL_LINEAR;
            t->wrapS = GL_REPEAT;
            t->wrapT = GL_REPEAT;
            textures[i] = (GLuint)id++;
        }
    }
}

void APIENTRY glDeleteTextures(GLsizei n, const GLuint* textures) {
    I855GLContext* ctx = i855gl_ctx();
    int i;
    if (!textures || n <= 0) return;
    for (i = 0; i < n; ++i) {
        GLuint id = textures[i];
        if (id > 0 && id < I855GL_MAX_TEXTURES && g_textures[id].used) {
            hw_free_tex_bo(ctx, &g_textures[id]);
            if (g_textures[id].pixels) {
                free(g_textures[id].pixels);
                g_textures[id].pixels = NULL;
            }
            memset(&g_textures[id], 0, sizeof(g_textures[id]));
            if (ctx) {
                if (ctx->texUnits[0].boundTex == id) ctx->texUnits[0].boundTex = 0;
                if (ctx->texUnits[1].boundTex == id) ctx->texUnits[1].boundTex = 0;
                ctx->hwStateDirty = 1;
            }
        }
    }
}

GLboolean APIENTRY glIsTexture(GLuint texture) {
    return (texture > 0 && texture < I855GL_MAX_TEXTURES && g_textures[texture].used) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBindTexture(GLenum target, GLuint texture) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList) {
        struct { GLenum t; GLuint id; } d = { target, texture };
        dl_record_bytes(ctx, DL_OP_BIND_TEX, &d, sizeof(d));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (target != GL_TEXTURE_2D) return;
    if (texture >= I855GL_MAX_TEXTURES) return;
    if (texture > 0 && !g_textures[texture].used) {
        GLTexObj* t = &g_textures[texture];
        memset(t, 0, sizeof(*t));
        t->used = 1;
        t->minFilter = GL_LINEAR;
        t->magFilter = GL_LINEAR;
        t->wrapS = GL_REPEAT;
        t->wrapT = GL_REPEAT;
    }
    if (ctx->texUnits[ctx->activeTexUnit].boundTex != texture) {
        ctx->texUnits[ctx->activeTexUnit].boundTex = texture;
        ctx->hwStateDirty = 1;
    }
}

void APIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param) {
    I855GLContext* ctx = i855gl_ctx();
    GLuint id;
    if (!ctx || target != GL_TEXTURE_2D) return;
    id = ctx->texUnits[ctx->activeTexUnit].boundTex;
    if (id >= I855GL_MAX_TEXTURES) return;
    if (!g_textures[id].used) { g_textures[id].used = 1; g_textures[id].minFilter = GL_LINEAR; g_textures[id].magFilter = GL_LINEAR; g_textures[id].wrapS = GL_REPEAT; g_textures[id].wrapT = GL_REPEAT; }
    if (pname == GL_TEXTURE_MIN_FILTER) g_textures[id].minFilter = (GLenum)param;
    else if (pname == GL_TEXTURE_MAG_FILTER) g_textures[id].magFilter = (GLenum)param;
    else if (pname == GL_TEXTURE_WRAP_S) g_textures[id].wrapS = (GLenum)param;
    else if (pname == GL_TEXTURE_WRAP_T) g_textures[id].wrapT = (GLenum)param;
    ctx->hwStateDirty = 1;
}

void APIENTRY glTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    glTexParameteri(target, pname, (GLint)param);
}

void APIENTRY glTexEnvi(GLenum target, GLenum pname, GLint param) {
    I855GLContext* ctx = i855gl_ctx();
    int u;
    if (!ctx) return;
    if (ctx->compilingList) {
        struct { GLenum t, p; GLint v; } d = { target, pname, param };
        dl_record_bytes(ctx, DL_OP_TEX_ENV_I, &d, sizeof(d));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (target != GL_TEXTURE_ENV) return;
    u = ctx->activeTexUnit;
    if (pname == GL_TEXTURE_ENV_MODE) ctx->texUnits[u].envMode = (GLenum)param;
    else if (pname == GL_COMBINE_RGB) ctx->texUnits[u].combineRgb = (GLenum)param;
    else if (pname == GL_COMBINE_ALPHA) ctx->texUnits[u].combineAlpha = (GLenum)param;
    else if (pname >= GL_SOURCE0_RGB && pname <= GL_SOURCE2_RGB) ctx->texUnits[u].srcRgb[pname - GL_SOURCE0_RGB] = (GLenum)param;
    else if (pname >= GL_OPERAND0_RGB && pname <= GL_OPERAND2_RGB) ctx->texUnits[u].opRgb[pname - GL_OPERAND0_RGB] = (GLenum)param;
    ctx->hwStateDirty = 1;
}

void APIENTRY glTexEnvf(GLenum target, GLenum pname, GLfloat param) {
    glTexEnvi(target, pname, (GLint)param);
}

void APIENTRY glTexEnvfv(GLenum target, GLenum pname, const GLfloat* params) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || !params) return;
    if (ctx->compilingList) {
        struct { GLenum t, p; float v[4]; } d;
        d.t = target; d.p = pname;
        if (pname == GL_TEXTURE_ENV_COLOR) memcpy(d.v, params, 16);
        else { d.v[0] = params[0]; d.v[1] = d.v[2] = d.v[3] = 0.0f; }
        dl_record_bytes(ctx, DL_OP_TEX_ENV_FV, &d, sizeof(d));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (target == GL_TEXTURE_ENV && pname == GL_TEXTURE_ENV_COLOR) {
        memcpy(ctx->texUnits[ctx->activeTexUnit].envColor, params, 16);
        ctx->hwStateDirty = 1;
    } else {
        glTexEnvf(target, pname, params[0]);
    }
}

static void convert_tex_rect(
    I855GLContext* ctx,
    GLTexObj* tex,
    int xoff, int yoff, int w, int h,
    GLenum format, GLenum type, const void* pixels
    )
{
    int srcBpp = 4, rowLen, rowStride, y, x;
    const unsigned char* srcBase = (const unsigned char*)pixels;
    if (!pixels || !tex->pixels) return;

    switch (format) {
    case GL_RGB: case GL_BGR:             srcBpp = 3; break;
    case GL_RGBA: case GL_BGRA:           srcBpp = 4; break;
    case GL_LUMINANCE_ALPHA:              srcBpp = 2; break;
    case GL_ALPHA: case GL_LUMINANCE:     srcBpp = 1; break;
    default:                              srcBpp = 4; break;
    }
    if (type == GL_UNSIGNED_INT_8_8_8_8 || type == GL_UNSIGNED_INT_8_8_8_8_REV) srcBpp = 4;

    rowLen = (ctx->unpackRowLength > 0) ? ctx->unpackRowLength : w;
    rowStride = ((rowLen * srcBpp) + (ctx->unpackAlignment - 1)) & ~(ctx->unpackAlignment - 1);
    srcBase += (size_t)ctx->unpackSkipRows * (size_t)rowStride + (size_t)ctx->unpackSkipPixels * (size_t)srcBpp;

    for (y = 0; y < h; ++y) {
        int dy = yoff + y;
        const unsigned char* sr = srcBase + (size_t)y * (size_t)rowStride;
        uint32_t* dr;
        if (dy < 0 || (uint32_t)dy >= tex->height) continue;
        dr = (uint32_t*)((unsigned char*)tex->pixels + (size_t)dy * tex->pitch);

        for (x = 0; x < w; ++x) {
            int dx = xoff + x;
            unsigned char r = 255, g = 255, b = 255, a = 255;
            if (dx < 0 || (uint32_t)dx >= tex->width) continue;
            if (format == GL_RGBA) {
                if (type == GL_UNSIGNED_INT_8_8_8_8) {
                    a = sr[x*4+0]; b = sr[x*4+1]; g = sr[x*4+2]; r = sr[x*4+3];
                } else {
                    r = sr[x*4+0]; g = sr[x*4+1]; b = sr[x*4+2]; a = sr[x*4+3];
                }
            } else if (format == GL_BGRA) {
                if (type == GL_UNSIGNED_INT_8_8_8_8) {
                    a = sr[x*4+0]; r = sr[x*4+1]; g = sr[x*4+2]; b = sr[x*4+3];
                } else {
                    b = sr[x*4+0]; g = sr[x*4+1]; r = sr[x*4+2]; a = sr[x*4+3];
                }
            } else if (format == GL_RGB) {
                r = sr[x*3+0]; g = sr[x*3+1]; b = sr[x*3+2]; a = 255;
            } else if (format == GL_BGR) {
                b = sr[x*3+0]; g = sr[x*3+1]; r = sr[x*3+2]; a = 255;
            } else if (format == GL_LUMINANCE_ALPHA) {
                r = g = b = sr[x*2+0]; a = sr[x*2+1];
            } else if (format == GL_LUMINANCE) {
                r = g = b = sr[x]; a = 255;
            } else if (format == GL_ALPHA) {
                r = g = b = 255; a = sr[x];
            }
            dr[dx] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    tex->boDirty = 1;
}

void APIENTRY glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid* pixels) {
    I855GLContext* ctx = i855gl_ctx();
    GLuint id;
    GLTexObj* tex;
    uint32_t pitch, bytes;
    (void)internalformat; (void)border;
    if (!ctx || target != GL_TEXTURE_2D) return;
    if (level != 0) return; /* Only base level 0 (MIPFILTER_NONE on Gen 2) */
    if (width <= 0 || height <= 0 || width > 2048 || height > 2048) return;

    id = ctx->texUnits[ctx->activeTexUnit].boundTex;
    if (id >= I855GL_MAX_TEXTURES) return;
    tex = &g_textures[id];
    if (!tex->used) {
        memset(tex, 0, sizeof(*tex));
        tex->used = 1;
        tex->minFilter = GL_LINEAR;
        tex->magFilter = GL_LINEAR;
        tex->wrapS = GL_REPEAT;
        tex->wrapT = GL_REPEAT;
    }

    pitch = ((uint32_t)width * 4u + 63u) & ~63u;
    bytes = pitch * (uint32_t)height;

    if (tex->width != (uint32_t)width || tex->height != (uint32_t)height || tex->pitch != pitch || !tex->pixels) {
        hw_free_tex_bo(ctx, tex);
        free(tex->pixels);
        tex->pixels = (uint32_t*)calloc(1, bytes);
        if (!tex->pixels) { tex->width = tex->height = tex->pitch = 0; return; }
        tex->width = (uint32_t)width;
        tex->height = (uint32_t)height;
        tex->pitch = pitch;
    }

    if (pixels) {
        convert_tex_rect(ctx, tex, 0, 0, width, height, format, type, pixels);
    }
    tex->boDirty = 1;
    tex->dirtyBandCount = 1;
    tex->dirtyBandY0[0] = 0;
    tex->dirtyBandY1[0] = (int)height;
    ctx->hwStateDirty = 1;
}

void APIENTRY glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid* pixels) {
    I855GLContext* ctx = i855gl_ctx();
    GLuint id;
    GLTexObj* tex;
    int y0, y1, b, merged;
    if (!ctx || target != GL_TEXTURE_2D || level != 0 || !pixels) return;
    id = ctx->texUnits[ctx->activeTexUnit].boundTex;
    if (id >= I855GL_MAX_TEXTURES) return;
    tex = &g_textures[id];
    if (!tex->used || !tex->pixels) return;

    convert_tex_rect(ctx, tex, xoffset, yoffset, width, height, format, type, pixels);

    /* Multi-band dirty Y tracking: upload only updated animated sprite rows */
    if (height > 0) {
        y0 = (yoffset < 0) ? 0 : (int)yoffset;
        y1 = (int)yoffset + (int)height;
        if (y1 > (int)tex->height) y1 = (int)tex->height;
        if (y0 < y1) {
            if (!tex->boDirty) {
                tex->dirtyBandCount = 0;
            }
            merged = 0;
            for (b = 0; b < tex->dirtyBandCount; ++b) {
                if (y0 <= tex->dirtyBandY1[b] && y1 >= tex->dirtyBandY0[b]) {
                    if (y0 < tex->dirtyBandY0[b]) tex->dirtyBandY0[b] = y0;
                    if (y1 > tex->dirtyBandY1[b]) tex->dirtyBandY1[b] = y1;
                    merged = 1;
                    break;
                }
            }
            if (!merged) {
                if (tex->dirtyBandCount < I855GL_MAX_DIRTY_BANDS) {
                    int idx = tex->dirtyBandCount++;
                    tex->dirtyBandY0[idx] = y0;
                    tex->dirtyBandY1[idx] = y1;
                } else {
                    tex->dirtyBandCount = 1;
                    tex->dirtyBandY0[0] = 0;
                    tex->dirtyBandY1[0] = (int)tex->height;
                }
            }
            tex->boDirty = 1;
        }
    }
}

void APIENTRY glCopyTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height) {
    I855GLContext* ctx = i855gl_ctx();
    GLuint id;
    GLTexObj* tex;
    uint32_t* tmp;
    if (!ctx || target != GL_TEXTURE_2D || level != 0 || width <= 0 || height <= 0) return;
    id = ctx->texUnits[ctx->activeTexUnit].boundTex;
    if (id >= I855GL_MAX_TEXTURES) return;
    tex = &g_textures[id];
    if (!tex->used || !tex->pixels) return;
    tmp = (uint32_t*)malloc((size_t)width * (size_t)height * 4u);
    if (!tmp) return;
    hw_read_pixels(ctx, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    convert_tex_rect(ctx, tex, xoffset, yoffset, width, height, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    free(tmp);
    ctx->hwStateDirty = 1;
}

/* =========================================================================
 * Immediate Mode Vertex Submission
 * ========================================================================= */

void APIENTRY glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->inBegin) {
        ctx->immHasColor = 1;
    } else if (ctx->compilingList) {
        float v[4] = { r, g, b, a };
        dl_record_bytes(ctx, DL_OP_COLOR4F, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->curColor[0] = r; ctx->curColor[1] = g; ctx->curColor[2] = b; ctx->curColor[3] = a;
    ctx->curColorBgra = api_pack_bgra_f(r, g, b, a);
}
void APIENTRY glColor3f(GLfloat r, GLfloat g, GLfloat b) { glColor4f(r, g, b, 1.0f); }
void APIENTRY glColor4d(GLdouble r, GLdouble g, GLdouble b, GLdouble a) { glColor4f((float)r, (float)g, (float)b, (float)a); }
void APIENTRY glColor3d(GLdouble r, GLdouble g, GLdouble b) { glColor4f((float)r, (float)g, (float)b, 1.0f); }
void APIENTRY glColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) {
    I855GLContext* ctx = i855gl_ctx();
    glColor4f((float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f, (float)a / 255.0f);
    if (ctx && (!ctx->compilingList || ctx->inBegin || ctx->compileMode != GL_COMPILE)) {
        ctx->curColorBgra = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
}
void APIENTRY glColor3ub(GLubyte r, GLubyte g, GLubyte b) {
    glColor4f((float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f, 1.0f);
}
void APIENTRY glColor4fv(const GLfloat* v) { if (v) glColor4f(v[0], v[1], v[2], v[3]); }
void APIENTRY glColor3fv(const GLfloat* v) { if (v) glColor4f(v[0], v[1], v[2], 1.0f); }
void APIENTRY glColor4ubv(const GLubyte* v) { if (v) glColor4ub(v[0], v[1], v[2], v[3]); }
void APIENTRY glColor3ubv(const GLubyte* v) { if (v) glColor3ub(v[0], v[1], v[2]); }

void APIENTRY glNormal3f(GLfloat nx, GLfloat ny, GLfloat nz) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (ctx->compilingList && !ctx->inBegin) {
        float v[3] = { nx, ny, nz };
        dl_record_bytes(ctx, DL_OP_NORMAL3F, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->curNormal[0] = nx; ctx->curNormal[1] = ny; ctx->curNormal[2] = nz;
}
void APIENTRY glNormal3fv(const GLfloat* v) { if (v) glNormal3f(v[0], v[1], v[2]); }
void APIENTRY glNormal3b(GLbyte nx, GLbyte ny, GLbyte nz) { glNormal3f((float)nx / 127.0f, (float)ny / 127.0f, (float)nz / 127.0f); }
void APIENTRY glNormal3d(GLdouble nx, GLdouble ny, GLdouble nz) { glNormal3f((float)nx, (float)ny, (float)nz); }

void APIENTRY glMultiTexCoord2fARB(GLenum target, GLfloat s, GLfloat t) {
    I855GLContext* ctx = i855gl_ctx();
    int u;
    if (!ctx) return;
    u = (int)(target - GL_TEXTURE0);
    if (u < 0 || u >= I855GL_MAX_TEX_UNITS) return;
    if (ctx->compilingList && !ctx->inBegin && u == 0) {
        float v[2] = { s, t };
        dl_record_bytes(ctx, DL_OP_TEXCOORD2F, v, sizeof(v));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    ctx->curTexCoord[u][0] = s;
    ctx->curTexCoord[u][1] = t;
}
void APIENTRY glTexCoord2f(GLfloat s, GLfloat t) { glMultiTexCoord2fARB(GL_TEXTURE0, s, t); }
void APIENTRY glTexCoord2d(GLdouble s, GLdouble t) { glMultiTexCoord2fARB(GL_TEXTURE0, (float)s, (float)t); }
void APIENTRY glTexCoord2i(GLint s, GLint t) { glMultiTexCoord2fARB(GL_TEXTURE0, (float)s, (float)t); }
void APIENTRY glTexCoord2fv(const GLfloat* v) { if (v) glMultiTexCoord2fARB(GL_TEXTURE0, v[0], v[1]); }
void APIENTRY glTexCoord3f(GLfloat s, GLfloat t, GLfloat r) { (void)r; glMultiTexCoord2fARB(GL_TEXTURE0, s, t); }
void APIENTRY glTexCoord1f(GLfloat s) { glMultiTexCoord2fARB(GL_TEXTURE0, s, 0.0f); }

void APIENTRY glBegin(GLenum mode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->inBegin = 1;
    ctx->immHasColor = 0;
    ctx->beginMode = mode;
    ctx->immCount = 0;
}

void APIENTRY glVertex4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    I855GLContext* ctx = i855gl_ctx();
    GLInputVtx* v;
    if (!ctx || !ctx->inBegin) return;
    if (ctx->immCount >= ctx->immCap) {
        uint32_t nc = ctx->immCap ? ctx->immCap * 2u : 256u;
        GLInputVtx* p = (GLInputVtx*)realloc(ctx->immVerts, nc * sizeof(GLInputVtx));
        if (!p) return;
        ctx->immVerts = p;
        ctx->immCap = nc;
    }
    v = &ctx->immVerts[ctx->immCount++];
    v->x = x; v->y = y; v->z = z; v->w = w;
    v->nx = ctx->curNormal[0]; v->ny = ctx->curNormal[1]; v->nz = ctx->curNormal[2];
    v->r = ctx->curColor[0]; v->g = ctx->curColor[1]; v->b = ctx->curColor[2]; v->a = ctx->curColor[3];
    v->bgra = ctx->curColorBgra;
    v->u[0] = ctx->curTexCoord[0][0]; v->v[0] = ctx->curTexCoord[0][1];
    v->u[1] = ctx->curTexCoord[1][0]; v->v[1] = ctx->curTexCoord[1][1];
}
void APIENTRY glVertex3f(GLfloat x, GLfloat y, GLfloat z) { glVertex4f(x, y, z, 1.0f); }
void APIENTRY glVertex2f(GLfloat x, GLfloat y) { glVertex4f(x, y, 0.0f, 1.0f); }
void APIENTRY glVertex3d(GLdouble x, GLdouble y, GLdouble z) { glVertex4f((float)x, (float)y, (float)z, 1.0f); }
void APIENTRY glVertex2d(GLdouble x, GLdouble y) { glVertex4f((float)x, (float)y, 0.0f, 1.0f); }
void APIENTRY glVertex3i(GLint x, GLint y, GLint z) { glVertex4f((float)x, (float)y, (float)z, 1.0f); }
void APIENTRY glVertex2i(GLint x, GLint y) { glVertex4f((float)x, (float)y, 0.0f, 1.0f); }
void APIENTRY glVertex3fv(const GLfloat* v) { if (v) glVertex4f(v[0], v[1], v[2], 1.0f); }
void APIENTRY glVertex2fv(const GLfloat* v) { if (v) glVertex4f(v[0], v[1], 0.0f, 1.0f); }
void APIENTRY glVertex4fv(const GLfloat* v) { if (v) glVertex4f(v[0], v[1], v[2], v[3]); }

void APIENTRY glEnd(void) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || !ctx->inBegin) return;
    ctx->inBegin = 0;
    if (ctx->immCount == 0) return;
    if (ctx->compilingList) {
        dl_record_verts(ctx, ctx->beginMode, ctx->immVerts, ctx->immCount, (uint32_t)ctx->immHasColor);
        if (ctx->compileMode == GL_COMPILE) {
            ctx->immCount = 0;
            return;
        }
    }
    tnl_submit_verts(ctx, ctx->beginMode, ctx->immVerts, ctx->immCount, 0);
    ctx->immCount = 0;
}

void APIENTRY glRectf(GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2) {
    glBegin(GL_QUADS);
    glVertex2f(x1, y1); glVertex2f(x2, y1); glVertex2f(x2, y2); glVertex2f(x1, y2);
    glEnd();
}
void APIENTRY glRecti(GLint x1, GLint y1, GLint x2, GLint y2) { glRectf((float)x1, (float)y1, (float)x2, (float)y2); }

/* =========================================================================
 * Client Vertex Arrays & VBOs (GL_ARB_vertex_buffer_object)
 * ========================================================================= */

void APIENTRY glGenBuffersARB(GLsizei n, GLuint* buffers) {
    int i, id = 1;
    if (!buffers || n <= 0) return;
    for (i = 0; i < n; ++i) {
        buffers[i] = 0;
        while (id < I855GL_MAX_VBOS && g_vbos[id].used) id++;
        if (id < I855GL_MAX_VBOS) {
            memset(&g_vbos[id], 0, sizeof(g_vbos[id]));
            g_vbos[id].used = 1;
            buffers[i] = (GLuint)id++;
        }
    }
}

void APIENTRY glDeleteBuffersARB(GLsizei n, const GLuint* buffers) {
    I855GLContext* ctx = i855gl_ctx();
    int i;
    if (!buffers || n <= 0) return;
    for (i = 0; i < n; ++i) {
        GLuint id = buffers[i];
        if (id > 0 && id < I855GL_MAX_VBOS && g_vbos[id].used) {
            free(g_vbos[id].data);
            memset(&g_vbos[id], 0, sizeof(g_vbos[id]));
            if (ctx) {
                if (ctx->boundArrayVbo == id) ctx->boundArrayVbo = 0;
                if (ctx->boundElemVbo  == id) ctx->boundElemVbo  = 0;
            }
        }
    }
}

void APIENTRY glBindBufferARB(GLenum target, GLuint buffer) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || buffer >= I855GL_MAX_VBOS) return;
    if (buffer > 0 && !g_vbos[buffer].used) {
        memset(&g_vbos[buffer], 0, sizeof(g_vbos[buffer]));
        g_vbos[buffer].used = 1;
    }
    if (target == GL_ARRAY_BUFFER) ctx->boundArrayVbo = buffer;
    else if (target == GL_ELEMENT_ARRAY_BUFFER) ctx->boundElemVbo = buffer;
}

void APIENTRY glBufferDataARB(GLenum target, GLsizeiptr size, const GLvoid* data, GLenum usage) {
    I855GLContext* ctx = i855gl_ctx();
    GLuint id;
    (void)usage;
    if (!ctx || size < 0) return;
    id = (target == GL_ELEMENT_ARRAY_BUFFER) ? ctx->boundElemVbo : ctx->boundArrayVbo;
    if (id == 0 || id >= I855GL_MAX_VBOS) return;
    free(g_vbos[id].data);
    g_vbos[id].data = (size > 0) ? (unsigned char*)malloc((size_t)size) : NULL;
    g_vbos[id].size = g_vbos[id].data ? (size_t)size : 0;
    if (g_vbos[id].data && data) memcpy(g_vbos[id].data, data, (size_t)size);
}

void APIENTRY glBufferSubDataARB(GLenum target, GLintptr offset, GLsizeiptr size, const GLvoid* data) {
    I855GLContext* ctx = i855gl_ctx();
    GLuint id;
    if (!ctx || !data || offset < 0 || size <= 0) return;
    id = (target == GL_ELEMENT_ARRAY_BUFFER) ? ctx->boundElemVbo : ctx->boundArrayVbo;
    if (id == 0 || id >= I855GL_MAX_VBOS || !g_vbos[id].data) return;
    if ((size_t)(offset + size) <= g_vbos[id].size) {
        memcpy(g_vbos[id].data + offset, data, (size_t)size);
    }
}

GLboolean APIENTRY glIsBufferARB(GLuint buffer) {
    return (buffer > 0 && buffer < I855GL_MAX_VBOS && g_vbos[buffer].used) ? GL_TRUE : GL_FALSE;
}

void* APIENTRY glMapBufferARB(GLenum target, GLenum access) {
    I855GLContext* ctx = i855gl_ctx();
    GLuint id;
    (void)access;
    if (!ctx) return NULL;
    id = (target == GL_ELEMENT_ARRAY_BUFFER) ? ctx->boundElemVbo : ctx->boundArrayVbo;
    if (id == 0 || id >= I855GL_MAX_VBOS) return NULL;
    return g_vbos[id].data;
}

GLboolean APIENTRY glUnmapBufferARB(GLenum target) { (void)target; return GL_TRUE; }

void APIENTRY glEnableClientState(GLenum array) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (array == GL_VERTEX_ARRAY) ctx->arrVertex.enabled = 1;
    else if (array == GL_NORMAL_ARRAY) ctx->arrNormal.enabled = 1;
    else if (array == GL_COLOR_ARRAY) ctx->arrColor.enabled = 1;
    else if (array == GL_TEXTURE_COORD_ARRAY) ctx->arrTexCoord[ctx->clientActiveTexUnit].enabled = 1;
}

void APIENTRY glDisableClientState(GLenum array) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    if (array == GL_VERTEX_ARRAY) ctx->arrVertex.enabled = 0;
    else if (array == GL_NORMAL_ARRAY) ctx->arrNormal.enabled = 0;
    else if (array == GL_COLOR_ARRAY) ctx->arrColor.enabled = 0;
    else if (array == GL_TEXTURE_COORD_ARRAY) ctx->arrTexCoord[ctx->clientActiveTexUnit].enabled = 0;
}

void APIENTRY glVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid* pointer) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->arrVertex.size = size; ctx->arrVertex.type = type;
    ctx->arrVertex.stride = stride; ctx->arrVertex.ptr = pointer;
    ctx->arrVertex.vbo = ctx->boundArrayVbo;
}

void APIENTRY glNormalPointer(GLenum type, GLsizei stride, const GLvoid* pointer) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->arrNormal.size = 3; ctx->arrNormal.type = type;
    ctx->arrNormal.stride = stride; ctx->arrNormal.ptr = pointer;
    ctx->arrNormal.vbo = ctx->boundArrayVbo;
}

void APIENTRY glColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid* pointer) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->arrColor.size = size; ctx->arrColor.type = type;
    ctx->arrColor.stride = stride; ctx->arrColor.ptr = pointer;
    ctx->arrColor.vbo = ctx->boundArrayVbo;
}

void APIENTRY glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid* pointer) {
    I855GLContext* ctx = i855gl_ctx();
    GLArrayPtr* a;
    if (!ctx) return;
    a = &ctx->arrTexCoord[ctx->clientActiveTexUnit];
    a->size = size; a->type = type; a->stride = stride; a->ptr = pointer;
    a->vbo = ctx->boundArrayVbo;
}

static size_t type_sizeof(GLenum type) {
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE:   return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: return 2;
    case GL_INT: case GL_UNSIGNED_INT:
    case GL_FLOAT:                         return 4;
    case GL_DOUBLE:                        return 8;
    default:                               return 4;
    }
}

static const unsigned char* resolve_array_base(const GLArrayPtr* a) {
    if (a->vbo > 0 && a->vbo < I855GL_MAX_VBOS && g_vbos[a->vbo].data) {
        return g_vbos[a->vbo].data + (size_t)(uintptr_t)a->ptr;
    }
    return (const unsigned char*)a->ptr;
}

static float read_elem_f(const unsigned char* p, GLenum type, int idx, int normalized) {
    switch (type) {
    case GL_FLOAT:          return ((const float*)p)[idx];
    case GL_DOUBLE:         return (float)((const double*)p)[idx];
    case GL_UNSIGNED_BYTE:  return normalized ? ((float)((const uint8_t*)p)[idx] / 255.0f) : (float)((const uint8_t*)p)[idx];
    case GL_BYTE:           return normalized ? ((float)((const int8_t*)p)[idx]  / 127.0f) : (float)((const int8_t*)p)[idx];
    case GL_UNSIGNED_SHORT: return normalized ? ((float)((const uint16_t*)p)[idx] / 65535.0f) : (float)((const uint16_t*)p)[idx];
    case GL_SHORT:          return normalized ? ((float)((const int16_t*)p)[idx]  / 32767.0f) : (float)((const int16_t*)p)[idx];
    case GL_INT:            return (float)((const int32_t*)p)[idx];
    case GL_UNSIGNED_INT:   return (float)((const uint32_t*)p)[idx];
    default:                return 0.0f;
    }
}

static GLInputVtx* g_arrScratch = NULL;
static uint32_t    g_arrScratchCap = 0;

static void fetch_array_vertex(I855GLContext* ctx, GLInputVtx* out, uint32_t idx,
                               const unsigned char* baseV, size_t strideV,
                               const unsigned char* baseN, size_t strideN,
                               const unsigned char* baseC, size_t strideC,
                               const unsigned char* baseT0, size_t strideT0,
                               const unsigned char* baseT1, size_t strideT1)
{
    const unsigned char* pv = baseV + (size_t)idx * strideV;
    out->x = read_elem_f(pv, ctx->arrVertex.type, 0, 0);
    out->y = read_elem_f(pv, ctx->arrVertex.type, 1, 0);
    out->z = (ctx->arrVertex.size >= 3) ? read_elem_f(pv, ctx->arrVertex.type, 2, 0) : 0.0f;
    out->w = (ctx->arrVertex.size >= 4) ? read_elem_f(pv, ctx->arrVertex.type, 3, 0) : 1.0f;

    if (baseN) {
        const unsigned char* pn = baseN + (size_t)idx * strideN;
        out->nx = read_elem_f(pn, ctx->arrNormal.type, 0, 1);
        out->ny = read_elem_f(pn, ctx->arrNormal.type, 1, 1);
        out->nz = read_elem_f(pn, ctx->arrNormal.type, 2, 1);
    } else {
        out->nx = ctx->curNormal[0]; out->ny = ctx->curNormal[1]; out->nz = ctx->curNormal[2];
    }

    if (baseC) {
        const unsigned char* pc = baseC + (size_t)idx * strideC;
        out->r = read_elem_f(pc, ctx->arrColor.type, 0, 1);
        out->g = read_elem_f(pc, ctx->arrColor.type, 1, 1);
        out->b = read_elem_f(pc, ctx->arrColor.type, 2, 1);
        out->a = (ctx->arrColor.size >= 4) ? read_elem_f(pc, ctx->arrColor.type, 3, 1) : 1.0f;
        out->bgra = api_pack_bgra_f(out->r, out->g, out->b, out->a);
    } else {
        out->r = ctx->curColor[0]; out->g = ctx->curColor[1]; out->b = ctx->curColor[2]; out->a = ctx->curColor[3];
        out->bgra = ctx->curColorBgra;
    }

    if (baseT0) {
        const unsigned char* pt = baseT0 + (size_t)idx * strideT0;
        out->u[0] = read_elem_f(pt, ctx->arrTexCoord[0].type, 0, 0);
        out->v[0] = (ctx->arrTexCoord[0].size >= 2) ? read_elem_f(pt, ctx->arrTexCoord[0].type, 1, 0) : 0.0f;
    } else {
        out->u[0] = ctx->curTexCoord[0][0]; out->v[0] = ctx->curTexCoord[0][1];
    }

    if (baseT1) {
        const unsigned char* pt = baseT1 + (size_t)idx * strideT1;
        out->u[1] = read_elem_f(pt, ctx->arrTexCoord[1].type, 0, 0);
        out->v[1] = (ctx->arrTexCoord[1].size >= 2) ? read_elem_f(pt, ctx->arrTexCoord[1].type, 1, 0) : 0.0f;
    } else {
        out->u[1] = ctx->curTexCoord[1][0]; out->v[1] = ctx->curTexCoord[1][1];
    }
}

void APIENTRY glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    I855GLContext* ctx = i855gl_ctx();
    const unsigned char *baseV, *baseN, *baseC, *baseT0, *baseT1;
    size_t strideV, strideN, strideC, strideT0, strideT1;
    int i;
    if (!ctx || !ctx->arrVertex.enabled || count <= 0) return;

    baseV = resolve_array_base(&ctx->arrVertex);
    if (!baseV) return;
    strideV  = ctx->arrVertex.stride ? (size_t)ctx->arrVertex.stride : (size_t)ctx->arrVertex.size * type_sizeof(ctx->arrVertex.type);
    baseN    = ctx->arrNormal.enabled ? resolve_array_base(&ctx->arrNormal) : NULL;
    strideN  = ctx->arrNormal.stride ? (size_t)ctx->arrNormal.stride : 3u * type_sizeof(ctx->arrNormal.type);
    baseC    = ctx->arrColor.enabled ? resolve_array_base(&ctx->arrColor) : NULL;
    strideC  = ctx->arrColor.stride ? (size_t)ctx->arrColor.stride : (size_t)ctx->arrColor.size * type_sizeof(ctx->arrColor.type);
    baseT0   = ctx->arrTexCoord[0].enabled ? resolve_array_base(&ctx->arrTexCoord[0]) : NULL;
    strideT0 = ctx->arrTexCoord[0].stride ? (size_t)ctx->arrTexCoord[0].stride : (size_t)ctx->arrTexCoord[0].size * type_sizeof(ctx->arrTexCoord[0].type);
    baseT1   = ctx->arrTexCoord[1].enabled ? resolve_array_base(&ctx->arrTexCoord[1]) : NULL;
    strideT1 = ctx->arrTexCoord[1].stride ? (size_t)ctx->arrTexCoord[1].stride : (size_t)ctx->arrTexCoord[1].size * type_sizeof(ctx->arrTexCoord[1].type);

    if ((uint32_t)count > g_arrScratchCap) {
        uint32_t nc = (uint32_t)count + 1024u;
        GLInputVtx* p = (GLInputVtx*)realloc(g_arrScratch, nc * sizeof(GLInputVtx));
        if (!p) return;
        g_arrScratch = p;
        g_arrScratchCap = nc;
    }

    if (ctx->arrVertex.type == GL_FLOAT && ctx->arrVertex.size == 3 &&
        (!baseN) && (!baseT1) &&
        (!baseC || (ctx->arrColor.type == GL_UNSIGNED_BYTE && ctx->arrColor.size == 4)) &&
        (!baseT0 || (ctx->arrTexCoord[0].type == GL_FLOAT && ctx->arrTexCoord[0].size == 2))) {
        const unsigned char* pv = baseV + (size_t)first * strideV;
        const unsigned char* pc = baseC ? (baseC + (size_t)first * strideC) : NULL;
        const unsigned char* pt = baseT0 ? (baseT0 + (size_t)first * strideT0) : NULL;
        if (ctx->compilingList && ctx->compileMode == GL_COMPILE) {
            dl_record_compact(ctx, mode, (uint32_t)count, baseC ? 1u : 0u, baseT0 ? 1u : 0u,
                              pv, strideV, pc, strideC, pt, strideT0);
            return;
        }
        {
            const float inv255 = 1.0f / 255.0f;
            float ccR = ctx->curColor[0], ccG = ctx->curColor[1], ccB = ctx->curColor[2], ccA = ctx->curColor[3];
            float cnX = ctx->curNormal[0], cnY = ctx->curNormal[1], cnZ = ctx->curNormal[2];
            float cu0 = ctx->curTexCoord[0][0], cv0 = ctx->curTexCoord[0][1];
            for (i = 0; i < count; ++i) {
                GLInputVtx* o = &g_arrScratch[i];
                const float* vf = (const float*)pv;
                o->x = vf[0]; o->y = vf[1]; o->z = vf[2]; o->w = 1.0f;
                o->nx = cnX; o->ny = cnY; o->nz = cnZ;
                if (pc) {
                    o->r = (float)pc[0] * inv255; o->g = (float)pc[1] * inv255;
                    o->b = (float)pc[2] * inv255; o->a = (float)pc[3] * inv255;
                    o->bgra = ((uint32_t)pc[3] << 24) | ((uint32_t)pc[0] << 16) | ((uint32_t)pc[1] << 8) | (uint32_t)pc[2];
                    pc += strideC;
                } else {
                    o->r = ccR; o->g = ccG; o->b = ccB; o->a = ccA;
                    o->bgra = ctx->curColorBgra;
                }
                if (pt) {
                    const float* tf = (const float*)pt;
                    o->u[0] = tf[0]; o->v[0] = tf[1];
                    pt += strideT0;
                } else {
                    o->u[0] = cu0; o->v[0] = cv0;
                }
                o->u[1] = 0.0f; o->v[1] = 0.0f;
                pv += strideV;
            }
        }
    } else {
        for (i = 0; i < count; ++i) {
            fetch_array_vertex(ctx, &g_arrScratch[i], (uint32_t)(first + i),
                               baseV, strideV, baseN, strideN, baseC, strideC, baseT0, strideT0, baseT1, strideT1);
        }
    }

    if (ctx->compilingList) {
        dl_record_verts(ctx, mode, g_arrScratch, (uint32_t)count, baseC ? 1u : 0u);
        if (ctx->compileMode == GL_COMPILE) return;
    }
    tnl_submit_verts(ctx, mode, g_arrScratch, (uint32_t)count, 0);
}

void APIENTRY glDrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices) {
    I855GLContext* ctx = i855gl_ctx();
    const unsigned char *baseV, *baseN, *baseC, *baseT0, *baseT1, *idxBase;
    size_t strideV, strideN, strideC, strideT0, strideT1;
    int i;
    if (!ctx || !ctx->arrVertex.enabled || count <= 0) return;

    baseV = resolve_array_base(&ctx->arrVertex);
    if (!baseV) return;
    idxBase = (ctx->boundElemVbo > 0 && ctx->boundElemVbo < I855GL_MAX_VBOS && g_vbos[ctx->boundElemVbo].data)
              ? (g_vbos[ctx->boundElemVbo].data + (size_t)(uintptr_t)indices)
              : (const unsigned char*)indices;
    if (!idxBase) return;

    strideV  = ctx->arrVertex.stride ? (size_t)ctx->arrVertex.stride : (size_t)ctx->arrVertex.size * type_sizeof(ctx->arrVertex.type);
    baseN    = ctx->arrNormal.enabled ? resolve_array_base(&ctx->arrNormal) : NULL;
    strideN  = ctx->arrNormal.stride ? (size_t)ctx->arrNormal.stride : 3u * type_sizeof(ctx->arrNormal.type);
    baseC    = ctx->arrColor.enabled ? resolve_array_base(&ctx->arrColor) : NULL;
    strideC  = ctx->arrColor.stride ? (size_t)ctx->arrColor.stride : (size_t)ctx->arrColor.size * type_sizeof(ctx->arrColor.type);
    baseT0   = ctx->arrTexCoord[0].enabled ? resolve_array_base(&ctx->arrTexCoord[0]) : NULL;
    strideT0 = ctx->arrTexCoord[0].stride ? (size_t)ctx->arrTexCoord[0].stride : (size_t)ctx->arrTexCoord[0].size * type_sizeof(ctx->arrTexCoord[0].type);
    baseT1   = ctx->arrTexCoord[1].enabled ? resolve_array_base(&ctx->arrTexCoord[1]) : NULL;
    strideT1 = ctx->arrTexCoord[1].stride ? (size_t)ctx->arrTexCoord[1].stride : (size_t)ctx->arrTexCoord[1].size * type_sizeof(ctx->arrTexCoord[1].type);

    if ((uint32_t)count > g_arrScratchCap) {
        uint32_t nc = (uint32_t)count + 1024u;
        GLInputVtx* p = (GLInputVtx*)realloc(g_arrScratch, nc * sizeof(GLInputVtx));
        if (!p) return;
        g_arrScratch = p;
        g_arrScratchCap = nc;
    }

    if (type == GL_UNSIGNED_SHORT &&
        ctx->arrVertex.type == GL_FLOAT && ctx->arrVertex.size == 3 &&
        (!baseN) && (!baseT1) &&
        (!baseC || (ctx->arrColor.type == GL_UNSIGNED_BYTE && ctx->arrColor.size == 4)) &&
        (!baseT0 || (ctx->arrTexCoord[0].type == GL_FLOAT && ctx->arrTexCoord[0].size == 2))) {
        const float inv255 = 1.0f / 255.0f;
        const uint16_t* idx16 = (const uint16_t*)idxBase;
        float ccR = ctx->curColor[0], ccG = ctx->curColor[1], ccB = ctx->curColor[2], ccA = ctx->curColor[3];
        float cnX = ctx->curNormal[0], cnY = ctx->curNormal[1], cnZ = ctx->curNormal[2];
        float cu0 = ctx->curTexCoord[0][0], cv0 = ctx->curTexCoord[0][1];
        for (i = 0; i < count; ++i) {
            uint32_t vIdx = idx16[i];
            GLInputVtx* o = &g_arrScratch[i];
            const float* vf = (const float*)(baseV + (size_t)vIdx * strideV);
            o->x = vf[0]; o->y = vf[1]; o->z = vf[2]; o->w = 1.0f;
            o->nx = cnX; o->ny = cnY; o->nz = cnZ;
            if (baseC) {
                const uint8_t* pc = baseC + (size_t)vIdx * strideC;
                o->r = (float)pc[0] * inv255; o->g = (float)pc[1] * inv255;
                o->b = (float)pc[2] * inv255; o->a = (float)pc[3] * inv255;
                o->bgra = ((uint32_t)pc[3] << 24) | ((uint32_t)pc[0] << 16) | ((uint32_t)pc[1] << 8) | (uint32_t)pc[2];
            } else {
                o->r = ccR; o->g = ccG; o->b = ccB; o->a = ccA;
                o->bgra = ctx->curColorBgra;
            }
            if (baseT0) {
                const float* tf = (const float*)(baseT0 + (size_t)vIdx * strideT0);
                o->u[0] = tf[0]; o->v[0] = tf[1];
            } else {
                o->u[0] = cu0; o->v[0] = cv0;
            }
            o->u[1] = 0.0f; o->v[1] = 0.0f;
        }
    } else {
        for (i = 0; i < count; ++i) {
            uint32_t vIdx = 0;
            if (type == GL_UNSIGNED_BYTE)       vIdx = ((const uint8_t*)idxBase)[i];
            else if (type == GL_UNSIGNED_SHORT) vIdx = ((const uint16_t*)idxBase)[i];
            else if (type == GL_UNSIGNED_INT)   vIdx = ((const uint32_t*)idxBase)[i];
            fetch_array_vertex(ctx, &g_arrScratch[i], vIdx,
                               baseV, strideV, baseN, strideN, baseC, strideC, baseT0, strideT0, baseT1, strideT1);
        }
    }

    if (ctx->compilingList) {
        dl_record_verts(ctx, mode, g_arrScratch, (uint32_t)count, baseC ? 1u : 0u);
        if (ctx->compileMode == GL_COMPILE) return;
    }
    tnl_submit_verts(ctx, mode, g_arrScratch, (uint32_t)count, 0);
}

void APIENTRY glLockArraysEXT(GLint first, GLsizei count) { (void)first; (void)count; }
void APIENTRY glUnlockArraysEXT(void) {}

/* =========================================================================
 * Display Lists
 * ========================================================================= */

GLuint APIENTRY glGenLists(GLsizei range) {
    uint32_t uRange, i, run, start, k;
    if (range <= 0) return 0;
    uRange = (uint32_t)range;
    if (uRange >= I855GL_MAX_LISTS) return 0;

    if (g_lists && g_listsCap > 1u) {
        /* Fast scan starting from g_nextListHint */
        uint32_t scanStart = (g_nextListHint >= 1u && g_nextListHint < g_listsCap) ? g_nextListHint : 1u;
        run = 0; start = scanStart;
        for (i = scanStart; i < g_listsCap; ++i) {
            if (!g_lists[i].used) {
                if (run == 0) start = i;
                if (++run == uRange) {
                    for (k = start; k < start + uRange; ++k) {
                        g_lists[k].used = 1;
                        g_lists[k].size = 0;
                    }
                    g_nextListHint = start + uRange;
                    return (GLuint)start;
                }
            } else {
                run = 0;
            }
        }
        /* Wrap-around scan from 1 if hint wasn't already 1 */
        if (scanStart > 1u) {
            run = 0; start = 1u;
            for (i = 1u; i < g_listsCap; ++i) {
                if (!g_lists[i].used) {
                    if (run == 0) start = i;
                    if (++run == uRange) {
                        for (k = start; k < start + uRange; ++k) {
                            g_lists[k].used = 1;
                            g_lists[k].size = 0;
                        }
                        g_nextListHint = start + uRange;
                        return (GLuint)start;
                    }
                } else {
                    run = 0;
                }
            }
        }
    }

    /* Grow table, reusing any trailing free slots at the end */
    start = (g_listsCap > 1u) ? g_listsCap : 1u;
    if (g_lists) {
        while (start > 1u && !g_lists[start - 1u].used) {
            start--;
        }
    }
    if (start + uRange > I855GL_MAX_LISTS || !dl_ensure_cap(start + uRange)) {
        return 0;
    }
    for (k = start; k < start + uRange; ++k) {
        g_lists[k].used = 1;
        g_lists[k].size = 0;
    }
    g_nextListHint = start + uRange;
    return (GLuint)start;
}

void APIENTRY glDeleteLists(GLuint list, GLsizei range) {
    int i;
    if (range <= 0 || !g_lists) return;
    for (i = 0; i < range; ++i) {
        uint32_t id = (uint32_t)list + (uint32_t)i;
        if (id > 0 && id < g_listsCap) {
            free(g_lists[id].stream);
            g_lists[id].stream = NULL;
            g_lists[id].used = 0;
            g_lists[id].size = 0;
            g_lists[id].cap = 0;
            if (id < g_nextListHint) g_nextListHint = id;
        }
    }
}

GLboolean APIENTRY glIsList(GLuint list) {
    return (list > 0 && list < g_listsCap && g_lists && g_lists[list].used) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glListBase(GLuint base) {
    I855GLContext* ctx = i855gl_ctx();
    if (ctx) ctx->listBase = base;
}

void APIENTRY glNewList(GLuint list, GLenum mode) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx || list == 0 || list >= I855GL_MAX_LISTS) return;
    if (!dl_ensure_cap(list + 1u)) return;
    g_lists[list].used = 1;
    g_lists[list].size = 0;
    ctx->compilingList = list;
    ctx->compileMode = mode;
}

void APIENTRY glEndList(void) {
    I855GLContext* ctx = i855gl_ctx();
    if (!ctx) return;
    ctx->compilingList = 0;
}

void APIENTRY glCallList(GLuint list) {
    I855GLContext* ctx = i855gl_ctx();
    GLDisplayList* dl;
    size_t pos = 0;
    if (!ctx || list == 0 || list >= I855GL_MAX_LISTS) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_CALL_LIST, &list, sizeof(list));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (!g_lists || list >= g_listsCap) return;
    dl = &g_lists[list];
    if (!dl->used || !dl->stream || dl->size == 0) return;
    if (ctx->listNestDepth > 32) return;
    ctx->listNestDepth++;

    while (pos + sizeof(DLHeader) <= dl->size) {
        DLHeader hdr;
        const unsigned char* p;
        memcpy(&hdr, dl->stream + pos, sizeof(hdr));
        pos += sizeof(hdr);
        if (pos + hdr.bytes > dl->size) break;
        p = dl->stream + pos;
        pos += hdr.bytes;

        switch (hdr.op) {
        case DL_OP_DRAW_VERTS:
        {
            const DLVertsMeta* meta = (const DLVertsMeta*)p;
            const GLInputVtx* verts = (const GLInputVtx*)(p + sizeof(DLVertsMeta));
            tnl_submit_verts_bbox(ctx, (GLenum)meta->mode, verts, meta->count,
                                  (meta->hasColor == 0u) ? 1 : 0,
                                  meta->hasBbox ? meta->bbox : NULL);
            break;
        }
        case DL_OP_DRAW_COMPACT:
        {
            const DLVertsMeta* meta = (const DLVertsMeta*)p;
            const GLCompactVtx* verts = (const GLCompactVtx*)(p + sizeof(DLVertsMeta));
            tnl_submit_compact_bbox(ctx, (GLenum)meta->mode, verts, meta->count,
                                    ((meta->hasColor & 1u) == 0u) ? 1 : 0,
                                    ((meta->hasColor & 2u) != 0u) ? 1 : 0,
                                    meta->hasBbox ? meta->bbox : NULL);
            break;
        }
        case DL_OP_BIND_TEX: { const struct { GLenum t; GLuint id; }* d = (const void*)p; glBindTexture(d->t, d->id); break; }
        case DL_OP_ENABLE:   { GLenum c; memcpy(&c, p, 4); glEnable(c); break; }
        case DL_OP_DISABLE:  { GLenum c; memcpy(&c, p, 4); glDisable(c); break; }
        case DL_OP_PUSH_MATRIX:   glPushMatrix(); break;
        case DL_OP_POP_MATRIX:    glPopMatrix(); break;
        case DL_OP_LOAD_IDENTITY: glLoadIdentity(); break;
        case DL_OP_LOAD_MATRIX:   glLoadMatrixf((const float*)p); break;
        case DL_OP_MULT_MATRIX:   glMultMatrixf((const float*)p); break;
        case DL_OP_TRANSLATE:     { const float* v = (const float*)p; glTranslatef(v[0], v[1], v[2]); break; }
        case DL_OP_ROTATE:        { const float* v = (const float*)p; glRotatef(v[0], v[1], v[2], v[3]); break; }
        case DL_OP_SCALE:         { const float* v = (const float*)p; glScalef(v[0], v[1], v[2]); break; }
        case DL_OP_COLOR4F:       { const float* v = (const float*)p; glColor4f(v[0], v[1], v[2], v[3]); break; }
        case DL_OP_NORMAL3F:      { const float* v = (const float*)p; glNormal3f(v[0], v[1], v[2]); break; }
        case DL_OP_TEXCOORD2F:    { const float* v = (const float*)p; glTexCoord2f(v[0], v[1]); break; }
        case DL_OP_BLEND_FUNC:    { const GLenum* v = (const GLenum*)p; glBlendFunc(v[0], v[1]); break; }
        case DL_OP_ALPHA_FUNC:    { const struct { GLenum f; float r; }* d = (const void*)p; glAlphaFunc(d->f, d->r); break; }
        case DL_OP_DEPTH_FUNC:    { GLenum f; memcpy(&f, p, 4); glDepthFunc(f); break; }
        case DL_OP_DEPTH_MASK:    { uint32_t v; memcpy(&v, p, 4); glDepthMask((GLboolean)v); break; }
        case DL_OP_COLOR_MASK:    { glColorMask(p[0], p[1], p[2], p[3]); break; }
        case DL_OP_SHADE_MODEL:   { GLenum m; memcpy(&m, p, 4); glShadeModel(m); break; }
        case DL_OP_CULL_FACE:     { GLenum m; memcpy(&m, p, 4); glCullFace(m); break; }
        case DL_OP_FRONT_FACE:    { GLenum m; memcpy(&m, p, 4); glFrontFace(m); break; }
        case DL_OP_MATRIX_MODE:   { GLenum m; memcpy(&m, p, 4); glMatrixMode(m); break; }
        case DL_OP_CALL_LIST:     { GLuint id; memcpy(&id, p, 4); glCallList(id); break; }
        case DL_OP_TEX_ENV_I:     { const struct { GLenum t, p; GLint v; }* d = (const void*)p; glTexEnvi(d->t, d->p, d->v); break; }
        case DL_OP_TEX_ENV_FV:    { const struct { GLenum t, p; float v[4]; }* d = (const void*)p; glTexEnvfv(d->t, d->p, d->v); break; }
        case DL_OP_FOG_I:         { const struct { GLenum p; GLint v; }* d = (const void*)p; glFogi(d->p, d->v); break; }
        case DL_OP_FOG_F:         { const struct { GLenum p; float v; }* d = (const void*)p; glFogf(d->p, d->v); break; }
        case DL_OP_FOG_FV:        { const struct { GLenum p; float v[4]; }* d = (const void*)p; glFogfv(d->p, d->v); break; }
        case DL_OP_PUSH_ATTRIB:   { GLbitfield m; memcpy(&m, p, 4); glPushAttrib(m); break; }
        case DL_OP_POP_ATTRIB:    glPopAttrib(); break;
        case DL_OP_LINE_WIDTH:    { float w; memcpy(&w, p, 4); glLineWidth(w); break; }
        case DL_OP_POLYGON_OFFSET:{ const float* v = (const float*)p; glPolygonOffset(v[0], v[1]); break; }
        default: break;
        }
    }

    ctx->listNestDepth--;
}

void APIENTRY glCallLists(GLsizei n, GLenum type, const GLvoid* lists) {
    I855GLContext* ctx = i855gl_ctx();
    int i;
    if (!ctx || !lists || n <= 0) return;
    for (i = 0; i < n; ++i) {
        GLuint id = 0;
        switch (type) {
        case GL_BYTE:           id = (GLuint)((const GLbyte*)lists)[i]; break;
        case GL_UNSIGNED_BYTE:  id = (GLuint)((const GLubyte*)lists)[i]; break;
        case GL_SHORT:          id = (GLuint)((const GLshort*)lists)[i]; break;
        case GL_UNSIGNED_SHORT: id = (GLuint)((const GLushort*)lists)[i]; break;
        case GL_INT:            id = (GLuint)((const GLint*)lists)[i]; break;
        case GL_UNSIGNED_INT:   id = ((const GLuint*)lists)[i]; break;
        default:                return;
        }
        glCallList(ctx->listBase + id);
    }
}

/* =========================================================================
 * Attribute Stack, Queries, Flush, ReadPixels
 * ========================================================================= */

void APIENTRY glPushAttrib(GLbitfield mask) {
    I855GLContext* ctx = i855gl_ctx();
    GLAttribSnap* s;
    int i;
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_PUSH_ATTRIB, &mask, sizeof(mask));
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (ctx->attribTop >= I855GL_ATTRIB_STACK) { ctx->lastError = GL_STACK_OVERFLOW; return; }
    s = &ctx->attribStack[ctx->attribTop++];
    s->mask = mask;
    s->depthTest = ctx->depthTest; s->depthMask = ctx->depthMask; s->depthFunc = ctx->depthFunc;
    s->blend = ctx->blend; s->blendSrcRgb = ctx->blendSrcRgb; s->blendDstRgb = ctx->blendDstRgb;
    s->blendSrcA = ctx->blendSrcA; s->blendDstA = ctx->blendDstA;
    s->alphaTest = ctx->alphaTest; s->alphaFunc = ctx->alphaFunc; s->alphaRef = ctx->alphaRef;
    s->cullFace = ctx->cullFace; s->cullMode = ctx->cullMode; s->frontFace = ctx->frontFace;
    s->fog = ctx->fog; s->fogMode = ctx->fogMode; s->fogDensity = ctx->fogDensity;
    s->fogStart = ctx->fogStart; s->fogEnd = ctx->fogEnd; memcpy(s->fogColor, ctx->fogColor, 16);
    s->lighting = ctx->lighting; s->colorMaterial = ctx->colorMaterial;
    s->normalize = ctx->normalize; s->rescaleNormal = ctx->rescaleNormal;
    for (i = 0; i < I855GL_MAX_LIGHTS; ++i) s->lightEnabled[i] = ctx->lights[i].enabled;
    s->scissorTest = ctx->scissorTest; s->scX = ctx->scX; s->scY = ctx->scY; s->scW = ctx->scW; s->scH = ctx->scH;
    s->logicOpEnabled = ctx->logicOpEnabled; s->logicOp = ctx->logicOp;
    memcpy(s->colorMask, ctx->colorMask, sizeof(s->colorMask));
    s->shadeModel = ctx->shadeModel;
    s->polyOffsetFill = ctx->polyOffsetFill; s->polyOffsetFactor = ctx->polyOffsetFactor; s->polyOffsetUnits = ctx->polyOffsetUnits;
    s->lineWidth = ctx->lineWidth; s->pointSize = ctx->pointSize;
    for (i = 0; i < I855GL_MAX_TEX_UNITS; ++i) {
        s->texEnabled[i] = ctx->texUnits[i].enabled;
        s->boundTex[i]   = ctx->texUnits[i].boundTex;
        s->texEnvMode[i] = ctx->texUnits[i].envMode;
    }
    memcpy(s->curColor, ctx->curColor, 16);
    memcpy(s->clearColor, ctx->clearColor, 16);
    s->clearDepth = ctx->clearDepth;
}

void APIENTRY glPopAttrib(void) {
    I855GLContext* ctx = i855gl_ctx();
    const GLAttribSnap* s;
    GLbitfield m;
    int i;
    if (!ctx) return;
    if (ctx->compilingList) {
        dl_record_bytes(ctx, DL_OP_POP_ATTRIB, NULL, 0);
        if (ctx->compileMode == GL_COMPILE) return;
    }
    if (ctx->attribTop <= 0) { ctx->lastError = GL_STACK_UNDERFLOW; return; }
    s = &ctx->attribStack[--ctx->attribTop];
    m = s->mask;
    if (m & 0x00002000u) { /* GL_ENABLE_BIT */
        ctx->depthTest = s->depthTest; ctx->blend = s->blend; ctx->alphaTest = s->alphaTest;
        ctx->cullFace = s->cullFace; ctx->fog = s->fog; ctx->lighting = s->lighting;
        ctx->colorMaterial = s->colorMaterial; ctx->normalize = s->normalize; ctx->rescaleNormal = s->rescaleNormal;
        ctx->scissorTest = s->scissorTest; ctx->logicOpEnabled = s->logicOpEnabled;
        ctx->polyOffsetFill = s->polyOffsetFill;
        for (i = 0; i < I855GL_MAX_LIGHTS; ++i) ctx->lights[i].enabled = s->lightEnabled[i];
        for (i = 0; i < I855GL_MAX_TEX_UNITS; ++i) ctx->texUnits[i].enabled = s->texEnabled[i];
    }
    if (m & 0x00000100u) { /* GL_DEPTH_BUFFER_BIT */
        ctx->depthTest = s->depthTest; ctx->depthMask = s->depthMask; ctx->depthFunc = s->depthFunc;
        ctx->clearDepth = s->clearDepth;
    }
    if (m & 0x00004000u) { /* GL_COLOR_BUFFER_BIT */
        ctx->blend = s->blend; ctx->blendSrcRgb = s->blendSrcRgb; ctx->blendDstRgb = s->blendDstRgb;
        ctx->blendSrcA = s->blendSrcA; ctx->blendDstA = s->blendDstA;
        ctx->alphaTest = s->alphaTest; ctx->alphaFunc = s->alphaFunc; ctx->alphaRef = s->alphaRef;
        ctx->logicOpEnabled = s->logicOpEnabled; ctx->logicOp = s->logicOp;
        memcpy(ctx->colorMask, s->colorMask, sizeof(ctx->colorMask));
        memcpy(ctx->clearColor, s->clearColor, 16);
    }
    if (m & 0x00000008u) { /* GL_POLYGON_BIT */
        ctx->cullFace = s->cullFace; ctx->cullMode = s->cullMode; ctx->frontFace = s->frontFace;
        ctx->polyOffsetFill = s->polyOffsetFill; ctx->polyOffsetFactor = s->polyOffsetFactor; ctx->polyOffsetUnits = s->polyOffsetUnits;
    }
    if (m & 0x00000080u) { /* GL_FOG_BIT */
        ctx->fog = s->fog; ctx->fogMode = s->fogMode; ctx->fogDensity = s->fogDensity;
        ctx->fogStart = s->fogStart; ctx->fogEnd = s->fogEnd; memcpy(ctx->fogColor, s->fogColor, 16);
    }
    if (m & 0x00000040u) { /* GL_LIGHTING_BIT */
        ctx->lighting = s->lighting; ctx->colorMaterial = s->colorMaterial; ctx->shadeModel = s->shadeModel;
        for (i = 0; i < I855GL_MAX_LIGHTS; ++i) ctx->lights[i].enabled = s->lightEnabled[i];
    }
    if (m & 0x00080000u) { /* GL_SCISSOR_BIT */
        ctx->scissorTest = s->scissorTest; ctx->scX = s->scX; ctx->scY = s->scY; ctx->scW = s->scW; ctx->scH = s->scH;
    }
    if (m & 0x00000004u) ctx->lineWidth = s->lineWidth; /* GL_LINE_BIT */
    if (m & 0x00000002u) ctx->pointSize = s->pointSize; /* GL_POINT_BIT */
    if (m & 0x00040000u) { /* GL_TEXTURE_BIT */
        for (i = 0; i < I855GL_MAX_TEX_UNITS; ++i) {
            ctx->texUnits[i].enabled  = s->texEnabled[i];
            ctx->texUnits[i].boundTex = s->boundTex[i];
            ctx->texUnits[i].envMode  = s->texEnvMode[i];
        }
    }
    if (m & 0x00000001u) { /* GL_CURRENT_BIT */
        memcpy(ctx->curColor, s->curColor, 16);
        ctx->curColorBgra = api_pack_bgra_f(s->curColor[0], s->curColor[1], s->curColor[2], s->curColor[3]);
    }
    ctx->hwStateDirty = 1;
}

void APIENTRY glPushClientAttrib(GLbitfield mask) { (void)mask; }
void APIENTRY glPopClientAttrib(void) {}

void APIENTRY glFlush(void) {
    I855GLContext* ctx = i855gl_ctx();
    if (ctx) hw_flush_batch(ctx, 0);
}

void APIENTRY glFinish(void) {
    I855GLContext* ctx = i855gl_ctx();
    if (ctx) hw_flush_batch(ctx, 1);
}

void APIENTRY glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid* pixels) {
    I855GLContext* ctx = i855gl_ctx();
    if (ctx) hw_read_pixels(ctx, x, y, width, height, format, type, pixels);
}

void APIENTRY glDrawBuffer(GLenum mode) { (void)mode; }
void APIENTRY glReadBuffer(GLenum mode) { (void)mode; }

GLenum APIENTRY glGetError(void) {
    I855GLContext* ctx = i855gl_ctx();
    GLenum err;
    if (!ctx) return GL_NO_ERROR;
    err = ctx->lastError;
    ctx->lastError = GL_NO_ERROR;
    return err;
}

const GLubyte* APIENTRY glGetString(GLenum name) {
    switch (name) {
    case GL_VENDOR:     return (const GLubyte*)"Intel / WinPOPBit";
    case GL_RENDERER:   return (const GLubyte*)"Intel(R) 855GM (i855kmdod HW 3D)";
    case GL_VERSION:    return (const GLubyte*)"1.3.0 i855gl32";
    case GL_EXTENSIONS: return (const GLubyte*)"GL_ARB_multitexture GL_ARB_texture_env_combine GL_ARB_texture_env_add GL_ARB_vertex_buffer_object GL_EXT_blend_func_separate GL_EXT_rescale_normal GL_EXT_compiled_vertex_array GL_SGIS_generate_mipmap";
    default:            return (const GLubyte*)"";
    }
}

void APIENTRY glGetIntegerv(GLenum pname, GLint* params) {
    I855GLContext* ctx = i855gl_ctx();
    if (!params) return;
    if (!ctx) { params[0] = 0; return; }
    switch (pname) {
    case GL_MAX_TEXTURE_SIZE:           params[0] = 2048; break;
    case GL_MAX_TEXTURE_UNITS:          params[0] = I855GL_MAX_TEX_UNITS; break;
    case GL_MAX_LIGHTS:                 params[0] = I855GL_MAX_LIGHTS; break;
    case GL_MAX_MODELVIEW_STACK_DEPTH:  params[0] = I855GL_MV_STACK_DEPTH; break;
    case GL_MAX_PROJECTION_STACK_DEPTH: params[0] = I855GL_PJ_STACK_DEPTH; break;
    case GL_MAX_TEXTURE_STACK_DEPTH:    params[0] = I855GL_TX_STACK_DEPTH; break;
    case GL_MAX_LIST_NESTING:           params[0] = 32; break;
    case GL_VIEWPORT:                   params[0] = ctx->vpX; params[1] = ctx->vpY; params[2] = ctx->vpW; params[3] = ctx->vpH; break;
    case GL_SCISSOR_BOX:                params[0] = ctx->scX; params[1] = ctx->scY; params[2] = ctx->scW; params[3] = ctx->scH; break;
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: params[0] = 8; break;
    case GL_DEPTH_BITS:                 params[0] = 24; break;
    case GL_STENCIL_BITS:               params[0] = 8; break;
    case GL_MATRIX_MODE:                params[0] = (GLint)ctx->matrixMode; break;
    case GL_SHADE_MODEL:                params[0] = (GLint)ctx->shadeModel; break;
    case GL_BLEND_SRC:                  params[0] = (GLint)ctx->blendSrcRgb; break;
    case GL_BLEND_DST:                  params[0] = (GLint)ctx->blendDstRgb; break;
    case GL_DEPTH_FUNC:                 params[0] = (GLint)ctx->depthFunc; break;
    case GL_DEPTH_WRITEMASK:            params[0] = ctx->depthMask; break;
    case GL_CULL_FACE_MODE:             params[0] = (GLint)ctx->cullMode; break;
    case GL_FRONT_FACE:                 params[0] = (GLint)ctx->frontFace; break;
    case GL_ALPHA_TEST_FUNC:            params[0] = (GLint)ctx->alphaFunc; break;
    case GL_TEXTURE_BINDING_2D:         params[0] = (GLint)ctx->texUnits[ctx->activeTexUnit].boundTex; break;
    case GL_ACTIVE_TEXTURE:             params[0] = (GLint)(GL_TEXTURE0 + ctx->activeTexUnit); break;
    case GL_CLIENT_ACTIVE_TEXTURE:      params[0] = (GLint)(GL_TEXTURE0 + ctx->clientActiveTexUnit); break;
    case GL_NUM_EXTENSIONS:             params[0] = 0; break;
    default:                            params[0] = 0; break;
    }
}

void APIENTRY glGetFloatv(GLenum pname, GLfloat* params) {
    I855GLContext* ctx = i855gl_ctx();
    if (!params) return;
    if (!ctx) { params[0] = 0.0f; return; }
    switch (pname) {
    case GL_MODELVIEW_MATRIX:  memcpy(params, ctx->mvStack[ctx->mvTop], 16 * sizeof(float)); break;
    case GL_PROJECTION_MATRIX: memcpy(params, ctx->pjStack[ctx->pjTop], 16 * sizeof(float)); break;
    case GL_TEXTURE_MATRIX:    memcpy(params, ctx->txStack[ctx->activeTexUnit][ctx->txTop[ctx->activeTexUnit]], 16 * sizeof(float)); break;
    case GL_CURRENT_COLOR:     memcpy(params, ctx->curColor, 4 * sizeof(float)); break;
    case GL_DEPTH_RANGE:       params[0] = ctx->depthNear; params[1] = ctx->depthFar; break;
    case GL_ALPHA_TEST_REF:    params[0] = ctx->alphaRef; break;
    case GL_VIEWPORT:          params[0] = (float)ctx->vpX; params[1] = (float)ctx->vpY; params[2] = (float)ctx->vpW; params[3] = (float)ctx->vpH; break;
    default:
    {
        GLint iv = 0;
        glGetIntegerv(pname, &iv);
        params[0] = (float)iv;
        break;
    }
    }
}

void APIENTRY glGetDoublev(GLenum pname, GLdouble* params) {
    float f[16];
    int n = 1, i;
    if (!params) return;
    if (pname == GL_MODELVIEW_MATRIX || pname == GL_PROJECTION_MATRIX || pname == GL_TEXTURE_MATRIX) n = 16;
    else if (pname == GL_VIEWPORT || pname == GL_CURRENT_COLOR) n = 4;
    else if (pname == GL_DEPTH_RANGE) n = 2;
    glGetFloatv(pname, f);
    for (i = 0; i < n; ++i) params[i] = (double)f[i];
}

void APIENTRY glGetBooleanv(GLenum pname, GLboolean* params) {
    GLint v[4] = {0, 0, 0, 0};
    if (!params) return;
    glGetIntegerv(pname, v);
    params[0] = v[0] ? GL_TRUE : GL_FALSE;
}

/* Extra stubs for rarely-used GL 1.1 legacy functions so apps never fail to link */
void APIENTRY glClipPlane(GLenum plane, const GLdouble* equation) { (void)plane; (void)equation; }
void APIENTRY glTexGeni(GLenum coord, GLenum pname, GLint param) { (void)coord; (void)pname; (void)param; }
void APIENTRY glTexGenf(GLenum coord, GLenum pname, GLfloat param) { (void)coord; (void)pname; (void)param; }
void APIENTRY glTexGenfv(GLenum coord, GLenum pname, const GLfloat* params) { (void)coord; (void)pname; (void)params; }
void APIENTRY glTexGend(GLenum coord, GLenum pname, GLdouble param) { (void)coord; (void)pname; (void)param; }
void APIENTRY glTexGendv(GLenum coord, GLenum pname, const GLdouble* params) { (void)coord; (void)pname; (void)params; }
void APIENTRY glPixelTransferf(GLenum pname, GLfloat param) { (void)pname; (void)param; }
void APIENTRY glPixelTransferi(GLenum pname, GLint param) { (void)pname; (void)param; }
void APIENTRY glPixelZoom(GLfloat xfactor, GLfloat yfactor) { (void)xfactor; (void)yfactor; }
void APIENTRY glRasterPos2f(GLfloat x, GLfloat y) { (void)x; (void)y; }
void APIENTRY glRasterPos2i(GLint x, GLint y) { (void)x; (void)y; }
void APIENTRY glRasterPos3f(GLfloat x, GLfloat y, GLfloat z) { (void)x; (void)y; (void)z; }
void APIENTRY glDrawPixels(GLsizei w, GLsizei h, GLenum fmt, GLenum type, const GLvoid* px) { (void)w;(void)h;(void)fmt;(void)type;(void)px; }
void APIENTRY glBitmap(GLsizei w, GLsizei h, GLfloat x0, GLfloat y0, GLfloat xm, GLfloat ym, const GLubyte* bm) { (void)w;(void)h;(void)x0;(void)y0;(void)xm;(void)ym;(void)bm; }
void APIENTRY glPolygonStipple(const GLubyte* mask) { (void)mask; }
void APIENTRY glLineStipple(GLint factor, GLushort pattern) { (void)factor; (void)pattern; }
void APIENTRY glSelectBuffer(GLsizei size, GLuint* buffer) { (void)size; (void)buffer; }
GLint APIENTRY glRenderMode(GLenum mode) { (void)mode; return 0; }
void APIENTRY glInitNames(void) {}
void APIENTRY glLoadName(GLuint name) { (void)name; }
void APIENTRY glPushName(GLuint name) { (void)name; }
void APIENTRY glPopName(void) {}
void APIENTRY glCopyTexImage2D(GLenum target, GLint level, GLenum internalFormat, GLint x, GLint y, GLsizei w, GLsizei h, GLint border) {
    glTexImage2D(target, level, (GLint)internalFormat, w, h, border, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glCopyTexSubImage2D(target, level, 0, 0, x, y, w, h);
}
void APIENTRY glTexImage1D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type, const GLvoid* pixels) {
    (void)target;(void)level;(void)internalformat;(void)width;(void)border;(void)format;(void)type;(void)pixels;
}
void APIENTRY glGetTexParameteriv(GLenum target, GLenum pname, GLint* params) { (void)target; (void)pname; if (params) params[0] = 0; }
void APIENTRY glGetTexLevelParameteriv(GLenum target, GLint level, GLenum pname, GLint* params) { (void)target; (void)level; (void)pname; if (params) params[0] = 0; }
void APIENTRY glGetTexImage(GLenum target, GLint level, GLenum format, GLenum type, GLvoid* pixels) { (void)target;(void)level;(void)format;(void)type;(void)pixels; }
void APIENTRY glPrioritizeTextures(GLsizei n, const GLuint* textures, const GLclampf* priorities) { (void)n;(void)textures;(void)priorities; }
GLboolean APIENTRY glAreTexturesResident(GLsizei n, const GLuint* textures, GLboolean* residences) {
    int i; (void)textures;
    if (residences) for (i = 0; i < n; ++i) residences[i] = GL_TRUE;
    return GL_TRUE;
}
void APIENTRY glInterleavedArrays(GLenum format, GLsizei stride, const GLvoid* pointer) { (void)format;(void)stride;(void)pointer; }
void APIENTRY glArrayElement(GLint i) { (void)i; }
void APIENTRY glEdgeFlag(GLboolean flag) { (void)flag; }
void APIENTRY glClearIndex(GLfloat c) { (void)c; }
void APIENTRY glIndexi(GLint c) { (void)c; }
void APIENTRY glAccum(GLenum op, GLfloat value) { (void)op; (void)value; }
void APIENTRY glClearAccum(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r;(void)g;(void)b;(void)a; }
void APIENTRY glGetLightfv(GLenum light, GLenum pname, GLfloat* params) { (void)light;(void)pname; if (params) params[0]=0; }
void APIENTRY glGetMaterialfv(GLenum face, GLenum pname, GLfloat* params) { (void)face;(void)pname; if (params) params[0]=0; }
void APIENTRY glGetTexEnviv(GLenum target, GLenum pname, GLint* params) { (void)target;(void)pname; if (params) params[0]=GL_MODULATE; }
void APIENTRY glGetTexEnvfv(GLenum target, GLenum pname, GLfloat* params) { (void)target;(void)pname; if (params) params[0]=0; }
void APIENTRY glFogCoordfEXT(GLfloat coord) { (void)coord; }
void APIENTRY glSecondaryColor3fEXT(GLfloat r, GLfloat g, GLfloat b) { (void)r;(void)g;(void)b; }
