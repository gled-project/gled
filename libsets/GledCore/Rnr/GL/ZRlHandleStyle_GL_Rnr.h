// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZRlHandleStyle_GL_RNR_H
#define GledCore_ZRlHandleStyle_GL_RNR_H

#include <Glasses/ZRlHandleStyle.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>

namespace gled {

// Keeps, for its view, what a headset's hands hold or point at, which PupilXr
// sets each frame, and the style's values as of its last draw.
class ZRlHandleStyle_GL_Rnr : public ZRnrModBase_GL_Rnr
{
public:
  typedef ZRlHandleStyle::State_e State_e;

private:
  void _init();

protected:
  ZRlHandleStyle *mZRlHandleStyle;

  Float_t   mHandleR;
  ZColor    mColors[6];
  void      copy_style();

  bool      bActive;
  ZGlass   *mHeld[2], *mHover[2];
  State_e   mHeldState[2];

public:
  ZRlHandleStyle_GL_Rnr(ZRlHandleStyle* idol) :
    ZRnrModBase_GL_Rnr(idol), mZRlHandleStyle(idol)
  { _init(); }

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  Float_t        HandleR()             const { return mHandleR; }
  const ZColor&  Color(int state)      const { return mColors[state < 0 || state > 5 ? 0 : state]; }

  // -1 while no headset session runs, else the lens's state.
  int            StateOf(const ZGlass* lens) const;
  void           SetActive(bool active);
  void           SetHand(int hand, ZGlass* held, State_e state, ZGlass* hover);
}; // endclass ZRlHandleStyle_GL_Rnr

} // endnamespace gled

#endif
