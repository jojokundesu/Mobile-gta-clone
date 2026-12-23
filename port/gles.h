// The desktop OpenGL 4.1 names that the game uses, on OpenGL ES 3.1. Calls and constants that differ are replaced here; what ES lacks
// altogether (clip distance, depth clamping) is done in the shaders under #ifdef GL_ES.
#pragma once
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>  // after gl31.h, whose types it needs

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#define PORT_STR2(x) #x
#define PORT_STR(x) PORT_STR2(x)
#define PORT_SHADER_HEADER                                                                                                              \
  "#version 310 es\n#define SHADOW_SIZE " PORT_STR(PORT_SHADOW_SIZE) ".\n"                                                             \
  "precision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp usampler2D;\n"                             \
  "precision highp sampler2DArray;\nprecision highp sampler2DArrayShadow;\nprecision highp sampler2DShadow;\nprecision highp sampler2DMS;\n"

#define GL_RGBA16 0x805B
#define GL_DEPTH_CLAMP 0x864F
#define GL_CLIP_DISTANCE0 0x3000
#define GL_MULTISAMPLE 0x809D
#define GL_TIME_ELAPSED 0x88BF
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE

// ---- what the chip can do, asked once after the context is made --------------
struct PortCaps {
  bool anisotropy = false, timer = false;
  PFNGLGETQUERYOBJECTUI64VEXTPROC query64 = nullptr;
  int samples = 4;  // of the scene's picture: what port/app.h asks for, out of
  int most = 4;     // what the chip has
  bool floatTargets = false;  // the pictures on the way to the screen need them
  bool lowMemory = false;     // set by whoever starts the program, before the world is built
} portCaps;
static void portProbe() {
  const char *ext = (const char *)glGetString(GL_EXTENSIONS);
  if (!ext) ext = "";
  portCaps.anisotropy = strstr(ext, "GL_EXT_texture_filter_anisotropic") != nullptr;
  portCaps.query64 = (PFNGLGETQUERYOBJECTUI64VEXTPROC)eglGetProcAddress("glGetQueryObjectui64vEXT");
  portCaps.timer = strstr(ext, "GL_EXT_disjoint_timer_query") != nullptr && portCaps.query64;
  // the most samples, up to four, that both of the scene's multisampled textures can have here
  for (const GLenum f : {(GLenum)GL_RGBA16F, (GLenum)GL_DEPTH_COMPONENT32F}) {
    GLint n = 0;
    glGetInternalformativ(GL_TEXTURE_2D_MULTISAMPLE, f, GL_SAMPLES, 1, &n);  // the first is the largest
    portCaps.most = n < 1 ? 1 : n < portCaps.most ? n : portCaps.most;
  }
  const GLubyte *version = glGetString(GL_VERSION);
  int major = 0, minor = 0;
  if (version) sscanf((const char *)version, "OpenGL ES %d.%d", &major, &minor);
  portCaps.floatTargets = major * 10 + minor >= 32 || strstr(ext, "GL_EXT_color_buffer_float") != nullptr;
}

// States ES does not have are left alone: multisampling is always on for multisampled targets, and the other two are done in the shaders.
static inline void portEnable(GLenum cap) {
  if (cap != GL_MULTISAMPLE && cap != GL_DEPTH_CLAMP && cap != GL_CLIP_DISTANCE0) glEnable(cap);
}
static inline void portDisable(GLenum cap) {
  if (cap != GL_MULTISAMPLE && cap != GL_DEPTH_CLAMP && cap != GL_CLIP_DISTANCE0) glDisable(cap);
}
static inline void portTexParameterf(GLenum target, GLenum name, GLfloat v) {
  if (name != GL_TEXTURE_MAX_ANISOTROPY_EXT || portCaps.anisotropy) glTexParameterf(target, name, v);
}
static inline void portDrawBuffer(GLenum b) { glDrawBuffers(1, &b); }  // only ever GL_NONE
// ES wants the client format and type to match the internal format, also when no data is given.
static inline void portTexImage2D(GLenum target, GLint level, GLint ifmt, GLsizei w, GLsizei h, GLint border, GLenum fmt, GLenum type,
                                  const void *px) {
  static std::vector<uint32_t> packed;
  switch (ifmt) {
    case GL_R32F: fmt = GL_RED, type = GL_FLOAT; break;
    case GL_RG16F: fmt = GL_RG, type = GL_FLOAT; break;
    case GL_RG8: fmt = GL_RG, type = GL_UNSIGNED_BYTE; break;
    case GL_R11F_G11F_B10F: fmt = GL_RGB, type = GL_FLOAT; break;
    case GL_DEPTH_COMPONENT24: type = GL_UNSIGNED_INT; break;
    case GL_RGBA16:  // 16 bit integers in [0, 1] are not there. Only the noise is stored so: ten bits carry it in half the bytes of half
      if (px) {      // floats, and its fourth channel, left with two bits, is never read
        const uint16_t *s = (const uint16_t *)px;
        packed.resize((size_t)w * h);
        auto ten = [](uint16_t v) { return (uint32_t)((v * 1023u + 32767u) / 65535u); };
        for (size_t i = 0; i < packed.size(); i++, s += 4) packed[i] = ten(s[0]) | ten(s[1]) << 10 | ten(s[2]) << 20 | (uint32_t)(s[3] >> 14) << 30;
        px = packed.data();
      }
      ifmt = GL_RGB10_A2, fmt = GL_RGBA, type = GL_UNSIGNED_INT_2_10_10_10_REV;
      break;
  }
  glTexImage2D(target, level, ifmt, w, h, border, fmt, type, px);
}
static inline void portTexImage2DMultisample(GLenum target, GLsizei samples, GLenum ifmt, GLsizei w, GLsizei h, GLboolean fixed) {
  glTexStorage2DMultisample(target, samples, ifmt, w, h, fixed);
}
static inline void portMultiDrawArrays(GLenum mode, const GLint *first, const GLsizei *count, GLsizei n) {
  for (GLsizei i = 0; i < n; i++) glDrawArrays(mode, first[i], count[i]);
}
static inline void portGetQueryObjectiv(GLuint id, GLenum what, GLint *out) {  // only the game's timer asks
  GLuint v = 0;
  if (portCaps.timer) glGetQueryObjectuiv(id, what, &v);
  *out = (GLint)v;
}
static inline void portGetQueryObjectui64v(GLuint id, GLenum what, GLuint64 *out) {
  if (portCaps.query64) portCaps.query64(id, what, out);
}
static inline void portBeginQuery(GLenum target, GLuint id) {
  if (target != GL_TIME_ELAPSED || portCaps.timer) glBeginQuery(target, id);
}
static inline void portEndQuery(GLenum target) {
  if (target != GL_TIME_ELAPSED || portCaps.timer) glEndQuery(target);
}

#define glEnable portEnable
#define glDisable portDisable
#define glTexParameterf portTexParameterf
#define glDrawBuffer portDrawBuffer
#define glTexImage2D portTexImage2D
#define glTexImage2DMultisample portTexImage2DMultisample
#define glMultiDrawArrays portMultiDrawArrays
#define glGetQueryObjectiv portGetQueryObjectiv
#define glGetQueryObjectui64v portGetQueryObjectui64v
#define glBeginQuery portBeginQuery
#define glEndQuery portEndQuery
