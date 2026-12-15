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
    return;
  }
  if ( ! imp.Located()) return;

  if (imp.fFrame % 4 == 2 * mHand)
  {
    const Datum &d = imp.fData[mHand];
    if ( ! d.Valid(1))
    {
      mHover = 0;
      mFrame = -1000;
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
        ZNode *node = cx.Fx().Pick(aim, false, 0, &mDist);
        mHover = node ? node->GetSaturnID() : 0;
        if (node) { GLensReadHolder _lck(node); mName = node->GetName(); }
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
