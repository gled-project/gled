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
  // The ResExtensa GL objects that the pupils of an Eye share; FLTK makes all contexts in one share group.
  struct GLRexStore
  {
    Int_t  fDrivers = 0;
    std::unordered_map<const REveRenderData*, GLShaderNS::GLMesh> fMeshes;
    std::map<std::pair<Int_t, Int_t>, REveRenderData>             fPatches; // A stroke's unit patch, by its steps.
    // Lit triangles and strokes; by the bits flat 1, a colour per vertex 2, unlit 4, instanced 8, textured 16.
    GLuint fPrograms[2][32] = {};
    bool   fFailed[2][32]   = {};
  };

  // The textures of a textured draw by role, and its texture block, copied, as the owner can change them before a
  // row is drawn; compared by bytes.
  struct GLRexTex
  {
    GLuint                   fName[ResExtensa::TR_N];
    GLShaderNS::BlockTexture fBlock;
  };

  // A row: ResExtensas of one label, mesh, program, widths and textures, each a Draw block.
  struct GLRexRow
  {
    const REveRenderData              *fMesh;
    TimeStamp_t                        fMeshStamp;
    Int_t                              fLabel, fVariant;
    Float_t                            fLineWidth, fPointSize;
    GLRexTex                           fTex;    // Zero unless the variant is textured.
    std::vector<GLShaderNS::BlockDraw> fDraws;
  };

  // The open rows of a driver are the first fN; the rest is kept as storage.
  struct GLRexRows
  {
    std::vector<GLRexRow> fRows;
    Int_t                 fN = 0;
    bool                  bInOrder = false; // The open row is one of adjacent draws under a label that is not opaque.
  };

  // A part of a draw as DrawResExtensas checked it: its program, colour texture and Draw block, coloured at the draw.
  struct GLRexPart
  {
    int                   fVariant;
    bool                  bStroke, bColours;
    const RnrTexture     *fOwn;
    GLShaderNS::BlockDraw fDraw;
  };

  // An item of the frame list as GL draws it: the checked part, its textures and whether its label is opaque.
  struct GLFrameRec
  {
    GLRexPart fPart;
    GLRexTex  fTex;
    bool      bOpaque;
    ULong64_t fHash;   // Check mode: of the mesh's entries and the ranges when the item was handed over.
    // In the blended pass: GL's line width and point size at the hand-over, for a draw of no width of its own, and
    // the label statistics' draw of its op, -1 for none.
    Float_t   fLineWidth, fPointSize;
    Int_t     fMeasured;
  };
}

namespace
{
  // GLED_RNR_LABEL_STATS: the pupils are not deleted at exit, so their drivers print the top labels then.
  std::set<GLRnrDriver*>& label_stats_drivers() { static std::set<GLRnrDriver*> s; return s; }

  // For SetRnrRex, which a macro calls from its own thread.
  std::mutex&             rex_drivers_mutex() { static std::mutex m; return m; }
  std::set<GLRnrDriver*>& rex_drivers()       { static std::set<GLRnrDriver*> s; return s; }

  // Per Eye; kept when its last driver goes without a context, for the next pupil.
  std::map<Eye*, GLRexStore>& rex_stores() { static std::map<Eye*, GLRexStore> s; return s; }

  // Taken by the first GL driver that begins a render that is not a pick.
  std::atomic<RnrRexReceiver*> s_next_receiver { 0 };

  const char* const s_rex_refusal_names[] = { "picking", "display-list", "no-shader", "no-fold", "frozen-colour",
                                               "texture-in-scope", "texture-without-uv", "decal-undefined",
                                               "singular", "model-view", "no-steps", "polygon-mode", "clip-plane",
                                               "texture", "program", "fog" };

  // GLED_RNR_CENSUS: the drivers that print at exit; the mutex of the counts published for RnrCensus. The names of
  // the columns, by CensusCol_e up to the refusals.
  std::set<GLRnrDriver*>& census_drivers() { static std::set<GLRnrDriver*> s; return s; }
  std::mutex&             census_mutex()   { static std::mutex m; return m; }
  const char* const s_census_cols[] = { "draws", "taken", "rex", "refused", "declined", "without", "off", "listed",
                                        "mixed", "old", "emitting", "prims", "blended", "other", "other-prims" };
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
  mStatsSum = mStatsMax = mStatsCulled = mStatsCulledParts = mStatsBlended = mStatsPassMs = 0;

  const char* label_stats = getenv("GLED_RNR_LABEL_STATS");
  mLabelStatsEvery = label_stats ? atoi(label_stats) : 0;
  mLabelStatsN = mLabelStatsId = 0;
  std::fill(mLabelStatsSums, mLabelStatsSums + 14, 0);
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
  std::fill(mCensusRuns,    mCensusRuns + 2,    0);
  std::fill(mCensusPubTot,  mCensusPubTot + 5,  0);
  mRunsInRender = 0;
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
  if (mLabelStatsEvery > 0)
  {
    static int s_count = 0;
    if (s_count == 0)
    {
      label_stats_drivers(); // Made first, so destroyed after the handler has run.
      std::atexit(print_label_stats_at_exit);
    }
    mLabelStatsId = s_count++;
    label_stats_drivers().insert(this);
  }

  bBaseState = bBasePushed = false; mBaseAttribDepth = 0;
  bInFlush   = false;

  bFoldActive = bFoldCheck = bFoldSetUp = bFoldInReplay = false;
  mBlendFold      = -1;
  mFoldNUses      = 0;
  mReplayBlending = 0;
  mFoldDrawChecks = mFoldCallChecks = 0;

  mMaxLamps = 8;
  mLamps = new A_Rnr* [mMaxLamps];

  mMaxClipPlanes = 6;
  mClipPlanes = new A_Rnr* [mMaxClipPlanes];

  mLightsSerial = mLabelLightsAt = 0;
  mClipRender   = 0;
  mLabel        = -1;
  bLabelUsed    = false;

  bRexOn          = RnrEnvFlag("GLED_RNR_REX", false);
  mRexStore       = 0;
  bRowsOn         = RnrEnvFlag("GLED_RNR_ROWS", true);
  mRows           = new GLRexRows;
  mRexParts       = new std::vector<GLRexPart>;
  mFrameRecs      = new std::vector<GLFrameRec>;
  bRunBound       = false;
  bSceneRender    = true;
  mRowsAsked      = -1;
  mRowsGL         = -1;
  mRing           = 0;
  mRingPtr        = 0;
  mRingPartSize   = mRingUsed = 0;
  mRingPart       = -1;
  mRingRender     = 0;
  std::fill(mRingFence, mRingFence + 3, (GLsync) 0);
  bRingFailed     = false;
  mRowsDrawn      = 0;
  mRexAsked       = -1;
  mRexGL45        = -1;
  mRexVAO         = 0;
  std::fill(mRexUBO, mRexUBO + 5, 0);
  mUnit0          = 0;
  bUnit0Known     = true;
  std::fill(mUnitName, mUnitName + ResExtensa::TR_N, 0);
  mUnitsUsed      = 0;
  mTexBlockRender = 0;
  std::fill(mTexBlockLast, mTexBlockLast + 12, 0);
  bTexBlockLast   = false;
  mRexRender      = 0;
  mHeldProgram    = 0;
  mHeldMesh       = mHeldPoints = 0;
  mHeldMeshStamp  = mHeldPointsStamp = 0;
  mVAOAttribs     = 0;
  mHeldLabel      = -1;
  mHeldIndexCount = mHeldSegments = mHeldVertexCount = 0;
  mHeldIndexType  = GL_NONE;
  mBaseLineWidth  = mBasePointSize = 1;
  bBaseWidths     = false;
  bColNegative    = false;
  bRexColour      = false;
  std::fill(mRexCounts, mRexCounts + RC_N, 0);
  std::fill(mRexRefusals, mRexRefusals + RR_N, 0);
  std::fill(mStatsRex, mStatsRex + RC_N, 0);
  bHeldColours    = false;
  mHeldPrim       = GL_TRIANGLES;
  mRexDrawn       = 0;
  {
    std::lock_guard<std::mutex> lock(rex_drivers_mutex());
    rex_drivers().insert(this);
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
  // ~RnrDriver prints the mod reads, but its virtual call does not reach print_fold.
  if (bCheckPrograms)
  {
    print_fold();
    print_rex();
  }
  {
    std::lock_guard<std::mutex> lock(rex_drivers_mutex());
    rex_drivers().erase(this);
  }
  // Without FreeRexGL no context was current: the buffers stay, the Eye's for its next pupil.
  if (mRexStore) --mRexStore->fDrivers;
  if (mLabelStatsEvery > 0)
  {
    print_label_stats_top();
    label_stats_drivers().erase(this);
  }
  if (mCensusEvery > 0)
  {
    census_print(true);
    census_drivers().erase(this);
  }
  for (FoldStack &f : mFold)
  {
    for (ZGlass *g : f.fEntries)     delete g;
    for (ZGlass *g : f.fBase)        delete g;
    for (ZGlass *g : f.fFirstBottom) delete g;
  }
  delete mReplayBlending;
  delete mRows;
  delete mRexParts;
  delete mFrameRecs;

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
    for (int i = 0; i < 3; ++i) mFrameOrigin[i] = bHeadSet ? mHeadPos[i] : ortho ? 0 : e[i];
    mRexView = mViewAtBegin;
    for (int i = 0; i < 3; ++i)
      mRexView.CM(i,3) = mViewAtBegin.CM(i,0) * mFrameOrigin[0] + mViewAtBegin.CM(i,1) * mFrameOrigin[1] +
                         mViewAtBegin.CM(i,2) * mFrameOrigin[2] + mViewAtBegin.CM(i,3);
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

  const Int_t asked = mRexAsked.exchange(-1);
  if (asked >= 0) bRexOn = asked;
  const Int_t rows_asked = mRowsAsked.exchange(-1);
  if (rows_asked >= 0) bRowsOn = rows_asked;
  bRexHeld = false;
  mFrameRecs->clear();
  mRunsInRender = 0;
  mStateKeys.clear();
  if (bCheckPrograms && ! mTexStack.empty())
  {
    const TString msg = TString::Format("GLRnrDriver::BeginRender %zu textures were pushed and not popped.",
                                        mTexStack.size());
    if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  mTexStack.clear();
  mUnit0      = 0;
  bUnit0Known = false;
  if (s_next_receiver.load(std::memory_order_relaxed) && ! bInPicking && bSceneRender) begin_receiver();
  bFabricate = bRexOn || mRexReceiver;

  if (bLabelUsed)
  {
    for (FoldStack &f : mFold) f.fContentIds.clear();
    mLightsIds.clear();
    mLabelIds.clear();
    mLabelKey.clear();
    bLabelUsed = false;
  }

  bBasePushed = bBaseState && bDeferBlended && ! bInPicking;
  if (bBasePushed)
  {
    glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &mBaseAttribDepth);
    glPushAttrib(GL_ALL_ATTRIB_BITS);
  }

  bFoldActive = true;
  bFoldCheck  = bCheckPrograms && ! bInPicking;
  fold_begin();

  bMeasureDraws = mLabelStatsEvery > 0 && ! bInPicking;
  if (bMeasureDraws && ! GLEW_VERSION_3_0)
  {
    printf("GLRnrDriver GLED_RNR_LABEL_STATS needs GL 3.0 for GL_PRIMITIVES_GENERATED; off.\n");
    mLabelStatsEvery = 0;
    bMeasureDraws    = false;
  }
  if (bMeasureDraws)
  {
    mDrawsMeasured.clear();
    mDrawQueries.clear();
    mDrawsOpen.clear();
    mLabelPushers.clear();
    mLabelByRnrIds.clear();
    mQueryPoolUsed = 0;
  }
  census_begin_render();
}


void GLRnrDriver::EndRender()
{
  ReleaseRex();
  // The GPU reads this render's part of the ring until the fence.
  if (mRing && mRingRender == mRnrCount && mRingPart >= 0)
  {
    if (mRingFence[mRingPart]) glDeleteSync(mRingFence[mRingPart]);
    mRingFence[mRingPart] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  }
  if (mRexReceiver)
  {
    mRexReceiver->EndRender();
    mRexReceiver = 0;
    bFabricate   = bRexOn;
  }
  mRexDrawn.store(mRexCounts[RC_Drawn], std::memory_order_relaxed);
  mRowsDrawn.store(mRexCounts[RC_Rows], std::memory_order_relaxed);
  if (bFoldCheck)
  {
    for (FoldStack &f : mFold)
      if (f.fTop != 0)
        fold_warn(TString::Format("GLRnrDriver::EndRender fold stack of %s not empty at the end of a render.",
                                  f.fCI->fName.Data()));
  }
  pop_to_base();
  if (mBlendedCount > 0) bBaseState = true;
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
  bFoldActive = bFoldCheck = false;

  if (bCheckPrograms)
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
    mStatsBlended     += mBlendedCount;
    if (++mStatsN == mStatsEvery)
    {
      printf("GLRnrDriver stats: %d renders, mean %.2f ms, max %.2f ms, mean culled %.1f lenses, %.1f parts, mean blended %.1f, blended pass %.2f ms\n",
             mStatsN, mStatsSum / mStatsN, mStatsMax, mStatsCulled / mStatsN, mStatsCulledParts / mStatsN,
             mStatsBlended / mStatsN, mStatsPassMs / mStatsN);
      const ULong64_t *c = mRexCounts, *s = mStatsRex;
      if (c[RC_Drawn] > s[RC_Drawn])
      {
        auto per = [&](int k) { return (Double_t) (c[k] - s[k]) / mStatsN; };
        printf("GLRnrDriver stats: ResExtensa per render: drawn %.1f, binds of program %.2f, mesh %.2f, label %.2f, "
               "lets go %.2f, mesh uploads %.2f, row draws %.2f, instanced %.2f, draw calls %.1f, uploads of draw "
               "blocks %.1f, ring records %.1f, waits %.2f\n", per(RC_Drawn), per(RC_ProgramBinds), per(RC_MeshBinds),
               per(RC_LabelBinds), per(RC_LetGo), per(RC_MeshUploads), per(RC_Rows), per(RC_InstancedRows),
               per(RC_DrawCalls), per(RC_DrawUploads), per(RC_RingRecords), per(RC_RingWaits));
      }
      std::copy(c, c + RC_N, mStatsRex);
      mStatsN = 0;
      mStatsSum = mStatsMax = mStatsCulled = mStatsCulledParts = mStatsBlended = mStatsPassMs = 0;
    }
  }

  if (bMeasureDraws) end_label_stats_render();
}

void GLRnrDriver::FlushBlended()
{
  // In-order parts first, in tree order; then the rest back to front by the eye-space depth of their op's sort point.
  // The timer is made first, so that it also counts the let-go at the start.
  struct PassTimer
  {
    GLRnrDriver *fRD;
    GTime        fStart;
    ~PassTimer() { if (fRD->mStatsEvery > 0) fRD->mStatsPassMs += 1000 * fStart.TimeUntilNow().ToDouble(); }
  } _timer { this, GTime::Now() };

  ReleaseRex();
  bDeferBlended = false;
  if (bMeasureDraws) close_draw_queries();
  pop_to_base();
  if (mBlendedCount == 0) return;

  const UInt_t n = mFrame.size();
  mBlendedOrder.clear();
  mBlendedKeys.clear();
  mBlendedIdx.clear();
  for (UInt_t i = 0; i < n; ++i)
    if (mFrame[i].fPass == BP_Ordered) mBlendedOrder.push_back(i);
  for (UInt_t i = 0; i < n; ++i)
  {
    const RnrFrameItem &it = mFrame[i];
    if (it.fPass != BP_Sorted) continue;
    const ZTrans &v = mViewAtBegin;
    const Float_t z = v.CM(2,0)*it.fPoint[0] + v.CM(2,1)*it.fPoint[1] + v.CM(2,2)*it.fPoint[2] + v.CM(2,3);
    // Distance along the view is -z; map the float to a monotone key, inverted for descending.
    const UInt_t u   = std::bit_cast<UInt_t>(-z);
    const UInt_t key = (u & 0x80000000u) ? ~u : (u | 0x80000000u);
    mBlendedKeys.push_back(~key);
    mBlendedIdx.push_back(i);
  }
  // Both sorts are stable, so the parts of an op, which share its point, stay in their order. The radix sort's fixed
  // cost of its histograms made std::stable_sort faster below about 256 keys (measured, g++ -O2).
  const UInt_t ns = mBlendedKeys.size();
  if (ns >= 256)
  {
    mBlendedRadix.Sort(mBlendedKeys, mBlendedRanks);
  }
  else
  {
    mBlendedRanks.resize(ns);
    for (UInt_t i = 0; i < ns; ++i) mBlendedRanks[i] = i;
    std::stable_sort(mBlendedRanks.begin(), mBlendedRanks.end(),
                     [this](UInt_t a, UInt_t b) { return mBlendedKeys[a] < mBlendedKeys[b]; });
  }
  for (UInt_t r : mBlendedRanks) mBlendedOrder.push_back(mBlendedIdx[r]);

  // The items draw from their labels and keys; one push keeps GL as the scene left it for the overlay. The census
  // does not count them as draws of the old way.
  struct FlushGuard
  {
    GLRnrDriver *fRD;
    FlushGuard(GLRnrDriver* rd) : fRD(rd)
    {
      if (fRD->bCensus) fRD->census_suspend();
      glPushAttrib(GL_ALL_ATTRIB_BITS);
      fRD->bInFlush = true;
    }
    ~FlushGuard()
    {
      fRD->bInFlush = fRD->bRexHeld = false;
      glPopAttrib();
      if (fRD->bCensus) fRD->census_resume();
    }
  } _flush { this };
  hold_rex();
  bind_run();
  mStateKeysChecked.clear();
  ++mRunsInRender;
  FlushCache cache;
  Int_t      measured = -1;
  for (UInt_t o : mBlendedOrder)
  {
    const RnrFrameItem &it = mFrame[o];
    const GLFrameRec   &r  = (*mFrameRecs)[o];
    if (mTraceFile) trace_op(it.fRex.fRnr, "blended");
    flush_state(it, r, cache);
    // The label statistics count each op's parts in a query of their own.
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
  draw_rows();
  if (bMeasureDraws) close_draw_queries();
  unbind_run();
}

void GLRnrDriver::flush_state(const RnrFrameItem& it, const GLFrameRec& r, FlushCache& c)
{
  // What differs from the item before: its key's pipeline state, its label's blend colour and smoothing, GL's
  // widths. The open rows were drawn under the state before.
  const bool key = it.fState != c.fKey, label = it.fRex.fLabel != c.fLabel;
  const bool widths = r.fLineWidth != c.fLineWidth || r.fPointSize != c.fPointSize;
  if ( ! key && ! label && ! widths) return;
  draw_rows();
  auto cap = [](GLenum e, bool on) { if (on) glEnable(e); else glDisable(e); };
  if (key)
  {
    const GLShaderNS::PipelineState &k = mStateKeys[it.fState];
    const GLShaderNS::PipelineState *w = c.fKey >= 0 ? &mStateKeys[c.fKey] : 0;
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
    c.fKey = it.fState;
  }
  if (label)
  {
    const RnrLabelState &st     = mRexLabels[it.fRex.fLabel].fState;
    const ZGlBlending   &b      = *static_cast<ZGlBlending*>(st.Lenses(ZGlBlending::GlassInfo())[0]);
    const ZColor         k      = b.GetBConstCol();
    const Float_t        col[4] = { k.r(), k.g(), k.b(), k.a() };
    const bool           was    = c.bLabelState;
    if ( ! was || ! std::equal(col, col + 4, c.fBlendColor)) glBlendColor(col[0], col[1], col[2], col[3]);
    if ( ! was || b.GetPointHint() != c.fPointHint)        glHint(GL_POINT_SMOOTH_HINT, b.GetPointHint());
    if ( ! was || b.GetLineHint() != c.fLineHint)          glHint(GL_LINE_SMOOTH_HINT, b.GetLineHint());
    if ( ! was || b.GetPointSmooth() != c.bPointSmooth)    cap(GL_POINT_SMOOTH, b.GetPointSmooth());
    if ( ! was || b.GetLineSmooth() != c.bLineSmooth)      cap(GL_LINE_SMOOTH, b.GetLineSmooth());
    std::copy(col, col + 4, c.fBlendColor);
    c.fPointHint   = b.GetPointHint();
    c.fLineHint    = b.GetLineHint();
    c.bPointSmooth = b.GetPointSmooth();
    c.bLineSmooth  = b.GetLineSmooth();
    c.bLabelState  = true;
    c.fLabel       = it.fRex.fLabel;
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
  // A scene that threw may have unwound below the push; UnwindFolds has then set GL to the bottoms.
  // The pop returns GL to the state at BeginRender, so the bottoms go back to fBase too.
  const bool popped = d > mBaseAttribDepth;
  for ( ; d > mBaseAttribDepth; --d) glPopAttrib();
  if (popped && bFoldActive) fold_reset_to_base();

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
  // The pop also restored the lights; the label reads them again.
  ++mLightsSerial;
}

void GLRnrDriver::push_blended_frame(PMSEntry& pmse, ZNode* node, const ZTrans& gcs)
{
  pmse.fNode  = node;
  pmse.fLocal = gcs;
  pmse.bTo = pmse.bFrom = false;
  PushPM(pmse);
  pmse.fPrev = &mBotPMSE; // fLocal is already global.
  glLoadMatrixd((mViewAtBegin * gcs).Array());
}

void GLRnrDriver::draw_blended(UInt_t ob, UInt_t oe)
{
  // Mods are replayed by their own calls, as GL state is not data. Depth writes are
  // off unless a mod turns them on.
  const BlendedItem &first = mBlended[mBlendedOrder[ob]];
  const Int_t nm = first.fModEnd - first.fModBeg;
  if ((Int_t) mBlendedPMS.size() < nm + 1) mBlendedPMS.resize(nm + 1);
  ++mReplayCount;

  // The entries live in mBlendedPMS; pop them, and clear the op renderer, also
  // when a renderer throws.
  struct PMGuard
  {
    GLRnrDriver *fRD;
    Int_t        fSize;
    ~PMGuard() { while (fRD->SizePM() > fSize) fRD->PopPM(); fRD->mOpRnr = 0; fRD->bFoldInReplay = false; }
  } _pm_guard { this, SizePM() };

  ReleaseRex();
  glPushAttrib(GL_ALL_ATTRIB_BITS);
  glDepthMask(GL_FALSE);
  glEnable(GL_NORMALIZE);
  if (bFoldActive) fold_replay_begin();

  for (Int_t k = 0; k < nm; ++k)
  {
    const BlendedMod &m = mBlendedMods[first.fModBeg + k];
    push_blended_frame(mBlendedPMS[k], m.fNode, m.fGCS);
    if (mTraceFile) trace_op(m.fRnr, m.fKind == RnrOp::K_PreDraw ? "blended-pre" : "blended-mod");
    mOpRnr = m.fRnr;
    GLensReadHolder _lck(m.fRnr->fImg->fLens);
    OpGuard         _op_rex(this, m.fKind != RnrOp::K_PreDraw || ! m.fRnr->RexSafe());
    CensusOp        _census(this, m.fRnr, m.fKind == RnrOp::K_PreDraw ? CK_Pre : CK_Mod);
    if (m.fKind == RnrOp::K_PreDraw)
    {
      m.fRnr->PreDraw(this);
    }
    else
    {
      if (bCheckPrograms) check_let_go(m.fRnr);
      m.fRnr->Draw(this);
    }
  }
  for (UInt_t o = ob; o < oe; ++o)
  {
    const BlendedItem &it = mBlended[mBlendedOrder[o]];
    push_blended_frame(mBlendedPMS[nm], it.fNode, it.fGCS);
    if (mTraceFile) trace_op(it.fRnr, "blended-draw");
    mOpRnr = it.fRnr;
    GLensReadHolder _lck(it.fRnr->fImg->fLens);
    if (bCheckPrograms) check_fold(it.fRnr, false);
    if (bMeasureDraws)  measure_draw(it.fRnr, false);
    draw_op(it.fRnr);
    if (bMeasureDraws)  measure_draw(it.fRnr, true);
    if (bCheckPrograms) check_fold(it.fRnr, true);
    PopPM();
  }
  for (Int_t k = nm - 1; k >= 0; --k)
  {
    const BlendedMod &m = mBlendedMods[first.fModBeg + k];
    if (m.fKind == RnrOp::K_PreDraw)
    {
      glLoadMatrixd((mViewAtBegin * m.fGCS).Array());
      if (mTraceFile) trace_op(m.fRnr, "blended-post");
      mOpRnr = m.fRnr;
      GLensReadHolder _lck(m.fRnr->fImg->fLens);
      OpGuard         _op_rex(this, ! m.fRnr->RexSafe());
      CensusOp        _census(this, m.fRnr, CK_Post);
      m.fRnr->PostDraw(this);
    }
    PopPM();
  }

  // Before the pop, which restores the material that colour material changed.
  ReleaseRex();
  glPopAttrib();
  if (bFoldActive) fold_replay_end();
}

/**************************************************************************/
// The resolved lenses of the mods of backend.uses, kept beside GL and equal to
// it at every draw; check mode verifies that
/**************************************************************************/

namespace
{
  // Indexed by FoldWhen_e.
  const char* const s_fold_when[] = { "at", "pre", "draw", "post" };

  void construct_lenses(std::vector<ZGlass*>& v, GledNS::ClassInfo* ci, Int_t n)
  {
    for (Int_t i = 0; i < n; ++i) v.push_back(GledNS::ConstructLens(ci->fFid));
  }

  typedef std::vector<std::pair<FID_t, GLFoldFuncs>> vFoldReg_t;

  // RegisterFold runs at the load of a renderer library while a driver may set up its stacks.
  std::mutex& fold_registry_mutex() { static std::mutex m; return m; }
  vFoldReg_t& fold_registry()       { static vFoldReg_t r; return r; }

  vFoldReg_t fold_registry_copy()
  {
    std::lock_guard<std::mutex> lock(fold_registry_mutex());
    return fold_registry();
  }
}

void GLRnrDriver::RegisterFold(FID_t fid, const GLFoldFuncs& f)
{
  std::lock_guard<std::mutex> lock(fold_registry_mutex());
  fold_registry().emplace_back(fid, f);
}

void GLRnrDriver::fold_setup()
{
  // Again when a libset loaded later adds to backend.uses; stacks are kept.
  static std::set<GledNS::ClassInfo*> s_warned;
  bFoldSetUp = true;
  RnrRules *rules = RnrRules::Find(mRnrName);
  if ( ! rules) return;
  const std::vector<GledNS::ClassInfo*> uses = rules->GetBackendUses();
  const vFoldReg_t                      reg  = fold_registry_copy();
  mFoldNUses = uses.size();
  for (GledNS::ClassInfo *ci : uses)
  {
    if (std::any_of(mFold.begin(), mFold.end(), [ci](const FoldStack& f) { return f.fCI == ci; }))
      continue;
    auto r = std::find_if(reg.begin(), reg.end(), [ci](const std::pair<FID_t, GLFoldFuncs>& p)
                          { return p.first == ci->fFid; });
    if (r == reg.end())
    {
      if (s_warned.insert(ci).second)
        printf("GLRnrDriver::fold_setup %s is in backend.uses but its GL renderer has no GLFoldRegistration; "
               "its mods are not folded.\n", ci->fName.Data());
      continue;
    }
    FoldStack f { ci, r->second, {}, {}, {}, {}, {}, 0, {}, {} };
    construct_lenses(f.fEntries, ci, f.fFuncs.fNLenses);
    f.fPushers.push_back(0);
    f.fContent.push_back(-1);
    f.fSet.push_back(0);
    construct_lenses(f.fBase, ci, f.fFuncs.fNLenses);
    mFold.push_back(f);
    if (ci == ZGlBlending::GlassInfo()) mBlendFold = mFold.size() - 1;
    if (ci == ZGlBlending::GlassInfo())
    {
      // draw_blended turns depth writes off.
      mReplayBlending = new ZGlBlending;
      mReplayBlending->SetDepthMaskOp(ZRnrModBase::O_Off);
    }
  }
  for (auto &[fid, f] : reg)
  {
    GledNS::ClassInfo *ci = GledNS::FindClassInfo(fid);
    if (ci && std::find(uses.begin(), uses.end(), ci) == uses.end() && s_warned.insert(ci).second)
      printf("GLRnrDriver::fold_setup %s has a GLFoldRegistration but no rules file names it in backend.uses; "
             "its mods restore nothing.\n", ci->fName.Data());
  }
}

void GLRnrDriver::fold_check_bottom()
{
  // What earlier renders left in GL: the first render's bottom against GL now.
  GLFoldDiffs c;
  for (Int_t k = 0; k < (Int_t) mFold.size(); ++k)
  {
    FoldStack &f = mFold[k];
    if (f.fFirstBottom.empty())
    {
      construct_lenses(f.fFirstBottom, f.fCI, f.fFuncs.fNLenses);
      f.fFuncs.fCopy(f.fFirstBottom.data(), f.entry(0));
      continue;
    }
    c.fStack = k;
    f.fFuncs.fCompareGL(f.fFirstBottom.data(), this, c);
  }
  for (const GLFoldDiffs::Diff &d : c.fDiffs)
  {
    const char *mod = mFold[d.fStack].fCI->fName.Data();
    if (++mFoldDiffs[TString::Format("%s.%s bottom - %s", mod, d.fGroup, d.fMember)] == 1)
      printf("RnrDriver resolved bottom differs from the first render's: %s.%s: %s first %s now %s\n",
             mod, d.fGroup, d.fMember, d.fResolved.Data(), d.fGL.Data());
  }
}

void GLRnrDriver::fold_begin()
{
  // The bottom is the GL state now, after the pupil's set-up.
  if ( ! bFoldSetUp)
  {
    fold_setup();
  }
  else if (RnrRules *rules = RnrRules::Find(mRnrName))
  {
    if (rules->GetNBackendUses() != mFoldNUses) fold_setup();
  }
  // FromGL reads every group with glGet, each render and in every mode.
  for (FoldStack &f : mFold)
  {
    f.fTop = 0;
    f.fFuncs.fFromGL(f.entry(0), this);
    f.fFuncs.fCopy(f.fBase.data(), f.entry(0));
    f.fContent[0] = -1;
    f.fSet[0]     = 0;
  }
  if (bFoldCheck)
  {
    fold_check_bottom();
    mFoldPrevDiffs.clear();
  }
  bFoldInReplay = false;
}

GLRnrDriver::FoldStack* GLRnrDriver::find_fold_stack(GledNS::ClassInfo* ci)
{
  // The stack of the nearest class up the parent chain: a subclass of a mod shares its parent's.
  for ( ; ci != 0; ci = ci->GetParentCI())
    for (FoldStack &f : mFold)
      if (f.fCI == ci) return &f;
  return 0;
}

bool GLRnrDriver::is_fold_class(A_Rnr* rnr)
{
  // The mods of backend.uses check after their own calls.
  return find_fold_stack(rnr->fImg->GetCI()) != 0;
}

void GLRnrDriver::fold_warn(const TString& msg)
{
  if (mFoldWarned.insert(msg).second) printf("%s\n", msg.Data());
}

namespace
{
  const char* glass_name(A_Rnr* r) { return r && r->fImg ? r->fImg->GetCI()->fName.Data() : "-"; }
  TString     lens_id   (A_Rnr* r) { return r && r->fImg ? r->fImg->fLens->Identify() : TString("-"); }
}

void GLRnrDriver::fold_note_call(FoldStack& s, const char* call, A_Rnr* rnr)
{
  Int_t others = 0;
  for (FoldStack &f : mFold)
    if (&f != &s && f.fTop > 0) ++others;
  // 'op' also for a ZRnrModList's elements (OpRnrHolder); a glass only when a renderer calls a mod itself.
  const char *via = mOpRnr == rnr ? "op" : glass_name(mOpRnr);
  ++mFoldCalls[TString::Format("%s %s via %s%s depth %d others %d", s.fCI->fName.Data(), call,
                               bFoldInReplay ? "replay-" : "", via, s.fTop, others)];
}

void GLRnrDriver::fold_compare(A_Rnr* rnr, FoldWhen_e when)
{
  // At a draw every difference counts; after a call only those the call made.
  GLFoldDiffs c;
  for (Int_t k = 0; k < (Int_t) mFold.size(); ++k)
  {
    FoldStack &f = mFold[k];
    c.fStack = k;
    f.fFuncs.fCompareGL(f.entry(f.fTop), this, c);
  }
  if (when == FW_AtDraw) ++mFoldDrawChecks;
  else                   ++mFoldCallChecks;

  for (const GLFoldDiffs::Diff &d : c.fDiffs)
  {
    if (when != FW_AtDraw &&
        std::any_of(mFoldPrevDiffs.begin(), mFoldPrevDiffs.end(), [&](const GLFoldDiffs::Diff& p)
                    { return p.fStack == d.fStack && p.fGroup == d.fGroup && p.fMember == d.fMember &&
                             p.fResolved == d.fResolved && p.fGL == d.fGL; }))
      continue;
    const char *mod   = mFold[d.fStack].fCI->fName.Data();
    const char *glass = glass_name(rnr);
    const TString key = TString::Format("%s.%s %s %s %s", mod, d.fGroup, s_fold_when[when], glass, d.fMember);
    if (++mFoldDiffs[key] > 1) continue;
    const TString lens = lens_id(rnr);
    if (when == FW_AtDraw)
      printf("RnrDriver resolved %s.%s differs from GL at %s %s: %s resolved %s GL %s\n",
             mod, d.fGroup, glass, lens.Data(), d.fMember, d.fResolved.Data(), d.fGL.Data());
    else
      printf("RnrDriver resolved %s.%s differs from GL after %s %s %s: %s resolved %s GL %s\n",
             mod, d.fGroup, glass, lens.Data(), s_fold_when[when], d.fMember, d.fResolved.Data(), d.fGL.Data());
  }
  mFoldPrevDiffs.swap(c.fDiffs);
}

void GLRnrDriver::check_fold(A_Rnr* rnr, bool after)
{
  if (bFoldCheck && ! is_fold_class(rnr)) fold_compare(rnr, after ? FW_AfterDraw : FW_AtDraw);
}

void GLRnrDriver::PushFold(A_Rnr* rnr, ZGlass* mod)
{
  FoldStack *s = bFoldActive ? find_fold_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  if (bFoldCheck) fold_note_call(*s, "push", rnr);
  if (++s->fTop == (Int_t) s->fPushers.size())
  {
    construct_lenses(s->fEntries, s->fCI, s->fFuncs.fNLenses);
    s->fPushers.push_back(0);
    s->fContent.push_back(-1);
    s->fSet.push_back(0);
  }
  ZGlass **e = s->entry(s->fTop);
  s->fFuncs.fCopy(e, s->entry(s->fTop - 1));
  s->fFuncs.fFold(e, mod);
  s->fPushers[s->fTop] = mod;
  s->fContent[s->fTop] = -1;
  s->fSet[s->fTop]     = s->fSet[s->fTop - 1] | s->fFuncs.fGroups(mod);
  if (bFoldCheck) fold_compare(rnr, FW_AfterPre);
}

void GLRnrDriver::FoldUnscoped(A_Rnr* rnr, ZGlass* mod)
{
  FoldStack *s = bFoldActive ? find_fold_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  if (bFoldCheck) fold_note_call(*s, "draw", rnr);
  s->fFuncs.fFold(s->entry(s->fTop), mod);
  s->fContent[s->fTop] = -1;
  s->fSet[s->fTop]    |= s->fFuncs.fGroups(mod);
  if (bFoldCheck) fold_compare(rnr, FW_AfterDraw);
}

void GLRnrDriver::PopFold(A_Rnr* rnr, ZGlass* mod)
{
  FoldStack *s = bFoldActive ? find_fold_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  if (bFoldCheck) fold_note_call(*s, "pop", rnr);
  if (s->fTop == 0)
  {
    fold_warn(TString::Format("GLRnrDriver::PopFold fold stack of %s empty at the pop of %s.",
                              s->fCI->fName.Data(), mod->Identify().Data()));
    return;
  }
  // Crossed pairs (pre A, pre B, post A) pop the top anyway, as glPopAttrib did.
  if (s->fPushers[s->fTop] != mod)
  {
    fold_warn(TString::Format("GLRnrDriver::PopFold fold stack of %s: the pop of %s does not match its push.",
                              s->fCI->fName.Data(), mod->Identify().Data()));
  }
  --s->fTop;
  s->fFuncs.fToGL(s->entry(s->fTop), this);
  if (bFoldCheck) fold_compare(rnr, FW_AfterPost);
}

void GLRnrDriver::UnwindFolds()
{
  ReleaseRex();
  // The pops of the images' GL_TEXTURE_BIT can give the units of the roles a texture back; unit 0 is read at the hold.
  mTexStack.clear();
  mUnit0      = 0;
  bUnit0Known = false;
  for (int k = 0; k < ResExtensa::TR_N && mRexStore; ++k) glBindTextureUnit(GLShaderNS::TextureUnit + k, 0);
  if ( ! bFoldActive) return;
  bFoldInReplay = false;
  for (FoldStack &f : mFold)
  {
    f.fTop = 0;
    f.fFuncs.fToGL(f.entry(0), this);
  }
}

ZGlass* const* GLRnrDriver::FoldTop(GledNS::ClassInfo* ci)
{
  FoldStack *s = bFoldActive ? find_fold_stack(ci) : 0;
  return s ? s->entry(s->fTop) : 0;
}

void GLRnrDriver::fold_reset_to_base()
{
  for (FoldStack &f : mFold)
  {
    f.fTop = 0;
    f.fFuncs.fCopy(f.entry(0), f.fBase.data());
    f.fContent[0] = -1;
    f.fSet[0]     = 0;
  }
}

void GLRnrDriver::fold_replay_begin()
{
  // An entry over the state at the flush, on every stack, with the replay's depth writes off.
  bFoldInReplay = true;
  for (FoldStack &f : mFold)
  {
    if (++f.fTop == (Int_t) f.fPushers.size())
    {
      construct_lenses(f.fEntries, f.fCI, f.fFuncs.fNLenses);
      f.fPushers.push_back(0);
      f.fContent.push_back(-1);
    }
    f.fFuncs.fCopy(f.entry(f.fTop), f.entry(f.fTop - 1));
    f.fPushers[f.fTop] = 0;
    f.fContent[f.fTop] = -1;
    if (f.fCI == ZGlBlending::GlassInfo()) f.fFuncs.fFold(f.entry(f.fTop), mReplayBlending);
  }
}

void GLRnrDriver::fold_replay_end()
{
  bFoldInReplay = false;
  for (FoldStack &f : mFold)
  {
    if (f.fTop == 0 || f.fPushers[f.fTop] != 0)
    {
      fold_warn(TString::Format("GLRnrDriver::fold_replay_end fold stack of %s unbalanced in a replay.",
                                f.fCI->fName.Data()));
      continue;
    }
    --f.fTop;
  }
}

Int_t GLRnrDriver::StateLabel()
{
  // Only what changed since the last call is made again: a stack's top entry that changed, the lights.
  if ( ! bFoldActive) return -1;
  bLabelUsed = true;
  const Int_t ns = mFold.size();
  if ((Int_t) mLabelKey.size() != ns + 1)
  {
    mLabelKey.assign(ns + 1, -1);
    mLabel         = -1;
    mLabelLightsAt = mLightsSerial - 1;
  }
  bool changed = mLabel < 0;
  for (Int_t k = 0; k < ns; ++k)
  {
    FoldStack &f  = mFold[k];
    Int_t     &id = f.fContent[f.fTop];
    if (id < 0)
    {
      mLabelBytes.clear();
      f.fFuncs.fContent(f.entry(f.fTop), mLabelBytes);
      id = f.fContentIds.emplace(mLabelBytes, f.fContentIds.size()).first->second;
    }
    if (mLabelKey[k] != id) { mLabelKey[k] = id; changed = true; }
  }
  if (mLabelLightsAt != mLightsSerial)
  {
    // By content: the blended pass turns the same lamps on again for each replay.
    mLabelLightsAt = mLightsSerial;
    GLShaderNS::ReadLamps(mLabelLamps, &mViewAtBegin, lamp_candidates());
    mLabelBytes.clear();
    for (const RnrLamp &l : mLabelLamps) AppendBytes(mLabelBytes, l);
    for (Int_t i = 0; i < mMaxClipPlanes && clip_planes_used(); ++i)
    {
      if ( ! glIsEnabled(GL_CLIP_PLANE0 + i)) continue;
      GLdouble eq[4];
      glGetClipPlane(GL_CLIP_PLANE0 + i, eq);
      AppendBytes(mLabelBytes, i, eq);
    }
    const Int_t id = mLightsIds.emplace(mLabelBytes, mLightsIds.size()).first->second;
    if (mLabelKey[ns] != id) { mLabelKey[ns] = id; changed = true; }
  }
  if (changed)
  {
    mLabelBytes.assign(reinterpret_cast<const char*>(mLabelKey.data()), mLabelKey.size() * sizeof(Int_t));
    mLabel = mLabelIds.emplace(mLabelBytes, mLabelIds.size()).first->second;
  }
  return mLabel;
}

void GLRnrDriver::print_rnrmod_reads()
{
  RnrDriver::print_rnrmod_reads();
  print_fold();
  print_rex();
}

/**************************************************************************/
// GLED_RNR_LABEL_STATS: how often the state label changes between the draws that emit primitives
/**************************************************************************/

void GLRnrDriver::measure_draw(A_Rnr* rnr, bool after)
{
  if ( ! after)
  {
    // A display-list compile draws nothing; the query of a draw around it goes on.
    const Int_t label = bInDLRebuild ? -1 : StateLabel();
    if (label < 0) { mDrawsOpen.push_back(-1); return; }
    if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
    if (label >= (Int_t) mLabelPushers.size()) mLabelPushers.resize(label + 1);
    if (mLabelPushers[label].IsNull()) mLabelPushers[label] = label_pushers();
    // What the serials of the lamps over-count: the label's stack numbers with the lamps' renderers.
    mLabelBytes.assign(reinterpret_cast<const char*>(mLabelKey.data()), (mLabelKey.size() - 1) * sizeof(Int_t));
    for (Int_t i = 0; i < mMaxLamps; ++i)      AppendBytes(mLabelBytes, mLamps[i]);
    for (Int_t i = 0; i < mMaxClipPlanes; ++i) AppendBytes(mLabelBytes, mClipPlanes[i]);
    const Int_t by_rnr = mLabelByRnrIds.emplace(mLabelBytes, mLabelByRnrIds.size()).first->second;
    const Int_t d = mDrawsMeasured.size();
    mDrawsMeasured.push_back({ label, by_rnr, rnr->fImg->GetCI(), 0, ! bFoldInReplay });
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

TString GLRnrDriver::label_pushers()
{
  // With the numbers of the label's parts in brackets: an unscoped mod changes an entry, not its pusher.
  TString s;
  const Int_t ns = mFold.size();
  for (Int_t k = 0; k < ns; ++k)
  {
    const FoldStack &f = mFold[k];
    ZGlass *p = f.fPushers[f.fTop];
    s += k ? ", " : "";
    s += f.fCI->fName + " ";
    s += p ? TString("'") + p->GetName() + "'" : TString(f.fTop == 0 ? "bottom" : "replay");
    s += TString::Format(" [%d]", mLabelKey[k]);
  }
  Int_t nl = 0, nc = 0;
  for (Int_t i = 0; i < mMaxLamps; ++i)      if (mLamps[i])      ++nl;
  for (Int_t i = 0; i < mMaxClipPlanes; ++i) if (mClipPlanes[i]) ++nc;
  s += TString::Format(", lamps %d, clip planes %d [%d]", nl, nc, mLabelKey[ns]);
  return s;
}

void GLRnrDriver::end_label_stats_render()
{
  close_draw_queries();
  bMeasureDraws = false;
  for (auto &[d, q] : mDrawQueries)
  {
    GLuint n = 0;
    glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
    mDrawsMeasured[d].fPrims += n;
  }

  // Over the emitting draws in the order drawn: changes of the label and distinct labels, the same for the
  // pair of label and glass class, and the runs of equal pairs; the labels by lamp renderer; the draws in place.
  std::vector<UInt_t> per_label(mLabelPushers.size(), 0), per_by_rnr(mLabelByRnrIds.size(), 0);
  std::vector<UInt_t> per_label_in(mLabelPushers.size(), 0);
  std::set<std::pair<Int_t, GledNS::ClassInfo*>> pairs;
  UInt_t n = 0, changes = 0, labels = 0, changes2 = 0, runs = 0, run = 0, longest = 0, changes_r = 0, labels_r = 0;
  UInt_t n_in = 0, changes_in = 0, labels_in = 0;
  ULong64_t prims = 0;
  const MeasuredDraw *prev = 0, *prev_in = 0;
  for (const MeasuredDraw &m : mDrawsMeasured)
  {
    if (m.fPrims == 0) continue;
    ++n;
    prims += m.fPrims;
    if (per_label[m.fLabel]++ == 0) ++labels;
    if (per_by_rnr[m.fLabelByRnr]++ == 0) ++labels_r;
    if (prev && prev->fLabelByRnr != m.fLabelByRnr) ++changes_r;
    if (m.bInPlace)
    {
      ++n_in;
      if (per_label_in[m.fLabel]++ == 0) ++labels_in;
      if (prev_in && prev_in->fLabel != m.fLabel) ++changes_in;
      prev_in = &m;
    }
    pairs.insert({ m.fLabel, m.fCI });
    const bool same_label = prev && prev->fLabel == m.fLabel;
    const bool same_pair  = same_label && prev->fCI == m.fCI;
    if (prev && ! same_label) ++changes;
    if (prev && ! same_pair)  ++changes2;
    if (same_pair) { ++run; } else { ++runs; run = 1; }
    longest = std::max(longest, run);
    prev = &m;
  }
  const Double_t v[14] = { (Double_t) mDrawsMeasured.size(), (Double_t) n, (Double_t) prims, (Double_t) changes,
                           (Double_t) labels, (Double_t) changes2, (Double_t) pairs.size(), (Double_t) runs,
                           (Double_t) longest, (Double_t) changes_r, (Double_t) labels_r, (Double_t) n_in,
                           (Double_t) changes_in, (Double_t) labels_in };
  for (int i = 0; i < 14; ++i) mLabelStatsSums[i] += v[i];

  std::vector<Int_t> order(per_label.size());
  std::iota(order.begin(), order.end(), 0);
  const size_t ntop = std::min<size_t>(10, order.size());
  std::partial_sort(order.begin(), order.begin() + ntop, order.end(), [&](Int_t a, Int_t b)
                    { return per_label[a] != per_label[b] ? per_label[a] > per_label[b] : a < b; });
  mLabelStatsTop.clear();
  for (size_t k = 0; k < ntop && per_label[order[k]] > 0; ++k)
    mLabelStatsTop.push_back(TString::Format("%u draws: %s", per_label[order[k]], mLabelPushers[order[k]].Data()));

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
  mLabelStatsByClass.clear();
  for (const auto &c : classes)
    mLabelStatsByClass.push_back(TString::Format("%-24s %5u draws %9llu primitives", c.first->fName.Data(), c.second.first,
                                                 (unsigned long long) c.second.second));

  if (++mLabelStatsN == mLabelStatsEvery)
  {
    const Double_t *s = mLabelStatsSums;
    const Int_t     r = mLabelStatsN;
    printf("GLRnrDriver label stats, driver %d, %d renders, per render: draw ops %.1f, emitting %.1f, "
           "primitives %.0f, label changes %.1f, labels %.1f, label-class changes %.1f, label-classes %.1f, "
           "runs %.1f, longest run %.1f; lamps by renderer: label changes %.1f, labels %.1f; in place: "
           "emitting %.1f, label changes %.1f, labels %.1f\n",
           mLabelStatsId, r, s[0] / r, s[1] / r, s[2] / r, s[3] / r, s[4] / r, s[5] / r, s[6] / r, s[7] / r,
           s[8] / r, s[9] / r, s[10] / r, s[11] / r, s[12] / r, s[13] / r);
    mLabelStatsN = 0;
    std::fill(mLabelStatsSums, mLabelStatsSums + 14, 0);
  }
}

void GLRnrDriver::print_label_stats_top()
{
  if (mLabelStatsTop.empty()) return;
  printf("GLRnrDriver label stats, driver %d: the labels with the most emitting draws in the last render "
         "measured, with the mod on top of each fold stack.\n", mLabelStatsId);
  for (const TString &l : mLabelStatsTop)
    printf("GLRnrDriver top-label %d %s\n", mLabelStatsId, l.Data());
  for (const TString &l : mLabelStatsByClass)
    printf("GLRnrDriver by-class %d %s\n", mLabelStatsId, l.Data());
}

void GLRnrDriver::print_label_stats_at_exit()
{
  for (GLRnrDriver *d : label_stats_drivers()) d->print_label_stats_top();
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
  // A draw op is measured from its old draw on: Fabricate draws ResExtensas.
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
    c[CC_Rex]     += f.fRex;
    c[CC_Blended] += f.fBlended;
    if (f.bListed)
    {
      ++c[CC_Listed];
    }
    else
    {
      switch (f.fOutcome)
      {
        case CO_Taken:      ++c[CC_Taken]; break;
        case CO_Fabricated: ++c[f.fRefused ? CC_Refused : CC_Declined]; break;
        case CO_Without:    ++c[CC_Without]; break;
        case CO_Off:        ++c[CC_Off]; break;
      }
      if (f.bOld) ++c[CC_Old];
    }
    // A part refused in a draw taken is lost; a part drawn in a draw refused is drawn twice.
    if (f.fOutcome == CO_Taken ? f.fRefused > 0 : f.fRex > 0) ++c[CC_Mixed];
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
  if (mLabelStatsEvery > 0 || ! GLEW_VERSION_3_0)
  {
    printf("GLRnrDriver GLED_RNR_CENSUS needs GL 3.0 for GL_PRIMITIVES_GENERATED, and GLED_RNR_LABEL_STATS off, "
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
      mCensusItems[w] += mFrame.size();
      mCensusRuns[w]  += mRunsInRender;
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
      mCensusRenders[0] = mCensusPure[0] = mCensusPicks[0] = mCensusItems[0] = mCensusRuns[0] = 0;
    }
  }
  std::lock_guard<std::mutex> lock(census_mutex());
  for (const CensusClass &k : mCensusClasses) mCensusPub[k.fCI ? k.fCI->fName : TString(s_census_outside)] = k.fAll;
  mCensusPubTot[0] = mCensusRenders[1];
  mCensusPubTot[1] = mCensusPure[1];
  mCensusPubTot[2] = mCensusPicks[1];
  mCensusPubTot[3] = mCensusItems[1];
  mCensusPubTot[4] = mCensusRuns[1];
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
  printf("GLRnrDriver %s, driver %d, %llu renders, per render: draw ops %.1f, taken %.1f, ResExtensas %.1f, in the "
         "blended pass %.1f, refused %.1f, declined %.1f, without Fabricate %.1f, path off %.1f, in a list compile "
         "%.1f, mixed %.1f; old draws %.1f, emitting %.1f, primitives %.0f; other ops emitting %.1f, primitives %.0f; "
         "frame list items %.1f in %.1f runs; pure renders %llu; pick renders not counted %llu\n", what, mCensusId,
         (unsigned long long) n,
         t[CC_Draws] / r, t[CC_Taken] / r, t[CC_Rex] / r, t[CC_Blended] / r, t[CC_Refused] / r, t[CC_Declined] / r,
         t[CC_Without] / r, t[CC_Off] / r, t[CC_Listed] / r, t[CC_Mixed] / r, t[CC_Old] / r, t[CC_OldEmitting] / r,
         t[CC_OldPrims] / r, t[CC_OtherEmitting] / r, t[CC_OtherPrims] / r, mCensusItems[w] / r, mCensusRuns[w] / r,
         (unsigned long long) mCensusPure[w],
         (unsigned long long) mCensusPicks[w]);
  TString refusals;
  for (int i = 0; i < RR_N; ++i)
    if (t[CC_Refusal + i] > 0) refusals += TString::Format(" %s %.1f", s_rex_refusal_names[i], t[CC_Refusal + i] / r);
  printf("GLRnrDriver %s refusals, driver %d, per render:%s\n", what, mCensusId,
         refusals.IsNull() ? " none" : refusals.Data());

  // By glass name, the code outside the ops first.
  std::vector<const CensusClass*> v;
  for (const CensusClass &k : mCensusClasses)
    if (std::any_of(counts(k).begin(), counts(k).end(), [](ULong64_t x) { return x > 0; })) v.push_back(&k);
  std::sort(v.begin(), v.end(), [](const CensusClass* a, const CensusClass* b)
            { return ! a->fCI ? b->fCI != 0 : b->fCI && a->fCI->fName < b->fCI->fName; });
  for (const CensusClass *k : v)
  {
    const CensusCounts &c = counts(*k);
    TString l = TString::Format("GLRnrDriver %s-class %d %-22s draws %6.1f taken %6.1f rex %6.1f blended %5.1f "
                                "refused %6.1f declined %6.1f without %6.1f off %6.1f listed %5.1f old %6.1f emitting "
                                "%6.1f prims %8.0f other %5.1f prims %7.0f", all ? "census-all" : "census",
                                mCensusId, k->fCI ? k->fCI->fName.Data() : s_census_outside, c[CC_Draws] / r,
                                c[CC_Taken] / r, c[CC_Rex] / r, c[CC_Blended] / r, c[CC_Refused] / r,
                                c[CC_Declined] / r, c[CC_Without] / r, c[CC_Off] / r, c[CC_Listed] / r, c[CC_Old] / r,
                                c[CC_OldEmitting] / r, c[CC_OldPrims] / r, c[CC_OtherEmitting] / r,
                                c[CC_OtherPrims] / r);
    if (c[CC_Mixed] > 0) l += TString::Format(" mixed %.1f", c[CC_Mixed] / r);
    bool by = false;
    for (int i = 0; i < RR_N; ++i)
    {
      if (c[CC_Refusal + i] == 0) continue;
      l += TString::Format("%s %s %.1f", by ? "" : " refused-by", s_rex_refusal_names[i], c[CC_Refusal + i] / r);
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
  for (int i = 0; i < CC_Refusal; ++i) if (w == s_census_cols[i])        col = i;
  for (int i = 0; i < RR_N; ++i)       if (w == s_rex_refusal_names[i]) col = CC_Refusal + i;
  std::lock_guard<std::mutex> lock(census_mutex());
  const char *tots[5] = { "renders", "pure", "picks", "frame-items", "runs" };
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

void GLRnrDriver::print_fold()
{
  printf("RnrDriver fold checks in %u renders: %llu at draws, %llu after calls; differences: mod.group, "
         "at a draw, after a call or at the bottom, glass, member, count.\n", mRnrCount,
         (unsigned long long) mFoldDrawChecks, (unsigned long long) mFoldCallChecks);
  for (auto &[k, n] : mFoldDiffs)
    printf("RnrDriver fold-diff %s %llu\n", k.Data(), (unsigned long long) n);
  printf("RnrDriver fold calls: mod, call, via, depth of its stack, other classes in a scope, count.\n");
  for (auto &[k, n] : mFoldCalls)
    printf("RnrDriver fold-call %s %llu\n", k.Data(), (unsigned long long) n);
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
// ResExtensa draws: through GLShaderNS's programs, binding only what differs from the draw before
/**************************************************************************/

using namespace GLShaderNS;

namespace
{
  // The buffers of a mesh, uploaded again when its stamp moved.
  const GLMesh& store_mesh(GLRexStore& store, const REveRenderData* rd, TimeStamp_t stamp, ULong64_t& uploads)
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

  // Check mode: the bytes of a mesh's entries, to see a mesh change while a row names it.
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

  // Check mode: hashes the mesh and the bytes of the ranges drawn, to see whether they change before the draw.
  ULong64_t item_hash(const REveRenderData& mesh, const UInt_t* ranges, Int_t n_ranges)
  {
    ULong64_t      h = mesh_hash(mesh);
    const UChar_t *p = reinterpret_cast<const UChar_t*>(ranges);
    for (size_t i = 0; p && i < 2 * sizeof(UInt_t) * n_ranges; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
  }

  const REveRenderData* stroke_patch(GLRexStore& store, Int_t along, Int_t around)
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

const RnrLabelState* GLRnrDriver::LabelState(Int_t label)
{
  if (label < 0 || label >= (Int_t) mRexLabels.size() || mRexLabels[label].fRender != mRnrCount) return 0;
  return &mRexLabels[label].fState;
}

GLRnrDriver::RexLabel& GLRnrDriver::rex_label(Int_t label)
{
  // The state at the label's first ResExtensa in this render: the later ones have equal folds and lamps.
  while ((Int_t) mRexLabels.size() <= label) mRexLabels.emplace_back();
  RexLabel &L = mRexLabels[label];
  if (L.fRender == mRnrCount) return L;
  L.fRender = mRnrCount;

  RnrLabelState &st = L.fState;
  for (Int_t k = st.fFolds.size(); k < (Int_t) mFold.size(); ++k)
  {
    st.fFolds.push_back({ mFold[k].fCI, {} });
    construct_lenses(st.fFolds.back().fLenses, mFold[k].fCI, mFold[k].fFuncs.fNLenses);
  }
  for (Int_t k = 0; k < (Int_t) mFold.size(); ++k)
  {
    FoldStack &f = mFold[k];
    f.fFuncs.fCopy(st.fFolds[k].fLenses.data(), f.entry(f.fTop));
  }
  st.fLamps = mLabelLamps;

  ZGlass* const *bl  = st.Lenses(ZGlBlending::GlassInfo());
  ZGlass* const *lm  = st.Lenses(ZGlLightModel::GlassInfo());
  ZGlass* const *mat = st.Lenses(ZGlMaterial::GlassInfo());
  st.fTracked[0] = st.fTracked[1] = 0;
  if (mat) TrackedColours(mat, st.fTracked);
  L.fRefusal  = -1;
  L.bUnfilled = L.bUnfilledOpen = false;
  L.bOpaque   = false;
  if ( ! bl || ! lm || ! mat)
  {
    L.fRefusal = RR_NoFold;
    return L;
  }
  const ZGlBlending   &blend = *static_cast<ZGlBlending*>(bl[0]);
  const ZGlLightModel &limo  = *static_cast<ZGlLightModel*>(lm[0]);
  PipelineState ps;
  GetPipelineState(blend, limo, ps);
  // Polygon mode acts on faces only: DrawResExtensa refuses draws of faces.
  L.bUnfilled     = ps.UnfilledFacesShow();
  L.bUnfilledOpen = ps.UnfilledFacesShow(true);
  L.fPS           = ps;
  if (blend.GetFogOp() == ZRnrModBase::O_On)      L.fRefusal = RR_Fog;
  // Only GL holds a frozen colour, and the draws of another label can change it.
  else if (HasFrozenColour(mat))                  L.fRefusal = RR_FrozenColour;
  L.bFlat = limo.GetShadeModel() == GL_FLAT;
  L.bOpaque = ! ps.fBlend && ps.fDepthTest && ps.fDepthWrite && (ps.fDepthFunc == GL_LESS || ps.fDepthFunc == GL_LEQUAL);
  return L;
}

bool GLRnrDriver::refuse_rex(Int_t reason)
{
  ++mRexRefusals[reason];
  if (bCensus)
  {
    CensusFrame &f = mCensusFrames.back();
    ++f.fRefused;
    ++mCensusClasses[f.fClass].fRender[CC_Refusal + reason];
  }
  return false;
}

void GLRnrDriver::hold_rex()
{
  if (mRexRender != mRnrCount)
  {
    // A pupil's context can be made anew, as when it goes full screen; the buffers are in the share group.
    if (mRexVAO == 0 || ! glIsVertexArray(mRexVAO))
    {
      glCreateVertexArrays(1, &mRexVAO);
      StrokeFormat(mRexVAO);
      mHeldMesh   = mHeldPoints = 0;
      mVAOAttribs = 0;
    }
    if (mRexUBO[0] == 0)
    {
      const size_t sizes[5] = { sizeof(BlockRender), sizeof(BlockDraw), sizeof(BlockGlass), sizeof(BlockTexture),
                                sizeof(BlockRender) };
      glCreateBuffers(5, mRexUBO);
      for (int i = 0; i < 5; ++i) glNamedBufferData(mRexUBO[i], sizes[i], 0, GL_DYNAMIC_DRAW);
      const BlockGlass bg {};
      glNamedBufferSubData(mRexUBO[2], 0, sizeof(bg), &bg);
    }
    ++mRexCounts[RC_Renders];
    mRexRender = mRnrCount;
    std::fill(mRexProj.Array(), mRexProj.Array() + 16, 0.0);
    std::fill(mSkyProj.Array(), mSkyProj.Array() + 16, 0.0);
    if (mRowsGL < 0)
    {
      GLint n = 0;
      glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &n);
      // The instanced program asks for the extension, also under GL 4.6.
      mRowsGL = n > 0 && GLEW_ARB_shader_draw_parameters;
      if ( ! mRowsGL)
        printf("GLRnrDriver rows need a shader storage block in the vertex stage and "
               "GL_ARB_shader_draw_parameters; not here.\n");
    }
  }
  // A mod can set the projection, as ZGlPerspective does; it is not RexSafe, so a run follows it.
  glGetDoublev(GL_PROJECTION_MATRIX, mRunProj.Array());
  bRexHeld = true;
}

void GLRnrDriver::bind_run()
{
  if (std::memcmp(mRunProj.Array(), mRexProj.Array(), 16 * sizeof(Double_t)) != 0)
  {
    BlockRender br {};
    RenderBlock(mRunProj, mRexView, br);
    glNamedBufferSubData(mRexUBO[0], 0, sizeof(br), &br);
    mRexProj = mRunProj;
    ++mRexCounts[RC_RenderUploads];
  }
  glBindVertexArray(mRexVAO);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, mRexUBO[0]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Draw,   mRexUBO[1]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Glass,  mRexUBO[2]);
  if (mRing) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, InstanceBinding, mRing);
  bBaseWidths  = false;
  bColNegative = false;
  // The let-go bound 0 on the units it used; a glPopAttrib since restored what was bound before, 0 as well.
  std::fill(mUnitName, mUnitName + ResExtensa::TR_N, 0);
  mUnitsUsed   = 0;
  // The vertex array keeps the mesh and a stroke's points bound in it; nothing else binds it.
  mHeldProgram   = 0;
  mHeldLabel     = -1;
  bRunBound      = true;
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
  if (bCheckPrograms)
  {
    for (Int_t l = 0; l < 8; ++l)
    {
      if ((c & (1u << l)) || ! glIsEnabled(GL_LIGHT0 + l)) continue;
      const TString msg = TString::Format("GLRnrDriver::lamp_candidates GL_LIGHT%d is on without GetLamp; the set "
                                          "of lamps differs from GL.", l);
      if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
    }
  }
  return c;
}

bool GLRnrDriver::clip_planes_used()
{
  const bool used = mClipRender == mRnrCount;
  if (bCheckPrograms && ! used)
  {
    for (Int_t i = 0; i < 8; ++i)
    {
      if ( ! glIsEnabled(GL_CLIP_PLANE0 + i)) continue;
      const TString msg = TString::Format("GLRnrDriver::clip_planes_used GL_CLIP_PLANE%d is on without "
                                          "GetClipPlane; the set of clip planes differs from GL.", i);
      if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
    }
  }
  return used;
}

void GLRnrDriver::release_rex()
{
  post_segment(false);
  // The census does not count the run's ResExtensas as draws of the old way.
  if (bCensus) census_suspend();
  submit_frame();
  if (bCensus) census_resume();
  bRexHeld = false;
  ++mRexCounts[RC_LetGo];
}

void GLRnrDriver::submit_frame()
{
  const Int_t first = mFrameSubmitted, n = mFrame.size();
  mFrameSubmitted = n;
  // A walk that throws ends with its run undrawn. A refused item was drawn by its renderer and went to a receiver at
  // once; an item of the blended pass waits for FlushBlended.
  auto here  = [this](Int_t i) { return ! mFrame[i].bRefused && mFrame[i].fPass == BP_None; };
  Int_t drawn = 0;
  for (Int_t i = first; i < n; ++i) drawn += here(i);
  if (drawn == 0 || std::uncaught_exceptions() > 0) return;
  bind_run();
  mStateKeysChecked.clear();
  ++mRunsInRender;
  for (Int_t i = first; i < n; ++i)
    if (here(i)) draw_item(mFrame[i], (*mFrameRecs)[i]);
  draw_rows();
  unbind_run();
}

void GLRnrDriver::unbind_run()
{
  // Texture bindings are attribute state: the old way's pushes are not to keep the new path's names.
  for (int k = 0; k < ResExtensa::TR_N; ++k)
    if (mUnitsUsed & (1u << k)) glBindTextureUnit(TextureUnit + k, 0);
  mUnitsUsed = 0;
  std::fill(mUnitName, mUnitName + ResExtensa::TR_N, 0);
  // The old way draws with no program and the default vertex array; the buffer bindings, which it does not read,
  // stay, and the next run binds them again.
  glUseProgram(0);
  glBindVertexArray(0);
  // The colour gluSphere would have left in a material that colour material tracks.
  if (bRexColour)
  {
    glPushAttrib(GL_CURRENT_BIT);
    glColor4fv(mRexColour);
    glPopAttrib();
    bRexColour = false;
  }
  bRunBound = false;
}

void GLRnrDriver::place_rex(ResExtensa& rex, Int_t label, bool fade, bool global_set)
{
  rex.fLabel  = label;
  if ( ! global_set) rex.fGlobal = rex.fPlace == ResExtensa::P_Sky ? rex.fLocal : ToGCS() * rex.fLocal;
  if ( ! fade) return;
  const ZGlColorFader &fader = ColorFader();
  const ZColor        &fac   = fader.RefColorFac();
  rex.fColor.rgba(rex.fColor.r() * fac.r(), rex.fColor.g() * fac.g(), rex.fColor.b() * fac.b(),
                  rex.fColor.a() * fac.a());
  rex.fLineWidth *= fader.GetLineWidthFac();
  rex.fPointSize *= fader.GetPointSizeFac();
}

void GLRnrDriver::begin_receiver()
{
  mRexReceiver = s_next_receiver.exchange(0);
  if ( ! mRexReceiver) return;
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
  mRexReceiver->BeginRender(v);
}

bool GLRnrDriver::refuse_parts(ResExtensa* const* parts, Int_t n, Int_t reason)
{
  if (mRexReceiver && ! bInDLRebuild)
  {
    const Int_t label = StateLabel();
    for (Int_t i = 0; label >= 0 && i < n; ++i)
    {
      // Places a copy, so that the renderer's ResExtensa stays as the renderer made it.
      ResExtensa r(*parts[i]);
      place_rex(r, label, r.fKind == ResExtensa::K_Stroke || ! r.fMesh->Find("col"));
      mFrame.push_back({ r, true, -1 });
      mFrameRecs->emplace_back();
      feed_receiver(mFrame.back().fRex);
    }
  }
  return reason >= 0 ? refuse_rex(reason) : false;
}

void GLRnrDriver::feed_receiver(const ResExtensa& rex)
{
  // Points of no size of their own are drawn at GL's point size, which the receiver gets in their place.
  if (rex.fPointSize <= 0 && rex.fKind != ResExtensa::K_Stroke &&
      mesh_prim(*rex.fMesh) == REveRenderData::EPrim::kPoints)
  {
    ResExtensa r(rex);
    glGetFloatv(GL_POINT_SIZE, &r.fPointSize);
    mRexReceiver->ReceiveRex(r, rex_label(r.fLabel).fState);
    return;
  }
  mRexReceiver->ReceiveRex(rex, rex_label(rex.fLabel).fState);
}

namespace
{
  // Sets a draw's own state, or a sky's fixed one, before the draw and restores GL after it. A sky has no depth
  // test or writes, both faces filled, no culling or blending, and depth clamped.
  struct DrawState
  {
    bool fOn;
    DrawState(const ResExtensa& rex) : fOn(rex.fPlace == ResExtensa::P_Sky || rex.OwnState())
    {
      if ( ! fOn) return;
      glPushAttrib(GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT | GL_POLYGON_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
      if (rex.fPlace == ResExtensa::P_Sky)
      {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glEnable(GL_DEPTH_CLAMP);
        return;
      }
      if (rex.fCull == ResExtensa::C_None) glDisable(GL_CULL_FACE);
      if (rex.fCull == ResExtensa::C_Back || rex.fCull == ResExtensa::C_Front)
      {
        glEnable(GL_CULL_FACE);
        glCullFace(rex.fCull == ResExtensa::C_Back ? GL_BACK : GL_FRONT);
      }
      if (rex.fBlend == ResExtensa::B_Off) glDisable(GL_BLEND);
      if (rex.fBlend == ResExtensa::B_Alpha)
      {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBlendEquation(GL_FUNC_ADD);
      }
      if (rex.fDepthWrite != ResExtensa::D_Label) glDepthMask(rex.fDepthWrite == ResExtensa::D_On);
      if (rex.bFilled) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
      if (rex.fStippleFactor > 0)
      {
        glLineStipple(rex.fStippleFactor, rex.fStipplePattern);
        glEnable(GL_LINE_STIPPLE);
      }
    }
    ~DrawState() { if (fOn) glPopAttrib(); }
  };

  // Replaces the label's state with a draw's own state, or with a sky's fixed state, as DrawState sets them.
  void own_state(GLShaderNS::PipelineState& ps, const ResExtensa& rex)
  {
    if (rex.fPlace == ResExtensa::P_Sky)
    {
      ps.fDepthTest  = ps.fDepthWrite = ps.fCull = ps.fBlend = false;
      ps.fFrontMode  = ps.fBackMode = GL_FILL;
      ps.fDepthClamp = true;
      return;
    }
    if (rex.fCull == ResExtensa::C_None) ps.fCull = false;
    if (rex.fCull == ResExtensa::C_Back || rex.fCull == ResExtensa::C_Front)
    {
      ps.fCull     = true;
      ps.fCullMode = rex.fCull == ResExtensa::C_Back ? GL_BACK : GL_FRONT;
    }
    if (rex.fBlend == ResExtensa::B_Off) ps.fBlend = false;
    if (rex.fBlend == ResExtensa::B_Alpha)
    {
      ps.fBlend    = true;
      ps.fBlendSrc = GL_SRC_ALPHA;
      ps.fBlendDst = GL_ONE_MINUS_SRC_ALPHA;
      ps.fBlendEq  = GL_FUNC_ADD;
    }
    if (rex.fDepthWrite != ResExtensa::D_Label) ps.fDepthWrite = rex.fDepthWrite == ResExtensa::D_On;
    if (rex.bFilled) ps.fFrontMode = ps.fBackMode = GL_FILL;
    if (rex.fStippleFactor > 0)
    {
      ps.fStippleFactor  = rex.fStippleFactor;
      ps.fStipplePattern = rex.fStipplePattern;
    }
  }

  // Whether faces in line or point mode can show, with the draw's own state replacing the label's.
  bool own_unfilled(GLShaderNS::PipelineState ps, const ResExtensa& rex)
  {
    own_state(ps, rex);
    return ps.UnfilledFacesShow(rex.bOpen);
  }

  // Bits: flat 1, a colour per vertex 2, unlit 4, instanced 8, textured 16; an instanced program takes both colours
  // without bit 2. 0 when it does not build.
  GLuint rex_program(GLRexStore& store, bool stroke, int variant)
  {
    GLuint &prog = store.fPrograms[stroke][variant];
    if ( ! prog && ! store.fFailed[stroke][variant])
    {
      prog = BuildProgram(variant & 1, false, "", stroke ? ResExtensa::K_Stroke : ResExtensa::K_LitTriangles,
                          (variant & 2) != 0, (variant & 4) != 0, (variant & 8) != 0, (variant & 16) != 0);
      store.fFailed[stroke][variant] = prog == 0;
    }
    return prog;
  }
}

bool GLRnrDriver::DrawResExtensa(ResExtensa& rex)
{
  ResExtensa *p = &rex;
  return DrawResExtensas(&p, 1);
}

bool GLRnrDriver::DrawResExtensas(ResExtensa* const* parts, Int_t n)
{
  if (n <= 0) return false;
  if ( ! bRexOn)    return refuse_parts(parts, n, -1);
  if (bInPicking)   return refuse_parts(parts, n, RR_Picking);
  if (bInDLRebuild) return refuse_parts(parts, n, RR_DisplayList);
  if (mRexGL45 < 0) mRexGL45 = HasGL45("GLRnrDriver ResExtensa draws");
  if ( ! mRexGL45) return refuse_parts(parts, n, RR_NoShader);
  const Int_t label = StateLabel();
  if (label < 0) return refuse_parts(parts, n, RR_NoFold);
  RexLabel &L = rex_label(label);
  if (L.fRefusal >= 0) return refuse_parts(parts, n, L.fRefusal);

  if ( ! mRexStore)
  {
    mRexStore = &rex_stores()[mEye];
    ++mRexStore->fDrivers;
  }
  // The blended pass draws without depth writes, unless a blending in scope set them.
  const UChar_t pass      = mOpPass;
  const bool    depth_off = pass != BP_None &&
                            ! (mFold[mBlendFold].fSet[mFold[mBlendFold].fTop] & ZGlBlending_GL_Rnr::G_DepthMask);
  // Every part is checked before any is drawn: a draw is drawn whole, or by Draw.
  std::vector<GLRexPart> &P = *mRexParts;
  P.resize(n);
  for (Int_t i = 0; i < n; ++i)
  {
    const int reason = check_part(*parts[i], L, P[i], depth_off);
    if (reason >= 0) return refuse_parts(parts, n, reason);
  }
  // What GL holds outside the label can change only in an op that is not RexSafe, which lets go.
  if ( ! bRexHeld)
  {
    bool tex_2d = false;
    const int reason = GLFallbackReason(clip_planes_used(), &tex_2d);
    if (reason >= 0) return refuse_parts(parts, n, RR_PolygonMode + reason);
    // A mod that loads the model-view, as ZGlPerspective does, places what is below it apart from the position stack.
    if ( ! modelview_is_pm_stack()) return refuse_parts(parts, n, RR_ModelView);
    hold_unit0(tex_2d);
  }
  // GL 1 must apply the draw's own texture, or none: a texture in scope over a subtree stays the old way's.
  if ( ! bUnit0Known) return refuse_parts(parts, n, RR_Texture);
  for (Int_t i = 0; i < n; ++i)
    if (mUnit0 != P[i].fOwn) return refuse_parts(parts, n, RR_TexScope);
  post_segment(false);
  if ( ! bRexHeld) hold_rex();
  for (Int_t i = 0; i < n; ++i)
  {
    list_part(*parts[i], label, L.bOpaque, P[i], pass, depth_off);
    if (mRexReceiver) feed_receiver(mFrame.back().fRex);
  }
  // Lets go at once, so that the label statistics count each op's own draws.
  if (bMeasureDraws) release_rex();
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

int GLRnrDriver::check_part(ResExtensa& rex, const RexLabel& L, GLRexPart& p, bool depth_off)
{
  p.bStroke = rex.fKind == ResExtensa::K_Stroke;
  if (p.bStroke && (rex.fAlong < 1 || rex.fAround < 1)) return RR_NoSteps;
  // A sky fills its faces itself.
  const bool sky = rex.fPlace == ResExtensa::P_Sky;
  PipelineState ps = L.fPS;
  if (depth_off) ps.fDepthWrite = false;
  const bool unfilled = rex.OwnState() ? own_unfilled(ps, rex) : depth_off ? ps.UnfilledFacesShow(rex.bOpen) :
                        rex.bOpen ? L.bUnfilledOpen : L.bUnfilled;
  if (unfilled && ! sky && (p.bStroke || draws_faces(*rex.fMesh))) return RR_PolygonMode;
  // A colour per vertex takes the place of the draw's colour. The mesh held was looked at when it was bound.
  p.bColours = ! p.bStroke && (bRexHeld && rex.fMesh == mHeldMesh && rex.fMeshStamp == mHeldMeshStamp ?
                               bHeldColours : rex.fMesh->Find("col") != 0);
  // The colour texture; one without a name draws untextured, as GL 1 with GL_TEXTURE_2D off.
  p.fOwn = rex.fTex[ResExtensa::TR_Color];
  if (p.fOwn && p.fOwn->fName == 0) p.fOwn = 0;
  if (p.fOwn)
  {
    // A stroke's points carry U and V.
    if ( ! p.bStroke && ! uv_per_vertex(*rex.fMesh)) return RR_TexNoUV;
    if (p.fOwn->fEnv == RnrTexture::E_Decal && ! p.fOwn->DecalDefined()) return RR_TexDecal;
  }
  const bool flat = rex.fShade == ResExtensa::S_Label ? L.bFlat : rex.fShade == ResExtensa::S_Flat;
  p.fVariant = (flat ? 1 : 0) | (p.bColours ? 2 : 0) | (rex.bUnlit ? 4 : 0) | (p.fOwn ? 16 : 0);
  if ( ! rex_program(*mRexStore, p.bStroke, p.fVariant)) return RR_NoShader;
  // The normal matrix inverts the model, which a scale or a size of zero makes singular. A sky keeps its local
  // transform as the model, without the origin.
  p.fDraw = BlockDraw {};
  // The global transform is computed once here; list_part's place_rex takes it from rex.
  rex.fGlobal = sky ? rex.fLocal : ToGCS() * rex.fLocal;
  ZTrans model = rex.fGlobal;
  if ( ! sky)
    for (int i = 0; i < 3; ++i) model.CM(i,3) -= mFrameOrigin[i];
  if ( ! DrawBlock(model, rex.fColor, ZColor(1, 1, 1, 1), p.fDraw)) return RR_Singular;
  if (bCheckPrograms && ! sky)
  {
    // Compares the view with the origin times the model with the model-view computed as one product.
    const ZTrans a = mRexView * model, b = mViewAtBegin * rex.fGlobal;
    Double_t d = 0, m = 0;
    for (int i = 0; i < 16; ++i)
    {
      d = std::max(d, std::abs(a[i] - b[i]));
      m = std::max(m, std::abs(b[i]));
    }
    if (d > 1e-9 * std::max(m, 1.0))
    {
      const TString msg = TString::Format("GLRnrDriver::check_part the record and view of %s differ from the "
                                          "model-view by %g.", glass_name(rex.fRnr), d);
      if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
    }
  }
  return -1;
}

void GLRnrDriver::list_part(ResExtensa& rex, Int_t label, bool opaque, GLRexPart& p, UChar_t pass, bool depth_off)
{
  GLFrameRec r {};
  r.fMeasured = -1;
  if (p.fOwn)
  {
    r.fTex.fName[ResExtensa::TR_Color] = p.fOwn->fName;
    TextureBlock(*p.fOwn, rex.fUVScale, rex.fUVOffset, r.fTex.fBlock);
    if (bCheckPrograms)
    {
      check_unit0("DrawResExtensa");
      check_texels(*p.fOwn);
    }
  }
  place_rex(rex, label, ! p.bColours, true);
  BlockDraw &bd = p.fDraw;
  bd.fColor[0] = rex.fColor.r();
  bd.fColor[1] = rex.fColor.g();
  bd.fColor[2] = rex.fColor.b();
  bd.fColor[3] = rex.fColor.a();
  if (bCheckPrograms && ! modelview_is_pm_stack())
  {
    const TString msg = TString::Format("GLRnrDriver::DrawResExtensa model-view differs from GL at %s.",
                                        rex.fRnr->fImg->fLens->Identify().Data());
    if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  if (bCheckPrograms && rex.fStippleFactor == 0 && glIsEnabled(GL_LINE_STIPPLE))
  {
    const TString msg = TString::Format("GLRnrDriver::DrawResExtensa line stipple differs from GL at %s.",
                                        rex.fRnr->fImg->fLens->Identify().Data());
    if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  ++mRexCounts[RC_Drawn];
  if (bCensus) ++mCensusFrames.back().fRex;
  r.fPart   = p;
  r.bOpaque = opaque && pass == BP_None;
  r.fHash   = bCheckPrograms ? item_hash(*rex.fMesh, rex.fRanges, rex.fNRanges) : 0;
  if (pass != BP_None)
  {
    // GL's widths as the fold has them, which check mode confirms at each draw.
    const ZGlBlending   &b = *static_cast<ZGlBlending*>(mFold[mBlendFold].entry(mFold[mBlendFold].fTop)[0]);
    const ZGlColorFader &f = PeekColorFader();
    r.fLineWidth = b.GetLineWidth() * f.GetLineWidthFac();
    r.fPointSize = b.GetPointSize() * f.GetPointSizeFac();
    if (bMeasureDraws && ! mDrawsOpen.empty()) r.fMeasured = mDrawsOpen.back();
    ++mBlendedCount;
    if (bCensus) ++mCensusFrames.back().fBlended;
  }
  mFrame.push_back({ rex, false, state_key(rex, mRexLabels[label], depth_off) });
  RnrFrameItem &it = mFrame.back();
  if (rex.fRanges)
  {
    it.fRangesAt = mFrameRanges.size();
    mFrameRanges.insert(mFrameRanges.end(), rex.fRanges, rex.fRanges + 2 * rex.fNRanges);
  }
  it.fPass = pass;
  if (pass != BP_None) std::copy(mOpPoint, mOpPoint + 3, it.fPoint);
  mFrameRecs->push_back(r);
}

Int_t GLRnrDriver::state_key(const ResExtensa& rex, const RexLabel& L, bool depth_off)
{
  // The key packs a sky in bit 0, the stipple pattern in bits 1 to 16 and its factor in 17 to 25, and filled faces in
  // bit 26. The draw's own depth writes, blending and culling take two bits each from bit 27, the blended pass's depth
  // writes off bit 33; the label starts at 34.
  const bool      sky = rex.fPlace == ResExtensa::P_Sky;
  const ULong64_t fac = rex.fStippleFactor > 0 ? std::min(rex.fStippleFactor, 256) : 0;
  const ULong64_t own = sky ? 1 : (fac ? (ULong64_t) rex.fStipplePattern << 1 : 0) | fac << 17 |
                                  (ULong64_t) rex.bFilled << 26 | (ULong64_t) rex.fDepthWrite << 27 |
                                  (ULong64_t) rex.fBlend << 29 | (ULong64_t) rex.fCull << 31;
  const ULong64_t key = (ULong64_t) rex.fLabel << 34 | (ULong64_t) depth_off << 33 | own;
  auto [i, fresh] = mStateKeyIds.try_emplace(key);
  if ( ! fresh && i->second.fRender == mRnrCount) return i->second.fId;
  GLShaderNS::PipelineState ps = L.fPS;
  if (depth_off) ps.fDepthWrite = false;
  own_state(ps, rex);
  mStateKeys.push_back(ps);
  i->second = StateKeyId { mRnrCount, (Int_t) mStateKeys.size() - 1 };
  return i->second.fId;
}

void GLRnrDriver::check_state(const ResExtensa& rex, Int_t key)
{
  // Compares GL's state at the draw with the key, once for each key in a run.
  if (key < 0 || std::find(mStateKeysChecked.begin(), mStateKeysChecked.end(), key) != mStateKeysChecked.end()) return;
  mStateKeysChecked.push_back(key);
  const GLShaderNS::PipelineState &k = mStateKeys[key];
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
  const TString msg = TString::Format("GLRnrDriver::check_state the pipeline-state key of %s differs from GL in:%s.",
                                      glass_name(rex.fRnr), d.Data());
  if (mRexWarned.insert(msg).second) printf("%s At %s.\n", msg.Data(), lens_id(rex.fRnr).Data());
}

void GLRnrDriver::draw_item(const RnrFrameItem& it, const GLFrameRec& r)
{
  GLRexStore       &store   = *mRexStore;
  const ResExtensa &rex     = it.fRex;
  const Int_t       key     = it.fState;
  const GLRexPart  &p       = r.fPart;
  const bool        stroke  = p.bStroke;
  const int         variant = p.fVariant;
  const Int_t       label   = rex.fLabel;
  const GLRexTex   *texp    = p.fOwn ? &r.fTex : 0;
  const BlockDraw  &bd      = p.fDraw;
  const UInt_t     *ranges  = it.fRangesAt >= 0 ? &mFrameRanges[it.fRangesAt] : 0;
  if (bCheckPrograms && item_hash(*rex.fMesh, ranges, rex.fNRanges) != r.fHash)
  {
    const TString msg = TString::Format("GLRnrDriver::draw_item the mesh '%s' or the ranges of %s changed before "
                                        "they were drawn%s.", rex.fMesh->GetRnrFunc().c_str(), glass_name(rex.fRnr),
                                        bInFlush ? " in the blended pass" : "");
    if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  // Only an op that is not RexSafe changes the state, and it lets go before it does. The blended pass sets GL from
  // the keys, not from the folds.
  if (bCheckPrograms && ! bInFlush && rex.fLabel != StateLabel())
  {
    const TString msg = TString::Format("GLRnrDriver::submit_frame the label of %s at its hand-over differs from "
                                        "GL's state at its draw.", glass_name(rex.fRnr));
    if (mRexWarned.insert(msg).second) printf("%s At %s.\n", msg.Data(), lens_id(rex.fRnr).Data());
  }
  // Lit triangles leave their colour for release_rex, as gluSphere leaves it in GL; a stroke leaves the colour
  // as it was, as a seed's old draw pops what it set, and so does a colour per vertex, as arrays leave it.
  if ( ! stroke && ! p.bColours)
  {
    for (int i = 0; i < 4; ++i) mRexColour[i] = bd.fColor[i];
    bRexColour = true;
  }
  // Under an opaque label the order of draws decides only where faces lie on each other; under any other label
  // only adjacent draws join, which an instanced call draws in their order.
  const bool own = rex.fPlace == ResExtensa::P_Sky || rex.OwnState();
  if (bRowsOn && mRowsGL > 0 && ! bMeasureDraws && ! stroke && ! ranges && ! own)
  {
    if (bCheckPrograms) check_state(rex, key);
    add_to_row(rex, label, variant, bd, r.bOpaque, texp);
    return;
  }
  draw_rows();
  DrawState _state(rex);
  // A sky is placed by the view's rotation alone, with a render block of its own.
  struct SkyBlock
  {
    GLRnrDriver *fRD;
    bool         bOn;
    SkyBlock(GLRnrDriver* rd, bool on) : fRD(rd), bOn(on)
    {
      if ( ! bOn) return;
      if (std::memcmp(fRD->mRunProj.Array(), fRD->mSkyProj.Array(), 16 * sizeof(Double_t)) != 0)
      {
        BlockRender br {};
        RenderBlock(fRD->mRunProj, ViewRotation(fRD->mViewAtBegin), br);
        glNamedBufferSubData(fRD->mRexUBO[4], 0, sizeof(br), &br);
        fRD->mSkyProj = fRD->mRunProj;
        ++fRD->mRexCounts[RC_RenderUploads];
      }
      glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, fRD->mRexUBO[4]);
    }
    ~SkyBlock() { if (bOn) glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, fRD->mRexUBO[0]); }
  } _sky(this, rex.fPlace == ResExtensa::P_Sky);
  if (bCheckPrograms) check_state(rex, key);
  // Without rows, an instance of the instanced program, its Draw block in the ring.
  const Int_t first = mRowsGL > 0 && ! stroke && ! ranges ? ring_alloc(1) : -1;
  if (first >= 0)
  {
    mRingPtr[first] = bd;
    ++mRexCounts[RC_RingRecords];
    draw_instanced(variant, label, rex.fMesh, rex.fMeshStamp, rex.fLineWidth, rex.fPointSize, 1, first, &bd, texp);
    return;
  }
  if ( ! stroke)
  {
    draw_single(variant, label, rex.fMesh, rex.fMeshStamp, bd, rex.fLineWidth, rex.fPointSize, ranges,
                rex.fNRanges, texp);
    return;
  }

  // A stroke's mesh is the unit patch of its steps, shared by all strokes with those; its points come apart.
  bind_rex(store.fPrograms[1][variant], label, stroke_patch(store, rex.fAlong, rex.fAround), 0, true);
  if (rex.fMesh != mHeldPoints || rex.fMeshStamp != mHeldPointsStamp)
  {
    const GLMesh  &gm = store_mesh(store, rex.fMesh, rex.fMeshStamp, mRexCounts[RC_MeshUploads]);
    const GLEntry *pe = gm.Instances();
    BindStrokePoints(mRexVAO, pe ? pe->fBuffer : 0);
    mHeldSegments    = pe ? std::max(pe->fNElements / pe->fItemSize - 1, 0) : 0;
    mHeldPoints      = rex.fMesh;
    mHeldPointsStamp = rex.fMeshStamp;
    ++mRexCounts[RC_PointBinds];
  }
  if (texp) bind_tex(*texp);
  glNamedBufferSubData(mRexUBO[1], 0, sizeof(bd), &bd);
  ++mRexCounts[RC_DrawUploads];
  // The line width is the mods' state: given back at once, as the old draws pop it.
  if (rex.fLineWidth > 0) base_widths();
  const bool line_width = rex.fLineWidth > 0 && rex.fLineWidth != mBaseLineWidth;
  if (line_width) glLineWidth(rex.fLineWidth);
  if (mHeldIndexCount > 0 && mHeldSegments > 0)
    glDrawElementsInstanced(GL_TRIANGLES, mHeldIndexCount, mHeldIndexType, 0, mHeldSegments);
  ++mRexCounts[RC_DrawCalls];
  if (line_width) glLineWidth(mBaseLineWidth);
}

void GLRnrDriver::PushTexture(const RnrTexture* tex)
{
  // Before a hold, an op since the let-go may have changed unit 0 untold: what it applied is saved as unknown.
  mTexStack.push_back({ tex, mUnit0, bRexHeld && bUnit0Known, {} });
  std::copy(mUnitName, mUnitName + ResExtensa::TR_N, mTexStack.back().fUnits);
  mUnit0      = tex && tex->fName ? tex : 0;
  bUnit0Known = true;
}

void GLRnrDriver::PopTexture(const RnrTexture* tex)
{
  if (mTexStack.empty() || mTexStack.back().fTex != tex)
  {
    const TString msg = TString::Format("GLRnrDriver::PopTexture pops texture %u with %s on top.",
                                        tex ? tex->fName : 0, mTexStack.empty() ? "nothing" : "another");
    if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
    return;
  }
  mUnit0      = mTexStack.back().fPrev;
  bUnit0Known = mTexStack.back().bPrevKnown;
  // The pop of GL_TEXTURE_BIT gave the units back what they held at the push, which a hold since may have let go of.
  const GLuint *units = mTexStack.back().fUnits;
  for (int k = 0; k < ResExtensa::TR_N; ++k)
  {
    if (units[k] == 0) continue;
    if (bRexHeld)
      mUnitsUsed |= 1u << k;
    else
      glBindTextureUnit(TextureUnit + k, 0);
  }
  if (bRexHeld) std::copy(units, units + ResExtensa::TR_N, mUnitName);
  mTexStack.pop_back();
  // The pop gave GL_TEXTURE_2D back as it was at the push; under a hold it is read once.
  if (bRexHeld && ! bUnit0Known) hold_unit0(glIsEnabled(GL_TEXTURE_2D));
}

void GLRnrDriver::hold_unit0(bool tex_2d)
{
  // A renderer that tells its texture turns GL_TEXTURE_2D on exactly when the texture has a name.
  const RnrTexture *top    = mTexStack.empty() ? 0 : mTexStack.back().fTex;
  const bool        top_on = top && top->fName;
  mUnit0      = tex_2d && top_on ? top : 0;
  bUnit0Known = ! tex_2d || top_on;
  if (bCheckPrograms) check_unit0("hold");
}

void GLRnrDriver::bind_tex(const GLRexTex& t)
{
  for (int k = 0; k < ResExtensa::TR_N; ++k)
  {
    if (t.fName[k] == mUnitName[k]) continue;
    glBindTextureUnit(TextureUnit + k, t.fName[k]);
    mUnitName[k] = t.fName[k];
    mUnitsUsed  |= 1u << k;
    ++mRexCounts[RC_TexBinds];
  }
  static_assert(sizeof(mTexBlockLast) == sizeof(BlockTexture), "texture block");
  if (mTexBlockRender != mRnrCount)
  {
    // Nothing else binds the texture block's binding.
    glBindBufferBase(GL_UNIFORM_BUFFER, TextureBinding, mRexUBO[3]);
    mTexBlockRender = mRnrCount;
  }
  if ( ! bTexBlockLast || std::memcmp(mTexBlockLast, &t.fBlock, sizeof(BlockTexture)) != 0)
  {
    glNamedBufferSubData(mRexUBO[3], 0, sizeof(BlockTexture), &t.fBlock);
    std::memcpy(mTexBlockLast, &t.fBlock, sizeof(BlockTexture));
    bTexBlockLast = true;
    ++mRexCounts[RC_TexUploads];
  }
  if (bCheckPrograms) check_units("bind_tex", true);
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
  if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
}

void GLRnrDriver::check_units(const char* where, bool held)
{
  GLint active = 0;
  glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
  for (int k = 0; k < ResExtensa::TR_N; ++k)
  {
    // Check mode only: the new path selects no unit.
    glActiveTexture(GL_TEXTURE0 + TextureUnit + k);
    GLint name = 0, sampler = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &name);
    glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
    const bool on = glIsEnabled(GL_TEXTURE_1D) || glIsEnabled(GL_TEXTURE_2D) || glIsEnabled(GL_TEXTURE_3D) ||
                    glIsEnabled(GL_TEXTURE_CUBE_MAP);
    const GLuint expect = held ? mUnitName[k] : 0;
    if ((GLuint) name == expect && sampler == 0 && ! on) continue;
    const TString msg = TString::Format("GLRnrDriver::check_units unit %u differs from GL at %s: texture %d, not %u; "
                                        "sampler %d; a target %s.", TextureUnit + k, where, name, expect, sampler,
                                        on ? "on" : "off");
    if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
  }
  glActiveTexture(active);
}

void GLRnrDriver::bind_rex(GLuint prog, Int_t label, const REveRenderData* mesh, TimeStamp_t stamp, bool stroke)
{
  if (prog != mHeldProgram)
  {
    glUseProgram(prog);
    mHeldProgram = prog;
    ++mRexCounts[RC_ProgramBinds];
  }
  if (label != mHeldLabel)
  {
    RexLabel &L = mRexLabels[label];
    if (L.fUploaded != mRnrCount)
    {
      if (L.fUBO[0] == 0)
      {
        glCreateBuffers(2, L.fUBO);
        glNamedBufferData(L.fUBO[0], sizeof(BlockScope),  0, GL_DYNAMIC_DRAW);
        glNamedBufferData(L.fUBO[1], sizeof(BlockLights), 0, GL_DYNAMIC_DRAW);
      }
      const RnrLabelState &st = L.fState;
      BlockScope  bs {};
      BlockLights bli {};
      ULong64_t   frozen = 0;
      ScopeBlock(*static_cast<ZGlLightModel*>(st.Lenses(ZGlLightModel::GlassInfo())[0]),
                 st.Lenses(ZGlMaterial::GlassInfo()), bs, frozen);
      LightsBlock(st.fLamps, bli);
      glNamedBufferSubData(L.fUBO[0], 0, sizeof(bs),  &bs);
      glNamedBufferSubData(L.fUBO[1], 0, sizeof(bli), &bli);
      mRexCounts[RC_ScopeUploads]  += 1;
      mRexCounts[RC_LightsUploads] += 1;
      L.fUploaded = mRnrCount;
    }
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Scope,  L.fUBO[0]);
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Lights, L.fUBO[1]);
    mHeldLabel = label;
    ++mRexCounts[RC_LabelBinds];
  }
  if (mesh != mHeldMesh || stamp != mHeldMeshStamp)
  {
    const GLMesh  &gm  = store_mesh(*mRexStore, mesh, stamp, mRexCounts[RC_MeshUploads]);
    const GLEntry *idx = gm.Index();
    // Locations 2 to 9 are a stroke's points, from the bindings BindStrokePoints sets.
    UInt_t attribs = stroke ? 0x3fcu : 0;
    bHeldColours = false;
    for (const GLEntry &e : gm.fEntries)
    {
      const GLint loc = AttribLocation(e.fTag);
      if (e.fRole != REveRenderData::ERole::kVertex || loc < 0) continue;
      glBindBuffer(GL_ARRAY_BUFFER, e.fBuffer);
      // Integers, as colours, are fractions of their range.
      glVertexAttribPointer(loc, e.fItemSize, e.fType, e.fType != GL_FLOAT, 0, 0);
      attribs |= 1u << loc;
      bHeldColours = bHeldColours || e.fTag == "col";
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
    mVAOAttribs = attribs;
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx ? idx->fBuffer : 0);
    const GLEntry *pos = idx ? 0 : gm.Find("pos");
    mHeldIndexCount  = idx ? idx->fNElements : 0;
    mHeldIndexType   = idx ? idx->fType : GL_NONE;
    mHeldPrim        = idx ? idx->fPrim : pos ? pos->fPrim : GL_TRIANGLES;
    mHeldVertexCount = pos ? pos->fNElements / pos->fItemSize : 0;
    mHeldMesh        = mesh;
    mHeldMeshStamp   = stamp;
    mHeldPoints      = 0;
    ++mRexCounts[RC_MeshBinds];
  }
}

void GLRnrDriver::draw_single(int variant, Int_t label, const REveRenderData* mesh, TimeStamp_t stamp,
                              const BlockDraw& bd, Float_t line_width, Float_t point_size, const UInt_t* ranges,
                              Int_t n_ranges, const GLRexTex* tex)
{
  GLRexStore &store = *mRexStore;
  // A mesh without colours keeps a held program that reads them; the draw's colour is then the attribute's value.
  const bool constant_colour = ! (variant & 2) && mHeldProgram != 0 && mHeldProgram == store.fPrograms[0][variant | 2];
  bind_rex(store.fPrograms[0][constant_colour ? variant | 2 : variant], label, mesh, stamp, false);
  if (tex) bind_tex(*tex);
  glNamedBufferSubData(mRexUBO[1], 0, sizeof(bd), &bd);
  ++mRexCounts[RC_DrawUploads];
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
    const UInt_t isize = mHeldIndexType == GL_UNSIGNED_SHORT ? 2 : mHeldIndexType == GL_UNSIGNED_BYTE ? 1 : 4;
    const UInt_t total = std::max(mHeldIndexCount, 0);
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
      glMultiDrawElements(mHeldPrim, mRangeCounts.data(), mHeldIndexType, mRangeOffsets.data(), mRangeCounts.size());
  }
  else if (mHeldIndexCount > 0)
  {
    glDrawElements(mHeldPrim, mHeldIndexCount, mHeldIndexType, 0);
  }
  else if (mHeldVertexCount > 0)
  {
    glDrawArrays(mHeldPrim, 0, mHeldVertexCount);
  }
  if (lw) glLineWidth(mBaseLineWidth);
  if (ps) glPointSize(mBasePointSize);
  ++mRexCounts[RC_DrawCalls];
}

void GLRnrDriver::add_to_row(const ResExtensa& rex, Int_t label, int variant, const BlockDraw& bd, bool opaque,
                             const GLRexTex* tex)
{
  GLRexRows &R = *mRows;
  auto equal = [&](const GLRexRow& r)
  {
    return r.fMesh == rex.fMesh && r.fMeshStamp == rex.fMeshStamp && r.fLabel == label && r.fVariant == variant &&
           r.fLineWidth == rex.fLineWidth && r.fPointSize == rex.fPointSize &&
           ( ! tex || std::memcmp(&r.fTex, tex, sizeof(GLRexTex)) == 0);
  };
  // An opaque draw joins any equal opaque row; one that is not opaque only the in-order row, which is open alone and
  // holds the draws just before it.
  const bool may_join = opaque ? ! R.bInOrder : R.bInOrder;
  for (Int_t i = R.fN - 1; i >= 0 && may_join; --i)
  {
    if (equal(R.fRows[i]))
    {
      R.fRows[i].fDraws.push_back(bd);
      return;
    }
  }
  // The open rows came before this draw: an in-order row is drawn before any draw that does not join it.
  if (R.bInOrder || ! opaque) draw_rows();
  R.bInOrder = ! opaque;
  if (R.fN == (Int_t) R.fRows.size()) R.fRows.emplace_back();
  GLRexRow &r = R.fRows[R.fN++];
  r.fMesh      = rex.fMesh;
  r.fMeshStamp = rex.fMeshStamp;
  r.fLabel     = label;
  r.fVariant   = variant;
  r.fLineWidth = rex.fLineWidth;
  r.fPointSize = rex.fPointSize;
  if (tex) r.fTex = *tex;
  else     std::memset(&r.fTex, 0, sizeof(GLRexTex));
  r.fDraws.clear();
  r.fDraws.push_back(bd);
}

void GLRnrDriver::draw_rows()
{
  GLRexRows &R = *mRows;
  const Int_t n_rows   = R.fN;
  const bool  in_order = R.bInOrder;
  if (n_rows == 0) return;
  R.fN       = 0;
  R.bInOrder = false;
  // A walk that throws ends with its rows undrawn.
  if (std::uncaught_exceptions() > 0) return;
  const Int_t now = bCheckPrograms && ! bInFlush ? StateLabel() : -1;
  auto check_label = [&](const GLRexRow& r)
  {
    if ( ! bCheckPrograms || bInFlush || (r.fLabel == now && ! bInPicking && ! bInDLRebuild)) return;
    const TString msg = TString::Format("GLRnrDriver::draw_rows the label of a row differs from GL's state at "
                                        "its draw: label %d, now %d, picking %d, in a list %d.", r.fLabel, now,
                                        bInPicking, bInDLRebuild);
    if (mRexWarned.insert(msg).second) printf("%s\n", msg.Data());
  };

  // The Draw blocks of all rows to the ring, each row's after the row before's.
  Int_t n_all = 0;
  for (Int_t i = 0; i < n_rows; ++i) n_all += R.fRows[i].fDraws.size();
  Int_t first = ring_alloc(n_all);
  if (first < 0)
  {
    for (Int_t i = 0; i < n_rows; ++i)
    {
      const GLRexRow &r = R.fRows[i];
      check_label(r);
      for (const BlockDraw &bd : r.fDraws)
        draw_single(r.fVariant, r.fLabel, r.fMesh, r.fMeshStamp, bd, r.fLineWidth, r.fPointSize, 0, 0,
                    r.fVariant & 16 ? &r.fTex : 0);
    }
    return;
  }
  BlockDraw *dst = mRingPtr + first;
  for (Int_t i = 0; i < n_rows; ++i)
    dst = std::copy(R.fRows[i].fDraws.begin(), R.fRows[i].fDraws.end(), dst);
  mRexCounts[RC_RingRecords] += n_all;

  for (Int_t i = 0; i < n_rows; ++i)
  {
    const GLRexRow &r = R.fRows[i];
    check_label(r);
    const Int_t n = r.fDraws.size();
    draw_instanced(r.fVariant, r.fLabel, r.fMesh, r.fMeshStamp, r.fLineWidth, r.fPointSize, n, first, r.fDraws.data(),
                   r.fVariant & 16 ? &r.fTex : 0);
    first += n;
    // An in-order row of one is a draw at once, not a row.
    if (in_order && n == 1) continue;
    ++mRexCounts[RC_Rows];
    if (n > 1) ++mRexCounts[RC_InstancedRows];
  }
}

void GLRnrDriver::draw_instanced(int variant, Int_t label, const REveRenderData* mesh, TimeStamp_t stamp,
                                 Float_t line_width, Float_t point_size, Int_t n, Int_t first,
                                 const BlockDraw* records, const GLRexTex* tex)
{
  // Meshes with colours and without, so that the draws of a label keep one program.
  const GLuint prog = rex_program(*mRexStore, false, (variant & ~2) | 8);
  if ( ! prog)
  {
    for (Int_t i = 0; i < n; ++i)
      draw_single(variant, label, mesh, stamp, records[i], line_width, point_size, 0, 0, tex);
    return;
  }
  bind_rex(prog, label, mesh, stamp, false);
  if (tex) bind_tex(*tex);
  if (bCheckPrograms)
  {
    GLint bound = 0;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, InstanceBinding, &bound);
    if ((GLuint) bound != mRing && mRexWarned.insert("ring").second)
      printf("GLRnrDriver::draw_instanced the ring differs from GL's storage binding: ring %u, bound %d.\n", mRing,
             bound);
  }
  if ( ! bHeldColours && ! bColNegative)
  {
    glVertexAttrib4f(AttribLocation("col"), -1, -1, -1, -1);
    bColNegative = true;
  }
  if (line_width > 0 || point_size > 0) base_widths();
  const bool lw = line_width > 0 && line_width != mBaseLineWidth;
  const bool ps = point_size > 0 && point_size != mBasePointSize;
  if (lw) glLineWidth(line_width);
  if (ps) glPointSize(point_size);
  if (mHeldIndexCount > 0)
    glDrawElementsInstancedBaseInstance(mHeldPrim, mHeldIndexCount, mHeldIndexType, 0, n, first);
  else if (mHeldVertexCount > 0)
    glDrawArraysInstancedBaseInstance(mHeldPrim, 0, mHeldVertexCount, n, first);
  if (lw) glLineWidth(mBaseLineWidth);
  if (ps) glPointSize(mBasePointSize);
  ++mRexCounts[RC_DrawCalls];
}

Int_t GLRnrDriver::ring_alloc(Int_t n)
{
  if (mRowsGL <= 0 || bRingFailed || n <= 0) return -1;
  // A render's first Draw block takes the next part, once the GPU is done with the render that wrote it before.
  if (mRingRender != mRnrCount || mRingPart < 0)
  {
    mRingRender = mRnrCount;
    mRingPart   = (mRingPart + 1) % 3;
    mRingUsed   = 0;
    GLsync &f = mRingFence[mRingPart];
    if (f)
    {
      if (glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 0) == GL_TIMEOUT_EXPIRED)
      {
        ++mRexCounts[RC_RingWaits];
        glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 10000000000ull);
      }
      glDeleteSync(f);
      f = 0;
    }
  }
  if ( ! mRing || mRingUsed + n > mRingPartSize)
  {
    // A larger ring, from a small one, so that the proofs grow it. The draws issued from the old one have it still,
    // as GL deletes a buffer once they are done.
    const Int_t size = std::max(std::max(2 * mRingPartSize, 2 * (mRingUsed + n)), 64);
    free_ring();
    const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    const GLsizeiptr bytes = 3 * (GLsizeiptr) size * sizeof(BlockDraw);
    glCreateBuffers(1, &mRing);
    glNamedBufferStorage(mRing, bytes, 0, flags);
    mRingPtr = static_cast<BlockDraw*>(glMapNamedBufferRange(mRing, 0, bytes, flags));
    if ( ! mRingPtr)
    {
      printf("GLRnrDriver could not map a buffer for good; lit ResExtensas take a Draw block each.\n");
      free_ring();
      bRingFailed = true;
      return -1;
    }
    mRingPartSize = size;
    mRingPart     = 0;
    mRingUsed     = 0;
    mRingRender   = mRnrCount;
    if (bRunBound) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, InstanceBinding, mRing);
  }
  const Int_t first = mRingPart * mRingPartSize + mRingUsed;
  mRingUsed += n;
  return first;
}

void GLRnrDriver::free_ring()
{
  for (GLsync &f : mRingFence)
  {
    if (f) glDeleteSync(f);
    f = 0;
  }
  if (mRing)
  {
    glUnmapNamedBuffer(mRing);
    glDeleteBuffers(1, &mRing);
  }
  mRing         = 0;
  mRingPtr      = 0;
  mRingPartSize = mRingUsed = 0;
  mRingPart     = -1;
}

bool GLRnrDriver::BlendingOn()
{
  if ( ! bFoldActive || mBlendFold < 0) return false;
  FoldStack &f = mFold[mBlendFold];
  return (f.fSet[f.fTop] & ZGlBlending_GL_Rnr::G_Blend) &&
         static_cast<ZGlBlending*>(f.entry(f.fTop)[0])->GetBlendOp() == ZRnrModBase::O_On;
}

UChar_t GLRnrDriver::blended_pass()
{
  if ( ! bFoldActive || mBlendFold < 0 || bInPicking || bInDLRebuild) return BP_None;
  FoldStack &f = mFold[mBlendFold];
  if ( ! (f.fSet[f.fTop] & ZGlBlending_GL_Rnr::G_Blend)) return BP_Sorted;
  switch (static_cast<ZGlBlending*>(f.entry(f.fTop)[0])->GetRnrAlgo())
  {
    case ZGlBlending::RA_Sorted:  return BP_Sorted;
    case ZGlBlending::RA_Ordered: return BP_Ordered;
    default:                      return BP_None;
  }
}

bool GLRnrDriver::BackFacesCulled()
{
  ZGlass* const *lm = FoldTop(ZGlLightModel::GlassInfo());
  if ( ! lm) return false;
  const ZGlLightModel &l = *static_cast<ZGlLightModel*>(lm[0]);
  return l.GetFaceCullOp() == ZRnrModBase::O_On && l.GetFaceCullMode() != GL_FRONT && l.GetFrontFace() == GL_CCW;
}

bool GLRnrDriver::FacesAsLines()
{
  ZGlass* const *lm = FoldTop(ZGlLightModel::GlassInfo());
  if ( ! lm) return false;
  const ZGlLightModel &l = *static_cast<ZGlLightModel*>(lm[0]);
  // Lines face the viewer, so they cannot take the back faces' lighting, nor a face's last corner's colour.
  const bool lit = l.GetLightModelOp() == ZRnrModBase::O_On;
  return l.GetFrontMode() == GL_LINE && l.GetBackMode() == GL_LINE && l.GetFaceCullOp() != ZRnrModBase::O_On &&
         ( ! lit || ( ! l.GetLiMoTwoSide() && l.GetShadeModel() == GL_SMOOTH));
}

bool GLRnrDriver::ShadesFlat()
{
  ZGlass* const *lm = FoldTop(ZGlLightModel::GlassInfo());
  return lm && static_cast<ZGlLightModel*>(lm[0])->GetShadeModel() == GL_FLAT;
}

bool GLRnrDriver::LightingOn()
{
  ZGlass* const *lm = FoldTop(ZGlLightModel::GlassInfo());
  return lm && static_cast<ZGlLightModel*>(lm[0])->GetLightModelOp() == ZRnrModBase::O_On;
}

void GLRnrDriver::check_let_go(A_Rnr* rnr)
{
  // What draws the old way must not find the ResExtensa program or vertex array bound, nor a texture on the units
  // of the roles.
  if ( ! mRexStore) return;
  check_units(glass_name(rnr), false);
  GLint prog = 0, vao = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  bool held = vao != 0 && (GLuint) vao == mRexVAO;
  for (auto &kind : mRexStore->fPrograms)
    for (GLuint p : kind) held = held || (prog != 0 && (GLuint) prog == p);
  if ( ! held) return;
  const TString msg = TString::Format("GLRnrDriver::check_let_go ResExtensa program or vertex array bound at "
                                      "the draw of %s.", glass_name(rnr));
  if (mRexWarned.insert(msg).second)
    printf("%s Program %d, vertex array %d, at %s.\n", msg.Data(), prog, vao, lens_id(rnr).Data());
}

void GLRnrDriver::check_post_op(A_Rnr* rnr, bool after)
{
  // A safe renderer's PostDraw that draws must let go first: what it emits while the bindings are held is counted.
  // The census and the label statistics use the same query target.
  if ( ! after)
  {
    bPostQueryOpen = bRexHeld && ! bCensus && ! bMeasureDraws && mRexGL45 > 0;
    mPostRnr       = rnr;
    post_segment(true);
    return;
  }
  post_segment(false);
  bPostQueryOpen = false;
}

void GLRnrDriver::post_segment(bool open)
{
  // The query of a post op counts what the old way draws while ResExtensas wait for the let-go, which would draw
  // them after it. It is paused while the driver itself draws.
  if ( ! bPostQueryOpen) return;
  if (open)
  {
    if (bPostSegOpen || ! bRexHeld) return;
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
  const TString msg = TString::Format("GLRnrDriver::check_post_op the post op of %s drew while ResExtensas waited "
                                      "for the let-go.", glass_name(mPostRnr));
  if (mRexWarned.insert(msg).second)
    printf("%s It drew %u primitives at %s.\n", msg.Data(), n, lens_id(mPostRnr).Data());
}

void GLRnrDriver::print_rex()
{
  static_assert(RR_PolygonMode + (int) F_N == RR_N && sizeof(s_rex_refusal_names) == RR_N * sizeof(const char*),
                "refusals");
  const ULong64_t *c = mRexCounts;
  if (c[RC_Renders] == 0 && std::all_of(mRexRefusals, mRexRefusals + RR_N, [](ULong64_t n) { return n == 0; }))
    return;
  const Double_t r = std::max<ULong64_t>(c[RC_Renders], 1);
  printf("GLRnrDriver ResExtensa draws in %llu renders: drawn %llu; per render: drawn %.1f, binds of program %.2f, "
         "mesh %.2f, stroke points %.2f, label %.2f, texture %.2f, lets go %.2f, row draws %.2f, instanced %.2f, "
         "draw calls %.1f; uploads per render: render %.2f, draw %.1f, ring records %.1f, scope %.2f, lights %.2f, "
         "meshes %.2f, texture %.2f; waits for the ring %llu\n",
         (unsigned long long) c[RC_Renders], (unsigned long long) c[RC_Drawn], c[RC_Drawn] / r,
         c[RC_ProgramBinds] / r, c[RC_MeshBinds] / r, c[RC_PointBinds] / r, c[RC_LabelBinds] / r,
         c[RC_TexBinds] / r, c[RC_LetGo] / r, c[RC_Rows] / r, c[RC_InstancedRows] / r, c[RC_DrawCalls] / r,
         c[RC_RenderUploads] / r, c[RC_DrawUploads] / r, c[RC_RingRecords] / r, c[RC_ScopeUploads] / r,
         c[RC_LightsUploads] / r, c[RC_MeshUploads] / r, c[RC_TexUploads] / r, (unsigned long long) c[RC_RingWaits]);
  printf("GLRnrDriver ResExtensa refused:");
  for (int i = 0; i < RR_N; ++i) printf(" %s %llu", s_rex_refusal_names[i], (unsigned long long) mRexRefusals[i]);
  printf("\n");
}

void GLRnrDriver::FreeRexGL()
{
  ReleaseRex();
  if (mRexUBO[0]) glDeleteBuffers(5, mRexUBO);
  std::fill(mRexUBO, mRexUBO + 5, 0);
  mTexBlockRender = 0;
  bTexBlockLast   = false;
  free_ring();
  bRingFailed = false;
  for (RexLabel &L : mRexLabels)
  {
    if (L.fUBO[0]) glDeleteBuffers(2, L.fUBO);
    L.fUBO[0] = L.fUBO[1] = 0;
  }
  mRexVAO = 0;
  mHeldMesh   = mHeldPoints = 0;
  mVAOAttribs = 0;
  if (mRexStore && --mRexStore->fDrivers == 0)
  {
    for (auto &[rd, m] : mRexStore->fMeshes) Delete(m);
    for (auto &kind : mRexStore->fPrograms)
      for (GLuint p : kind) if (p) glDeleteProgram(p);
    rex_stores().erase(mEye);
  }
  mRexStore = 0;
}

void GLRnrDriver::ReceiveNextRender(RnrRexReceiver* r)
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

ULong64_t gled::SetRnrRows(Bool_t on)
{
  std::lock_guard<std::mutex> lock(rex_drivers_mutex());
  ULong64_t n = 0;
  for (GLRnrDriver *d : rex_drivers())
  {
    d->SetRowsOn(on);
    n += d->RowsDrawn();
  }
  return n;
}

void gled::SetRnrCensus(Bool_t on)
{
  std::lock_guard<std::mutex> lock(rex_drivers_mutex());
  for (GLRnrDriver *d : rex_drivers()) d->SetCensusOn(on);
}

ULong64_t gled::RnrCensus(const char* glass, const char* what)
{
  std::lock_guard<std::mutex> lock(rex_drivers_mutex());
  ULong64_t n = 0;
  for (GLRnrDriver *d : rex_drivers()) n += d->CensusCount(glass, what);
  return n;
}

ULong64_t gled::SetRnrRex(Bool_t on)
{
  std::lock_guard<std::mutex> lock(rex_drivers_mutex());
  ULong64_t n = 0;
  for (GLRnrDriver *d : rex_drivers())
  {
    d->SetRexOn(on);
    n += d->RexDrawn();
  }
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

void GLRnrDriver::check_deferred_frame(A_Rnr* rnr)
{
  // The replay draws at the PM stack's frame; a PreDraw that moves the
  // modelview without pushing a PM entry would be drawn elsewhere.
  if ( ! modelview_is_pm_stack())
    printf("GLRnrDriver::check_deferred_frame GL modelview differs from the PM stack at blended %s.\n",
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

