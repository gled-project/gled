// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGlLightModel_GL_Rnr.h"
#include "GLRnrDriver.h"
#include <GL/glew.h>

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

namespace
{
  GLStateRegistration<ZGlLightModel, ZGlLightModel_GL_Rnr> s_state_registration;
}

/**************************************************************************/

void ZGlLightModel_GL_Rnr::_init()
{}

/**************************************************************************/

void ZGlLightModel_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  SetupGL(rd);
  rd->GL()->StateTracker().PushState(this, mZGlLightModel);
}

void ZGlLightModel_GL_Rnr::Draw(RnrDriver* rd)
{
  SetupGL(rd);
  rd->GL()->StateTracker().ApplyUnscoped(this, mZGlLightModel);
}

void ZGlLightModel_GL_Rnr::PostDraw(RnrDriver* rd)
{
  // Sets GL from the stack's lens below this mod's.
  rd->GL()->StateTracker().PopState(this, mZGlLightModel);
  PARENT::PostDraw(rd);
}

/**************************************************************************/

void ZGlLightModel_GL_Rnr::SetupGL(RnrDriver* rd)
{
  write_gl(*mZGlLightModel, rd->GL(), false);
}

void ZGlLightModel_GL_Rnr::ToGL(const ZGlLightModel& x, GLRnrDriver* rd)
{
  write_gl(x, rd, true);
}

void ZGlLightModel_GL_Rnr::write_gl(const ZGlLightModel& x, GLRnrDriver* rd, bool resolved)
{
  auto light_model = [&x]()
  {
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, x.mLiMoAmbient());
    glLightModeli (GL_LIGHT_MODEL_COLOR_CONTROL, x.mLiMoColorCtrl);
    glLightModeli (GL_LIGHT_MODEL_LOCAL_VIEWER, x.bLiMoLocViewer);
    glLightModeli (GL_LIGHT_MODEL_TWO_SIDE, x.bLiMoTwoSide);
  };

  switch(x.mLightModelOp) {
  case ZRnrModBase::O_On:
    glEnable(GL_LIGHTING);
    light_model();
    break;
  case ZRnrModBase::O_Off:
    glDisable(GL_LIGHTING);
    if (resolved) light_model();
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }

  // Off does nothing; a stack's lens has the shade model On.
  switch(x.mShadeModelOp) {
  case ZRnrModBase::O_On:
    glShadeModel(x.mShadeModel);
    glFrontFace(x.mFrontFace);
    glPolygonMode(GL_FRONT, x.mFrontMode);
    glPolygonMode(GL_BACK,  x.mBackMode);
    break;
  case ZRnrModBase::O_Off:
  case ZRnrModBase::O_Nop:
  default:
    break;
  }

  switch(x.mFaceCullOp) {
  case ZRnrModBase::O_On:
    glCullFace(x.mFaceCullMode);
    glEnable(GL_CULL_FACE);
    break;
  case ZRnrModBase::O_Off:
    glDisable(GL_CULL_FACE);
    if (resolved) glCullFace(x.mFaceCullMode);
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }
}

/**************************************************************************/
// The state stacks' lenses
/**************************************************************************/

void ZGlLightModel_GL_Rnr::Apply(ZGlLightModel& into, const ZGlLightModel& mod)
{
  // An Off that only disables leaves the values in GL, and so in the stack's lens.
  if (mod.mLightModelOp == ZRnrModBase::O_On)
  {
    into.mLightModelOp  = ZRnrModBase::O_On;
    into.mLiMoAmbient   = mod.mLiMoAmbient;
    into.mLiMoColorCtrl = mod.mLiMoColorCtrl;
    into.bLiMoLocViewer = mod.bLiMoLocViewer;
    into.bLiMoTwoSide   = mod.bLiMoTwoSide;
  }
  else if (mod.mLightModelOp == ZRnrModBase::O_Off)
  {
    into.mLightModelOp = ZRnrModBase::O_Off;
  }
  if (mod.mShadeModelOp == ZRnrModBase::O_On)
  {
    into.mShadeModelOp = ZRnrModBase::O_On;
    into.mShadeModel   = mod.mShadeModel;
    into.mFrontFace    = mod.mFrontFace;
    into.mFrontMode    = mod.mFrontMode;
    into.mBackMode     = mod.mBackMode;
  }
  if (mod.mFaceCullOp == ZRnrModBase::O_On)
  {
    into.mFaceCullOp   = ZRnrModBase::O_On;
    into.mFaceCullMode = mod.mFaceCullMode;
  }
  else if (mod.mFaceCullOp == ZRnrModBase::O_Off)
  {
    into.mFaceCullOp = ZRnrModBase::O_Off;
  }
}

void ZGlLightModel_GL_Rnr::Copy(ZGlLightModel& into, const ZGlLightModel& from)
{
  into.mLightModelOp  = from.mLightModelOp;
  into.mLiMoAmbient   = from.mLiMoAmbient;
  into.mLiMoColorCtrl = from.mLiMoColorCtrl;
  into.bLiMoLocViewer = from.bLiMoLocViewer;
  into.bLiMoTwoSide   = from.bLiMoTwoSide;
  into.mShadeModelOp  = from.mShadeModelOp;
  into.mShadeModel    = from.mShadeModel;
  into.mFrontFace     = from.mFrontFace;
  into.mFrontMode     = from.mFrontMode;
  into.mBackMode      = from.mBackMode;
  into.mFaceCullOp    = from.mFaceCullOp;
  into.mFaceCullMode  = from.mFaceCullMode;
}

void ZGlLightModel_GL_Rnr::Content(const ZGlLightModel& x, std::string& bytes)
{
  AppendBytes(bytes, x.mLightModelOp, x.mLiMoAmbient, x.mLiMoColorCtrl, x.bLiMoLocViewer, x.bLiMoTwoSide,
              x.mShadeModelOp, x.mShadeModel, x.mFrontFace, x.mFrontMode, x.mBackMode,
              x.mFaceCullOp, x.mFaceCullMode);
}

void ZGlLightModel_GL_Rnr::FromGL(ZGlLightModel& x, GLRnrDriver* rd)
{
  GLfloat f[4];
  GLint   i[2];

  x.mLightModelOp = glIsEnabled(GL_LIGHTING) ? ZRnrModBase::O_On : ZRnrModBase::O_Off;
  glGetFloatv(GL_LIGHT_MODEL_AMBIENT, f);
  x.mLiMoAmbient.rgba(f[0], f[1], f[2], f[3]);
  glGetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, i); x.mLiMoColorCtrl = i[0];
  glGetIntegerv(GL_LIGHT_MODEL_LOCAL_VIEWER, i);  x.bLiMoLocViewer = i[0];
  glGetIntegerv(GL_LIGHT_MODEL_TWO_SIDE, i);      x.bLiMoTwoSide   = i[0];

  x.mShadeModelOp = ZRnrModBase::O_On;
  glGetIntegerv(GL_SHADE_MODEL, i);  x.mShadeModel = i[0];
  glGetIntegerv(GL_FRONT_FACE, i);   x.mFrontFace  = i[0];
  glGetIntegerv(GL_POLYGON_MODE, i); x.mFrontMode  = i[0]; x.mBackMode = i[1];

  x.mFaceCullOp = glIsEnabled(GL_CULL_FACE) ? ZRnrModBase::O_On : ZRnrModBase::O_Off;
  glGetIntegerv(GL_CULL_FACE_MODE, i); x.mFaceCullMode = i[0];
}

#ifdef GLED_RNR_INSTRUMENTS
void ZGlLightModel_GL_Rnr::CompareGL(const ZGlLightModel& x, GLRnrDriver* rd, GLStateDiffs& c)
{
  GLfloat f[4];
  GLint   i[2];

  c.Op("LightModel", "LightModelOp", x.mLightModelOp, glIsEnabled(GL_LIGHTING));
  if (x.mLightModelOp == ZRnrModBase::O_On)
  {
    glGetFloatv(GL_LIGHT_MODEL_AMBIENT, f);
    c.Floats("LightModel", "LiMoAmbient", x.mLiMoAmbient(), f, 4);
    glGetIntegerv(GL_LIGHT_MODEL_COLOR_CONTROL, i);
    c.Enum("LightModel", "LiMoColorCtrl", x.mLiMoColorCtrl, i[0]);
    glGetIntegerv(GL_LIGHT_MODEL_LOCAL_VIEWER, i);
    c.Flag("LightModel", "LiMoLocViewer", x.bLiMoLocViewer, i[0]);
    glGetIntegerv(GL_LIGHT_MODEL_TWO_SIDE, i);
    c.Flag("LightModel", "LiMoTwoSide", x.bLiMoTwoSide, i[0]);
  }

  c.MustBeOn("ShadeModel", "ShadeModelOp", x.mShadeModelOp);
  if (x.mShadeModelOp == ZRnrModBase::O_On)
  {
    glGetIntegerv(GL_SHADE_MODEL, i);
    c.Enum("ShadeModel", "ShadeModel", x.mShadeModel, i[0]);
    glGetIntegerv(GL_FRONT_FACE, i);
    c.Enum("ShadeModel", "FrontFace", x.mFrontFace, i[0]);
    glGetIntegerv(GL_POLYGON_MODE, i);
    c.Enum("ShadeModel", "FrontMode", x.mFrontMode, i[0]);
    c.Enum("ShadeModel", "BackMode", x.mBackMode, i[1]);
  }

  c.Op("FaceCull", "FaceCullOp", x.mFaceCullOp, glIsEnabled(GL_CULL_FACE));
  if (x.mFaceCullOp == ZRnrModBase::O_On)
  {
    glGetIntegerv(GL_CULL_FACE_MODE, i);
    c.Enum("FaceCull", "FaceCullMode", x.mFaceCullMode, i[0]);
  }
}
#endif
