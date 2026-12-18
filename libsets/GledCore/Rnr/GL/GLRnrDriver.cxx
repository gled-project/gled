// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

//______________________________________________________________________
// GLRnrDriver
//

#include "GLRnrDriver.h"
#include "GLDrawCensus.h"
#include "GLResourceCache.h"
#include "GLShaderNS.h"
#include "GLStateStats.h"
#include "GLValidation.h"
#include "ZGlBlending_GL_Rnr.h"
#include <RnrBase/Fl_Event_Enums.h>
#include <RnrBase/PovWriter.h>
#include <RnrBase/RnrRules.h>
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlColorFader.h>
#include <Glasses/ZGlLightModel.h>
#include <Glasses/ZGlMaterial.h>

#include <TMath.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <numeric>
#include <vector>

using namespace gled;
using namespace GLShaderNS;

namespace
{
  // For UseRenderables and the other functions that a macro calls from its own thread.
  std::mutex&             gl_drivers_mutex() { static std::mutex m; return m; }
  std::set<GLRnrDriver*>& gl_drivers()        { static std::set<GLRnrDriver*> s; return s; }

  // Taken by the first GL driver that begins a render that is not a pick.
  std::atomic<RnrRenderableReceiver*> s_next_receiver { 0 };

#ifdef GLED_RNR_INSTRUMENTS
  const char* const s_fallback_names[] = { "picking", "display-list", "no-shader", "no-stack", "frozen-colour",
                                               "texture-in-scope", "texture-without-uv", "decal-undefined",
                                               "singular", "no-steps", "polygon-mode", "texture",
                                               "program", "fog" };
#endif
}


GLRnrDriver::GLRnrDriver(Eye* e, const TString& r) : RnrDriver(e, r), mStateTracker(*this), mGLRenderQueue(*this)
{
  bInPicking = false;
  bDoPickOps = false;
  mPickCount = 0;
  mPickSize  = 1024;
  mPickVector.resize(mPickSize);

  mBelowMouse = mPushed = mFocus = 0;
  bFixedMouseRay = false;

  const char* stats = getenv("GLED_RNR_STATS");
  mStatsEvery = stats ? atoi(stats) : 0;
  mStatsN = 0;
  mStatsSum = mStatsMax = mStatsCulled = mStatsCulledParts = mStatsTransparent = mStatsPassMs = 0;

#ifdef GLED_RNR_INSTRUMENTS
  mValidation    = bValidation ? new GLValidation(*this) : 0;
  mQueryPoolUsed = 0;
  mCensus        = new GLDrawCensus(*this);
  const char* state_stats = getenv("GLED_RNR_STATE_STATS");
  mStateStats = state_stats && atoi(state_stats) > 0 ? new GLStateStats(*this, atoi(state_stats)) : 0;
#endif

  bBaseState         = bBasePushed = false; mBaseAttribDepth = 0;

  mMaxLamps = 8;
  mLamps = new A_Rnr* [mMaxLamps]();
  mLampTable.resize(mMaxLamps);
  mBaseLampTable.resize(mMaxLamps);
  mLampsOn = mBaseLampsOn = 0;

  mMaxClipPlanes = 6;
  mClipPlanes = new A_Rnr* [mMaxClipPlanes];

  bRenderablesOn    = RnrEnvFlag("GLED_RNR_RENDERABLES", false);
  bSceneRender      = true;
  mInstancedDrawn   = 0;
  mRenderablesAsked = -1;
  mGL45             = -1;
  std::fill(mFallbacks, mFallbacks + FR_N, 0);
  std::fill(mStatsCounts, mStatsCounts + GLRenderQueue::RC_N, 0);
  mRenderablesDrawn = 0;
  {
    std::lock_guard<std::mutex> lock(gl_drivers_mutex());
    gl_drivers().insert(this);
  }

  bMarkupNodes = false;
  bSkyPass     = false;

  bRedraw = false;

  mFaderStack = 0;

  // ----------------------------------------------------------------

  mQuadricStd = 0;
  mQuadricStdNoNormals = 0;
}

GLRnrDriver::~GLRnrDriver()
{
  // ~RnrDriver prints the mod reads, but its virtual call does not reach the GL driver's counts.
  RNR_INSTRUMENT(if (mValidation) mValidation->PrintCounts());
  {
    std::lock_guard<std::mutex> lock(gl_drivers_mutex());
    gl_drivers().erase(this);
  }
  RNR_INSTRUMENT(delete mStateStats);
  RNR_INSTRUMENT(delete mCensus);
  RNR_INSTRUMENT(delete mValidation);

  delete [] mLamps;
  delete [] mClipPlanes;

  if (mQuadricStd != 0)
  {
    gluDeleteQuadric(mQuadricStd);
    gluDeleteQuadric(mQuadricStdNoNormals);
  }
}

/**************************************************************************/
// Rendering
/**************************************************************************/

void GLRnrDriver::SetCamera(const RnrCamera& c)
{
  mCamera = c;
  const RnrFrustum &f = c.fFrustum;
  glMatrixMode(GL_PROJECTION);
  glLoadMatrixd(mProjBase.Array());
  if (f.bOrtho) glOrtho  (f.fLeft, f.fRight, f.fBottom, f.fTop, f.fNear, f.fFar);
  else          glFrustum(f.fLeft, f.fRight, f.fBottom, f.fTop, f.fNear, f.fFar);
  glMatrixMode(GL_MODELVIEW);
  glLoadMatrixd(c.fView.Array());
}

void GLRnrDriver::PushCamera(const RnrCamera& c)
{
  // A batch is drawn with one camera.
  FlushBatch();
  mCameraStack.push_back(mRenderCameras.size());
  add_render_camera(c);
  cull_by_top_camera();
}

void GLRnrDriver::PopCamera()
{
  FlushBatch();
  if (mCameraStack.empty()) return;
  mCameraStack.pop_back();
  cull_by_top_camera();
}

void GLRnrDriver::add_render_camera(const RnrCamera& c)
{
  RenderCamera &r = mRenderCameras.emplace_back();
  r.fCamera     = c;
  r.fProj       = mProjBase * c.fFrustum.ProjectionMatrix();
  r.fOriginView = c.fView;
  for (int i = 0; i < 3; ++i)
    r.fOriginView.CM(i,3) = c.fView.CM(i,0) * mCameraOrigin[0] + c.fView.CM(i,1) * mCameraOrigin[1] +
                            c.fView.CM(i,2) * mCameraOrigin[2] + c.fView.CM(i,3);
}

void GLRnrDriver::cull_by_top_camera()
{
  RenderCamera &r = mRenderCameras[top_camera()];
  SetFrustum(r.fProj * r.fCamera.fView);
}

void GLRnrDriver::BeginRender()
{
  if (mQuadricStd == 0)
  {
    mQuadricStd = gluNewQuadric();
    gluQuadricDrawStyle(mQuadricStd, GLU_FILL);
    gluQuadricNormals(mQuadricStd, GLU_SMOOTH);
    
    mQuadricStdNoNormals = gluNewQuadric();
    gluQuadricDrawStyle(mQuadricStdNoNormals, GLU_FILL);
    gluQuadricNormals(mQuadricStdNoNormals, GLU_NONE);
  }
  
  RnrDriver::BeginRender();

  if (mStatsEvery > 0) mStatsStart.SetNow();

  {
    // The eye at the origin of eye coordinates, or along +z for orthographic.
    ZTrans inv(mCamera.fView);
    inv.Invert();
    bool   ortho = mCamera.fFrustum.bOrtho;
    Double_t e[4];
    for (int i = 0; i < 3; ++i)
      e[i] = ortho ? inv.CM(i,2) : inv.CM(i,3);
    e[3] = ortho ? 0 : 1;
    SetEyePos(e);
    for (int i = 0; i < 3; ++i) mCameraOrigin[i] = bHeadSet ? mHeadPos[i] : ortho ? 0 : e[i];
    mRenderCameras.clear();
    mCameraStack.clear();
    add_render_camera(mCamera);
    cull_by_top_camera();
  }

  if(mFaderStack == 0) {
    // Make default rnrmod.
    mFaderStack = &mRMStacks.insert(std::make_pair(ZGlColorFader::FID(), RMStack())).first->second;
    ZGlass* lens = GledNS::ConstructLens(ZGlColorFader::FID());
    A_Rnr*  rnr  = lens->VGlassInfo()->SpawnRnr(mRnrName, lens);
    mFaderStack->m_def_autogen = new RnrMod(lens, rnr);
  }

  bRedraw = false;

  for(int i=0; i<mMaxLamps; ++i) {
    mLamps[i] = 0;
  }
  for(int i=0; i<mMaxClipPlanes; ++i) {
    mClipPlanes[i] = 0;
  }
  mStateTracker.LightsChanged();
  bInDLRebuild = false;

  const Int_t asked = mRenderablesAsked.exchange(-1);
  if (asked >= 0) bRenderablesOn = asked;
  bBatchOpen = false;
  mGLRenderQueue.BeginRender();
  RNR_INSTRUMENT(if (mValidation) mValidation->BeginRender());
  mStateTracker.BeginRender();
  if (s_next_receiver.load(std::memory_order_relaxed) && ! bInPicking && bSceneRender)
    mGLRenderQueue.BeginReceiver(s_next_receiver.exchange(0));
  bFabricate = bRenderablesOn || mReceiver;

  bBasePushed = bBaseState && bDeferTransparent && ! bInPicking;
  if (bBasePushed)
  {
    glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &mBaseAttribDepth);
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    mBaseLampTable = mLampTable;
    mBaseLampsOn   = mLampsOn;
    mBaseClipTable = mClipTable;
  }

  mStateTracker.BeginStacks();

  RNR_INSTRUMENT(bMeasureDraws = mStateStats && mStateStats->BeginRender());
  RNR_INSTRUMENT(mCensus->BeginRender());
}


void GLRnrDriver::EndRender()
{
  FlushBatch();
  if ( ! mCameraStack.empty())
  {
    static bool s_warned = false;
    if ( ! s_warned)
      printf("GLRnrDriver::EndRender %zu cameras were pushed and not popped.\n", mCameraStack.size());
    s_warned = true;
    mCameraStack.clear();
  }
  mGLRenderQueue.EndRender();
  if (mReceiver)
  {
    mReceiver->EndRender();
    mReceiver = 0;
    bFabricate   = bRenderablesOn;
  }
  const ULong64_t *counts = mGLRenderQueue.Counts();
  mRenderablesDrawn.store(counts[GLRenderQueue::RC_Drawn], std::memory_order_relaxed);
  mInstancedDrawn.store(counts[GLRenderQueue::RC_InstancedDraws], std::memory_order_relaxed);
  RNR_INSTRUMENT(if (mStateTracker.bValidateStacks) mValidation->StacksEnd());
  pop_to_base();
  if (mTransparentCount > 0) bBaseState = true;
  for(int l=0; l<mMaxLamps; ++l) {
    if(mLamps[l] != 0) {
      // std::cout <<"RnrDriver cleaning-up a dirty lamp ...\n";
      mLamps[l]->CleanUp(this);
    }
  }
  for(int l=0; l<mMaxClipPlanes; ++l) {
    if(mClipPlanes[l] != 0) {
      std::cout <<"RnrDriver cleaning-up a dirty clip-plane ...\n";
      mClipPlanes[l]->CleanUp(this);
    }
  }

  RnrDriver::EndRender();
  mStateTracker.EndRender();

  RNR_INSTRUMENT(if (mValidation) mValidation->EndRender());

  RNR_INSTRUMENT(mCensus->EndRender());

  if (mStatsEvery > 0)
  {
    glFinish();
    Double_t ms = 1000 * mStatsStart.TimeUntilNow().ToDouble();
    mStatsSum += ms;
    mStatsMax  = TMath::Max(mStatsMax, ms);
    mStatsCulled      += mCullCount;
    mStatsCulledParts += mCullPartCount;
    mStatsTransparent += mTransparentCount;
    if (++mStatsN == mStatsEvery)
    {
      printf("GLRnrDriver stats: %d renders, mean %.2f ms, max %.2f ms, mean culled %.1f lenses, %.1f parts, mean "
             "transparent %.1f, transparent pass %.2f ms\n",
             mStatsN, mStatsSum / mStatsN, mStatsMax, mStatsCulled / mStatsN, mStatsCulledParts / mStatsN,
             mStatsTransparent / mStatsN, mStatsPassMs / mStatsN);
      using enum GLRenderQueue::Count_e;
      const ULong64_t *c = counts, *s = mStatsCounts;
      if (c[RC_Drawn] > s[RC_Drawn])
      {
        auto per = [&](int k) { return (Double_t) (c[k] - s[k]) / mStatsN; };
        printf("GLRnrDriver stats: renderables per render: drawn %.1f, binds of program %.2f, mesh %.2f, render state "
               "%.2f, flushes %.2f, mesh uploads %.2f, instanced draws %.2f, multi-instance %.2f, draw calls %.1f, "
               "uploads of per-draw blocks %.1f, uniform ring writes %.1f, waits %.2f\n",
               per(RC_Drawn), per(RC_ProgramBinds), per(RC_MeshBinds),
               per(RC_RenderStateBinds), per(RC_Flushes), per(RC_MeshUploads), per(RC_InstancedDraws),
               per(RC_MultiInstanceDraws), per(RC_DrawCalls), per(RC_PerDrawUploads), per(RC_UniformRingWrites),
               per(RC_UniformRingWaits));
      }
      std::copy(c, c + RC_N, mStatsCounts);
      mStatsN = 0;
      mStatsSum = mStatsMax = mStatsCulled = mStatsCulledParts = mStatsTransparent = mStatsPassMs = 0;
    }
  }

  RNR_INSTRUMENT(if (bMeasureDraws) mStateStats->EndRender());
}

void GLRnrDriver::FlushTransparent()
{
  // In-order parts first, in tree order; then the rest back to front by the eye-space depth of their op's sort point.
  // The timer is made first, so that it also counts the flush at the start.
  struct PassTimer
  {
    GLRnrDriver *fRD;
    GTime        fStart;
    ~PassTimer() { if (fRD->mStatsEvery > 0) fRD->mStatsPassMs += 1000 * fStart.TimeUntilNow().ToDouble(); }
  } _timer { this, GTime::Now() };

  FlushBatch();
  bDeferTransparent = false;
  RNR_INSTRUMENT(if (bMeasureDraws) mStateStats->CloseQueries());
  pop_to_base();
  if (mTransparentCount == 0) return;

  mGLRenderQueue.DrawTransparent();
}

void GLRnrDriver::pop_to_base()
{
  // Back to the state pushed in BeginRender, keeping the lamps the scene turned on: they are specified again from the
  // table, in eye coordinates. The free slots return to their state at the push, in GL and in the table, and so do all
  // the clip planes.
  if ( ! bBasePushed) return;
  bBasePushed = false;

  GLint d;
  glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &d);
  // A scene that threw may have unwound below the push; UnwindStates has then set GL to the bottoms.
  // The pop returns GL to the state at BeginRender, so the bottoms go back to fBase too.
  const bool popped = d > mBaseAttribDepth;
  for ( ; d > mBaseAttribDepth; --d) glPopAttrib();
  if (popped && mStateTracker.bStacksActive) mStateTracker.reset_stacks_to_base();

  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();
  for (int l = 0; l < mMaxLamps; ++l)
  {
    if ( ! mLamps[l])
    {
      const UInt_t bit = 1u << l;
      mLampTable[l] = mBaseLampTable[l];
      mLampsOn      = (mLampsOn & ~bit) | (mBaseLampsOn & bit);
      continue;
    }
    const GLenum   L = GL_LIGHT0 + l;
    const RnrLamp &x = mLampTable[l];
    glLightfv(L, GL_POSITION, x.fPosEye);
    glLightfv(L, GL_DIFFUSE,  x.fDiffuse);
    glLightfv(L, GL_AMBIENT,  x.fAmbient);
    glLightfv(L, GL_SPECULAR, x.fSpecular);
    glLightfv(L, GL_SPOT_DIRECTION, x.fSpotDirEye);
    glLightf(L, GL_SPOT_CUTOFF,    x.fSpotCutOff);
    glLightf(L, GL_SPOT_EXPONENT,  x.fSpotExp);
    glLightf(L, GL_CONSTANT_ATTENUATION,  x.fAtten[0]);
    glLightf(L, GL_LINEAR_ATTENUATION,    x.fAtten[1]);
    glLightf(L, GL_QUADRATIC_ATTENUATION, x.fAtten[2]);
    glEnable(L);
  }
  glPopMatrix();
  mClipTable = mBaseClipTable;
  // The pop also restored the lights; the render state takes them again.
  mStateTracker.LightsChanged();
}

void GLRnrDriver::UnwindStates()
{
  FlushBatch();
  // The rest of the render, as an overlay, draws with the render's camera.
  if ( ! mCameraStack.empty())
  {
    mCameraStack.clear();
    cull_by_top_camera();
  }
  // The pops of the images' GL_TEXTURE_BIT can give the units of the roles a texture back; unit 0 is read when a
  // batch begins.
  mGLRenderQueue.UnbindUnits();
  mStateTracker.Unwind();
}

/**************************************************************************/
// A mod class whose renderer draws items in their place
/**************************************************************************/

namespace
{
  struct ItemDrawerReg
  {
    FID_t          fFid;
    GLItemDrawer* (*fCast)(A_Rnr*);
  };
  // Set at the load of a renderer library while a driver may render.
  std::atomic<const ItemDrawerReg*> s_item_drawer { 0 };
}

void GLRnrDriver::RegisterItemDrawer(FID_t fid, GLItemDrawer* (*cast)(A_Rnr*))
{
  s_item_drawer.store(new ItemDrawerReg { fid, cast }, std::memory_order_release);
}

bool GLRnrDriver::DrawByShader(A_Rnr* item)
{
  const ItemDrawerReg *r = s_item_drawer.load(std::memory_order_acquire);
  if ( ! r || bInPicking || bInDLRebuild) return false;
  return r->fCast(GetRnrMod(r->fFid)->fRnr)->DrawItem(this, item);
}

/**************************************************************************/
// Renderable draws: through GLShaderNS's programs, binding only what differs from the draw before
/**************************************************************************/

bool GLRnrDriver::count_fallback(Int_t reason)
{
  ++mFallbacks[reason];
  RNR_INSTRUMENT(if (bCensus) mCensus->CountFallback(reason));
  return false;
}

bool GLRnrDriver::SubmitRenderable(Renderable& rable)
{
  Renderable *p = &rable;
  return SubmitRenderables(&p, 1);
}

bool GLRnrDriver::SubmitRenderables(Renderable* const* parts, Int_t n)
{
  if (n <= 0) return false;
  GLRenderQueue &q = mGLRenderQueue;
  if ( ! bRenderablesOn) return q.FallBack(parts, n, -1);
  if (bInPicking)        return q.FallBack(parts, n, FR_Picking);
  if (bInDLRebuild)      return q.FallBack(parts, n, FR_DisplayList);
  if (mGL45 < 0) mGL45 = HasGL45("GLRnrDriver renderable draws");
  if ( ! mGL45) return q.FallBack(parts, n, FR_NoShader);
  const Int_t rs = mStateTracker.CurrentRenderState();
  if (rs < 0) return q.FallBack(parts, n, FR_NoStack);
  GLRenderQueue::RenderState &L = q.GetRenderState(rs);
  if (L.fFallback >= 0) return q.FallBack(parts, n, L.fFallback);

  // The transparent pass draws without depth writes, unless a blending in scope set them.
  const UChar_t pass      = mOpPass;
  const bool    depth_off = pass != TP_None && ! (mStateTracker.BlendGroups() & ZGlBlending_GL_Rnr::G_DepthMask);
  // Every part is checked before any is drawn: a draw is drawn whole, or by Draw.
  std::vector<GLDrawPart> &P = mDrawParts;
  P.resize(n);
  for (Int_t i = 0; i < n; ++i)
  {
    const int reason = q.CheckPart(*parts[i], L, P[i], depth_off);
    if (reason >= 0) return q.FallBack(parts, n, reason);
  }
  // What GL holds outside the render state can change only in an op that is not BatchSafe, which flushes.
  if ( ! bBatchOpen)
  {
    bool tex_2d = false;
    const int reason = GLFallbackReason(&tex_2d);
    static_assert(FR_PolygonMode + (int) F_N == FR_N, "fallback reasons");
    if (reason >= 0) return q.FallBack(parts, n, FR_PolygonMode + reason);
    begin_batch_unit0(tex_2d);
  }
  // GL 1 must apply the draw's own texture, or none: a texture in scope over a subtree stays the old way's.
  if ( ! mStateTracker.bUnit0Known) return q.FallBack(parts, n, FR_Texture);
  for (Int_t i = 0; i < n; ++i)
    if (mStateTracker.mUnit0 != P[i].fOwn) return q.FallBack(parts, n, FR_TexScope);
  RNR_INSTRUMENT(if (mValidation) mValidation->PostSegment(false));
  if ( ! bBatchOpen) q.BeginBatch();
  for (Int_t i = 0; i < n; ++i)
  {
    q.ListPart(*parts[i], rs, L.bOpaque, P[i], pass, depth_off);
    if (mReceiver) q.FeedReceiver(mRenderQueue.back().fRenderable);
  }
  // Flushes at once, so that the state-change statistics count each op's own draws.
  RNR_INSTRUMENT(if (bMeasureDraws) flush_batch());
  RNR_INSTRUMENT(if (mValidation) mValidation->PostSegment(true));
  return true;
}

void GLRnrDriver::PushTexture(const RnrTexture* tex)
{
  mStateTracker.PushTexture(tex, bBatchOpen, mGLRenderQueue.UnitNames());
}

void GLRnrDriver::PopTexture(const RnrTexture* tex)
{
  GLuint units[Renderable::TR_N];
  if ( ! mStateTracker.PopTexture(tex, units)) return;
  mGLRenderQueue.RestoreUnits(units);
  // The pop gave GL_TEXTURE_2D back as it was at the push; in a batch it is read once.
  if (bBatchOpen && ! mStateTracker.bUnit0Known) begin_batch_unit0(glIsEnabled(GL_TEXTURE_2D));
}

void GLRnrDriver::begin_batch_unit0(bool tex_2d)
{
  mStateTracker.SetUnit0(tex_2d);
  RNR_INSTRUMENT(if (mValidation) mValidation->CheckUnit0("begin batch"));
}

void GLRnrDriver::FreeGLResources()
{
  FlushBatch();
  mGLRenderQueue.FreeGLResources();
}

void GLRnrDriver::flush_batch() { mGLRenderQueue.Flush(); }

bool    GLRnrDriver::BlendingOn()       { return mStateTracker.BlendingOn(); }
UChar_t GLRnrDriver::transparent_pass() { return mStateTracker.TransparentPass(); }
bool    GLRnrDriver::BackFacesCulled()  { return mStateTracker.BackFacesCulled(); }
bool    GLRnrDriver::FacesAsLines()     { return mStateTracker.FacesAsLines(); }
bool    GLRnrDriver::ShadesFlat()       { return mStateTracker.ShadesFlat(); }
bool    GLRnrDriver::LightingOn()       { return mStateTracker.LightingOn(); }

void GLRnrDriver::ReceiveNextRender(RnrRenderableReceiver* r)
{
  s_next_receiver.store(r);
}

ULong64_t gled::SetRnrPov(const char* file)
{
  // One writer for the life of the process, which keeps its mesh hashes from frame to frame.
  static std::mutex  s_mutex;
  static PovWriter  *s_writer = 0;
  std::lock_guard<std::mutex> lock(s_mutex);
  if ( ! s_writer) s_writer = new PovWriter;
  if (file)
  {
    s_writer->SetFile(file);
    GLRnrDriver::ReceiveNextRender(s_writer);
  }
  return s_writer->FramesWritten();
}

void gled::UseInstancing(Bool_t on)
{
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  for (GLRnrDriver *d : gl_drivers()) d->UseInstancing(on);
}

ULong64_t gled::InstancedDrawn()
{
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  ULong64_t n = 0;
  for (GLRnrDriver *d : gl_drivers()) n += d->InstancedDrawn();
  return n;
}

#ifdef GLED_RNR_INSTRUMENTS
void GLRnrDriver::census_push(A_Rnr* rnr, CensusKind_e kind) { mCensus->Push(rnr, kind); }
void GLRnrDriver::census_pop()                               { mCensus->Pop(); }
void GLRnrDriver::census_outcome(CensusOutcome_e o)          { mCensus->Outcome(o); }

void      GLRnrDriver::SetCensusOn(bool on)                              { mCensus->SetOn(on); }
ULong64_t GLRnrDriver::CensusCount(const char* glass, const char* what) { return mCensus->Count(glass, what); }

void GLRnrDriver::measure_draw(A_Rnr* rnr, bool after) { mStateStats->MeasureDraw(rnr, after); }

GLuint GLRnrDriver::next_query()
{
  if (mQueryPoolUsed == mQueryPool.size())
  {
    const UInt_t n = mQueryPool.size();
    mQueryPool.resize(n + 256);
    glGenQueries(256, &mQueryPool[n]);
  }
  return mQueryPool[mQueryPoolUsed++];
}

const char* GLRnrDriver::FallbackName(Int_t reason)
{
  static_assert(sizeof(s_fallback_names) == FR_N * sizeof(const char*), "fallback names");
  return s_fallback_names[reason];
}

void GLRnrDriver::check_stacks(A_Rnr* rnr, bool after)
{
  if (mStateTracker.bValidateStacks) mValidation->CheckStacks(rnr, after);
}
void GLRnrDriver::check_entry_frame(A_Rnr* rnr)        { mValidation->CheckEntryFrame(rnr); }
void GLRnrDriver::check_post_op(A_Rnr* rnr, bool after) { mValidation->CheckPostOp(rnr, after); }
void GLRnrDriver::CheckCulled(const TString& what, const Float_t* ctr_ext) { mValidation->CheckCulled(what, ctr_ext); }

void GLRnrDriver::check_flushed(A_Rnr* rnr)
{
  // What draws the old way must not find a renderable program bound.
  if (GLResourceCache *rc = mGLRenderQueue.ResourceCache()) mValidation->CheckFlushed(rnr, rc->Programs());
}

void GLRnrDriver::print_rnrmod_reads()
{
  RnrDriver::print_rnrmod_reads();
  mValidation->PrintCounts();
}
#endif

void gled::SetRnrCensus(Bool_t on)
{
#ifdef GLED_RNR_INSTRUMENTS
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  for (GLRnrDriver *d : gl_drivers()) d->SetCensusOn(on);
#endif
}

ULong64_t gled::RnrCensus(const char* glass, const char* what)
{
  ULong64_t n = 0;
#ifdef GLED_RNR_INSTRUMENTS
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  for (GLRnrDriver *d : gl_drivers()) n += d->CensusCount(glass, what);
#endif
  return n;
}

void gled::UseRenderables(Bool_t on)
{
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  for (GLRnrDriver *d : gl_drivers()) d->UseRenderables(on);
}

ULong64_t gled::RenderablesDrawn()
{
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  ULong64_t n = 0;
  for (GLRnrDriver *d : gl_drivers()) n += d->RenderablesDrawn();
  return n;
}

/**************************************************************************/

namespace
{
  // Equal within the precision of GL's floats.
  bool near_matrix(const ZTrans& gl, const ZTrans& exp)
  {
    Double_t d = 0, s = 0;
    for (int i = 0; i < 16; ++i)
    {
      d = TMath::Max(d, TMath::Abs(gl[i] - exp[i]));
      s = TMath::Max(s, TMath::Abs(exp[i]));
    }
    return d <= 1e-4 * TMath::Max(s, 1.0);
  }
}

bool GLRnrDriver::modelview_is_pm_stack()
{
  const ZTrans &view = mRenderCameras[top_camera()].fCamera.fView, &m = ToGCS();
  ZTrans mv;
  glGetDoublev(GL_MODELVIEW_MATRIX, mv.Array());
  // GL multiplies the view and the position stack in floats: far from the origin an entry of the product loses the
  // precision of its largest terms.
  ZTrans exp, terms;
  Double_t s = 0;
  for (int i = 0; i < 4; ++i)
  {
    for (int j = 0; j < 4; ++j)
    {
      exp.CM(i,j) = terms.CM(i,j) = 0;
      for (int k = 0; k < 4; ++k)
      {
        exp.CM(i,j)   += view.CM(i,k) * m.CM(k,j);
        terms.CM(i,j) += TMath::Abs(view.CM(i,k) * m.CM(k,j));
      }
      s = TMath::Max(s, TMath::Abs(exp.CM(i,j)));
    }
  }
  for (int i = 0; i < 16; ++i)
    if (TMath::Abs(mv[i] - exp[i]) > 1e-4 * TMath::Max(s, 1.0) + 1e-6 * terms[i]) return false;
  return true;
}

bool GLRnrDriver::projection_is_camera()
{
  ZTrans proj;
  glGetDoublev(GL_PROJECTION_MATRIX, proj.Array());
  return near_matrix(proj, mRenderCameras[top_camera()].fProj);
}

/**************************************************************************/
// Name stack / Picking
/**************************************************************************/

void GLRnrDriver::BeginPick()
{
  bInPicking = true;
  bDoPickOps = true;
  mPickCount = 0;
  mStackCopy.clear();
}

void GLRnrDriver::EndPick()
{
  bInPicking = false;
}

/**************************************************************************/

void GLRnrDriver::ClearNameStack()
{
  if(!bInPicking) return;
  int m = mStackCopy.size();
  while(m-- > 0)
    glPopName();
}

void GLRnrDriver::RestoreNameStack()
{
  if(!bInPicking) return;
  std::list<UInt_t>::iterator i = mStackCopy.begin();
  while(i != mStackCopy.end())
    glPushName(*(i++));
}

/**************************************************************************/

void GLRnrDriver::push_name(A_Rnr* rnr, void* ud)
{
  ++mPickCount;
  if(mPickCount >= mPickSize) {
    mPickSize *= 2;
    mPickVector.resize(mPickSize);
  }
  A_Rnr::NSE_t& nse(mPickVector[mPickCount]);
  nse.fRnr      = rnr;
  nse.fUserData = ud;
  glPushName(mPickCount);
  mStackCopy.push_back(mPickCount);
}

void GLRnrDriver::pop_name()
{
  mStackCopy.pop_back();
  glPopName();
}

/**************************************************************************/
// Mouse event handling
/**************************************************************************/

void GLRnrDriver::PreEventHandling(A_Rnr::Fl_Event& e)
{
  // Store some details into data members so that further event
  // handling cat pick them from here.

  if (e.fIsMouse)
  {
    if (e.fEvent == FL_DRAG)
    {
      mMDragDX = e.fX - mMouseX;
      mMDragDY = e.fY - mMouseY;
    }
    else
    {
      mMDragDX = 0;
      mMDragDY = 0;
    }

    mMouseX = e.fX;
    mMouseY = e.fY;

    if (e.fEvent == FL_PUSH && e.fButton < 4)
    {
      mMPushX[e.fButton] = mMouseX;
      mMPushY[e.fButton] = mMouseY;
    }

    if (bFixedMouseRay) return;

    float yext = TMath::Tan(0.5*TMath::DegToRad()*mZFov)*mNearClip;
    float xext = yext*mWidth/mHeight;
    float xcam = xext*(2.0f*mMouseX/mWidth  - 1.0f);
    float ycam = yext*(2.0f*mMouseY/mHeight - 1.0f);

    mMouseRayPos.Zero();
    mCamFixTrans->MultiplyIP(mMouseRayPos);

    mMouseRayDir.Set(mNearClip, -xcam, -ycam);
    mMouseRayDir.Normalize();
    mCamFixTrans->RotateIP(mMouseRayDir);
  }
}

/**************************************************************************/
// Lamps & Clipping planes
/**************************************************************************/

Int_t GLRnrDriver::GetLamp(A_Rnr* rnr, const RnrLamp& lamp)
{
  for (Int_t i = 0; i < mMaxLamps; ++i)
  {
    if (mLamps[i]) continue;
    mLamps[i] = rnr;
    // GL holds the lamp in the eye's frame of the camera on top; outside a render, of the camera set last.
    const ZTrans &v = mCameraStack.empty() ? mCamera.fView : mRenderCameras[mCameraStack.back()].fCamera.fView;
    RnrLamp      &x = mLampTable[i];
    x = lamp;
    for (int k = 0; k < 4; ++k)
      x.fPosEye[k] = v.CM(k,0) * lamp.fPos[0] + v.CM(k,1) * lamp.fPos[1] + v.CM(k,2) * lamp.fPos[2] +
                     v.CM(k,3) * lamp.fPos[3];
    for (int k = 0; k < 3; ++k)
      x.fSpotDirEye[k] = v.CM(k,0) * lamp.fSpotDir[0] + v.CM(k,1) * lamp.fSpotDir[1] + v.CM(k,2) * lamp.fSpotDir[2];
    mLampsOn |= 1u << i;
    mStateTracker.LightsChanged();
    return i;
  }
  return -1;
}

void GLRnrDriver::ReturnLamp(Int_t lamp)
{
  mLamps[lamp] = 0;
  mLampsOn    &= ~(1u << lamp);
  mStateTracker.LightsChanged();
}

/**************************************************************************/

Int_t GLRnrDriver::GetClipPlane(A_Rnr* rnr, const Double_t plane[4])
{
  for (Int_t i = 0; i < mMaxClipPlanes; ++i)
  {
    if (mClipPlanes[i]) continue;
    mClipPlanes[i] = rnr;
    // GL holds the plane in the eye's frame of the camera on top: the global plane times the inverse of its view.
    ZTrans inv(mCameraStack.empty() ? mCamera.fView : mRenderCameras[mCameraStack.back()].fCamera.fView);
    inv.Invert();
    for (int k = 0; k < 4; ++k)
    {
      mClipTable.fGlobal[i][k] = plane[k];
      mClipTable.fEye[i][k]    = plane[0] * inv.CM(0,k) + plane[1] * inv.CM(1,k) + plane[2] * inv.CM(2,k) +
                                 plane[3] * inv.CM(3,k);
    }
    mClipTable.fOn |= 1u << i;
    mStateTracker.LightsChanged();
    return i;
  }
  return -1;
}

void GLRnrDriver::ReturnClipPlane(Int_t clip)
{
  mClipPlanes[clip] = 0;
  mClipTable.fOn   &= ~(1u << clip);
  mStateTracker.LightsChanged();
}

/**************************************************************************/
// Color, PointSize and LineWidth scaling
/**************************************************************************/

#ifdef GLED_RNR_INSTRUMENTS
void GLRnrDriver::check_fader_read()
{
  check_rnrmod_read(ZGlColorFader::FID(), *mFaderStack);
}
#endif

Float_t GLRnrDriver::Color(Float_t r, Float_t g, Float_t b, Float_t a)
{
  const ZColor& C = ColorFader().RefColorFac();
  Float_t alpha = a*C.a();
  glColor4f(r*C.r(), g*C.g(), b*C.b(), alpha);
  return alpha;
}

Float_t GLRnrDriver::PointSize(Float_t size)
{
  if(size == 0)
    return -1;
  Float_t s = size*ColorFader().GetPointSizeFac();
  // GL refuses a size of 0 or less, which a fader's factor can give.
  if (s <= 0)
    return -1;
  glPointSize(s);
  return s;
}

Float_t GLRnrDriver::LineWidth(Float_t width)
{
  if(width == 0)
    return -1;
  Float_t w = width*ColorFader().GetLineWidthFac();
  if (w <= 0)
    return -1;
  glLineWidth(w);
  return w;
}

