#include "Gl.hpp"
#include <dlfcn.h>

namespace fstab::gl {

static Api gApi;
Api& api() { return gApi; }

static void* resolve(const char* name) {
  using Fn = void* (*)(const char*);
  static Fn egl = reinterpret_cast<Fn>(dlsym(RTLD_DEFAULT, "eglGetProcAddress"));
  void* p = egl ? egl(name) : nullptr;
  if (!p) p = dlsym(RTLD_DEFAULT, name);
  return p;
}

bool load() {
  if (gApi.loaded) return true;
  bool all = true;
#define X(n) gApi.n = reinterpret_cast<decltype(gApi.n)>(resolve(#n)); if (!gApi.n) { all = false; FSTAB_LOGW("GL: missing {}", #n); }
  FSTAB_GL_FUNCS(X)
#undef X
  if (!all) return false;
  gApi.glGetIntegerv(GL_MAJOR_VERSION, &gApi.major); gApi.glGetIntegerv(GL_MINOR_VERSION, &gApi.minor);
  if (const char* r = reinterpret_cast<const char*>(gApi.glGetString(GL_RENDERER))) gApi.renderer = r;
  gApi.loaded = gApi.major >= 3;
  FSTAB_LOGI("GL ES {}.{} renderer=\"{}\"", gApi.major, gApi.minor, gApi.renderer);
  return gApi.loaded;
}

static const GLenum kCapList[7] = {GL_BLEND, GL_DEPTH_TEST, GL_CULL_FACE, GL_STENCIL_TEST, GL_SCISSOR_TEST, GL_POLYGON_OFFSET_FILL, GL_SAMPLE_ALPHA_TO_COVERAGE};

StateSaver::StateSaver() {
  auto& g = api();
  g.glGetIntegerv(GL_CURRENT_PROGRAM, &prog_); g.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao_);
  g.glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFb_); g.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFb_);
  g.glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &packBuf_); g.glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpackBuf_);
  g.glGetIntegerv(GL_VIEWPORT, vp_); g.glGetIntegerv(GL_SCISSOR_BOX, sc_);
  g.glGetIntegerv(GL_PACK_ALIGNMENT, &packAlign_); g.glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpackAlign_);
  g.glGetBooleanv(GL_COLOR_WRITEMASK, cm_);
  for (int i = 0; i < kCaps; ++i) caps_[i] = g.glIsEnabled(kCapList[i]);
  g.glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTex_);
  for (int u = 0; u < kUnits; ++u) {
    g.glActiveTexture(GL_TEXTURE0 + u);
    g.glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex_[u]); g.glGetIntegerv(GL_SAMPLER_BINDING, &smp_[u]);
  }
  g.glActiveTexture(GLenum(activeTex_));
  // neutral state for our own work: CPU pointers (not buffer offsets) for uploads, tightly packed rows
  g.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  g.glPixelStorei(GL_PACK_ALIGNMENT, 1); g.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
}

StateSaver::~StateSaver() {
  auto& g = api();
  for (int u = 0; u < kUnits; ++u) {
    g.glActiveTexture(GL_TEXTURE0 + u);
    g.glBindTexture(GL_TEXTURE_2D, GLuint(tex_[u])); g.glBindSampler(GLuint(u), GLuint(smp_[u]));
  }
  g.glActiveTexture(GLenum(activeTex_));
  g.glBindBuffer(GL_PIXEL_PACK_BUFFER, GLuint(packBuf_)); g.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, GLuint(unpackBuf_));
  g.glPixelStorei(GL_PACK_ALIGNMENT, packAlign_); g.glPixelStorei(GL_UNPACK_ALIGNMENT, unpackAlign_);
  g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(drawFb_)); g.glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(readFb_));
  g.glUseProgram(GLuint(prog_)); g.glBindVertexArray(GLuint(vao_));
  g.glViewport(vp_[0], vp_[1], vp_[2], vp_[3]); g.glScissor(sc_[0], sc_[1], sc_[2], sc_[3]);
  g.glColorMask(cm_[0], cm_[1], cm_[2], cm_[3]);
  for (int i = 0; i < kCaps; ++i) caps_[i] ? g.glEnable(kCapList[i]) : g.glDisable(kCapList[i]);
}

}  // namespace fstab::gl
