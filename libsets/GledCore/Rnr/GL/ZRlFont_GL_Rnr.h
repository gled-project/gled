// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZRlFont_GL_RNR_H
#define GledCore_ZRlFont_GL_RNR_H

#include <Glasses/ZRlFont.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>

namespace gled {

class FTFont;
class FTGLSdfFont;

class ZRlFont_GL_Rnr : public ZRnrModBase_GL_Rnr
{
private:
  void _init();
  void fill_glyphs();

protected:
  ZRlFont       *mZRlFont;
  FTFont        *mFont;
  bool           bFillGlyphs; // The glyphs of a texture font are filled at the next GetFont.
  // FM_Sdf's font of distance fields, made at the first GetSdfFont after the font loaded.
  FTGLSdfFont    *mSdfFont;
  bool           bSdfTried;

public:
  ZRlFont_GL_Rnr(ZRlFont* idol) :
    ZRnrModBase_GL_Rnr(idol), mZRlFont(idol) { _init(); }
  virtual ~ZRlFont_GL_Rnr();

  virtual void AbsorbRay(Ray& ray);

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  bool LoadFont();
  // Called while drawing, as it can fill the glyphs of a texture font.
  FTFont* GetFont();
  // The font of distance fields, for the renderables; 0 for a mode other than FM_Sdf and when it does not load.
  // The first call makes the font, and the producer thread makes the fields of its atlas.
  FTGLSdfFont* GetSdfFont();

#include "ZRlFont_GL_Rnr.h7"
}; // endclass ZRlFont_GL_Rnr

} // endnamespace gled

#endif
