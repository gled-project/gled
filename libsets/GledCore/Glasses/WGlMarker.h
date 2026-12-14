// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_WGlMarker_H
#define GledCore_WGlMarker_H

#include <Glasses/WGlButton.h>
#include <Stones/ZColor.h>

namespace gled {

// A button in the scene, a pulsing sphere, that a headset's head pushes by
// entering its region, a column about the marker's z axis; leaving the
// region calls the leave method, on the callback's alpha as the callback.
class WGlMarker : public WGlButton
{
  MAC_RNR_FRIENDS(WGlMarker);

private:
  void _init();

protected:
  // The sphere's radius; the region's radius and how far it reaches below
  // the marker, to its floor ring, and above it; in the marker's frame.
  Float_t       mRadius;      // X{GS}   7 Value(-range=>[0,1000,1,1000], -join=>1)
  Float_t       mRegion;      // X{GS}   7 Value(-range=>[0,1000,1,1000])
  Float_t       mRegionBelow; // X{GS}   7 Value(-range=>[0,1000,1,1000], -join=>1)
  Float_t       mRegionAbove; // X{GS}   7 Value(-range=>[0,1000,1,1000])
  // The pulse's period, s, 0 for none; the region's opacity.
  Float_t       mPulse;       // X{GS}   7 Value(-range=>[0,100,1,100], -join=>1)
  Float_t       mRegionAlpha; // X{GS}   7 Value(-range=>[0,1,1,1000])
  Int_t         mLOD;         // X{GS}   7 Value(-range=>[4,100,1,1], -join=>1)
  ZColor        mColor;       // X{PRGS} 7 ColorButt()

  TString             mLeaveMethodName; // X{GRS} Ray{CbackReset} 7 Textor()
  GledNS::MethodInfo* mLeaveMethodInfo; //!

public:
  WGlMarker(const Text_t* n="WGlMarker", const Text_t* t=0) :
    WGlButton(n,t) { _init(); }

  virtual void EmitCbackResetRay() { WGlButton::EmitCbackResetRay(); mLeaveMethodInfo = 0; }

  GledNS::MethodInfo* GetLeaveMethodInfo();
  // The leave method's MIR, or 0 when there is none; the caller owns it.
  ZMIR* MakeLeaveMir();

#include "WGlMarker.h7"
  ClassDef(WGlMarker, 1);
}; // endclass WGlMarker


} // endnamespace gled

#endif
