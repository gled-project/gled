// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_Extendio_GL_RNR_H
#define Var1_Extendio_GL_RNR_H

#include <Glasses/Extendio.h>
#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <RnrBase/PMSEntry.h>

namespace gled {

struct Renderable;

class Extendio_GL_Rnr : public ZGlass_GL_Rnr
{
private:
  void _init();

protected:
  Extendio*        mExtendio;
  Bool_t        bRnrBBoxes;
  PMSEntry      mPMSE;      // The last transform, a frame of the driver's stack while the Extendio draws.

  // The mesh, colour and shading from the TriMesh's renderer; false for none, and while the Tringula draws debug boxes.
  bool          fill_body(RnrDriver* rd, Renderable& rable);

public:
  Extendio_GL_Rnr(Extendio* idol);
  virtual ~Extendio_GL_Rnr();

  virtual bool GetCullBox(RnrDriver* rd, Float_t* ctr_ext);

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void Render(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);
  // The mesh from the TriMesh's renderer; false when the Tringula draws debug boxes.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass Extendio_GL_Rnr

} // endnamespace gled

#endif
