// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ScreenText_GL_RNR_H
#define GledCore_ScreenText_GL_RNR_H

#include <Glasses/ScreenText.h>
#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <Rnr/GL/GLTextNS.h>

namespace gled {

class ScreenText_GL_Rnr : public ZGlass_GL_Rnr {
private:
  void _init();

protected:
  ScreenText*   mScreenText;

  // The renderables' meshes in the units of the face size: the glyphs and the back in fBox[0].
  GLTextNS::SdfText mSdf;

public:
  ScreenText_GL_Rnr(ScreenText* idol) :
    ZGlass_GL_Rnr(idol), mScreenText(idol)
  { _init(); }

  //virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  //virtual void PostDraw(RnrDriver* rd);
  // Submits the glyphs of distance fields and the back in window pixels when the font's mode is FM_Sdf.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass ScreenText_GL_Rnr

} // endnamespace gled

#endif
