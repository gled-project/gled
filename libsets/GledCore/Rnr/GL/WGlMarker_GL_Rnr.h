// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_WGlMarker_GL_RNR_H
#define GledCore_WGlMarker_GL_RNR_H

#include <Glasses/WGlMarker.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>

#include <GL/glew.h>

namespace gled {

// The marker's sphere, pulsing, and its region as a faint wall with a ring
// on its floor. With the camera inside the region, the sphere pulses faster
// and lighter and the ring is brighter.
class WGlMarker_GL_Rnr : public ZNode_GL_Rnr
{
private:
  void _init();

protected:
  WGlMarker*     mWGlMarker;
  GLUquadricObj* mQuadric;

  // Tests the frame's head against the region, and takes the pulse in [0, 1] and the colour from the frame time.
  void marker_state(RnrDriver* rd, bool& inside, Float_t& pulse, ZColor& col);
  bool region_shows() const;

public:
  WGlMarker_GL_Rnr(WGlMarker* idol) :
    ZNode_GL_Rnr(idol), mWGlMarker(idol)
  { _init(); }
  virtual ~WGlMarker_GL_Rnr();

  virtual void Draw(RnrDriver* rd);
  // The sphere, wall and ring, each with the GL state that Draw sets for it.
  virtual bool Fabricate(RnrDriver* rd);
  // The region is seen through, so the whole draw waits for the transparent pass.
  virtual bool IsBlended(RnrDriver* rd);

}; // endclass WGlMarker_GL_Rnr

} // endnamespace gled

#endif
