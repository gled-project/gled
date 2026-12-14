// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "LaserTraceExplosion_GL_Rnr.h"

#include <Rnr/GL/GLRnrDriver.h>
#include <Glasses/ZGlColorFader.h>
#include <GL/glew.h>

using namespace gled;


#define PARENT Explosion_GL_Rnr

//==============================================================================

void LaserTraceExplosion_GL_Rnr::_init()
{}

LaserTraceExplosion_GL_Rnr::LaserTraceExplosion_GL_Rnr(LaserTraceExplosion* idol) :
  Explosion_GL_Rnr(idol),
  mLaserTraceExplosion(idol)
{
  _init();
}

LaserTraceExplosion_GL_Rnr::~LaserTraceExplosion_GL_Rnr()
{}

//==============================================================================

//void LaserTraceExplosion_GL_Rnr::PreDraw(RnrDriver* rd) {}

void LaserTraceExplosion_GL_Rnr::Draw(RnrDriver* rd)
{
  LaserTraceExplosion &LTE = * mLaserTraceExplosion;

  const Float_t nt = LTE.mExplodeTime / LTE.mExplodeDuration;
  const Float_t x  = 1.0f - nt;
  rd->GL()->Color(x, x, x, x);
  GL_Float_Holder line_width(GL_LINE_WIDTH, 3.0f * rd->GL()->ColorFader().GetLineWidthFac(), glLineWidth);

  PARENT::Draw(rd);
}

//void LaserTraceExplosion_GL_Rnr::PostDraw(RnrDriver* rd) {}

void LaserTraceExplosion_GL_Rnr::Render(RnrDriver* rd)
{
  LaserTraceExplosion &LTE = * mLaserTraceExplosion;

  if (LTE.mEndRadius > 0)
  {
    glPushMatrix();
    glTranslatef(LTE.mB.x, LTE.mB.y, LTE.mB.z);
    gluSphere(rd->GL()->GetQuadricStdNoNormals(), LTE.mEndRadius, 30, 30);
    glPopMatrix();
  }

  glBegin(GL_LINES);
  glVertex3fv(LTE.mA);
  glVertex3fv(LTE.mB);
  glEnd();
}
