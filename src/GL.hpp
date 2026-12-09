#pragma once
// Minimal runtime-resolved OpenGL ES 3.1 API table. Nothing is linked: every entry is looked up through
// eglGetProcAddress / dlsym at runtime so the mod loads even if a function is missing (feature then disabled).
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>
#include <string>
#include <vector>
#include "Common.hpp"

#define FL_GL_FUNCS(X) \
  X(glCreateShader) X(glShaderSource) X(glCompileShader) X(glGetShaderiv) X(glGetShaderInfoLog) X(glDeleteShader) \
  X(glCreateProgram) X(glAttachShader) X(glLinkProgram) X(glGetProgramiv) X(glGetProgramInfoLog) X(glUseProgram) X(glDeleteProgram) \
  X(glGetUniformLocation) X(glUniform1i) X(glUniform1f) X(glUniform2f) X(glUniform3f) X(glUniform4f) X(glUniform1ui) X(glUniform2i) X(glUniform4fv) X(glUniformMatrix4fv) \
  X(glGenBuffers) X(glBindBuffer) X(glBufferData) X(glBufferSubData) X(glBindBufferBase) X(glDeleteBuffers) X(glBindBufferRange) \
  X(glGenVertexArrays) X(glBindVertexArray) X(glDeleteVertexArrays) X(glEnableVertexAttribArray) X(glDisableVertexAttribArray) \
  X(glVertexAttribPointer) X(glVertexAttribDivisor) \
  X(glDrawElements) X(glDrawArrays) X(glDrawElementsInstanced) X(glDrawElementsIndirect) X(glDispatchCompute) X(glMemoryBarrier) X(glBindImageTexture) \
  X(glGenTextures) X(glBindTexture) X(glTexStorage2D) X(glTexParameteri) X(glActiveTexture) X(glDeleteTextures) X(glTexSubImage2D) \
  X(glCompressedTexSubImage2D) X(glCopyTexSubImage2D) \
  X(glGenFramebuffers) X(glBindFramebuffer) X(glFramebufferTexture2D) X(glBlitFramebuffer) X(glCheckFramebufferStatus) X(glDeleteFramebuffers) \
  X(glGetFramebufferAttachmentParameteriv) X(glInvalidateFramebuffer) \
  X(glEnable) X(glDisable) X(glDepthFunc) X(glDepthMask) X(glColorMask) X(glPolygonOffset) X(glViewport) X(glCullFace) X(glFrontFace) \
  X(glGetIntegerv) X(glGetError) X(glGetString) X(glGetStringi) X(glGenQueries) X(glBeginQuery) X(glEndQuery) X(glGetQueryObjectuiv) X(glDeleteQueries) \
  X(glClear) X(glClearDepthf) X(glFlush) X(glIsEnabled) X(glBlendFunc) X(glGetBooleanv) X(glGetFloatv)

namespace fl::gl {

struct Api {
#define X(n) decltype(&::n) n = nullptr;
  FL_GL_FUNCS(X)
#undef X
  bool loaded = false;
  bool hasCompute = false, hasIndirect = false;
  int major = 0, minor = 0;
  bool hasASTC = false;              // GL_KHR_texture_compression_astc_ldr
  bool hasSparse = false;            // GL_EXT_sparse_texture (optional; software tile pool otherwise)
  bool hasMultiDrawIndirect = false; // GL_EXT_multi_draw_indirect
  bool hasConservativeQuery = false;
  std::string renderer;              // GL_RENDERER string, e.g. "Mali-G57 MC2"
  bool isMali = false;
  int maliModel = 0;                 // 57 for Mali-G57, 0 when unknown / not Mali
};

using ProcResolver = void* (*)(const char*);
Api& api();
bool load(ProcResolver resolver = nullptr);   // default resolver: eglGetProcAddress via dlsym
inline bool ok() { return api().loaded; }

// ----- small RAII helpers
struct Program {
  GLuint id = 0;
  bool compileCompute(const char* src);
  bool compile(const char* vs, const char* fs);
  void destroy();
  GLint u(const char* name) const;
  ~Program() { destroy(); }
};
struct Buffer {
  GLuint id = 0; GLenum target = GL_ARRAY_BUFFER; size_t size = 0;
  void create(GLenum tgt, size_t bytes, const void* data, GLenum usage);
  void update(size_t off, const void* data, size_t bytes);
  void destroy();
  ~Buffer() { destroy(); }
};
// Stack of GL state we touch; restores whatever the game had bound/enabled.
struct StateGuard {
  StateGuard(); ~StateGuard();
 private:
  static constexpr int kUnits = 6;     // texture units the mod touches (0 = HZB build, 4 = SVT atlas, 5 = HZB pyramid)
  GLint prog = 0, vao = 0, arrayBuf = 0, elemBuf = 0, fbo = 0, tex2d = 0, activeTex = 0, vp[4] = {}, unitTex[kUnits] = {}, cullMode = GL_BACK, frontFace = GL_CCW;
  bool saved = false;                  // false when the GL table was not loaded yet: the destructor then restores nothing
  GLboolean depthTest = 0, cull = 0, blend = 0, depthMask = 1, colorMask[4] = {1, 1, 1, 1}, scissor = 0, poly = 0;
  GLint depthFunc = GL_LESS;
};

}  // namespace fl::gl
