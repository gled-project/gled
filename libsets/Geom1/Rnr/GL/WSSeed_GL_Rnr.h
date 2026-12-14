// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_WSSeed_GL_RNR_H
#define Geom1_WSSeed_GL_RNR_H

#include <Glasses/WSSeed.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <RnrBase/ResExtensa.h>

namespace gled {

class WSSeed_GL_Rnr : public ZNode_GL_Rnr
{
protected:
  WSSeed*       mWSSeed;

  // A fat seed as a stroke: its StrokePoints, and the seed's request stamp and UpFromPoints they were filled at.
  REveRenderData mStroke;
  TimeStamp_t    mStrokeStamp;
  TimeStamp_t    mStrokeSerial; // The ResExtensa's mesh stamp: unique in the process, as backends key by address.
  Bool_t         bStrokeUp;
  // The request stamp moved since the old tube was built; the old Draw builds it.
  Bool_t         bTubeStale;

  void vert(WSPoint* f, Float_t t);
  bool fill_stroke();

public:
  WSSeed_GL_Rnr(WSSeed* idol);

  virtual void Draw(RnrDriver* rd);
  virtual bool Fabricate(RnrDriver* rd);

  virtual void Render(RnrDriver* rd);
  virtual void Triangulate(RnrDriver* rd);

}; // endclass WSSeed_GL_Rnr

// For a test macro: the old tubes the seeds' renderers have built.
ULong64_t WSSeedTubesBuilt();

} // endnamespace gled

#endif
