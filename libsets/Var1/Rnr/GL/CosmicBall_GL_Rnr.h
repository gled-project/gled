// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_CosmicBall_GL_RNR_H
#define Var1_CosmicBall_GL_RNR_H

#include <Glasses/CosmicBall.h>
#include <Rnr/GL/Sphere_GL_Rnr.h>

#include <GL/glew.h>

namespace gled {

// The ball is Sphere's; PostDraw adds the history.
class CosmicBall_GL_Rnr : public Sphere_GL_Rnr
{
protected:
  CosmicBall*        mCosmicBall;

public:
  CosmicBall_GL_Rnr(CosmicBall* idol) :
    Sphere_GL_Rnr(idol), mCosmicBall(idol)
  {}

  virtual void PostDraw(RnrDriver* rd);

}; // endclass CosmicBall_GL_Rnr

} // endnamespace gled

#endif
