/*
 * i855gl_tnl.c — Matrix Math, Fixed-Function Lighting, Frustum Clipping,
 *                Backface Culling, Vertex Fog, and Gen 2 Vertex Packing
 */
#include "i855gl_internal.h"
#include <float.h>

#define I855_W_CLIP_MIN 0.001f

void mat4_identity(float* m) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* Column-major OpenGL 4x4 matrix multiply: out = a * b */
void mat4_mul(float* out, const float* a, const float* b) {
    float tmp[16];
    int col, row;
    for (col = 0; col < 4; ++col) {
        for (row = 0; row < 4; ++row) {
            tmp[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    memcpy(out, tmp, sizeof(tmp));
}

void tnl_update_mvp(I855GLContext* ctx) {
    if (!ctx->mvpDirty) return;
    mat4_mul(ctx->mvp, ctx->pjStack[ctx->pjTop], ctx->mvStack[ctx->mvTop]);
    ctx->mvpDirty = 0;
}

static int mat4_is_identity(const float* m) {
    return (m[0] == 1.0f && m[5] == 1.0f && m[10] == 1.0f && m[15] == 1.0f &&
            m[1] == 0.0f && m[2] == 0.0f && m[3] == 0.0f &&
            m[4] == 0.0f && m[6] == 0.0f && m[7] == 0.0f &&
            m[8] == 0.0f && m[9] == 0.0f && m[11] == 0.0f &&
            m[12] == 0.0f && m[13] == 0.0f && m[14] == 0.0f);
}

static __forceinline uint32_t f2u(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static __forceinline uint32_t pack_bgra_clamped(float r, float g, float b, float a) {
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

static __forceinline int is_finite_f(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return (u & 0x7F800000u) != 0x7F800000u;
}

typedef struct {
    float cx, cy, cz, cw;
    float r, g, b, a;
    uint32_t bgra;
    float fog;
    float u[I855GL_MAX_TEX_UNITS];
    float v[I855GL_MAX_TEX_UNITS];
    uint8_t outcode;
} ClipVtx;

static __forceinline uint8_t calc_outcode(float x, float y, float z, float w) {
    uint8_t c = 0;
    if (!is_finite_f(x) || !is_finite_f(y) || !is_finite_f(z) || !is_finite_f(w)) return 0x7Fu;
    if (w < I855_W_CLIP_MIN) c |= 0x40;
    if (x < -w) c |= 0x01;
    if (x >  w) c |= 0x02;
    if (y < -w) c |= 0x04;
    if (y >  w) c |= 0x08;
    if (z < -w) c |= 0x10;
    if (z >  w) c |= 0x20;
    return c;
}

/* Scratch transformed vertex buffer & packed HW vertex buffer */
static ClipVtx*  g_clipBuf = NULL;
static uint32_t  g_clipCap = 0;
static uint32_t* g_hwVtxBuf = NULL;
static uint32_t  g_hwVtxCap = 0;

static int ensure_clip_buf(uint32_t n) {
    if (n <= g_clipCap) return 1;
    {
        uint32_t nc = n + 1024u;
        ClipVtx* p = (ClipVtx*)realloc(g_clipBuf, nc * sizeof(ClipVtx));
        if (!p) return 0;
        g_clipBuf = p;
        g_clipCap = nc;
        return 1;
    }
}

static int ensure_hw_vtx_buf(uint32_t dwords) {
    if (dwords <= g_hwVtxCap) return 1;
    {
        uint32_t nc = dwords + 4096u;
        uint32_t* p = (uint32_t*)realloc(g_hwVtxBuf, nc * sizeof(uint32_t));
        if (!p) return 0;
        g_hwVtxBuf = p;
        g_hwVtxCap = nc;
        return 1;
    }
}

/* Compute normal matrix = inverse-transpose of upper 3x3 of MV (falls back to upper 3x3 if singular) */
static void compute_normal_mat3(const float* mv, float* nm) {
    float a00 = mv[0], a01 = mv[4], a02 = mv[8];
    float a10 = mv[1], a11 = mv[5], a12 = mv[9];
    float a20 = mv[2], a21 = mv[6], a22 = mv[10];
    float c00 = a11 * a22 - a12 * a21;
    float c01 = -(a10 * a22 - a12 * a20);
    float c02 = a10 * a21 - a11 * a20;
    float det = a00 * c00 + a01 * c01 + a02 * c02;
    if (fabsf(det) < 1e-10f) {
        nm[0] = a00; nm[1] = a01; nm[2] = a02;
        nm[3] = a10; nm[4] = a11; nm[5] = a12;
        nm[6] = a20; nm[7] = a21; nm[8] = a22;
        return;
    }
    {
        float inv = 1.0f / det;
        /* Inverse-transpose has cofactor(row, col) / det at (row, col) */
        nm[0] = c00 * inv;
        nm[1] = c01 * inv;
        nm[2] = c02 * inv;
        nm[3] = -(a01 * a22 - a02 * a21) * inv;
        nm[4] =  (a00 * a22 - a02 * a20) * inv;
        nm[5] = -(a00 * a21 - a01 * a20) * inv;
        nm[6] =  (a01 * a12 - a02 * a11) * inv;
        nm[7] = -(a00 * a12 - a02 * a10) * inv;
        nm[8] =  (a00 * a11 - a01 * a10) * inv;
    }
}

static void transform_vertices(
    I855GLContext* ctx,
    const GLInputVtx* inVerts,
    uint32_t count,
    int texActive0,
    int texActive1,
    int useCtxColor,
    int skipOutcode
    )
{
    const float* mvp = ctx->mvp;
    const float* mv  = ctx->mvStack[ctx->mvTop];
    int needEye = (ctx->lighting || ctx->fog);
    int txId0 = (!texActive0 || mat4_is_identity(ctx->txStack[0][ctx->txTop[0]]));
    int txId1 = (!texActive1 || mat4_is_identity(ctx->txStack[1][ctx->txTop[1]]));
    const float* tm0 = ctx->txStack[0][ctx->txTop[0]];
    const float* tm1 = ctx->txStack[1][ctx->txTop[1]];
    float ccR = ctx->curColor[0], ccG = ctx->curColor[1], ccB = ctx->curColor[2], ccA = ctx->curColor[3];
    uint32_t ccBgra = ctx->curColorBgra;
    float fogDenom = ctx->fogEnd - ctx->fogStart;
    float invFogDenom = (fabsf(fogDenom) > 1e-6f) ? (1.0f / fogDenom) : 0.0f;
    float nm[9];
    uint32_t i;

    if (!ctx->lighting && !ctx->fog && txId0 && !texActive1) {
        /* Ultra-fast path for GUI, text, sky, unlit chunks, and ClassiCube */
        const float m0  = mvp[0],  m1  = mvp[1],  m2  = mvp[2],  m3  = mvp[3];
        const float m4  = mvp[4],  m5  = mvp[5],  m6  = mvp[6],  m7  = mvp[7];
        const float m8  = mvp[8],  m9  = mvp[9],  m10 = mvp[10], m11 = mvp[11];
        const float m12 = mvp[12], m13 = mvp[13], m14 = mvp[14], m15 = mvp[15];
        for (i = 0; i < count; ++i) {
            const GLInputVtx* v = &inVerts[i];
            ClipVtx* o = &g_clipBuf[i];
            float x = v->x, y = v->y, z = v->z, w = v->w;
            o->cx = m0 * x + m4 * y + m8  * z + m12 * w;
            o->cy = m1 * x + m5 * y + m9  * z + m13 * w;
            o->cz = m2 * x + m6 * y + m10 * z + m14 * w;
            o->cw = m3 * x + m7 * y + m11 * z + m15 * w;
            o->outcode = skipOutcode ? 0u : calc_outcode(o->cx, o->cy, o->cz, o->cw);
            o->bgra = useCtxColor ? ccBgra : v->bgra;
            if (!skipOutcode) {
                if (useCtxColor) {
                    o->r = ccR; o->g = ccG; o->b = ccB; o->a = ccA;
                } else {
                    o->r = v->r; o->g = v->g; o->b = v->b; o->a = v->a;
                }
            }
            o->fog = 1.0f;
            if (texActive0) {
                o->u[0] = v->u[0];
                o->v[0] = v->v[0];
            }
        }
        return;
    }

    if (!ctx->lighting && ctx->fog && txId0 && !texActive1) {
        /* Fast path for fogged unlit 3D terrain chunks (Minecraft Beta 1.7.3) */
        const float m0  = mvp[0],  m1  = mvp[1],  m2  = mvp[2],  m3  = mvp[3];
        const float m4  = mvp[4],  m5  = mvp[5],  m6  = mvp[6],  m7  = mvp[7];
        const float m8  = mvp[8],  m9  = mvp[9],  m10 = mvp[10], m11 = mvp[11];
        const float m12 = mvp[12], m13 = mvp[13], m14 = mvp[14], m15 = mvp[15];
        const float mv2 = mv[2], mv6 = mv[6], mv10 = mv[10], mv14 = mv[14];
        const GLenum fogMode = ctx->fogMode;
        const float fogEnd = ctx->fogEnd;
        const float fogDensity = ctx->fogDensity;
        for (i = 0; i < count; ++i) {
            const GLInputVtx* v = &inVerts[i];
            ClipVtx* o = &g_clipBuf[i];
            float x = v->x, y = v->y, z = v->z, w = v->w;
            float ez = mv2 * x + mv6 * y + mv10 * z + mv14 * w;
            float d = fabsf(ez);
            float f = 1.0f;
            o->cx = m0 * x + m4 * y + m8  * z + m12 * w;
            o->cy = m1 * x + m5 * y + m9  * z + m13 * w;
            o->cz = m2 * x + m6 * y + m10 * z + m14 * w;
            o->cw = m3 * x + m7 * y + m11 * z + m15 * w;
            o->outcode = skipOutcode ? 0u : calc_outcode(o->cx, o->cy, o->cz, o->cw);
            o->bgra = useCtxColor ? ccBgra : v->bgra;
            if (!skipOutcode) {
                if (useCtxColor) {
                    o->r = ccR; o->g = ccG; o->b = ccB; o->a = ccA;
                } else {
                    o->r = v->r; o->g = v->g; o->b = v->b; o->a = v->a;
                }
            }
            if (fogMode == GL_LINEAR) {
                f = (invFogDenom != 0.0f) ? ((fogEnd - d) * invFogDenom) : 1.0f;
            } else if (fogMode == GL_EXP) {
                f = expf(-(fogDensity * d));
            } else if (fogMode == GL_EXP2) {
                float dd = fogDensity * d;
                f = expf(-(dd * dd));
            }
            if (f < 0.0f) f = 0.0f; else if (f > 1.0f) f = 1.0f;
            o->fog = f;
            if (texActive0) {
                o->u[0] = v->u[0];
                o->v[0] = v->v[0];
            }
        }
        return;
    }

    if (ctx->lighting) {
        compute_normal_mat3(mv, nm);
    }

    for (i = 0; i < count; ++i) {
        const GLInputVtx* v = &inVerts[i];
        ClipVtx* o = &g_clipBuf[i];
        float x = v->x, y = v->y, z = v->z, w = v->w;
        float ex = 0.0f, ey = 0.0f, ez = 0.0f;
        float vr = useCtxColor ? ccR : v->r;
        float vg = useCtxColor ? ccG : v->g;
        float vb = useCtxColor ? ccB : v->b;
        float va = useCtxColor ? ccA : v->a;

        /* Clip position = MVP * pos */
        o->cx = mvp[0] * x + mvp[4] * y + mvp[8]  * z + mvp[12] * w;
        o->cy = mvp[1] * x + mvp[5] * y + mvp[9]  * z + mvp[13] * w;
        o->cz = mvp[2] * x + mvp[6] * y + mvp[10] * z + mvp[14] * w;
        o->cw = mvp[3] * x + mvp[7] * y + mvp[11] * z + mvp[15] * w;
        o->outcode = skipOutcode ? 0u : calc_outcode(o->cx, o->cy, o->cz, o->cw);

        if (needEye) {
            ex = mv[0] * x + mv[4] * y + mv[8]  * z + mv[12] * w;
            ey = mv[1] * x + mv[5] * y + mv[9]  * z + mv[13] * w;
            ez = mv[2] * x + mv[6] * y + mv[10] * z + mv[14] * w;
        }

        /* Color / Fixed-Function Lighting */
        if (!ctx->lighting) {
            o->r = vr; o->g = vg; o->b = vb; o->a = va;
            o->bgra = useCtxColor ? ccBgra : v->bgra;
        } else {
            float vcol[4] = { vr, vg, vb, va };
            float nx = nm[0] * v->nx + nm[1] * v->ny + nm[2] * v->nz;
            float ny = nm[3] * v->nx + nm[4] * v->ny + nm[5] * v->nz;
            float nz = nm[6] * v->nx + nm[7] * v->ny + nm[8] * v->nz;
            float nlen = sqrtf(nx * nx + ny * ny + nz * nz);
            if (nlen > 1e-6f) {
                float inv = 1.0f / nlen;
                nx *= inv; ny *= inv; nz *= inv;
            }
            const float* mAmb = (ctx->colorMaterial && (ctx->colorMatMode == GL_AMBIENT || ctx->colorMatMode == GL_AMBIENT_AND_DIFFUSE))
                                ? vcol : ctx->matAmbient;
            const float* mDif = (ctx->colorMaterial && (ctx->colorMatMode == GL_DIFFUSE || ctx->colorMatMode == GL_AMBIENT_AND_DIFFUSE))
                                ? vcol : ctx->matDiffuse;
            float cr = ctx->matEmission[0] + ctx->lightModelAmbient[0] * mAmb[0];
            float cg = ctx->matEmission[1] + ctx->lightModelAmbient[1] * mAmb[1];
            float cb = ctx->matEmission[2] + ctx->lightModelAmbient[2] * mAmb[2];
            int li;
            for (li = 0; li < I855GL_MAX_LIGHTS; ++li) {
                const GLLight* L = &ctx->lights[li];
                float lx, ly, lz, llen, ndotl;
                if (!L->enabled) continue;
                if (L->position[3] == 0.0f) {
                    lx = L->position[0]; ly = L->position[1]; lz = L->position[2];
                } else {
                    lx = L->position[0] - ex; ly = L->position[1] - ey; lz = L->position[2] - ez;
                }
                llen = sqrtf(lx * lx + ly * ly + lz * lz);
                if (llen > 1e-6f) {
                    float inv = 1.0f / llen;
                    lx *= inv; ly *= inv; lz *= inv;
                }
                ndotl = nx * lx + ny * ly + nz * lz;
                if (ndotl < 0.0f) ndotl = 0.0f;
                cr += L->ambient[0] * mAmb[0] + ndotl * L->diffuse[0] * mDif[0];
                cg += L->ambient[1] * mAmb[1] + ndotl * L->diffuse[1] * mDif[1];
                cb += L->ambient[2] * mAmb[2] + ndotl * L->diffuse[2] * mDif[2];
            }
            if (cr > 1.0f) cr = 1.0f; if (cr < 0.0f) cr = 0.0f;
            if (cg > 1.0f) cg = 1.0f; if (cg < 0.0f) cg = 0.0f;
            if (cb > 1.0f) cb = 1.0f; if (cb < 0.0f) cb = 0.0f;
            o->r = cr; o->g = cg; o->b = cb; o->a = mDif[3];
            o->bgra = pack_bgra_clamped(cr, cg, cb, mDif[3]);
        }

        /* Vertex fog factor f in [0..1] (1 = no fog, 0 = full fog) */
        if (ctx->fog) {
            float d = fabsf(ez);
            float f = 1.0f;
            if (ctx->fogMode == GL_LINEAR) {
                f = (invFogDenom != 0.0f) ? ((ctx->fogEnd - d) * invFogDenom) : 1.0f;
            } else if (ctx->fogMode == GL_EXP) {
                f = expf(-(ctx->fogDensity * d));
            } else if (ctx->fogMode == GL_EXP2) {
                float dd = ctx->fogDensity * d;
                f = expf(-(dd * dd));
            }
            if (f < 0.0f) f = 0.0f;
            if (f > 1.0f) f = 1.0f;
            o->fog = f;
        } else {
            o->fog = 1.0f;
        }

        /* Texture coordinates (with optional texture matrix) */
        if (texActive0) {
            if (txId0) {
                o->u[0] = v->u[0];
                o->v[0] = v->v[0];
            } else {
                float tu = v->u[0], tv = v->v[0];
                o->u[0] = tm0[0] * tu + tm0[4] * tv + tm0[12];
                o->v[0] = tm0[1] * tu + tm0[5] * tv + tm0[13];
            }
        }
        if (texActive1) {
            if (txId1) {
                o->u[1] = v->u[1];
                o->v[1] = v->v[1];
            } else {
                float tu = v->u[1], tv = v->v[1];
                o->u[1] = tm1[0] * tu + tm1[4] * tv + tm1[12];
                o->v[1] = tm1[1] * tu + tm1[5] * tv + tm1[13];
            }
        }
    }
}

static float clip_plane_dist(const ClipVtx* v, int plane) {
    switch (plane) {
    case 0: return v->cw - I855_W_CLIP_MIN; /* W_NEAR: w >= 0.001 (MUST run first!) */
    case 1: return v->cw + v->cz;           /* Near:   z >= -w */
    case 2: return v->cw - v->cz;           /* Far:    z <=  w */
    case 3: return v->cw + v->cx;           /* Left:   x >= -w */
    case 4: return v->cw - v->cx;           /* Right:  x <=  w */
    case 5: return v->cw + v->cy;           /* Bottom: y >= -w */
    case 6: return v->cw - v->cy;           /* Top:    y <=  w */
    default: return 1.0f;
    }
}

static void lerp_clip_vtx(ClipVtx* out, const ClipVtx* a, const ClipVtx* b, float t, int texMask) {
    out->cx  = a->cx  + t * (b->cx  - a->cx);
    out->cy  = a->cy  + t * (b->cy  - a->cy);
    out->cz  = a->cz  + t * (b->cz  - a->cz);
    out->cw  = a->cw  + t * (b->cw  - a->cw);
    out->r   = a->r   + t * (b->r   - a->r);
    out->g   = a->g   + t * (b->g   - a->g);
    out->b   = a->b   + t * (b->b   - a->b);
    out->a   = a->a   + t * (b->a   - a->a);
    out->bgra = pack_bgra_clamped(out->r, out->g, out->b, out->a);
    out->fog = a->fog + t * (b->fog - a->fog);
    if (texMask & 1) {
        out->u[0] = a->u[0] + t * (b->u[0] - a->u[0]);
        out->v[0] = a->v[0] + t * (b->v[0] - a->v[0]);
    }
    if (texMask & 2) {
        out->u[1] = a->u[1] + t * (b->u[1] - a->u[1]);
        out->v[1] = a->v[1] + t * (b->v[1] - a->v[1]);
    }
    out->outcode = 0;
}

static int clip_triangle_6planes(const ClipVtx* v0, const ClipVtx* v1, const ClipVtx* v2, ClipVtx* outPoly, int texMask) {
    ClipVtx bufA[16], bufB[16];
    ClipVtx* src = bufA;
    ClipVtx* dst = bufB;
    int n = 3, plane;
    if ((v0->outcode == 0x7Fu) || (v1->outcode == 0x7Fu) || (v2->outcode == 0x7Fu)) return 0;
    bufA[0] = *v0; bufA[1] = *v1; bufA[2] = *v2;

    for (plane = 0; plane < 7 && n >= 3; ++plane) {
        int outN = 0, i;
        for (i = 0; i < n; ++i) {
            const ClipVtx* cur  = &src[i];
            const ClipVtx* next = &src[(i + 1) % n];
            float dCur  = clip_plane_dist(cur, plane);
            float dNext = clip_plane_dist(next, plane);
            int inCur   = (dCur  >= 0.0f);
            int inNext  = (dNext >= 0.0f);

            if (inCur) {
                if (outN < 16) dst[outN++] = *cur;
            }
            if (inCur != inNext) {
                float denom = dCur - dNext;
                float t = (fabsf(denom) > 1e-12f) ? (dCur / denom) : 0.0f;
                if (t < 0.0f) t = 0.0f;
                if (t > 1.0f) t = 1.0f;
                if (outN < 16) lerp_clip_vtx(&dst[outN++], cur, next, t, texMask);
            }
        }
        {
            ClipVtx* tmp = src; src = dst; dst = tmp;
            n = outN;
        }
    }

    if (n >= 3) {
        memcpy(outPoly, src, (size_t)n * sizeof(ClipVtx));
    }
    return n;
}

static __forceinline void pack_hw_vtx_ndc(
    uint32_t** pp,
    const ClipVtx* v,
    float rhw, float ndcX, float ndcY,
    int needFogSpec,
    int texActive0,
    int texActive1,
    float halfVpW, float halfVpH, float vpMidX, float vpMidY, float fbHf,
    float zScale, float zBias
    )
{
    uint32_t* p = *pp;
    float sx, sy, sz;
    if (!is_finite_f(rhw) || rhw < 1e-5f) rhw = 1e-5f;
    if (rhw > 1e5f) rhw = 1e5f;
    sx = vpMidX + ndcX * halfVpW;
    sy = fbHf - (vpMidY + ndcY * halfVpH);
    sz = v->cz * rhw * zScale + zBias;
    if (!is_finite_f(sx)) sx = 0.0f;
    if (!is_finite_f(sy)) sy = 0.0f;
    if (!is_finite_f(sz)) sz = 0.5f;
    if (sx < -2048.0f) sx = -2048.0f; else if (sx > 4096.0f) sx = 4096.0f;
    if (sy < -2048.0f) sy = -2048.0f; else if (sy > 4096.0f) sy = 4096.0f;
    if (sz < 0.0f) sz = 0.0f; else if (sz > 1.0f) sz = 1.0f;

    *p++ = f2u(sx);
    *p++ = f2u(sy);
    *p++ = f2u(sz);
    *p++ = f2u(rhw);
    *p++ = v->bgra;
    if (needFogSpec) {
        int fb = (int)(v->fog * 255.0f + 0.5f);
        if (fb < 0) fb = 0; if (fb > 255) fb = 255;
        *p++ = ((uint32_t)fb << 24);
    }
    if (texActive0) {
        float u0 = is_finite_f(v->u[0]) ? v->u[0] : 0.0f;
        float v0 = is_finite_f(v->v[0]) ? v->v[0] : 0.0f;
        *p++ = f2u(u0);
        *p++ = f2u(v0);
    }
    if (texActive1) {
        float u1 = is_finite_f(v->u[1]) ? v->u[1] : 0.0f;
        float v1 = is_finite_f(v->v[1]) ? v->v[1] : 0.0f;
        *p++ = f2u(u1);
        *p++ = f2u(v1);
    }
    *pp = p;
}

static __forceinline void pack_hw_vtx(
    uint32_t** pp,
    const I855GLContext* ctx,
    const ClipVtx* v,
    int needFogSpec,
    int texActive0,
    int texActive1,
    float halfVpW, float halfVpH, float vpMidX, float vpMidY, float fbHf,
    float zScale, float zBias
    )
{
    float cw  = (v->cw >= I855_W_CLIP_MIN) ? v->cw : I855_W_CLIP_MIN;
    float rhw = 1.0f / cw;
    (void)ctx;
    pack_hw_vtx_ndc(pp, v, rhw, v->cx * rhw, v->cy * rhw,
                    needFogSpec, texActive0, texActive1,
                    halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
}

static __forceinline void emit_screen_tri(
    uint32_t** pp,
    uint32_t* outVertCount,
    const I855GLContext* ctx,
    const ClipVtx* a, const ClipVtx* b, const ClipVtx* c,
    int needFogSpec, int texActive0, int texActive1,
    float halfVpW, float halfVpH, float vpMidX, float vpMidY, float fbHf,
    float zScale, float zBias
    )
{
    float cwA, cwB, cwC, rhwA, rhwB, rhwC;
    float ax, ay, bx, by, cx, cy;
    if (ctx->cullFace && ctx->cullMode == GL_FRONT_AND_BACK) return;

    cwA = (a->cw >= I855_W_CLIP_MIN) ? a->cw : I855_W_CLIP_MIN;
    cwB = (b->cw >= I855_W_CLIP_MIN) ? b->cw : I855_W_CLIP_MIN;
    cwC = (c->cw >= I855_W_CLIP_MIN) ? c->cw : I855_W_CLIP_MIN;
    rhwA = 1.0f / cwA;
    rhwB = 1.0f / cwB;
    rhwC = 1.0f / cwC;
    ax = a->cx * rhwA; ay = a->cy * rhwA;
    bx = b->cx * rhwB; by = b->cy * rhwB;
    cx = c->cx * rhwC; cy = c->cy * rhwC;

    if (ctx->cullFace) {
        /* In OpenGL NDC (Y up), CCW has positive cross product */
        float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        int isFront = (ctx->frontFace == GL_CCW) ? (area > 0.0f) : (area < 0.0f);
        if (ctx->cullMode == GL_BACK  && !isFront) return;
        if (ctx->cullMode == GL_FRONT &&  isFront) return;
    }

    pack_hw_vtx_ndc(pp, a, rhwA, ax, ay, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
    pack_hw_vtx_ndc(pp, b, rhwB, bx, by, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
    pack_hw_vtx_ndc(pp, c, rhwC, cx, cy, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
    *outVertCount += 3u;
}

static void emit_clipped_tri(
    uint32_t** pp,
    uint32_t* outVertCount,
    uint32_t* bufCapDwords,
    uint32_t dwordsPerVert,
    const I855GLContext* ctx,
    const ClipVtx* a, const ClipVtx* b, const ClipVtx* c,
    int needFogSpec, int texActive0, int texActive1, int texMask,
    float halfVpW, float halfVpH, float vpMidX, float vpMidY, float fbHf,
    float zScale, float zBias
    )
{
    uint8_t andCode = a->outcode & b->outcode & c->outcode;
    uint8_t orCode  = a->outcode | b->outcode | c->outcode;

    if (andCode != 0) return; /* Completely outside frustum */

    if (orCode == 0) {
        uint32_t used = (uint32_t)(*pp - g_hwVtxBuf);
        if (used + 3u * dwordsPerVert > *bufCapDwords) {
            if (!ensure_hw_vtx_buf(used + 3u * dwordsPerVert + 4096u)) return;
            *bufCapDwords = g_hwVtxCap;
            *pp = g_hwVtxBuf + used;
        }
        emit_screen_tri(pp, outVertCount, ctx, a, b, c, needFogSpec, texActive0, texActive1,
                        halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
    } else {
        ClipVtx poly[16];
        int n = clip_triangle_6planes(a, b, c, poly, texMask);
        int k;
        for (k = 1; k + 1 < n; ++k) {
            uint32_t used = (uint32_t)(*pp - g_hwVtxBuf);
            if (used + 3u * dwordsPerVert > *bufCapDwords) {
                if (!ensure_hw_vtx_buf(used + 3u * dwordsPerVert + 4096u)) return;
                *bufCapDwords = g_hwVtxCap;
                *pp = g_hwVtxBuf + used;
            }
            emit_screen_tri(pp, outVertCount, ctx, &poly[0], &poly[k], &poly[k + 1],
                            needFogSpec, texActive0, texActive1,
                            halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
        }
    }
}

void tnl_submit_verts(I855GLContext* ctx, GLenum mode, const GLInputVtx* verts, uint32_t count, int useCtxColor) {
    tnl_submit_verts_bbox(ctx, mode, verts, count, useCtxColor, NULL);
}

void tnl_submit_verts_bbox(I855GLContext* ctx, GLenum mode, const GLInputVtx* verts, uint32_t count, int useCtxColor, const float* bbox) {
    int texMask = 0, texActive0, texActive1, numTex;
    int needFogSpec;
    int trivialAccept = 0;
    uint32_t dwordsPerVert, outVertCount = 0;
    uint32_t* p;
    uint32_t bufCap;
    float halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias;
    uint32_t i;

    if (!ctx || !ctx->boColor || !verts || count == 0) return;

    tnl_update_mvp(ctx);

    if (bbox) {
        const float* m = ctx->mvp;
        uint8_t aabbAnd = 0xFFu;
        uint8_t aabbOr  = 0u;
        int c;
        for (c = 0; c < 8; ++c) {
            float bx = (c & 1) ? bbox[3] : bbox[0];
            float by = (c & 2) ? bbox[4] : bbox[1];
            float bz = (c & 4) ? bbox[5] : bbox[2];
            float cx = m[0] * bx + m[4] * by + m[8]  * bz + m[12];
            float cy = m[1] * bx + m[5] * by + m[9]  * bz + m[13];
            float cz = m[2] * bx + m[6] * by + m[10] * bz + m[14];
            float cw = m[3] * bx + m[7] * by + m[11] * bz + m[15];
            uint8_t oc = calc_outcode(cx, cy, cz, cw);
            aabbAnd &= oc;
            aabbOr  |= oc;
        }
        if (aabbAnd != 0u) return;
        if (aabbOr  == 0u) trivialAccept = 1;
    }

    if (ctx->texUnits[0].enabled && ctx->texUnits[0].boundTex < I855GL_MAX_TEXTURES && g_textures[ctx->texUnits[0].boundTex].pixels) {
        texMask |= 1;
    }
    if (ctx->texUnits[1].enabled && ctx->texUnits[1].boundTex < I855GL_MAX_TEXTURES && g_textures[ctx->texUnits[1].boundTex].pixels) {
        texMask |= 2;
    }
    needFogSpec = ctx->fog ? 1 : 0;

    hw_emit_state_if_needed(ctx, texMask, needFogSpec);
    texActive0 = ctx->hwCurTexActive[0];
    texActive1 = ctx->hwCurTexActive[1];
    texMask = (texActive0 ? 1 : 0) | (texActive1 ? 2 : 0);
    numTex = texActive0 + texActive1;
    dwordsPerVert = 5u + (needFogSpec ? 1u : 0u) + (uint32_t)numTex * 2u;

    if (!ensure_clip_buf(count)) return;
    transform_vertices(ctx, verts, count, texActive0, texActive1, useCtxColor, trivialAccept);

    halfVpW = (float)ctx->vpW * 0.5f;
    halfVpH = (float)ctx->vpH * 0.5f;
    vpMidX  = (float)ctx->vpX + halfVpW;
    vpMidY  = (float)ctx->vpY + halfVpH;
    fbHf    = (float)ctx->fbHeight;
    zScale  = (ctx->depthFar - ctx->depthNear) * 0.5f;
    zBias   = (ctx->depthFar + ctx->depthNear) * 0.5f;

    /* Reserve generous space in HW vertex staging buffer */
    if (!ensure_hw_vtx_buf(((mode == GL_QUADS && trivialAccept) ? ((count / 4u) * 6u) : (count * 2u)) * dwordsPerVert + 64u * dwordsPerVert)) return;
    bufCap = g_hwVtxCap;
    p = g_hwVtxBuf;

    if (mode == GL_POINTS) {
        for (i = 0; i < count; ++i) {
            if (g_clipBuf[i].outcode == 0) {
                uint32_t used = (uint32_t)(p - g_hwVtxBuf);
                if (used + dwordsPerVert > bufCap) {
                    if (!ensure_hw_vtx_buf(used + dwordsPerVert + 2048u)) return;
                    bufCap = g_hwVtxCap;
                    p = g_hwVtxBuf + used;
                }
                pack_hw_vtx(&p, ctx, &g_clipBuf[i], needFogSpec, texActive0, texActive1,
                            halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                outVertCount++;
            }
        }
        if (outVertCount > 0) {
            hw_emit_prim_triangles(ctx, g_hwVtxBuf, outVertCount, dwordsPerVert, 8u); /* PRIM3D_POINTLIST */
        }
        return;
    }

    if (mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP) {
        uint32_t segCount = 0;
        if (mode == GL_LINES) segCount = count / 2u;
        else if (mode == GL_LINE_STRIP && count >= 2u) segCount = count - 1u;
        else if (mode == GL_LINE_LOOP  && count >= 2u) segCount = count;

        for (i = 0; i < segCount; ++i) {
            uint32_t i0 = (mode == GL_LINES) ? (i * 2u) : i;
            uint32_t i1 = (mode == GL_LINES) ? (i * 2u + 1u) : ((i + 1u) % count);
            ClipVtx va = g_clipBuf[i0], vb = g_clipBuf[i1];
            int plane, rejected = 0;
            if ((va.outcode == 0x7Fu) || (vb.outcode == 0x7Fu) || (va.outcode & vb.outcode) != 0) continue;
            if ((va.outcode | vb.outcode) != 0) {
                for (plane = 0; plane < 7; ++plane) {
                    float da = clip_plane_dist(&va, plane);
                    float db = clip_plane_dist(&vb, plane);
                    if (da < 0.0f && db < 0.0f) { rejected = 1; break; }
                    if (da < 0.0f) {
                        ClipVtx tmp;
                        lerp_clip_vtx(&tmp, &va, &vb, da / (da - db), texMask);
                        va = tmp;
                    } else if (db < 0.0f) {
                        ClipVtx tmp;
                        lerp_clip_vtx(&tmp, &vb, &va, db / (db - da), texMask);
                        vb = tmp;
                    }
                }
            }
            if (!rejected) {
                uint32_t used = (uint32_t)(p - g_hwVtxBuf);
                if (used + 2u * dwordsPerVert > bufCap) {
                    if (!ensure_hw_vtx_buf(used + 2u * dwordsPerVert + 2048u)) return;
                    bufCap = g_hwVtxCap;
                    p = g_hwVtxBuf + used;
                }
                pack_hw_vtx(&p, ctx, &va, needFogSpec, texActive0, texActive1,
                            halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                pack_hw_vtx(&p, ctx, &vb, needFogSpec, texActive0, texActive1,
                            halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                outVertCount += 2u;
            }
        }
        if (outVertCount > 0) {
            hw_emit_prim_triangles(ctx, g_hwVtxBuf, outVertCount, dwordsPerVert, 5u); /* PRIM3D_LINELIST */
        }
        return;
    }

    /* Triangle-based primitives -> Gen 2 PRIM3D_TRILIST */
    switch (mode) {
    case GL_TRIANGLES:
        for (i = 0; i + 2u < count; i += 3u) {
            emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                             &g_clipBuf[i], &g_clipBuf[i + 1], &g_clipBuf[i + 2],
                             needFogSpec, texActive0, texActive1, texMask,
                             halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
        }
        break;
    case GL_QUADS:
        if (ctx->cullFace && ctx->cullMode == GL_FRONT_AND_BACK) break;
        {
            const int doCull = ctx->cullFace;
            const int frontCcw = (ctx->frontFace == GL_CCW);
            const int cullBack = (ctx->cullMode == GL_BACK);
            const size_t vBytes = (size_t)dwordsPerVert * sizeof(uint32_t);
            for (i = 0; i + 3u < count; i += 4u) {
                const ClipVtx* v0 = &g_clipBuf[i];
                const ClipVtx* v1 = &g_clipBuf[i + 1u];
                const ClipVtx* v2 = &g_clipBuf[i + 2u];
                const ClipVtx* v3 = &g_clipBuf[i + 3u];
                if (!trivialAccept) {
                    if ((v0->outcode & v1->outcode & v2->outcode & v3->outcode) != 0u) continue;
                    if ((v0->outcode | v1->outcode | v2->outcode | v3->outcode) != 0u) {
                        emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                                         v0, v1, v2,
                                         needFogSpec, texActive0, texActive1, texMask,
                                         halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                                         v0, v2, v3,
                                         needFogSpec, texActive0, texActive1, texMask,
                                         halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        continue;
                    }
                    {
                        uint32_t used = (uint32_t)(p - g_hwVtxBuf);
                        if (used + 6u * dwordsPerVert > bufCap) {
                            if (!ensure_hw_vtx_buf(used + 6u * dwordsPerVert + 4096u)) return;
                            bufCap = g_hwVtxCap;
                            p = g_hwVtxBuf + used;
                        }
                    }
                }
                {
                    float rhw0 = 1.0f / ((v0->cw >= I855_W_CLIP_MIN) ? v0->cw : I855_W_CLIP_MIN);
                    float rhw1 = 1.0f / ((v1->cw >= I855_W_CLIP_MIN) ? v1->cw : I855_W_CLIP_MIN);
                    float rhw2 = 1.0f / ((v2->cw >= I855_W_CLIP_MIN) ? v2->cw : I855_W_CLIP_MIN);
                    float rhw3 = 1.0f / ((v3->cw >= I855_W_CLIP_MIN) ? v3->cw : I855_W_CLIP_MIN);
                    float x0 = v0->cx * rhw0, y0 = v0->cy * rhw0;
                    float x1 = v1->cx * rhw1, y1 = v1->cy * rhw1;
                    float x2 = v2->cx * rhw2, y2 = v2->cy * rhw2;
                    float x3 = v3->cx * rhw3, y3 = v3->cy * rhw3;
                    int vis1 = 1, vis2 = 1;
                    if (doCull) {
                        float dx20 = x2 - x0, dy20 = y2 - y0;
                        float a1 = (x1 - x0) * dy20 - (y1 - y0) * dx20;
                        float a2 = dx20 * (y3 - y0) - dy20 * (x3 - x0);
                        int f1 = frontCcw ? (a1 > 0.0f) : (a1 < 0.0f);
                        int f2 = frontCcw ? (a2 > 0.0f) : (a2 < 0.0f);
                        vis1 = cullBack ? f1 : !f1;
                        vis2 = cullBack ? f2 : !f2;
                    }
                    if (!vis1 && !vis2) continue;
                    if (vis1 && vis2) {
                        uint32_t pk0[10], pk2[10];
                        uint32_t* q0 = pk0;
                        uint32_t* q2 = pk2;
                        pack_hw_vtx_ndc(&q0, v0, rhw0, x0, y0, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        pack_hw_vtx_ndc(&q2, v2, rhw2, x2, y2, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        memcpy(p, pk0, vBytes); p += dwordsPerVert;
                        pack_hw_vtx_ndc(&p, v1, rhw1, x1, y1, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        memcpy(p, pk2, vBytes); p += dwordsPerVert;
                        memcpy(p, pk0, vBytes); p += dwordsPerVert;
                        memcpy(p, pk2, vBytes); p += dwordsPerVert;
                        pack_hw_vtx_ndc(&p, v3, rhw3, x3, y3, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        outVertCount += 6u;
                    } else if (vis1) {
                        pack_hw_vtx_ndc(&p, v0, rhw0, x0, y0, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        pack_hw_vtx_ndc(&p, v1, rhw1, x1, y1, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        pack_hw_vtx_ndc(&p, v2, rhw2, x2, y2, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        outVertCount += 3u;
                    } else {
                        pack_hw_vtx_ndc(&p, v0, rhw0, x0, y0, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        pack_hw_vtx_ndc(&p, v2, rhw2, x2, y2, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        pack_hw_vtx_ndc(&p, v3, rhw3, x3, y3, needFogSpec, texActive0, texActive1, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        outVertCount += 3u;
                    }
                }
            }
        }
        break;
    case GL_TRIANGLE_STRIP:
        for (i = 0; i + 2u < count; ++i) {
            if ((i & 1u) == 0u) {
                emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                                 &g_clipBuf[i], &g_clipBuf[i + 1], &g_clipBuf[i + 2],
                                 needFogSpec, texActive0, texActive1, texMask,
                                 halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
            } else {
                emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                                 &g_clipBuf[i + 1], &g_clipBuf[i], &g_clipBuf[i + 2],
                                 needFogSpec, texActive0, texActive1, texMask,
                                 halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
            }
        }
        break;
    case GL_TRIANGLE_FAN:
    case GL_POLYGON:
        for (i = 1; i + 1u < count; ++i) {
            emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                             &g_clipBuf[0], &g_clipBuf[i], &g_clipBuf[i + 1],
                             needFogSpec, texActive0, texActive1, texMask,
                             halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
        }
        break;
    case GL_QUAD_STRIP:
        for (i = 0; i + 3u < count; i += 2u) {
            emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                             &g_clipBuf[i], &g_clipBuf[i + 1], &g_clipBuf[i + 3],
                             needFogSpec, texActive0, texActive1, texMask,
                             halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
            emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                             &g_clipBuf[i], &g_clipBuf[i + 3], &g_clipBuf[i + 2],
                             needFogSpec, texActive0, texActive1, texMask,
                             halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
        }
        break;
    default:
        break;
    }

    if (outVertCount > 0) {
        hw_emit_prim_triangles(ctx, g_hwVtxBuf, outVertCount, dwordsPerVert, 0u); /* PRIM3D_TRILIST */
    }
}

static GLInputVtx* g_compactTmp = NULL;
static uint32_t    g_compactTmpCap = 0;

static __forceinline uint32_t pack_fog_byte(
    const float mv2, const float mv6, const float mv10, const float mv14,
    float x, float y, float z,
    GLenum fogMode, float fogEnd, float invFogDenom, float fogDensity
    )
{
    float d = fabsf(mv2 * x + mv6 * y + mv10 * z + mv14);
    float f = 1.0f;
    int fb;
    if (fogMode == GL_LINEAR) {
        f = (invFogDenom != 0.0f) ? ((fogEnd - d) * invFogDenom) : 1.0f;
    } else if (fogMode == GL_EXP) {
        f = expf(-(fogDensity * d));
    } else if (fogMode == GL_EXP2) {
        float dd = fogDensity * d;
        f = expf(-(dd * dd));
    }
    fb = (int)(f * 255.0f + 0.5f);
    if (fb < 0) fb = 0; else if (fb > 255) fb = 255;
    return ((uint32_t)fb << 24);
}

static __forceinline void emit_compact_vtx(
    uint32_t** pp,
    const GLCompactVtx* v,
    float cz, float rhw, float ndcX, float ndcY,
    uint32_t bgra, uint32_t fogDw,
    int needFogSpec, int texActive0,
    float halfVpW, float halfVpH, float vpMidX, float vpMidY, float fbHf,
    float zScale, float zBias
    )
{
    uint32_t* p = *pp;
    float sx, sy, sz;
    if (!is_finite_f(rhw) || rhw < 1e-5f) rhw = 1e-5f;
    else if (rhw > 1e5f) rhw = 1e5f;
    sx = vpMidX + ndcX * halfVpW;
    sy = fbHf - (vpMidY + ndcY * halfVpH);
    sz = cz * rhw * zScale + zBias;
    if (!is_finite_f(sx)) sx = 0.0f;
    else if (sx < -2048.0f) sx = -2048.0f; else if (sx > 4096.0f) sx = 4096.0f;
    if (!is_finite_f(sy)) sy = 0.0f;
    else if (sy < -2048.0f) sy = -2048.0f; else if (sy > 4096.0f) sy = 4096.0f;
    if (!is_finite_f(sz)) sz = 0.5f;
    else if (sz < 0.0f) sz = 0.0f; else if (sz > 1.0f) sz = 1.0f;

    *p++ = f2u(sx);
    *p++ = f2u(sy);
    *p++ = f2u(sz);
    *p++ = f2u(rhw);
    *p++ = bgra;
    if (needFogSpec) *p++ = fogDw;
    if (texActive0) {
        float u0 = is_finite_f(v->u) ? v->u : 0.0f;
        float v0 = is_finite_f(v->v) ? v->v : 0.0f;
        *p++ = f2u(u0);
        *p++ = f2u(v0);
    }
    *pp = p;
}

void tnl_submit_compact_bbox(
    I855GLContext* ctx,
    GLenum mode,
    const GLCompactVtx* verts,
    uint32_t count,
    int useCtxColor,
    int hasTex0,
    const float* bbox
    )
{
    int texMask = 0, texActive0, texActive1;
    int needFogSpec, trivialAccept = 0;
    uint32_t i;

    if (!ctx || !ctx->boColor || !verts || count == 0) return;

    tnl_update_mvp(ctx);

    if (bbox) {
        const float* m = ctx->mvp;
        uint8_t aabbAnd = 0xFFu;
        uint8_t aabbOr  = 0u;
        int c;
        for (c = 0; c < 8; ++c) {
            float bx = (c & 1) ? bbox[3] : bbox[0];
            float by = (c & 2) ? bbox[4] : bbox[1];
            float bz = (c & 4) ? bbox[5] : bbox[2];
            float cx = m[0] * bx + m[4] * by + m[8]  * bz + m[12];
            float cy = m[1] * bx + m[5] * by + m[9]  * bz + m[13];
            float cz = m[2] * bx + m[6] * by + m[10] * bz + m[14];
            float cw = m[3] * bx + m[7] * by + m[11] * bz + m[15];
            uint8_t oc = calc_outcode(cx, cy, cz, cw);
            aabbAnd &= oc;
            aabbOr  |= oc;
        }
        if (aabbAnd != 0u) return;
        if (aabbOr  == 0u) trivialAccept = 1;
    }

    if (ctx->texUnits[0].enabled && ctx->texUnits[0].boundTex < I855GL_MAX_TEXTURES && g_textures[ctx->texUnits[0].boundTex].pixels) {
        texMask |= 1;
    }
    if (ctx->texUnits[1].enabled && ctx->texUnits[1].boundTex < I855GL_MAX_TEXTURES && g_textures[ctx->texUnits[1].boundTex].pixels) {
        texMask |= 2;
    }
    needFogSpec = ctx->fog ? 1 : 0;

    if (mode == GL_QUADS && !ctx->lighting &&
        !((texMask & 2) && ctx->texUnits[1].enabled) &&
        (!(texMask & 1) || mat4_is_identity(ctx->txStack[0][ctx->txTop[0]]))) {
        uint32_t dwordsPerVert, outVertCount = 0;
        uint32_t* p;
        uint32_t bufCap;
        const float* mvp = ctx->mvp;
        const float* mv  = ctx->mvStack[ctx->mvTop];
        const float m0  = mvp[0],  m1  = mvp[1],  m2  = mvp[2],  m3  = mvp[3];
        const float m4  = mvp[4],  m5  = mvp[5],  m6  = mvp[6],  m7  = mvp[7];
        const float m8  = mvp[8],  m9  = mvp[9],  m10 = mvp[10], m11 = mvp[11];
        const float m12 = mvp[12], m13 = mvp[13], m14 = mvp[14], m15 = mvp[15];
        const float mv2 = mv[2], mv6 = mv[6], mv10 = mv[10], mv14 = mv[14];
        const GLenum fogMode = ctx->fogMode;
        const float fogEnd = ctx->fogEnd;
        const float fogDensity = ctx->fogDensity;
        const float fogDenom = fogEnd - ctx->fogStart;
        const float invFogDenom = (fabsf(fogDenom) > 1e-6f) ? (1.0f / fogDenom) : 0.0f;
        const uint32_t ccBgra = ctx->curColorBgra;
        const int doCull = ctx->cullFace;
        const int frontCcw = (ctx->frontFace == GL_CCW);
        const int cullBack = (ctx->cullMode == GL_BACK);
        float halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias;
        size_t vBytes;

        if (doCull && ctx->cullMode == GL_FRONT_AND_BACK) return;

        hw_emit_state_if_needed(ctx, texMask, needFogSpec);
        texActive0 = ctx->hwCurTexActive[0];
        texActive1 = ctx->hwCurTexActive[1];
        if (texActive1) {
            /* Rare dual-texturing fallback */
            goto fallback_expand;
        }
        dwordsPerVert = 5u + (needFogSpec ? 1u : 0u) + (texActive0 ? 2u : 0u);
        vBytes = (size_t)dwordsPerVert * sizeof(uint32_t);
        if (!ensure_hw_vtx_buf(((count / 4u) * 6u + 64u) * dwordsPerVert)) return;
        bufCap = g_hwVtxCap;

        halfVpW = (float)ctx->vpW * 0.5f;
        halfVpH = (float)ctx->vpH * 0.5f;
        vpMidX  = (float)ctx->vpX + halfVpW;
        vpMidY  = (float)ctx->vpY + halfVpH;
        fbHf    = (float)ctx->fbHeight;
        zScale  = (ctx->depthFar - ctx->depthNear) * 0.5f;
        zBias   = (ctx->depthFar + ctx->depthNear) * 0.5f;
        p = g_hwVtxBuf;

        for (i = 0; i + 3u < count; i += 4u) {
            const GLCompactVtx* v0 = &verts[i];
            const GLCompactVtx* v1 = &verts[i + 1u];
            const GLCompactVtx* v2 = &verts[i + 2u];
            const GLCompactVtx* v3 = &verts[i + 3u];
            float cx0 = m0 * v0->x + m4 * v0->y + m8  * v0->z + m12;
            float cy0 = m1 * v0->x + m5 * v0->y + m9  * v0->z + m13;
            float cw0 = m3 * v0->x + m7 * v0->y + m11 * v0->z + m15;
            float cx1 = m0 * v1->x + m4 * v1->y + m8  * v1->z + m12;
            float cy1 = m1 * v1->x + m5 * v1->y + m9  * v1->z + m13;
            float cw1 = m3 * v1->x + m7 * v1->y + m11 * v1->z + m15;
            float cx2 = m0 * v2->x + m4 * v2->y + m8  * v2->z + m12;
            float cy2 = m1 * v2->x + m5 * v2->y + m9  * v2->z + m13;
            float cw2 = m3 * v2->x + m7 * v2->y + m11 * v2->z + m15;
            float cx3 = m0 * v3->x + m4 * v3->y + m8  * v3->z + m12;
            float cy3 = m1 * v3->x + m5 * v3->y + m9  * v3->z + m13;
            float cw3 = m3 * v3->x + m7 * v3->y + m11 * v3->z + m15;
            if (!trivialAccept) {
                float cz0 = m2 * v0->x + m6 * v0->y + m10 * v0->z + m14;
                float cz1 = m2 * v1->x + m6 * v1->y + m10 * v1->z + m14;
                float cz2 = m2 * v2->x + m6 * v2->y + m10 * v2->z + m14;
                float cz3 = m2 * v3->x + m6 * v3->y + m10 * v3->z + m14;
                uint8_t oc0 = calc_outcode(cx0, cy0, cz0, cw0);
                uint8_t oc1 = calc_outcode(cx1, cy1, cz1, cw1);
                uint8_t oc2 = calc_outcode(cx2, cy2, cz2, cw2);
                uint8_t oc3 = calc_outcode(cx3, cy3, cz3, cw3);
                if ((oc0 & oc1 & oc2 & oc3) != 0u) continue;
                if ((oc0 | oc1 | oc2 | oc3) != 0u) {
                    const float inv255 = 1.0f / 255.0f;
                    const GLCompactVtx* vs[4] = { v0, v1, v2, v3 };
                    float cxs[4] = { cx0, cx1, cx2, cx3 };
                    float cys[4] = { cy0, cy1, cy2, cy3 };
                    float czs[4] = { cz0, cz1, cz2, cz3 };
                    float cws[4] = { cw0, cw1, cw2, cw3 };
                    uint8_t ocs[4] = { oc0, oc1, oc2, oc3 };
                    ClipVtx cv[4];
                    int k;
                    for (k = 0; k < 4; ++k) {
                        uint32_t bg = useCtxColor ? ccBgra : vs[k]->bgra;
                        cv[k].cx = cxs[k]; cv[k].cy = cys[k]; cv[k].cz = czs[k]; cv[k].cw = cws[k];
                        cv[k].outcode = ocs[k];
                        cv[k].bgra = bg;
                        cv[k].r = (float)((bg >> 16) & 0xFFu) * inv255;
                        cv[k].g = (float)((bg >> 8)  & 0xFFu) * inv255;
                        cv[k].b = (float)( bg        & 0xFFu) * inv255;
                        cv[k].a = (float)((bg >> 24) & 0xFFu) * inv255;
                        if (needFogSpec) {
                            uint32_t fgDw = pack_fog_byte(mv2, mv6, mv10, mv14, vs[k]->x, vs[k]->y, vs[k]->z, fogMode, fogEnd, invFogDenom, fogDensity);
                            cv[k].fog = (float)(fgDw >> 24) * inv255;
                        } else {
                            cv[k].fog = 1.0f;
                        }
                        if (texActive0) {
                            cv[k].u[0] = hasTex0 ? vs[k]->u : ctx->curTexCoord[0][0];
                            cv[k].v[0] = hasTex0 ? vs[k]->v : ctx->curTexCoord[0][1];
                        }
                    }
                    emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                                     &cv[0], &cv[1], &cv[2],
                                     needFogSpec, texActive0, 0, texActive0 ? 1 : 0,
                                     halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                    emit_clipped_tri(&p, &outVertCount, &bufCap, dwordsPerVert, ctx,
                                     &cv[0], &cv[2], &cv[3],
                                     needFogSpec, texActive0, 0, texActive0 ? 1 : 0,
                                     halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                    continue;
                }
                {
                    uint32_t used = (uint32_t)(p - g_hwVtxBuf);
                    if (used + 6u * dwordsPerVert > bufCap) {
                        if (!ensure_hw_vtx_buf(used + 6u * dwordsPerVert + 4096u)) return;
                        bufCap = g_hwVtxCap;
                        p = g_hwVtxBuf + used;
                    }
                }
            }
            {
                float rhw0 = 1.0f / ((cw0 >= I855_W_CLIP_MIN) ? cw0 : I855_W_CLIP_MIN);
                float rhw1 = 1.0f / ((cw1 >= I855_W_CLIP_MIN) ? cw1 : I855_W_CLIP_MIN);
                float rhw2 = 1.0f / ((cw2 >= I855_W_CLIP_MIN) ? cw2 : I855_W_CLIP_MIN);
                float rhw3 = 1.0f / ((cw3 >= I855_W_CLIP_MIN) ? cw3 : I855_W_CLIP_MIN);
                float x0 = cx0 * rhw0, y0 = cy0 * rhw0;
                float x1 = cx1 * rhw1, y1 = cy1 * rhw1;
                float x2 = cx2 * rhw2, y2 = cy2 * rhw2;
                float x3 = cx3 * rhw3, y3 = cy3 * rhw3;
                int vis1 = 1, vis2 = 1;
                if (doCull) {
                    float dx20 = x2 - x0, dy20 = y2 - y0;
                    float a1 = (x1 - x0) * dy20 - (y1 - y0) * dx20;
                    float a2 = dx20 * (y3 - y0) - dy20 * (x3 - x0);
                    int f1 = frontCcw ? (a1 > 0.0f) : (a1 < 0.0f);
                    int f2 = frontCcw ? (a2 > 0.0f) : (a2 < 0.0f);
                    vis1 = cullBack ? f1 : !f1;
                    vis2 = cullBack ? f2 : !f2;
                }
                if (!vis1 && !vis2) continue;

                {
                    float cz0 = m2 * v0->x + m6 * v0->y + m10 * v0->z + m14;
                    float cz2 = m2 * v2->x + m6 * v2->y + m10 * v2->z + m14;
                    uint32_t c0 = useCtxColor ? ccBgra : v0->bgra;
                    uint32_t c2 = useCtxColor ? ccBgra : v2->bgra;
                    uint32_t fg0 = needFogSpec ? pack_fog_byte(mv2, mv6, mv10, mv14, v0->x, v0->y, v0->z, fogMode, fogEnd, invFogDenom, fogDensity) : 0u;
                    uint32_t fg2 = needFogSpec ? pack_fog_byte(mv2, mv6, mv10, mv14, v2->x, v2->y, v2->z, fogMode, fogEnd, invFogDenom, fogDensity) : 0u;
                    if (vis1 && vis2) {
                        float cz1 = m2 * v1->x + m6 * v1->y + m10 * v1->z + m14;
                        float cz3 = m2 * v3->x + m6 * v3->y + m10 * v3->z + m14;
                        uint32_t c1 = useCtxColor ? ccBgra : v1->bgra;
                        uint32_t c3 = useCtxColor ? ccBgra : v3->bgra;
                        uint32_t fg1 = needFogSpec ? pack_fog_byte(mv2, mv6, mv10, mv14, v1->x, v1->y, v1->z, fogMode, fogEnd, invFogDenom, fogDensity) : 0u;
                        uint32_t fg3 = needFogSpec ? pack_fog_byte(mv2, mv6, mv10, mv14, v3->x, v3->y, v3->z, fogMode, fogEnd, invFogDenom, fogDensity) : 0u;
                        uint32_t pk0[8], pk2[8];
                        uint32_t* q0 = pk0;
                        uint32_t* q2 = pk2;
                        emit_compact_vtx(&q0, v0, cz0, rhw0, x0, y0, c0, fg0, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        emit_compact_vtx(&q2, v2, cz2, rhw2, x2, y2, c2, fg2, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        memcpy(p, pk0, vBytes); p += dwordsPerVert;
                        emit_compact_vtx(&p, v1, cz1, rhw1, x1, y1, c1, fg1, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        memcpy(p, pk2, vBytes); p += dwordsPerVert;
                        memcpy(p, pk0, vBytes); p += dwordsPerVert;
                        memcpy(p, pk2, vBytes); p += dwordsPerVert;
                        emit_compact_vtx(&p, v3, cz3, rhw3, x3, y3, c3, fg3, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        outVertCount += 6u;
                    } else if (vis1) {
                        float cz1 = m2 * v1->x + m6 * v1->y + m10 * v1->z + m14;
                        uint32_t c1 = useCtxColor ? ccBgra : v1->bgra;
                        uint32_t fg1 = needFogSpec ? pack_fog_byte(mv2, mv6, mv10, mv14, v1->x, v1->y, v1->z, fogMode, fogEnd, invFogDenom, fogDensity) : 0u;
                        emit_compact_vtx(&p, v0, cz0, rhw0, x0, y0, c0, fg0, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        emit_compact_vtx(&p, v1, cz1, rhw1, x1, y1, c1, fg1, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        emit_compact_vtx(&p, v2, cz2, rhw2, x2, y2, c2, fg2, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        outVertCount += 3u;
                    } else {
                        float cz3 = m2 * v3->x + m6 * v3->y + m10 * v3->z + m14;
                        uint32_t c3 = useCtxColor ? ccBgra : v3->bgra;
                        uint32_t fg3 = needFogSpec ? pack_fog_byte(mv2, mv6, mv10, mv14, v3->x, v3->y, v3->z, fogMode, fogEnd, invFogDenom, fogDensity) : 0u;
                        emit_compact_vtx(&p, v0, cz0, rhw0, x0, y0, c0, fg0, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        emit_compact_vtx(&p, v2, cz2, rhw2, x2, y2, c2, fg2, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        emit_compact_vtx(&p, v3, cz3, rhw3, x3, y3, c3, fg3, needFogSpec, texActive0, halfVpW, halfVpH, vpMidX, vpMidY, fbHf, zScale, zBias);
                        outVertCount += 3u;
                    }
                }
            }
        }
        if (outVertCount > 0) {
            hw_emit_prim_triangles(ctx, g_hwVtxBuf, outVertCount, dwordsPerVert, 0u);
        }
        return;
    }

fallback_expand:
    if (count > g_compactTmpCap) {
        uint32_t nc = count + 1024u;
        GLInputVtx* np = (GLInputVtx*)realloc(g_compactTmp, nc * sizeof(GLInputVtx));
        if (!np) return;
        g_compactTmp = np;
        g_compactTmpCap = nc;
    }
    {
        const float inv255 = 1.0f / 255.0f;
        float cnX = ctx->curNormal[0], cnY = ctx->curNormal[1], cnZ = ctx->curNormal[2];
        float cu0 = ctx->curTexCoord[0][0], cv0 = ctx->curTexCoord[0][1];
        for (i = 0; i < count; ++i) {
            const GLCompactVtx* s = &verts[i];
            GLInputVtx* d = &g_compactTmp[i];
            uint32_t bg = s->bgra;
            d->x = s->x; d->y = s->y; d->z = s->z; d->w = 1.0f;
            d->nx = cnX; d->ny = cnY; d->nz = cnZ;
            d->r = (float)((bg >> 16) & 0xFFu) * inv255;
            d->g = (float)((bg >> 8)  & 0xFFu) * inv255;
            d->b = (float)( bg        & 0xFFu) * inv255;
            d->a = (float)((bg >> 24) & 0xFFu) * inv255;
            d->bgra = bg;
            d->u[0] = hasTex0 ? s->u : cu0;
            d->v[0] = hasTex0 ? s->v : cv0;
            d->u[1] = 0.0f; d->v[1] = 0.0f;
        }
    }
    tnl_submit_verts_bbox(ctx, mode, g_compactTmp, count, useCtxColor, bbox);
}
