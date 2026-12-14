// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "LaserIntentio.h"
#include "Cortex.h"
#include "Fl_Event_Enums.h"
#include <Glasses/PupilInfo.h>

using namespace gled;

void LaserIntentio::Act(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused) { bPress = bPushed = bShoot = false; return; }
  if ( ! imp.Located()) return;
  Intentio::Effector   &fx = cx.Fx();
  const int             R  = 1;
  const Impressio::Hand &I  = imp.fHand[R];
  const Datum          &d  = imp.fData[R];
  auto event = [&](int ev, int button) { return d.Valid(1) && fx.LaserEvent(ev, button, d.fPose[1]); };

  // The trigger's press the panel and the holds left goes to the scene's
  // handlers. One that takes it gets the release; when none does, a laser's
  // hold may take the trigger, and else the scene gets the release too.
  if (I.bTriggerChanged && ! I.bTrigger)
  {
    if (bPress || (bPushed && Free(cx, R, Impressio::P_Trigger))) event(FL_RELEASE, 1);
    if (bPress) GiveBack(cx, R, Impressio::P_Trigger);
    bPress = bPushed = false;
  }
  else if (I.bTriggerChanged && Free(cx, R, Impressio::P_Trigger))
  {
    bPress  = event(FL_PUSH, 1) || fx.Info()->GetXrPick() == PupilInfo::XP_Off;
    bPushed = ! bPress;
    if (bPress) Take(cx, R, Impressio::P_Trigger);
  }

  // B shoots, unless it works a hold or the laser is on the panel.
  const Impressio::Press &b = I.fUpper;
  if (b.bDown && Free(cx, R, Impressio::P_Aim) && Take(cx, R, Impressio::P_Upper))
  {
    bShoot = true;
    event(FL_PUSH, 3);
  }
  if (bShoot && b.bUp)
  {
    event(FL_RELEASE, 3);
    GiveBack(cx, R, Impressio::P_Upper);
    bShoot = false;
  }
}
