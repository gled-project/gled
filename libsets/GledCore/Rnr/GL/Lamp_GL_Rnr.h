// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Lamp_GL_RNR_H
#define GledCore_Lamp_GL_RNR_H

#include <Glasses/Lamp.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>

namespace gled {

class Lamp_GL_Rnr : public ZNode_GL_Rnr {
private:

protected:
  Lamp*         mLamp;
  Int_t         mLampID;        // X{G}

  // A spot, as LampOn sets it up: its marker shows the direction.
  bool is_spot() const;

public:
  Lamp_GL_Rnr(Lamp* idol) : ZNode_GL_Rnr(idol), mLamp(idol), mLampID(-1) {}

  // Turns the lamp on or off by bOnIfOff and bOffIfOn, before ZNode's PreDraw pushes the lamp's transform, which
  // LampOn applies itself.
  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  // The marker.
  virtual bool Fabricate(RnrDriver* rd);
  virtual void CleanUp(RnrDriver* rd);
  // Its marker is drawn in place, never blended.
  virtual bool IsBlended(RnrDriver*) { return false; }

  int LampOn(RnrDriver* rd, const HTransD* t=0);
  int LampOff(RnrDriver* rd);

#include "Lamp_GL_Rnr.h7"
}; // endclass Lamp_GL_Rnr

} // endnamespace gled

#endif
