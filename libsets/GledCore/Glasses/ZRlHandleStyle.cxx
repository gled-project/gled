// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZRlHandleStyle.h"

using namespace gled;

#include "ZRlHandleStyle.c7"

/**************************************************************************/

void ZRlHandleStyle::_init()
{
  mHandleR          = 0;
  mFreeColor        = DefaultColor(S_Free);
  mHoverColor       = DefaultColor(S_Hover);
  mMoveColor        = DefaultColor(S_Move);
  mAdjustColor      = DefaultColor(S_Adjust);
  mCarryColor       = DefaultColor(S_CarryMove);
  mCarryAdjustColor = DefaultColor(S_CarryAdjust);
}

ZColor ZRlHandleStyle::DefaultColor(State_e state)
{
  static const Float_t c[6][3] = { { 1,     0.85f, 0.2f }, { 0.25f, 0.45f, 1 }, { 0.2f, 0.9f, 1 },
                                   { 1,     0.25f, 0.2f }, { 0.75f, 0.3f,  1 }, { 1,    1,    0.65f } };
  const int s = state < 0 || state > 5 ? 0 : state;
  return ZColor(c[s][0], c[s][1], c[s][2]);
}
