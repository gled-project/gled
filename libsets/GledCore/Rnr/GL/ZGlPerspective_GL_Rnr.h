// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZGlPerspective_GL_RNR_H
#define GledCore_ZGlPerspective_GL_RNR_H

#include <Glasses/ZGlPerspective.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>

#include <vector>

namespace gled {

class ZGlPerspective_GL_Rnr : public ZRnrModBase_GL_Rnr
{
private:
  void _init();

protected:
  ZGlPerspective*       mZGlPerspective;

  // Records whether each PreDraw pushed, for its PostDraw, as the mode can change in between.
  std::vector<bool>     mPushed;

  // Pushes GL's matrices and the driver's camera for the mode. Returns false for VM_Nop, which pushes nothing.
  bool push(RnrDriver* rd);
  void pop(RnrDriver* rd);

public:
  ZGlPerspective_GL_Rnr(ZGlPerspective* idol) :
    ZRnrModBase_GL_Rnr(idol), mZGlPerspective(idol)
  { _init(); }

  virtual void PreDraw(RnrDriver* rd);
  // Pushes as PreDraw does, and pops after the last element of the lens's list.
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

}; // endclass ZGlPerspective_GL_Rnr

} // endnamespace gled

#endif
