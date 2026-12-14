// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "SqueezePercepto.h"
#include <Stones/Impressio.h>

using namespace gled;

void SqueezePercepto::Perceive(Impressio& imp, Cortex&)
{
  Impressio::Hand &H       = imp.fHand[mHand];
  bool           &held    = mWhich == W_Trigger ? H.bTrigger        : H.bGrab;
  bool           &changed = mWhich == W_Trigger ? H.bTriggerChanged : H.bGrabChanged;
  if ( ! imp.bFocused)
  {
    held = changed = bWas = false;
    return;
  }
  const Float_t v = imp.fData[mHand].fAxis[mWhich == W_Trigger ? 2 : 3];
  held    = v > (bWas ? 0.4f : 0.6f);
  changed = held != bWas && ! bResync;
  bWas    = held;
  bResync = false;
}
