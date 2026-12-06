// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZRlHandleStyle_H
#define GledCore_ZRlHandleStyle_H

#include <Glasses/ZRnrModBase.h>
#include <Stones/ZColor.h>

namespace gled {

// The handles that renderers draw for grabbing, eg WSPoint's collars: their
// size, none at zero, and a colour for each thing a headset's hand does with one.
class ZRlHandleStyle : public ZRnrModBase
{
  MAC_RNR_FRIENDS(ZRlHandleStyle);

public:
  // What a hand does with a handle.
  enum State_e { S_Free, S_Move, S_Adjust, S_CarryMove, S_CarryAdjust, S_Hover };

private:
  void _init();

protected:
  Float_t           mHandleR;          // X{GS}  7 Value(-range=>[0,100,1,1000])
  ZColor            mFreeColor;        // X{GSP} 7 ColorButt(-join=>1)
  ZColor            mHoverColor;       // X{GSP} 7 ColorButt(-join=>1)
  ZColor            mMoveColor;        // X{GSP} 7 ColorButt()
  ZColor            mAdjustColor;      // X{GSP} 7 ColorButt(-join=>1)
  ZColor            mCarryColor;       // X{GSP} 7 ColorButt(-join=>1)
  ZColor            mCarryAdjustColor; // X{GSP} 7 ColorButt()

public:
  ZRlHandleStyle(const Text_t* n="ZRlHandleStyle", const Text_t* t=0) :
    ZRnrModBase(n,t) { _init(); }

  // Yellow, blue, cyan, red, purple, pale yellow.
  static ZColor DefaultColor(State_e state);

#include "ZRlHandleStyle.h7"
  ClassDef(ZRlHandleStyle, 1);
}; // endclass ZRlHandleStyle

} // endnamespace gled

#endif
