// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_WSPoint_GL_RNR_H
#define Geom1_WSPoint_GL_RNR_H

#include <Glasses/WSPoint.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <Rnr/GL/ZRlHandleStyle_GL_Rnr.h>

#include <memory>

namespace gled {

struct WSCollarMesh;

class WSPoint_GL_Rnr : public ZNode_GL_Rnr {
private:

protected:
  WSPoint*      mWSPoint;
  RnrModStoreT<ZRlHandleStyle, ZRlHandleStyle_GL_Rnr> mHandleRMS;
  // The shared mesh of the collar, kept per pair of radii.
  std::shared_ptr<WSCollarMesh> mCollar;

public:
  WSPoint_GL_Rnr(WSPoint* idol);

  virtual void Render(RnrDriver* rd);
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass WSPoint_GL_Rnr

} // endnamespace gled

#endif
