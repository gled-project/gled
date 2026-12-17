// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZGlBlending_GL_RNR_H
#define GledCore_ZGlBlending_GL_RNR_H

#include <Glasses/ZGlBlending.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>

#include <string>

namespace gled {

class GLRnrDriver;
class GLStateDiffs;

class ZGlBlending_GL_Rnr : public ZRnrModBase_GL_Rnr {
private:
  void _init();

  // The GL calls of SetupGL and ToGL.
  static void write_gl(const ZGlBlending& x, GLRnrDriver* rd, bool resolved);

protected:
  ZGlBlending*  mZGlBlending;

public:
  ZGlBlending_GL_Rnr(ZGlBlending* idol) : ZRnrModBase_GL_Rnr(idol), mZGlBlending(idol) {}

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  void SetupGL(RnrDriver* rd);

  // The groups a mod sets, by bit, as Groups gives them: the blend op with the algorithm, and the depth writes.
  enum Group_e { G_Blend = 1, G_DepthMask = 2 };

  // The state stacks' lenses the GL driver keeps (docs/render-rules.md). ToGL also sets the values
  // of an Off group: a stack's lens holds them as GL had them.
  static void Apply(ZGlBlending& into, const ZGlBlending& mod);
  static UInt_t Groups(const ZGlBlending& mod);
  static void Copy(ZGlBlending& into, const ZGlBlending& from);
  static void FromGL(ZGlBlending& x, GLRnrDriver* rd);
#ifdef GLED_RNR_INSTRUMENTS
  static void CompareGL(const ZGlBlending& x, GLRnrDriver* rd, GLStateDiffs& c);
#endif
  static void ToGL(const ZGlBlending& x, GLRnrDriver* rd);
  // The bytes of what Copy copies, for the driver's render state.
  static void Content(const ZGlBlending& x, std::string& bytes);

}; // endclass ZGlBlending_GL_Rnr

} // endnamespace gled

#endif
