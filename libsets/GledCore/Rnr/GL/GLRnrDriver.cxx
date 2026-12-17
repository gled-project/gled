// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

//______________________________________________________________________
// GLRnrDriver
//

#include "GLRnrDriver.h"
#include "GLShaderNS.h"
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
#include <cxxabi.h>
#include <exception>
#include <mutex>
#include <numeric>
#include <typeinfo>
#include <vector>

using namespace gled;

namespace gled
{
  // The GL objects of renderables, which the pupils of an Eye share; FLTK makes all contexts in one share group.
  struct GLResourceCache
  {
    Int_t  fDrivers = 0;
    std::unordered_map<const REveRenderData*, GLShaderNS::GLMesh> fMeshes;
    std::map<std::pair<Int_t, Int_t>, REveRenderData>             fPatches; // A stroke's unit patch, by its steps.
    // Lit triangles and strokes; by the bits flat 1, a colour per vertex 2, unlit 4, instanced 8, textured 16.
    GLuint fPrograms[2][32] = {};
    bool   fFailed[2][32]   = {};
  };

  // The textures of a textured draw by role, and its texture block, copied, as the owner can change them before an
  // instanced draw is drawn; compared by bytes.
  struct GLDrawTextures
  {
    GLuint                   fName[Renderable::TR_N];
    GLShaderNS::BlockTexture fBlock;
  };

  // An instanced draw: renderables of one render state, mesh, program, widths and textures, each a per-draw block.
  struct GLInstancedDraw
  {
    const REveRenderData                 *fMesh;
    TimeStamp_t                           fMeshStamp;
    Int_t                                 fRenderState, fVariant;
    Float_t                               fLineWidth, fPointSize;
    GLDrawTextures                        fTex;    // Zero unless the variant is textured.
    std::vector<GLShaderNS::BlockPerDraw> fInstances;
  };

  // The open instanced draws of a driver are the first fN; the rest is kept as storage.
  struct GLInstancedDraws
  {
    std::vector<GLInstancedDraw> fDraws;
    Int_t                        fN = 0;
    // The open instanced draw is one of adjacent draws under a render state that is not opaque.
    bool                         bInOrder = false;
  };

  // A part of a draw as SubmitRenderables checked it: its program, colour texture and per-draw block, coloured at
  // the draw.
  struct GLDrawPart
  {
    int                      fVariant;
    bool                     bStroke, bColours;
    const RnrTexture        *fOwn;
    GLShaderNS::BlockPerDraw fPerDraw;
  };

  // An item of the render queue as GL draws it: the checked part, its textures and whether its render state is opaque.
  struct GLDrawCommand
  {
    GLDrawPart     fPart;
    GLDrawTextures fTex;
    bool           bOpaque;
    ULong64_t      fHash;   // Validation: of the mesh's entries and the ranges when the item was submitted.
    // In the transparent pass: GL's line width and point size when the item was submitted, for a draw of no width of
    // its own, and the state-change statistics' draw of its op, -1 for none.
    Float_t        fLineWidth, fPointSize;
    Int_t          fMeasured;
  };
}

namespace
{
  // GLED_RNR_STATE_STATS: the pupils are not deleted at exit, so their drivers print the top render states then.
  std::set<GLRnrDriver*>& state_stats_drivers() { static std::set<GLRnrDriver*> s; return s; }

  // For UseRenderables and the other functions that a macro calls from its own thread.
  std::mutex&             gl_drivers_mutex() { static std::mutex m; return m; }
  std::set<GLRnrDriver*>& gl_drivers()        { static std::set<GLRnrDriver*> s; return s; }

  // Per Eye; kept when its last driver goes without a context, for the next pupil.
  std::map<Eye*, GLResourceCache>& resource_caches() { static std::map<Eye*, GLResourceCache> s; return s; }

  // Taken by the first GL driver that begins a render that is not a pick.
  std::atomic<RnrRenderableReceiver*> s_next_receiver { 0 };

  const char* const s_fallback_names[] = { "picking", "display-list", "no-shader", "no-stack", "frozen-colour",
                                               "texture-in-scope", "texture-without-uv", "decal-undefined",
                                               "singular", "model-view", "no-steps", "polygon-mode", "clip-plane",
                                               "texture", "program", "fog" };

  // GLED_RNR_CENSUS: the drivers that print at exit; the mutex of the counts published for RnrCensus. The names of
  // the columns, by CensusCol_e up to the fallback reasons.
  std::set<GLRnrDriver*>& census_drivers() { static std::set<GLRnrDriver*> s; return s; }
  std::mutex&             census_mutex()   { static std::mutex m; return m; }
  const char* const s_census_cols[] = { "draws", "taken", "renderables", "fallback", "declined", "without", "off",
                                        "listed", "mixed", "old", "emitting", "prims", "transparent", "other",
                                        "other-prims" };
  const char* const s_census_outside = "(outside-ops)";
}


GLRnrDriver::GLRnrDriver(Eye* e, const TString& r) : RnrDriver(e, r)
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

  const char* state_stats = getenv("GLED_RNR_STATE_STATS");
  mStateStatsEvery = state_stats ? atoi(state_stats) : 0;
  mStateStatsN = mStateStatsId = 0;
  std::fill(mStateStatsSums, mStateStatsSums + 14, 0);
  bQueryOpen     = false;
  mQueryPoolUsed = 0;
  mPostQuery     = 0;
  bPostQueryOpen = bPostSegOpen = false;
  mPostRnr       = 0;

  const char* census = getenv("GLED_RNR_CENSUS");
  mCensusEvery   = census ? std::max(atoi(census), 0) : 0;
  mCensusAsked   = -1;
  bCensusOn      = mCensusEvery > 0;
  mCensusId      = 0;
  mCensusQuery   = -1;
  std::fill(mCensusRenders, mCensusRenders + 2, 0);
  std::fill(mCensusPure,    mCensusPure + 2,    0);
  std::fill(mCensusPicks,   mCensusPicks + 2,   0);
  std::fill(mCensusItems,   mCensusItems + 2,   0);
  std::fill(mCensusBatches, mCensusBatches + 2, 0);
  std::fill(mCensusPubTot,  mCensusPubTot + 5,  0);
  mBatchesInRender          = 0;
  if (mCensusEvery > 0)
  {
    static int s_count = 0;
    if (s_count == 0)
    {
      census_drivers(); // Made first, so destroyed after the handler has run.
      std::atexit(census_print_at_exit);
    }
    mCensusId = s_count++;
    census_drivers().insert(this);
  }
  if (mStateStatsEvery > 0)
  {
    static int s_count = 0;
    if (s_count == 0)
    {
      state_stats_drivers(); // Made first, so destroyed after the handler has run.
      std::atexit(print_state_stats_at_exit);
    }
    mStateStatsId = s_count++;
    state_stats_drivers().insert(this);
  }

  bBaseState         = bBasePushed = false; mBaseAttribDepth = 0;
  bInTransparentPass = false;

  bStacksActive = bValidateStacks = bStacksSetUp = false;
  mBlendStack     = -1;
  mStacksNUses    = 0;
  mStateDrawChecks = mStateCallChecks = 0;

  mMaxLamps = 8;
  mLamps = new A_Rnr* [mMaxLamps];

  mMaxClipPlanes = 6;
  mClipPlanes = new A_Rnr* [mMaxClipPlanes];

  mLightsSerial    = mRenderStateLightsAt = 0;
  mClipRender      = 0;
  mRenderState     = -1;
  bRenderStateUsed = false;

  bRenderablesOn       = RnrEnvFlag("GLED_RNR_RENDERABLES", false);
  mResourceCache       = 0;
  bInstancingOn        = RnrEnvFlag("GLED_RNR_INSTANCING", true);
  mInstanced           = new GLInstancedDraws;
  mDrawParts           = new std::vector<GLDrawPart>;
  mDrawCommands        = new std::vector<GLDrawCommand>;
  bBatchBound          = false;
  bSceneRender         = true;
  mInstancingAsked     = -1;
  mInstancingGL        = -1;
  mUniformRing         = 0;
  mUniformRingPtr      = 0;
  mUniformRingPartSize = mUniformRingUsed = 0;
  mUniformRingPart     = -1;
  mUniformRingRender   = 0;
  std::fill(mUniformRingFence, mUniformRingFence + 3, (GLsync) 0);
  bUniformRingFailed   = false;
  mInstancedDrawn      = 0;
  mRenderablesAsked    = -1;
  mGL45                = -1;
  mVAO                 = 0;
  std::fill(mUBO, mUBO + 5, 0);
  mUnit0               = 0;
  bUnit0Known          = true;
  std::fill(mUnitName, mUnitName + Renderable::TR_N, 0);
  mUnitsUsed           = 0;
  mTexBlockRender      = 0;
  std::fill(mTexBlockLast, mTexBlockLast + 12, 0);
  bTexBlockLast        = false;
  mBatchRender         = 0;
  mBoundProgram        = 0;
  mBoundMesh           = mBoundPoints = 0;
  mBoundMeshStamp      = mBoundPointsStamp = 0;
  mVAOAttribs          = 0;
  mBoundRenderState    = -1;
  mBoundIndexCount     = mBoundSegments = mBoundVertexCount = 0;
  mBoundIndexType      = GL_NONE;
  mBaseLineWidth       = mBasePointSize = 1;
  bBaseWidths          = false;
  bColNegative         = false;
  bLastColour          = false;
  std::fill(mCounts, mCounts + RC_N, 0);
  std::fill(mFallbacks, mFallbacks + FR_N, 0);
  std::fill(mStatsCounts, mStatsCounts + RC_N, 0);
  bBoundColours        = false;
  mBoundPrim           = GL_TRIANGLES;
  mRenderablesDrawn    = 0;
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
  // ~RnrDriver prints the mod reads, but its virtual call does not reach print_stack_checks.
  if (bValidation)
  {
    print_stack_checks();
    print_counts();
  }
  {
    std::lock_guard<std::mutex> lock(gl_drivers_mutex());
    gl_drivers().erase(this);
  }
  // Without FreeGLResources no context was current: the buffers stay, the Eye's for its next pupil.
  if (mResourceCache) --mResourceCache->fDrivers;
  if (mStateStatsEvery > 0)
  {
    print_state_stats_top();
    state_stats_drivers().erase(this);
  }
  if (mCensusEvery > 0)
  {
    census_print(true);
    census_drivers().erase(this);
  }
  for (StateStack &f : mStateStacks)
  {
    for (ZGlass *g : f.fEntries)     delete g;
    for (ZGlass *g : f.fBase)        delete g;
    for (ZGlass *g : f.fFirstBottom) delete g;
  }
  delete mInstanced;
  delete mDrawParts;
  delete mDrawCommands;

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
    glGetDoublev(GL_PROJECTION_MATRIX, mProjAtBegin.Array());
    glGetDoublev(GL_MODELVIEW_MATRIX,  mViewAtBegin.Array());
    SetFrustum(mProjAtBegin * mViewAtBegin);

    // The eye at the origin of eye coordinates, or along +z for orthographic.
    ZTrans inv(mViewAtBegin);
    inv.Invert();
    bool   ortho = mProjAtBegin.CM(3,2) == 0;
    Double_t e[4];
    for (int i = 0; i < 3; ++i)
      e[i] = ortho ? inv.CM(i,2) : inv.CM(i,3);
    e[3] = ortho ? 0 : 1;
    SetEyePos(e);
    for (int i = 0; i < 3; ++i) mCameraOrigin[i] = bHeadSet ? mHeadPos[i] : ortho ? 0 : e[i];
    mRenderView = mViewAtBegin;
    for (int i = 0; i < 3; ++i)
      mRenderView.CM(i,3) = mViewAtBegin.CM(i,0) * mCameraOrigin[0] + mViewAtBegin.CM(i,1) * mCameraOrigin[1] +
                         mViewAtBegin.CM(i,2) * mCameraOrigin[2] + mViewAtBegin.CM(i,3);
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
  ++mLightsSerial;
  bInDLRebuild = false;

  const Int_t asked = mRenderablesAsked.exchange(-1);
  if (asked >= 0) bRenderablesOn = asked;
  const Int_t instancing_asked = mInstancingAsked.exchange(-1);
  if (instancing_asked >= 0) bInstancingOn = instancing_asked;
  bBatchOpen = false;
  mDrawCommands->clear();
  mBatchesInRender = 0;
  mPipelineStates.clear();
  if (bValidation && ! mTexStack.empty())
  {
    const TString msg = TString::Format("GLRnrDriver::BeginRender %zu textures were pushed and not popped.",
                                        mTexStack.size());
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  mTexStack.clear();
  mUnit0      = 0;
  bUnit0Known = false;
  if (s_next_receiver.load(std::memory_order_relaxed) && ! bInPicking && bSceneRender) begin_receiver();
  bFabricate = bRenderablesOn || mReceiver;

  if (bRenderStateUsed)
  {
    for (StateStack &f : mStateStacks) f.fContentIds.clear();
    mLightsIds.clear();
    mRenderStateIds.clear();
    mRenderStateKey.clear();
    bRenderStateUsed = false;
  }

  bBasePushed = bBaseState && bDeferTransparent && ! bInPicking;
  if (bBasePushed)
  {
    glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &mBaseAttribDepth);
    glPushAttrib(GL_ALL_ATTRIB_BITS);
  }

  bStacksActive   = true;
  bValidateStacks = bValidation && ! bInPicking;
  stacks_begin();

  bMeasureDraws = mStateStatsEvery > 0 && ! bInPicking;
  if (bMeasureDraws && ! GLEW_VERSION_3_0)
  {
    printf("GLRnrDriver GLED_RNR_STATE_STATS needs GL 3.0 for GL_PRIMITIVES_GENERATED; off.\n");
    mStateStatsEvery = 0;
    bMeasureDraws    = false;
  }
  if (bMeasureDraws)
  {
    mDrawsMeasured.clear();
    mDrawQueries.clear();
    mDrawsOpen.clear();
    mRenderStatePushers.clear();
    mRenderStateByRnrIds.clear();
    mQueryPoolUsed = 0;
  }
  census_begin_render();
}


void GLRnrDriver::EndRender()
{
  FlushBatch();
  // The GPU reads this render's part of the uniform ring until the fence.
  if (mUniformRing && mUniformRingRender == mRnrCount && mUniformRingPart >= 0)
  {
    if (mUniformRingFence[mUniformRingPart]) glDeleteSync(mUniformRingFence[mUniformRingPart]);
    mUniformRingFence[mUniformRingPart] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  }
  if (mReceiver)
  {
    mReceiver->EndRender();
    mReceiver = 0;
    bFabricate   = bRenderablesOn;
  }
  mRenderablesDrawn.store(mCounts[RC_Drawn], std::memory_order_relaxed);
  mInstancedDrawn.store(mCounts[RC_InstancedDraws], std::memory_order_relaxed);
  if (bValidateStacks)
  {
    for (StateStack &f : mStateStacks)
      if (f.fTop != 0)
        stack_warn(TString::Format("GLRnrDriver::EndRender state stack of %s not empty at the end of a render.",
                                  f.fCI->fName.Data()));
  }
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
  bStacksActive = bValidateStacks = false;

  if (bValidation)
  {
    for (GLenum e = glGetError(); e != GL_NO_ERROR; e = glGetError())
      printf("GLRnrDriver::EndRender GL error 0x%x.\n", e);
  }

  if (bCensusOn) census_end_render();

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
      const ULong64_t *c = mCounts, *s = mStatsCounts;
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

  if (bMeasureDraws) end_state_stats_render();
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
  if (bMeasureDraws) close_draw_queries();
  pop_to_base();
  if (mTransparentCount == 0) return;

  const UInt_t n = mRenderQueue.size();
  mTransparentOrder.clear();
  mTransparentKeys.clear();
  mTransparentIdx.clear();
  for (UInt_t i = 0; i < n; ++i)
    if (mRenderQueue[i].fPass == TP_Ordered) mTransparentOrder.push_back(i);
  for (UInt_t i = 0; i < n; ++i)
  {
    const RnrRenderItem &it = mRenderQueue[i];
    if (it.fPass != TP_Sorted) continue;
    const ZTrans &v = mViewAtBegin;
    const Float_t z = v.CM(2,0)*it.fPoint[0] + v.CM(2,1)*it.fPoint[1] + v.CM(2,2)*it.fPoint[2] + v.CM(2,3);
    // Distance along the view is -z; map the float to a monotone key, inverted for descending.
    const UInt_t u   = std::bit_cast<UInt_t>(-z);
    const UInt_t key = (u & 0x80000000u) ? ~u : (u | 0x80000000u);
    mTransparentKeys.push_back(~key);
    mTransparentIdx.push_back(i);
  }
  // Both sorts are stable, so the parts of an op, which share its point, stay in their order. The radix sort's fixed
  // cost of its histograms made std::stable_sort faster below about 256 keys (measured, g++ -O2).
  const UInt_t ns = mTransparentKeys.size();
  if (ns >= 256)
  {
    mTransparentRadix.Sort(mTransparentKeys, mTransparentRanks);
  }
  else
  {
    mTransparentRanks.resize(ns);
    for (UInt_t i = 0; i < ns; ++i) mTransparentRanks[i] = i;
    std::stable_sort(mTransparentRanks.begin(), mTransparentRanks.end(),
                     [this](UInt_t a, UInt_t b) { return mTransparentKeys[a] < mTransparentKeys[b]; });
  }
  for (UInt_t r : mTransparentRanks) mTransparentOrder.push_back(mTransparentIdx[r]);

  // The items draw from their render states and pipeline states; one push keeps GL as the scene left it for the
  // overlay. The census does not count them as draws of the old way.
  struct PassGuard
  {
    GLRnrDriver *fRD;
    PassGuard(GLRnrDriver* rd) : fRD(rd)
    {
      if (fRD->bCensus) fRD->census_suspend();
      glPushAttrib(GL_ALL_ATTRIB_BITS);
      fRD->bInTransparentPass = true;
    }
    ~PassGuard()
    {
      fRD->bInTransparentPass = fRD->bBatchOpen = false;
      glPopAttrib();
      if (fRD->bCensus) fRD->census_resume();
    }
  } _flush { this };
  begin_batch();
  bind_batch();
  mPipelineStatesChecked.clear();
  ++mBatchesInRender;
  TransparentCache cache;
  Int_t      measured = -1;
  for (UInt_t o : mTransparentOrder)
  {
    const RnrRenderItem &it = mRenderQueue[o];
    const GLDrawCommand &r = (*mDrawCommands)[o];
    if (mTraceFile) trace_op(it.fRenderable.fRnr, "transparent");
    transparent_state(it, r, cache);
    // The state-change statistics count each op's parts in a query of their own.
    if (bMeasureDraws && r.fMeasured != measured)
    {
      if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
      measured = r.fMeasured;
      if (measured >= 0)
      {
        MeasuredDraw m = mDrawsMeasured[measured];
        m.fPrims   = 0;
        m.bInPlace = false;
        mDrawsMeasured.push_back(m);
        begin_draw_query(mDrawsMeasured.size() - 1);
      }
    }
    draw_item(it, r);
  }
  flush_instanced();
  if (bMeasureDraws) close_draw_queries();
  unbind_batch();
}

void GLRnrDriver::transparent_state(const RnrRenderItem& it, const GLDrawCommand& r, TransparentCache& c)
{
  // What differs from the item before: its pipeline state, its render state's blend colour and smoothing, GL's
  // widths. The open instanced draws were drawn under the state before.
  const bool ps = it.fPipelineState != c.fPipelineState, rs = it.fRenderable.fRenderState != c.fRenderState;
  const bool widths = r.fLineWidth != c.fLineWidth || r.fPointSize != c.fPointSize;
  if ( ! ps && ! rs && ! widths) return;
  flush_instanced();
  auto cap = [](GLenum e, bool on) { if (on) glEnable(e); else glDisable(e); };
  if (ps)
  {
    const GLShaderNS::PipelineState &k = mPipelineStates[it.fPipelineState];
    const GLShaderNS::PipelineState *w = c.fPipelineState >= 0 ? &mPipelineStates[c.fPipelineState] : 0;
    if ( ! w || k.fBlend != w->fBlend) cap(GL_BLEND, k.fBlend);
    if ( ! w || k.fBlendSrc != w->fBlendSrc || k.fBlendDst != w->fBlendDst) glBlendFunc(k.fBlendSrc, k.fBlendDst);
    if ( ! w || k.fBlendEq != w->fBlendEq) glBlendEquation(k.fBlendEq);
    if ( ! w || k.fDepthTest != w->fDepthTest) cap(GL_DEPTH_TEST, k.fDepthTest);
    if ( ! w || k.fDepthFunc != w->fDepthFunc) glDepthFunc(k.fDepthFunc);
    if ( ! w || k.fDepthWrite != w->fDepthWrite) glDepthMask(k.fDepthWrite);
    if ( ! w || k.fCull != w->fCull) cap(GL_CULL_FACE, k.fCull);
    if ( ! w || k.fCullMode != w->fCullMode) glCullFace(k.fCullMode);
    if ( ! w || k.fFrontFace != w->fFrontFace) glFrontFace(k.fFrontFace);
    if ( ! w || k.fFrontMode != w->fFrontMode) glPolygonMode(GL_FRONT, k.fFrontMode);
    if ( ! w || k.fBackMode != w->fBackMode) glPolygonMode(GL_BACK, k.fBackMode);
    if ( ! w || k.fDepthClamp != w->fDepthClamp) cap(GL_DEPTH_CLAMP, k.fDepthClamp);
    if ( ! w || k.fStippleFactor != w->fStippleFactor || k.fStipplePattern != w->fStipplePattern)
    {
      cap(GL_LINE_STIPPLE, k.fStippleFactor > 0);
      if (k.fStippleFactor > 0) glLineStipple(k.fStippleFactor, k.fStipplePattern);
    }
    c.fPipelineState = it.fPipelineState;
  }
  if (rs)
  {
    const RnrRenderState &st    = mRenderStates[it.fRenderable.fRenderState].fState;
    const ZGlBlending   &b      = *static_cast<ZGlBlending*>(st.Lenses(ZGlBlending::GlassInfo())[0]);
    const ZColor         k      = b.GetBConstCol();
    const Float_t        col[4] = { k.r(), k.g(), k.b(), k.a() };
    const bool           was    = c.bRenderStateSet;
    if ( ! was || ! std::equal(col, col + 4, c.fBlendColor)) glBlendColor(col[0], col[1], col[2], col[3]);
    if ( ! was || b.GetPointHint() != c.fPointHint)        glHint(GL_POINT_SMOOTH_HINT, b.GetPointHint());
    if ( ! was || b.GetLineHint() != c.fLineHint)          glHint(GL_LINE_SMOOTH_HINT, b.GetLineHint());
    if ( ! was || b.GetPointSmooth() != c.bPointSmooth)    cap(GL_POINT_SMOOTH, b.GetPointSmooth());
    if ( ! was || b.GetLineSmooth() != c.bLineSmooth)      cap(GL_LINE_SMOOTH, b.GetLineSmooth());
    std::copy(col, col + 4, c.fBlendColor);
    c.fPointHint      = b.GetPointHint();
    c.fLineHint       = b.GetLineHint();
    c.bPointSmooth    = b.GetPointSmooth();
    c.bLineSmooth     = b.GetLineSmooth();
    c.bRenderStateSet = true;
    c.fRenderState    = it.fRenderable.fRenderState;
  }
  if (widths)
  {
    // GL refuses a width or a size of 0 or less, which a fader's factor can give; GL's is then kept.
    if (r.fLineWidth > 0) glLineWidth(r.fLineWidth);
    if (r.fPointSize > 0) glPointSize(r.fPointSize);
    glGetFloatv(GL_LINE_WIDTH, &mBaseLineWidth);
    glGetFloatv(GL_POINT_SIZE, &mBasePointSize);
    bBaseWidths  = true;
    c.fLineWidth = r.fLineWidth;
    c.fPointSize = r.fPointSize;
  }
}

void GLRnrDriver::pop_to_base()
{
  // Back to the state pushed in BeginRender, keeping the lamps the scene
  // turned on: their parameters are read back in eye coordinates.
  if ( ! bBasePushed) return;
  bBasePushed = false;

  struct Light { GLfloat pos[4], dif[4], amb[4], spe[4], dir[3], cut, exp, att[3]; };
  std::vector<Light> lights(mMaxLamps);
  for (int l = 0; l < mMaxLamps; ++l)
  {
    if ( ! mLamps[l]) continue;
    const GLenum L = GL_LIGHT0 + l;
    Light &x = lights[l];
    glGetLightfv(L, GL_POSITION, x.pos);
    glGetLightfv(L, GL_DIFFUSE,  x.dif);
    glGetLightfv(L, GL_AMBIENT,  x.amb);
    glGetLightfv(L, GL_SPECULAR, x.spe);
    glGetLightfv(L, GL_SPOT_DIRECTION, x.dir);
    glGetLightfv(L, GL_SPOT_CUTOFF,    &x.cut);
    glGetLightfv(L, GL_SPOT_EXPONENT,  &x.exp);
    glGetLightfv(L, GL_CONSTANT_ATTENUATION,  &x.att[0]);
    glGetLightfv(L, GL_LINEAR_ATTENUATION,    &x.att[1]);
    glGetLightfv(L, GL_QUADRATIC_ATTENUATION, &x.att[2]);
  }

  GLint d;
  glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &d);
  // A scene that threw may have unwound below the push; UnwindStates has then set GL to the bottoms.
  // The pop returns GL to the state at BeginRender, so the bottoms go back to fBase too.
  const bool popped = d > mBaseAttribDepth;
  for ( ; d > mBaseAttribDepth; --d) glPopAttrib();
  if (popped && bStacksActive) reset_stacks_to_base();

  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();
  for (int l = 0; l < mMaxLamps; ++l)
  {
    if ( ! mLamps[l]) continue;
    const GLenum L = GL_LIGHT0 + l;
    const Light &x = lights[l];
    glLightfv(L, GL_POSITION, x.pos);
    glLightfv(L, GL_DIFFUSE,  x.dif);
    glLightfv(L, GL_AMBIENT,  x.amb);
    glLightfv(L, GL_SPECULAR, x.spe);
    glLightfv(L, GL_SPOT_DIRECTION, x.dir);
    glLightf(L, GL_SPOT_CUTOFF,    x.cut);
    glLightf(L, GL_SPOT_EXPONENT,  x.exp);
    glLightf(L, GL_CONSTANT_ATTENUATION,  x.att[0]);
    glLightf(L, GL_LINEAR_ATTENUATION,    x.att[1]);
    glLightf(L, GL_QUADRATIC_ATTENUATION, x.att[2]);
    glEnable(L);
  }
  glPopMatrix();
  // The pop also restored the lights; the render state reads them again.
  ++mLightsSerial;
}

/**************************************************************************/
// The state stacks of the mods of backend.uses, kept beside GL and equal to
// it at every draw; validation verifies that
/**************************************************************************/

namespace
{
  // Indexed by CompareWhen_e.
  const char* const s_compare_when[] = { "at", "pre", "draw", "post" };

  void construct_lenses(std::vector<ZGlass*>& v, GledNS::ClassInfo* ci, Int_t n)
  {
    for (Int_t i = 0; i < n; ++i) v.push_back(GledNS::ConstructLens(ci->fFid));
  }

  typedef std::vector<std::pair<FID_t, GLStateFuncs>> vStateReg_t;

  // RegisterState runs at the load of a renderer library while a driver may set up its stacks.
  std::mutex& state_registry_mutex() { static std::mutex m; return m; }
  vStateReg_t& state_registry()     { static vStateReg_t r; return r; }

  vStateReg_t state_registry_copy()
  {
    std::lock_guard<std::mutex> lock(state_registry_mutex());
    return state_registry();
  }
}

void GLRnrDriver::RegisterState(FID_t fid, const GLStateFuncs& f)
{
  std::lock_guard<std::mutex> lock(state_registry_mutex());
  state_registry().emplace_back(fid, f);
}

void GLRnrDriver::stacks_setup()
{
  // Again when a libset loaded later adds to backend.uses; stacks are kept.
  static std::set<GledNS::ClassInfo*> s_warned;
  bStacksSetUp = true;
  RnrRules *rules = RnrRules::Find(mRnrName);
  if ( ! rules) return;
  const std::vector<GledNS::ClassInfo*> uses = rules->GetBackendUses();
  const vStateReg_t                     reg  = state_registry_copy();
  mStacksNUses = uses.size();
  for (GledNS::ClassInfo *ci : uses)
  {
    if (std::any_of(mStateStacks.begin(), mStateStacks.end(), [ci](const StateStack& f) { return f.fCI == ci; }))
      continue;
    auto r = std::find_if(reg.begin(), reg.end(), [ci](const std::pair<FID_t, GLStateFuncs>& p)
                          { return p.first == ci->fFid; });
    if (r == reg.end())
    {
      if (s_warned.insert(ci).second)
        printf("GLRnrDriver::stacks_setup %s is in backend.uses but its GL renderer has no GLStateRegistration; "
               "its mods are not applied.\n", ci->fName.Data());
      continue;
    }
    StateStack f { ci, r->second, {}, {}, {}, {}, {}, 0, {}, {} };
    construct_lenses(f.fEntries, ci, f.fFuncs.fNLenses);
    f.fPushers.push_back(0);
    f.fContent.push_back(-1);
    f.fSet.push_back(0);
    construct_lenses(f.fBase, ci, f.fFuncs.fNLenses);
    mStateStacks.push_back(f);
    if (ci == ZGlBlending::GlassInfo()) mBlendStack = mStateStacks.size() - 1;
  }
  for (auto &[fid, f] : reg)
  {
    GledNS::ClassInfo *ci = GledNS::FindClassInfo(fid);
    if (ci && std::find(uses.begin(), uses.end(), ci) == uses.end() && s_warned.insert(ci).second)
      printf("GLRnrDriver::stacks_setup %s has a GLStateRegistration but no rules file names it in backend.uses; "
             "its mods restore nothing.\n", ci->fName.Data());
  }
}

void GLRnrDriver::check_stack_bottoms()
{
  // What earlier renders left in GL: the first render's bottom against GL now.
  GLStateDiffs c;
  for (Int_t k = 0; k < (Int_t) mStateStacks.size(); ++k)
  {
    StateStack &f = mStateStacks[k];
    if (f.fFirstBottom.empty())
    {
      construct_lenses(f.fFirstBottom, f.fCI, f.fFuncs.fNLenses);
      f.fFuncs.fCopy(f.fFirstBottom.data(), f.entry(0));
      continue;
    }
    c.fStack = k;
    f.fFuncs.fCompareGL(f.fFirstBottom.data(), this, c);
  }
  for (const GLStateDiffs::Diff &d : c.fDiffs)
  {
    const char *mod = mStateStacks[d.fStack].fCI->fName.Data();
    if (++mStateDiffs[TString::Format("%s.%s bottom - %s", mod, d.fGroup, d.fMember)] == 1)
      printf("RnrDriver stack bottom differs from the first render's: %s.%s: %s first %s now %s\n",
             mod, d.fGroup, d.fMember, d.fStackValue.Data(), d.fGL.Data());
  }
}

void GLRnrDriver::stacks_begin()
{
  // The bottom is the GL state now, after the pupil's set-up.
  if ( ! bStacksSetUp)
  {
    stacks_setup();
  }
  else if (RnrRules *rules = RnrRules::Find(mRnrName))
  {
    if (rules->GetNBackendUses() != mStacksNUses) stacks_setup();
  }
  // FromGL reads every group with glGet, each render and in every mode.
  for (StateStack &f : mStateStacks)
  {
    f.fTop = 0;
    f.fFuncs.fFromGL(f.entry(0), this);
    f.fFuncs.fCopy(f.fBase.data(), f.entry(0));
    f.fContent[0] = -1;
    f.fSet[0]     = 0;
  }
  if (bValidateStacks)
  {
    check_stack_bottoms();
    mStatePrevDiffs.clear();
  }
}

GLRnrDriver::StateStack* GLRnrDriver::find_state_stack(GledNS::ClassInfo* ci)
{
  // The stack of the nearest class up the parent chain: a subclass of a mod shares its parent's.
  for ( ; ci != 0; ci = ci->GetParentCI())
    for (StateStack &f : mStateStacks)
      if (f.fCI == ci) return &f;
  return 0;
}

bool GLRnrDriver::has_state_stack(A_Rnr* rnr)
{
  // The mods of backend.uses check after their own calls.
  return find_state_stack(rnr->fImg->GetCI()) != 0;
}

void GLRnrDriver::stack_warn(const TString& msg)
{
  if (mStateWarned.insert(msg).second) printf("%s\n", msg.Data());
}

namespace
{
  const char* glass_name(A_Rnr* r) { return r && r->fImg ? r->fImg->GetCI()->fName.Data() : "-"; }
  TString     lens_id   (A_Rnr* r) { return r && r->fImg ? r->fImg->fLens->Identify() : TString("-"); }
}

void GLRnrDriver::note_stack_call(StateStack& s, const char* call, A_Rnr* rnr)
{
  Int_t others = 0;
  for (StateStack &f : mStateStacks)
    if (&f != &s && f.fTop > 0) ++others;
  // 'op' also for a ZRnrModList's elements (OpRnrHolder); a glass only when a renderer calls a mod itself.
  const char *via = mOpRnr == rnr ? "op" : glass_name(mOpRnr);
  ++mStateCalls[TString::Format("%s %s via %s depth %d others %d", s.fCI->fName.Data(), call, via, s.fTop, others)];
}

void GLRnrDriver::compare_stacks(A_Rnr* rnr, CompareWhen_e when)
{
  // At a draw every difference counts; after a call only those the call made.
  GLStateDiffs c;
  for (Int_t k = 0; k < (Int_t) mStateStacks.size(); ++k)
  {
    StateStack &f = mStateStacks[k];
    c.fStack = k;
    f.fFuncs.fCompareGL(f.entry(f.fTop), this, c);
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
    const char *mod   = mStateStacks[d.fStack].fCI->fName.Data();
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

void GLRnrDriver::check_stacks(A_Rnr* rnr, bool after)
{
  if (bValidateStacks && ! has_state_stack(rnr)) compare_stacks(rnr, after ? CW_AfterDraw : CW_AtDraw);
}

void GLRnrDriver::PushState(A_Rnr* rnr, ZGlass* mod)
{
  StateStack *s = bStacksActive ? find_state_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  if (bValidateStacks) note_stack_call(*s, "push", rnr);
  if (++s->fTop == (Int_t) s->fPushers.size())
  {
    construct_lenses(s->fEntries, s->fCI, s->fFuncs.fNLenses);
    s->fPushers.push_back(0);
    s->fContent.push_back(-1);
    s->fSet.push_back(0);
  }
  ZGlass **e = s->entry(s->fTop);
  s->fFuncs.fCopy(e, s->entry(s->fTop - 1));
  s->fFuncs.fApply(e, mod);
  s->fPushers[s->fTop] = mod;
  s->fContent[s->fTop] = -1;
  s->fSet[s->fTop]     = s->fSet[s->fTop - 1] | s->fFuncs.fGroups(mod);
  if (bValidateStacks) compare_stacks(rnr, CW_AfterPre);
}

void GLRnrDriver::ApplyUnscoped(A_Rnr* rnr, ZGlass* mod)
{
  StateStack *s = bStacksActive ? find_state_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  if (bValidateStacks) note_stack_call(*s, "draw", rnr);
  s->fFuncs.fApply(s->entry(s->fTop), mod);
  s->fContent[s->fTop] = -1;
  s->fSet[s->fTop]    |= s->fFuncs.fGroups(mod);
  if (bValidateStacks) compare_stacks(rnr, CW_AfterDraw);
}

void GLRnrDriver::PopState(A_Rnr* rnr, ZGlass* mod)
{
  StateStack *s = bStacksActive ? find_state_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  if (bValidateStacks) note_stack_call(*s, "pop", rnr);
  if (s->fTop == 0)
  {
    stack_warn(TString::Format("GLRnrDriver::PopState state stack of %s empty at the pop of %s.",
                              s->fCI->fName.Data(), mod->Identify().Data()));
    return;
  }
  // Crossed pairs (pre A, pre B, post A) pop the top anyway, as glPopAttrib did.
  if (s->fPushers[s->fTop] != mod)
  {
    stack_warn(TString::Format("GLRnrDriver::PopState state stack of %s: the pop of %s does not match its push.",
                              s->fCI->fName.Data(), mod->Identify().Data()));
  }
  --s->fTop;
  s->fFuncs.fToGL(s->entry(s->fTop), this);
  if (bValidateStacks) compare_stacks(rnr, CW_AfterPost);
}

void GLRnrDriver::UnwindStates()
{
  FlushBatch();
  // The pops of the images' GL_TEXTURE_BIT can give the units of the roles a texture back; unit 0 is read when a
  // batch begins.
  mTexStack.clear();
  mUnit0      = 0;
  bUnit0Known = false;
  for (int k = 0; k < Renderable::TR_N && mResourceCache; ++k) glBindTextureUnit(GLShaderNS::TextureUnit + k, 0);
  if ( ! bStacksActive) return;
  for (StateStack &f : mStateStacks)
  {
    f.fTop = 0;
    f.fFuncs.fToGL(f.entry(0), this);
  }
}

ZGlass* const* GLRnrDriver::StateTop(GledNS::ClassInfo* ci)
{
  StateStack *s = bStacksActive ? find_state_stack(ci) : 0;
  return s ? s->entry(s->fTop) : 0;
}

void GLRnrDriver::reset_stacks_to_base()
{
  for (StateStack &f : mStateStacks)
  {
    f.fTop = 0;
    f.fFuncs.fCopy(f.entry(0), f.fBase.data());
    f.fContent[0] = -1;
    f.fSet[0]     = 0;
  }
}

Int_t GLRnrDriver::CurrentRenderState()
{
  // Only what changed since the last call is made again: a stack's top entry that changed, the lights.
  if ( ! bStacksActive) return -1;
  bRenderStateUsed = true;
  const Int_t ns = mStateStacks.size();
  if ((Int_t) mRenderStateKey.size() != ns + 1)
  {
    mRenderStateKey.assign(ns + 1, -1);
    mRenderState   = -1;
    mRenderStateLightsAt = mLightsSerial - 1;
  }
  bool changed = mRenderState < 0;
  for (Int_t k = 0; k < ns; ++k)
  {
    StateStack &f = mStateStacks[k];
    Int_t     &id = f.fContent[f.fTop];
    if (id < 0)
    {
      mRenderStateBytes.clear();
      f.fFuncs.fContent(f.entry(f.fTop), mRenderStateBytes);
      id = f.fContentIds.emplace(mRenderStateBytes, f.fContentIds.size()).first->second;
    }
    if (mRenderStateKey[k] != id) { mRenderStateKey[k] = id; changed = true; }
  }
  if (mRenderStateLightsAt != mLightsSerial)
  {
    // By content: a lamp turned on again in another scope is the same lamp.
    mRenderStateLightsAt = mLightsSerial;
    GLShaderNS::ReadLamps(mRenderStateLamps, &mViewAtBegin, lamp_candidates());
    mRenderStateBytes.clear();
    for (const RnrLamp &l : mRenderStateLamps) AppendBytes(mRenderStateBytes, l);
    for (Int_t i = 0; i < mMaxClipPlanes && clip_planes_used(); ++i)
    {
      if ( ! glIsEnabled(GL_CLIP_PLANE0 + i)) continue;
      GLdouble eq[4];
      glGetClipPlane(GL_CLIP_PLANE0 + i, eq);
      AppendBytes(mRenderStateBytes, i, eq);
    }
    const Int_t id = mLightsIds.emplace(mRenderStateBytes, mLightsIds.size()).first->second;
    if (mRenderStateKey[ns] != id) { mRenderStateKey[ns] = id; changed = true; }
  }
  if (changed)
  {
    mRenderStateBytes.assign(reinterpret_cast<const char*>(mRenderStateKey.data()),
                             mRenderStateKey.size() * sizeof(Int_t));
    mRenderState = mRenderStateIds.emplace(mRenderStateBytes, mRenderStateIds.size()).first->second;
  }
  return mRenderState;
}

void GLRnrDriver::print_rnrmod_reads()
{
  RnrDriver::print_rnrmod_reads();
  print_stack_checks();
  print_counts();
}

/**************************************************************************/
// GLED_RNR_STATE_STATS: how often the render state changes between the draws that emit primitives
/**************************************************************************/

void GLRnrDriver::measure_draw(A_Rnr* rnr, bool after)
{
  if ( ! after)
  {
    // A display-list compile draws nothing; the query of a draw around it goes on.
    const Int_t rs = bInDLRebuild ? -1 : CurrentRenderState();
    if (rs < 0) { mDrawsOpen.push_back(-1); return; }
    if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
    if (rs >= (Int_t) mRenderStatePushers.size()) mRenderStatePushers.resize(rs + 1);
    if (mRenderStatePushers[rs].IsNull()) mRenderStatePushers[rs] = render_state_pushers();
    // What the serials of the lamps over-count: the render state's stack numbers with the lamps' renderers.
    mRenderStateBytes.assign(reinterpret_cast<const char*>(mRenderStateKey.data()),
                             (mRenderStateKey.size() - 1) * sizeof(Int_t));
    for (Int_t i = 0; i < mMaxLamps; ++i)      AppendBytes(mRenderStateBytes, mLamps[i]);
    for (Int_t i = 0; i < mMaxClipPlanes; ++i) AppendBytes(mRenderStateBytes, mClipPlanes[i]);
    const Int_t by_rnr = mRenderStateByRnrIds.emplace(mRenderStateBytes, mRenderStateByRnrIds.size()).first->second;
    const Int_t d = mDrawsMeasured.size();
    mDrawsMeasured.push_back({ rs, by_rnr, rnr->fImg->GetCI(), 0, true });
    mDrawsOpen.push_back(d);
    begin_draw_query(d);
    return;
  }
  if (mDrawsOpen.empty()) return;
  const Int_t d = mDrawsOpen.back();
  mDrawsOpen.pop_back();
  if (d < 0) return;
  if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
  // Queries of a target cannot nest: the draw this one was called in counts on in a new one.
  for (auto i = mDrawsOpen.rbegin(); i != mDrawsOpen.rend(); ++i)
    if (*i >= 0) { begin_draw_query(*i); break; }
}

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

void GLRnrDriver::begin_draw_query(Int_t draw)
{
  const GLuint q = next_query();
  glBeginQuery(GL_PRIMITIVES_GENERATED, q);
  mDrawQueries.push_back({ draw, q });
  bQueryOpen = true;
}

void GLRnrDriver::close_draw_queries()
{
  // Draws left open by a renderer that threw end here.
  if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
  mDrawsOpen.clear();
}

TString GLRnrDriver::render_state_pushers()
{
  // With the numbers of the render state's parts in brackets: an unscoped mod changes an entry, not its pusher.
  TString s;
  const Int_t ns = mStateStacks.size();
  for (Int_t k = 0; k < ns; ++k)
  {
    const StateStack &f = mStateStacks[k];
    ZGlass *p = f.fPushers[f.fTop];
    s += k ? ", " : "";
    s += f.fCI->fName + " ";
    s += p ? TString("'") + p->GetName() + "'" : TString("bottom");
    s += TString::Format(" [%d]", mRenderStateKey[k]);
  }
  Int_t nl = 0, nc = 0;
  for (Int_t i = 0; i < mMaxLamps; ++i)      if (mLamps[i])      ++nl;
  for (Int_t i = 0; i < mMaxClipPlanes; ++i) if (mClipPlanes[i]) ++nc;
  s += TString::Format(", lamps %d, clip planes %d [%d]", nl, nc, mRenderStateKey[ns]);
  return s;
}

void GLRnrDriver::end_state_stats_render()
{
  close_draw_queries();
  bMeasureDraws = false;
  for (auto &[d, q] : mDrawQueries)
  {
    GLuint n = 0;
    glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
    mDrawsMeasured[d].fPrims += n;
  }

  // Over the emitting draws in the order drawn: changes of the render state and distinct render states, the same for
  // the pair of render state and glass class, and the runs of equal pairs; the render states by lamp renderer; the
  // draws in place.
  std::vector<UInt_t> per_state(mRenderStatePushers.size(), 0), per_by_rnr(mRenderStateByRnrIds.size(), 0);
  std::vector<UInt_t> per_state_in(mRenderStatePushers.size(), 0);
  std::set<std::pair<Int_t, GledNS::ClassInfo*>> pairs;
  UInt_t n = 0, changes = 0, states = 0, changes2 = 0, runs = 0, run = 0, longest = 0, changes_r = 0, states_r = 0;
  UInt_t n_in = 0, changes_in = 0, states_in = 0;
  ULong64_t prims = 0;
  const MeasuredDraw *prev = 0, *prev_in = 0;
  for (const MeasuredDraw &m : mDrawsMeasured)
  {
    if (m.fPrims == 0) continue;
    ++n;
    prims += m.fPrims;
    if (per_state[m.fRenderState]++ == 0) ++states;
    if (per_by_rnr[m.fRenderStateByRnr]++ == 0) ++states_r;
    if (prev && prev->fRenderStateByRnr != m.fRenderStateByRnr) ++changes_r;
    if (m.bInPlace)
    {
      ++n_in;
      if (per_state_in[m.fRenderState]++ == 0) ++states_in;
      if (prev_in && prev_in->fRenderState != m.fRenderState) ++changes_in;
      prev_in = &m;
    }
    pairs.insert({ m.fRenderState, m.fCI });
    const bool same_state = prev && prev->fRenderState == m.fRenderState;
    const bool same_pair  = same_state && prev->fCI == m.fCI;
    if (prev && ! same_state) ++changes;
    if (prev && ! same_pair)  ++changes2;
    if (same_pair) { ++run; } else { ++runs; run = 1; }
    longest = std::max(longest, run);
    prev = &m;
  }
  const Double_t v[14] = { (Double_t) mDrawsMeasured.size(), (Double_t) n, (Double_t) prims, (Double_t) changes,
                           (Double_t) states, (Double_t) changes2, (Double_t) pairs.size(), (Double_t) runs,
                           (Double_t) longest, (Double_t) changes_r, (Double_t) states_r, (Double_t) n_in,
                           (Double_t) changes_in, (Double_t) states_in };
  for (int i = 0; i < 14; ++i) mStateStatsSums[i] += v[i];

  std::vector<Int_t> order(per_state.size());
  std::iota(order.begin(), order.end(), 0);
  const size_t ntop = std::min<size_t>(10, order.size());
  std::partial_sort(order.begin(), order.begin() + ntop, order.end(), [&](Int_t a, Int_t b)
                    { return per_state[a] != per_state[b] ? per_state[a] > per_state[b] : a < b; });
  mStateStatsTop.clear();
  for (size_t k = 0; k < ntop && per_state[order[k]] > 0; ++k)
    mStateStatsTop.push_back(TString::Format("%u draws: %s", per_state[order[k]],
                                             mRenderStatePushers[order[k]].Data()));

  std::map<GledNS::ClassInfo*, std::pair<UInt_t, ULong64_t>> per_class;
  for (const MeasuredDraw &m : mDrawsMeasured)
  {
    if (m.fPrims == 0) continue;
    auto &c = per_class[m.fCI];
    ++c.first;
    c.second += m.fPrims;
  }
  std::vector<std::pair<GledNS::ClassInfo*, std::pair<UInt_t, ULong64_t>>> classes(per_class.begin(), per_class.end());
  std::sort(classes.begin(), classes.end(), [](const auto& x, const auto& y)
            { return x.second.second != y.second.second ? x.second.second > y.second.second : x.first->fName < y.first->fName; });
  mStateStatsByClass.clear();
  for (const auto &c : classes)
    mStateStatsByClass.push_back(TString::Format("%-24s %5u draws %9llu primitives", c.first->fName.Data(),
                                                 c.second.first, (unsigned long long) c.second.second));

  if (++mStateStatsN == mStateStatsEvery)
  {
    const Double_t *s = mStateStatsSums;
    const Int_t     r = mStateStatsN;
    printf("GLRnrDriver state stats, driver %d, %d renders, per render: draw ops %.1f, emitting %.1f, "
           "primitives %.0f, render-state changes %.1f, render states %.1f, render-state-class changes %.1f, "
           "render-state-classes %.1f, runs %.1f, longest run %.1f; lamps by renderer: render-state changes %.1f, "
           "render states %.1f; in place: emitting %.1f, render-state changes %.1f, render states %.1f\n",
           mStateStatsId, r, s[0] / r, s[1] / r, s[2] / r, s[3] / r, s[4] / r, s[5] / r, s[6] / r, s[7] / r,
           s[8] / r, s[9] / r, s[10] / r, s[11] / r, s[12] / r, s[13] / r);
    mStateStatsN = 0;
    std::fill(mStateStatsSums, mStateStatsSums + 14, 0);
  }
}

void GLRnrDriver::print_state_stats_top()
{
  if (mStateStatsTop.empty()) return;
  printf("GLRnrDriver state stats, driver %d: the render states with the most emitting draws in the last render "
         "measured, with the mod on top of each state stack.\n", mStateStatsId);
  for (const TString &l : mStateStatsTop)
    printf("GLRnrDriver top-render-state %d %s\n", mStateStatsId, l.Data());
  for (const TString &l : mStateStatsByClass)
    printf("GLRnrDriver by-class %d %s\n", mStateStatsId, l.Data());
}

void GLRnrDriver::print_state_stats_at_exit()
{
  for (GLRnrDriver *d : state_stats_drivers()) d->print_state_stats_top();
}

/**************************************************************************/
// GLED_RNR_CENSUS: what became of each draw op, and what the old way emitted
/**************************************************************************/

Int_t GLRnrDriver::census_class(A_Rnr* rnr)
{
  GledNS::ClassInfo *ci = rnr && rnr->fImg ? rnr->fImg->GetCI() : 0;
  auto i = mCensusIdx.find(ci);
  if (i != mCensusIdx.end()) return i->second;
  CensusClass k;
  k.fCI = ci;
  if (ci)
  {
    int   st = 0;
    char *dm = abi::__cxa_demangle(typeid(*rnr).name(), 0, 0, &st);
    TString n(st == 0 && dm ? dm : typeid(*rnr).name());
    free(dm);
    if (n.BeginsWith("gled::")) n.Remove(0, 6);
    if (n != ci->fName + "_GL_Rnr") k.fRnrName = n;
  }
  mCensusIdx[ci] = mCensusClasses.size();
  mCensusClasses.push_back(k);
  return mCensusClasses.size() - 1;
}

void GLRnrDriver::census_suspend()
{
  // Query commands in a display-list compile would be compiled; the query open goes on, the list draws nothing.
  if (mCensusQuery < 0 || bInDLRebuild) return;
  glEndQuery(GL_PRIMITIVES_GENERATED);
  mCensusQuery = -1;
}

void GLRnrDriver::census_resume()
{
  // A draw op is measured from its old draw on: Fabricate draws renderables.
  if (mCensusQuery >= 0 || bInDLRebuild || mCensusFrames.empty()) return;
  CensusFrame &f = mCensusFrames.back();
  if (f.bListed || (f.fKind == CK_Draw && ! f.bOld)) return;
  if (f.fRec < 0)
  {
    f.fRec = mCensusRecs.size();
    mCensusRecs.push_back({ f.fClass, f.fKind == CK_Draw, 0 });
  }
  const GLuint q = next_query();
  glBeginQuery(GL_PRIMITIVES_GENERATED, q);
  mCensusQueries.push_back({ f.fRec, q });
  mCensusQuery = mCensusFrames.size() - 1;
}

void GLRnrDriver::census_push(A_Rnr* rnr, CensusKind_e kind)
{
  census_suspend();
  mCensusFrames.push_back({ census_class(rnr), -1, (UChar_t) kind, (UChar_t) CO_Taken, false, (bool) bInDLRebuild,
                            0, 0, 0 });
  census_resume();
}

void GLRnrDriver::census_pop()
{
  if (mCensusQuery == (Int_t) mCensusFrames.size() - 1) census_suspend();
  const CensusFrame f = mCensusFrames.back();
  mCensusFrames.pop_back();
  if (f.fKind == CK_Draw)
  {
    CensusCounts &c = mCensusClasses[f.fClass].fRender;
    ++c[CC_Draws];
    c[CC_Renderables] += f.fRenderables;
    c[CC_Transparent] += f.fTransparent;
    if (f.bListed)
    {
      ++c[CC_Listed];
    }
    else
    {
      switch (f.fOutcome)
      {
        case CO_Taken:      ++c[CC_Taken]; break;
        case CO_Fabricated: ++c[f.fFallbacks ? CC_Fallback : CC_Declined]; break;
        case CO_Without:    ++c[CC_Without]; break;
        case CO_Off:        ++c[CC_Off]; break;
      }
      if (f.bOld) ++c[CC_Old];
    }
    // A part that fell back in a draw taken is lost; a part drawn in a draw that fell back is drawn twice.
    if (f.fOutcome == CO_Taken ? f.fFallbacks > 0 : f.fRenderables > 0) ++c[CC_Mixed];
  }
  census_resume();
}

void GLRnrDriver::census_outcome(CensusOutcome_e o)
{
  CensusFrame &f = mCensusFrames.back();
  f.fOutcome = o;
  if (o == CO_Taken) return;
  f.bOld = true;
  census_resume();
}

void GLRnrDriver::census_begin_render()
{
  const Int_t asked = mCensusAsked.exchange(-1);
  if (asked >= 0) bCensusOn = asked;
  bCensus = false;
  if ( ! bCensusOn) return;
  if (bInPicking)
  {
    ++mCensusPicks[0];
    ++mCensusPicks[1];
    return;
  }
  if (mStateStatsEvery > 0 || ! GLEW_VERSION_3_0)
  {
    printf("GLRnrDriver GLED_RNR_CENSUS needs GL 3.0 for GL_PRIMITIVES_GENERATED, and GLED_RNR_STATE_STATS off, "
           "which uses the same queries; off.\n");
    bCensusOn = false;
    return;
  }
  bCensus        = true;
  mCensusFrames.clear();
  mCensusRecs.clear();
  mCensusQueries.clear();
  mCensusQuery   = -1;
  mQueryPoolUsed = 0;
  // What the pupil and the driver draw between the ops.
  census_push(0, CK_Mod);
}

void GLRnrDriver::census_end_render()
{
  if (bCensus)
  {
    while ( ! mCensusFrames.empty()) census_pop();
    bCensus = false;
    for (auto &[rec, q] : mCensusQueries)
    {
      GLuint n = 0;
      glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
      mCensusRecs[rec].fPrims += n;
    }
    ULong64_t prims = 0;
    for (const CensusRec &r : mCensusRecs)
    {
      CensusCounts &c = mCensusClasses[r.fClass].fRender;
      if (r.fPrims > 0) ++c[r.bOld ? CC_OldEmitting : CC_OtherEmitting];
      c[r.bOld ? CC_OldPrims : CC_OtherPrims] += r.fPrims;
      prims += r.fPrims;
    }
    for (CensusClass &k : mCensusClasses)
    {
      for (int i = 0; i < CC_N; ++i)
      {
        k.fWindow[i] += k.fRender[i];
        k.fAll[i]    += k.fRender[i];
      }
      k.fRender.fill(0);
    }
    ++mCensusRenders[0];
    ++mCensusRenders[1];
    for (int w = 0; w < 2; ++w)
    {
      mCensusItems[w]   += mRenderQueue.size();
      mCensusBatches[w] += mBatchesInRender;
    }
    if (prims == 0)
    {
      ++mCensusPure[0];
      ++mCensusPure[1];
    }
    if (mCensusEvery > 0 && mCensusRenders[0] >= (ULong64_t) mCensusEvery)
    {
      census_print(false);
      for (CensusClass &k : mCensusClasses) k.fWindow.fill(0);
      mCensusRenders[0] = mCensusPure[0] = mCensusPicks[0] = mCensusItems[0] = mCensusBatches[0] = 0;
    }
  }
  std::lock_guard<std::mutex> lock(census_mutex());
  for (const CensusClass &k : mCensusClasses) mCensusPub[k.fCI ? k.fCI->fName : TString(s_census_outside)] = k.fAll;
  mCensusPubTot[0] = mCensusRenders[1];
  mCensusPubTot[1] = mCensusPure[1];
  mCensusPubTot[2] = mCensusPicks[1];
  mCensusPubTot[3] = mCensusItems[1];
  mCensusPubTot[4] = mCensusBatches[1];
}

void GLRnrDriver::census_print(bool all)
{
  const int       w = all ? 1 : 0;
  const ULong64_t n = mCensusRenders[w];
  if (n == 0) return;
  const Double_t r = n;
  auto counts = [&](const CensusClass& k) -> const CensusCounts& { return all ? k.fAll : k.fWindow; };
  CensusCounts t {};
  for (const CensusClass &k : mCensusClasses)
    for (int i = 0; i < CC_N; ++i) t[i] += counts(k)[i];

  const char *what = all ? "census over all renders" : "census";
  printf("GLRnrDriver %s, driver %d, %llu renders, per render: draw ops %.1f, taken %.1f, renderables %.1f, in the "
         "transparent pass %.1f, fallback %.1f, declined %.1f, without Fabricate %.1f, path off %.1f, in a list "
         "compile %.1f, mixed %.1f; old draws %.1f, emitting %.1f, primitives %.0f; other ops emitting %.1f, "
         "primitives %.0f; render queue items %.1f in %.1f batches; pure renders %llu; pick renders "
         "not counted %llu\n", what, mCensusId,
         (unsigned long long) n,
         t[CC_Draws] / r, t[CC_Taken] / r, t[CC_Renderables] / r, t[CC_Transparent] / r, t[CC_Fallback] / r,
         t[CC_Declined] / r, t[CC_Without] / r, t[CC_Off] / r, t[CC_Listed] / r, t[CC_Mixed] / r, t[CC_Old] / r,
         t[CC_OldEmitting] / r, t[CC_OldPrims] / r, t[CC_OtherEmitting] / r, t[CC_OtherPrims] / r,
         mCensusItems[w] / r, mCensusBatches[w] / r,
         (unsigned long long) mCensusPure[w],
         (unsigned long long) mCensusPicks[w]);
  TString fallbacks;
  for (int i = 0; i < FR_N; ++i)
    if (t[CC_FallbackReason + i] > 0)
      fallbacks += TString::Format(" %s %.1f", s_fallback_names[i], t[CC_FallbackReason + i] / r);
  printf("GLRnrDriver %s fallbacks, driver %d, per render:%s\n", what, mCensusId,
         fallbacks.IsNull() ? " none" : fallbacks.Data());

  // By glass name, the code outside the ops first.
  std::vector<const CensusClass*> v;
  for (const CensusClass &k : mCensusClasses)
    if (std::any_of(counts(k).begin(), counts(k).end(), [](ULong64_t x) { return x > 0; })) v.push_back(&k);
  std::sort(v.begin(), v.end(), [](const CensusClass* a, const CensusClass* b)
            { return ! a->fCI ? b->fCI != 0 : b->fCI && a->fCI->fName < b->fCI->fName; });
  for (const CensusClass *k : v)
  {
    const CensusCounts &c = counts(*k);
    TString l = TString::Format("GLRnrDriver %s-class %d %-22s draws %6.1f taken %6.1f renderables %6.1f transparent "
                                "%5.1f fallback %6.1f declined %6.1f without %6.1f off %6.1f listed %5.1f old %6.1f "
                                "emitting %6.1f prims %8.0f other %5.1f prims %7.0f", all ? "census-all" : "census",
                                mCensusId, k->fCI ? k->fCI->fName.Data() : s_census_outside, c[CC_Draws] / r,
                                c[CC_Taken] / r, c[CC_Renderables] / r, c[CC_Transparent] / r, c[CC_Fallback] / r,
                                c[CC_Declined] / r, c[CC_Without] / r, c[CC_Off] / r, c[CC_Listed] / r, c[CC_Old] / r,
                                c[CC_OldEmitting] / r, c[CC_OldPrims] / r, c[CC_OtherEmitting] / r,
                                c[CC_OtherPrims] / r);
    if (c[CC_Mixed] > 0) l += TString::Format(" mixed %.1f", c[CC_Mixed] / r);
    bool by = false;
    for (int i = 0; i < FR_N; ++i)
    {
      if (c[CC_FallbackReason + i] == 0) continue;
      l += TString::Format("%s %s %.1f", by ? "" : " fallback-by", s_fallback_names[i], c[CC_FallbackReason + i] / r);
      by = true;
    }
    if ( ! k->fRnrName.IsNull()) l += " rnr " + k->fRnrName;
    printf("%s\n", l.Data());
  }
}

void GLRnrDriver::census_print_at_exit()
{
  for (GLRnrDriver *d : census_drivers()) d->census_print(true);
}

ULong64_t GLRnrDriver::CensusCount(const char* glass, const char* what)
{
  const TString w(what);
  const bool    all = ! glass || ! glass[0];
  Int_t col = -1;
  for (int i = 0; i < CC_FallbackReason; ++i) if (w == s_census_cols[i]) col = i;
  for (int i = 0; i < FR_N; ++i)       if (w == s_fallback_names[i]) col = CC_FallbackReason + i;
  std::lock_guard<std::mutex> lock(census_mutex());
  const char *tots[5] = { "renders", "pure", "picks", "items", "batches" };
  for (int i = 0; i < 5 && all; ++i)
    if (w == tots[i]) return mCensusPubTot[i];
  if (col < 0)
  {
    printf("GLRnrDriver::CensusCount no count '%s'.\n", what);
    return 0;
  }
  ULong64_t n = 0;
  for (auto &[g, c] : mCensusPub)
    if (all || g == glass) n += c[col];
  return n;
}

void GLRnrDriver::print_stack_checks()
{
  printf("RnrDriver state checks in %u renders: %llu at draws, %llu after calls; differences: mod.group, "
         "at a draw, after a call or at the bottom, glass, member, count.\n", mRnrCount,
         (unsigned long long) mStateDrawChecks, (unsigned long long) mStateCallChecks);
  for (auto &[k, n] : mStateDiffs)
    printf("RnrDriver state-diff %s %llu\n", k.Data(), (unsigned long long) n);
  printf("RnrDriver state calls: mod, call, via, depth of its stack, other classes in a scope, count.\n");
  for (auto &[k, n] : mStateCalls)
    printf("RnrDriver state-call %s %llu\n", k.Data(), (unsigned long long) n);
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

using namespace GLShaderNS;

namespace
{
  // The buffers of a mesh, uploaded again when its stamp moved.
  const GLMesh& store_mesh(GLResourceCache& store, const REveRenderData* rd, TimeStamp_t stamp, ULong64_t& uploads)
  {
    auto mi = store.fMeshes.find(rd);
    if (mi != store.fMeshes.end() && mi->second.fStamp == stamp) return mi->second;
    if (mi == store.fMeshes.end())
      mi = store.fMeshes.emplace(rd, GLMesh()).first;
    else
      Delete(mi->second);
    mi->second        = Upload(*rd);
    mi->second.fStamp = stamp;
    ++uploads;
    return mi->second;
  }

  // The primitive of a mesh: its index entry's, or without one its entry pos's.
  REveRenderData::EPrim mesh_prim(const REveRenderData& rd)
  {
    for (const REveRenderData::Entry &e : rd.RefEntries())
      if (e.GetRole() == REveRenderData::ERole::kIndex) return e.GetPrim();
    const REveRenderData::Entry *pos = rd.Find("pos");
    return pos ? pos->GetPrim() : REveRenderData::EPrim::kNone;
  }

  // As GLShaderNS draws a mesh: faces unless it names points or lines.
  bool draws_faces(const REveRenderData& rd)
  {
    typedef REveRenderData::EPrim P;
    const P p = mesh_prim(rd);
    return p != P::kPoints && p != P::kLines && p != P::kLineStrip && p != P::kLineLoop;
  }

  // Validation: the bytes of a mesh's entries, to see a mesh change while an instanced draw names it.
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

  // Validation: hashes the mesh and the bytes of the ranges drawn, to see whether they change before the draw.
  ULong64_t item_hash(const REveRenderData& mesh, const UInt_t* ranges, Int_t n_ranges)
  {
    ULong64_t      h = mesh_hash(mesh);
    const UChar_t *p = reinterpret_cast<const UChar_t*>(ranges);
    for (size_t i = 0; p && i < 2 * sizeof(UInt_t) * n_ranges; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
  }

  const REveRenderData* stroke_patch(GLResourceCache& store, Int_t along, Int_t around)
  {
    auto pi = store.fPatches.find({ along, around });
    if (pi == store.fPatches.end())
    {
      pi = store.fPatches.try_emplace({ along, around }, "stroke patch").first;
      MakeStrokePatch(pi->second, along, around);
    }
    return &pi->second;
  }
}

const RnrRenderState* GLRnrDriver::RenderStateOf(Int_t rs)
{
  if (rs < 0 || rs >= (Int_t) mRenderStates.size() || mRenderStates[rs].fRender != mRnrCount) return 0;
  return &mRenderStates[rs].fState;
}

GLRnrDriver::RenderState& GLRnrDriver::render_state(Int_t rs)
{
  // The values at the render state's first renderable in this render: the later ones have equal stack tops and lamps.
  while ((Int_t) mRenderStates.size() <= rs) mRenderStates.emplace_back();
  RenderState &L = mRenderStates[rs];
  if (L.fRender == mRnrCount) return L;
  L.fRender = mRnrCount;

  RnrRenderState &st = L.fState;
  for (Int_t k = st.fStackTops.size(); k < (Int_t) mStateStacks.size(); ++k)
  {
    st.fStackTops.push_back({ mStateStacks[k].fCI, {} });
    construct_lenses(st.fStackTops.back().fLenses, mStateStacks[k].fCI, mStateStacks[k].fFuncs.fNLenses);
  }
  for (Int_t k = 0; k < (Int_t) mStateStacks.size(); ++k)
  {
    StateStack &f = mStateStacks[k];
    f.fFuncs.fCopy(st.fStackTops[k].fLenses.data(), f.entry(f.fTop));
  }
  st.fLamps = mRenderStateLamps;

  ZGlass* const *bl  = st.Lenses(ZGlBlending::GlassInfo());
  ZGlass* const *lm  = st.Lenses(ZGlLightModel::GlassInfo());
  ZGlass* const *mat = st.Lenses(ZGlMaterial::GlassInfo());
  st.fTracked[0] = st.fTracked[1] = 0;
  if (mat) TrackedColours(mat, st.fTracked);
  L.fFallback = -1;
  L.bUnfilled = L.bUnfilledOpen = false;
  L.bOpaque   = false;
  if ( ! bl || ! lm || ! mat)
  {
    L.fFallback = FR_NoStack;
    return L;
  }
  const ZGlBlending   &blend = *static_cast<ZGlBlending*>(bl[0]);
  const ZGlLightModel &limo  = *static_cast<ZGlLightModel*>(lm[0]);
  PipelineState ps;
  GetPipelineState(blend, limo, ps);
  // Polygon mode acts on faces only: draws of faces fall back.
  L.bUnfilled     = ps.UnfilledFacesShow();
  L.bUnfilledOpen = ps.UnfilledFacesShow(true);
  L.fPS           = ps;
  if (blend.GetFogOp() == ZRnrModBase::O_On)      L.fFallback = FR_Fog;
  // Only GL holds a frozen colour, and the draws of another render state can change it.
  else if (HasFrozenColour(mat))                  L.fFallback = FR_FrozenColour;
  L.bFlat = limo.GetShadeModel() == GL_FLAT;
  L.bOpaque = ! ps.fBlend && ps.fDepthTest && ps.fDepthWrite && (ps.fDepthFunc == GL_LESS || ps.fDepthFunc == GL_LEQUAL);
  return L;
}

bool GLRnrDriver::count_fallback(Int_t reason)
{
  ++mFallbacks[reason];
  if (bCensus)
  {
    CensusFrame &f = mCensusFrames.back();
    ++f.fFallbacks;
    ++mCensusClasses[f.fClass].fRender[CC_FallbackReason + reason];
  }
  return false;
}

void GLRnrDriver::begin_batch()
{
  if (mBatchRender != mRnrCount)
  {
    // A pupil's context can be made anew, as when it goes full screen; the buffers are in the share group.
    if (mVAO == 0 || ! glIsVertexArray(mVAO))
    {
      glCreateVertexArrays(1, &mVAO);
      StrokeFormat(mVAO);
      mBoundMesh  = mBoundPoints = 0;
      mVAOAttribs = 0;
    }
    if (mUBO[0] == 0)
    {
      const size_t sizes[5] = { sizeof(BlockRender), sizeof(BlockPerDraw), sizeof(BlockGlass), sizeof(BlockTexture),
                                sizeof(BlockRender) };
      glCreateBuffers(5, mUBO);
      for (int i = 0; i < 5; ++i) glNamedBufferData(mUBO[i], sizes[i], 0, GL_DYNAMIC_DRAW);
      const BlockGlass bg {};
      glNamedBufferSubData(mUBO[2], 0, sizeof(bg), &bg);
    }
    ++mCounts[RC_Renders];
    mBatchRender = mRnrCount;
    std::fill(mRenderProj.Array(), mRenderProj.Array() + 16, 0.0);
    std::fill(mSkyProj.Array(), mSkyProj.Array() + 16, 0.0);
    if (mInstancingGL < 0)
    {
      GLint n = 0;
      glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &n);
      // The instanced program asks for the extension, also under GL 4.6.
      mInstancingGL = n > 0 && GLEW_ARB_shader_draw_parameters;
      if ( ! mInstancingGL)
        printf("GLRnrDriver instancing needs a shader storage block in the vertex stage and "
               "GL_ARB_shader_draw_parameters; not here.\n");
    }
  }
  // A mod can set the projection, as ZGlPerspective does; it is not BatchSafe, so a batch follows it.
  glGetDoublev(GL_PROJECTION_MATRIX, mBatchProj.Array());
  bBatchOpen = true;
}

void GLRnrDriver::bind_batch()
{
  if (std::memcmp(mBatchProj.Array(), mRenderProj.Array(), 16 * sizeof(Double_t)) != 0)
  {
    BlockRender br {};
    RenderBlock(mBatchProj, mRenderView, br);
    glNamedBufferSubData(mUBO[0], 0, sizeof(br), &br);
    mRenderProj = mBatchProj;
    ++mCounts[RC_RenderUploads];
  }
  glBindVertexArray(mVAO);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, mUBO[0]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_PerDraw, mUBO[1]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Glass,   mUBO[2]);
  if (mUniformRing) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, InstanceBinding, mUniformRing);
  bBaseWidths  = false;
  bColNegative = false;
  // The flush bound 0 on the units it used; a glPopAttrib since restored what was bound before, 0 as well.
  std::fill(mUnitName, mUnitName + Renderable::TR_N, 0);
  mUnitsUsed   = 0;
  // The vertex array keeps the mesh and a stroke's points bound in it; nothing else binds it.
  mBoundProgram     = 0;
  mBoundRenderState = -1;
  bBatchBound       = true;
}

void GLRnrDriver::base_widths()
{
  if (bBaseWidths) return;
  glGetFloatv(GL_LINE_WIDTH, &mBaseLineWidth);
  glGetFloatv(GL_POINT_SIZE, &mBasePointSize);
  bBaseWidths = true;
}

UInt_t GLRnrDriver::lamp_candidates()
{
  UInt_t c = 1;
  for (Int_t l = 0; l < mMaxLamps; ++l)
    if (mLamps[l]) c |= 1u << l;
  if (bValidation)
  {
    for (Int_t l = 0; l < 8; ++l)
    {
      if ((c & (1u << l)) || ! glIsEnabled(GL_LIGHT0 + l)) continue;
      const TString msg = TString::Format("GLRnrDriver::lamp_candidates GL_LIGHT%d is on without GetLamp; the set "
                                          "of lamps differs from GL.", l);
      if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
    }
  }
  return c;
}

bool GLRnrDriver::clip_planes_used()
{
  const bool used = mClipRender == mRnrCount;
  if (bValidation && ! used)
  {
    for (Int_t i = 0; i < 8; ++i)
    {
      if ( ! glIsEnabled(GL_CLIP_PLANE0 + i)) continue;
      const TString msg = TString::Format("GLRnrDriver::clip_planes_used GL_CLIP_PLANE%d is on without "
                                          "GetClipPlane; the set of clip planes differs from GL.", i);
      if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
    }
  }
  return used;
}

void GLRnrDriver::flush_batch()
{
  post_segment(false);
  // The census does not count the batch's renderables as draws of the old way.
  if (bCensus) census_suspend();
  draw_batch();
  if (bCensus) census_resume();
  bBatchOpen = false;
  ++mCounts[RC_Flushes];
}

void GLRnrDriver::draw_batch()
{
  const Int_t first = mQueueFlushed, n = mRenderQueue.size();
  mQueueFlushed = n;
  // A traversal that throws ends with its batch undrawn. An item that fell back was drawn by its renderer and went to
  // a receiver at once; an item of the transparent pass waits for FlushTransparent.
  auto here  = [this](Int_t i) { return ! mRenderQueue[i].bFallback && mRenderQueue[i].fPass == TP_None; };
  Int_t drawn = 0;
  for (Int_t i = first; i < n; ++i) drawn += here(i);
  if (drawn == 0 || std::uncaught_exceptions() > 0) return;
  bind_batch();
  mPipelineStatesChecked.clear();
  ++mBatchesInRender;
  for (Int_t i = first; i < n; ++i)
    if (here(i)) draw_item(mRenderQueue[i], (*mDrawCommands)[i]);
  flush_instanced();
  unbind_batch();
}

void GLRnrDriver::unbind_batch()
{
  // Texture bindings are attribute state: the old way's pushes are not to keep the new path's names.
  for (int k = 0; k < Renderable::TR_N; ++k)
    if (mUnitsUsed & (1u << k)) glBindTextureUnit(TextureUnit + k, 0);
  mUnitsUsed = 0;
  std::fill(mUnitName, mUnitName + Renderable::TR_N, 0);
  // The old way draws with no program and the default vertex array; the buffer bindings, which it does not read,
  // stay, and the next batch binds them again.
  glUseProgram(0);
  glBindVertexArray(0);
  // The colour gluSphere would have left in a material that colour material tracks.
  if (bLastColour)
  {
    glPushAttrib(GL_CURRENT_BIT);
    glColor4fv(mLastColour);
    glPopAttrib();
    bLastColour = false;
  }
  bBatchBound = false;
}

void GLRnrDriver::set_world_transform(Renderable& rable, Int_t rs, bool fade, bool global_set)
{
  rable.fRenderState = rs;
  if ( ! global_set) rable.fGlobal = rable.fPlace == Renderable::P_Sky ? rable.fLocal : ToGCS() * rable.fLocal;
  if ( ! fade) return;
  const ZGlColorFader &fader = ColorFader();
  const ZColor        &fac   = fader.RefColorFac();
  rable.fColor.rgba(rable.fColor.r() * fac.r(), rable.fColor.g() * fac.g(), rable.fColor.b() * fac.b(),
                  rable.fColor.a() * fac.a());
  rable.fLineWidth *= fader.GetLineWidthFac();
  rable.fPointSize *= fader.GetPointSizeFac();
}

void GLRnrDriver::begin_receiver()
{
  mReceiver = s_next_receiver.exchange(0);
  if ( ! mReceiver) return;
  // The frustum's axis is taken as the view's: the offset frustum of a tile or of a stereo eye is not kept.
  const ZTrans &P = mProjAtBegin;
  RnrView v;
  v.fView   = mViewAtBegin;
  v.fAspect = P.CM(1,1) / P.CM(0,0);
  if (P.CM(3,2) != 0)
  {
    v.fZFov  = 2 * TMath::RadToDeg() * std::atan(1 / P.CM(1,1));
    v.fZSize = 0;
    v.fNear  = P.CM(2,3) / (P.CM(2,2) - 1);
    v.fFar   = P.CM(2,3) / (P.CM(2,2) + 1);
  }
  else
  {
    v.fZFov  = 0;
    v.fZSize = 2 / P.CM(1,1);
    v.fNear  = (P.CM(2,3) + 1) / P.CM(2,2);
    v.fFar   = (P.CM(2,3) - 1) / P.CM(2,2);
  }
  v.fWidth  = mWidth;
  v.fHeight = mHeight;
  GLfloat c[4];
  glGetFloatv(GL_COLOR_CLEAR_VALUE, c);
  v.fBackground.rgba(c[0], c[1], c[2], c[3]);
  mReceiver->BeginRender(v);
}

bool GLRnrDriver::fall_back(Renderable* const* parts, Int_t n, Int_t reason)
{
  if (mReceiver && ! bInDLRebuild)
  {
    const Int_t rs = CurrentRenderState();
    for (Int_t i = 0; rs >= 0 && i < n; ++i)
    {
      // Places a copy, so that the renderer's renderable stays as the renderer made it.
      Renderable r(*parts[i]);
      set_world_transform(r, rs, r.fKind == Renderable::K_Stroke || ! r.fMesh->Find("col"));
      mRenderQueue.push_back({ r, true, -1 });
      mDrawCommands->emplace_back();
      feed_receiver(mRenderQueue.back().fRenderable);
    }
  }
  return reason >= 0 ? count_fallback(reason) : false;
}

void GLRnrDriver::feed_receiver(const Renderable& rable)
{
  // Points of no size of their own are drawn at GL's point size, which the receiver gets in their place.
  if (rable.fPointSize <= 0 && rable.fKind != Renderable::K_Stroke &&
      mesh_prim(*rable.fMesh) == REveRenderData::EPrim::kPoints)
  {
    Renderable r(rable);
    glGetFloatv(GL_POINT_SIZE, &r.fPointSize);
    mReceiver->ReceiveRenderable(r, render_state(r.fRenderState).fState);
    return;
  }
  mReceiver->ReceiveRenderable(rable, render_state(rable.fRenderState).fState);
}

namespace
{
  // Sets a draw's own state, or a sky's fixed one, before the draw and restores GL after it. A sky has no depth
  // test or writes, both faces filled, no culling or blending, and depth clamped.
  struct DrawState
  {
    bool fOn;
    DrawState(const Renderable& rable) : fOn(rable.fPlace == Renderable::P_Sky || rable.OwnState())
    {
      if ( ! fOn) return;
      glPushAttrib(GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT | GL_POLYGON_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
      if (rable.fPlace == Renderable::P_Sky)
      {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glEnable(GL_DEPTH_CLAMP);
        return;
      }
      if (rable.fCull == Renderable::C_None) glDisable(GL_CULL_FACE);
      if (rable.fCull == Renderable::C_Back || rable.fCull == Renderable::C_Front)
      {
        glEnable(GL_CULL_FACE);
        glCullFace(rable.fCull == Renderable::C_Back ? GL_BACK : GL_FRONT);
      }
      if (rable.fBlend == Renderable::B_Off) glDisable(GL_BLEND);
      if (rable.fBlend == Renderable::B_Alpha)
      {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBlendEquation(GL_FUNC_ADD);
      }
      if (rable.fDepthWrite != Renderable::D_RenderState) glDepthMask(rable.fDepthWrite == Renderable::D_On);
      if (rable.bFilled) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
      if (rable.fStippleFactor > 0)
      {
        glLineStipple(rable.fStippleFactor, rable.fStipplePattern);
        glEnable(GL_LINE_STIPPLE);
      }
    }
    ~DrawState() { if (fOn) glPopAttrib(); }
  };

  // Replaces the render state's pipeline state with a draw's own state, or with a sky's fixed state, as DrawState
  // sets them.
  void own_state(GLShaderNS::PipelineState& ps, const Renderable& rable)
  {
    if (rable.fPlace == Renderable::P_Sky)
    {
      ps.fDepthTest  = ps.fDepthWrite = ps.fCull = ps.fBlend = false;
      ps.fFrontMode  = ps.fBackMode = GL_FILL;
      ps.fDepthClamp = true;
      return;
    }
    if (rable.fCull == Renderable::C_None) ps.fCull = false;
    if (rable.fCull == Renderable::C_Back || rable.fCull == Renderable::C_Front)
    {
      ps.fCull     = true;
      ps.fCullMode = rable.fCull == Renderable::C_Back ? GL_BACK : GL_FRONT;
    }
    if (rable.fBlend == Renderable::B_Off) ps.fBlend = false;
    if (rable.fBlend == Renderable::B_Alpha)
    {
      ps.fBlend    = true;
      ps.fBlendSrc = GL_SRC_ALPHA;
      ps.fBlendDst = GL_ONE_MINUS_SRC_ALPHA;
      ps.fBlendEq  = GL_FUNC_ADD;
    }
    if (rable.fDepthWrite != Renderable::D_RenderState) ps.fDepthWrite = rable.fDepthWrite == Renderable::D_On;
    if (rable.bFilled) ps.fFrontMode = ps.fBackMode = GL_FILL;
    if (rable.fStippleFactor > 0)
    {
      ps.fStippleFactor  = rable.fStippleFactor;
      ps.fStipplePattern = rable.fStipplePattern;
    }
  }

  // Whether faces in line or point mode can show, with the draw's own state replacing the render state's.
  bool own_unfilled(GLShaderNS::PipelineState ps, const Renderable& rable)
  {
    own_state(ps, rable);
    return ps.UnfilledFacesShow(rable.bOpen);
  }

  // Bits: flat 1, a colour per vertex 2, unlit 4, instanced 8, textured 16; an instanced program takes both colours
  // without bit 2. 0 when it does not build.
  GLuint program_variant(GLResourceCache& store, bool stroke, int variant)
  {
    GLuint &prog = store.fPrograms[stroke][variant];
    if ( ! prog && ! store.fFailed[stroke][variant])
    {
      prog = BuildProgram(variant & 1, false, "", stroke ? Renderable::K_Stroke : Renderable::K_LitTriangles,
                          (variant & 2) != 0, (variant & 4) != 0, (variant & 8) != 0, (variant & 16) != 0);
      store.fFailed[stroke][variant] = prog == 0;
    }
    return prog;
  }
}

bool GLRnrDriver::SubmitRenderable(Renderable& rable)
{
  Renderable *p = &rable;
  return SubmitRenderables(&p, 1);
}

bool GLRnrDriver::SubmitRenderables(Renderable* const* parts, Int_t n)
{
  if (n <= 0) return false;
  if ( ! bRenderablesOn) return fall_back(parts, n, -1);
  if (bInPicking)        return fall_back(parts, n, FR_Picking);
  if (bInDLRebuild)      return fall_back(parts, n, FR_DisplayList);
  if (mGL45 < 0) mGL45 = HasGL45("GLRnrDriver renderable draws");
  if ( ! mGL45) return fall_back(parts, n, FR_NoShader);
  const Int_t rs = CurrentRenderState();
  if (rs < 0) return fall_back(parts, n, FR_NoStack);
  RenderState &L = render_state(rs);
  if (L.fFallback >= 0) return fall_back(parts, n, L.fFallback);

  if ( ! mResourceCache)
  {
    mResourceCache = &resource_caches()[mEye];
    ++mResourceCache->fDrivers;
  }
  // The transparent pass draws without depth writes, unless a blending in scope set them.
  const UChar_t pass      = mOpPass;
  const bool    depth_off = pass != TP_None &&
                            ! (mStateStacks[mBlendStack].fSet[mStateStacks[mBlendStack].fTop] &
                               ZGlBlending_GL_Rnr::G_DepthMask);
  // Every part is checked before any is drawn: a draw is drawn whole, or by Draw.
  std::vector<GLDrawPart> &P = *mDrawParts;
  P.resize(n);
  for (Int_t i = 0; i < n; ++i)
  {
    const int reason = check_part(*parts[i], L, P[i], depth_off);
    if (reason >= 0) return fall_back(parts, n, reason);
  }
  // What GL holds outside the render state can change only in an op that is not BatchSafe, which flushes.
  if ( ! bBatchOpen)
  {
    bool tex_2d = false;
    const int reason = GLFallbackReason(clip_planes_used(), &tex_2d);
    if (reason >= 0) return fall_back(parts, n, FR_PolygonMode + reason);
    // A mod that loads the model-view, as ZGlPerspective does, places what is below it apart from the position stack.
    if ( ! modelview_is_pm_stack()) return fall_back(parts, n, FR_ModelView);
    begin_batch_unit0(tex_2d);
  }
  // GL 1 must apply the draw's own texture, or none: a texture in scope over a subtree stays the old way's.
  if ( ! bUnit0Known) return fall_back(parts, n, FR_Texture);
  for (Int_t i = 0; i < n; ++i)
    if (mUnit0 != P[i].fOwn) return fall_back(parts, n, FR_TexScope);
  post_segment(false);
  if ( ! bBatchOpen) begin_batch();
  for (Int_t i = 0; i < n; ++i)
  {
    list_part(*parts[i], rs, L.bOpaque, P[i], pass, depth_off);
    if (mReceiver) feed_receiver(mRenderQueue.back().fRenderable);
  }
  // Flushes at once, so that the state-change statistics count each op's own draws.
  if (bMeasureDraws) flush_batch();
  post_segment(true);
  return true;
}

namespace
{
  // Two floats for every vertex of pos.
  bool uv_per_vertex(const REveRenderData& rd)
  {
    const REveRenderData::Entry *uv = rd.Find("uv"), *pos = rd.Find("pos");
    return uv && pos && uv->GetType() == REveRenderData::EType::kF32 && uv->GetItemSize() == 2 && uv->Count() > 0 &&
           uv->Count() == pos->Count();
  }
}

int GLRnrDriver::check_part(Renderable& rable, const RenderState& L, GLDrawPart& p, bool depth_off)
{
  p.bStroke = rable.fKind == Renderable::K_Stroke;
  if (p.bStroke && (rable.fAlong < 1 || rable.fAround < 1)) return FR_NoSteps;
  // A sky fills its faces itself.
  const bool sky = rable.fPlace == Renderable::P_Sky;
  PipelineState ps = L.fPS;
  if (depth_off) ps.fDepthWrite = false;
  const bool unfilled = rable.OwnState() ? own_unfilled(ps, rable) : depth_off ? ps.UnfilledFacesShow(rable.bOpen) :
                        rable.bOpen ? L.bUnfilledOpen : L.bUnfilled;
  if (unfilled && ! sky && (p.bStroke || draws_faces(*rable.fMesh))) return FR_PolygonMode;
  // A colour per vertex takes the place of the draw's colour. The bound mesh was looked at when it was bound.
  p.bColours = ! p.bStroke && (bBatchOpen && rable.fMesh == mBoundMesh && rable.fMeshStamp == mBoundMeshStamp ?
                               bBoundColours : rable.fMesh->Find("col") != 0);
  // The colour texture; one without a name draws untextured, as GL 1 with GL_TEXTURE_2D off.
  p.fOwn = rable.fTex[Renderable::TR_Color];
  if (p.fOwn && p.fOwn->fName == 0) p.fOwn = 0;
  if (p.fOwn)
  {
    // A stroke's points carry U and V.
    if ( ! p.bStroke && ! uv_per_vertex(*rable.fMesh)) return FR_TexNoUV;
    if (p.fOwn->fEnv == RnrTexture::E_Decal && ! p.fOwn->DecalDefined()) return FR_TexDecal;
  }
  const bool flat = rable.fShade == Renderable::S_RenderState ? L.bFlat : rable.fShade == Renderable::S_Flat;
  p.fVariant = (flat ? 1 : 0) | (p.bColours ? 2 : 0) | (rable.bUnlit ? 4 : 0) | (p.fOwn ? 16 : 0);
  if ( ! program_variant(*mResourceCache, p.bStroke, p.fVariant)) return FR_NoShader;
  // The normal matrix inverts the model, which a scale or a size of zero makes singular. A sky keeps its local
  // transform as the model, without the origin.
  p.fPerDraw = BlockPerDraw {};
  // The global transform is computed once here; list_part's set_world_transform takes it from rable.
  rable.fGlobal = sky ? rable.fLocal : ToGCS() * rable.fLocal;
  ZTrans model = rable.fGlobal;
  if ( ! sky)
    for (int i = 0; i < 3; ++i) model.CM(i,3) -= mCameraOrigin[i];
  if ( ! PerDrawBlock(model, rable.fColor, ZColor(1, 1, 1, 1), p.fPerDraw)) return FR_Singular;
  if (bValidation && ! sky)
  {
    // Compares the view with the origin times the model with the model-view computed as one product.
    const ZTrans a = mRenderView * model, b = mViewAtBegin * rable.fGlobal;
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
  return -1;
}

void GLRnrDriver::list_part(Renderable& rable, Int_t rs, bool opaque, GLDrawPart& p, UChar_t pass, bool depth_off)
{
  GLDrawCommand r {};
  r.fMeasured = -1;
  if (p.fOwn)
  {
    r.fTex.fName[Renderable::TR_Color] = p.fOwn->fName;
    TextureBlock(*p.fOwn, rable.fUVScale, rable.fUVOffset, r.fTex.fBlock);
    if (bValidation)
    {
      check_unit0("SubmitRenderable");
      check_texels(*p.fOwn);
    }
  }
  set_world_transform(rable, rs, ! p.bColours, true);
  BlockPerDraw &bd = p.fPerDraw;
  bd.fColor[0] = rable.fColor.r();
  bd.fColor[1] = rable.fColor.g();
  bd.fColor[2] = rable.fColor.b();
  bd.fColor[3] = rable.fColor.a();
  if (bValidation && ! modelview_is_pm_stack())
  {
    const TString msg = TString::Format("GLRnrDriver::SubmitRenderable model-view differs from GL at %s.",
                                        rable.fRnr->fImg->fLens->Identify().Data());
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  if (bValidation && rable.fStippleFactor == 0 && glIsEnabled(GL_LINE_STIPPLE))
  {
    const TString msg = TString::Format("GLRnrDriver::SubmitRenderable line stipple differs from GL at %s.",
                                        rable.fRnr->fImg->fLens->Identify().Data());
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  ++mCounts[RC_Drawn];
  if (bCensus) ++mCensusFrames.back().fRenderables;
  r.fPart   = p;
  r.bOpaque = opaque && pass == TP_None;
  r.fHash   = bValidation ? item_hash(*rable.fMesh, rable.fRanges, rable.fNRanges) : 0;
  if (pass != TP_None)
  {
    // GL's widths as the state stack has them, which validation confirms at each draw.
    const ZGlBlending   &b = *static_cast<ZGlBlending*>(
                               mStateStacks[mBlendStack].entry(mStateStacks[mBlendStack].fTop)[0]);
    const ZGlColorFader &f = PeekColorFader();
    r.fLineWidth = b.GetLineWidth() * f.GetLineWidthFac();
    r.fPointSize = b.GetPointSize() * f.GetPointSizeFac();
    if (bMeasureDraws && ! mDrawsOpen.empty()) r.fMeasured = mDrawsOpen.back();
    ++mTransparentCount;
    if (bCensus) ++mCensusFrames.back().fTransparent;
  }
  mRenderQueue.push_back({ rable, false, pipeline_state(rable, mRenderStates[rs], depth_off) });
  RnrRenderItem &it = mRenderQueue.back();
  if (rable.fRanges)
  {
    it.fRangesAt = mQueueRanges.size();
    mQueueRanges.insert(mQueueRanges.end(), rable.fRanges, rable.fRanges + 2 * rable.fNRanges);
  }
  it.fPass = pass;
  if (pass != TP_None) std::copy(mOpPoint, mOpPoint + 3, it.fPoint);
  mDrawCommands->push_back(r);
}

Int_t GLRnrDriver::pipeline_state(const Renderable& rable, const RenderState& L, bool depth_off)
{
  // The key packs a sky in bit 0, the stipple pattern in bits 1 to 16 and its factor in 17 to 25, and filled faces in
  // bit 26. The draw's own depth writes, blending and culling take two bits each from bit 27, the transparent pass's
  // depth writes off bit 33; the render state starts at 34.
  const bool      sky = rable.fPlace == Renderable::P_Sky;
  const ULong64_t fac = rable.fStippleFactor > 0 ? std::min(rable.fStippleFactor, 256) : 0;
  const ULong64_t own = sky ? 1 : (fac ? (ULong64_t) rable.fStipplePattern << 1 : 0) | fac << 17 |
                                  (ULong64_t) rable.bFilled << 26 | (ULong64_t) rable.fDepthWrite << 27 |
                                  (ULong64_t) rable.fBlend << 29 | (ULong64_t) rable.fCull << 31;
  const ULong64_t key = (ULong64_t) rable.fRenderState << 34 | (ULong64_t) depth_off << 33 | own;
  auto [i, fresh] = mPipelineStateIds.try_emplace(key);
  if ( ! fresh && i->second.fRender == mRnrCount) return i->second.fId;
  GLShaderNS::PipelineState ps = L.fPS;
  if (depth_off) ps.fDepthWrite = false;
  own_state(ps, rable);
  mPipelineStates.push_back(ps);
  i->second = PipelineStateId { mRnrCount, (Int_t) mPipelineStates.size() - 1 };
  return i->second.fId;
}

void GLRnrDriver::check_pipeline_state(const Renderable& rable, Int_t key)
{
  // Compares GL's state at the draw with the pipeline state, once for each in a batch.
  if (key < 0 ||
      std::find(mPipelineStatesChecked.begin(), mPipelineStatesChecked.end(), key) != mPipelineStatesChecked.end())
    return;
  mPipelineStatesChecked.push_back(key);
  const GLShaderNS::PipelineState &k = mPipelineStates[key];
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
  if (d.IsNull()) return;
  const TString msg = TString::Format("GLRnrDriver::check_pipeline_state the pipeline state of %s differs from GL "
                                      "in:%s.",
                                      glass_name(rable.fRnr), d.Data());
  if (mWarned.insert(msg).second) printf("%s At %s.\n", msg.Data(), lens_id(rable.fRnr).Data());
}

void GLRnrDriver::draw_item(const RnrRenderItem& it, const GLDrawCommand& r)
{
  GLResourceCache  &store   = *mResourceCache;
  const Renderable &rable   = it.fRenderable;
  const Int_t       key     = it.fPipelineState;
  const GLDrawPart &p       = r.fPart;
  const bool        stroke  = p.bStroke;
  const int         variant = p.fVariant;
  const Int_t       rs       = rable.fRenderState;
  const GLDrawTextures *texp = p.fOwn ? &r.fTex : 0;
  const BlockPerDraw &bd     = p.fPerDraw;
  const UInt_t       *ranges   = it.fRangesAt >= 0 ? &mQueueRanges[it.fRangesAt] : 0;
  if (bValidation && item_hash(*rable.fMesh, ranges, rable.fNRanges) != r.fHash)
  {
    const TString msg = TString::Format("GLRnrDriver::draw_item the mesh '%s' or the ranges of %s changed before "
                                        "they were drawn%s.", rable.fMesh->GetRnrFunc().c_str(), glass_name(rable.fRnr),
                                        bInTransparentPass ? " in the transparent pass" : "");
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  // Only an op that is not BatchSafe changes the state, and it flushes before it does. The transparent pass sets GL
  // from the pipeline states, not from the state stacks.
  if (bValidation && ! bInTransparentPass && rable.fRenderState != CurrentRenderState())
  {
    const TString msg = TString::Format("GLRnrDriver::draw_batch the render state of %s when it was submitted differs "
                                        "from GL's state at its draw.", glass_name(rable.fRnr));
    if (mWarned.insert(msg).second) printf("%s At %s.\n", msg.Data(), lens_id(rable.fRnr).Data());
  }
  // Lit triangles leave their colour for flush_batch, as gluSphere leaves it in GL; a stroke leaves the colour
  // as it was, as a seed's old draw pops what it set, and so does a colour per vertex, as arrays leave it.
  if ( ! stroke && ! p.bColours)
  {
    for (int i = 0; i < 4; ++i) mLastColour[i] = bd.fColor[i];
    bLastColour = true;
  }
  // Under an opaque render state the order of draws decides only where faces lie on each other; under any other
  // render state only adjacent draws join, which an instanced call draws in their order.
  const bool own = rable.fPlace == Renderable::P_Sky || rable.OwnState();
  if (bInstancingOn && mInstancingGL > 0 && ! bMeasureDraws && ! stroke && ! ranges && ! own)
  {
    if (bValidation) check_pipeline_state(rable, key);
    add_instance(rable, rs, variant, bd, r.bOpaque, texp);
    return;
  }
  flush_instanced();
  DrawState _state(rable);
  // A sky is placed by the view's rotation alone, with a render block of its own.
  struct SkyBlock
  {
    GLRnrDriver *fRD;
    bool         bOn;
    SkyBlock(GLRnrDriver* rd, bool on) : fRD(rd), bOn(on)
    {
      if ( ! bOn) return;
      if (std::memcmp(fRD->mBatchProj.Array(), fRD->mSkyProj.Array(), 16 * sizeof(Double_t)) != 0)
      {
        BlockRender br {};
        RenderBlock(fRD->mBatchProj, ViewRotation(fRD->mViewAtBegin), br);
        glNamedBufferSubData(fRD->mUBO[4], 0, sizeof(br), &br);
        fRD->mSkyProj = fRD->mBatchProj;
        ++fRD->mCounts[RC_RenderUploads];
      }
      glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, fRD->mUBO[4]);
    }
    ~SkyBlock() { if (bOn) glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, fRD->mUBO[0]); }
  } _sky(this, rable.fPlace == Renderable::P_Sky);
  if (bValidation) check_pipeline_state(rable, key);
  // Without instancing, an instance of the instanced program, its per-draw block in the uniform ring.
  const Int_t first = mInstancingGL > 0 && ! stroke && ! ranges ? uniform_ring_alloc(1) : -1;
  if (first >= 0)
  {
    mUniformRingPtr[first] = bd;
    ++mCounts[RC_UniformRingWrites];
    draw_instanced(variant, rs, rable.fMesh, rable.fMeshStamp, rable.fLineWidth, rable.fPointSize, 1, first, &bd, texp);
    return;
  }
  if ( ! stroke)
  {
    draw_single(variant, rs, rable.fMesh, rable.fMeshStamp, bd, rable.fLineWidth, rable.fPointSize, ranges,
                rable.fNRanges, texp);
    return;
  }

  // A stroke's mesh is the unit patch of its steps, shared by all strokes with those; its points come apart.
  bind_draw(store.fPrograms[1][variant], rs, stroke_patch(store, rable.fAlong, rable.fAround), 0, true);
  if (rable.fMesh != mBoundPoints || rable.fMeshStamp != mBoundPointsStamp)
  {
    const GLMesh  &gm = store_mesh(store, rable.fMesh, rable.fMeshStamp, mCounts[RC_MeshUploads]);
    const GLEntry *pe = gm.Instances();
    BindStrokePoints(mVAO, pe ? pe->fBuffer : 0);
    mBoundSegments   = pe ? std::max(pe->fNElements / pe->fItemSize - 1, 0) : 0;
    mBoundPoints     = rable.fMesh;
    mBoundPointsStamp = rable.fMeshStamp;
    ++mCounts[RC_PointBinds];
  }
  if (texp) bind_tex(*texp);
  glNamedBufferSubData(mUBO[1], 0, sizeof(bd), &bd);
  ++mCounts[RC_PerDrawUploads];
  // The line width is the mods' state: given back at once, as the old draws pop it.
  if (rable.fLineWidth > 0) base_widths();
  const bool line_width = rable.fLineWidth > 0 && rable.fLineWidth != mBaseLineWidth;
  if (line_width) glLineWidth(rable.fLineWidth);
  if (mBoundIndexCount > 0 && mBoundSegments > 0)
    glDrawElementsInstanced(GL_TRIANGLES, mBoundIndexCount, mBoundIndexType, 0, mBoundSegments);
  ++mCounts[RC_DrawCalls];
  if (line_width) glLineWidth(mBaseLineWidth);
}

void GLRnrDriver::PushTexture(const RnrTexture* tex)
{
  // Before a batch begins, an op since the flush may have changed unit 0 untold: what it applied is saved as unknown.
  mTexStack.push_back({ tex, mUnit0, bBatchOpen && bUnit0Known, {} });
  std::copy(mUnitName, mUnitName + Renderable::TR_N, mTexStack.back().fUnits);
  mUnit0      = tex && tex->fName ? tex : 0;
  bUnit0Known = true;
}

void GLRnrDriver::PopTexture(const RnrTexture* tex)
{
  if (mTexStack.empty() || mTexStack.back().fTex != tex)
  {
    const TString msg = TString::Format("GLRnrDriver::PopTexture pops texture %u with %s on top.",
                                        tex ? tex->fName : 0, mTexStack.empty() ? "nothing" : "another");
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
    return;
  }
  mUnit0      = mTexStack.back().fPrev;
  bUnit0Known = mTexStack.back().bPrevKnown;
  // The pop of GL_TEXTURE_BIT gave the units back what they bound at the push, which a batch since may have unbound.
  const GLuint *units = mTexStack.back().fUnits;
  for (int k = 0; k < Renderable::TR_N; ++k)
  {
    if (units[k] == 0) continue;
    if (bBatchOpen)
      mUnitsUsed |= 1u << k;
    else
      glBindTextureUnit(TextureUnit + k, 0);
  }
  if (bBatchOpen) std::copy(units, units + Renderable::TR_N, mUnitName);
  mTexStack.pop_back();
  // The pop gave GL_TEXTURE_2D back as it was at the push; in a batch it is read once.
  if (bBatchOpen && ! bUnit0Known) begin_batch_unit0(glIsEnabled(GL_TEXTURE_2D));
}

void GLRnrDriver::begin_batch_unit0(bool tex_2d)
{
  // A renderer that tells its texture turns GL_TEXTURE_2D on exactly when the texture has a name.
  const RnrTexture *top    = mTexStack.empty() ? 0 : mTexStack.back().fTex;
  const bool        top_on = top && top->fName;
  mUnit0      = tex_2d && top_on ? top : 0;
  bUnit0Known = ! tex_2d || top_on;
  if (bValidation) check_unit0("begin batch");
}

void GLRnrDriver::bind_tex(const GLDrawTextures& t)
{
  for (int k = 0; k < Renderable::TR_N; ++k)
  {
    if (t.fName[k] == mUnitName[k]) continue;
    glBindTextureUnit(TextureUnit + k, t.fName[k]);
    mUnitName[k] = t.fName[k];
    mUnitsUsed  |= 1u << k;
    ++mCounts[RC_TexBinds];
  }
  static_assert(sizeof(mTexBlockLast) == sizeof(BlockTexture), "texture block");
  if (mTexBlockRender != mRnrCount)
  {
    // Nothing else binds the texture block's binding.
    glBindBufferBase(GL_UNIFORM_BUFFER, TextureBinding, mUBO[3]);
    mTexBlockRender = mRnrCount;
  }
  if ( ! bTexBlockLast || std::memcmp(mTexBlockLast, &t.fBlock, sizeof(BlockTexture)) != 0)
  {
    glNamedBufferSubData(mUBO[3], 0, sizeof(BlockTexture), &t.fBlock);
    std::memcpy(mTexBlockLast, &t.fBlock, sizeof(BlockTexture));
    bTexBlockLast = true;
    ++mCounts[RC_TexUploads];
  }
  if (bValidation) check_units("bind_tex", true);
}

void GLRnrDriver::check_texels(const RnrTexture& t)
{
  // The texels as the table has them against GL's components; a texture made again has a new stamp.
  const GLuint name = t.fName;
  if ( ! mTexelsChecked.insert({ name, t.fStamp }).second) return;
  GLint r = 0, a = 0, l = 0, i = 0;
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_RED_SIZE,       &r);
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_ALPHA_SIZE,     &a);
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_LUMINANCE_SIZE, &l);
  glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_INTENSITY_SIZE, &i);
  const Int_t gl = i ? RnrTexture::T_Intensity : l ? (a ? RnrTexture::T_LuminanceAlpha : RnrTexture::T_Luminance) :
                   r ? (a ? RnrTexture::T_RGBA : RnrTexture::T_RGB) : RnrTexture::T_Alpha;
  if (gl != t.fTexels)
    printf("GLRnrDriver::check_texels the kind of texels of texture %u differs from GL: %d, GL %d (sizes r %d a %d "
           "l %d i %d).\n", name, t.fTexels, gl, r, a, l, i);
}

void GLRnrDriver::check_unit0(const char* where)
{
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
  if ( ! bUnit0Known)
  {
    if ( ! on) what += " GL_TEXTURE_2D off but taken as unknown;";
  }
  else if ( ! mUnit0)
  {
    if (on) what += " GL_TEXTURE_2D on;";
  }
  else
  {
    static const GLint envs[4] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE };
    if ( ! on)                              what += " GL_TEXTURE_2D off;";
    if ((GLuint) name != mUnit0->fName)     what += TString::Format(" texture %d, not %u;", name, mUnit0->fName);
    if (env != envs[mUnit0->fEnv])          what += TString::Format(" env 0x%x;", env);
    for (int k = 0; k < 4 && mUnit0->fEnv == RnrTexture::E_Blend; ++k)
      if (col[k] != std::min(std::max(mUnit0->fEnvColor[k], 0.0f), 1.0f)) { what += " env colour;"; break; }
    if ( ! identity) what += " a texture matrix;";
    if (gen)         what += " texture generation;";
  }
  if (what.IsNull()) return;
  const TString msg = TString::Format("GLRnrDriver::check_unit0 unit 0 differs from GL at %s:%s", where, what.Data());
  if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
}

void GLRnrDriver::check_units(const char* where, bool batch_open)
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
    const GLuint expect = batch_open ? mUnitName[k] : 0;
    if ((GLuint) name == expect && sampler == 0 && ! on) continue;
    const TString msg = TString::Format("GLRnrDriver::check_units unit %u differs from GL at %s: texture %d, not %u; "
                                        "sampler %d; a target %s.", TextureUnit + k, where, name, expect, sampler,
                                        on ? "on" : "off");
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  glActiveTexture(active);
}

void GLRnrDriver::bind_draw(GLuint prog, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp, bool stroke)
{
  if (prog != mBoundProgram)
  {
    glUseProgram(prog);
    mBoundProgram = prog;
    ++mCounts[RC_ProgramBinds];
  }
  if (rs != mBoundRenderState)
  {
    RenderState &L = mRenderStates[rs];
    if (L.fUploaded != mRnrCount)
    {
      if (L.fUBO[0] == 0)
      {
        glCreateBuffers(2, L.fUBO);
        glNamedBufferData(L.fUBO[0], sizeof(BlockScope),  0, GL_DYNAMIC_DRAW);
        glNamedBufferData(L.fUBO[1], sizeof(BlockLights), 0, GL_DYNAMIC_DRAW);
      }
      const RnrRenderState &st = L.fState;
      BlockScope  bs {};
      BlockLights bli {};
      ULong64_t   frozen = 0;
      ScopeBlock(*static_cast<ZGlLightModel*>(st.Lenses(ZGlLightModel::GlassInfo())[0]),
                 st.Lenses(ZGlMaterial::GlassInfo()), bs, frozen);
      LightsBlock(st.fLamps, bli);
      glNamedBufferSubData(L.fUBO[0], 0, sizeof(bs),  &bs);
      glNamedBufferSubData(L.fUBO[1], 0, sizeof(bli), &bli);
      mCounts[RC_ScopeUploads]     += 1;
      mCounts[RC_LightsUploads] += 1;
      L.fUploaded = mRnrCount;
    }
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Scope,  L.fUBO[0]);
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Lights, L.fUBO[1]);
    mBoundRenderState = rs;
    ++mCounts[RC_RenderStateBinds];
  }
  if (mesh != mBoundMesh || stamp != mBoundMeshStamp)
  {
    const GLMesh  &gm  = store_mesh(*mResourceCache, mesh, stamp, mCounts[RC_MeshUploads]);
    const GLEntry *idx = gm.Index();
    // Locations 2 to 9 are a stroke's points, from the bindings BindStrokePoints sets.
    UInt_t attribs = stroke ? 0x3fcu : 0;
    bBoundColours = false;
    for (const GLEntry &e : gm.fEntries)
    {
      const GLint loc = AttribLocation(e.fTag);
      if (e.fRole != REveRenderData::ERole::kVertex || loc < 0) continue;
      glBindBuffer(GL_ARRAY_BUFFER, e.fBuffer);
      // Integers, as colours, are fractions of their range.
      glVertexAttribPointer(loc, e.fItemSize, e.fType, e.fType != GL_FLOAT, 0, 0);
      attribs |= 1u << loc;
      bBoundColours = bBoundColours || e.fTag == "col";
    }
    // Only the locations whose state in the vertex array differs.
    for (int loc = 0; loc <= MaxAttribLocation; ++loc)
    {
      const UInt_t bit = 1u << loc;
      if ( ! ((attribs ^ mVAOAttribs) & bit)) continue;
      if (attribs & bit)
        glEnableVertexAttribArray(loc);
      else
        glDisableVertexAttribArray(loc);
    }
    mVAOAttribs       = attribs;
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx ? idx->fBuffer : 0);
    const GLEntry *pos = idx ? 0 : gm.Find("pos");
    mBoundIndexCount  = idx ? idx->fNElements : 0;
    mBoundIndexType   = idx ? idx->fType : GL_NONE;
    mBoundPrim        = idx ? idx->fPrim : pos ? pos->fPrim : GL_TRIANGLES;
    mBoundVertexCount = pos ? pos->fNElements / pos->fItemSize : 0;
    mBoundMesh        = mesh;
    mBoundMeshStamp   = stamp;
    mBoundPoints      = 0;
    ++mCounts[RC_MeshBinds];
  }
}

void GLRnrDriver::draw_single(int variant, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp,
                              const BlockPerDraw& bd, Float_t line_width, Float_t point_size, const UInt_t* ranges,
                              Int_t n_ranges, const GLDrawTextures* tex)
{
  GLResourceCache &store = *mResourceCache;
  // A mesh without colours keeps a bound program that reads them; the draw's colour is then the attribute's value.
  const bool constant_colour = ! (variant & 2) && mBoundProgram != 0 &&
                               mBoundProgram == store.fPrograms[0][variant | 2];
  bind_draw(store.fPrograms[0][constant_colour ? variant | 2 : variant], rs, mesh, stamp, false);
  if (tex) bind_tex(*tex);
  glNamedBufferSubData(mUBO[1], 0, sizeof(bd), &bd);
  ++mCounts[RC_PerDrawUploads];
  // The line width and the point size are the mods' state: given back at once, as the old draws pop them.
  if (line_width > 0 || point_size > 0) base_widths();
  const bool lw = line_width > 0 && line_width != mBaseLineWidth;
  const bool ps = point_size > 0 && point_size != mBasePointSize;
  if (lw) glLineWidth(line_width);
  if (ps) glPointSize(point_size);
  if (constant_colour)
  {
    glVertexAttrib4fv(AttribLocation("col"), bd.fColor);
    bColNegative = false;
  }
  if (ranges)
  {
    const UInt_t isize = mBoundIndexType == GL_UNSIGNED_SHORT ? 2 : mBoundIndexType == GL_UNSIGNED_BYTE ? 1 : 4;
    const UInt_t total = std::max(mBoundIndexCount, 0);
    mRangeCounts.clear();
    mRangeOffsets.clear();
    for (Int_t i = 0; i < n_ranges; ++i)
    {
      const UInt_t first = ranges[2*i], n = first < total ? std::min(ranges[2*i + 1], total - first) : 0;
      if (n == 0) continue;
      mRangeCounts.push_back(n);
      mRangeOffsets.push_back((const void*) (size_t(first) * isize));
    }
    if ( ! mRangeCounts.empty())
      glMultiDrawElements(mBoundPrim, mRangeCounts.data(), mBoundIndexType, mRangeOffsets.data(), mRangeCounts.size());
  }
  else if (mBoundIndexCount > 0)
  {
    glDrawElements(mBoundPrim, mBoundIndexCount, mBoundIndexType, 0);
  }
  else if (mBoundVertexCount > 0)
  {
    glDrawArrays(mBoundPrim, 0, mBoundVertexCount);
  }
  if (lw) glLineWidth(mBaseLineWidth);
  if (ps) glPointSize(mBasePointSize);
  ++mCounts[RC_DrawCalls];
}

void GLRnrDriver::add_instance(const Renderable& rable, Int_t rs, int variant, const BlockPerDraw& bd, bool opaque,
                             const GLDrawTextures* tex)
{
  GLInstancedDraws &R = *mInstanced;
  auto equal = [&](const GLInstancedDraw& r)
  {
    return r.fMesh == rable.fMesh && r.fMeshStamp == rable.fMeshStamp && r.fRenderState == rs &&
           r.fVariant == variant && r.fLineWidth == rable.fLineWidth && r.fPointSize == rable.fPointSize &&
           ( ! tex || std::memcmp(&r.fTex, tex, sizeof(GLDrawTextures)) == 0);
  };
  // An opaque draw joins any equal opaque instanced draw; one that is not opaque only the in-order instanced draw,
  // which is open alone and holds the draws just before it.
  const bool may_join = opaque ? ! R.bInOrder : R.bInOrder;
  for (Int_t i = R.fN - 1; i >= 0 && may_join; --i)
  {
    if (equal(R.fDraws[i]))
    {
      R.fDraws[i].fInstances.push_back(bd);
      return;
    }
  }
  // The open instanced draws came before this draw: an in-order one is drawn before any draw that does not join it.
  if (R.bInOrder || ! opaque) flush_instanced();
  R.bInOrder = ! opaque;
  if (R.fN == (Int_t) R.fDraws.size()) R.fDraws.emplace_back();
  GLInstancedDraw &r = R.fDraws[R.fN++];
  r.fMesh        = rable.fMesh;
  r.fMeshStamp   = rable.fMeshStamp;
  r.fRenderState = rs;
  r.fVariant     = variant;
  r.fLineWidth   = rable.fLineWidth;
  r.fPointSize   = rable.fPointSize;
  if (tex) r.fTex = *tex;
  else     std::memset(&r.fTex, 0, sizeof(GLDrawTextures));
  r.fInstances.clear();
  r.fInstances.push_back(bd);
}

void GLRnrDriver::flush_instanced()
{
  GLInstancedDraws &R = *mInstanced;
  const Int_t n_instanced = R.fN;
  const bool  in_order = R.bInOrder;
  if (n_instanced == 0) return;
  R.fN       = 0;
  R.bInOrder = false;
  // A traversal that throws ends with its instanced draws undrawn.
  if (std::uncaught_exceptions() > 0) return;
  const Int_t now = bValidation && ! bInTransparentPass ? CurrentRenderState() : -1;
  auto check_render_state = [&](const GLInstancedDraw& r)
  {
    if ( ! bValidation || bInTransparentPass || (r.fRenderState == now && ! bInPicking && ! bInDLRebuild)) return;
    const TString msg = TString::Format("GLRnrDriver::flush_instanced the render state of an instanced draw "
                                        "differs from GL's state at its draw: render state %d, now %d, picking %d, "
                                        "in a list %d.", r.fRenderState, now,
                                        bInPicking, bInDLRebuild);
    if (mWarned.insert(msg).second) printf("%s\n", msg.Data());
  };

  // The per-draw blocks of all instanced draws to the uniform ring, each draw's after those of the draw before.
  Int_t n_all = 0;
  for (Int_t i = 0; i < n_instanced; ++i) n_all += R.fDraws[i].fInstances.size();
  Int_t first = uniform_ring_alloc(n_all);
  if (first < 0)
  {
    for (Int_t i = 0; i < n_instanced; ++i)
    {
      const GLInstancedDraw &r = R.fDraws[i];
      check_render_state(r);
      for (const BlockPerDraw &bd : r.fInstances)
        draw_single(r.fVariant, r.fRenderState, r.fMesh, r.fMeshStamp, bd, r.fLineWidth, r.fPointSize, 0, 0,
                    r.fVariant & 16 ? &r.fTex : 0);
    }
    return;
  }
  BlockPerDraw *dst = mUniformRingPtr + first;
  for (Int_t i = 0; i < n_instanced; ++i)
    dst = std::copy(R.fDraws[i].fInstances.begin(), R.fDraws[i].fInstances.end(), dst);
  mCounts[RC_UniformRingWrites] += n_all;

  for (Int_t i = 0; i < n_instanced; ++i)
  {
    const GLInstancedDraw &r = R.fDraws[i];
    check_render_state(r);
    const Int_t n = r.fInstances.size();
    draw_instanced(r.fVariant, r.fRenderState, r.fMesh, r.fMeshStamp, r.fLineWidth, r.fPointSize, n, first,
                   r.fInstances.data(), r.fVariant & 16 ? &r.fTex : 0);
    first += n;
    // An in-order instanced draw of one instance counts as a draw, not as an instanced draw.
    if (in_order && n == 1) continue;
    ++mCounts[RC_InstancedDraws];
    if (n > 1) ++mCounts[RC_MultiInstanceDraws];
  }
}

void GLRnrDriver::draw_instanced(int variant, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp,
                                 Float_t line_width, Float_t point_size, Int_t n, Int_t first,
                                 const BlockPerDraw* per_draw, const GLDrawTextures* tex)
{
  // Meshes with colours and without, so that the draws of a render state keep one program.
  const GLuint prog = program_variant(*mResourceCache, false, (variant & ~2) | 8);
  if ( ! prog)
  {
    for (Int_t i = 0; i < n; ++i)
      draw_single(variant, rs, mesh, stamp, per_draw[i], line_width, point_size, 0, 0, tex);
    return;
  }
  bind_draw(prog, rs, mesh, stamp, false);
  if (tex) bind_tex(*tex);
  if (bValidation)
  {
    GLint bound = 0;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, InstanceBinding, &bound);
    if ((GLuint) bound != mUniformRing && mWarned.insert("uniform ring").second)
      printf("GLRnrDriver::draw_instanced the uniform ring differs from GL's storage binding: uniform ring %u, "
             "bound %d.\n",
             mUniformRing, bound);
  }
  if ( ! bBoundColours && ! bColNegative)
  {
    glVertexAttrib4f(AttribLocation("col"), -1, -1, -1, -1);
    bColNegative = true;
  }
  if (line_width > 0 || point_size > 0) base_widths();
  const bool lw = line_width > 0 && line_width != mBaseLineWidth;
  const bool ps = point_size > 0 && point_size != mBasePointSize;
  if (lw) glLineWidth(line_width);
  if (ps) glPointSize(point_size);
  if (mBoundIndexCount > 0)
    glDrawElementsInstancedBaseInstance(mBoundPrim, mBoundIndexCount, mBoundIndexType, 0, n, first);
  else if (mBoundVertexCount > 0)
    glDrawArraysInstancedBaseInstance(mBoundPrim, 0, mBoundVertexCount, n, first);
  if (lw) glLineWidth(mBaseLineWidth);
  if (ps) glPointSize(mBasePointSize);
  ++mCounts[RC_DrawCalls];
}

Int_t GLRnrDriver::uniform_ring_alloc(Int_t n)
{
  if (mInstancingGL <= 0 || bUniformRingFailed || n <= 0) return -1;
  // A render's first per-draw block takes the next part, once the GPU is done with the render that wrote it before.
  if (mUniformRingRender != mRnrCount || mUniformRingPart < 0)
  {
    mUniformRingRender = mRnrCount;
    mUniformRingPart   = (mUniformRingPart + 1) % 3;
    mUniformRingUsed   = 0;
    GLsync &f = mUniformRingFence[mUniformRingPart];
    if (f)
    {
      if (glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 0) == GL_TIMEOUT_EXPIRED)
      {
        ++mCounts[RC_UniformRingWaits];
        glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 10000000000ull);
      }
      glDeleteSync(f);
      f = 0;
    }
  }
  if ( ! mUniformRing || mUniformRingUsed + n > mUniformRingPartSize)
  {
    // A larger uniform ring, from a small one, so that the proofs grow it. The draws issued from the old one have it
    // still, as GL deletes a buffer once they are done.
    const Int_t size = std::max(std::max(2 * mUniformRingPartSize, 2 * (mUniformRingUsed + n)), 64);
    free_uniform_ring();
    const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    const GLsizeiptr bytes = 3 * (GLsizeiptr) size * sizeof(BlockPerDraw);
    glCreateBuffers(1, &mUniformRing);
    glNamedBufferStorage(mUniformRing, bytes, 0, flags);
    mUniformRingPtr = static_cast<BlockPerDraw*>(glMapNamedBufferRange(mUniformRing, 0, bytes, flags));
    if ( ! mUniformRingPtr)
    {
      printf("GLRnrDriver could not map a buffer for good; lit renderables take a per-draw block each.\n");
      free_uniform_ring();
      bUniformRingFailed = true;
      return -1;
    }
    mUniformRingPartSize = size;
    mUniformRingPart     = 0;
    mUniformRingUsed     = 0;
    mUniformRingRender   = mRnrCount;
    if (bBatchBound) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, InstanceBinding, mUniformRing);
  }
  const Int_t first = mUniformRingPart * mUniformRingPartSize + mUniformRingUsed;
  mUniformRingUsed += n;
  return first;
}

void GLRnrDriver::free_uniform_ring()
{
  for (GLsync &f : mUniformRingFence)
  {
    if (f) glDeleteSync(f);
    f = 0;
  }
  if (mUniformRing)
  {
    glUnmapNamedBuffer(mUniformRing);
    glDeleteBuffers(1, &mUniformRing);
  }
  mUniformRing         = 0;
  mUniformRingPtr      = 0;
  mUniformRingPartSize = mUniformRingUsed = 0;
  mUniformRingPart     = -1;
}

bool GLRnrDriver::BlendingOn()
{
  if ( ! bStacksActive || mBlendStack < 0) return false;
  StateStack &f = mStateStacks[mBlendStack];
  return (f.fSet[f.fTop] & ZGlBlending_GL_Rnr::G_Blend) &&
         static_cast<ZGlBlending*>(f.entry(f.fTop)[0])->GetBlendOp() == ZRnrModBase::O_On;
}

UChar_t GLRnrDriver::transparent_pass()
{
  if ( ! bStacksActive || mBlendStack < 0 || bInPicking || bInDLRebuild) return TP_None;
  StateStack &f = mStateStacks[mBlendStack];
  if ( ! (f.fSet[f.fTop] & ZGlBlending_GL_Rnr::G_Blend)) return TP_Sorted;
  switch (static_cast<ZGlBlending*>(f.entry(f.fTop)[0])->GetRnrAlgo())
  {
    case ZGlBlending::RA_Sorted:  return TP_Sorted;
    case ZGlBlending::RA_Ordered: return TP_Ordered;
    default:                      return TP_None;
  }
}

bool GLRnrDriver::BackFacesCulled()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  if ( ! lm) return false;
  const ZGlLightModel &l = *static_cast<ZGlLightModel*>(lm[0]);
  return l.GetFaceCullOp() == ZRnrModBase::O_On && l.GetFaceCullMode() != GL_FRONT && l.GetFrontFace() == GL_CCW;
}

bool GLRnrDriver::FacesAsLines()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  if ( ! lm) return false;
  const ZGlLightModel &l = *static_cast<ZGlLightModel*>(lm[0]);
  // Lines face the viewer, so they cannot take the back faces' lighting, nor a face's last corner's colour.
  const bool lit = l.GetLightModelOp() == ZRnrModBase::O_On;
  return l.GetFrontMode() == GL_LINE && l.GetBackMode() == GL_LINE && l.GetFaceCullOp() != ZRnrModBase::O_On &&
         ( ! lit || ( ! l.GetLiMoTwoSide() && l.GetShadeModel() == GL_SMOOTH));
}

bool GLRnrDriver::ShadesFlat()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  return lm && static_cast<ZGlLightModel*>(lm[0])->GetShadeModel() == GL_FLAT;
}

bool GLRnrDriver::LightingOn()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  return lm && static_cast<ZGlLightModel*>(lm[0])->GetLightModelOp() == ZRnrModBase::O_On;
}

void GLRnrDriver::check_flushed(A_Rnr* rnr)
{
  // What draws the old way must not find the renderable program or vertex array bound, nor a texture on the units
  // of the roles.
  if ( ! mResourceCache) return;
  check_units(glass_name(rnr), false);
  GLint prog = 0, vao = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  bool batch_open = vao != 0 && (GLuint) vao == mVAO;
  for (auto &kind : mResourceCache->fPrograms)
    for (GLuint p : kind) batch_open = batch_open || (prog != 0 && (GLuint) prog == p);
  if ( ! batch_open) return;
  const TString msg = TString::Format("GLRnrDriver::check_flushed renderable program or vertex array bound at "
                                      "the draw of %s.", glass_name(rnr));
  if (mWarned.insert(msg).second)
    printf("%s Program %d, vertex array %d, at %s.\n", msg.Data(), prog, vao, lens_id(rnr).Data());
}

void GLRnrDriver::check_post_op(A_Rnr* rnr, bool after)
{
  // A safe renderer's PostDraw that draws must flush first: what it emits while the bindings are bound is counted.
  // The census and the state-change statistics use the same query target.
  if ( ! after)
  {
    bPostQueryOpen = bBatchOpen && ! bCensus && ! bMeasureDraws && mGL45 > 0;
    mPostRnr       = rnr;
    post_segment(true);
    return;
  }
  post_segment(false);
  bPostQueryOpen = false;
}

void GLRnrDriver::post_segment(bool open)
{
  // The query of a post op counts what the old way draws while renderables wait for the flush, which would draw
  // them after it. It is paused while the driver itself draws.
  if ( ! bPostQueryOpen) return;
  if (open)
  {
    if (bPostSegOpen || ! bBatchOpen) return;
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

void GLRnrDriver::print_counts()
{
  static_assert(FR_PolygonMode + (int) F_N == FR_N && sizeof(s_fallback_names) == FR_N * sizeof(const char*),
                "fallback reasons");
  const ULong64_t *c = mCounts;
  if (c[RC_Renders] == 0 && std::all_of(mFallbacks, mFallbacks + FR_N, [](ULong64_t n) { return n == 0; }))
    return;
  const Double_t r = std::max<ULong64_t>(c[RC_Renders], 1);
  printf("GLRnrDriver renderable draws in %llu renders: drawn %llu; per render: drawn %.1f, binds of program %.2f, "
         "mesh %.2f, stroke points %.2f, render state %.2f, texture %.2f, flushes %.2f, instanced draws %.2f, "
         "multi-instance %.2f, draw calls %.1f; uploads per render: render %.2f, per-draw %.1f, uniform ring writes "
         "%.1f, scope %.2f, lights %.2f, meshes %.2f, texture %.2f; waits for the uniform ring %llu\n",
         (unsigned long long) c[RC_Renders], (unsigned long long) c[RC_Drawn], c[RC_Drawn] / r,
         c[RC_ProgramBinds] / r, c[RC_MeshBinds] / r, c[RC_PointBinds] / r, c[RC_RenderStateBinds] / r,
         c[RC_TexBinds] / r, c[RC_Flushes] / r, c[RC_InstancedDraws] / r, c[RC_MultiInstanceDraws] / r,
         c[RC_DrawCalls] / r, c[RC_RenderUploads] / r, c[RC_PerDrawUploads] / r, c[RC_UniformRingWrites] / r,
         c[RC_ScopeUploads] / r, c[RC_LightsUploads] / r, c[RC_MeshUploads] / r, c[RC_TexUploads] / r,
         (unsigned long long) c[RC_UniformRingWaits]);
  printf("GLRnrDriver renderables fell back:");
  for (int i = 0; i < FR_N; ++i) printf(" %s %llu", s_fallback_names[i], (unsigned long long) mFallbacks[i]);
  printf("\n");
}

void GLRnrDriver::FreeGLResources()
{
  FlushBatch();
  if (mUBO[0]) glDeleteBuffers(5, mUBO);
  std::fill(mUBO, mUBO + 5, 0);
  mTexBlockRender = 0;
  bTexBlockLast   = false;
  free_uniform_ring();
  bUniformRingFailed = false;
  for (RenderState &L : mRenderStates)
  {
    if (L.fUBO[0]) glDeleteBuffers(2, L.fUBO);
    L.fUBO[0] = L.fUBO[1] = 0;
  }
  mVAO = 0;
  mBoundMesh  = mBoundPoints = 0;
  mVAOAttribs = 0;
  if (mResourceCache && --mResourceCache->fDrivers == 0)
  {
    for (auto &[rd, m] : mResourceCache->fMeshes) Delete(m);
    for (auto &kind : mResourceCache->fPrograms)
      for (GLuint p : kind) if (p) glDeleteProgram(p);
    resource_caches().erase(mEye);
  }
  mResourceCache = 0;
}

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

void gled::SetRnrCensus(Bool_t on)
{
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  for (GLRnrDriver *d : gl_drivers()) d->SetCensusOn(on);
}

ULong64_t gled::RnrCensus(const char* glass, const char* what)
{
  std::lock_guard<std::mutex> lock(gl_drivers_mutex());
  ULong64_t n = 0;
  for (GLRnrDriver *d : gl_drivers()) n += d->CensusCount(glass, what);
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

bool GLRnrDriver::modelview_is_pm_stack()
{
  ZTrans mv, exp = mViewAtBegin * ToGCS();
  glGetDoublev(GL_MODELVIEW_MATRIX, mv.Array());
  Double_t d = 0, s = 0;
  for (int i = 0; i < 16; ++i)
  {
    d = TMath::Max(d, TMath::Abs(mv[i] - exp[i]));
    s = TMath::Max(s, TMath::Abs(exp[i]));
  }
  return d <= 1e-4 * TMath::Max(s, 1.0);
}

void GLRnrDriver::check_entry_frame(A_Rnr* rnr)
{
  // The cull test assumes the GL modelview is the view times the PM stack.
  if ( ! modelview_is_pm_stack())
    printf("GLRnrDriver::check_entry_frame GL modelview differs from the PM stack at %s.\n",
           rnr->fImg->fLens->Identify().Data());
}

void GLRnrDriver::CheckCulled(const TString& what, const Float_t* ce)
{
  // All box corners, in GL's clip coordinates, must be outside one plane.
  ZTrans mv, proj;
  glGetDoublev(GL_MODELVIEW_MATRIX,  mv.Array());
  glGetDoublev(GL_PROJECTION_MATRIX, proj.Array());
  ZTrans m = proj * mv;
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

Int_t GLRnrDriver::GetLamp(A_Rnr* rnr)
{
  for(Int_t i=0; i<mMaxLamps; ++i) {
    if(mLamps[i] == 0) { mLamps[i] = rnr; ++mLightsSerial; return i; }
  }
  return -1;
}

void GLRnrDriver::ReturnLamp(Int_t lamp)
{
  mLamps[lamp] = 0;
  ++mLightsSerial;
}

/**************************************************************************/

Int_t GLRnrDriver::GetClipPlane(A_Rnr* rnr)
{
  mClipRender = mRnrCount;
  for(Int_t i=0; i<mMaxClipPlanes; ++i) {
    if(mClipPlanes[i] == 0) { mClipPlanes[i] = rnr; ++mLightsSerial; return i; }
  }
  return -1;
}

void GLRnrDriver::ReturnClipPlane(Int_t clip)
{
  mClipPlanes[clip] = 0;
  ++mLightsSerial;
}

/**************************************************************************/
// Color, PointSize and LineWidth scaling
/**************************************************************************/

void GLRnrDriver::check_fader_read()
{
  check_rnrmod_read(ZGlColorFader::FID(), *mFaderStack);
}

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

