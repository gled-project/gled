// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZGlLightModel_GL_RNR_H
#define GledCore_ZGlLightModel_GL_RNR_H

#include <Glasses/ZGlLightModel.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>

#include <string>

namespace gled {

class GLRnrDriver;
class GLStateDiffs;

class ZGlLightModel_GL_Rnr : public ZRnrModBase_GL_Rnr {
private:
  void _init();

  // The GL calls of SetupGL and ToGL.
  static void write_gl(const ZGlLightModel& x, GLRnrDriver* rd, bool resolved);

protected:
  ZGlLightModel*        mZGlLightModel;

public:
  ZGlLightModel_GL_Rnr(ZGlLightModel* idol) : ZRnrModBase_GL_Rnr(idol), mZGlLightModel(idol) {}

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  void SetupGL(RnrDriver* rd);

  // The state stacks' lenses the GL driver keeps (docs/render-rules.md). ToGL also sets the values
  // of an Off group: a stack's lens holds them as GL had them.
  static void Apply(ZGlLightModel& into, const ZGlLightModel& mod);
  static void Copy(ZGlLightModel& into, const ZGlLightModel& from);
  static void FromGL(ZGlLightModel& x, GLRnrDriver* rd);
#ifdef GLED_RNR_INSTRUMENTS
  static void CompareGL(const ZGlLightModel& x, GLRnrDriver* rd, GLStateDiffs& c);
#endif
  static void ToGL(const ZGlLightModel& x, GLRnrDriver* rd);
  // The bytes of what Copy copies, for the driver's render state.
  static void Content(const ZGlLightModel& x, std::string& bytes);

}; // endclass ZGlLightModel_GL_Rnr

} // endnamespace gled

#endif
