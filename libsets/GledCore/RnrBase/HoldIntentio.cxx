// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "HoldIntentio.h"
#include "Cortex.h"
#include <Glasses/PupilInfo.h>
#include <Glasses/ZNode.h>
#include <Glasses/ZRlHandleStyle.h>
#include <Stones/ZMIR.h>

#include <TMath.h>
#include <TPRegexp.h>

#include <cmath>
#include <cstdio>
#include <memory>

using namespace gled;

namespace
{
  HVectorD axis_of(const HTransD& t, int i) { return HVectorD(t.CM(0, i), t.CM(1, i), t.CM(2, i)); }
}

UChar_t HoldIntentio::Hold::HandleState() const
{
  return bCarry ? (bAdjust ? ZRlHandleStyle::S_CarryAdjust : ZRlHandleStyle::S_CarryMove)
                : (bAdjust ? ZRlHandleStyle::S_Adjust      : ZRlHandleStyle::S_Move);
}

bool HoldIntentio::Hold::Same(const State& s) const
{
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 4; ++j)
      if (std::abs(fLocal.CM(i, j) - s.fLocal.CM(i, j)) > 1e-4) return false;
  for (int i = 0; i < 3; ++i)
    if (std::abs(fKnobs[i].fValue - s.fValue[i]) > 1e-6 * (std::abs(s.fValue[i]) + 1)) return false;
  return true;
}

//==============================================================================

void HoldIntentio::Intend(Impressio& imp, Cortex& cx)
{
  Hold &H = mHold;
  if ( ! imp.bFocused)
  {
    // The Cortex has cleared its Tabula.
    H = Hold();
    bHandDown = bUpper = false;
    return;
  }
  Impressio::Hand &I = imp.fHand[mHand];
  const Datum     &d = imp.fData[mHand];

  // B or Y pressed while the hand holds, until it is up: a short press
  // toggles carrying, a long one puts the node back as it was taken.
  if (I.fUpper.bDown) bUpper = H.fId && Take(cx, mHand, Impressio::P_Upper);
  if (bUpper)
  {
    upper(cx, I.fUpper);
    if (I.fUpper.bUp) { GiveBack(cx, mHand, Impressio::P_Upper); bUpper = false; }
  }

  // Unless XrPick is off, a free grip closing next to a node, without a
  // spirit, takes it. A hold's other button pressed too adjusts it; it is let
  // go when both are up.
  const bool grab      = I.bGrab && d.Valid(0);
  const bool grip_down = grab && ! bHandDown;
  const bool trig_down = I.bTrigger && I.bTriggerChanged;
  bHandDown = grab;
  if (H.fId)
  {
    possess(cx);
    if (grip_down && Mine(cx, mHand, Impressio::P_Squeeze)) H.bGrip = true;
    if (trig_down && Mine(cx, mHand, Impressio::P_Trigger)) H.bTrig = true;
    if ( ! grab)       H.bGrip = false;
    if ( ! I.bTrigger) H.bTrig = false;
    if ( ! H.bGrip && ! H.bTrig)
    {
      let_go(cx);
    }
    else
    {
      const bool adjust = H.bGrip && H.bTrig;
      if (adjust != H.bAdjust)
      {
        push_state();
        H.bAdjust = adjust;
        if (adjust) for (auto &dl : H.fDials) dl.Reset();
        else        H.bRetake = true;
        cx.Fx().Buzz(mHand, 0.25f);
      }
    }
  }
  else if (grip_down && Free(cx, mHand, Impressio::P_Squeeze) && ! cx.Fx().Spirit() &&
           cx.Fx().Info()->GetXrPick() != PupilInfo::XP_Off)
  {
    ZNode *refused = 0;
    if (ZNode *node = cx.Fx().Pick(d.fPose[0], true, &refused, 0))
      start(cx, node, false, I.bTrigger && Free(cx, mHand, Impressio::P_Trigger));
    else if (refused)
      refuse(cx, false, refused, "the headset rides it or a node in it");
  }
}

void HoldIntentio::Act(Impressio& imp, Cortex& cx)
{
  Hold &H = mHold;
  Impressio::Hand &I = imp.fHand[mHand];
  const Datum &d = imp.fData[mHand];
  bWaiting = false;
  if (imp.bFocused && imp.Located())
  {
    // The trigger takes on its laser what the panel and the scene left.
    if ( ! H.fId && I.bTrigger && I.bTriggerChanged && Free(cx, mHand, Impressio::P_Trigger) &&
         cx.Fx().Info()->GetXrPick() != PupilInfo::XP_Off)
      take_on_laser(imp, cx);

    // The held node follows its hand, or is adjusted.
    const int pose = H.bLaser ? 1 : 0;
    if (H.fId && d.Valid(pose))
    {
      ZNode *node = 0;
      if (H.bTake && ! take(cx, d.fPose[pose]))
      {
        H.fId = 0;
      }
      else if (H.bAdjust)
      {
        adjust(cx, d.fPose[1], d.Valid(1));
      }
      else if (mOther && mOther->mActed != imp.fFrame &&
               (node = dynamic_cast<ZNode*>(cx.Fx().Lens(H.fId))) && other_ancestor(node))
      {
        // The other hand acts later in this frame and holds an ancestor: move
        // after it, from the ancestor's place it sends.
        bWaiting = true;
        mWaitPose = d.fPose[pose];
      }
      else
      {
        move(cx, d.fPose[pose], imp.fFrame);
      }
    }
    if ( ! H.fId) let_go(cx);
  }

  report(imp);
  mActed = imp.fFrame;
  if (mOther && mOther->bWaiting)
  {
    mOther->bWaiting = false;
    mOther->move(cx, mOther->mWaitPose, imp.fFrame);
    mOther->report(imp);
  }
}

void HoldIntentio::report(Impressio& imp)
{
  // What the hold came to, for the overlay and the memory.
  Hold &H = mHold;
  Impressio::Hand &I = imp.fHand[mHand];
  if (H.fId) I.fLaserLen = H.bLaser ? H.fLen : 0.1;
  if ( ! H.fId || H.bTake) return;
  I.fHeld  = H.fId;
  I.fState = H.HandleState();
  I.bLaser = H.bLaser;
  I.fHeldLocal = H.fLocal;
  I.bHeldSent  = H.bSent;
  H.bSent      = false;
  for (int i = 0; i < 3; ++i)
  {
    I.fValue[i] = H.fLocal.CM(i, 3);
    I.fValue[3 + i] = H.fKnobs[i].Shown(H.fKnobs[i].fValue);
    if (H.fKnobs[i].fInfo) I.fName[i] = H.fKnobs[i].fInfo->fName;
  }
  if ( ! H.fUndo.empty())
  {
    const Hold::State &b = H.fUndo.back();
    I.bBack = true;
    for (int i = 0; i < 3; ++i) { I.fBack[i] = b.fLocal.CM(i, 3); I.fBack[3 + i] = H.fKnobs[i].Shown(b.fValue[i]); }
  }
  place_readout(imp);
  I.fHeldAt = H.fAt;
  I.fReadoutSide[0] = H.fSide[0];
  I.fReadoutSide[1] = H.fSide[1];
}

void HoldIntentio::place_readout(const Impressio& imp)
{
  // The readout goes beside the held point, on its side toward the head's
  // line of sight; it changes side when the point crosses that line by 5
  // degrees. With both hands holding, it goes outward.
  Hold        &H = mHold;
  const Datum &d = imp.fData[mHand], &head = imp.fData[Datum::S_Head];
  const int pose = H.bLaser ? 1 : 0;
  if (d.Valid(pose))
  {
    const HTransD &t = d.fPose[pose];
    H.fAt = t.GetPos();
    if (H.bLaser)
    {
      HVectorD z = t.GetBaseVec(3);
      z.Normalize();
      H.fAt -= z * H.fLen;
    }
  }
  if (mOther && mOther->mHold.fId) H.fSide[0] = mHand ? 1 : -1;
  if ( ! head.Valid(0)) return;

  const HTransD &h = head.fPose[0];
  HVectorD r = h.GetBaseVec(1), u = h.GetBaseVec(2), f = h.GetBaseVec(3);
  r.Normalize(); u.Normalize(); f.Normalize();
  HVectorD v = H.fAt;
  v -= h.GetPos();
  const Double_t ahead = -v.Dot(f), b = std::tan(5 * TMath::DegToRad());
  if (ahead < 0.05) return;
  const Double_t tx = v.Dot(r) / ahead, ty = v.Dot(u) / ahead;
  if ( ! (mOther && mOther->mHold.fId))
  {
    if      (tx >  b) H.fSide[0] = -1;
    else if (tx < -b) H.fSide[0] =  1;
  }
  if      (ty >  b) H.fSide[1] = -1;
  else if (ty < -b) H.fSide[1] =  1;
}

void HoldIntentio::possess(Cortex& cx)
{
  // While it holds: the hand's squeeze, trigger and aim, each as soon as
  // no other intentio has it; and its laser does not hover.
  Take(cx, mHand, Impressio::P_Squeeze);
  Take(cx, mHand, Impressio::P_Trigger);
  Take(cx, mHand, Impressio::P_Aim);
  Ask(cx, Impressio::K_Hover, mHand, Impressio::S_Suppressed);
}

void HoldIntentio::let_go(Cortex& cx)
{
  mHold.fId = 0;
  GiveBack(cx, mHand, Impressio::P_Squeeze);
  GiveBack(cx, mHand, Impressio::P_Trigger);
  GiveBack(cx, mHand, Impressio::P_Aim);
  Withdraw(cx, Impressio::K_Hover, mHand);
}

//==============================================================================

bool HoldIntentio::take_on_laser(const Impressio& imp, Cortex& cx)
{
  const Datum &d = imp.fData[mHand];
  const Impressio::Hand &I = imp.fHand[mHand];
  if ( ! d.Valid(1)) return false;
  // When the hover's answer stands for this aim, take the node the laser shows
  // lit; else pick.
  ZNode *refused = 0, *node = 0;
  if (I.bHoverCurrent)
  {
    if (I.fHover) node = dynamic_cast<ZNode*>(cx.Fx().Lens(I.fHover));
    else if (I.fHoverRefused) refused = dynamic_cast<ZNode*>(cx.Fx().Lens(I.fHoverRefused));
  }
  else
  {
    node = cx.Fx().Pick(d.fPose[1], false, &refused, 0);
  }
  if ( ! node && refused) refuse(cx, true, refused, "the headset rides it or a node in it");
  return node && start(cx, node, true, imp.fHand[mHand].bGrab && d.Valid(0) &&
                                      Free(cx, mHand, Impressio::P_Squeeze));
}

bool HoldIntentio::start(Cortex& cx, ZNode* node, bool laser, bool other_down)
{
  // The hold is taken at its first move, when the frame's placement is known.
  // With the hand's other button already down it starts adjusting.
  const ID_t id = node->GetSaturnID();
  if (mOther && mOther->mHold.fId == id) { refuse(cx, laser, node, "the other hand holds it"); return false; }
  Hold &H = mHold;
  H = Hold();
  H.fId     = id;
  H.bLaser  = laser;
  H.bGrip   = ! laser || other_down;
  H.bTrig   = laser || other_down;
  H.bAdjust = other_down;
  H.bTake   = true;
  H.fSide[0] = mHand ? 1 : -1;   // Outward, until the point is off the line of sight.
  possess(cx);
  cx.Fx().Buzz(mHand);
  printf("PupilXr: %s %s took %s.\n", mHand ? "right" : "left", laser ? "laser" : "grip", node->Identify().Data());
  fflush(stdout);
  return true;
}

void HoldIntentio::refuse(Cortex& cx, bool laser, ZNode* node, const char* why)
{
  cx.Fx().Refuse(mHand);
  printf("PupilXr: %s %s did not take %s: %s.\n", mHand ? "right" : "left", laser ? "laser" : "grip",
         node->Identify().Data(), why);
  fflush(stdout);
}

bool HoldIntentio::take(Cortex& cx, const HTransD& pose)
{
  Hold      &H  = mHold;
  PupilInfo *pi = cx.Fx().Info();
  ZNode     *node = dynamic_cast<ZNode*>(cx.Fx().Lens(H.fId));
  if ( ! node || ! node->GetParent()) return false;

  std::unique_ptr<HTransD> pw(cx.Fx().ToPupilFrame(node->GetParent()));
  if ( ! pw) return false;

  // Slowly, 20 cm, 60 and 90 degrees double a value; dead zones of 8 mm and
  // 2 degrees; PupilInfo scales both.
  Float_t zone, rate;
  {
    GLensReadHolder _lck(pi);
    zone = pi->GetXrDialZone();
    rate = TMath::Max(pi->GetXrDialRate(), 1e-3f);
  }
  const Double_t deg = TMath::DegToRad();
  H.fDials[0] = YrDial(0.008 * zone,   0.20 / M_LN2 / rate,      0.25, 1, 5);
  H.fDials[1] = YrDial(2 * deg * zone, 60 * deg / M_LN2 / rate, 1.5,  1, 0.5);
  H.fDials[2] = YrDial(2 * deg * zone, 90 * deg / M_LN2 / rate, 2,    1, 0.5, true);

  GLensReadHolder _lck(node);
  H.fLocal = node->RefTrans();
  H.fGrab.Take(pose, cx.fRig.RefFromWorld(), *pw, H.fLocal);
  find_knobs(cx, node);
  H.fUndo.clear();
  push_state();
  H.bTake = H.bRetake = H.bSent = false;
  return true;
}

ZNode* HoldIntentio::other_ancestor(ZNode* node) const
{
  // The node's ancestor that the other hand holds, or 0.
  if ( ! mOther || ! mOther->mHold.fId) return 0;
  for (ZNode *p = node->GetParent(); p; p = p->GetParent())
    if (p->GetSaturnID() == mOther->mHold.fId) return p;
  return 0;
}

void HoldIntentio::move(Cortex& cx, const HTransD& pose, Long64_t frame)
{
  // The held node follows the hand or the laser, rigidly. Unless carried, it
  // is taken again at every frame, so a change of the placement leaves it.
  Hold &H = mHold;
  ZNode *node = dynamic_cast<ZNode*>(cx.Fx().Lens(H.fId));
  if ( ! node || ! node->GetParent()) { H.fId = 0; return; }

  std::unique_ptr<HTransD> pw(cx.Fx().ToPupilFrame(node->GetParent()));
  if ( ! pw) return;
  // An ancestor the other hand moved in this frame may not be at its new place
  // in the lenses yet: the parent is moved by the ancestor's motion from where
  // the lenses have it.
  ZNode *a = other_ancestor(node);
  std::unique_ptr<HTransD> ap(a && mOther->mMoved == frame ? cx.Fx().ToPupilFrame(a->GetParent()) : 0);
  if (ap)
  {
    {
      GLensReadHolder _lck(a);
      *ap *= a->RefTrans();
    }
    ap->Invert();
    HTransD moved(mOther->mHold.fGrab.World());
    moved *= *ap;
    moved *= *pw;
    *pw = moved;
  }
  const HTransD rfw = cx.fRig.RefFromWorld();
  if (H.bRetake)       { H.fGrab.Take(pose, rfw, *pw, H.fLocal); H.bRetake = false; }
  else if ( ! H.bCarry) H.fGrab.Stay(rfw);
  H.fLocal = H.fGrab.Local(pose, rfw, *pw, &H.fLen);
  std::unique_ptr<ZMIR> mir(node->S_SetTrans(H.fLocal));
  cx.Fx().Send(*mir);
  H.bSent = true;
  mMoved = frame;
}

void HoldIntentio::adjust(Cortex& cx, const HTransD& aim, bool aim_valid)
{
  // The node stays put; the aim's height, pitch and roll, clockwise as the
  // hand sees it, work the knobs.
  Hold &H = mHold;
  if ( ! aim_valid) return;
  ZGlass *lens = cx.Fx().Lens(H.fId);
  if ( ! lens) { H.fId = 0; return; }

  const HVectorD f = axis_of(aim, 2) * -1.0, x = axis_of(aim, 0), y = axis_of(aim, 1);
  const Double_t q[3] = { aim.CM(1, 3), std::asin(TMath::Range(-1.0, 1.0, f.y)), -std::atan2(x.y, y.y) };
  for (int i = 0; i < 3; ++i)
  {
    Knob &k = H.fKnobs[i];
    const Double_t v = H.fDials[i].Step(q[i], cx.Dt(), k.fValue);
    if ( ! k.fInfo || v == k.fValue) continue;
    // The value stays within the range, so that turning back acts at once.
    // It is sent when the value the member takes changes.
    const Double_t was = k.fValue;
    k.fValue = TMath::Range(k.fMin, k.fMax, v);
    if (k.Shown(k.fValue) != k.Shown(was)) send_knob(cx, lens, k);
  }
}

void HoldIntentio::upper(Cortex& cx, const Impressio::Press& p)
{
  Hold &H = mHold;
  if ( ! H.fId) return;
  if (p.bShort)
  {
    H.bCarry = ! H.bCarry;
    cx.Fx().Buzz(mHand, 0.25f);
  }
  if (p.bLong && ! H.fUndo.empty())
  {
    // Back to the last state, or to the one before when nothing changed
    // since; the transform and the knobs, then held from there.
    ZNode *node = dynamic_cast<ZNode*>(cx.Fx().Lens(H.fId));
    if ( ! node) return;
    if (H.fUndo.size() > 1 && H.Same(H.fUndo.back())) H.fUndo.pop_back();
    const Hold::State &s = H.fUndo.back();
    std::unique_ptr<ZMIR> mir(node->S_SetTrans(s.fLocal));
    cx.Fx().Send(*mir);
    H.bSent   = true;
    H.fLocal  = s.fLocal;
    H.bRetake = true;
    for (int i = 0; i < 3; ++i)
    {
      Knob &k = H.fKnobs[i];
      if ( ! k.fInfo || k.fValue == s.fValue[i]) continue;
      k.fValue = s.fValue[i];
      send_knob(cx, node, k);
    }
    for (auto &dl : H.fDials) dl.Reset();
    cx.Fx().Buzz(mHand, 0.8f, 60000000);
  }
}

void HoldIntentio::push_state()
{
  Hold &H = mHold;
  Hold::State s { H.fLocal, { H.fKnobs[0].fValue, H.fKnobs[1].fValue, H.fKnobs[2].fValue } };
  if ( ! H.fUndo.empty() && H.Same(H.fUndo.back())) return;
  if (H.fUndo.size() >= 64) H.fUndo.erase(H.fUndo.begin() + 1);
  H.fUndo.push_back(s);
}

void HoldIntentio::send_knob(Cortex& cx, ZGlass* lens, const Knob& k)
{
  ZMIR mir(lens);
  k.fInfo->fSetMethod->ImprintMir(mir);
  GledNS::stream_value(mir, k.fType, k.Shown(k.fValue));
  cx.Fx().Send(mir);
}

Double_t HoldIntentio::Knob::Shown(Double_t v) const
{
  return bIntegral ? std::round(v) : v;
}

void HoldIntentio::find_knobs(Cortex& cx, ZGlass* lens)
{
  // Finds the numeric members named in PupilInfo::XrKnobs that the lens has
  // and can set, with their ranges and values. Called with the lens read-locked.
  Hold      &H  = mHold;
  PupilInfo *pi = cx.Fx().Info();
  TString names;
  {
    GLensReadHolder _lck(pi);
    names = pi->GetXrKnobs();
  }
  TPMERegexp re("[\\s,]+");
  const Int_t n = names.IsWhitespace() ? 0 : re.Split(names.Strip(TString::kBoth));
  for (int i = 0; i < 3; ++i)
  {
    Knob &k = H.fKnobs[i];
    k = Knob();
    if (i >= n || re[i] == "-") continue;
    GledNS::DataMemberInfo *dmi = lens->VGlassInfo()->FindDataMemberInfo(re[i], true, false);
    const Int_t type = dmi ? GledNS::numeric_type(dmi->fType) : 0;
    if ( ! type || ! dmi->fSetMethod || dmi->fOffset < 0) continue;
    k.fInfo = dmi;
    k.fType = type;
    GledNS::numeric_type_limits(type, k.fMin, k.fMax, k.bIntegral);
    if (dmi->fMin != 0 || dmi->fMax != 0) { k.fMin = dmi->fMin; k.fMax = dmi->fMax; }
    k.fValue = GledNS::peek_value(dmi->Address(lens), type);
  }
}
