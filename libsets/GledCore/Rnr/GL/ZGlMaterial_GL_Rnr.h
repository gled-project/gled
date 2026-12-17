// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZGlMaterial_GL_RNR_H
#define GledCore_ZGlMaterial_GL_RNR_H

#include <Glasses/ZGlMaterial.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>

#include <string>

namespace gled {

class GLRnrDriver;
class GLStateDiffs;

class ZGlMaterial_GL_Rnr : public ZRnrModBase_GL_Rnr {
private:
  void _init();

  // The GL calls of SetupGL and ToGL.
  static void write_gl(const ZGlMaterial& x, GLRnrDriver* rd, bool resolved);
  static void clear_tracked(ZGlMaterial& x);

protected:
  ZGlMaterial*  mZGlMaterial;

public:
  ZGlMaterial_GL_Rnr(ZGlMaterial* idol) : ZRnrModBase_GL_Rnr(idol), mZGlMaterial(idol) {}

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  void SetupGL(RnrDriver* rd);

  // The state stacks' lenses the GL driver keeps (docs/render-rules.md). ToGL also sets the values
  // of an Off group: a stack's lens holds them as GL had them.
  static void Copy(ZGlMaterial& into, const ZGlMaterial& from);
  static void ToGL(const ZGlMaterial& x, GLRnrDriver* rd);
  // The bytes of what Copy copies, for the driver's render state; a tracked colour is NaN.
  static void Content(const ZGlMaterial& x, std::string& bytes);
  // An entry is two lenses, x[0] with the front face and x[1] with the back; both hold the mode.
  static void Apply(ZGlMaterial* const* into, const ZGlMaterial& mod);
  static void FromGL(ZGlMaterial* const* x, GLRnrDriver* rd);
#ifdef GLED_RNR_INSTRUMENTS
  static void CompareGL(const ZGlMaterial* const* x, GLRnrDriver* rd, GLStateDiffs& c);
#endif

}; // endclass ZGlMaterial_GL_Rnr

} // endnamespace gled

#endif
