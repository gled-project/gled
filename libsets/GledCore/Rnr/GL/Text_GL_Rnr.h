// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Text_GL_RNR_H
#define GledCore_Text_GL_RNR_H

#include <Glasses/Text.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <Rnr/GL/GLTextNS.h>

namespace gled {

class FTGLSdfFont;

class Text_GL_Rnr : public ZNode_GL_Rnr {
private:
  void _init();

protected:
  Text*       mText;
  RnrModStore mFontRMS;

  // The renderables' meshes: the glyphs, the frame in fBox[0] and the back in fBox[1]. The text's width is in the
  // lens's frame.
  GLTextNS::SdfText mSdf;

  // Remakes the meshes when the text, font, borders or frame width changed; false when that cannot be done in this
  // render.
  bool make_sdf(RnrDriver* rd, FTGLSdfFont* font, TimeStamp_t tring);

public:
  Text_GL_Rnr(Text* idol) : ZNode_GL_Rnr(idol),
                            mText(idol), mFontRMS(ZRlFont::FID())
  { _init(); }

  virtual void Draw(RnrDriver* rd);
  virtual void Render(RnrDriver* rd);
  // Submits the glyphs of distance fields, the back and the frame when the font's mode is FM_Sdf.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass Text_GL_Rnr

} // endnamespace gled

#endif
