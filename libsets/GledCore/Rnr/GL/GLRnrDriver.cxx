// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

//______________________________________________________________________
// GLRnrDriver
//

#include "GLRnrDriver.h"
#include <RnrBase/Fl_Event_Enums.h>
#include <RnrBase/RnrRules.h>
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlColorFader.h>

#include <TMath.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <mutex>
#include <numeric>
#include <vector>

using namespace gled;

namespace
{
  // GLED_RNR_LABEL_STATS: the pupils are not deleted at exit, so their drivers print the top labels then.
  std::set<GLRnrDriver*>& label_stats_drivers() { static std::set<GLRnrDriver*> s; return s; }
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
  mStatsSum = mStatsMax = mStatsCulled = mStatsCulledParts = mStatsBlended = mStatsReplays = 0;

  const char* label_stats = getenv("GLED_RNR_LABEL_STATS");
  mLabelStatsEvery = label_stats ? atoi(label_stats) : 0;
  mLabelStatsN = mLabelStatsId = 0;
  std::fill(mLabelStatsSums, mLabelStatsSums + 14, 0);
  bQueryOpen     = false;
  mQueryPoolUsed = 0;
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

  bFoldActive = bFoldCheck = bFoldSetUp = bFoldInReplay = false;
  mFoldNUses      = 0;
  mReplayBlending = 0;
  mFoldDrawChecks = mFoldCallChecks = 0;

  mMaxLamps = 8;
  mLamps = new A_Rnr* [mMaxLamps];

  mMaxClipPlanes = 6;
  mClipPlanes = new A_Rnr* [mMaxClipPlanes];

  mLampSerials.resize(mMaxLamps);
  mClipSerials.resize(mMaxClipPlanes);
  mLightsSerial = mLabelLightsAt = 0;
  mLabel        = -1;
  bLabelUsed    = false;

  bMarkupNodes = false;

  bRedraw = false;

  mFaderStack = 0;

  // ----------------------------------------------------------------

  mQuadricStd = 0;
  mQuadricStdNoNormals = 0;
}

GLRnrDriver::~GLRnrDriver()
{
  // ~RnrDriver prints the mod reads, but its virtual call does not reach print_fold.
  if (bCheckPrograms) print_fold();
  if (mLabelStatsEvery > 0)
  {
    print_label_stats_top();
    label_stats_drivers().erase(this);
  }
  for (FoldStack &f : mFold)
  {
    for (ZGlass *g : f.fEntries)     delete g;
    for (ZGlass *g : f.fBase)        delete g;
    for (ZGlass *g : f.fFirstBottom) delete g;
  }
  delete mReplayBlending;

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
}


void GLRnrDriver::EndRender()
{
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

  if (mStatsEvery > 0)
  {
    glFinish();
    Double_t ms = 1000 * mStatsStart.TimeUntilNow().ToDouble();
    mStatsSum += ms;
    mStatsMax  = TMath::Max(mStatsMax, ms);
    mStatsCulled      += mCullCount;
    mStatsCulledParts += mCullPartCount;
    mStatsBlended     += mBlendedCount;
    mStatsReplays     += mReplayCount;
    if (++mStatsN == mStatsEvery)
    {
      printf("GLRnrDriver stats: %d renders, mean %.2f ms, max %.2f ms, mean culled %.1f lenses, %.1f parts, mean blended %.1f in %.1f replays\n",
             mStatsN, mStatsSum / mStatsN, mStatsMax, mStatsCulled / mStatsN, mStatsCulledParts / mStatsN,
             mStatsBlended / mStatsN, mStatsReplays / mStatsN);
      mStatsN = 0;
      mStatsSum = mStatsMax = mStatsCulled = mStatsCulledParts = mStatsBlended = mStatsReplays = 0;
    }
  }

  if (bMeasureDraws) end_label_stats_render();
}

void GLRnrDriver::FlushBlended()
{
  // In-order draws first, in tree order; then the rest back to front by eye-space depth.
  struct ClearGuard
  {
    GLRnrDriver *fRD;
    ~ClearGuard() { fRD->clear_blended(); }
  } _clear { this };

  bDeferBlended = false;
  if (bMeasureDraws) close_draw_queries();
  pop_to_base();
  const UInt_t n = mBlended.size();
  if (n == 0) return;

  mBlendedOrder.clear();
  mBlendedKeys.clear();
  mBlendedIdx.clear();
  for (UInt_t i = 0; i < n; ++i)
    if ( ! mBlended[i].bSorted) mBlendedOrder.push_back(i);
  for (UInt_t i = 0; i < n; ++i)
  {
    const BlendedItem &it = mBlended[i];
    if ( ! it.bSorted) continue;
    const ZTrans &v = mViewAtBegin;
    const Float_t z = v.CM(2,0)*it.fPos[0] + v.CM(2,1)*it.fPos[1] + v.CM(2,2)*it.fPos[2] + v.CM(2,3);
    // Distance along the view is -z; map the float to a monotone key, inverted for descending.
    const UInt_t u   = std::bit_cast<UInt_t>(-z);
    const UInt_t key = (u & 0x80000000u) ? ~u : (u | 0x80000000u);
    mBlendedKeys.push_back(~key);
    mBlendedIdx.push_back(i);
  }
  // Both sorts are stable. The radix sort's fixed cost of its histograms made
  // std::stable_sort faster below about 256 keys (measured, g++ -O2).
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

  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  // Consecutive draws under the same mods share one replay.
  const UInt_t no = mBlendedOrder.size();
  for (UInt_t b = 0, e; b < no; b = e)
  {
    const Int_t beg = mBlended[mBlendedOrder[b]].fModBeg;
    for (e = b + 1; e < no && mBlended[mBlendedOrder[e]].fModBeg == beg; ++e) ;
    draw_blended(b, e);
  }
  glPopMatrix();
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
    if (m.fKind == RnrOp::K_PreDraw) m.fRnr->PreDraw(this);
    else                             m.fRnr->Draw(this);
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
    it.fRnr->Draw(this);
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
      m.fRnr->PostDraw(this);
    }
    PopPM();
  }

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
    FoldStack f { ci, r->second, {}, {}, {}, {}, 0, {}, {} };
    construct_lenses(f.fEntries, ci, f.fFuncs.fNLenses);
    f.fPushers.push_back(0);
    f.fContent.push_back(-1);
    construct_lenses(f.fBase, ci, f.fFuncs.fNLenses);
    mFold.push_back(f);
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
  }
  ZGlass **e = s->entry(s->fTop);
  s->fFuncs.fCopy(e, s->entry(s->fTop - 1));
  s->fFuncs.fFold(e, mod);
  s->fPushers[s->fTop] = mod;
  s->fContent[s->fTop] = -1;
  if (bFoldCheck) fold_compare(rnr, FW_AfterPre);
}

void GLRnrDriver::FoldUnscoped(A_Rnr* rnr, ZGlass* mod)
{
  FoldStack *s = bFoldActive ? find_fold_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  if (bFoldCheck) fold_note_call(*s, "draw", rnr);
  s->fFuncs.fFold(s->entry(s->fTop), mod);
  s->fContent[s->fTop] = -1;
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
    mLabelLightsAt = mLightsSerial;
    mLabelBytes.clear();
    for (Int_t i = 0; i < mMaxLamps; ++i)      AppendBytes(mLabelBytes, mLamps[i]      ? mLampSerials[i] : 0u);
    for (Int_t i = 0; i < mMaxClipPlanes; ++i) AppendBytes(mLabelBytes, mClipPlanes[i] ? mClipSerials[i] : 0u);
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

void GLRnrDriver::begin_draw_query(Int_t draw)
{
  if (mQueryPoolUsed == mQueryPool.size())
  {
    const UInt_t n = mQueryPool.size();
    mQueryPool.resize(n + 256);
    glGenQueries(256, &mQueryPool[n]);
  }
  const GLuint q = mQueryPool[mQueryPoolUsed++];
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
    if(mLamps[i] == 0) { mLamps[i] = rnr; mLampSerials[i] = ++mLightsSerial; return i; }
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
  for(Int_t i=0; i<mMaxClipPlanes; ++i) {
    if(mClipPlanes[i] == 0) { mClipPlanes[i] = rnr; mClipSerials[i] = ++mLightsSerial; return i; }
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
  glPointSize(s);
  return s;
}

Float_t GLRnrDriver::LineWidth(Float_t width)
{
  if(width == 0)
    return -1;
  Float_t w = width*ColorFader().GetLineWidthFac();
  glLineWidth(w);
  return w;
}

