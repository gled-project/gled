// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Explosion_GL_Rnr.h"
#include <GL/glew.h>

using namespace gled;

#define PARENT ZGlass_GL_Rnr

//==============================================================================

void Explosion_GL_Rnr::_init()
{}

Explosion_GL_Rnr::Explosion_GL_Rnr(Explosion* idol) :
  ZGlass_GL_Rnr(idol),
  mExplosion(idol)
{
  _init();
}

Explosion_GL_Rnr::~Explosion_GL_Rnr()
{}

//==============================================================================

// Explosions are unlit and blended by maximum, without depth writes.
void Explosion_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  glPushAttrib(GL_LIGHTING_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glDisable(GL_LIGHTING);
  glEnable(GL_BLEND);
  glDepthMask(GL_FALSE);
  glBlendEquation(GL_MAX);
}

// void Explosion_GL_Rnr::Draw(RnrDriver* rd) {}

void Explosion_GL_Rnr::PostDraw(RnrDriver* rd)
{
  glPopAttrib();
  PARENT::PostDraw(rd);
}

// void Explosion_GL_Rnr::Render(RnrDriver* rd) {}
