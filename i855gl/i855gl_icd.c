/* Auto-generated Windows OpenGL ICD frontend (i855gl32.dll) for Intel 855GM */
#include "i855gl_internal.h"
#pragma warning(disable: 4273 4100)
#include "gldrv.h"

/* Forward declarations for implemented GL functions & safe stubs */
extern void APIENTRY glNewList(GLuint list, GLenum mode);
extern void APIENTRY glEndList(void);
extern void APIENTRY glCallList(GLuint list);
extern void APIENTRY glCallLists(GLsizei n, GLenum type, const GLvoid *lists);
extern void APIENTRY glDeleteLists(GLuint list, GLsizei range);
extern GLuint APIENTRY glGenLists(GLsizei range);
extern void APIENTRY glListBase(GLuint base);
extern void APIENTRY glBegin(GLenum mode);
extern void APIENTRY glBitmap(GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove, GLfloat ymove, const GLubyte *bitmap);
static void APIENTRY stub_glColor3b(GLbyte red, GLbyte green, GLbyte blue) {  }
static void APIENTRY stub_glColor3bv(const GLbyte *v) {  }
extern void APIENTRY glColor3d(GLdouble red, GLdouble green, GLdouble blue);
static void APIENTRY stub_glColor3dv(const GLdouble *v) {  }
extern void APIENTRY glColor3f(GLfloat red, GLfloat green, GLfloat blue);
extern void APIENTRY glColor3fv(const GLfloat *v);
static void APIENTRY stub_glColor3i(GLint red, GLint green, GLint blue) {  }
static void APIENTRY stub_glColor3iv(const GLint *v) {  }
static void APIENTRY stub_glColor3s(GLshort red, GLshort green, GLshort blue) {  }
static void APIENTRY stub_glColor3sv(const GLshort *v) {  }
extern void APIENTRY glColor3ub(GLubyte red, GLubyte green, GLubyte blue);
extern void APIENTRY glColor3ubv(const GLubyte *v);
static void APIENTRY stub_glColor3ui(GLuint red, GLuint green, GLuint blue) {  }
static void APIENTRY stub_glColor3uiv(const GLuint *v) {  }
static void APIENTRY stub_glColor3us(GLushort red, GLushort green, GLushort blue) {  }
static void APIENTRY stub_glColor3usv(const GLushort *v) {  }
static void APIENTRY stub_glColor4b(GLbyte red, GLbyte green, GLbyte blue, GLbyte alpha) {  }
static void APIENTRY stub_glColor4bv(const GLbyte *v) {  }
extern void APIENTRY glColor4d(GLdouble red, GLdouble green, GLdouble blue, GLdouble alpha);
static void APIENTRY stub_glColor4dv(const GLdouble *v) {  }
extern void APIENTRY glColor4f(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
extern void APIENTRY glColor4fv(const GLfloat *v);
static void APIENTRY stub_glColor4i(GLint red, GLint green, GLint blue, GLint alpha) {  }
static void APIENTRY stub_glColor4iv(const GLint *v) {  }
static void APIENTRY stub_glColor4s(GLshort red, GLshort green, GLshort blue, GLshort alpha) {  }
static void APIENTRY stub_glColor4sv(const GLshort *v) {  }
extern void APIENTRY glColor4ub(GLubyte red, GLubyte green, GLubyte blue, GLubyte alpha);
extern void APIENTRY glColor4ubv(const GLubyte *v);
static void APIENTRY stub_glColor4ui(GLuint red, GLuint green, GLuint blue, GLuint alpha) {  }
static void APIENTRY stub_glColor4uiv(const GLuint *v) {  }
static void APIENTRY stub_glColor4us(GLushort red, GLushort green, GLushort blue, GLushort alpha) {  }
static void APIENTRY stub_glColor4usv(const GLushort *v) {  }
extern void APIENTRY glEdgeFlag(GLboolean flag);
static void APIENTRY stub_glEdgeFlagv(const GLboolean *flag) {  }
extern void APIENTRY glEnd(void);
static void APIENTRY stub_glIndexd(GLdouble c) {  }
static void APIENTRY stub_glIndexdv(const GLdouble *c) {  }
static void APIENTRY stub_glIndexf(GLfloat c) {  }
static void APIENTRY stub_glIndexfv(const GLfloat *c) {  }
extern void APIENTRY glIndexi(GLint c);
static void APIENTRY stub_glIndexiv(const GLint *c) {  }
static void APIENTRY stub_glIndexs(GLshort c) {  }
static void APIENTRY stub_glIndexsv(const GLshort *c) {  }
extern void APIENTRY glNormal3b(GLbyte nx, GLbyte ny, GLbyte nz);
static void APIENTRY stub_glNormal3bv(const GLbyte *v) {  }
extern void APIENTRY glNormal3d(GLdouble nx, GLdouble ny, GLdouble nz);
static void APIENTRY stub_glNormal3dv(const GLdouble *v) {  }
extern void APIENTRY glNormal3f(GLfloat nx, GLfloat ny, GLfloat nz);
extern void APIENTRY glNormal3fv(const GLfloat *v);
static void APIENTRY stub_glNormal3i(GLint nx, GLint ny, GLint nz) {  }
static void APIENTRY stub_glNormal3iv(const GLint *v) {  }
static void APIENTRY stub_glNormal3s(GLshort nx, GLshort ny, GLshort nz) {  }
static void APIENTRY stub_glNormal3sv(const GLshort *v) {  }
static void APIENTRY stub_glRasterPos2d(GLdouble x, GLdouble y) {  }
static void APIENTRY stub_glRasterPos2dv(const GLdouble *v) {  }
extern void APIENTRY glRasterPos2f(GLfloat x, GLfloat y);
static void APIENTRY stub_glRasterPos2fv(const GLfloat *v) {  }
extern void APIENTRY glRasterPos2i(GLint x, GLint y);
static void APIENTRY stub_glRasterPos2iv(const GLint *v) {  }
static void APIENTRY stub_glRasterPos2s(GLshort x, GLshort y) {  }
static void APIENTRY stub_glRasterPos2sv(const GLshort *v) {  }
static void APIENTRY stub_glRasterPos3d(GLdouble x, GLdouble y, GLdouble z) {  }
static void APIENTRY stub_glRasterPos3dv(const GLdouble *v) {  }
extern void APIENTRY glRasterPos3f(GLfloat x, GLfloat y, GLfloat z);
static void APIENTRY stub_glRasterPos3fv(const GLfloat *v) {  }
static void APIENTRY stub_glRasterPos3i(GLint x, GLint y, GLint z) {  }
static void APIENTRY stub_glRasterPos3iv(const GLint *v) {  }
static void APIENTRY stub_glRasterPos3s(GLshort x, GLshort y, GLshort z) {  }
static void APIENTRY stub_glRasterPos3sv(const GLshort *v) {  }
static void APIENTRY stub_glRasterPos4d(GLdouble x, GLdouble y, GLdouble z, GLdouble w) {  }
static void APIENTRY stub_glRasterPos4dv(const GLdouble *v) {  }
static void APIENTRY stub_glRasterPos4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) {  }
static void APIENTRY stub_glRasterPos4fv(const GLfloat *v) {  }
static void APIENTRY stub_glRasterPos4i(GLint x, GLint y, GLint z, GLint w) {  }
static void APIENTRY stub_glRasterPos4iv(const GLint *v) {  }
static void APIENTRY stub_glRasterPos4s(GLshort x, GLshort y, GLshort z, GLshort w) {  }
static void APIENTRY stub_glRasterPos4sv(const GLshort *v) {  }
static void APIENTRY stub_glRectd(GLdouble x1, GLdouble y1, GLdouble x2, GLdouble y2) {  }
static void APIENTRY stub_glRectdv(const GLdouble *v1, const GLdouble *v2) {  }
extern void APIENTRY glRectf(GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2);
static void APIENTRY stub_glRectfv(const GLfloat *v1, const GLfloat *v2) {  }
extern void APIENTRY glRecti(GLint x1, GLint y1, GLint x2, GLint y2);
static void APIENTRY stub_glRectiv(const GLint *v1, const GLint *v2) {  }
static void APIENTRY stub_glRects(GLshort x1, GLshort y1, GLshort x2, GLshort y2) {  }
static void APIENTRY stub_glRectsv(const GLshort *v1, const GLshort *v2) {  }
static void APIENTRY stub_glTexCoord1d(GLdouble s) {  }
static void APIENTRY stub_glTexCoord1dv(const GLdouble *v) {  }
extern void APIENTRY glTexCoord1f(GLfloat s);
static void APIENTRY stub_glTexCoord1fv(const GLfloat *v) {  }
static void APIENTRY stub_glTexCoord1i(GLint s) {  }
static void APIENTRY stub_glTexCoord1iv(const GLint *v) {  }
static void APIENTRY stub_glTexCoord1s(GLshort s) {  }
static void APIENTRY stub_glTexCoord1sv(const GLshort *v) {  }
extern void APIENTRY glTexCoord2d(GLdouble s, GLdouble t);
static void APIENTRY stub_glTexCoord2dv(const GLdouble *v) {  }
extern void APIENTRY glTexCoord2f(GLfloat s, GLfloat t);
extern void APIENTRY glTexCoord2fv(const GLfloat *v);
extern void APIENTRY glTexCoord2i(GLint s, GLint t);
static void APIENTRY stub_glTexCoord2iv(const GLint *v) {  }
static void APIENTRY stub_glTexCoord2s(GLshort s, GLshort t) {  }
static void APIENTRY stub_glTexCoord2sv(const GLshort *v) {  }
static void APIENTRY stub_glTexCoord3d(GLdouble s, GLdouble t, GLdouble r) {  }
static void APIENTRY stub_glTexCoord3dv(const GLdouble *v) {  }
extern void APIENTRY glTexCoord3f(GLfloat s, GLfloat t, GLfloat r);
static void APIENTRY stub_glTexCoord3fv(const GLfloat *v) {  }
static void APIENTRY stub_glTexCoord3i(GLint s, GLint t, GLint r) {  }
static void APIENTRY stub_glTexCoord3iv(const GLint *v) {  }
static void APIENTRY stub_glTexCoord3s(GLshort s, GLshort t, GLshort r) {  }
static void APIENTRY stub_glTexCoord3sv(const GLshort *v) {  }
static void APIENTRY stub_glTexCoord4d(GLdouble s, GLdouble t, GLdouble r, GLdouble q) {  }
static void APIENTRY stub_glTexCoord4dv(const GLdouble *v) {  }
static void APIENTRY stub_glTexCoord4f(GLfloat s, GLfloat t, GLfloat r, GLfloat q) {  }
static void APIENTRY stub_glTexCoord4fv(const GLfloat *v) {  }
static void APIENTRY stub_glTexCoord4i(GLint s, GLint t, GLint r, GLint q) {  }
static void APIENTRY stub_glTexCoord4iv(const GLint *v) {  }
static void APIENTRY stub_glTexCoord4s(GLshort s, GLshort t, GLshort r, GLshort q) {  }
static void APIENTRY stub_glTexCoord4sv(const GLshort *v) {  }
extern void APIENTRY glVertex2d(GLdouble x, GLdouble y);
static void APIENTRY stub_glVertex2dv(const GLdouble *v) {  }
extern void APIENTRY glVertex2f(GLfloat x, GLfloat y);
extern void APIENTRY glVertex2fv(const GLfloat *v);
extern void APIENTRY glVertex2i(GLint x, GLint y);
static void APIENTRY stub_glVertex2iv(const GLint *v) {  }
static void APIENTRY stub_glVertex2s(GLshort x, GLshort y) {  }
static void APIENTRY stub_glVertex2sv(const GLshort *v) {  }
extern void APIENTRY glVertex3d(GLdouble x, GLdouble y, GLdouble z);
static void APIENTRY stub_glVertex3dv(const GLdouble *v) {  }
extern void APIENTRY glVertex3f(GLfloat x, GLfloat y, GLfloat z);
extern void APIENTRY glVertex3fv(const GLfloat *v);
extern void APIENTRY glVertex3i(GLint x, GLint y, GLint z);
static void APIENTRY stub_glVertex3iv(const GLint *v) {  }
static void APIENTRY stub_glVertex3s(GLshort x, GLshort y, GLshort z) {  }
static void APIENTRY stub_glVertex3sv(const GLshort *v) {  }
static void APIENTRY stub_glVertex4d(GLdouble x, GLdouble y, GLdouble z, GLdouble w) {  }
static void APIENTRY stub_glVertex4dv(const GLdouble *v) {  }
extern void APIENTRY glVertex4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w);
extern void APIENTRY glVertex4fv(const GLfloat *v);
static void APIENTRY stub_glVertex4i(GLint x, GLint y, GLint z, GLint w) {  }
static void APIENTRY stub_glVertex4iv(const GLint *v) {  }
static void APIENTRY stub_glVertex4s(GLshort x, GLshort y, GLshort z, GLshort w) {  }
static void APIENTRY stub_glVertex4sv(const GLshort *v) {  }
extern void APIENTRY glClipPlane(GLenum plane, const GLdouble *equation);
extern void APIENTRY glColorMaterial(GLenum face, GLenum mode);
extern void APIENTRY glCullFace(GLenum mode);
extern void APIENTRY glFogf(GLenum pname, GLfloat param);
extern void APIENTRY glFogfv(GLenum pname, const GLfloat *params);
extern void APIENTRY glFogi(GLenum pname, GLint param);
extern void APIENTRY glFogiv(GLenum pname, const GLint *params);
extern void APIENTRY glFrontFace(GLenum mode);
extern void APIENTRY glHint(GLenum target, GLenum mode);
extern void APIENTRY glLightf(GLenum light, GLenum pname, GLfloat param);
extern void APIENTRY glLightfv(GLenum light, GLenum pname, const GLfloat *params);
extern void APIENTRY glLighti(GLenum light, GLenum pname, GLint param);
static void APIENTRY stub_glLightiv(GLenum light, GLenum pname, const GLint *params) {  }
extern void APIENTRY glLightModelf(GLenum pname, GLfloat param);
extern void APIENTRY glLightModelfv(GLenum pname, const GLfloat *params);
extern void APIENTRY glLightModeli(GLenum pname, GLint param);
static void APIENTRY stub_glLightModeliv(GLenum pname, const GLint *params) {  }
extern void APIENTRY glLineStipple(GLint factor, GLushort pattern);
extern void APIENTRY glLineWidth(GLfloat width);
extern void APIENTRY glMaterialf(GLenum face, GLenum pname, GLfloat param);
extern void APIENTRY glMaterialfv(GLenum face, GLenum pname, const GLfloat *params);
static void APIENTRY stub_glMateriali(GLenum face, GLenum pname, GLint param) {  }
static void APIENTRY stub_glMaterialiv(GLenum face, GLenum pname, const GLint *params) {  }
extern void APIENTRY glPointSize(GLfloat size);
extern void APIENTRY glPolygonMode(GLenum face, GLenum mode);
extern void APIENTRY glPolygonStipple(const GLubyte *mask);
extern void APIENTRY glScissor(GLint x, GLint y, GLsizei width, GLsizei height);
extern void APIENTRY glShadeModel(GLenum mode);
extern void APIENTRY glTexParameterf(GLenum target, GLenum pname, GLfloat param);
static void APIENTRY stub_glTexParameterfv(GLenum target, GLenum pname, const GLfloat *params) {  }
extern void APIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param);
static void APIENTRY stub_glTexParameteriv(GLenum target, GLenum pname, const GLint *params) {  }
extern void APIENTRY glTexImage1D(GLenum target, GLint level, GLint components, GLsizei width, GLint border, GLenum format, GLenum type, const GLvoid *pixels);
extern void APIENTRY glTexImage2D(GLenum target, GLint level, GLint components, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const GLvoid *pixels);
extern void APIENTRY glTexEnvf(GLenum target, GLenum pname, GLfloat param);
extern void APIENTRY glTexEnvfv(GLenum target, GLenum pname, const GLfloat *params);
extern void APIENTRY glTexEnvi(GLenum target, GLenum pname, GLint param);
static void APIENTRY stub_glTexEnviv(GLenum target, GLenum pname, const GLint *params) {  }
extern void APIENTRY glTexGend(GLenum coord, GLenum pname, GLdouble param);
extern void APIENTRY glTexGendv(GLenum coord, GLenum pname, const GLdouble *params);
extern void APIENTRY glTexGenf(GLenum coord, GLenum pname, GLfloat param);
extern void APIENTRY glTexGenfv(GLenum coord, GLenum pname, const GLfloat *params);
extern void APIENTRY glTexGeni(GLenum coord, GLenum pname, GLint param);
static void APIENTRY stub_glTexGeniv(GLenum coord, GLenum pname, const GLint *params) {  }
static void APIENTRY stub_glFeedbackBuffer(GLsizei size, GLenum type, GLfloat *buffer) {  }
extern void APIENTRY glSelectBuffer(GLsizei size, GLuint *buffer);
extern GLint APIENTRY glRenderMode(GLenum mode);
extern void APIENTRY glInitNames(void);
extern void APIENTRY glLoadName(GLuint name);
static void APIENTRY stub_glPassThrough(GLfloat token) {  }
extern void APIENTRY glPopName(void);
extern void APIENTRY glPushName(GLuint name);
extern void APIENTRY glDrawBuffer(GLenum mode);
extern void APIENTRY glClear(GLbitfield mask);
extern void APIENTRY glClearAccum(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
extern void APIENTRY glClearIndex(GLfloat c);
extern void APIENTRY glClearColor(GLclampf red, GLclampf green, GLclampf blue, GLclampf alpha);
extern void APIENTRY glClearStencil(GLint s);
extern void APIENTRY glClearDepth(GLclampd depth);
extern void APIENTRY glStencilMask(GLuint mask);
extern void APIENTRY glColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha);
extern void APIENTRY glDepthMask(GLboolean flag);
static void APIENTRY stub_glIndexMask(GLuint mask) {  }
extern void APIENTRY glAccum(GLenum op, GLfloat value);
extern void APIENTRY glDisable(GLenum cap);
extern void APIENTRY glEnable(GLenum cap);
extern void APIENTRY glFinish(void);
extern void APIENTRY glFlush(void);
extern void APIENTRY glPopAttrib(void);
extern void APIENTRY glPushAttrib(GLbitfield mask);
static void APIENTRY stub_glMap1d(GLenum target, GLdouble u1, GLdouble u2, GLint stride, GLint order, const GLdouble *points) {  }
static void APIENTRY stub_glMap1f(GLenum target, GLfloat u1, GLfloat u2, GLint stride, GLint order, const GLfloat *points) {  }
static void APIENTRY stub_glMap2d(GLenum target, GLdouble u1, GLdouble u2, GLint ustride, GLint uorder, GLdouble v1, GLdouble v2, GLint vstride, GLint vorder, const GLdouble *points) {  }
static void APIENTRY stub_glMap2f(GLenum target, GLfloat u1, GLfloat u2, GLint ustride, GLint uorder, GLfloat v1, GLfloat v2, GLint vstride, GLint vorder, const GLfloat *points) {  }
static void APIENTRY stub_glMapGrid1d(GLint un, GLdouble u1, GLdouble u2) {  }
static void APIENTRY stub_glMapGrid1f(GLint un, GLfloat u1, GLfloat u2) {  }
static void APIENTRY stub_glMapGrid2d(GLint un, GLdouble u1, GLdouble u2, GLint vn, GLdouble v1, GLdouble v2) {  }
static void APIENTRY stub_glMapGrid2f(GLint un, GLfloat u1, GLfloat u2, GLint vn, GLfloat v1, GLfloat v2) {  }
static void APIENTRY stub_glEvalCoord1d(GLdouble u) {  }
static void APIENTRY stub_glEvalCoord1dv(const GLdouble *u) {  }
static void APIENTRY stub_glEvalCoord1f(GLfloat u) {  }
static void APIENTRY stub_glEvalCoord1fv(const GLfloat *u) {  }
static void APIENTRY stub_glEvalCoord2d(GLdouble u, GLdouble v) {  }
static void APIENTRY stub_glEvalCoord2dv(const GLdouble *u) {  }
static void APIENTRY stub_glEvalCoord2f(GLfloat u, GLfloat v) {  }
static void APIENTRY stub_glEvalCoord2fv(const GLfloat *u) {  }
static void APIENTRY stub_glEvalMesh1(GLenum mode, GLint i1, GLint i2) {  }
static void APIENTRY stub_glEvalPoint1(GLint i) {  }
static void APIENTRY stub_glEvalMesh2(GLenum mode, GLint i1, GLint i2, GLint j1, GLint j2) {  }
static void APIENTRY stub_glEvalPoint2(GLint i, GLint j) {  }
extern void APIENTRY glAlphaFunc(GLenum func, GLclampf ref);
extern void APIENTRY glBlendFunc(GLenum sfactor, GLenum dfactor);
extern void APIENTRY glLogicOp(GLenum opcode);
extern void APIENTRY glStencilFunc(GLenum func, GLint ref, GLuint mask);
extern void APIENTRY glStencilOp(GLenum fail, GLenum zfail, GLenum zpass);
extern void APIENTRY glDepthFunc(GLenum func);
extern void APIENTRY glPixelZoom(GLfloat xfactor, GLfloat yfactor);
extern void APIENTRY glPixelTransferf(GLenum pname, GLfloat param);
extern void APIENTRY glPixelTransferi(GLenum pname, GLint param);
static void APIENTRY stub_glPixelStoref(GLenum pname, GLfloat param) {  }
extern void APIENTRY glPixelStorei(GLenum pname, GLint param);
static void APIENTRY stub_glPixelMapfv(GLenum map, GLint mapsize, const GLfloat *values) {  }
static void APIENTRY stub_glPixelMapuiv(GLenum map, GLint mapsize, const GLuint *values) {  }
static void APIENTRY stub_glPixelMapusv(GLenum map, GLint mapsize, const GLushort *values) {  }
extern void APIENTRY glReadBuffer(GLenum mode);
static void APIENTRY stub_glCopyPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum type) {  }
extern void APIENTRY glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid *pixels);
extern void APIENTRY glDrawPixels(GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels);
extern void APIENTRY glGetBooleanv(GLenum pname, GLboolean *params);
static void APIENTRY stub_glGetClipPlane(GLenum plane, GLdouble *equation) {  }
extern void APIENTRY glGetDoublev(GLenum pname, GLdouble *params);
extern GLenum APIENTRY glGetError(void);
extern void APIENTRY glGetFloatv(GLenum pname, GLfloat *params);
extern void APIENTRY glGetIntegerv(GLenum pname, GLint *params);
extern void APIENTRY glGetLightfv(GLenum light, GLenum pname, GLfloat *params);
static void APIENTRY stub_glGetLightiv(GLenum light, GLenum pname, GLint *params) {  }
static void APIENTRY stub_glGetMapdv(GLenum target, GLenum query, GLdouble *v) {  }
static void APIENTRY stub_glGetMapfv(GLenum target, GLenum query, GLfloat *v) {  }
static void APIENTRY stub_glGetMapiv(GLenum target, GLenum query, GLint *v) {  }
extern void APIENTRY glGetMaterialfv(GLenum face, GLenum pname, GLfloat *params);
static void APIENTRY stub_glGetMaterialiv(GLenum face, GLenum pname, GLint *params) {  }
static void APIENTRY stub_glGetPixelMapfv(GLenum map, GLfloat *values) {  }
static void APIENTRY stub_glGetPixelMapuiv(GLenum map, GLuint *values) {  }
static void APIENTRY stub_glGetPixelMapusv(GLenum map, GLushort *values) {  }
static void APIENTRY stub_glGetPolygonStipple(GLubyte *mask) {  }
extern const GLubyte * APIENTRY glGetString(GLenum name);
extern void APIENTRY glGetTexEnvfv(GLenum target, GLenum pname, GLfloat *params);
extern void APIENTRY glGetTexEnviv(GLenum target, GLenum pname, GLint *params);
static void APIENTRY stub_glGetTexGendv(GLenum coord, GLenum pname, GLdouble *params) {  }
static void APIENTRY stub_glGetTexGenfv(GLenum coord, GLenum pname, GLfloat *params) {  }
static void APIENTRY stub_glGetTexGeniv(GLenum coord, GLenum pname, GLint *params) {  }
extern void APIENTRY glGetTexImage(GLenum target, GLint level, GLenum format, GLenum type, GLvoid *pixels);
static void APIENTRY stub_glGetTexParameterfv(GLenum target, GLenum pname, GLfloat *params) {  }
extern void APIENTRY glGetTexParameteriv(GLenum target, GLenum pname, GLint *params);
static void APIENTRY stub_glGetTexLevelParameterfv(GLenum target, GLint level, GLenum pname, GLfloat *params) {  }
extern void APIENTRY glGetTexLevelParameteriv(GLenum target, GLint level, GLenum pname, GLint *params);
extern GLboolean APIENTRY glIsEnabled(GLenum cap);
extern GLboolean APIENTRY glIsList(GLuint list);
extern void APIENTRY glDepthRange(GLclampd zNear, GLclampd zFar);
extern void APIENTRY glFrustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);
extern void APIENTRY glLoadIdentity(void);
extern void APIENTRY glLoadMatrixf(const GLfloat *m);
extern void APIENTRY glLoadMatrixd(const GLdouble *m);
extern void APIENTRY glMatrixMode(GLenum mode);
extern void APIENTRY glMultMatrixf(const GLfloat *m);
extern void APIENTRY glMultMatrixd(const GLdouble *m);
extern void APIENTRY glOrtho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);
extern void APIENTRY glPopMatrix(void);
extern void APIENTRY glPushMatrix(void);
extern void APIENTRY glRotated(GLdouble angle, GLdouble x, GLdouble y, GLdouble z);
extern void APIENTRY glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z);
extern void APIENTRY glScaled(GLdouble x, GLdouble y, GLdouble z);
extern void APIENTRY glScalef(GLfloat x, GLfloat y, GLfloat z);
extern void APIENTRY glTranslated(GLdouble x, GLdouble y, GLdouble z);
extern void APIENTRY glTranslatef(GLfloat x, GLfloat y, GLfloat z);
extern void APIENTRY glViewport(GLint x, GLint y, GLsizei width, GLsizei height);
extern void APIENTRY glArrayElement(GLint i);
extern void APIENTRY glBindTexture(GLenum target, GLuint texture);
extern void APIENTRY glColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *pointer);
extern void APIENTRY glDisableClientState(GLenum array);
extern void APIENTRY glDrawArrays(GLenum mode, GLint first, GLsizei count);
extern void APIENTRY glDrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices);
static void APIENTRY stub_glEdgeFlagPointer(GLsizei stride, const GLvoid *pointer) {  }
extern void APIENTRY glEnableClientState(GLenum array);
static void APIENTRY stub_glIndexPointer(GLenum type, GLsizei stride, const GLvoid *pointer) {  }
static void APIENTRY stub_glIndexub(GLubyte c) {  }
static void APIENTRY stub_glIndexubv(const GLubyte *c) {  }
extern void APIENTRY glInterleavedArrays(GLenum format, GLsizei stride, const GLvoid *pointer);
extern void APIENTRY glNormalPointer(GLenum type, GLsizei stride, const GLvoid *pointer);
extern void APIENTRY glPolygonOffset(GLfloat factor, GLfloat units);
extern void APIENTRY glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *pointer);
extern void APIENTRY glVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *pointer);
extern GLboolean APIENTRY glAreTexturesResident(GLsizei n, const GLuint *textures, GLboolean *residences);
static void APIENTRY stub_glCopyTexImage1D(GLenum target, GLint level, GLenum internalFormat, GLint x, GLint y, GLsizei width, GLint border) {  }
extern void APIENTRY glCopyTexImage2D(GLenum target, GLint level, GLenum internalFormat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border);
static void APIENTRY stub_glCopyTexSubImage1D(GLenum target, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width) {  }
extern void APIENTRY glCopyTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height);
extern void APIENTRY glDeleteTextures(GLsizei n, const GLuint *textures);
extern void APIENTRY glGenTextures(GLsizei n, GLuint *textures);
static void APIENTRY stub_glGetPointerv(GLenum pname, GLvoid* *params) {  }
extern GLboolean APIENTRY glIsTexture(GLuint texture);
extern void APIENTRY glPrioritizeTextures(GLsizei n, const GLuint *textures, const GLclampf *priorities);
static void APIENTRY stub_glTexSubImage1D(GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const GLvoid *pixels) {  }
extern void APIENTRY glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels);
extern void APIENTRY glPopClientAttrib(void);
extern void APIENTRY glPushClientAttrib(GLbitfield mask);

static GLCLTPROCTABLE g_icdTable = {
    OPENGL_VERSION_110_ENTRIES,
    {
        glNewList,
        glEndList,
        glCallList,
        glCallLists,
        glDeleteLists,
        glGenLists,
        glListBase,
        glBegin,
        glBitmap,
        stub_glColor3b,
        stub_glColor3bv,
        glColor3d,
        stub_glColor3dv,
        glColor3f,
        glColor3fv,
        stub_glColor3i,
        stub_glColor3iv,
        stub_glColor3s,
        stub_glColor3sv,
        glColor3ub,
        glColor3ubv,
        stub_glColor3ui,
        stub_glColor3uiv,
        stub_glColor3us,
        stub_glColor3usv,
        stub_glColor4b,
        stub_glColor4bv,
        glColor4d,
        stub_glColor4dv,
        glColor4f,
        glColor4fv,
        stub_glColor4i,
        stub_glColor4iv,
        stub_glColor4s,
        stub_glColor4sv,
        glColor4ub,
        glColor4ubv,
        stub_glColor4ui,
        stub_glColor4uiv,
        stub_glColor4us,
        stub_glColor4usv,
        glEdgeFlag,
        stub_glEdgeFlagv,
        glEnd,
        stub_glIndexd,
        stub_glIndexdv,
        stub_glIndexf,
        stub_glIndexfv,
        glIndexi,
        stub_glIndexiv,
        stub_glIndexs,
        stub_glIndexsv,
        glNormal3b,
        stub_glNormal3bv,
        glNormal3d,
        stub_glNormal3dv,
        glNormal3f,
        glNormal3fv,
        stub_glNormal3i,
        stub_glNormal3iv,
        stub_glNormal3s,
        stub_glNormal3sv,
        stub_glRasterPos2d,
        stub_glRasterPos2dv,
        glRasterPos2f,
        stub_glRasterPos2fv,
        glRasterPos2i,
        stub_glRasterPos2iv,
        stub_glRasterPos2s,
        stub_glRasterPos2sv,
        stub_glRasterPos3d,
        stub_glRasterPos3dv,
        glRasterPos3f,
        stub_glRasterPos3fv,
        stub_glRasterPos3i,
        stub_glRasterPos3iv,
        stub_glRasterPos3s,
        stub_glRasterPos3sv,
        stub_glRasterPos4d,
        stub_glRasterPos4dv,
        stub_glRasterPos4f,
        stub_glRasterPos4fv,
        stub_glRasterPos4i,
        stub_glRasterPos4iv,
        stub_glRasterPos4s,
        stub_glRasterPos4sv,
        stub_glRectd,
        stub_glRectdv,
        glRectf,
        stub_glRectfv,
        glRecti,
        stub_glRectiv,
        stub_glRects,
        stub_glRectsv,
        stub_glTexCoord1d,
        stub_glTexCoord1dv,
        glTexCoord1f,
        stub_glTexCoord1fv,
        stub_glTexCoord1i,
        stub_glTexCoord1iv,
        stub_glTexCoord1s,
        stub_glTexCoord1sv,
        glTexCoord2d,
        stub_glTexCoord2dv,
        glTexCoord2f,
        glTexCoord2fv,
        glTexCoord2i,
        stub_glTexCoord2iv,
        stub_glTexCoord2s,
        stub_glTexCoord2sv,
        stub_glTexCoord3d,
        stub_glTexCoord3dv,
        glTexCoord3f,
        stub_glTexCoord3fv,
        stub_glTexCoord3i,
        stub_glTexCoord3iv,
        stub_glTexCoord3s,
        stub_glTexCoord3sv,
        stub_glTexCoord4d,
        stub_glTexCoord4dv,
        stub_glTexCoord4f,
        stub_glTexCoord4fv,
        stub_glTexCoord4i,
        stub_glTexCoord4iv,
        stub_glTexCoord4s,
        stub_glTexCoord4sv,
        glVertex2d,
        stub_glVertex2dv,
        glVertex2f,
        glVertex2fv,
        glVertex2i,
        stub_glVertex2iv,
        stub_glVertex2s,
        stub_glVertex2sv,
        glVertex3d,
        stub_glVertex3dv,
        glVertex3f,
        glVertex3fv,
        glVertex3i,
        stub_glVertex3iv,
        stub_glVertex3s,
        stub_glVertex3sv,
        stub_glVertex4d,
        stub_glVertex4dv,
        glVertex4f,
        glVertex4fv,
        stub_glVertex4i,
        stub_glVertex4iv,
        stub_glVertex4s,
        stub_glVertex4sv,
        glClipPlane,
        glColorMaterial,
        glCullFace,
        glFogf,
        glFogfv,
        glFogi,
        glFogiv,
        glFrontFace,
        glHint,
        glLightf,
        glLightfv,
        glLighti,
        stub_glLightiv,
        glLightModelf,
        glLightModelfv,
        glLightModeli,
        stub_glLightModeliv,
        glLineStipple,
        glLineWidth,
        glMaterialf,
        glMaterialfv,
        stub_glMateriali,
        stub_glMaterialiv,
        glPointSize,
        glPolygonMode,
        glPolygonStipple,
        glScissor,
        glShadeModel,
        glTexParameterf,
        stub_glTexParameterfv,
        glTexParameteri,
        stub_glTexParameteriv,
        glTexImage1D,
        glTexImage2D,
        glTexEnvf,
        glTexEnvfv,
        glTexEnvi,
        stub_glTexEnviv,
        glTexGend,
        glTexGendv,
        glTexGenf,
        glTexGenfv,
        glTexGeni,
        stub_glTexGeniv,
        stub_glFeedbackBuffer,
        glSelectBuffer,
        glRenderMode,
        glInitNames,
        glLoadName,
        stub_glPassThrough,
        glPopName,
        glPushName,
        glDrawBuffer,
        glClear,
        glClearAccum,
        glClearIndex,
        glClearColor,
        glClearStencil,
        glClearDepth,
        glStencilMask,
        glColorMask,
        glDepthMask,
        stub_glIndexMask,
        glAccum,
        glDisable,
        glEnable,
        glFinish,
        glFlush,
        glPopAttrib,
        glPushAttrib,
        stub_glMap1d,
        stub_glMap1f,
        stub_glMap2d,
        stub_glMap2f,
        stub_glMapGrid1d,
        stub_glMapGrid1f,
        stub_glMapGrid2d,
        stub_glMapGrid2f,
        stub_glEvalCoord1d,
        stub_glEvalCoord1dv,
        stub_glEvalCoord1f,
        stub_glEvalCoord1fv,
        stub_glEvalCoord2d,
        stub_glEvalCoord2dv,
        stub_glEvalCoord2f,
        stub_glEvalCoord2fv,
        stub_glEvalMesh1,
        stub_glEvalPoint1,
        stub_glEvalMesh2,
        stub_glEvalPoint2,
        glAlphaFunc,
        glBlendFunc,
        glLogicOp,
        glStencilFunc,
        glStencilOp,
        glDepthFunc,
        glPixelZoom,
        glPixelTransferf,
        glPixelTransferi,
        stub_glPixelStoref,
        glPixelStorei,
        stub_glPixelMapfv,
        stub_glPixelMapuiv,
        stub_glPixelMapusv,
        glReadBuffer,
        stub_glCopyPixels,
        glReadPixels,
        glDrawPixels,
        glGetBooleanv,
        stub_glGetClipPlane,
        glGetDoublev,
        glGetError,
        glGetFloatv,
        glGetIntegerv,
        glGetLightfv,
        stub_glGetLightiv,
        stub_glGetMapdv,
        stub_glGetMapfv,
        stub_glGetMapiv,
        glGetMaterialfv,
        stub_glGetMaterialiv,
        stub_glGetPixelMapfv,
        stub_glGetPixelMapuiv,
        stub_glGetPixelMapusv,
        stub_glGetPolygonStipple,
        glGetString,
        glGetTexEnvfv,
        glGetTexEnviv,
        stub_glGetTexGendv,
        stub_glGetTexGenfv,
        stub_glGetTexGeniv,
        glGetTexImage,
        stub_glGetTexParameterfv,
        glGetTexParameteriv,
        stub_glGetTexLevelParameterfv,
        glGetTexLevelParameteriv,
        glIsEnabled,
        glIsList,
        glDepthRange,
        glFrustum,
        glLoadIdentity,
        glLoadMatrixf,
        glLoadMatrixd,
        glMatrixMode,
        glMultMatrixf,
        glMultMatrixd,
        glOrtho,
        glPopMatrix,
        glPushMatrix,
        glRotated,
        glRotatef,
        glScaled,
        glScalef,
        glTranslated,
        glTranslatef,
        glViewport,
        glArrayElement,
        glBindTexture,
        glColorPointer,
        glDisableClientState,
        glDrawArrays,
        glDrawElements,
        stub_glEdgeFlagPointer,
        glEnableClientState,
        stub_glIndexPointer,
        stub_glIndexub,
        stub_glIndexubv,
        glInterleavedArrays,
        glNormalPointer,
        glPolygonOffset,
        glTexCoordPointer,
        glVertexPointer,
        glAreTexturesResident,
        stub_glCopyTexImage1D,
        glCopyTexImage2D,
        stub_glCopyTexSubImage1D,
        glCopyTexSubImage2D,
        glDeleteTextures,
        glGenTextures,
        stub_glGetPointerv,
        glIsTexture,
        glPrioritizeTextures,
        stub_glTexSubImage1D,
        glTexSubImage2D,
        glPopClientAttrib,
        glPushClientAttrib,
    }
};

extern int   APIENTRY wglDescribePixelFormat(HDC, int, UINT, LPPIXELFORMATDESCRIPTOR);
extern BOOL  APIENTRY wglSetPixelFormat(HDC, int, const PIXELFORMATDESCRIPTOR*);
extern HGLRC APIENTRY wglCreateContext(HDC);
extern BOOL  APIENTRY wglDeleteContext(HGLRC);
extern BOOL  APIENTRY wglMakeCurrent(HDC, HGLRC);
extern BOOL  APIENTRY wglSwapBuffers(HDC);
extern PROC  APIENTRY wglGetProcAddress(LPCSTR);

BOOL APIENTRY DrvValidateVersion(ULONG ulVersion) {
    (void)ulVersion;
    return hw_global_init() ? TRUE : FALSE;
}

LONG APIENTRY DrvDescribePixelFormat(HDC hdc, INT iPixelFormat, ULONG cjpfd, PIXELFORMATDESCRIPTOR* ppfd) {
    return (LONG)wglDescribePixelFormat(hdc, iPixelFormat, (UINT)cjpfd, ppfd);
}

BOOL APIENTRY DrvSetPixelFormat(HDC hdc, LONG iPixelFormat) {
    return wglSetPixelFormat(hdc, (int)iPixelFormat, NULL);
}

DHGLRC APIENTRY DrvCreateLayerContext(HDC hdc, int iLayerPlane) {
    if (iLayerPlane != 0) return 0;
    return (DHGLRC)(ULONG_PTR)wglCreateContext(hdc);
}

DHGLRC APIENTRY DrvCreateContext(HDC hdc) {
    return DrvCreateLayerContext(hdc, 0);
}

BOOL APIENTRY DrvDeleteContext(DHGLRC dhglrc) {
    return wglDeleteContext((HGLRC)(ULONG_PTR)dhglrc);
}

PGLCLTPROCTABLE APIENTRY DrvSetContext(HDC hdc, DHGLRC dhglrc, PFN_SETPROCTABLE pfnSetProcTable) {
    if (!wglMakeCurrent(hdc, (HGLRC)(ULONG_PTR)dhglrc)) return NULL;
    if (pfnSetProcTable) pfnSetProcTable(&g_icdTable);
    return &g_icdTable;
}

BOOL APIENTRY DrvReleaseContext(DHGLRC dhglrc) {
    (void)dhglrc;
    return wglMakeCurrent(NULL, NULL);
}

BOOL APIENTRY DrvSwapBuffers(HDC hdc) {
    return wglSwapBuffers(hdc);
}

BOOL APIENTRY DrvSwapLayerBuffers(HDC hdc, UINT fuPlanes) {
    (void)fuPlanes;
    return wglSwapBuffers(hdc);
}

PROC APIENTRY DrvGetProcAddress(LPCSTR lpszProc) {
    return wglGetProcAddress(lpszProc);
}

BOOL APIENTRY DrvShareLists(DHGLRC d1, DHGLRC d2) {
    (void)d1; (void)d2;
    return TRUE;
}

BOOL APIENTRY DrvCopyContext(DHGLRC d1, DHGLRC d2, UINT mask) {
    (void)d1; (void)d2; (void)mask;
    return TRUE;
}

VOID APIENTRY DrvSetCallbackProcs(INT nProcs, PROC* pProcs) {
    (void)nProcs; (void)pProcs;
}

BOOL APIENTRY DrvDescribeLayerPlane(HDC hdc, INT iPixelFormat, INT iLayerPlane, UINT nBytes, LPLAYERPLANEDESCRIPTOR plpd) {
    (void)hdc;(void)iPixelFormat;(void)iLayerPlane;(void)nBytes;(void)plpd;
    return FALSE;
}

INT APIENTRY DrvSetLayerPaletteEntries(HDC a, INT b, INT c, INT d, CONST COLORREF* e) { (void)a;(void)b;(void)c;(void)d;(void)e; return 0; }
INT APIENTRY DrvGetLayerPaletteEntries(HDC a, INT b, INT c, INT d, COLORREF* e) { (void)a;(void)b;(void)c;(void)d;(void)e; return 0; }
BOOL APIENTRY DrvRealizeLayerPalette(HDC a, INT b, BOOL c) { (void)a;(void)b;(void)c; return FALSE; }
BOOL APIENTRY DrvPresentBuffers(HDC hdc, LPPRESENTBUFFERS p) { (void)p; return wglSwapBuffers(hdc); }
