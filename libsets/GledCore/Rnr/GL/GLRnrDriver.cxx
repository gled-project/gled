// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

//______________________________________________________________________
// GLRnrDriver
//
// The GL backend of the render driver. It sets the cameras and targets of a render, hands renderables to its render
// queue, keeps the GL state in scope, picks, and handles events. Helper classes in this directory do much of it.

#include "GLRnrDriver.h"
#include "GLDrawCensus.h"
#include "GLFrameTarget.h"
#include "GLQueuePick.h"
#include "GLResourceCache.h"
#include "GLShaderNS.h"
#include "GLStateStats.h"
#include "GLValidation.h"
#include "RnrRecordScribe.h"
#include "ZGlBlending_GL_Rnr.h"
#include <RnrBase/Fl_Event_Enums.h>
#include <Eye/Eye.h>
#include <RnrBase/PovWriter.h>
#include <RnrBase/RnrRules.h>
#include <RnrBase/RnrProfile.h>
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

  // RequestPick's request and the result of the last one done.
  struct PickRequest
  {
    std::mutex fMutex;
    bool       bPending = false, bList = false;
    Int_t      fX = 0, fY = 0, fN = 0;
    ULong64_t  fDone = 0;
    TString    fResult;
  };
  PickRequest& pick_request() { static PickRequest r; return r; }

  // RequestQueuePicks's request and the result of the last one done.
  struct QueuePicks
  {
    std::mutex            fMutex;
    bool                  bPending = false;
    std::vector<Double_t> fRays;
    ID_t                  fRidden = 0;
    ULong64_t             fDone = 0;
    TString               fResult;
  };
  QueuePicks& queue_picks() { static QueuePicks r; return r; }

  // RequestWindowRead's request and the result of the last one done.
  struct WindowRead
  {
    std::mutex fMutex;
    bool       bPending = false;
    TString    fFile, fResult;
    ULong64_t  fDone = 0;
  };
  WindowRead& window_read() { static WindowRead r; return r; }

#ifdef GLED_RNR_INSTRUMENTS
  const char* const s_fallback_names[] = { "display-list", "no-shader", "no-stack", "frozen-colour",
                                               "texture-in-scope", "texture-without-uv", "decal-undefined",
                                               "singular", "no-steps", "polygon-mode", "texture",
                                               "program" };
#endif
}


/**************************************************************************/
// Construction
/**************************************************************************/

GLRnrDriver::GLRnrDriver(Eye* e, const TString& r) : RnrDriver(e, r), mStateTracker(*this), mGLRenderQueue(*this)
{
  bInPicking = false;
  bDoPickOps = false;
  mPickCount = 0;
  bHitPoint  = false;
  mPickSize  = 1024;
  mPickVector.resize(mPickSize);
  mPickMode       = PM_Top;
  bNamesRecorded  = false;
  bQueuePickable  = false;
  bQueueFromPick  = false;

  mFocus = 0;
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

  bRenderablesOn    = RnrEnvFlag("GLED_RNR_RENDERABLES", true);
  bSceneRender      = true;
  bCountedRender    = true;
  mScribe           = 0;
  mQueuePick        = new GLQueuePick(*this);
  mInstancedDrawn   = 0;
  mRenderablesAsked = -1;
  mGL45             = -1;
  mPixelCamera      = -1;
  bCullPlanes       = false;
  std::fill(mFallbacks, mFallbacks + FR_N, 0);
  std::fill(mStatsCounts, mStatsCounts + GLRenderQueue::RC_N, 0);
  mRenderablesDrawn = 0;
  mFullWindowProgram = 0;
  bFullWindowTried   = false;
  mRenderTarget      = -1;
  {
    std::lock_guard<std::mutex> lock(gl_drivers_mutex());
    gl_drivers().insert(this);
  }

  bMarkupNodes = false;
  bSkyPass     = false;
  bFloatRange  = false;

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
  StopScribe(false);
  delete mQueuePick;

  delete [] mLamps;
  delete [] mClipPlanes;

  if (mQuadricStd != 0)
  {
    gluDeleteQuadric(mQuadricStd);
    gluDeleteQuadric(mQuadricStdNoNormals);
  }
}

/**************************************************************************/
// Cameras
/**************************************************************************/
// SetCamera sets GL's matrices for a render, and a mod that sets its own pushes a camera for the subtree below it.
// Renderables record their camera by its index, and culling follows the camera on top.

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

GLRnrDriver::RenderCamera GLRnrDriver::render_camera(const RnrCamera& c, const HTransD& proj_base) const
{
  RenderCamera r;
  r.fCamera     = c;
  r.fProjBase   = proj_base;
  r.fProj       = r.fProjBase * c.fFrustum.ProjectionMatrix();
  r.fOriginView = c.fView;
  for (int i = 0; i < 3; ++i)
    r.fOriginView.CM(i,3) = c.fView.CM(i,0) * mCameraOrigin[0] + c.fView.CM(i,1) * mCameraOrigin[1] +
                            c.fView.CM(i,2) * mCameraOrigin[2] + c.fView.CM(i,3);
  return r;
}

void GLRnrDriver::add_render_camera(const RnrCamera& c)
{
  mRenderCameras.push_back(render_camera(c, mProjBase));
}

Int_t GLRnrDriver::pixel_camera()
{
  if (mPixelCamera < 0)
  {
    RnrCamera c;
    c.fView.UnitTrans();
    c.fFrustum   = RnrFrustum { 0, (Double_t) mWidth, 0, (Double_t) mHeight, 0, -1, true };
    mPixelCamera = mRenderCameras.size();
    add_render_camera(c);
    mRenderCameras.back().fOriginView = c.fView;
  }
  return mPixelCamera;
}

void GLRnrDriver::SetCullPlanes(const Double_t planes[6][4])
{
  std::memcpy(mCullPlanes, planes, sizeof(mCullPlanes));
  bCullPlanes = true;
}

void GLRnrDriver::cull_by_top_camera()
{
  if (top_camera() == 0 && bCullPlanes)
  {
    std::memcpy(mFrustum, mCullPlanes, sizeof(mFrustum));
    bFrustumOK = true;
    return;
  }
  RenderCamera &r = mRenderCameras[top_camera()];
  SetFrustum(r.fProj * r.fCamera.fView);
}

/**************************************************************************/
// Begin and end of a render
/**************************************************************************/
// BeginRender reads GL's state into the bottoms of the state stacks and starts the render queue. EndRender flushes
// the queue, cleans up the lamps and clip planes left taken, and publishes the counts.

void GLRnrDriver::BeginRender()
{
  if (mScribe) mScribe->Open();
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
  bQueueFromPick = bInPicking;

  if (mStatsEvery > 0 && bCountedRender) mStatsStart.SetNow();
  if ( ! bCountedRender)
    std::copy(mGLRenderQueue.Counts(), mGLRenderQueue.Counts() + GLRenderQueue::RC_N, mUncountedFrom);

  // Sets the render's eye, camera origin and cameras.
  {
    // The eye at the origin of eye coordinates, or along +z for orthographic.
    HTransD inv(mCamera.fView);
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
    mPixelCamera = -1;
    add_render_camera(mCamera);
    cull_by_top_camera();
  }

  if(mFaderStack == 0) {
    // Makes the fader's default mod at the first render.
    mFaderStack = &mRMStacks.insert(std::make_pair(ZGlColorFader::FID(), RMStack())).first->second;
    ZGlass* lens = GledNS::ConstructLens(ZGlColorFader::FID());
    A_Rnr*  rnr  = lens->VGlassInfo()->SpawnRnr(mRnrName, lens);
    mFaderStack->m_def_autogen = new RnrMod(lens, rnr);
  }

  bRedraw = false;

  // Every lamp and clip-plane slot starts free.
  for(int i=0; i<mMaxLamps; ++i) {
    mLamps[i] = 0;
  }
  for(int i=0; i<mMaxClipPlanes; ++i) {
    mClipPlanes[i] = 0;
  }
  mStateTracker.LightsChanged();
  bInDLRebuild = false;

  // Takes the renderables' switch that UseRenderables asked for, and starts the queue and the receiver.
  const Int_t asked = mRenderablesAsked.exchange(-1);
  if (asked >= 0) bRenderablesOn = asked;
  bBatchOpen = false;
  mGLRenderQueue.BeginRender();
  RNR_INSTRUMENT(if (mValidation) mValidation->BeginRender());
  mStateTracker.BeginRender();
  if (s_next_receiver.load(std::memory_order_relaxed) && ! bInPicking && bSceneRender)
    mGLRenderQueue.BeginReceiver(s_next_receiver.exchange(0));
  bFabricate = bRenderablesOn || mReceiver;

  // Pushes GL's state for the transparent pass to return to. It needs bDeferTransparent from RnrDriver::BeginRender.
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
  if (mScribe) mScribe->EndPhase(RnrRecord::P_Begin);
}


void GLRnrDriver::EndRender()
{
  if (mScribe) mScribe->EndPhase(RnrRecord::P_Overlay);
  GLED_PROF_ZONE("render end");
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
  if ( ! bCountedRender) mGLRenderQueue.SetCounts(mUncountedFrom);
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

  const bool counted = bCountedRender;
  bCountedRender = true;
  if (mStatsEvery > 0 && counted)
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
  if (bQueuePickable && ! bInPicking) mQueuePick->NoteRender();
  bCullPlanes = false;
  if (mScribe) mScribe->Close();
}

/**************************************************************************/
// Transparent pass
/**************************************************************************/
// FlushTransparent draws the parts listed for the pass after the scene. pop_to_base first returns GL to its state at
// BeginRender, keeping the lamps that the scene turned on. UnwindStates resets the driver after a render threw.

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
  if (mScribe) mScribe->EndPhase(RnrRecord::P_Scene);

  FlushBatch();
  bDeferTransparent = false;
  RNR_INSTRUMENT(if (bMeasureDraws) mStateStats->CloseQueries());
  pop_to_base();
  if (mTransparentCount > 0) mGLRenderQueue.DrawTransparent();
  if (mScribe) mScribe->EndPhase(RnrRecord::P_Transparent);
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
  // The pupil restored GL's matrices that the list-end restores would pop.
  mListEndRestores.clear();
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
// The render record
/**************************************************************************/
// While the record is on, the scribe takes down each render's phases and counts, and hands the pupil's frames to the
// sink that StartScribe was given.

void GLRnrDriver::StartScribe(std::function<void(RnrRecord::Frame&&)> sink)
{
  if ( ! mScribe) mScribe = new RnrRecord::Scribe(*this, std::move(sink));
}

void GLRnrDriver::StopScribe(bool gl)
{
  if ( ! mScribe) return;
  mScribe->Finish(gl);
  delete mScribe;
  mScribe = 0;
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
  // GL 1 must apply the draw's own texture, or none: a texture in scope over a subtree stays the old way's. A texture
  // the shaders alone sample is never GL 1's.
  if ( ! mStateTracker.bUnit0Known) return q.FallBack(parts, n, FR_Texture);
  for (Int_t i = 0; i < n; ++i)
  {
    const RnrTexture *gl1 = P[i].fOwn && ! P[i].fOwn->bShaderOnly ? P[i].fOwn : 0;
    if (mStateTracker.mUnit0 != gl1) return q.FallBack(parts, n, FR_TexScope);
  }
  RNR_INSTRUMENT(if (mValidation) mValidation->PostSegment(false));
  if ( ! bBatchOpen) q.BeginBatch();
  for (Int_t i = 0; i < n; ++i)
  {
    // A part that tracks colours of its own gets a render state of its own, which differs from L only in those colours.
    const UChar_t xb  = parts[i]->fExtraTrackedColorBits;
    const Int_t   rsi = xb ? mStateTracker.CurrentRenderState(xb) : rs;
    if (rsi != rs) q.GetRenderState(rsi, xb);
    q.ListPart(*parts[i], rsi, L.bOpaque, P[i], pass, depth_off);
    if (mReceiver && ! parts[i]->bPickOnly) q.FeedReceiver(mRenderQueue.back().fRenderable);
    if (bInPicking) record_pick_stack();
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

/**************************************************************************/
// Render targets and full-window passes
/**************************************************************************/
// A pupil's frame can draw into targets of its own: the frame's target, then targets composited over it as colour
// premultiplied by alpha. A full-window pass draws a target's texture into the bound framebuffer.

void GLRnrDriver::FreeGLResources()
{
  FlushBatch();
  mQueuePick->DropAll();
  mGLRenderQueue.FreeGLResources();
  if (mFullWindowProgram) glDeleteProgram(mFullWindowProgram);
  mFullWindowProgram = 0;
  bFullWindowTried   = false;
}

void GLRnrDriver::FullWindowPass(GLuint texture, Int_t w, Int_t h, bool over)
{
  if ( ! bFullWindowTried)
  {
    mFullWindowProgram = BuildFullWindowProgram();
    bFullWindowTried   = true;
  }
  if (mFullWindowProgram == 0) return;
  static GLint s_clip_distances = -1;
  if (s_clip_distances < 0) glGetIntegerv(GL_MAX_CLIP_DISTANCES, &s_clip_distances);

  GLint program, vao;
  glGetIntegerv(GL_CURRENT_PROGRAM, &program);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_POLYGON_BIT | GL_VIEWPORT_BIT | GL_TEXTURE_BIT |
               GL_TRANSFORM_BIT);
  // The alpha test applies to a program's fragments too, and the texels can have any alpha.
  for (GLenum c : { GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST, GL_BLEND, GL_CULL_FACE, GL_ALPHA_TEST, GL_DITHER,
                    GL_COLOR_LOGIC_OP, GL_POLYGON_STIPPLE, GL_POLYGON_SMOOTH, GL_FRAMEBUFFER_SRGB })
    glDisable(c);
  for (GLint i = 0; i < s_clip_distances; ++i) glDisable(GL_CLIP_DISTANCE0 + i);
  if (over)
  {
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBlendEquation(GL_FUNC_ADD);
  }
  glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glViewport(0, 0, w, h);
  // Makes an empty vertex array for this draw alone, as one kept between passes could belong to an older context.
  GLuint empty;
  glCreateVertexArrays(1, &empty);
  glBindVertexArray(empty);
  glUseProgram(mFullWindowProgram);
  glBindTextureUnit(FullWindowUnit, texture);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glBindVertexArray(vao);
  glDeleteVertexArrays(1, &empty);
  glUseProgram(program);
  glPopAttrib();
}

void GLRnrDriver::SetRenderTargets(std::vector<GLFrameTarget*> targets)
{
  mRenderTargets = std::move(targets);
  mRenderTarget  = -1;
  mTargetBound.assign(mRenderTargets.size(), false);
  bFloatRange    = false;
}

bool GLRnrDriver::BindRenderTarget(Int_t i)
{
  if (bInPicking || i < 0 || i >= (Int_t) mRenderTargets.size() || ! mRenderTargets[i]) return false;
  FlushBatch();
  GLFrameTarget &t = *mRenderTargets[i];
  t.Bind();
  glViewport(0, 0, t.GetW(), t.GetH());
  mRenderTarget = i;
  // Binding the frame's target starts a frame, in which a target over it is cleared when first bound.
  if (i == RT_World) mTargetBound.assign(mRenderTargets.size(), false);
  const bool clear = i > RT_World && ! mTargetBound[i];
  mTargetBound[i]  = true;
  // The render block carries the flag of lit colours, so the queue writes the block anew for the next batch.
  bFloatRange   = t.GetFormat() == GL_RGBA16F;
  mGLRenderQueue.NewTarget();
  // Sets GL's blend factors again as the mods set them, with the alpha factors of this target.
  GLint src, dst;
  glGetIntegerv(GL_BLEND_SRC_RGB, &src);
  glGetIntegerv(GL_BLEND_DST_RGB, &dst);
  BlendFunc(src, dst);
  if (clear)
  {
    GLfloat   col[4];
    GLboolean mask;
    glGetFloatv(GL_COLOR_CLEAR_VALUE, col);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &mask);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (scissor) glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glClearColor(col[0], col[1], col[2], col[3]);
    glDepthMask(mask);
    if (scissor) glEnable(GL_SCISSOR_TEST);
  }
  return true;
}

void GLRnrDriver::CompositeRenderTargets(Int_t w, Int_t h)
{
  for (Int_t i = 0; i < (Int_t) mRenderTargets.size(); ++i)
  {
    if (mRenderTargets[i] && (i == RT_World || mTargetBound[i]))
      FullWindowPass(mRenderTargets[i]->ResultColor(), w, h, i > RT_World);
  }
}

/**************************************************************************/
// Render-queue items in window pixels
/**************************************************************************/
// ItemWindowBox and ItemsWindowBox give the window boxes of the render queue's items. The pupil takes the overlay's
// box from them.

bool GLRnrDriver::ItemWindowBox(Int_t i, bool widths, Double_t box[4])
{
  const Renderable &r = mRenderQueue[i].fRenderable;
  Float_t ce[6];
  if (r.fKind == Renderable::K_Stroke || r.fPlace == Renderable::P_Sky || ! r.fMesh ||
      ! r.fMesh->CtrExtBox(r.fMeshStamp, ce))
    return false;
  // Turns the box into its least corner, then its greatest.
  const Float_t bounds[6] = { ce[0] - ce[3], ce[1] - ce[4], ce[2] - ce[5],
                              ce[0] + ce[3], ce[1] + ce[4], ce[2] + ce[5] };
  const RenderCamera &c = mRenderCameras[r.fCameraIndex];
  Double_t *b = box;
  b[0] = b[1] = 1e30;
  b[2] = b[3] = -1e30;
  // Widens the box to the window pixel that m takes the point (x, y, z) to, moved by (dx, dy). False behind the eye.
  auto take = [&](const HTransD& m, Double_t x, Double_t y, Double_t z, Double_t dx, Double_t dy) -> bool
  {
    Double_t c[4];
    for (int k = 0; k < 4; ++k) c[k] = m.CM(k,0) * x + m.CM(k,1) * y + m.CM(k,2) * z + m.CM(k,3);
    if (c[3] <= 0) return false;
    const Double_t wx = (c[0] / c[3] * 0.5 + 0.5) * mWidth + dx, wy = (c[1] / c[3] * 0.5 + 0.5) * mHeight + dy;
    b[0] = std::min(b[0], wx); b[2] = std::max(b[2], wx);
    b[1] = std::min(b[1], wy); b[3] = std::max(b[3], wy);
    return true;
  };
  if (r.fPlace == Renderable::P_Anchored)
  {
    // Places the item as the shader does: the anchor goes through the frustum without the projection base, and the mesh
    // follows in pixels, moved by fLocal's x and y.
    HTransD m = c.fCamera.fFrustum.ProjectionMatrix();
    m.MultRight(c.fCamera.fView);
    m.MultRight(r.fGlobal);
    for (int k = 0; k < 4; ++k)
      if ( ! take(m, 0, 0, 0, r.fLocal.CM(0,3) + bounds[(k & 1) ? 3 : 0], r.fLocal.CM(1,3) + bounds[(k & 2) ? 4 : 1]))
        return false;
  }
  else
  {
    HTransD m(c.fProj);
    m.MultRight(c.fCamera.fView);
    m.MultRight(r.fGlobal);
    for (int k = 0; k < 8; ++k)
      if ( ! take(m, bounds[(k & 1) ? 3 : 0], bounds[(k & 2) ? 4 : 1], bounds[(k & 4) ? 5 : 2], 0, 0))
        return false;
  }
  // Lines and points draw at least one pixel wide, and an anchored draw rounds its anchor to a pixel.
  const Double_t pad = widths ? 0.5 * std::max({ r.fLineWidth, r.fPointSize, 1.0f }) +
                                (r.fPlace == Renderable::P_Anchored) : 0;
  b[0] = std::max(b[0] - pad, 0.0); b[2] = std::min(b[2] + pad, (Double_t) mWidth);
  b[1] = std::max(b[1] - pad, 0.0); b[3] = std::min(b[3] + pad, (Double_t) mHeight);
  return true;
}

bool GLRnrDriver::ItemsWindowBox(Int_t first, Int_t box[4])
{
  Double_t u[4] = { 1e30, 1e30, -1e30, -1e30 }, b[4];
  for (Int_t i = std::max(first, 0); i < (Int_t) mRenderQueue.size(); ++i)
  {
    if ( ! ItemWindowBox(i, true, b)) return false;
    if (b[2] <= b[0] || b[3] <= b[1]) continue;
    u[0] = std::min(u[0], b[0]); u[2] = std::max(u[2], b[2]);
    u[1] = std::min(u[1], b[1]); u[3] = std::max(u[3], b[3]);
  }
  if (u[2] < u[0])
  {
    box[0] = box[1] = box[2] = box[3] = 0;
    return true;
  }
  box[0] = (Int_t) std::floor(u[0]); box[1] = (Int_t) std::floor(u[1]);
  box[2] = (Int_t) std::ceil(u[2]);  box[3] = (Int_t) std::ceil(u[3]);
  return true;
}

/**************************************************************************/
// Blending in a target over the frame's
/**************************************************************************/
// BlendFunc gives a target over the frame's the alpha factors that keep its coverage.

void GLRnrDriver::OverAlphaFactors(GLenum src, GLenum dst, GLenum& alpha_src, GLenum& alpha_dst)
{
  // Alpha holds the coverage, as the composite keeps one minus it of the frame. A blend that keeps a part of the
  // destination keeps that part of its transparency.
  switch (dst)
  {
    case GL_ONE_MINUS_SRC_ALPHA: alpha_src = GL_ONE;  alpha_dst = GL_ONE_MINUS_SRC_ALPHA; return;
    case GL_ONE:                 alpha_src = GL_ZERO; alpha_dst = GL_ONE;                 return;
    default:                     alpha_src = src;     alpha_dst = dst;                    return;
  }
}

void GLRnrDriver::BlendFunc(GLenum src, GLenum dst)
{
  if ( ! InTargetOver())
  {
    glBlendFunc(src, dst);
    return;
  }
  GLenum a_src, a_dst;
  OverAlphaFactors(src, dst, a_src, a_dst);
  glBlendFuncSeparate(src, dst, a_src, a_dst);
}

/**************************************************************************/
// The batch, and the traversal's questions
/**************************************************************************/

void GLRnrDriver::flush_batch() { mGLRenderQueue.Flush(); }

bool    GLRnrDriver::BlendingOn()       { return mStateTracker.BlendingOn(); }
UChar_t GLRnrDriver::transparent_pass() { return mStateTracker.TransparentPass(); }
bool    GLRnrDriver::BackFacesCulled()  { return mStateTracker.BackFacesCulled(); }
bool    GLRnrDriver::FacesAsLines()     { return mStateTracker.FacesAsLines(); }
bool    GLRnrDriver::ShadesFlat()       { return mStateTracker.ShadesFlat(); }
bool    GLRnrDriver::LightingOn()       { return mStateTracker.LightingOn(); }

/**************************************************************************/
// Test hooks for macros
/**************************************************************************/
// A test macro runs in its own thread and cannot see GLRnrDriver.h. It posts a request through a free function, and
// the first pupil that draws takes it and hands back the result. Switches and counts reach every GL driver.

void GLRnrDriver::ReceiveNextRender(RnrRenderableReceiver* r)
{
  s_next_receiver.store(r);
}

bool GLRnrDriver::TakePickRequest(Int_t& x, Int_t& y, Int_t& n, bool& list)
{
  PickRequest &r = pick_request();
  std::lock_guard<std::mutex> lock(r.fMutex);
  if ( ! r.bPending) return false;
  r.bPending = false;
  x = r.fX; y = r.fY; n = r.fN; list = r.bList;
  return true;
}

void GLRnrDriver::PutPickResult(const TString& result)
{
  PickRequest &r = pick_request();
  std::lock_guard<std::mutex> lock(r.fMutex);
  r.fResult = result;
  ++r.fDone;
}

bool GLRnrDriver::TakeQueuePicks(std::vector<Double_t>& rays, ID_t& ridden)
{
  QueuePicks &r = queue_picks();
  std::lock_guard<std::mutex> lock(r.fMutex);
  if ( ! r.bPending) return false;
  r.bPending = false;
  rays = r.fRays;
  ridden = r.fRidden;
  return true;
}

void GLRnrDriver::PutQueuePickResult(const TString& result)
{
  QueuePicks &r = queue_picks();
  std::lock_guard<std::mutex> lock(r.fMutex);
  r.fResult = result;
  ++r.fDone;
}

ULong64_t gled::RequestQueuePicks(Int_t n, const Double_t* rays, UInt_t ridden)
{
  QueuePicks &r = queue_picks();
  std::lock_guard<std::mutex> lock(r.fMutex);
  if (n >= 0)
  {
    r.bPending = true;
    r.fRays.assign(rays, rays + 6 * n);
    r.fRidden = ridden;
  }
  return r.fDone;
}

TString gled::QueuePickResult()
{
  QueuePicks &r = queue_picks();
  std::lock_guard<std::mutex> lock(r.fMutex);
  return r.fResult;
}

bool GLRnrDriver::TakeWindowRead(TString& file)
{
  WindowRead &r = window_read();
  std::lock_guard<std::mutex> lock(r.fMutex);
  if ( ! r.bPending) return false;
  r.bPending = false;
  file = r.fFile;
  return true;
}

bool GLRnrDriver::WindowReadAsked()
{
  WindowRead &r = window_read();
  std::lock_guard<std::mutex> lock(r.fMutex);
  return r.bPending;
}

void GLRnrDriver::PutWindowReadResult(const TString& result)
{
  WindowRead &r = window_read();
  std::lock_guard<std::mutex> lock(r.fMutex);
  r.fResult = result;
  ++r.fDone;
}

ULong64_t gled::RequestWindowRead(const char* file)
{
  WindowRead &r = window_read();
  std::lock_guard<std::mutex> lock(r.fMutex);
  if (file)
  {
    r.bPending = true;
    r.fFile    = file;
  }
  return r.fDone;
}

TString gled::WindowReadResult()
{
  WindowRead &r = window_read();
  std::lock_guard<std::mutex> lock(r.fMutex);
  return r.fResult;
}

ULong64_t gled::RequestPick(Int_t x, Int_t y, Int_t n, Bool_t list)
{
  PickRequest &r = pick_request();
  std::lock_guard<std::mutex> lock(r.fMutex);
  if (x >= 0)
  {
    r.bPending = true;
    r.fX = x; r.fY = y; r.fN = std::max(n, 1); r.bList = list;
  }
  return r.fDone;
}

TString gled::PickResult()
{
  PickRequest &r = pick_request();
  std::lock_guard<std::mutex> lock(r.fMutex);
  return r.fResult;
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

/**************************************************************************/
// Instruments
/**************************************************************************/
// The census, the state statistics and validation work in classes of their own. Most functions here pass RnrDriver's
// hooks on to them.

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

/**************************************************************************/
// Switches and counts for test macros
/**************************************************************************/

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
// Matrix checks for validation
/**************************************************************************/
// GLValidation compares GL's matrices with those of the camera on top and of the position-matrix stack.

namespace
{
  // Equal within the precision of GL's floats.
  bool near_matrix(const HTransD& gl, const HTransD& exp)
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
  const HTransD &view = mRenderCameras[top_camera()].fCamera.fView, &m = ToGCS();
  HTransD mv;
  glGetDoublev(GL_MODELVIEW_MATRIX, mv.Array());
  // GL multiplies the view and the position stack in floats: far from the origin an entry of the product loses the
  // precision of its largest terms.
  HTransD exp, terms;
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
  HTransD proj;
  glGetDoublev(GL_PROJECTION_MATRIX, proj.Array());
  return near_matrix(proj, mRenderCameras[top_camera()].fProj);
}

/**************************************************************************/
// Picking: the name stack
/**************************************************************************/
// A pick render runs in GL_SELECT mode with the names that renderers push, and lists its renderables with the name
// stack at each. PickById then draws the listed renderables in an ID pass and adds their hits after GL_SELECT's.
// GLQueuePick picks later from the queue of a render that is not a pick, made with SetQueuePickable. bInPicking holds
// from BeginPick to EndPick, and renderers push names only while ZRlNameStack leaves bDoPickOps on. The pupil's side
// is mapped at the top of the picking section of Pupil.cxx.

void GLRnrDriver::BeginPick()
{
  bInPicking = true;
  bDoPickOps = true;
  mPickCount = 0;
  mStackCopy.clear();
  mGLNames.clear();
  bNamesRecorded = false;
  mItemStacks.clear();
  mPickStacks.clear();
  mPickNames.clear();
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
  mGLNames.resize(mGLNames.size() > mStackCopy.size() ? mGLNames.size() - mStackCopy.size() : 0);
  bNamesRecorded = false;
}

void GLRnrDriver::RestoreNameStack()
{
  if(!bInPicking) return;
  std::list<UInt_t>::iterator i = mStackCopy.begin();
  while(i != mStackCopy.end())
    glPushName(*(i++));
  mGLNames.insert(mGLNames.end(), mStackCopy.begin(), mStackCopy.end());
  bNamesRecorded = false;
}

/**************************************************************************/

UInt_t GLRnrDriver::new_name(A_Rnr* rnr, void* ud)
{
  ++mPickCount;
  if(mPickCount >= mPickSize) {
    mPickSize *= 2;
    mPickVector.resize(mPickSize);
  }
  // An entry used again loses the SubIds of an earlier pick.
  mPickVector[mPickCount] = { rnr, ud };
  return mPickCount;
}

void GLRnrDriver::push_name(A_Rnr* rnr, void* ud)
{
  const UInt_t name = new_name(rnr, ud);
  glPushName(name);
  mStackCopy.push_back(name);
  mGLNames.push_back(name);
  bNamesRecorded = false;
}

void GLRnrDriver::pop_name()
{
  mStackCopy.pop_back();
  glPopName();
  if ( ! mGLNames.empty()) mGLNames.pop_back();
  bNamesRecorded = false;
}

void GLRnrDriver::record_pick_stack()
{
  // The items listed under one name stack share its record, as primitives share a hit in GL_SELECT.
  if ( ! bNamesRecorded)
  {
    mPickStacks.push_back({ (UInt_t) mPickNames.size(), (UInt_t) mGLNames.size() });
    mPickNames.insert(mPickNames.end(), mGLNames.begin(), mGLNames.end());
    bNamesRecorded = true;
  }
  mItemStacks.resize(mRenderQueue.size(), -1);
  mItemStacks.back() = mPickStacks.size() - 1;
}

UInt_t GLRnrDriver::SelectDepth(Float_t z)
{
  const Double_t d = std::round((Double_t) z * 4294967295.0);
  return d <= 0 ? 0 : d >= 4294967295.0 ? 0xffffffffu : (UInt_t) d;
}

/**************************************************************************/
// Picking by ID
/**************************************************************************/
// After a pick render's GL_SELECT pass, PickById draws the listed renderables into a small ID target. It appends a
// record for each name stack it hit, or in PM_Top for the nearest alone, after GL_SELECT's records, in their layout
// and depth scale. By the pointer rule it leaves one record or none.

namespace
{
  // Points to a name stack's names, outermost first. Two are equal when their names are.
  struct NameRun
  {
    const UInt_t *fNames;
    UInt_t        fCount;
    bool operator==(const NameRun& o) const
    { return fCount == o.fCount && std::equal(fNames, fNames + fCount, o.fNames); }
  };
}

bool GLRnrDriver::hit_point(UInt_t slot, Int_t x, Int_t y, Float_t z, Int_t w, Int_t h)
{
  const Renderable &r = mRenderQueue[slot].fRenderable;
  if (r.fPlace != Renderable::P_Lens && r.fPlace != Renderable::P_Pixels) return false;
  try
  {
    const RenderCamera &c = mRenderCameras[r.fCameraIndex];
    HTransD from_clip(c.fProj);
    from_clip.MultRight(c.fCamera.fView);
    from_clip.Invert();
    const Double_t ndc[4] = { 2.0 * (x + 0.5) / w - 1, 2.0 * (y + 0.5) / h - 1, 2.0 * z - 1, 1 };
    Double_t g[4];
    for (int i = 0; i < 4; ++i)
      g[i] = from_clip.CM(i,0) * ndc[0] + from_clip.CM(i,1) * ndc[1] + from_clip.CM(i,2) * ndc[2] + from_clip.CM(i,3);
    if (g[3] == 0) return false;
    // fGlobal is fLocal in the global frame, so fLocal times fGlobal's inverse goes from the global frame to the
    // lens's. A P_Pixels item's fGlobal is its fLocal, which leaves its point in window pixels.
    HTransD to_lens(r.fGlobal);
    to_lens.Invert();
    to_lens.MultLeft(r.fLocal);
    mHitPoint = to_lens.Multiply(HVectorD(g[0] / g[3], g[1] / g[3], g[2] / g[3]));
    bHitPoint = true;
  }
  catch (Exc_t&)
  {
    return false;
  }
  return true;
}

Int_t GLRnrDriver::PickById(UInt_t* buf, UInt_t size, Int_t n, Int_t w, Int_t h, bool pointer)
{
  // Finds the end of GL_SELECT's records, runs the ID pass, and makes one hit per name stack from the items it found.
  // By the pick mode it then appends those hits after GL_SELECT's records; with pointer, buf keeps one record or none.
  bHitPoint = false;
  if (n < 0) return n;
  // The end of GL_SELECT's records and their least depth.
  UInt_t end = 0, select_min = 0xffffffff;
  for (Int_t i = 0; i < n; ++i)
  {
    select_min = std::min(select_min, buf[end + 1]);
    end += 3 + buf[end];
  }
  std::vector<GLRenderQueue::PickFound> &found = mPickFound;
  found.clear();
  const bool by_id = bQueueFromPick && ! mItemStacks.empty() && w > 0 && h > 0 &&
                     mGLRenderQueue.PickItems(w, h, mPickMode == PM_List, found);
  if ( ! by_id && ! pointer) return n;

  // A hit per name stack, as in GL_SELECT: the least and the greatest depth of its items, and its nearest item.
  struct Hit { UInt_t fZMin = 0xffffffff, fZMax = 0; Int_t fNearest = -1; };
  std::vector<Hit> hits(mPickStacks.size());
  Int_t top = -1;
  for (const GLRenderQueue::PickFound &f : found)
  {
    const Int_t s = f.fSlot < mItemStacks.size() ? mItemStacks[f.fSlot] : -1;
    if (s < 0) continue;
    Hit &x = hits[s];
    const UInt_t zmin = SelectDepth(f.fZMin), zmax = SelectDepth(f.fZMax);
    if (zmin < x.fZMin)
    {
      x.fZMin    = zmin;
      x.fNearest = f.fSlot;
    }
    x.fZMax = std::max(x.fZMax, zmax);
    if (top < 0 || x.fZMin < hits[top].fZMin) top = s;
  }

  // Runs pass 2 for the hit of stack s when its nearest item asks for SubIds and its renderer pushed the innermost
  // name. Returns the new name, which keeps that name's user data, or -1.
  auto subid_name = [&](Int_t s) -> Int_t
  {
    const Hit        &x  = hits[s];
    const PickStack  &ps = mPickStacks[s];
    const Renderable &r  = mRenderQueue[x.fNearest].fRenderable;
    Int_t instance, triangle;
    if ( ! r.bPickSubIds || ps.fCount == 0 || NameStack(mPickNames[ps.fFirst + ps.fCount - 1]).fRnr != r.fRnr ||
         ! mGLRenderQueue.PickSubIds(x.fNearest, w, h, instance, triangle))
      return -1;
    const Int_t name = new_name(r.fRnr, NameStack(mPickNames[ps.fFirst + ps.fCount - 1]).fUserData);
    mPickVector[name].fSubIdInstance = instance;
    mPickVector[name].fSubIdTriangle = triangle;
    return name;
  };
  // Appends the record of stack s, with the name subid as its innermost when it is not -1.
  auto put = [&](Int_t s, Int_t subid) -> bool
  {
    const Hit       &x  = hits[s];
    const PickStack &ps = mPickStacks[s];
    if (end + 3 + ps.fCount > size)
    {
      printf("GLRnrDriver::PickById overflow of the selection buffer, %d records returned.\n", n);
      return false;
    }
    buf[end]     = ps.fCount;
    buf[end + 1] = x.fZMin;
    buf[end + 2] = x.fZMax;
    std::copy(mPickNames.begin() + ps.fFirst, mPickNames.begin() + ps.fFirst + ps.fCount, buf + end + 3);
    if (subid >= 0) buf[end + 2 + ps.fCount] = subid;
    end += 3 + ps.fCount;
    ++n;
    return true;
  };

  if (pointer)
  {
    // Takes the element at the target's middle pixel, else the only element in the target, else none. An element is a
    // name stack, and a GL_SELECT record, which has no pixel, counts as an element away from the pointer.
    Int_t   chosen = -1, record = -1;
    Float_t z = 0;
    const UInt_t at = by_id ? mGLRenderQueue.PickedAt(w / 2, h / 2, z) : 0xffffffff;
    const Int_t  s0 = at < mItemStacks.size() ? mItemStacks[at] : -1;
    if (s0 >= 0 && mPickStacks[s0].fCount > 0)
    {
      chosen = s0;
      hit_point(at, w / 2, h / 2, z, w, h);
    }
    else
    {
      std::vector<NameRun> runs;
      auto add = [&](const NameRun& r)
      {
        if (r.fCount == 0 || std::find(runs.begin(), runs.end(), r) != runs.end()) return false;
        runs.push_back(r);
        return true;
      };
      for (Int_t s = 0; s < (Int_t) hits.size(); ++s)
        if (hits[s].fNearest >= 0 && add({ mPickNames.data() + mPickStacks[s].fFirst, mPickStacks[s].fCount }))
          chosen = s;
      for (UInt_t r = 0; r < end; r += 3 + buf[r])
        if (add({ buf + r + 3, buf[r] })) record = r;
      if (runs.size() != 1) chosen = record = -1;
      // The hit point of the only element is at its pixel nearest the middle one.
      struct { Int_t fD = -1, fX = 0, fY = 0; UInt_t fSlot = 0; Float_t fZ = 0; } nearest;
      for (Int_t y = 0; chosen >= 0 && y < h; ++y)
      {
        for (Int_t x = 0; x < w; ++x)
        {
          Float_t      zz;
          const UInt_t i = mGLRenderQueue.PickedAt(x, y, zz);
          const Int_t  d = (x - w / 2) * (x - w / 2) + (y - h / 2) * (y - h / 2);
          if (i < mItemStacks.size() && mItemStacks[i] == chosen && (nearest.fD < 0 || d < nearest.fD))
            nearest = { d, x, y, i, zz };
        }
      }
      if (nearest.fD >= 0) hit_point(nearest.fSlot, nearest.fX, nearest.fY, nearest.fZ, w, h);
    }
    n   = 0;
    end = 0;
    if (record >= 0)
    {
      std::memmove(buf, buf + record, (3 + buf[record]) * sizeof(UInt_t));
      return 1;
    }
    if (chosen >= 0) put(chosen, subid_name(chosen));
    return n;
  }

  if (top < 0) return n;
  // PM_Top gives the nearest hit only, PM_List every hit. Pass 2 runs when the nearest hit of all is an item's.
  const Int_t top_subid = hits[top].fZMin <= select_min ? subid_name(top) : -1;
  for (Int_t s = 0; s < (Int_t) hits.size(); ++s)
  {
    if (hits[s].fNearest < 0 || (mPickMode == PM_Top && s != top)) continue;
    if ( ! put(s, s == top ? top_subid : -1)) break;
  }
  return n;
}

/**************************************************************************/
// Events
/**************************************************************************/
// rnr_of finds the renderer of the overlay's element below the mouse or pushed. PreEventHandling keeps the mouse's
// position, drag and ray for the renderers' event handlers.

A_Rnr* GLRnrDriver::rnr_of(const NSEKey& k)
{
  if (k.fLensID == 0) return 0;
  OptoStructs::ZGlassImg *img = mEye->DemangleID(k.fLensID);
  return img ? GetRnr(img) : 0;
}

void GLRnrDriver::PreEventHandling(A_Rnr::Fl_Event& e)
{
  // Store some details into data members so that further event
  // handling can pick them from here.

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
    const HTransD &v = mCameraStack.empty() ? mCamera.fView : mRenderCameras[mCameraStack.back()].fCamera.fView;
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
    HTransD inv(mCameraStack.empty() ? mCamera.fView : mRenderCameras[mCameraStack.back()].fCamera.fView);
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

