// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_HoverPercepto_H
#define GledCore_HoverPercepto_H

#include <RnrBase/Percepto.h>
#include <Stones/ZTrans.h>
#include <Gled/GledTypes.h>

namespace gled {

// What a hand's laser points at, picked as for grabbing: on every fourth
// frame, the two hands in turn, and again only when the laser moved in
// gled's world, by 3 mm or 0.3 degrees, or 30 frames passed. It ends the
// laser at the hit and names the node. XrPick at hover sets its base
// standing; a hold and the panel suppress it while they have the laser.
class HoverPercepto : public Percepto
{
  ID_t     mHover = 0;       // What it points at,
  TString  mName;            // its name,
  Double_t mDist  = 0;       // how far along the laser it was hit,
  ZTrans   mAim;             // picked along this aim in gled's world,
  Long64_t mFrame = -1000;   // at this frame.

  void Resume() override { mHover = 0; mFrame = -1000; }

public:
  HoverPercepto(int hand) : Percepto(Impressio::K_Hover, hand) {}
  void Perceive(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
