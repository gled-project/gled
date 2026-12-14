// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "BindIntentio.h"
#include "Cortex.h"
#include <Glasses/PupilInfo.h>
#include <Glasses/WGlButton.h>
#include <Stones/ZMIR.h>

#include <memory>

using namespace gled;

void BindIntentio::Intend(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused) { bY = false; return; }
  for (int h = 0; h < 2; ++h)
    if (imp.fHand[h].fStickClick.bDown) press(cx, h + 1);
  const Impressio::Press &y = imp.fHand[0].fUpper;
  if (y.bDown && Take(cx, 0, Impressio::P_Upper)) { bY = true; press(cx, 0); }
  if (bY && y.bUp) { GiveBack(cx, 0, Impressio::P_Upper); bY = false; }
}

void BindIntentio::press(Cortex& cx, int i)
{
  // The callback of the button bound to Y or a stick click.
  PupilInfo &PI = *cx.Fx().Info();
  WGlButton *b;
  {
    GLensReadHolder _lck(&PI);
    b = i == 0 ? PI.GetXrBindY() : i == 1 ? PI.GetXrBindLStick() : PI.GetXrBindRStick();
  }
  if ( ! b) return;
  std::unique_ptr<ZMIR> mir;
  {
    GLensReadHolder _lck(b);
    mir.reset(b->MakeCbackMir());
  }
  if ( ! mir) return;
  cx.Fx().Send(*mir);
  cx.Fx().Buzz(i == 2 ? 1 : 0);
}
