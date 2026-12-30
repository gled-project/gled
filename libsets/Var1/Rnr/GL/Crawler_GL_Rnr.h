// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_Crawler_GL_RNR_H
#define Var1_Crawler_GL_RNR_H

#include <Glasses/Crawler.h>
#include <Rnr/GL/Extendio_GL_Rnr.h>

namespace gled {

class Crawler_GL_Rnr : public Extendio_GL_Rnr
{
protected:
  Crawler*        mCrawler;

  // The laser cannon's barrel: a lit box in the Crawler's colour, flat or smooth as its body.
  void barrel_frame(HTransD& t) const;
  void draw_barrel(RnrDriver* rd, bool flat);

public:
  Crawler_GL_Rnr(Crawler* idol);
  virtual ~Crawler_GL_Rnr();

  // virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  // virtual void PostDraw(RnrDriver* rd);
  // The mesh as Extendio_GL_Rnr gives it, then the barrel, flat or smooth as the mesh.
  virtual bool Fabricate(RnrDriver* rd);

  // virtual void Render(RnrDriver* rd);

}; // endclass Crawler_GL_Rnr

} // endnamespace gled

#endif
