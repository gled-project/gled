// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Tmp1_ShaderRnrMod_GL_RNR_H
#define Tmp1_ShaderRnrMod_GL_RNR_H

#include <Glasses/ShaderRnrMod.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>
#include <Rnr/GL/GLRnrDriver.h>

namespace gled {

class Sphere;

// Provisional: draws a Sphere in place of its gluSphere when this mod is active.
class ShaderRnrMod_GL_Rnr : public ZRnrModBase_GL_Rnr, public GLItemDrawer
{
private:
  void _init();

protected:
  ShaderRnrMod* mShaderRnrMod;
  // The path at the last draw, and the serial of the last entry into P_ShaderStateCompiled.
  Int_t         mPrevPath;
  UInt_t        mCompiledSerial;

  bool draw_from_state(GLRnrDriver* rd, Sphere* sphere, ShaderRnrMod::Path_e path);

public:
  ShaderRnrMod_GL_Rnr(ShaderRnrMod* idol);
  virtual ~ShaderRnrMod_GL_Rnr();

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  virtual bool DrawItem(GLRnrDriver* rd, A_Rnr* item);

}; // endclass ShaderRnrMod_GL_Rnr

} // endnamespace gled

#endif
