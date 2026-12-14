// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "HoverIntentio.h"
#include "Cortex.h"
#include <Glasses/PupilInfo.h>
#include <Glasses/ZNode.h>

#include <TMath.h>
#include <cmath>

using namespace gled;

namespace
{
  ZPoint pos_of(const ZTrans& t) { return ZPoint(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
  ZPoint axis_of(const ZTrans& t, int i) { return ZPoint(t.CM(0, i), t.CM(1, i), t.CM(2, i)); }
}

void HoverIntentio::Act(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused)
  {
    mHover[0] = mHover[1] = 0;
    return;
  }
  if ( ! imp.Located()) return;

  if (cx.Fx().Info()->GetXrPick() != PupilInfo::XP_Hover)
  {
    mHover[0] = mHover[1] = 0;
  }
  else if (imp.fFrame % 2 == 0)
  {
    const int    h = imp.fFrame % 4 == 0 ? 0 : 1;
    const Datum &d = imp.fData[h];
    if ( ! d.Valid(1) || ! Free(cx, h, Impressio::P_Aim))
    {
      mHover[h] = 0;
      mFrame[h] = -1000;
    }
    else
    {
      const ZTrans &aim = d.fPose[1];
      const ZTrans  rfw = cx.fRig.RefFromWorld();
      ZTrans last(rfw);
      last *= mAim[h];
      ZPoint a = axis_of(last, 2), b = axis_of(aim, 2);
      a.Normalize(); b.Normalize();
      if (imp.fFrame - mFrame[h] >= 30 || pos_of(last).Distance(pos_of(aim)) > 0.003 ||
          a.Dot(b) < std::cos(0.3 * TMath::DegToRad()))
      {
        ZNode *node = cx.Fx().Pick(aim, false, 0);
        mHover[h] = node ? node->GetSaturnID() : 0;
        ZTrans inv(rfw);
        inv.Invert();
        mAim[h]   = inv * aim;
        mFrame[h] = imp.fFrame;
      }
    }
  }
  for (int h = 0; h < 2; ++h) imp.fHand[h].fHover = mHover[h];
}
