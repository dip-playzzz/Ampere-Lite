// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 dip-playzzz and contributors; derived in part from Fluidium 1.0.1 (Craftandoof). See NOTICE.md.
#include "GL.hpp"
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>

namespace fl::gl {

static Api gApi;
Api& api() { return gApi; }

static void* defaultResolve(const char* name) {
  using Fn = void* (*)(const char*);
  static Fn egl = reinterpret_cast<Fn>(dlsym(RTLD_DEFAULT, "eglGetProcAddress"));
  void* p = egl ? egl(name) : nullptr;
  if (!p) p = dlsym(RTLD_DEFAULT, name);
  return p;
}

bool load(ProcResolver r) {
  if (!r) r = defaultResolve;
  bool all = true;
#define X(n) gApi.n = reinterpret_cast<decltype(gApi.n)>(r(#n)); if (!gApi.n) { all = false; FL_LOGW("GL: missing {}", #n); }
  FL_GL_FUNCS(X)
#undef X
  gApi.loaded = gApi.glGetString && gApi.glGetIntegerv;
  if (!gApi.loaded) return false;
  gApi.glGetIntegerv(GL_MAJOR_VERSION, &gApi.major); gApi.glGetIntegerv(GL_MINOR_VERSION, &gApi.minor);
  gApi.hasCompute = all && (gApi.major > 3 || (gApi.major == 3 && gApi.minor >= 1));
  gApi.hasIndirect = gApi.hasCompute;
  GLint n = 0; gApi.glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (GLint i = 0; i < n && gApi.glGetStringi; ++i) {
    const char* e = reinterpret_cast<const char*>(gApi.glGetStringi(GL_EXTENSIONS, GLuint(i)));
    if (!e) continue;
    if (!std::strcmp(e, "GL_KHR_texture_compression_astc_ldr")) gApi.hasASTC = true;
    else if (!std::strcmp(e, "GL_EXT_sparse_texture")) gApi.hasSparse = true;
    else if (!std::strcmp(e, "GL_EXT_multi_draw_indirect")) gApi.hasMultiDrawIndirect = true;
    else if (!std::strcmp(e, "GL_IMG_texture_compression_pvrtc")) gApi.hasPVRTC = true;
  }
  if (const char* r = reinterpret_cast<const char*>(gApi.glGetString(GL_RENDERER))) gApi.renderer = r;
  if (const char* v = reinterpret_cast<const char*>(gApi.glGetString(GL_VENDOR))) gApi.vendor = v;
  gApi.gpu = classifyRenderer(gApi.renderer, gApi.vendor);
  gApi.isMali = gApi.gpu.vendor == GpuVendor::Mali; gApi.maliModel = gApi.isMali ? gApi.gpu.model : 0;
  gApi.hasConservativeQuery = gApi.major >= 3;   // GL_ANY_SAMPLES_PASSED_CONSERVATIVE is core in ES 3.0
  GLint maxTex = 0, wgInv = 0, ssboBlocks = 0;      // one line users can paste when a GPU needs support: identity + the limits the compute passes depend on
  gApi.glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
  if (gApi.hasCompute) { gApi.glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &wgInv); gApi.glGetIntegerv(GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS, &ssboBlocks); }
  FL_LOGI("GPU report: ES {}.{} vendor=\"{}\" renderer=\"{}\" gpu={} model={} | compute={} (max invocations {}, SSBO blocks {}) astc={} pvrtc={} sparse={} mdi={} maxTex={}",
          gApi.major, gApi.minor, gApi.vendor, gApi.renderer, gpuVendorName(gApi.gpu.vendor), gApi.gpu.model, gApi.hasCompute, wgInv, ssboBlocks,
          gApi.hasASTC, gApi.hasPVRTC, gApi.hasSparse, gApi.hasMultiDrawIndirect, maxTex);
  return true;
}

static GLuint compileStage(GLenum type, const char* src) {
  auto& g = api(); GLuint s = g.glCreateShader(type);
  g.glShaderSource(s, 1, &src, nullptr); g.glCompileShader(s);
  GLint ok = 0; g.glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[1024] = {}; g.glGetShaderInfoLog(s, sizeof(log), nullptr, log); FL_LOGE("shader compile failed: {}", log); g.glDeleteShader(s); return 0; }
  return s;
}
static bool linkProgram(GLuint& prog, GLuint a, GLuint b) {
  auto& g = api();
  prog = g.glCreateProgram(); g.glAttachShader(prog, a); if (b) g.glAttachShader(prog, b);
  g.glLinkProgram(prog); GLint ok = 0; g.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  g.glDeleteShader(a); if (b) g.glDeleteShader(b);
  if (!ok) { char log[1024] = {}; g.glGetProgramInfoLog(prog, sizeof(log), nullptr, log); FL_LOGE("program link failed: {}", log); g.glDeleteProgram(prog); prog = 0; return false; }
  return true;
}
bool Program::compileCompute(const char* src) { destroy(); GLuint c = compileStage(GL_COMPUTE_SHADER, src); return c && linkProgram(id, c, 0); }
bool Program::compile(const char* vs, const char* fs) {
  destroy(); GLuint v = compileStage(GL_VERTEX_SHADER, vs), f = compileStage(GL_FRAGMENT_SHADER, fs);
  if (!v || !f) return false; return linkProgram(id, v, f);
}
void Program::destroy() { if (id && ok()) api().glDeleteProgram(id); id = 0; }
GLint Program::u(const char* n) const { return api().glGetUniformLocation(id, n); }

void Buffer::create(GLenum tgt, size_t bytes, const void* data, GLenum usage) {
  auto& g = api(); if (!id) g.glGenBuffers(1, &id);
  target = tgt; size = bytes; g.glBindBuffer(tgt, id); g.glBufferData(tgt, GLsizeiptr(bytes), data, usage);
}
void Buffer::update(size_t off, const void* d, size_t n) { auto& g = api(); g.glBindBuffer(target, id); g.glBufferSubData(target, GLintptr(off), GLsizeiptr(n), d); }
void Buffer::destroy() { if (id && ok()) api().glDeleteBuffers(1, &id); id = 0; size = 0; }

StateGuard::StateGuard() {
  auto& g = api(); if (!ok()) return;
  g.glGetIntegerv(GL_CURRENT_PROGRAM, &prog); g.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  g.glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuf);
  g.glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo); g.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);   // may differ (blits)
  g.glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex2d); g.glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTex);
  g.glGetIntegerv(GL_VIEWPORT, vp); g.glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
  depthTest = g.glIsEnabled(GL_DEPTH_TEST); cull = g.glIsEnabled(GL_CULL_FACE); blend = g.glIsEnabled(GL_BLEND);
  scissor = g.glIsEnabled(GL_SCISSOR_TEST); poly = g.glIsEnabled(GL_POLYGON_OFFSET_FILL);
  stencil = g.glIsEnabled(GL_STENCIL_TEST); a2c = g.glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
  g.glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask); g.glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
  g.glGetIntegerv(GL_CULL_FACE_MODE, &cullMode); g.glGetIntegerv(GL_FRONT_FACE, &frontFace);
  g.glGetIntegerv(GL_DRAW_INDIRECT_BUFFER_BINDING, &drawIndirect);
  savedSamplers = g.glBindSampler != nullptr;
  for (int u = 0; u < kUnits; ++u) {
    g.glActiveTexture(GLenum(GL_TEXTURE0 + u)); g.glGetIntegerv(GL_TEXTURE_BINDING_2D, &unitTex[u]);
    if (savedSamplers) g.glGetIntegerv(GL_SAMPLER_BINDING, &unitSampler[u]);
  }
  g.glActiveTexture(GLenum(activeTex));
  if (g.hasCompute && g.glGetIntegeri_v) {      // ES 3.1: the culling / HZB compute passes rebind these global (indexed) points
    g.glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &ssboGeneric);
    for (int i = 0; i < kSsbo; ++i) g.glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, GLuint(i), &ssbo[i]);
    for (int i = 0; i < kImages; ++i) {
      g.glGetIntegeri_v(GL_IMAGE_BINDING_NAME, GLuint(i), &img[i].name); g.glGetIntegeri_v(GL_IMAGE_BINDING_LEVEL, GLuint(i), &img[i].level);
      g.glGetIntegeri_v(GL_IMAGE_BINDING_LAYERED, GLuint(i), &img[i].layered); g.glGetIntegeri_v(GL_IMAGE_BINDING_LAYER, GLuint(i), &img[i].layer);
      g.glGetIntegeri_v(GL_IMAGE_BINDING_ACCESS, GLuint(i), &img[i].access); g.glGetIntegeri_v(GL_IMAGE_BINDING_FORMAT, GLuint(i), &img[i].format);
    }
    savedCompute = true;
  }
  saved = true;
}

void StateGuard::neutralizeDrawState() {
  auto& g = api(); if (!ok()) return;
  g.glDisable(GL_BLEND); g.glDisable(GL_SCISSOR_TEST); g.glDisable(GL_STENCIL_TEST); g.glDisable(GL_POLYGON_OFFSET_FILL); g.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
  if (g.glBindSampler) {                         // a sampler object left on a unit would override the texture parameters the mod set
    GLint at = 0; g.glGetIntegerv(GL_ACTIVE_TEXTURE, &at);
    for (int u : {0, 4, 5}) { g.glActiveTexture(GLenum(GL_TEXTURE0 + u)); g.glBindSampler(GLuint(u), 0); }
    g.glActiveTexture(GLenum(at));
  }
}

StateGuard::~StateGuard() {
  auto& g = api(); if (!ok() || !saved) return;
  for (int u = 0; u < kUnits; ++u) {
    g.glActiveTexture(GLenum(GL_TEXTURE0 + u)); g.glBindTexture(GL_TEXTURE_2D, GLuint(unitTex[u]));
    if (savedSamplers) g.glBindSampler(GLuint(u), GLuint(unitSampler[u]));
  }
  if (savedCompute) {
    for (int i = 0; i < kSsbo; ++i) g.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, GLuint(i), GLuint(ssbo[i]));
    g.glBindBuffer(GL_SHADER_STORAGE_BUFFER, GLuint(ssboGeneric));
    for (int i = 0; i < kImages; ++i) g.glBindImageTexture(GLuint(i), GLuint(img[i].name), img[i].level, GLboolean(img[i].layered), img[i].layer, GLenum(img[i].access), GLenum(img[i].format));
  }
  g.glCullFace(GLenum(cullMode)); g.glFrontFace(GLenum(frontFace));
  g.glUseProgram(GLuint(prog)); g.glBindVertexArray(GLuint(vao)); g.glBindBuffer(GL_ARRAY_BUFFER, GLuint(arrayBuf));
  g.glBindBuffer(GL_DRAW_INDIRECT_BUFFER, GLuint(drawIndirect));
  g.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(drawFbo)); g.glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(readFbo));
  g.glActiveTexture(GLenum(activeTex)); g.glBindTexture(GL_TEXTURE_2D, GLuint(tex2d));
  g.glViewport(vp[0], vp[1], vp[2], vp[3]); g.glDepthFunc(GLenum(depthFunc)); g.glDepthMask(depthMask);
  g.glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
  auto set = [&](GLenum cap, GLboolean on) { on ? g.glEnable(cap) : g.glDisable(cap); };
  set(GL_DEPTH_TEST, depthTest); set(GL_CULL_FACE, cull); set(GL_BLEND, blend); set(GL_SCISSOR_TEST, scissor); set(GL_POLYGON_OFFSET_FILL, poly);
  set(GL_STENCIL_TEST, stencil); set(GL_SAMPLE_ALPHA_TO_COVERAGE, a2c);
}

}  // namespace fl::gl
