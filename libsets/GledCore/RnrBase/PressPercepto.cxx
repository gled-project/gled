// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PressPercepto.h"
#include <Stones/Impressio.h>

using namespace gled;

void PressPercepto::Perceive(Impressio& imp, Cortex&)
{
  if ( ! imp.bFocused) return;
  static const UInt_t bits[4] = { Datum::B_Lower, Datum::B_Upper, Datum::B_StickClick, Datum::B_Menu };
  Impressio::Hand  &H = imp.fHand[mHand];
  Impressio::Press &p = mWhich == W_Lower ? H.fLower : mWhich == W_Upper ? H.fUpper :
                       mWhich == W_StickClick ? H.fStickClick : H.fMenu;
  const Datum &d    = imp.fData[mHand];
  const bool   down = d.Down(bits[mWhich]);
  p = Impressio::Press();
  if (bResync) { bWas = down; mDownAt = 0; bResync = false; return; }
  if (down && ! bWas) { p.bDown = true; mDownAt = d.fTime; }
  if (down && mDownAt && d.fTime - mDownAt > 600000000) { p.bLong = true; mDownAt = 0; }
  if ( ! down && bWas) { p.bUp = true; p.bShort = mDownAt != 0; mDownAt = 0; }
  bWas = down;
}
