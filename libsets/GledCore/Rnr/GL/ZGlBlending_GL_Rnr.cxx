// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGlBlending_GL_Rnr.h"
#include "GLRnrDriver.h"
#include <Glasses/ZGlColorFader.h>
#include <GL/glew.h>

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

namespace
{
  GLStateRegistration<ZGlBlending, ZGlBlending_GL_Rnr> s_state_registration;
}

/**************************************************************************/

void ZGlBlending_GL_Rnr::_init()
{}

/**************************************************************************/

void ZGlBlending_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  SetupGL(rd);
  rd->GL()->StateTracker().PushState(this, mZGlBlending);
}

void ZGlBlending_GL_Rnr::Draw(RnrDriver* rd)
{
  SetupGL(rd);
  rd->GL()->StateTracker().ApplyUnscoped(this, mZGlBlending);
}

void ZGlBlending_GL_Rnr::PostDraw(RnrDriver* rd)
{
  // Sets GL from the stack's lens below this mod's.
  rd->GL()->StateTracker().PopState(this, mZGlBlending);
  PARENT::PostDraw(rd);
}

/**************************************************************************/

void ZGlBlending_GL_Rnr::SetupGL(RnrDriver* rd)
{
  write_gl(*mZGlBlending, rd->GL(), false);
}

void ZGlBlending_GL_Rnr::ToGL(const ZGlBlending& x, GLRnrDriver* rd)
{
  write_gl(x, rd, true);
}

void ZGlBlending_GL_Rnr::write_gl(const ZGlBlending& x, GLRnrDriver* rd, bool resolved)
{
  auto blend = [&x, rd]()
  {
    rd->BlendFunc(x.mBSrcFac, x.mBDstFac);
    glBlendEquation(x.mBEquation);
    glBlendColor(x.mBConstCol.r(), x.mBConstCol.g(), x.mBConstCol.b(), x.mBConstCol.a());
  };
  auto fog = [&x]()
  {
    glFogi(GL_FOG_MODE, x.mFogMode);
    glHint(GL_FOG_HINT, x.mFogHint);
    glFogfv(GL_FOG_COLOR, x.mFogColor());
    glFogf(GL_FOG_DENSITY, x.mFogDensity);
    glFogf(GL_FOG_START, x.mFogBeg);
    glFogf(GL_FOG_END, x.mFogEnd);
  };

  switch(x.mBlendOp) {
  case ZRnrModBase::O_On:
    blend();
    glEnable(GL_BLEND);
    break;
  case ZRnrModBase::O_Off:
    glDisable(GL_BLEND);
    if (resolved) blend();
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }

  switch(x.mAntiAliasOp) {
  case ZRnrModBase::O_On:
    rd->PointSize(x.mPointSize);
    glHint(GL_POINT_SMOOTH_HINT, x.mPointHint);
    if(x.bPointSmooth)
      glEnable(GL_POINT_SMOOTH);
    else
      glDisable(GL_POINT_SMOOTH);

    rd->LineWidth(x.mLineWidth);
    glHint(GL_LINE_SMOOTH_HINT, x.mLineHint);
    if(x.bLineSmooth)
      glEnable(GL_LINE_SMOOTH);
    else
      glDisable(GL_LINE_SMOOTH);
    break;
  case ZRnrModBase::O_Off:
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_POINT_SMOOTH);
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }

  switch(x.mFogOp) {
  case ZRnrModBase::O_On:
    fog();
    glEnable(GL_FOG);
    break;
  case ZRnrModBase::O_Off:
    glDisable(GL_FOG);
    if (resolved) fog();
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }

  switch(x.mDepthOp) {
  case ZRnrModBase::O_On:
    glDepthFunc(x.mDepthFunc);
    glEnable(GL_DEPTH_TEST);
    break;
  case ZRnrModBase::O_Off:
    glDisable(GL_DEPTH_TEST);
    if (resolved) glDepthFunc(x.mDepthFunc);
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }
  switch(x.mDepthMaskOp) {
  case ZRnrModBase::O_On:
    glDepthMask(1);
    break;
  case ZRnrModBase::O_Off:
    glDepthMask(0);
    break;
  case ZRnrModBase::O_Nop:
  default:
    break;
  }
}

/**************************************************************************/
// The state stacks' lenses
/**************************************************************************/

void ZGlBlending_GL_Rnr::Apply(ZGlBlending& into, const ZGlBlending& mod)
{
  // mRnrAlgo is not GL state: it says how the blended draws are rendered, and goes with the blend op. An
  // Off that only disables leaves the values in GL, and so in the stack's lens.
  if (mod.mBlendOp == ZRnrModBase::O_On)
  {
    into.mBlendOp   = ZRnrModBase::O_On;
    into.mBSrcFac   = mod.mBSrcFac;
    into.mBDstFac   = mod.mBDstFac;
    into.mBEquation = mod.mBEquation;
    into.mBConstCol = mod.mBConstCol;
    into.mRnrAlgo   = mod.mRnrAlgo;
  }
  else if (mod.mBlendOp == ZRnrModBase::O_Off)
  {
    into.mBlendOp = ZRnrModBase::O_Off;
    into.mRnrAlgo = mod.mRnrAlgo;
  }
  if (mod.mAntiAliasOp == ZRnrModBase::O_On)
  {
    into.mAntiAliasOp = ZRnrModBase::O_On;
    into.bPointSmooth = mod.bPointSmooth;
    into.mPointSize   = mod.mPointSize;
    into.mPointHint   = mod.mPointHint;
    into.bLineSmooth  = mod.bLineSmooth;
    into.mLineWidth   = mod.mLineWidth;
    into.mLineHint    = mod.mLineHint;
  }
  else if (mod.mAntiAliasOp == ZRnrModBase::O_Off)
  {
    // Off turns smoothing off and keeps the sizes and hints.
    into.bPointSmooth = into.bLineSmooth = false;
  }
  if (mod.mFogOp == ZRnrModBase::O_On)
  {
    into.mFogOp      = ZRnrModBase::O_On;
    into.mFogMode    = mod.mFogMode;
    into.mFogHint    = mod.mFogHint;
    into.mFogColor   = mod.mFogColor;
    into.mFogDensity = mod.mFogDensity;
    into.mFogBeg     = mod.mFogBeg;
    into.mFogEnd     = mod.mFogEnd;
  }
  else if (mod.mFogOp == ZRnrModBase::O_Off)
  {
    into.mFogOp = ZRnrModBase::O_Off;
  }
  if (mod.mDepthOp == ZRnrModBase::O_On)
  {
    into.mDepthOp   = ZRnrModBase::O_On;
    into.mDepthFunc = mod.mDepthFunc;
  }
  else if (mod.mDepthOp == ZRnrModBase::O_Off)
  {
    into.mDepthOp = ZRnrModBase::O_Off;
  }
  if (mod.mDepthMaskOp != ZRnrModBase::O_Nop)
  {
    into.mDepthMaskOp = mod.mDepthMaskOp;
  }
}

UInt_t ZGlBlending_GL_Rnr::Groups(const ZGlBlending& mod)
{
  return (mod.mBlendOp     != ZRnrModBase::O_Nop ? G_Blend     : 0) |
         (mod.mDepthMaskOp != ZRnrModBase::O_Nop ? G_DepthMask : 0);
}

void ZGlBlending_GL_Rnr::Copy(ZGlBlending& into, const ZGlBlending& from)
{
  into.mBlendOp     = from.mBlendOp;
  into.mBSrcFac     = from.mBSrcFac;
  into.mBDstFac     = from.mBDstFac;
  into.mBEquation   = from.mBEquation;
  into.mBConstCol   = from.mBConstCol;
  into.mRnrAlgo     = from.mRnrAlgo;
  into.mAntiAliasOp = from.mAntiAliasOp;
  into.bPointSmooth = from.bPointSmooth;
  into.mPointSize   = from.mPointSize;
  into.mPointHint   = from.mPointHint;
  into.bLineSmooth  = from.bLineSmooth;
  into.mLineWidth   = from.mLineWidth;
  into.mLineHint    = from.mLineHint;
  into.mFogOp       = from.mFogOp;
  into.mFogMode     = from.mFogMode;
  into.mFogHint     = from.mFogHint;
  into.mFogColor    = from.mFogColor;
  into.mFogDensity  = from.mFogDensity;
  into.mFogBeg      = from.mFogBeg;
  into.mFogEnd      = from.mFogEnd;
  into.mDepthOp     = from.mDepthOp;
  into.mDepthFunc   = from.mDepthFunc;
  into.mDepthMaskOp = from.mDepthMaskOp;
}

void ZGlBlending_GL_Rnr::Content(const ZGlBlending& x, std::string& bytes)
{
  AppendBytes(bytes, x.mBlendOp, x.mBSrcFac, x.mBDstFac, x.mBEquation, x.mBConstCol, x.mRnrAlgo,
              x.mAntiAliasOp, x.bPointSmooth, x.mPointSize, x.mPointHint, x.bLineSmooth, x.mLineWidth, x.mLineHint,
              x.mFogOp, x.mFogMode, x.mFogHint, x.mFogColor, x.mFogDensity, x.mFogBeg, x.mFogEnd,
              x.mDepthOp, x.mDepthFunc, x.mDepthMaskOp);
}

void ZGlBlending_GL_Rnr::FromGL(ZGlBlending& x, GLRnrDriver* rd)
{
  GLfloat   f[4];
  GLint     i;
  GLboolean b;
  const ZGlColorFader &fader = rd->PeekColorFader();

  x.mBlendOp = glIsEnabled(GL_BLEND) ? ZRnrModBase::O_On : ZRnrModBase::O_Off;
  x.mRnrAlgo = ZGlBlending::RA_InPlace;
  glGetIntegerv(GL_BLEND_SRC_RGB, &i);      x.mBSrcFac   = i;
  glGetIntegerv(GL_BLEND_DST_RGB, &i);      x.mBDstFac   = i;
  glGetIntegerv(GL_BLEND_EQUATION_RGB, &i); x.mBEquation = i;
  glGetFloatv(GL_BLEND_COLOR, f);
  x.mBConstCol.rgba(f[0], f[1], f[2], f[3]);

  // write_gl scales the sizes by the fader; a stack's lens holds them unscaled.
  x.mAntiAliasOp = ZRnrModBase::O_On;
  x.bPointSmooth = glIsEnabled(GL_POINT_SMOOTH);
  glGetFloatv(GL_POINT_SIZE, f);           x.mPointSize = f[0] / fader.GetPointSizeFac();
  glGetIntegerv(GL_POINT_SMOOTH_HINT, &i); x.mPointHint = i;
  x.bLineSmooth  = glIsEnabled(GL_LINE_SMOOTH);
  glGetFloatv(GL_LINE_WIDTH, f);           x.mLineWidth = f[0] / fader.GetLineWidthFac();
  glGetIntegerv(GL_LINE_SMOOTH_HINT, &i);  x.mLineHint  = i;

  x.mFogOp = glIsEnabled(GL_FOG) ? ZRnrModBase::O_On : ZRnrModBase::O_Off;
  glGetIntegerv(GL_FOG_MODE, &i); x.mFogMode = i;
  glGetIntegerv(GL_FOG_HINT, &i); x.mFogHint = i;
  glGetFloatv(GL_FOG_COLOR, f);
  x.mFogColor.rgba(f[0], f[1], f[2], f[3]);
  glGetFloatv(GL_FOG_DENSITY, f); x.mFogDensity = f[0];
  glGetFloatv(GL_FOG_START, f);   x.mFogBeg     = f[0];
  glGetFloatv(GL_FOG_END, f);     x.mFogEnd     = f[0];

  x.mDepthOp = glIsEnabled(GL_DEPTH_TEST) ? ZRnrModBase::O_On : ZRnrModBase::O_Off;
  glGetIntegerv(GL_DEPTH_FUNC, &i); x.mDepthFunc = i;

  glGetBooleanv(GL_DEPTH_WRITEMASK, &b);
  x.mDepthMaskOp = b ? ZRnrModBase::O_On : ZRnrModBase::O_Off;
}

#ifdef GLED_RNR_INSTRUMENTS
void ZGlBlending_GL_Rnr::CompareGL(const ZGlBlending& x, GLRnrDriver* rd, GLStateDiffs& c)
{
  GLfloat   f[4];
  GLint     i;
  GLboolean b;

  c.Op("Blend", "BlendOp", x.mBlendOp, glIsEnabled(GL_BLEND));
  if (x.mBlendOp == ZRnrModBase::O_On)
  {
    // In a target over the frame's, GLRnrDriver::BlendFunc gives alpha factors of its own.
    GLenum a_src = x.mBSrcFac, a_dst = x.mBDstFac;
    if (rd->InTargetOver()) GLRnrDriver::OverAlphaFactors(x.mBSrcFac, x.mBDstFac, a_src, a_dst);
    glGetIntegerv(GL_BLEND_SRC_RGB, &i);        c.Enum("Blend", "BSrcFac", x.mBSrcFac, i);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &i);      c.Enum("Blend", "BSrcFac[alpha]", a_src, i);
    glGetIntegerv(GL_BLEND_DST_RGB, &i);        c.Enum("Blend", "BDstFac", x.mBDstFac, i);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &i);      c.Enum("Blend", "BDstFac[alpha]", a_dst, i);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &i);   c.Enum("Blend", "BEquation", x.mBEquation, i);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &i); c.Enum("Blend", "BEquation[alpha]", x.mBEquation, i);
    glGetFloatv(GL_BLEND_COLOR, f);             c.Floats("Blend", "BConstCol", x.mBConstCol(), f, 4);
  }

  c.MustBeOn("AntiAlias", "AntiAliasOp", x.mAntiAliasOp);
  c.Flag("AntiAlias", "PointSmooth", x.bPointSmooth, glIsEnabled(GL_POINT_SMOOTH));
  c.Flag("AntiAlias", "LineSmooth", x.bLineSmooth, glIsEnabled(GL_LINE_SMOOTH));
  if (x.mAntiAliasOp == ZRnrModBase::O_On)
  {
    const ZGlColorFader &fader = rd->PeekColorFader();
    const Float_t ps = x.mPointSize * fader.GetPointSizeFac();
    const Float_t lw = x.mLineWidth * fader.GetLineWidthFac();
    glGetFloatv(GL_POINT_SIZE, f);           c.Floats("AntiAlias", "PointSize", &ps, f, 1);
    glGetIntegerv(GL_POINT_SMOOTH_HINT, &i); c.Enum("AntiAlias", "PointHint", x.mPointHint, i);
    glGetFloatv(GL_LINE_WIDTH, f);           c.Floats("AntiAlias", "LineWidth", &lw, f, 1);
    glGetIntegerv(GL_LINE_SMOOTH_HINT, &i);  c.Enum("AntiAlias", "LineHint", x.mLineHint, i);
  }

  c.Op("Fog", "FogOp", x.mFogOp, glIsEnabled(GL_FOG));
  if (x.mFogOp == ZRnrModBase::O_On)
  {
    glGetIntegerv(GL_FOG_MODE, &i); c.Enum("Fog", "FogMode", x.mFogMode, i);
    glGetIntegerv(GL_FOG_HINT, &i); c.Enum("Fog", "FogHint", x.mFogHint, i);
    glGetFloatv(GL_FOG_COLOR, f);   c.Floats("Fog", "FogColor", x.mFogColor(), f, 4);
    glGetFloatv(GL_FOG_DENSITY, f); c.Floats("Fog", "FogDensity", &x.mFogDensity, f, 1);
    glGetFloatv(GL_FOG_START, f);   c.Floats("Fog", "FogBeg", &x.mFogBeg, f, 1);
    glGetFloatv(GL_FOG_END, f);     c.Floats("Fog", "FogEnd", &x.mFogEnd, f, 1);
  }

  c.Op("Depth", "DepthOp", x.mDepthOp, glIsEnabled(GL_DEPTH_TEST));
  if (x.mDepthOp == ZRnrModBase::O_On)
  {
    glGetIntegerv(GL_DEPTH_FUNC, &i); c.Enum("Depth", "DepthFunc", x.mDepthFunc, i);
  }

  glGetBooleanv(GL_DEPTH_WRITEMASK, &b);
  c.Op("DepthMask", "DepthMaskOp", x.mDepthMaskOp, b);
}
#endif
