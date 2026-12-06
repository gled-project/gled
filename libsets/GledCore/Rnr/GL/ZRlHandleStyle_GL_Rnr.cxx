// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZRlHandleStyle_GL_Rnr.h"
#include <RnrBase/RnrDriver.h>

using namespace gled;

#define PARENT ZRnrModBase_GL_Rnr

/**************************************************************************/

typedef ZRlHandleStyle HS;

void ZRlHandleStyle_GL_Rnr::_init()
{
  bActive = false;
  for (int h = 0; h < 2; ++h) { mHeld[h] = mHover[h] = 0; mHeldState[h] = HS::S_Free; }
  copy_style();
}

void ZRlHandleStyle_GL_Rnr::copy_style()
{
  // While drawing it, the driver has the lens read-locked.
  ZRlHandleStyle &S = *mZRlHandleStyle;
  mHandleR   = S.mHandleR;
  mColors[HS::S_Free]        = S.mFreeColor;
  mColors[HS::S_Move]        = S.mMoveColor;
  mColors[HS::S_Adjust]      = S.mAdjustColor;
  mColors[HS::S_CarryMove]   = S.mCarryColor;
  mColors[HS::S_CarryAdjust] = S.mCarryAdjustColor;
  mColors[HS::S_Hover]       = S.mHoverColor;
}

/**************************************************************************/

void ZRlHandleStyle_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  copy_style();
  update_tring_stamp(rd);
  rd->PushRnrMod(ZRlHandleStyle::FID(), mRnrMod);
}

void ZRlHandleStyle_GL_Rnr::Draw(RnrDriver* rd)
{
  copy_style();
  update_tring_stamp(rd);
  rd->SetDefRnrMod(ZRlHandleStyle::FID(), mRnrMod);
}

void ZRlHandleStyle_GL_Rnr::PostDraw(RnrDriver* rd)
{
  rd->PopRnrMod(ZRlHandleStyle::FID());
  PARENT::PostDraw(rd);
}

/**************************************************************************/

int ZRlHandleStyle_GL_Rnr::StateOf(const ZGlass* lens) const
{
  if ( ! bActive) return -1;
  if ( ! lens)    return HS::S_Free;
  for (int h = 0; h < 2; ++h) if (mHeld[h]  == lens) return mHeldState[h];
  for (int h = 0; h < 2; ++h) if (mHover[h] == lens) return HS::S_Hover;
  return HS::S_Free;
}

void ZRlHandleStyle_GL_Rnr::SetActive(bool active)
{
  bActive = active;
  if ( ! active)
    for (int h = 0; h < 2; ++h) { mHeld[h] = mHover[h] = 0; mHeldState[h] = HS::S_Free; }
}

void ZRlHandleStyle_GL_Rnr::SetHand(int hand, ZGlass* held, State_e state, ZGlass* hover)
{
  mHeld[hand]      = held;
  mHeldState[hand] = state;
  mHover[hand]     = hover;
}
