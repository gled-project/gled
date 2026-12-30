// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLValidation.h"

#include <TMath.h>

#include <algorithm>
#include <cmath>

#ifdef GLED_RNR_INSTRUMENTS

using namespace gled;
using namespace GLShaderNS;

namespace
{
  // Indexed by CompareWhen_e.
  const char* const s_compare_when[] = { "at", "pre", "draw", "post" };

  const char* glass_name(A_Rnr* r) { return r && r->fImg ? r->fImg->GetCI()->fName.Data() : "-"; }
  TString     lens_id   (A_Rnr* r) { return r && r->fImg ? r->fImg->fLens->Identify() : TString("-"); }

  // The bytes of a mesh's entries, to see a mesh change while an instanced draw names it.
  ULong64_t mesh_hash(const REveRenderData& rd)
  {
    ULong64_t h = 1469598103934665603ull;
    for (const REveRenderData::Entry &e : rd.RefEntries())
    {
      const UChar_t *p = reinterpret_cast<const UChar_t*>(e.RawData());
      for (size_t i = 0; i < e.Bytes(); ++i) h = (h ^ p[i]) * 1099511628211ull;
    }
    return h;
  }
}

GLValidation::GLValidation(GLRnrDriver& rd) : fRD(rd)
{
  mStateDrawChecks = mStateCallChecks = 0;
  mPostQuery       = 0;
  bPostQueryOpen   = bPostSegOpen = false;
  mPostRnr         = 0;
}

void GLValidation::PrintCounts()
{
  print_stack_checks();
  print_counts();
}

void GLValidation::BeginRender()
{
  if ( ! fRD.mStateTracker.mTexStack.empty())
  {
    const TString msg = TString::Format("GLRnrDriver::BeginRender %zu textures were pushed and not popped.",
                                        fRD.mStateTracker.mTexStack.size());
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
}

void GLValidation::EndRender()
{
  for (GLenum e = glGetError(); e != GL_NO_ERROR; e = glGetError())
    printf("GLRnrDriver::EndRender GL error 0x%x.\n", e);
}

void GLValidation::StacksBegin()
{
  check_stack_bottoms();
  mStatePrevDiffs.clear();
}

void GLValidation::StacksEnd()
{
  GLStateTracker &st = fRD.mStateTracker;
  for (GLStateTracker::StateStack &f : st.mStateStacks)
    if (f.fTop != 0)
      st.stack_warn(TString::Format("GLRnrDriver::EndRender state stack of %s not empty at the end of a render.",
                                    f.fCI->fName.Data()));
}

void GLValidation::check_stack_bottoms()
{
  // What earlier renders left in GL: the first render's bottom against GL now.
  GLStateDiffs c;
  for (Int_t k = 0; k < (Int_t) fRD.mStateTracker.mStateStacks.size(); ++k)
  {
    GLStateTracker::StateStack &f = fRD.mStateTracker.mStateStacks[k];
    if (f.fFirstBottom.empty())
    {
      for (Int_t i = 0; i < f.fFuncs.fNLenses; ++i) f.fFirstBottom.push_back(GledNS::ConstructLens(f.fCI->fFid));
      f.fFuncs.fCopy(f.fFirstBottom.data(), f.entry(0));
      continue;
    }
    c.fStack = k;
    f.fFuncs.fCompareGL(f.fFirstBottom.data(), &fRD, c);
  }
  for (const GLStateDiffs::Diff &d : c.fDiffs)
  {
    const char *mod = fRD.mStateTracker.mStateStacks[d.fStack].fCI->fName.Data();
    if (++mStateDiffs[TString::Format("%s.%s bottom - %s", mod, d.fGroup, d.fMember)] == 1)
      printf("RnrDriver stack bottom differs from the first render's: %s.%s: %s first %s now %s\n",
             mod, d.fGroup, d.fMember, d.fStackValue.Data(), d.fGL.Data());
  }
}

void GLValidation::NoteStackCall(GLStateTracker::StateStack& s, const char* call, A_Rnr* rnr)
{
  Int_t others = 0;
  for (GLStateTracker::StateStack &f : fRD.mStateTracker.mStateStacks)
    if (&f != &s && f.fTop > 0) ++others;
  // 'op' also for a ZRnrModList's elements (OpRnrHolder); a glass only when a renderer calls a mod itself.
  const char *via = fRD.mOpRnr == rnr ? "op" : glass_name(fRD.mOpRnr);
  ++mStateCalls[TString::Format("%s %s via %s depth %d others %d", s.fCI->fName.Data(), call, via, s.fTop, others)];
}

void GLValidation::CompareStacks(A_Rnr* rnr, CompareWhen_e when)
{
  // At a draw every difference counts; after a call only those the call made.
  GLStateDiffs c;
  for (Int_t k = 0; k < (Int_t) fRD.mStateTracker.mStateStacks.size(); ++k)
  {
    GLStateTracker::StateStack &f = fRD.mStateTracker.mStateStacks[k];
    c.fStack = k;
    f.fFuncs.fCompareGL(f.entry(f.fTop), &fRD, c);
  }
  if (when == CW_AtDraw) ++mStateDrawChecks;
  else                   ++mStateCallChecks;

  for (const GLStateDiffs::Diff &d : c.fDiffs)
  {
    if (when != CW_AtDraw &&
        std::any_of(mStatePrevDiffs.begin(), mStatePrevDiffs.end(), [&](const GLStateDiffs::Diff& p)
                    { return p.fStack == d.fStack && p.fGroup == d.fGroup && p.fMember == d.fMember &&
                             p.fStackValue == d.fStackValue && p.fGL == d.fGL; }))
      continue;
    const char *mod   = fRD.mStateTracker.mStateStacks[d.fStack].fCI->fName.Data();
    const char *glass = glass_name(rnr);
    const TString key = TString::Format("%s.%s %s %s %s", mod, d.fGroup, s_compare_when[when], glass, d.fMember);
    if (++mStateDiffs[key] > 1) continue;
    const TString lens = lens_id(rnr);
    if (when == CW_AtDraw)
      printf("RnrDriver stack %s.%s differs from GL at %s %s: %s stack %s GL %s\n",
             mod, d.fGroup, glass, lens.Data(), d.fMember, d.fStackValue.Data(), d.fGL.Data());
    else
      printf("RnrDriver stack %s.%s differs from GL after %s %s %s: %s stack %s GL %s\n",
             mod, d.fGroup, glass, lens.Data(), s_compare_when[when], d.fMember, d.fStackValue.Data(), d.fGL.Data());
  }
  mStatePrevDiffs.swap(c.fDiffs);
}

void GLValidation::CheckStacks(A_Rnr* rnr, bool after)
{
  // The mods of backend.uses check after their own calls.
  if ( ! fRD.mStateTracker.find_state_stack(rnr->fImg->GetCI())) CompareStacks(rnr, after ? CW_AfterDraw : CW_AtDraw);
  CheckLamps(rnr, after);
  CheckClipPlanes(rnr, after);
}

void GLValidation::print_stack_checks()
{
  printf("RnrDriver state checks in %u renders: %llu at draws, %llu after calls; differences: mod.group, "
         "at a draw, after a call or at the bottom, glass, member, count.\n", fRD.mRnrCount,
         (unsigned long long) mStateDrawChecks, (unsigned long long) mStateCallChecks);
  for (auto &[k, n] : mStateDiffs)
    printf("RnrDriver state-diff %s %llu\n", k.Data(), (unsigned long long) n);
  printf("RnrDriver state calls: mod, call, via, depth of its stack, other classes in a scope, count.\n");
  for (auto &[k, n] : mStateCalls)
    printf("RnrDriver state-call %s %llu\n", k.Data(), (unsigned long long) n);
}

void GLValidation::print_counts()
{
  using enum GLRenderQueue::Count_e;
  const ULong64_t *c = fRD.mGLRenderQueue.mCounts, *f = fRD.mFallbacks;
  if (c[RC_Renders] == 0 && std::all_of(f, f + GLRnrDriver::FR_N, [](ULong64_t n) { return n == 0; }))
    return;
  const Double_t r = std::max<ULong64_t>(c[RC_Renders], 1);
  printf("GLRnrDriver renderable draws in %llu renders: drawn %llu; per render: drawn %.1f, binds of program %.2f, "
         "mesh %.2f, stroke points %.2f, render state %.2f, texture %.2f, flushes %.2f, instanced draws %.2f, "
         "multi-instance %.2f, draw calls %.1f; uploads per render: render %.2f, per-draw %.1f, uniform ring writes "
         "%.1f, scope %.2f, lights %.2f, meshes %.2f, texture %.2f, texels %.2f; waits for the uniform ring %llu\n",
         (unsigned long long) c[RC_Renders], (unsigned long long) c[RC_Drawn], c[RC_Drawn] / r,
         c[RC_ProgramBinds] / r, c[RC_MeshBinds] / r, c[RC_PointBinds] / r, c[RC_RenderStateBinds] / r,
         c[RC_TexBinds] / r, c[RC_Flushes] / r, c[RC_InstancedDraws] / r, c[RC_MultiInstanceDraws] / r,
         c[RC_DrawCalls] / r, c[RC_RenderUploads] / r, c[RC_PerDrawUploads] / r, c[RC_UniformRingWrites] / r,
         c[RC_ScopeUploads] / r, c[RC_LightsUploads] / r, c[RC_MeshUploads] / r, c[RC_TexUploads] / r,
         c[RC_TexelUploads] / r,
         (unsigned long long) c[RC_UniformRingWaits]);
  printf("GLRnrDriver renderables fell back:");
  for (int i = 0; i < GLRnrDriver::FR_N; ++i)
    printf(" %s %llu", GLRnrDriver::FallbackName(i), (unsigned long long) f[i]);
  printf("\n");
}

void GLValidation::CheckPipelineState(const Renderable& rable, Int_t key)
{
  // Compares GL's state at the draw with the pipeline state, once for each in a batch.
  if (key < 0 ||
      std::find(mPipelineStatesChecked.begin(), mPipelineStatesChecked.end(), key) != mPipelineStatesChecked.end())
    return;
  mPipelineStatesChecked.push_back(key);
  const GLShaderNS::PipelineState &k = fRD.mGLRenderQueue.mPipelineStates[key];
  auto on  = [](GLenum cap) { return glIsEnabled(cap) == GL_TRUE; };
  auto get = [](GLenum e)   { GLint v = 0; glGetIntegerv(e, &v); return v; };
  TString d;
  if (on(GL_BLEND) != k.fBlend)
    d += " blending";
  else if (k.fBlend && (get(GL_BLEND_SRC_RGB) != (GLint) k.fBlendSrc || get(GL_BLEND_DST_RGB) != (GLint) k.fBlendDst ||
                        get(GL_BLEND_EQUATION_RGB) != (GLint) k.fBlendEq))
    d += " blend function";
  if (on(GL_DEPTH_TEST) != k.fDepthTest)
    d += " depth test";
  else if (k.fDepthTest && get(GL_DEPTH_FUNC) != (GLint) k.fDepthFunc)
    d += " depth function";
  GLboolean mask = GL_FALSE;
  glGetBooleanv(GL_DEPTH_WRITEMASK, &mask);
  if ((mask == GL_TRUE) != k.fDepthWrite) d += " depth writes";
  if (on(GL_CULL_FACE) != k.fCull)
    d += " culling";
  else if (k.fCull && get(GL_CULL_FACE_MODE) != (GLint) k.fCullMode)
    d += " culled face";
  if (get(GL_FRONT_FACE) != (GLint) k.fFrontFace) d += " front face";
  GLint modes[2] = { 0, 0 };
  glGetIntegerv(GL_POLYGON_MODE, modes);
  if (modes[0] != (GLint) k.fFrontMode || modes[1] != (GLint) k.fBackMode) d += " polygon modes";
  if (on(GL_LINE_STIPPLE) != (k.fStippleFactor > 0))
    d += " line stipple";
  else if (k.fStippleFactor > 0 && (get(GL_LINE_STIPPLE_REPEAT) != k.fStippleFactor ||
                                    get(GL_LINE_STIPPLE_PATTERN) != (GLint) k.fStipplePattern))
    d += " stipple pattern";
  if (on(GL_DEPTH_CLAMP) != k.fDepthClamp) d += " depth clamp";
  if (on(GL_POLYGON_OFFSET_FILL) != (k.fPolygonOffset != 0))
  {
    d += " polygon offset";
  }
  else if (k.fPolygonOffset != 0)
  {
    GLfloat f = 0, u = 0;
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &f);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &u);
    if (f != k.fPolygonOffset || u != k.fPolygonOffset) d += " polygon offset values";
  }
  // GL has the planes of the render state on, and no others except in the transparent pass, which turns every one on.
  if (const RnrRenderState *st = fRD.RenderStateOf(rable.fRenderState))
  {
    for (int i = 0; i < 6; ++i)
    {
      const bool want = i < (int) st->fClipPlanes.size() && st->fClipPlanes[i] != std::array<Double_t, 4> {};
      const bool gl   = on(GL_CLIP_DISTANCE0 + i);
      if (want ? ! gl : gl && ! fRD.mGLRenderQueue.bInTransparentPass)
      {
        d += " clip planes";
        break;
      }
    }
  }
  if (d.IsNull()) return;
  const TString msg = TString::Format("GLRnrDriver::check_pipeline_state the pipeline state of %s differs from GL "
                                      "in:%s.",
                                      glass_name(rable.fRnr), d.Data());
  if (mWarned.insert(msg).second) printf("%s At %s.\n", msg.Data(), lens_id(rable.fRnr).Data());
}

void GLValidation::check_texels(const RnrTexture& t, GLuint name, TimeStamp_t stamp)
{
  // The texels as the table has them against GL's components; a texture made again has a new stamp.
  if ( ! mTexelsChecked.insert({ name, stamp }).second) return;
  GLint r = 0, a = 0, l = 0, i = 0, g = 0, swz[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_RED_SIZE,       &r);
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_GREEN_SIZE,     &g);
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_ALPHA_SIZE,     &a);
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_LUMINANCE_SIZE, &l);
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_INTENSITY_SIZE, &i);
  glGetTextureParameteriv(name, GL_TEXTURE_SWIZZLE_RGBA, swz);
  // Red texels swizzled to (0, 0, 0, R) are texels of alpha, as an atlas of glyphs makes them.
  const bool red_alpha = r && ! g && ! a && swz[0] == GL_ZERO && swz[1] == GL_ZERO && swz[2] == GL_ZERO &&
                         swz[3] == GL_RED;
  const Int_t gl = red_alpha ? RnrTexture::T_Alpha : i ? RnrTexture::T_Intensity :
                   l ? (a ? RnrTexture::T_LuminanceAlpha : RnrTexture::T_Luminance) :
                   r ? (a ? RnrTexture::T_RGBA : RnrTexture::T_RGB) : RnrTexture::T_Alpha;
  if (gl != t.fTexels)
    printf("GLRnrDriver::check_texels the kind of texels of texture %u differs from GL: %d, GL %d (sizes r %d a %d "
           "l %d i %d).\n", name, t.fTexels, gl, r, a, l, i);
}

void GLValidation::CheckUnit0(const char* where)
{
  const RnrTexture *unit0 = fRD.mStateTracker.mUnit0;
  GLint active = 0, name = 0, env = 0, gen = 0;
  glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
  const bool on = glIsEnabled(GL_TEXTURE_2D);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &name);
  glGetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &env);
  GLfloat  col[4];
  GLdouble m[16];
  glGetTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, col);
  glGetDoublev(GL_TEXTURE_MATRIX, m);
  for (GLenum g : { GL_TEXTURE_GEN_S, GL_TEXTURE_GEN_T, GL_TEXTURE_GEN_R, GL_TEXTURE_GEN_Q }) gen |= glIsEnabled(g);
  bool identity = true;
  for (int k = 0; k < 16; ++k) identity = identity && m[k] == (k % 5 == 0 ? 1 : 0);
  TString what;
  if (active != GL_TEXTURE0) what += TString::Format(" active unit %d;", active - GL_TEXTURE0);
  if ( ! fRD.mStateTracker.bUnit0Known)
  {
    if ( ! on) what += " GL_TEXTURE_2D off but taken as unknown;";
  }
  else if ( ! unit0)
  {
    if (on) what += " GL_TEXTURE_2D on;";
  }
  else
  {
    static const GLint envs[4] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE };
    if ( ! on)                             what += " GL_TEXTURE_2D off;";
    if ((GLuint) name != unit0->fName)     what += TString::Format(" texture %d, not %u;", name, unit0->fName);
    if (env != envs[unit0->fEnv])          what += TString::Format(" env 0x%x;", env);
    for (int k = 0; k < 4 && unit0->fEnv == RnrTexture::E_Blend; ++k)
      if (col[k] != std::min(std::max(unit0->fEnvColor[k], 0.0f), 1.0f)) { what += " env colour;"; break; }
    if ( ! identity) what += " a texture matrix;";
    if (gen)         what += " texture generation;";
  }
  if (what.IsNull()) return;
  const TString msg = TString::Format("GLRnrDriver::check_unit0 unit 0 differs from GL at %s:%s", where, what.Data());
  if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
}

void GLValidation::CheckUnits(const char* where, bool batch_open)
{
  GLint active = 0;
  glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
  for (int k = 0; k < Renderable::TR_N; ++k)
  {
    // Validation only: the new path selects no unit.
    glActiveTexture(GL_TEXTURE0 + TextureUnit + k);
    GLint name = 0, sampler = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &name);
    glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
    const bool on = glIsEnabled(GL_TEXTURE_1D) || glIsEnabled(GL_TEXTURE_2D) || glIsEnabled(GL_TEXTURE_3D) ||
                    glIsEnabled(GL_TEXTURE_CUBE_MAP);
    const GLuint expect = batch_open ? fRD.mGLRenderQueue.mUnitName[k] : 0;
    if ((GLuint) name == expect && sampler == 0 && ! on) continue;
    const TString msg = TString::Format("GLRnrDriver::check_units unit %u differs from GL at %s: texture %d, not %u; "
                                        "sampler %d; a target %s.", TextureUnit + k, where, name, expect, sampler,
                                        on ? "on" : "off");
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  glActiveTexture(active);
}

void GLValidation::CheckFlushed(A_Rnr* rnr, std::span<const GLuint> programs)
{
  // What draws the old way must not find the renderable program or vertex array bound, nor a texture on the units
  // of the roles.
  CheckUnits(glass_name(rnr), false);
  GLint prog = 0, vao = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  bool batch_open = vao != 0 && (GLuint) vao == fRD.mGLRenderQueue.mVAO;
  for (GLuint p : programs) batch_open = batch_open || (prog != 0 && (GLuint) prog == p);
  if ( ! batch_open) return;
  const TString msg = TString::Format("GLRnrDriver::check_flushed renderable program or vertex array bound at "
                                      "the draw of %s.", glass_name(rnr));
  if (mWarned.insert(msg).second)
    printf("%s Program %d, vertex array %d, at %s.\n", msg.Data(), prog, vao, lens_id(rnr).Data());
}

void GLValidation::CheckPostOp(A_Rnr* rnr, bool after)
{
  // A safe renderer's PostDraw that draws must flush first: what it emits while the bindings are bound is counted.
  // The census and the state-change statistics use the same query target.
  if ( ! after)
  {
    bPostQueryOpen = fRD.bBatchOpen && ! fRD.bCensus && ! fRD.bMeasureDraws && fRD.mGL45 > 0;
    mPostRnr       = rnr;
    PostSegment(true);
    return;
  }
  PostSegment(false);
  bPostQueryOpen = false;
}

void GLValidation::PostSegment(bool open)
{
  // The query of a post op counts what the old way draws while renderables wait for the flush, which would draw
  // them after it. It is paused while the driver itself draws.
  if ( ! bPostQueryOpen) return;
  if (open)
  {
    if (bPostSegOpen || ! fRD.bBatchOpen) return;
    if ( ! mPostQuery) glGenQueries(1, &mPostQuery);
    glBeginQuery(GL_PRIMITIVES_GENERATED, mPostQuery);
    bPostSegOpen = true;
    return;
  }
  if ( ! bPostSegOpen) return;
  bPostSegOpen = false;
  glEndQuery(GL_PRIMITIVES_GENERATED);
  GLuint n = 0;
  glGetQueryObjectuiv(mPostQuery, GL_QUERY_RESULT, &n);
  if (n == 0) return;
  const TString msg = TString::Format("GLRnrDriver::check_post_op the post op of %s drew while renderables waited "
                                      "for the flush.", glass_name(mPostRnr));
  if (mWarned.insert(msg).second)
    printf("%s It drew %u primitives at %s.\n", msg.Data(), n, lens_id(mPostRnr).Data());
}

void GLValidation::CheckEntryFrame(A_Rnr* rnr)
{
  // The cull test assumes the GL modelview is the view times the PM stack, and GL's projection the camera's.
  if ( ! fRD.modelview_is_pm_stack())
    printf("GLRnrDriver::check_entry_frame GL modelview differs from the PM stack at %s.\n",
           rnr->fImg->fLens->Identify().Data());
  if ( ! fRD.projection_is_camera())
    printf("GLRnrDriver::check_entry_frame the camera's projection differs from GL at %s.\n",
           rnr->fImg->fLens->Identify().Data());
}

void GLValidation::CheckCulled(const TString& what, const Float_t* ce)
{
  // All box corners, in GL's clip coordinates, must be outside one plane.
  HTransD mv, proj;
  glGetDoublev(GL_MODELVIEW_MATRIX,  mv.Array());
  glGetDoublev(GL_PROJECTION_MATRIX, proj.Array());
  HTransD m = proj * mv;
  int outside[6] = { 0, 0, 0, 0, 0, 0 };
  for (int k = 0; k < 8; ++k)
  {
    Double_t p[3], q[4];
    for (int i = 0; i < 3; ++i)
      p[i] = ce[i] + ((k >> i) & 1 ? ce[3+i] : -ce[3+i]);
    for (int i = 0; i < 4; ++i)
      q[i] = m.CM(i,0)*p[0] + m.CM(i,1)*p[1] + m.CM(i,2)*p[2] + m.CM(i,3);
    for (int i = 0; i < 3; ++i)
    {
      if (q[i] < -q[3]) ++outside[2*i];
      if (q[i] >  q[3]) ++outside[2*i + 1];
    }
  }
  for (int i = 0; i < 6; ++i)
    if (outside[i] == 8) return;
  printf("GLRnrDriver::CheckCulled cull of %s not confirmed.\n", what.Data());
}

void GLValidation::CheckLamps(A_Rnr* rnr, bool after)
{
  const char *when = s_compare_when[after ? CW_AfterDraw : CW_AtDraw];
  auto report = [&](Int_t l, const char* member, const Float_t* table, const Float_t* gl, int n)
  {
    if (++mStateDiffs[TString::Format("lamp.GL_LIGHT%d %s %s %s", l, when, glass_name(rnr), member)] > 1) return;
    TString t, g;
    for (int i = 0; i < n; ++i)
    {
      t += TString::Format(i ? " %g" : "%g", table[i]);
      g += TString::Format(i ? " %g" : "%g", gl[i]);
    }
    printf("RnrDriver lamp table differs from GL %s %s %s: GL_LIGHT%d %s table %s GL %s\n", after ? "after" : "at",
           glass_name(rnr), lens_id(rnr).Data(), l, member, t.Data(), g.Data());
  };
  // Each value within 1e-4 of its size; a position also within GL's float rounding of the view times the global one.
  auto check = [&](Int_t l, const char* member, const Float_t* table, const Float_t* gl, int n, const Double_t* terms)
  {
    for (int i = 0; i < n; ++i)
    {
      const Double_t tol = 1e-4 * std::max(1.0, (Double_t) std::abs(table[i])) + (terms ? 1e-6 * terms[i] : 0);
      if (std::abs(table[i] - gl[i]) > tol) { report(l, member, table, gl, n); return; }
    }
  };

  const HTransD &v = fRD.mCamera.fView;
  for (Int_t l = 0; l < fRD.mMaxLamps; ++l)
  {
    const GLenum  L  = GL_LIGHT0 + l;
    const Float_t on = (fRD.mLampsOn >> l) & 1, gl_on = glIsEnabled(L);
    if (on != gl_on) report(l, "on", &on, &gl_on, 1);
    if ( ! on || ! gl_on) continue;

    const RnrLamp &t = fRD.mLampTable[l];
    RnrLamp        g {};
    glGetLightfv(L, GL_POSITION, g.fPosEye);
    glGetLightfv(L, GL_AMBIENT,  g.fAmbient);
    glGetLightfv(L, GL_DIFFUSE,  g.fDiffuse);
    glGetLightfv(L, GL_SPECULAR, g.fSpecular);
    glGetLightfv(L, GL_SPOT_DIRECTION, g.fSpotDirEye);
    glGetLightfv(L, GL_SPOT_CUTOFF,    &g.fSpotCutOff);
    glGetLightfv(L, GL_SPOT_EXPONENT,  &g.fSpotExp);
    glGetLightfv(L, GL_CONSTANT_ATTENUATION,  &g.fAtten[0]);
    glGetLightfv(L, GL_LINEAR_ATTENUATION,    &g.fAtten[1]);
    glGetLightfv(L, GL_QUADRATIC_ATTENUATION, &g.fAtten[2]);

    Double_t terms[4];
    for (int i = 0; i < 4; ++i)
    {
      terms[i] = 0;
      for (int k = 0; k < 4; ++k) terms[i] += std::abs(v.CM(i,k) * t.fPos[k]);
    }
    check(l, "position", t.fPosEye, g.fPosEye, 4, terms);
    check(l, "ambient",  t.fAmbient,  g.fAmbient,  4, 0);
    check(l, "diffuse",  t.fDiffuse,  g.fDiffuse,  4, 0);
    check(l, "specular", t.fSpecular, g.fSpecular, 4, 0);
    check(l, "spot cut-off", &t.fSpotCutOff, &g.fSpotCutOff, 1, 0);
    check(l, "attenuation",  t.fAtten, g.fAtten, 3, 0);
    // GL keeps a direction and an exponent for a lamp that is not a spot, and uses neither.
    if (t.fSpotCutOff != 180)
    {
      check(l, "spot direction", t.fSpotDirEye, g.fSpotDirEye, 3, 0);
      check(l, "spot exponent",  &t.fSpotExp,   &g.fSpotExp,   1, 0);
    }
  }
}

void GLValidation::CheckClipPlanes(A_Rnr* rnr, bool after)
{
  const char *when = s_compare_when[after ? CW_AfterDraw : CW_AtDraw];
  auto report = [&](Int_t i, const char* member, const Double_t* table, const Double_t* gl, int n)
  {
    if (++mStateDiffs[TString::Format("clip.GL_CLIP_PLANE%d %s %s %s", i, when, glass_name(rnr), member)] > 1) return;
    TString t, g;
    for (int k = 0; k < n; ++k)
    {
      t += TString::Format(k ? " %g" : "%g", table[k]);
      g += TString::Format(k ? " %g" : "%g", gl[k]);
    }
    printf("RnrDriver clip table differs from GL %s %s %s: GL_CLIP_PLANE%d %s table %s GL %s\n",
           after ? "after" : "at", glass_name(rnr), lens_id(rnr).Data(), i, member, t.Data(), g.Data());
  };

  const GLRnrDriver::ClipTable &c = fRD.mClipTable;
  HTransD inv(fRD.mCamera.fView);
  inv.Invert();
  for (Int_t i = 0; i < fRD.mMaxClipPlanes; ++i)
  {
    const Double_t on = (c.fOn >> i) & 1, gl_on = glIsEnabled(GL_CLIP_PLANE0 + i);
    if (on != gl_on) report(i, "on", &on, &gl_on, 1);
    if ( ! on || ! gl_on) continue;
    GLdouble eq[4];
    glGetClipPlane(GL_CLIP_PLANE0 + i, eq);
    // Each term within 1e-4 of its size and GL's float rounding of the global plane times the inverse view.
    for (int k = 0; k < 4; ++k)
    {
      Double_t terms = 0;
      for (int j = 0; j < 4; ++j) terms += std::abs(c.fGlobal[i][j] * inv.CM(j,k));
      if (std::abs(eq[k] - c.fEye[i][k]) > 1e-4 * std::max(1.0, std::abs(c.fEye[i][k])) + 1e-6 * terms)
      {
        report(i, "equation", c.fEye[i], eq, 4);
        break;
      }
    }
  }
}

void GLValidation::CheckPerDrawView(const Renderable& rable, const HTransD& model)
{
  // Compares the view with the origin times the model with the model-view computed as one product.
  GLRnrDriver::RenderCamera &c = fRD.mRenderCameras[fRD.top_camera()];
  const HTransD a = c.fOriginView * model, b = c.fCamera.fView * rable.fGlobal;
  Double_t d = 0, m = 0;
  for (int i = 0; i < 16; ++i)
  {
    d = std::max(d, std::abs(a[i] - b[i]));
    m = std::max(m, std::abs(b[i]));
  }
  if (d > 1e-9 * std::max(m, 1.0))
  {
    const TString msg = TString::Format("GLRnrDriver::check_part the per-draw block and view of %s differ from the "
                                        "model-view by %g.", glass_name(rable.fRnr), d);
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
}

void GLValidation::CheckOwnTexture(const RnrTexture& t)
{
  CheckUnit0("SubmitRenderable");
  if (t.fName) check_texels(t, t.fName, t.fStamp);
}

void GLValidation::CheckCpuTexture(const RnrTexture& t, GLuint name)
{
  check_texels(t, name, t.Version());
}

void GLValidation::CheckListed(const Renderable& rable)
{
  if ( ! fRD.modelview_is_pm_stack())
  {
    const TString msg = TString::Format("GLRnrDriver::SubmitRenderable model-view differs from GL at %s.",
                                        rable.fRnr->fImg->fLens->Identify().Data());
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  if ( ! fRD.projection_is_camera())
  {
    const TString msg = TString::Format("GLRnrDriver::SubmitRenderable projection differs from GL at %s.",
                                        rable.fRnr->fImg->fLens->Identify().Data());
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  if (rable.fStippleFactor == 0 && glIsEnabled(GL_LINE_STIPPLE))
  {
    const TString msg = TString::Format("GLRnrDriver::SubmitRenderable line stipple differs from GL at %s.",
                                        rable.fRnr->fImg->fLens->Identify().Data());
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
}

ULong64_t GLValidation::ItemHash(const REveRenderData& mesh, const UInt_t* ranges, Int_t n_ranges)
{
  ULong64_t      h = mesh_hash(mesh);
  const UChar_t *p = reinterpret_cast<const UChar_t*>(ranges);
  for (size_t i = 0; p && i < 2 * sizeof(UInt_t) * n_ranges; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

void GLValidation::CheckItem(const Renderable& rable, const UInt_t* ranges, ULong64_t hash)
{
  if (ItemHash(*rable.fMesh, ranges, rable.fNRanges) != hash)
  {
    const TString msg = TString::Format("GLRnrDriver::draw_item the mesh '%s' or the ranges of %s changed before "
                                        "they were drawn%s.", rable.fMesh->GetRnrFunc().c_str(), glass_name(rable.fRnr),
                                        fRD.mGLRenderQueue.bInTransparentPass ? " in the transparent pass" : "");
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  // Only an op that is not BatchSafe changes the state, and it flushes before it does. The transparent pass sets GL
  // from the pipeline states, not from the state stacks.
  if ( ! fRD.mGLRenderQueue.bInTransparentPass &&
       rable.fRenderState != fRD.mStateTracker.CurrentRenderState(rable.fExtraTrackedColorBits))
  {
    const TString msg = TString::Format("GLRnrDriver::draw_batch the render state of %s when it was submitted differs "
                                        "from GL's state at its draw.", glass_name(rable.fRnr));
    if (mWarned.insert(msg).second) printf("%s At %s.\n", msg.Data(), lens_id(rable.fRnr).Data());
  }
}

void GLValidation::CheckInstancedDraw(Int_t rs, Int_t now)
{
  // A render state with a renderable's extra tracked colours has a number of its own, so GL's state is numbered with
  // them.
  if (const UChar_t t = fRD.mGLRenderQueue.mRenderStates[rs].fExtraTrackedColorBits; t && now >= 0)
    now = fRD.mStateTracker.CurrentRenderState(t);
  if (fRD.mGLRenderQueue.bInTransparentPass || (rs == now && ! fRD.bInPicking && ! fRD.bInDLRebuild)) return;
  const TString msg = TString::Format("GLRnrDriver::flush_instanced the render state of an instanced draw "
                                      "differs from GL's state at its draw: render state %d, now %d, picking %d, "
                                      "in a list %d.", rs, now,
                                      fRD.bInPicking, fRD.bInDLRebuild);
  if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
}

void GLValidation::CheckUniformRing()
{
  GLint bound = 0;
  glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, InstanceBinding, &bound);
  if ((GLuint) bound != fRD.mGLRenderQueue.mUniformRing && mWarned.insert("uniform ring").second)
    printf("GLRnrDriver::draw_instanced the uniform ring differs from GL's storage binding: uniform ring %u, "
           "bound %d.\n",
           fRD.mGLRenderQueue.mUniformRing, bound);
}

#endif
