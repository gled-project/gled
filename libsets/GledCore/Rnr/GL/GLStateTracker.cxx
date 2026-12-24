// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLStateTracker.h"
#include "GLRnrDriver.h"
#include "GLValidation.h"
#include "ZGlBlending_GL_Rnr.h"
#include <RnrBase/RnrRules.h>
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlLightModel.h>

#include <algorithm>
#include <mutex>

using namespace gled;

// The state stacks of the mods of backend.uses, kept beside GL and equal to it at every draw; validation verifies
// that.

namespace
{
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

GLStateTracker::GLStateTracker(GLRnrDriver& rd) : fRD(rd)
{
  bStacksActive = bStacksSetUp = false;
  RNR_INSTRUMENT(bValidateStacks = false);
  mBlendStack   = -1;
  mStacksNUses  = 0;

  mLightsSerial    = mRenderStateLightsAt = 0;
  mRenderState     = -1;
  bRenderStateUsed = false;

  mUnit0      = 0;
  bUnit0Known = true;
}

GLStateTracker::~GLStateTracker()
{
  for (StateStack &f : mStateStacks)
  {
    for (ZGlass *g : f.fEntries)     delete g;
    for (ZGlass *g : f.fBase)        delete g;
    RNR_INSTRUMENT(for (ZGlass *g : f.fFirstBottom) delete g);
  }
}

void GLStateTracker::BeginRender()
{
  mTexStack.clear();
  mUnit0      = 0;
  bUnit0Known = false;
  if (bRenderStateUsed)
  {
    for (StateStack &f : mStateStacks) f.fContentIds.clear();
    mLightsIds.clear();
    mRenderStateIds.clear();
    mRenderStateKey.clear();
    bRenderStateUsed = false;
  }
}

void GLStateTracker::BeginStacks()
{
  bStacksActive = true;
  RNR_INSTRUMENT(bValidateStacks = fRD.bValidation && ! fRD.bInPicking);
  stacks_begin();
}

void GLStateTracker::EndRender()
{
  bStacksActive = false;
  RNR_INSTRUMENT(bValidateStacks = false);
}

void GLStateTracker::Unwind()
{
  mTexStack.clear();
  mUnit0      = 0;
  bUnit0Known = false;
  if ( ! bStacksActive) return;
  for (StateStack &f : mStateStacks)
  {
    f.fTop = 0;
    f.fFuncs.fToGL(f.entry(0), &fRD);
  }
}

void GLStateTracker::RegisterState(FID_t fid, const GLStateFuncs& f)
{
  std::lock_guard<std::mutex> lock(state_registry_mutex());
  state_registry().emplace_back(fid, f);
}

void GLStateTracker::stacks_setup()
{
  // Again when a libset loaded later adds to backend.uses; stacks are kept.
  static std::set<GledNS::ClassInfo*> s_warned;
  bStacksSetUp = true;
  RnrRules *rules = RnrRules::Find(fRD.mRnrName);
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
        printf("GLStateTracker::stacks_setup %s is in backend.uses but its GL renderer has no GLStateRegistration; "
               "its mods are not applied.\n", ci->fName.Data());
      continue;
    }
    StateStack f { ci, r->second, {}, {}, {}, {}, 0, {}, {} };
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
      printf("GLStateTracker::stacks_setup %s has a GLStateRegistration but no rules file names it in backend.uses; "
             "its mods restore nothing.\n", ci->fName.Data());
  }
}

void GLStateTracker::stacks_begin()
{
  // The bottom is the GL state now, after the pupil's set-up.
  if ( ! bStacksSetUp)
  {
    stacks_setup();
  }
  else if (RnrRules *rules = RnrRules::Find(fRD.mRnrName))
  {
    if (rules->GetNBackendUses() != mStacksNUses) stacks_setup();
  }
  // FromGL reads every group with glGet, each render and in every mode.
  for (StateStack &f : mStateStacks)
  {
    f.fTop = 0;
    f.fFuncs.fFromGL(f.entry(0), &fRD);
    f.fFuncs.fCopy(f.fBase.data(), f.entry(0));
    f.fContent[0] = -1;
    f.fSet[0]     = 0;
  }
  RNR_INSTRUMENT(if (bValidateStacks) fRD.mValidation->StacksBegin());
}

GLStateTracker::StateStack* GLStateTracker::find_state_stack(GledNS::ClassInfo* ci)
{
  // The stack of the nearest class up the parent chain: a subclass of a mod shares its parent's.
  for ( ; ci != 0; ci = ci->GetParentCI())
    for (StateStack &f : mStateStacks)
      if (f.fCI == ci) return &f;
  return 0;
}

void GLStateTracker::stack_warn(const TString& msg)
{
  if (mStateWarned.insert(msg).second) printf("%s\n", msg.Data());
}

void GLStateTracker::PushState(A_Rnr* rnr, ZGlass* mod)
{
  StateStack *s = bStacksActive ? find_state_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  RNR_INSTRUMENT(if (bValidateStacks) fRD.mValidation->NoteStackCall(*s, "push", rnr));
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
  RNR_INSTRUMENT(if (bValidateStacks) fRD.mValidation->CompareStacks(rnr, GLValidation::CW_AfterPre));
}

void GLStateTracker::ApplyUnscoped(A_Rnr* rnr, ZGlass* mod)
{
  StateStack *s = bStacksActive ? find_state_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  RNR_INSTRUMENT(if (bValidateStacks) fRD.mValidation->NoteStackCall(*s, "draw", rnr));
  s->fFuncs.fApply(s->entry(s->fTop), mod);
  s->fContent[s->fTop] = -1;
  s->fSet[s->fTop]    |= s->fFuncs.fGroups(mod);
  RNR_INSTRUMENT(if (bValidateStacks) fRD.mValidation->CompareStacks(rnr, GLValidation::CW_AfterDraw));
}

void GLStateTracker::PopState(A_Rnr* rnr, ZGlass* mod)
{
  StateStack *s = bStacksActive ? find_state_stack(mod->VGlassInfo()) : 0;
  if ( ! s) return;
  RNR_INSTRUMENT(if (bValidateStacks) fRD.mValidation->NoteStackCall(*s, "pop", rnr));
  if (s->fTop == 0)
  {
    stack_warn(TString::Format("GLStateTracker::PopState state stack of %s empty at the pop of %s.",
                              s->fCI->fName.Data(), mod->Identify().Data()));
    return;
  }
  // Crossed pairs (pre A, pre B, post A) pop the top anyway, as glPopAttrib did.
  if (s->fPushers[s->fTop] != mod)
  {
    stack_warn(TString::Format("GLStateTracker::PopState state stack of %s: the pop of %s does not match its push.",
                              s->fCI->fName.Data(), mod->Identify().Data()));
  }
  --s->fTop;
  s->fFuncs.fToGL(s->entry(s->fTop), &fRD);
  RNR_INSTRUMENT(if (bValidateStacks) fRD.mValidation->CompareStacks(rnr, GLValidation::CW_AfterPost));
}

ZGlass* const* GLStateTracker::StateTop(GledNS::ClassInfo* ci)
{
  StateStack *s = bStacksActive ? find_state_stack(ci) : 0;
  return s ? s->entry(s->fTop) : 0;
}

void GLStateTracker::reset_stacks_to_base()
{
  for (StateStack &f : mStateStacks)
  {
    f.fTop = 0;
    f.fFuncs.fCopy(f.entry(0), f.fBase.data());
    f.fContent[0] = -1;
    f.fSet[0]     = 0;
  }
}

Int_t GLStateTracker::CurrentRenderState(UChar_t extra_bits)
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
    mRenderStateLamps.clear();
    for (Int_t l = 0; l < fRD.mMaxLamps; ++l)
      if (fRD.mLampsOn & (1u << l)) mRenderStateLamps.push_back(fRD.mLampTable[l]);
    mRenderStateBytes.clear();
    for (const RnrLamp &l : mRenderStateLamps) AppendBytes(mRenderStateBytes, l);
    mRenderStateClipPlanes.clear();
    for (Int_t i = 0; i < fRD.mMaxClipPlanes; ++i)
    {
      if ( ! (fRD.mClipTable.fOn & (1u << i))) continue;
      mRenderStateClipPlanes.resize(i + 1, { 0, 0, 0, 0 });
      std::copy_n(fRD.mClipTable.fGlobal[i], 4, mRenderStateClipPlanes[i].begin());
      AppendBytes(mRenderStateBytes, i, mRenderStateClipPlanes[i]);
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
  if (extra_bits == 0) return mRenderState;
  // The extra bits add a byte to the key of whole Int_ts, so the key never equals one without them.
  mRenderStateBytes.assign(reinterpret_cast<const char*>(mRenderStateKey.data()),
                           mRenderStateKey.size() * sizeof(Int_t));
  mRenderStateBytes += (char) extra_bits;
  return mRenderStateIds.emplace(mRenderStateBytes, mRenderStateIds.size()).first->second;
}

//==============================================================================
// The traversal's questions
//==============================================================================

bool GLStateTracker::BlendingOn()
{
  if ( ! bStacksActive || mBlendStack < 0) return false;
  StateStack &f = mStateStacks[mBlendStack];
  return (f.fSet[f.fTop] & ZGlBlending_GL_Rnr::G_Blend) &&
         static_cast<ZGlBlending*>(f.entry(f.fTop)[0])->GetBlendOp() == ZRnrModBase::O_On;
}

UChar_t GLStateTracker::TransparentPass()
{
  if ( ! bStacksActive || mBlendStack < 0 || fRD.bInPicking || fRD.bInDLRebuild) return RnrDriver::TP_None;
  StateStack &f = mStateStacks[mBlendStack];
  if ( ! (f.fSet[f.fTop] & ZGlBlending_GL_Rnr::G_Blend)) return RnrDriver::TP_Sorted;
  switch (static_cast<ZGlBlending*>(f.entry(f.fTop)[0])->GetRnrAlgo())
  {
    case ZGlBlending::RA_Sorted:  return RnrDriver::TP_Sorted;
    case ZGlBlending::RA_Ordered: return RnrDriver::TP_Ordered;
    default:                      return RnrDriver::TP_None;
  }
}

bool GLStateTracker::BackFacesCulled()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  if ( ! lm) return false;
  const ZGlLightModel &l = *static_cast<ZGlLightModel*>(lm[0]);
  return l.GetFaceCullOp() == ZRnrModBase::O_On && l.GetFaceCullMode() != GL_FRONT && l.GetFrontFace() == GL_CCW;
}

bool GLStateTracker::FacesAsLines()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  if ( ! lm) return false;
  const ZGlLightModel &l = *static_cast<ZGlLightModel*>(lm[0]);
  // Lines face the viewer, so they cannot take the back faces' lighting, nor a face's last corner's colour.
  const bool lit = l.GetLightModelOp() == ZRnrModBase::O_On;
  return l.GetFrontMode() == GL_LINE && l.GetBackMode() == GL_LINE && l.GetFaceCullOp() != ZRnrModBase::O_On &&
         ( ! lit || ( ! l.GetLiMoTwoSide() && l.GetShadeModel() == GL_SMOOTH));
}

bool GLStateTracker::ShadesFlat()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  return lm && static_cast<ZGlLightModel*>(lm[0])->GetShadeModel() == GL_FLAT;
}

bool GLStateTracker::LightingOn()
{
  ZGlass* const *lm = StateTop(ZGlLightModel::GlassInfo());
  return lm && static_cast<ZGlLightModel*>(lm[0])->GetLightModelOp() == ZRnrModBase::O_On;
}

void GLStateTracker::RenderStateValues(RnrRenderState& st)
{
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
  st.fLamps      = mRenderStateLamps;
  st.fClipPlanes = mRenderStateClipPlanes;
}

const ZGlBlending& GLStateTracker::BlendTop()
{
  StateStack &f = mStateStacks[mBlendStack];
  return *static_cast<ZGlBlending*>(f.entry(f.fTop)[0]);
}

UInt_t GLStateTracker::BlendGroups()
{
  StateStack &f = mStateStacks[mBlendStack];
  return f.fSet[f.fTop];
}

//==============================================================================
// The texture in scope
//==============================================================================

void GLStateTracker::PushTexture(const RnrTexture* tex, bool batch_open, const GLuint* units)
{
  // Before a batch begins, an op since the flush may have changed unit 0 untold: what it applied is saved as unknown.
  mTexStack.push_back({ tex, mUnit0, batch_open && bUnit0Known, {} });
  std::copy(units, units + Renderable::TR_N, mTexStack.back().fUnits);
  mUnit0      = tex && tex->fName ? tex : 0;
  bUnit0Known = true;
}

bool GLStateTracker::PopTexture(const RnrTexture* tex, GLuint* units)
{
  if (mTexStack.empty() || mTexStack.back().fTex != tex)
  {
    stack_warn(TString::Format("GLRnrDriver::PopTexture pops texture %u with %s on top.",
                               tex ? tex->fName : 0, mTexStack.empty() ? "nothing" : "another"));
    return false;
  }
  mUnit0      = mTexStack.back().fPrev;
  bUnit0Known = mTexStack.back().bPrevKnown;
  std::copy(mTexStack.back().fUnits, mTexStack.back().fUnits + Renderable::TR_N, units);
  mTexStack.pop_back();
  return true;
}

void GLStateTracker::SetUnit0(bool tex_2d)
{
  // A renderer that tells its texture turns GL_TEXTURE_2D on exactly when the texture has a name.
  const RnrTexture *top    = mTexStack.empty() ? 0 : mTexStack.back().fTex;
  const bool        top_on = top && top->fName;
  mUnit0      = tex_2d && top_on ? top : 0;
  bUnit0Known = ! tex_2d || top_on;
}
