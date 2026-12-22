// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "HoverPercepto.h"
#include "Cortex.h"
#include <Glasses/ZNode.h>

#include <TMath.h>
#include <cmath>

using namespace gled;

void HoverPercepto::Perceive(Impressio& imp, Cortex& cx)
{
  Impressio::Hand &I = imp.fHand[mHand];
  if ( ! imp.bFocused)
  {
    mHover = 0;
    bAsk = bGot = false;
    return;
  }
  if ( ! imp.Located()) return;

  if (bGot)
  {
    mHover = mGotHover;
    mName  = mGotName;
    mDist  = mGotDist;
    bGot   = false;
  }
  if (imp.fFrame % 4 == 2 * mHand)
  {
    const Datum &d = imp.fData[mHand];
    if ( ! d.Valid(1))
    {
      mHover = 0;
      mFrame = -1000;
      bAsk   = false;
    }
    else
    {
      const ZTrans &aim = d.fPose[1];
      const ZTrans  rfw = cx.fRig.RefFromWorld();
      ZTrans last(rfw);
      last *= mAim;
      ZPoint a = last.GetBaseVec(3), b = aim.GetBaseVec(3);
      a.Normalize(); b.Normalize();
      if (imp.fFrame - mFrame >= 30 || last.GetPos().Distance(aim.GetPos()) > 0.003 ||
          a.Dot(b) < std::cos(0.3 * TMath::DegToRad()))
      {
        mAskAim = aim;
        bAsk    = true;
        ZTrans inv(rfw);
        inv.Invert();
        mAim   = inv * aim;
        mFrame = imp.fFrame;
      }
    }
  }
  I.fHover = mHover;
  if (mHover)
  {
    I.fHoverName = mName;
    I.fLaserLen  = mDist;
  }
}

void HoverPercepto::AfterHandOver(Cortex& cx)
{
  if ( ! bAsk) return;
  bAsk = false;
  ZNode *node = cx.Fx().Pick(mAskAim, false, 0, &mGotDist);
  mGotHover = node ? node->GetSaturnID() : 0;
  if (node) { GLensReadHolder _lck(node); mGotName = node->GetName(); }
  bGot = true;
}
