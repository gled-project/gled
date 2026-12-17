// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_SolarSystem_GL_RNR_H
#define Var1_SolarSystem_GL_RNR_H

#include <Glasses/SolarSystem.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <RnrBase/REveRenderData.h>

#include <optional>
#include <vector>

namespace gled {

class SolarSystem_GL_Rnr : public ZNode_GL_Rnr
{
private:
  void _init();

protected:
  SolarSystem*  mSolarSystem;
  // The solid and the stippled rings, one index range per ring, built for the orbit radius mMeshMaxR, and the
  // balls' velocity lines; both made only at the first visit in a render.
  std::optional<REveRenderData> mRingMeshes[2], mVelocityMesh;
  std::vector<UInt_t>           mRingRanges[2];
  Double_t                      mMeshMaxR;
  TimeStamp_t                   mRingMeshesStamp, mVelocityMeshStamp;
  RnrRenderMark                 mMeshMark;

public:
  SolarSystem_GL_Rnr(SolarSystem* idol) :
    ZNode_GL_Rnr(idol), mSolarSystem(idol)
  { _init(); }

  //virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  //virtual void PostDraw(RnrDriver* rd);
  // Hands the rings and the velocity lines as unlit lines, with the vertices and widths Draw uses.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass SolarSystem_GL_Rnr

} // endnamespace gled

#endif
