// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGlClipPlane_GL_Rnr.h"
#include <RnrBase/RnrDriver.h>
#include <Rnr/GL/GLRnrDriver.h>

#include <TMath.h>

#include <GL/glew.h>

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

/**************************************************************************/

void ZGlClipPlane_GL_Rnr::_init()
{
  mClipId = -1;
}

/**************************************************************************/

void ZGlClipPlane_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  if(mZGlClipPlane->bRnrSelf)
    RnrSelf();
  TurnOn(rd);
}

void ZGlClipPlane_GL_Rnr::Draw(RnrDriver* rd)
{
  ZGlClipPlane& cp = *mZGlClipPlane;

  if(cp.bRnrSelf)
    RnrSelf();

  if(mClipId == -1) {
    if(cp.bOnIfOff)
      TurnOn(rd);
  } else {
    if(cp.bOffIfOn)
      TurnOff(rd);
  }
}

void ZGlClipPlane_GL_Rnr::PostDraw(RnrDriver* rd)
{
  TurnOff(rd);
  PARENT::PostDraw(rd);
}

/**************************************************************************/

void ZGlClipPlane_GL_Rnr::CleanUp(RnrDriver* rd)
{
  TurnOff(rd);
}

/**************************************************************************/

void ZGlClipPlane_GL_Rnr::TurnOn(RnrDriver* rd)
{
  if(mClipId >= 0) return;
  ZGlClipPlane& cp = *mZGlClipPlane;
  GLdouble plane[4];
  const Double_t
    theta = cp.mTheta * TMath::DegToRad(),
    phi   = cp.mPhi   * TMath::DegToRad(),
    cth   = TMath::Cos(theta);
  plane[0] = cth * TMath::Cos(phi);
  plane[1] = cth * TMath::Sin(phi);
  plane[2] = TMath::Sin(theta);
  plane[3] = cp.mDist;

  // GL takes the plane in the frame of its model-view, the view times the position stack's top moved to the plane's
  // point. The driver gets it global: the plane times the inverse of that frame's global transform.
  ZTrans   t(rd->ToGCS());
  Double_t global[4] = { 0, 0, 0, 0 };
  t.Move3LF(cp.mX, cp.mY, cp.mZ);
  try
  {
    t.Invert();
    for (int k = 0; k < 4; ++k)
      global[k] = plane[0] * t.CM(0,k) + plane[1] * t.CM(1,k) + plane[2] * t.CM(2,k) + plane[3] * t.CM(3,k);
  }
  catch (Exc_t&)
  {
    // A frame without an inverse leaves the plane of zeros, which clips nothing.
  }

  mClipId = rd->GL()->GetClipPlane(this, global);
  if(mClipId >= 0) {
    glPushMatrix();
    glTranslatef(cp.mX, cp.mY, cp.mZ);
    glClipPlane(GL_CLIP_PLANE0 + mClipId, plane);
    glEnable(GL_CLIP_PLANE0 + mClipId);
    glPopMatrix();
  }
}

void ZGlClipPlane_GL_Rnr::TurnOff(RnrDriver* rd)
{
  if(mClipId >= 0) {
    glDisable(GL_CLIP_PLANE0 + mClipId);
    rd->GL()->ReturnClipPlane(mClipId);
  }
  mClipId = -1;
}

void ZGlClipPlane_GL_Rnr::RnrSelf()
{
  ZGlClipPlane& cp = *mZGlClipPlane;

  GL_Capability_Switch light_off(GL_LIGHTING, false);

  glColor3f(1, 1, 1);
  glPushMatrix();
  glTranslatef(cp.mX, cp.mY, cp.mZ);
  glRotatef( cp.mPhi,   0, 0, 1);
  glRotatef(-cp.mTheta, 0, 1, 0);
  glTranslatef(-cp.mDist, 0, 0);
  glBegin(GL_LINE_LOOP);
  glVertex3f(0, -0.5, -0.5);
  glVertex3f(0, -0.5,  0.5);
  glVertex3f(0,  0.5,  0.5);
  glVertex3f(0,  0.5, -0.5);
  glEnd();
  glBegin(GL_LINES);
  glVertex3f(0, 0, 0); glVertex3f(-1, 0, 0);
  glEnd();
  glPopMatrix();
}
