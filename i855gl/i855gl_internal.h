/*
 * i855gl_internal.h — Intel 855GM (Gen 2) Hardware-Accelerated OpenGL 1.3 User-Mode Driver
 * Targets i855kmdod v1.2+ via gdi32.dll!D3DKMTEscape -> PRB0 Ring Buffer & Dynamic GTT.
 */
#ifndef I855GL_INTERNAL_H
#define I855GL_INTERNAL_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../i855kmdod/i855_esc.h"

/* OpenGL core types */
typedef unsigned int   GLenum;
typedef unsigned char  GLboolean;
typedef unsigned int   GLbitfield;
typedef signed char    GLbyte;
typedef short          GLshort;
typedef int            GLint;
typedef int            GLsizei;
typedef unsigned char  GLubyte;
typedef unsigned short GLushort;
typedef unsigned int   GLuint;
typedef float          GLfloat;
typedef float          GLclampf;
typedef double         GLdouble;
typedef double         GLclampd;
typedef void           GLvoid;
typedef ptrdiff_t      GLintptr;
typedef ptrdiff_t      GLsizeiptr;

#define GL_FALSE 0
#define GL_TRUE  1

/* Error codes */
#define GL_NO_ERROR          0
#define GL_INVALID_ENUM      0x0500
#define GL_INVALID_VALUE     0x0501
#define GL_INVALID_OPERATION 0x0502
#define GL_STACK_OVERFLOW    0x0503
#define GL_STACK_UNDERFLOW   0x0504
#define GL_OUT_OF_MEMORY     0x0505

/* Data types */
#define GL_BYTE           0x1400
#define GL_UNSIGNED_BYTE  0x1401
#define GL_SHORT          0x1402
#define GL_UNSIGNED_SHORT 0x1403
#define GL_INT            0x1404
#define GL_UNSIGNED_INT   0x1405
#define GL_FLOAT          0x1406
#define GL_DOUBLE         0x140A
#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
#define GL_UNSIGNED_INT_8_8_8_8     0x8035

/* Primitives */
#define GL_POINTS         0x0000
#define GL_LINES          0x0001
#define GL_LINE_LOOP      0x0002
#define GL_LINE_STRIP     0x0003
#define GL_TRIANGLES      0x0004
#define GL_TRIANGLE_STRIP 0x0005
#define GL_TRIANGLE_FAN   0x0006
#define GL_QUADS          0x0007
#define GL_QUAD_STRIP     0x0008
#define GL_POLYGON        0x0009

/* Clear bits */
#define GL_DEPTH_BUFFER_BIT   0x00000100
#define GL_STENCIL_BUFFER_BIT 0x00000400
#define GL_COLOR_BUFFER_BIT   0x00004000

/* Matrix modes */
#define GL_MODELVIEW  0x1700
#define GL_PROJECTION 0x1701
#define GL_TEXTURE    0x1702

/* Compare funcs */
#define GL_NEVER    0x0200
#define GL_LESS     0x0201
#define GL_EQUAL    0x0202
#define GL_LEQUAL   0x0203
#define GL_GREATER  0x0204
#define GL_NOTEQUAL 0x0205
#define GL_GEQUAL   0x0206
#define GL_ALWAYS   0x0207

/* Blend factors */
#define GL_ZERO                0
#define GL_ONE                 1
#define GL_SRC_COLOR           0x0300
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_ALPHA           0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA           0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_DST_COLOR           0x0306
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_SRC_ALPHA_SATURATE  0x0308
#define GL_CONSTANT_COLOR      0x8001
#define GL_ONE_MINUS_CONSTANT_COLOR 0x8002
#define GL_CONSTANT_ALPHA      0x8003
#define GL_ONE_MINUS_CONSTANT_ALPHA 0x8004

/* Logic ops */
#define GL_CLEAR         0x1500
#define GL_AND           0x1501
#define GL_AND_REVERSE   0x1502
#define GL_COPY          0x1503
#define GL_AND_INVERTED  0x1504
#define GL_NOOP          0x1505
#define GL_XOR           0x1506
#define GL_OR            0x1507
#define GL_NOR           0x1508
#define GL_EQUIV         0x1509
#define GL_INVERT        0x150A
#define GL_OR_REVERSE    0x150B
#define GL_COPY_INVERTED 0x150C
#define GL_OR_INVERTED   0x150D
#define GL_NAND          0x150E
#define GL_SET           0x150F

/* Enable caps */
#define GL_FOG                 0x0B60
#define GL_LIGHTING            0x0B50
#define GL_TEXTURE_2D          0x0DE1
#define GL_CULL_FACE           0x0B44
#define GL_ALPHA_TEST          0x0BC0
#define GL_BLEND               0x0BE2
#define GL_COLOR_LOGIC_OP      0x0BF2
#define GL_DITHER              0x0BD0
#define GL_STENCIL_TEST        0x0B90
#define GL_DEPTH_TEST          0x0B71
#define GL_LIGHT0              0x4000
#define GL_LIGHT1              0x4001
#define GL_LIGHT2              0x4002
#define GL_LIGHT3              0x4003
#define GL_LIGHT4              0x4004
#define GL_LIGHT5              0x4005
#define GL_LIGHT6              0x4006
#define GL_LIGHT7              0x4007
#define GL_SCISSOR_TEST        0x0C11
#define GL_COLOR_MATERIAL      0x0B57
#define GL_NORMALIZE           0x0BA1
#define GL_RESCALE_NORMAL      0x803A
#define GL_LINE_SMOOTH         0x0B20
#define GL_POLYGON_OFFSET_FILL 0x8037
#define GL_TEXTURE_1D          0x0DE0
#define GL_CLIP_PLANE0         0x3000

/* Cull / FrontFace / ShadeModel / PolygonMode */
#define GL_FRONT          0x0404
#define GL_BACK           0x0405
#define GL_FRONT_AND_BACK 0x0408
#define GL_CW             0x0900
#define GL_CCW            0x0901
#define GL_FLAT           0x1D00
#define GL_SMOOTH         0x1D01
#define GL_POINT          0x1B00
#define GL_LINE           0x1B01
#define GL_FILL           0x1B02

/* Lighting & Material */
#define GL_AMBIENT               0x1200
#define GL_DIFFUSE               0x1201
#define GL_SPECULAR              0x1202
#define GL_POSITION              0x1203
#define GL_EMISSION              0x1600
#define GL_SHININESS             0x1601
#define GL_AMBIENT_AND_DIFFUSE   0x1602
#define GL_LIGHT_MODEL_AMBIENT   0x0B53
#define GL_LIGHT_MODEL_LOCAL_VIEWER 0x0B51
#define GL_LIGHT_MODEL_TWO_SIDE  0x0B52

/* Fog */
#define GL_FOG_MODE    0x0B65
#define GL_FOG_DENSITY 0x0B62
#define GL_FOG_START   0x0B63
#define GL_FOG_END     0x0B64
#define GL_FOG_COLOR   0x0B66
#define GL_LINEAR      0x2601
#define GL_EXP         0x0800
#define GL_EXP2        0x0801

/* Texture */
#define GL_NEAREST                0x2600
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST  0x2701
#define GL_NEAREST_MIPMAP_LINEAR  0x2702
#define GL_LINEAR_MIPMAP_LINEAR   0x2703
#define GL_TEXTURE_MAG_FILTER     0x2800
#define GL_TEXTURE_MIN_FILTER     0x2801
#define GL_TEXTURE_WRAP_S         0x2802
#define GL_TEXTURE_WRAP_T         0x2803
#define GL_CLAMP                  0x2900
#define GL_REPEAT                 0x2901
#define GL_CLAMP_TO_EDGE          0x812F
#define GL_TEXTURE_ENV            0x2300
#define GL_TEXTURE_ENV_MODE       0x2200
#define GL_TEXTURE_ENV_COLOR      0x2201
#define GL_MODULATE               0x2100
#define GL_DECAL                  0x2101
#define GL_REPLACE                0x1E01
#define GL_ADD                    0x0104
#define GL_COMBINE                0x8570
#define GL_COMBINE_RGB            0x8571
#define GL_COMBINE_ALPHA          0x8572
#define GL_SOURCE0_RGB            0x8580
#define GL_SOURCE1_RGB            0x8581
#define GL_SOURCE2_RGB            0x8582
#define GL_OPERAND0_RGB           0x8590
#define GL_OPERAND1_RGB           0x8591
#define GL_OPERAND2_RGB           0x8592
#define GL_CONSTANT               0x8576
#define GL_PRIMARY_COLOR          0x8577
#define GL_PREVIOUS               0x8578
#define GL_INTERPOLATE            0x8575
#define GL_TEXTURE0               0x84C0
#define GL_TEXTURE1               0x84C1
#define GL_TEXTURE2               0x84C2
#define GL_TEXTURE3               0x84C3
#define GL_MAX_TEXTURE_SIZE       0x0D33
#define GL_MAX_TEXTURE_UNITS      0x84E2
#define GL_TEXTURE_BINDING_2D     0x8069

/* Pixel formats */
#define GL_ALPHA           0x1906
#define GL_RGB             0x1907
#define GL_RGBA            0x1908
#define GL_LUMINANCE       0x1909
#define GL_LUMINANCE_ALPHA 0x190A
#define GL_BGR             0x80E0
#define GL_BGRA            0x80E1
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_UNPACK_SKIP_ROWS  0x0CF3
#define GL_UNPACK_SKIP_PIXELS 0x0CF4
#define GL_UNPACK_ALIGNMENT  0x0CF5
#define GL_PACK_ALIGNMENT    0x0D05

/* Client states & VBO */
#define GL_VERTEX_ARRAY        0x8074
#define GL_NORMAL_ARRAY        0x8075
#define GL_COLOR_ARRAY         0x8076
#define GL_TEXTURE_COORD_ARRAY 0x8078
#define GL_ARRAY_BUFFER        0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893

/* Display lists */
#define GL_COMPILE             0x1300
#define GL_COMPILE_AND_EXECUTE 0x1301

/* GetString & GetInteger/Float */
#define GL_VENDOR     0x1F00
#define GL_RENDERER   0x1F01
#define GL_VERSION    0x1F02
#define GL_EXTENSIONS 0x1F03
#define GL_MODELVIEW_MATRIX  0x0BA6
#define GL_PROJECTION_MATRIX 0x0BA7
#define GL_TEXTURE_MATRIX    0x0BA8
#define GL_VIEWPORT          0x0BA2
#define GL_DEPTH_RANGE       0x0B70
#define GL_SCISSOR_BOX       0x0C10
#define GL_CURRENT_COLOR     0x0B00
#define GL_DEPTH_BITS        0x0D56
#define GL_STENCIL_BITS      0x0D57
#define GL_RED_BITS          0x0D52
#define GL_GREEN_BITS        0x0D53
#define GL_BLUE_BITS         0x0D54
#define GL_ALPHA_BITS        0x0D55
#define GL_MAX_LIGHTS        0x0D31
#define GL_MAX_MODELVIEW_STACK_DEPTH  0x0D36
#define GL_MAX_PROJECTION_STACK_DEPTH 0x0D38
#define GL_MAX_TEXTURE_STACK_DEPTH    0x0D39
#define GL_MAX_LIST_NESTING  0x0B31
#define GL_MATRIX_MODE       0x0BA0
#define GL_SHADE_MODEL       0x0B54
#define GL_BLEND_SRC         0x0BE1
#define GL_BLEND_DST         0x0BE0
#define GL_DEPTH_FUNC        0x0B74
#define GL_DEPTH_WRITEMASK   0x0B72
#define GL_CULL_FACE_MODE    0x0B45
#define GL_FRONT_FACE        0x0B46
#define GL_ALPHA_TEST_FUNC   0x0BC1
#define GL_ALPHA_TEST_REF    0x0BC2
#define GL_ACTIVE_TEXTURE    0x84E0
#define GL_CLIENT_ACTIVE_TEXTURE 0x84E1
#define GL_NUM_EXTENSIONS    0x821D
#define GL_PACK_ROW_LENGTH   0x0D02

/* PushAttrib bits */
#define GL_ALL_ATTRIB_BITS 0x000FFFFFu

/* Driver limits */
#define I855GL_MAX_TEX_UNITS   2
#define I855GL_MAX_TEXTURES    4096
#define I855GL_MAX_LISTS       2097152u
#define I855GL_MAX_VBOS        2048
#define I855GL_MAX_LIGHTS      8
#define I855GL_MV_STACK_DEPTH  32
#define I855GL_PJ_STACK_DEPTH  16
#define I855GL_TX_STACK_DEPTH  8
#define I855GL_ATTRIB_STACK    16
#define I855GL_BATCH_MAX       12000  /* ~47 KB batches: safe under I855_MAX_EXEC_DWORDS (12288) */

/* Software input vertex (for immediate mode, vertex arrays, display lists) */
typedef struct {
    float x, y, z, w;
    float nx, ny, nz;
    float r, g, b, a;
    uint32_t bgra;
    float u[I855GL_MAX_TEX_UNITS];
    float v[I855GL_MAX_TEX_UNITS];
} GLInputVtx;

/* Compact 24-byte display-list vertex (2.67x smaller than GLInputVtx) */
typedef struct {
    float x, y, z;
    uint32_t bgra;
    float u, v;
} GLCompactVtx;

#define I855GL_MAX_DIRTY_BANDS 8

/* Texture object (backed by system-RAM BGRA copy + lazy/LRU 855GM GTT BO) */
typedef struct {
    int used;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;          /* 4-byte aligned bytes per row */
    uint32_t* pixels;        /* System-RAM BGRA8888 copy (allows BO eviction & fast subimage) */
    unsigned long boHandle;  /* 855GM GTT BO handle (0 if not resident) */
    unsigned long gttOffset; /* 855GM GTT byte offset */
    uint64_t lastUsedSeq;
    int boDirty;
    int dirtyBandCount;
    int dirtyBandY0[I855GL_MAX_DIRTY_BANDS];
    int dirtyBandY1[I855GL_MAX_DIRTY_BANDS];
    GLenum minFilter;
    GLenum magFilter;
    GLenum wrapS;
    GLenum wrapT;
} GLTexObj;

typedef struct {
    int used;
    unsigned char* data;
    size_t size;
} GLVboObj;

typedef struct {
    int enabled;
    GLint size;
    GLenum type;
    GLsizei stride;
    const void* ptr;
    GLuint vbo;
} GLArrayPtr;

typedef struct {
    int enabled;
    float ambient[4];
    float diffuse[4];
    float specular[4];
    float position[4];   /* Stored in eye space (transformed by MV at glLightfv time!) */
} GLLight;

typedef struct {
    int enabled;
    GLuint boundTex;
    GLenum envMode;
    float envColor[4];
    GLenum combineRgb;
    GLenum combineAlpha;
    GLenum srcRgb[3];
    GLenum opRgb[3];
} GLTexUnitState;

/* Display List Command Stream */
enum {
    DL_OP_DRAW_VERTS = 1,
    DL_OP_DRAW_COMPACT,
    DL_OP_BIND_TEX,
    DL_OP_ENABLE,
    DL_OP_DISABLE,
    DL_OP_PUSH_MATRIX,
    DL_OP_POP_MATRIX,
    DL_OP_LOAD_IDENTITY,
    DL_OP_LOAD_MATRIX,
    DL_OP_MULT_MATRIX,
    DL_OP_TRANSLATE,
    DL_OP_ROTATE,
    DL_OP_SCALE,
    DL_OP_COLOR4F,
    DL_OP_NORMAL3F,
    DL_OP_TEXCOORD2F,
    DL_OP_BLEND_FUNC,
    DL_OP_ALPHA_FUNC,
    DL_OP_DEPTH_FUNC,
    DL_OP_DEPTH_MASK,
    DL_OP_COLOR_MASK,
    DL_OP_SHADE_MODEL,
    DL_OP_CULL_FACE,
    DL_OP_FRONT_FACE,
    DL_OP_MATRIX_MODE,
    DL_OP_CALL_LIST,
    DL_OP_TEX_ENV_I,
    DL_OP_TEX_ENV_FV,
    DL_OP_FOG_I,
    DL_OP_FOG_F,
    DL_OP_FOG_FV,
    DL_OP_PUSH_ATTRIB,
    DL_OP_POP_ATTRIB,
    DL_OP_LINE_WIDTH,
    DL_OP_POLYGON_OFFSET
};

typedef struct {
    int used;
    unsigned char* stream;
    size_t size;
    size_t cap;
} GLDisplayList;

/* Snapshot saved by glPushAttrib */
typedef struct {
    GLbitfield mask;
    int depthTest, depthMask;
    GLenum depthFunc;
    int blend;
    GLenum blendSrcRgb, blendDstRgb, blendSrcA, blendDstA;
    int alphaTest;
    GLenum alphaFunc;
    float alphaRef;
    int cullFace;
    GLenum cullMode, frontFace;
    int fog;
    GLenum fogMode;
    float fogDensity, fogStart, fogEnd, fogColor[4];
    int lighting, colorMaterial, normalize, rescaleNormal;
    int lightEnabled[I855GL_MAX_LIGHTS];
    int scissorTest;
    int scX, scY, scW, scH;
    int logicOpEnabled;
    GLenum logicOp;
    int colorMask[4];
    GLenum shadeModel;
    int polyOffsetFill;
    float polyOffsetFactor, polyOffsetUnits;
    float lineWidth, pointSize;
    int texEnabled[I855GL_MAX_TEX_UNITS];
    GLuint boundTex[I855GL_MAX_TEX_UNITS];
    GLenum texEnvMode[I855GL_MAX_TEX_UNITS];
    float curColor[4];
    float clearColor[4];
    double clearDepth;
} GLAttribSnap;

typedef struct I855GLContext {
    /* Win32 / WGL binding */
    HDC hdc;
    HWND hwnd;
    int swapInterval;
    int fbWidth;
    int fbHeight;
    uint32_t fbPitch;
    unsigned long boColor;
    unsigned long gttColor;
    unsigned long boDepth;
    unsigned long gttDepth;
    uint32_t* readbackBuf;
    size_t readbackCap;
    int hadDirectPresent;
    RECT lastPresentRect;

    /* Hardware command batch buffer */
    uint32_t batch[I855GL_BATCH_MAX];
    uint32_t batchCount;
    int hwStateDirty;
    int hwInitedFrame;
    uint32_t hwCurVft0;
    uint32_t hwCurTexGtt[I855GL_MAX_TEX_UNITS];
    int hwCurTexActive[I855GL_MAX_TEX_UNITS];
    uint64_t frameCounter;
    uint64_t texUseClock;

    /* Error */
    GLenum lastError;

    /* Viewport & depth range & scissor */
    int vpX, vpY, vpW, vpH;
    float depthNear, depthFar;
    int scissorTest;
    int scX, scY, scW, scH;

    /* Clear state */
    float clearColor[4];
    double clearDepth;

    /* Render state */
    int depthTest;
    int depthMask;
    GLenum depthFunc;
    int blend;
    GLenum blendSrcRgb, blendDstRgb, blendSrcA, blendDstA;
    int alphaTest;
    GLenum alphaFunc;
    float alphaRef;
    int cullFace;
    GLenum cullMode;
    GLenum frontFace;
    GLenum shadeModel;
    int logicOpEnabled;
    GLenum logicOp;
    int colorMask[4];
    int dither;
    int lineSmooth;
    float lineWidth;
    float pointSize;
    int polyOffsetFill;
    float polyOffsetFactor, polyOffsetUnits;

    /* Fog */
    int fog;
    GLenum fogMode;
    float fogDensity, fogStart, fogEnd;
    float fogColor[4];

    /* Lighting */
    int lighting;
    int colorMaterial;
    GLenum colorMatFace, colorMatMode;
    int normalize, rescaleNormal;
    float lightModelAmbient[4];
    float matAmbient[4], matDiffuse[4], matSpecular[4], matEmission[4];
    float matShininess;
    GLLight lights[I855GL_MAX_LIGHTS];

    /* Matrix stacks (column-major 4x4 float) */
    GLenum matrixMode;
    float mvStack[I855GL_MV_STACK_DEPTH][16];
    int mvTop;
    float pjStack[I855GL_PJ_STACK_DEPTH][16];
    int pjTop;
    float txStack[I855GL_MAX_TEX_UNITS][I855GL_TX_STACK_DEPTH][16];
    int txTop[I855GL_MAX_TEX_UNITS];
    float mvp[16];
    int mvpDirty;

    /* Current vertex attributes */
    float curColor[4];
    uint32_t curColorBgra;
    float curNormal[3];
    float curTexCoord[I855GL_MAX_TEX_UNITS][4];

    /* Immediate mode buffer */
    int inBegin;
    int immHasColor;
    GLenum beginMode;
    GLInputVtx* immVerts;
    uint32_t immCount;
    uint32_t immCap;

    /* Client vertex arrays & VBOs */
    int activeTexUnit;
    int clientActiveTexUnit;
    GLArrayPtr arrVertex;
    GLArrayPtr arrNormal;
    GLArrayPtr arrColor;
    GLArrayPtr arrTexCoord[I855GL_MAX_TEX_UNITS];
    GLuint boundArrayVbo;
    GLuint boundElemVbo;

    /* Pixel unpack/pack store */
    int unpackAlignment;
    int unpackRowLength;
    int unpackSkipRows;
    int unpackSkipPixels;
    int packAlignment;

    /* Texture units */
    GLTexUnitState texUnits[I855GL_MAX_TEX_UNITS];

    /* Display list recording */
    GLuint compilingList;
    GLenum compileMode;
    GLuint listBase;
    int listNestDepth;

    /* Attrib stack */
    GLAttribSnap attribStack[I855GL_ATTRIB_STACK];
    int attribTop;
} I855GLContext;

/* Shared object tables (shared across contexts / wglShareLists) */
extern GLTexObj      g_textures[I855GL_MAX_TEXTURES];
extern GLDisplayList* g_lists;
extern uint32_t       g_listsCap;
extern GLVboObj      g_vbos[I855GL_MAX_VBOS];
extern int           g_residentTexBos;

/* Active context getter */
I855GLContext* i855gl_ctx(void);
void           i855gl_set_ctx(I855GLContext* ctx);

/* Hardware backend (i855gl_hw.c) */
int           hw_global_init(void);
void          hw_global_shutdown(void);
int           hw_is_ready(void);
void          hw_get_screen_size(uint32_t* w, uint32_t* h);
unsigned long hw_alloc_bo(unsigned long size, unsigned long flags, unsigned long* outGtt);
void          hw_free_bo(unsigned long handle);
int           hw_write_bo(unsigned long handle, unsigned long offset, const void* src, unsigned long size);
int           hw_read_bo(unsigned long handle, unsigned long offset, void* dst, unsigned long size);
void          hw_flush_batch(I855GLContext* ctx, int waitIdle);
void          hw_ensure_fb(I855GLContext* ctx, int w, int h);
void          hw_destroy_fb(I855GLContext* ctx);
void          hw_clear(I855GLContext* ctx, GLbitfield mask);
void          hw_ensure_tex_resident(I855GLContext* ctx, GLTexObj* tex);
void          hw_free_tex_bo(I855GLContext* ctx, GLTexObj* tex);
void          hw_emit_state_if_needed(I855GLContext* ctx, int needTexMask, int needFogSpec);
void          hw_emit_prim_triangles(I855GLContext* ctx, const uint32_t* vtxDwords, uint32_t numVerts, uint32_t dwordsPerVert, uint32_t primType);
void          hw_present(I855GLContext* ctx, HDC hdc);
void          hw_invalidate_last_present(I855GLContext* ctx);
void          hw_read_pixels(I855GLContext* ctx, int x, int y, int w, int h, GLenum format, GLenum type, void* outPixels);

/* T&L + Matrix + Primitive Pipeline (i855gl_tnl.c) */
void mat4_identity(float* m);
void mat4_mul(float* out, const float* a, const float* b);
void tnl_update_mvp(I855GLContext* ctx);
void tnl_submit_verts(I855GLContext* ctx, GLenum mode, const GLInputVtx* verts, uint32_t count, int useCtxColor);
void tnl_submit_verts_bbox(I855GLContext* ctx, GLenum mode, const GLInputVtx* verts, uint32_t count, int useCtxColor, const float* bbox);
void tnl_submit_compact_bbox(I855GLContext* ctx, GLenum mode, const GLCompactVtx* verts, uint32_t count, int useCtxColor, int hasTex0, const float* bbox);

/* Display list helpers (i855gl_api.c) */
void dl_record_bytes(I855GLContext* ctx, uint32_t op, const void* payload, uint32_t bytes);
void dl_free_all(void);

#endif /* I855GL_INTERNAL_H */
