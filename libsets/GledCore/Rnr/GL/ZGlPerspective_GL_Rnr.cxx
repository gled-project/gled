// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGlPerspective_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>

#include <GL/glew.h>

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

/**************************************************************************/

void ZGlPerspective_GL_Rnr::_init()
{}

/**************************************************************************/

namespace
{
  // The frustum of the view mode, orthographic, and the offset, as setup_matrices hands them to GL; false for a mode
  // without a frustum.
  bool frustum_and_offset(const ZGlPerspective& M, RnrDriver* rd, RnrFrustum& f, Float_t* o)
  {
    o[0] = M.GetOx(); o[1] = M.GetOy(); o[2] = M.GetOz();
    f = RnrFrustum { 0, 0, 0, 0, M.GetOrthoNear(), M.GetOrthoFar(), true };
    switch (M.GetViewMode())
    {
      case ZGlPerspective::VM_OrthoPixel:
      {
        if (o[0] < 0) o[0] += rd->GetWidth();
        if (o[1] < 0) o[1] += rd->GetHeight();
        f.fRight = rd->GetWidth();
        f.fTop   = rd->GetHeight();
        return true;
      }
      case ZGlPerspective::VM_OrthoFixed:
      {
        f.fRight = M.GetOrthoW();
        f.fTop   = M.GetOrthoH();
        return true;
      }
      case ZGlPerspective::VM_OrthoTrueAspect:
      {
        Int_t w = rd->GetWidth(), h = rd->GetHeight();
        if (w > h)
        {
          Float_t ww = (Float_t) w / h;
          f.fLeft = -ww; f.fRight = ww; f.fBottom = -1; f.fTop = 1;
        }
        else
        {
          Float_t hh = (Float_t) h / w;
          f.fLeft = -1; f.fRight = 1; f.fBottom = -hh; f.fTop = hh;
        }
        return true;
      }
      default:
        return false;
    }
  }
}

void ZGlPerspective_GL_Rnr::setup_matrices(RnrDriver* rd, bool push_p)
{
  ZGlPerspective& M = *mZGlPerspective;
  RnrFrustum      f;
  Float_t         o[3];
  const bool      ortho = frustum_and_offset(M, rd, f, o);

  if (M.mViewMode != ZGlPerspective::VM_Nop)
  {
    if (push_p)
      glPushMatrix();
    glLoadIdentity();

    glMatrixMode(GL_PROJECTION);
    if (push_p)
      glPushMatrix();
    glLoadMatrixd(rd->GetProjBase().Array());
    if (ortho)
      glOrtho(f.fLeft, f.fRight, f.fBottom, f.fTop, f.fNear, f.fFar);
    glMatrixMode(GL_MODELVIEW);
  }

  glTranslatef(o[0], o[1], o[2]);
}

void ZGlPerspective_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  setup_matrices(rd, true);
  // The renderables below draw with this camera. Its view is the offset times the inverse of the frame this mod is
  // in, so that the global transforms below give GL's model-view.
  ZGlPerspective& M = *mZGlPerspective;
  if (M.mViewMode != ZGlPerspective::VM_Nop)
  {
    RnrCamera c;
    Float_t   o[3];
    frustum_and_offset(M, rd, c.fFrustum, o);
    c.fView = rd->ToGCS();
    c.fView.Invert();
    c.fView.Move3PF(o[0], o[1], o[2]);
    rd->GL()->PushCamera(c);
  }
}

void ZGlPerspective_GL_Rnr::Draw(RnrDriver* rd)
{
  setup_matrices(rd, false);
}

void ZGlPerspective_GL_Rnr::PostDraw(RnrDriver* rd)
{
  ZGlPerspective& M = *mZGlPerspective;
  if (M.mViewMode != ZGlPerspective::VM_Nop)
  {
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    rd->GL()->PopCamera();
  }
  PARENT::PostDraw(rd);
}
