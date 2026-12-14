// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "RigIntentio.h"
#include "Cortex.h"
#include <Glasses/PupilInfo.h>

using namespace gled;

void RigIntentio::Intend(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused) return;
  // A held A recenters. A short press recenters when a spirit moves the
  // camera, and otherwise only realigns, keeping where flying and grabbing
  // put the scene.
  const Impressio::Press &a = imp.fHand[1].fLower;
  cx.fRig.SetLevel(cx.Fx().Info()->GetXrTilt() == PupilInfo::XT_Level);
  if (a.bLong || (a.bShort && cx.Fx().Spirit())) cx.fRig.Recenter();
  else if (a.bShort)                              cx.fRig.Realign();
}

void RigIntentio::Act(Impressio& imp, Cortex& cx)
{
  PupilInfo &PI = *cx.Fx().Info();
  if ( ! imp.bFocused)
  {
    const ZTrans* none[2] = { 0, 0 };
    cx.fRig.Grab(none);
    bCarry[0] = bCarry[1] = false;
    PI.fXrSticksOn = false;
    for (auto &s : PI.fXrSticks) s = 0;
    return;
  }

  // A grip that no hold took carries the scene, from when it closes, or is
  // free, until it opens.
  const ZTrans* hands[2] = { 0, 0 };
  for (int h = 0; h < 2; ++h)
  {
    const Datum &d    = imp.fData[h];
    const bool   grab = imp.fHand[h].bGrab && d.Valid(0);
    if (bCarry[h] && ! grab)  { GiveBack(cx, h, Impressio::P_Squeeze); bCarry[h] = false; }
    if ( ! bCarry[h] && grab) bCarry[h] = Take(cx, h, Impressio::P_Squeeze);
    if (bCarry[h]) hands[h] = &d.fPose[0];
  }
  const bool holding = cx.fRig.Grab(hands);

  const Float_t stick[4] = { imp.fData[0].fAxis[0], imp.fData[0].fAxis[1],
                             imp.fData[1].fAxis[0], imp.fData[1].fAxis[1] };
  const ZTrans &head = imp.fData[Datum::S_Head].fPose[0];
  if (cx.Fx().Spirit())
  {
    // The pupil's spirit reads the sticks and moves the camera, which the headset rides.
    for (int i = 0; i < 4; ++i) PI.fXrSticks[i] = stick[i];
    PI.fXrSticksOn = true;
  }
  else if ( ! holding)
  {
    cx.fRig.Fly(head, stick, cx.Dt());
  }

  if (imp.Located()) cx.fRig.Follow(cx.Fx().Look(), head);
}
