// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WGlMarker_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <Gled/GTime.h>

#include <TMath.h>
#include <algorithm>
#include <cmath>

using namespace gled;

void WGlMarker_GL_Rnr::_init()
{
  mQuadric = gluNewQuadric();
  gluQuadricDrawStyle(mQuadric, GLU_FILL);
  gluQuadricNormals(mQuadric, GLU_SMOOTH);
}

WGlMarker_GL_Rnr::~WGlMarker_GL_Rnr()
{
  gluDeleteQuadric(mQuadric);
}

/**************************************************************************/

bool WGlMarker_GL_Rnr::IsBlended(RnrDriver* rd)
{
  WGlMarker &M = *mWGlMarker;
  return (M.mRegionAlpha > 0 && M.mRegion > M.mRadius) || ZNode_GL_Rnr::IsBlended(rd);
}

void WGlMarker_GL_Rnr::Draw(RnrDriver* rd)
{
  WGlMarker &M = *mWGlMarker;

  // Picking takes the sphere alone, so the region hides nothing inside it.
  if (rd->GL()->GetInPicking())
  {
    gluSphere(mQuadric, M.mRadius, M.mLOD, M.mLOD);
    return;
  }

  // The camera in the marker's frame.
  GLdouble mv[16];
  glGetDoublev(GL_MODELVIEW_MATRIX, mv);
  ZTrans t;
  t.SetFromArray(mv);
  t.Invert();
  const ZPoint cam = t.GetPos();
  const bool inside = std::sqrt(cam.x*cam.x + cam.y*cam.y) < M.mRegion &&
                      cam.z > -M.mRegionBelow && cam.z < M.mRegionAbove;

  Float_t s = 0;   // The pulse, in [0, 1].
  if (M.mPulse > 0)
  {
    const Double_t f = (inside ? 2 : 1) / M.mPulse;
    s = 0.5 + 0.5 * std::sin(TMath::TwoPi() * std::fmod(GTime::Now().ToDouble() * f, 1.0));
  }
  ZColor c = M.mColor;
  if (inside) c = 0.5f * (c + ZColor(1, 1, 1, c.a()));

  glPushAttrib(GL_CURRENT_BIT | GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT |
               GL_LIGHTING_BIT | GL_POLYGON_BIT);
  glEnable(GL_CULL_FACE);
  glCullFace(GL_BACK);
  rd->GL()->Color(c);
  gluSphere(mQuadric, M.mRadius * (1 + 0.15 * s), M.mLOD, M.mLOD);

  // The region, unlit: a faint wall seen from outside, and a ring on its
  // floor seen from both sides, brighter inside.
  if (M.mRegionAlpha > 0 && M.mRegion > M.mRadius)
  {
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glPushMatrix();
    glTranslated(0, 0, -M.mRegionBelow);
    rd->GL()->Color(c.r(), c.g(), c.b(), M.mRegionAlpha * (0.7 + 0.3 * s));
    gluCylinder(mQuadric, M.mRegion, M.mRegion, M.mRegionBelow + M.mRegionAbove, 2 * M.mLOD, 1);
    glDisable(GL_CULL_FACE);
    const Float_t ring = std::min(1.0f, M.mRegionAlpha * (inside ? 6 : 4)) * (0.8 + 0.2 * s);
    rd->GL()->Color(c.r(), c.g(), c.b(), ring);
    gluDisk(mQuadric, 0.93 * M.mRegion, M.mRegion, 4 * M.mLOD, 1);
    glPopMatrix();
  }
  glPopAttrib();
}
