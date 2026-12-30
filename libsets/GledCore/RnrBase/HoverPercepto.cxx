// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "HoverPercepto.h"
#include "Cortex.h"

#include <TMath.h>
#include <cmath>

using namespace gled;

void HoverPercepto::Perceive(Impressio& imp, Cortex& cx)
{
  Impressio::Hand &I = imp.fHand[mHand];
  if ( ! imp.bFocused)
  {
    mHover = mRefused = 0;
    bAsk = bPending = bGot = false;
    mAsked.reset();
    return;
  }
  if ( ! imp.Located()) return;

  if (bGot)
  {
    mHover = mGot.fNode;
    mRefused = mGot.fRefused;
    mName = mGot.fName;
    mDist = mGot.fDist;
    bWalked = mGot.bWalked;
    bGot = false;
  }
  const Datum &d = imp.fData[mHand];
  if ( ! d.Valid(1))
  {
    mHover = mRefused = 0;
    mFrame = -1000;
    bAsk = false;
  }
  else
  {
    const HTransD &aim = d.fPose[1];
    const HTransD rfw = cx.fRig.RefFromWorld();
    HTransD last(rfw);
    last *= mAim;
    HVectorD a = last.GetBaseVec(3), b = aim.GetBaseVec(3);
    a.Normalize(); b.Normalize();
    const Double_t moved = last.GetPos().Distance(aim.GetPos()), cos_turn = a.Dot(b);
    const Long64_t since = imp.fFrame - mFrame;
    // The answer shown stands for this aim when it answers the last ask, made at
    // most 2 frames ago or with the laser within 1 cm and 1 degree of it since.
    I.bHoverCurrent = mFrame >= 0 && ! bPending &&
                      (since <= 2 || (moved < 0.01 && cos_turn > std::cos(TMath::DegToRad())));
    const bool slot = ! bWalked || imp.fFrame % 4 == 2 * mHand;
    if (slot && ( ! bPending || since >= 3) &&
        (since >= (bWalked ? 30 : 8) || moved > 0.003 || cos_turn < std::cos(0.3 * TMath::DegToRad())))
    {
      mAskAim = aim;
      bAsk = true;
      HTransD inv(rfw);
      inv.Invert();
      mAim = inv * aim;
      mFrame = imp.fFrame;
    }
  }
  I.fHover = mHover;
  if (mHover)
  {
    I.fHoverName = mName;
    I.fLaserLen = mDist;
  }
  else
  {
    I.fHoverRefused = mRefused;
  }
}

void HoverPercepto::AfterHandOver(Cortex& cx)
{
  if ( ! bAsk) return;
  bAsk = false;
  // A new ask drops the last one, whose answer may still be pending. The
  // answer may come before AskPick returns, so the lambda does not use mAsked.
  bPending = true;
  mAsked.reset();
  mAsked = cx.Fx().AskPick(mAskAim, [this](const PickAnswer& a) { mGot = a; bGot = true; bPending = false; });
}
