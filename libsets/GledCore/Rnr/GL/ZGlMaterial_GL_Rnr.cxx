// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGlMaterial_GL_Rnr.h"
#include "GLRnrDriver.h"
#include <GL/glew.h>

#include <cmath>
#include <limits>

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

namespace
{
  GLStateRegistration<ZGlMaterial, ZGlMaterial_GL_Rnr, 2> s_state_registration;

  const GLenum s_mat_params[4] = { GL_AMBIENT, GL_DIFFUSE, GL_SPECULAR, GL_EMISSION };
  const char* const s_mat_names[2][6] =
  {
    { "Ambient", "Diffuse", "Specular", "Emission", "Shininess", "MatOp" },
    { "Ambient[back]", "Diffuse[back]", "Specular[back]", "Emission[back]", "Shininess[back]", "MatOp[back]" }
  };

  // Whether colour material, when on, sets param of face from the current colour.
  bool tracked(bool on, GLint cm_face, GLint cm_param, GLenum face, GLenum param)
  {
    return on && (cm_face == GL_FRONT_AND_BACK || cm_face == (GLint) face) &&
           (cm_param == (GLint) param ||
            (cm_param == GL_AMBIENT_AND_DIFFUSE && (param == GL_AMBIENT || param == GL_DIFFUSE)));
  }

  bool has_value(const ZColor& c) { return ! std::isnan(c.r()); }
}

/**************************************************************************/

void ZGlMaterial_GL_Rnr::_init()
{}

/**************************************************************************/

void ZGlMaterial_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  SetupGL(rd);
  rd->GL()->StateTracker().PushState(this, mZGlMaterial);
}

void ZGlMaterial_GL_Rnr::Draw(RnrDriver* rd)
{
  SetupGL(rd);
  rd->GL()->StateTracker().ApplyUnscoped(this, mZGlMaterial);
}

void ZGlMaterial_GL_Rnr::PostDraw(RnrDriver* rd)
{
  // Sets GL from the stack's lens below this mod's.
  rd->GL()->StateTracker().PopState(this, mZGlMaterial);
  PARENT::PostDraw(rd);
}

/**************************************************************************/

void ZGlMaterial_GL_Rnr::SetupGL(RnrDriver* rd)
{
  write_gl(*mZGlMaterial, rd->GL(), false);
}

void ZGlMaterial_GL_Rnr::ToGL(const ZGlMaterial& x, GLRnrDriver* rd)
{
  write_gl(x, rd, true);
}

void ZGlMaterial_GL_Rnr::write_gl(const ZGlMaterial& x, GLRnrDriver* rd, bool resolved)
{
  // Colour material first: GL ignores glMaterial for the colours it tracks.
  switch(x.mModeOp) {
  case ZRnrModBase::O_On:
    glColorMaterial(x.mModeFace, x.mModeColor);
    glEnable(GL_COLOR_MATERIAL);
    break;
  case ZRnrModBase::O_Off:
    glDisable(GL_COLOR_MATERIAL);
    if (resolved) glColorMaterial(x.mModeFace, x.mModeColor);
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }

  // Off does nothing; a stack's lens has the material On.
  if(x.mMatOp == ZRnrModBase::O_On) {
    glMaterialf(x.mFace, GL_SHININESS, x.mShininess);
    const ZColor* const cols[4] = { &x.mAmbient, &x.mDiffuse, &x.mSpecular, &x.mEmission };
    for (int p = 0; p < 4; ++p)
      if ( ! resolved || has_value(*cols[p])) glMaterialfv(x.mFace, s_mat_params[p], (*cols[p])());
  }
}

/**************************************************************************/
// The state stacks' lenses
/**************************************************************************/

// A colour that colour material tracks has no value in a stack's lens: GL holds the current
// colour there, and once tracking stops the colour of that moment. NaN marks it.
void ZGlMaterial_GL_Rnr::clear_tracked(ZGlMaterial& x)
{
  const Float_t nan = std::numeric_limits<Float_t>::quiet_NaN();
  ZColor* const cols[4] = { &x.mAmbient, &x.mDiffuse, &x.mSpecular, &x.mEmission };
  for (int p = 0; p < 4; ++p)
    if (tracked(x.mModeOp == ZRnrModBase::O_On, x.mModeFace, x.mModeColor, x.mFace, s_mat_params[p]))
      cols[p]->rgba(nan, nan, nan, nan);
}

void ZGlMaterial_GL_Rnr::Apply(ZGlMaterial* const* into, const ZGlMaterial& mod)
{
  for (int k = 0; k < 2; ++k)
  {
    ZGlMaterial &x = *into[k];
    // An Off that only disables leaves the values in GL, and so in the stack's lens.
    if (mod.mModeOp == ZRnrModBase::O_On)
    {
      x.mModeOp    = ZRnrModBase::O_On;
      x.mModeFace  = mod.mModeFace;
      x.mModeColor = mod.mModeColor;
    }
    else if (mod.mModeOp == ZRnrModBase::O_Off)
    {
      x.mModeOp = ZRnrModBase::O_Off;
    }
    if (mod.mMatOp == ZRnrModBase::O_On && (mod.mFace == GL_FRONT_AND_BACK || mod.mFace == x.mFace))
    {
      x.mShininess = mod.mShininess;
      x.mAmbient   = mod.mAmbient;
      x.mDiffuse   = mod.mDiffuse;
      x.mSpecular  = mod.mSpecular;
      x.mEmission  = mod.mEmission;
    }
    clear_tracked(x);
  }
}

void ZGlMaterial_GL_Rnr::Copy(ZGlMaterial& into, const ZGlMaterial& from)
{
  into.mMatOp     = from.mMatOp;
  into.mFace      = from.mFace;
  into.mShininess = from.mShininess;
  into.mAmbient   = from.mAmbient;
  into.mDiffuse   = from.mDiffuse;
  into.mSpecular  = from.mSpecular;
  into.mEmission  = from.mEmission;
  into.mModeOp    = from.mModeOp;
  into.mModeFace  = from.mModeFace;
  into.mModeColor = from.mModeColor;
}

void ZGlMaterial_GL_Rnr::Content(const ZGlMaterial& x, std::string& bytes)
{
  AppendBytes(bytes, x.mMatOp, x.mFace, x.mShininess, x.mAmbient, x.mDiffuse, x.mSpecular, x.mEmission,
              x.mModeOp, x.mModeFace, x.mModeColor);
}

void ZGlMaterial_GL_Rnr::FromGL(ZGlMaterial* const* x, GLRnrDriver* rd)
{
  const bool cm_on = glIsEnabled(GL_COLOR_MATERIAL);
  GLint      cm_face, cm_param;
  glGetIntegerv(GL_COLOR_MATERIAL_FACE, &cm_face);
  glGetIntegerv(GL_COLOR_MATERIAL_PARAMETER, &cm_param);

  for (int k = 0; k < 2; ++k)
  {
    ZGlMaterial  &m    = *x[k];
    const GLenum  face = k ? GL_BACK : GL_FRONT;
    ZColor* const cols[4] = { &m.mAmbient, &m.mDiffuse, &m.mSpecular, &m.mEmission };
    GLfloat       f[4];
    m.mMatOp = ZRnrModBase::O_On;
    m.mFace  = face;
    for (int p = 0; p < 4; ++p)
    {
      glGetMaterialfv(face, s_mat_params[p], f);
      cols[p]->rgba(f[0], f[1], f[2], f[3]);
    }
    glGetMaterialfv(face, GL_SHININESS, f);
    m.mShininess = f[0];

    m.mModeOp    = cm_on ? ZRnrModBase::O_On : ZRnrModBase::O_Off;
    m.mModeFace  = cm_face;
    m.mModeColor = cm_param;
    clear_tracked(m);
  }
}

#ifdef GLED_RNR_INSTRUMENTS
void ZGlMaterial_GL_Rnr::CompareGL(const ZGlMaterial* const* x, GLRnrDriver* rd, GLStateDiffs& c)
{
  const bool cm_on = glIsEnabled(GL_COLOR_MATERIAL);
  GLint      cm_face, cm_param;
  glGetIntegerv(GL_COLOR_MATERIAL_FACE, &cm_face);
  glGetIntegerv(GL_COLOR_MATERIAL_PARAMETER, &cm_param);

  // The mode is the same in both lenses.
  const ZGlMaterial &front = *x[0];
  c.Op("Mode", "ModeOp", front.mModeOp, cm_on);
  if (front.mModeOp == ZRnrModBase::O_On)
  {
    c.Enum("Mode", "ModeFace", front.mModeFace, cm_face);
    c.Enum("Mode", "ModeColor", front.mModeColor, cm_param);
  }

  for (int k = 0; k < 2; ++k)
  {
    const ZGlMaterial &m = *x[k];
    const GLenum face = k ? GL_BACK : GL_FRONT;
    c.MustBeOn("Mat", s_mat_names[k][5], m.mMatOp);
    if (m.mMatOp != ZRnrModBase::O_On) continue;
    const ZColor* const cols[4] = { &m.mAmbient, &m.mDiffuse, &m.mSpecular, &m.mEmission };
    GLfloat f[4];
    for (int p = 0; p < 4; ++p)
    {
      if (tracked(cm_on, cm_face, cm_param, face, s_mat_params[p]) || ! has_value(*cols[p]))
        continue;
      glGetMaterialfv(face, s_mat_params[p], f);
      c.Floats("Mat", s_mat_names[k][p], (*cols[p])(), f, 4);
    }
    glGetMaterialfv(face, GL_SHININESS, f);
    c.Floats("Mat", s_mat_names[k][4], &m.mShininess, f, 1);
  }
}
#endif
