// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_CosmicBall_GL_RNR_H
#define Var1_CosmicBall_GL_RNR_H

#include <Glasses/CosmicBall.h>
#include <Rnr/GL/Sphere_GL_Rnr.h>
#include <RnrBase/REveRenderData.h>

#include <GL/glew.h>
#include <optional>

namespace gled {

// The ball is Sphere's; PostDraw adds the history.
class CosmicBall_GL_Rnr : public Sphere_GL_Rnr
{
protected:
  CosmicBall*        mCosmicBall;
  // The history's points, rebuilt at every draw.
  std::optional<REveRenderData> mHistoryMesh;

  bool fabricate_history(RnrDriver* rd);

public:
  CosmicBall_GL_Rnr(CosmicBall* idol) :
    Sphere_GL_Rnr(idol), mCosmicBall(idol)
  {}

  // Draws the history after the ball, in the frame around it, and hands it as a renderable when the traversal
  // fabricates.
  virtual void PostDraw(RnrDriver* rd);

}; // endclass CosmicBall_GL_Rnr

} // endnamespace gled

#endif
