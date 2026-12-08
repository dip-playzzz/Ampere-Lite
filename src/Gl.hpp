#pragma once
// Runtime-resolved OpenGL ES 3.0 function table (nothing is linked) and a full GL state saver.
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>
#include <string>
#include "Common.hpp"

#define FSTAB_GL_FUNCS(X) \
  X(glCreateShader) X(glShaderSource) X(glCompileShader) X(glGetShaderiv) X(glGetShaderInfoLog) X(glDeleteShader) \
  X(glCreateProgram) X(glAttachShader) X(glLinkProgram) X(glGetProgramiv) X(glGetProgramInfoLog) X(glUseProgram) X(glDeleteProgram) \
  X(glGetUniformLocation) X(glUniform1i) X(glUniform1f) X(glUniform2f) \
  X(glGenBuffers) X(glBindBuffer) X(glBufferData) X(glDeleteBuffers) X(glMapBufferRange) X(glUnmapBuffer) \
  X(glGenVertexArrays) X(glBindVertexArray) X(glDeleteVertexArrays) X(glDrawArrays) \
  X(glGenTextures) X(glBindTexture) X(glTexStorage2D) X(glTexParameteri) X(glActiveTexture) X(glDeleteTextures) X(glTexSubImage2D) \
  X(glBindSampler) \
  X(glGenFramebuffers) X(glBindFramebuffer) X(glFramebufferTexture2D) X(glBlitFramebuffer) X(glCheckFramebufferStatus) X(glDeleteFramebuffers) \
  X(glReadPixels) X(glPixelStorei) X(glFenceSync) X(glGetSynciv) X(glDeleteSync) \
  X(glEnable) X(glDisable) X(glIsEnabled) X(glViewport) X(glScissor) X(glColorMask) \
  X(glGetIntegerv) X(glGetBooleanv) X(glGetError) X(glGetString)

namespace fstab::gl {

struct Api {
#define X(n) decltype(&::n) n = nullptr;
  FSTAB_GL_FUNCS(X)
#undef X
  bool loaded = false;
  int major = 0, minor = 0;
  std::string renderer;
};
Api& api();
bool load();                       // resolves every function through eglGetProcAddress / dlsym; false if any is missing

// Saves everything the extra-frame pass touches and restores it exactly (the game's renderer caches GL state, so any leak shows up as glitches).
class StateSaver {
 public:
  StateSaver();
  ~StateSaver();
  StateSaver(const StateSaver&) = delete; StateSaver& operator=(const StateSaver&) = delete;
 private:
  static constexpr int kUnits = 2, kCaps = 8, kPixelStore = 8;
  GLint prog_ = 0, vao_ = 0, drawFb_ = 0, readFb_ = 0, packBuf_ = 0, unpackBuf_ = 0, activeTex_ = 0;
  GLint vp_[4] = {}, sc_[4] = {}, tex_[kUnits] = {}, smp_[kUnits] = {}, ps_[kPixelStore] = {};
  GLboolean cm_[4] = {1, 1, 1, 1}, caps_[kCaps] = {};
};

}  // namespace fstab::gl
