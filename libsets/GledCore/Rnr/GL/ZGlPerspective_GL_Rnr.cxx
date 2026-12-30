// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGlPerspective_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>

#include <GL/glew.h>

#include <TMath.h>

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

/**************************************************************************/

void ZGlPerspective_GL_Rnr::_init()
{}

/**************************************************************************/

namespace
{
  // Fills the projection of the view mode and the offset, as push hands them to GL. Returns false for VM_Nop.
  bool projection_and_offset(const ZGlPerspective& M, RnrDriver* rd, RnrProjection& f, Float_t* o)
  {
    o[0] = M.GetOx(); o[1] = M.GetOy(); o[2] = M.GetOz();
    f = RnrProjection { 0, 0, 0, 0, M.GetNear(), M.GetFar(), true };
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
      case ZGlPerspective::VM_Perspective:
      {
        f.bOrtho  = false;
        // glFrustum needs a positive near distance, and the ortho modes' default is 0.
        f.fNear   = TMath::Max(M.GetNear(), 1e-6f);
        f.fFar    = M.GetFar();
        f.fTop    = f.fNear * TMath::Tan(0.5 * TMath::DegToRad() * M.GetPerspZFov());
        f.fBottom = -f.fTop;
        f.fRight  = f.fTop * rd->GetWidth() / TMath::Max(rd->GetHeight(), 1);
        f.fLeft   = -f.fRight;
        return true;
      }
      default:
        return false;
    }
  }
}

bool ZGlPerspective_GL_Rnr::push(RnrDriver* rd)
{
  RnrCamera c;
  Float_t   o[3];
  if ( ! projection_and_offset(*mZGlPerspective, rd, c.fProjection, o)) return false;

  const RnrProjection &f = c.fProjection;
  glPushMatrix();
  glLoadIdentity();
  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadMatrixd(rd->GetProjBase().Array());
  if (f.bOrtho) glOrtho  (f.fLeft, f.fRight, f.fBottom, f.fTop, f.fNear, f.fFar);
  else          glFrustum(f.fLeft, f.fRight, f.fBottom, f.fTop, f.fNear, f.fFar);
  glMatrixMode(GL_MODELVIEW);
  glTranslatef(o[0], o[1], o[2]);

  // The renderables below draw with this camera. Its view is the offset times the inverse of the frame this mod is
  // in, so that the global transforms below give GL's model-view.
  c.fView = rd->ToGCS();
  c.fView.Invert();
  c.fView.Move3PF(o[0], o[1], o[2]);
  rd->GL()->PushCamera(c);
  return true;
}

void ZGlPerspective_GL_Rnr::pop(RnrDriver* rd)
{
  glMatrixMode(GL_PROJECTION); glPopMatrix();
  glMatrixMode(GL_MODELVIEW);  glPopMatrix();
  rd->GL()->PopCamera();
}

void ZGlPerspective_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  mPushed.push_back(push(rd));
}

void ZGlPerspective_GL_Rnr::Draw(RnrDriver* rd)
{
  if (push(rd)) rd->RegisterRestoreDriverAtListEnd([this, rd]() { pop(rd); });
}

void ZGlPerspective_GL_Rnr::PostDraw(RnrDriver* rd)
{
  if ( ! mPushed.empty())
  {
    if (mPushed.back()) pop(rd);
    mPushed.pop_back();
  }
  PARENT::PostDraw(rd);
}
