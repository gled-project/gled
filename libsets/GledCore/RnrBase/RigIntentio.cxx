// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "RigIntentio.h"
#include "Cortex.h"
#include <Glasses/PupilInfo.h>

#include <vector>

using namespace gled;

namespace
{
  // The frame of the marker that holding A returns to, if it is still among
  // the pupil's markers and the camera base is the one it was entered under.
  // Otherwise it drops the marker.
  bool jump_back(Cortex& cx, HTransD& frame)
  {
    if ( ! cx.fJumpBack) return false;
    PupilInfo *PI = cx.Fx().Info();
    ZNode     *base;
    {
      GLensReadHolder _lck(PI);
      base = PI->GetCameraBase();
    }
    if (base == cx.fJumpBackBase)
    {
      std::vector<Intentio::Effector::Marker> markers;
      cx.Fx().Markers(markers);
      for (auto &m : markers)
        if (m.fID == cx.fJumpBack) { frame = m.fFrame; return true; }
    }
    cx.fJumpBack = 0;
    return false;
  }
}

void RigIntentio::Intend(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused) return;
  // A held A recenters, at the last marker entered if there is one. A short
  // press recenters when a spirit moves the camera, and otherwise only
  // realigns, keeping where flying and grabbing put the scene.
  const Impressio::Press &a = imp.fHand[1].fLower;
  cx.fRig.SetLevel(cx.Fx().Info()->GetXrTilt() == PupilInfo::XT_Level);
  HTransD at;
  if      (a.bLong && jump_back(cx, at))              cx.fRig.RecenterAt(at);
  else if (a.bLong || (a.bShort && cx.Fx().Spirit())) cx.fRig.Recenter();
  else if (a.bShort)                                  cx.fRig.Realign();
}

void RigIntentio::Act(Impressio& imp, Cortex& cx)
{
  PupilInfo &PI = *cx.Fx().Info();
  if ( ! imp.bFocused)
  {
    const HTransD* none[2] = { 0, 0 };
    cx.fRig.Grab(none);
    bCarry[0] = bCarry[1] = false;
    PI.fXrSticksOn = false;
    for (auto &s : PI.fXrSticks) s = 0;
    return;
  }

  // A grip that no hold took carries the scene, from when it closes, or is
  // free, until it opens.
  const HTransD* hands[2] = { 0, 0 };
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
  const HTransD &head = imp.fData[Datum::S_Head].fPose[0];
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
