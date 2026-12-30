// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_HoverPercepto_H
#define GledCore_HoverPercepto_H

#include <RnrBase/Percepto.h>
#include <RnrBase/Intentio.h>
#include <Stones/HTrans.h>
#include <Gled/GledTypes.h>

namespace gled {

// What a hand's laser points at, picked as for grabbing, asked for again when
// the laser moved in gled's world, by 3 mm or 0.3 degrees, or after it kept
// still for a while. While the answers are cheap a laser may ask in every
// frame, and a still one after 8 frames; while they walk the scene, only on
// every fourth frame, the two hands in turn, and a still one after 32 (the
// first of its frames 30 after the last ask). An unanswered ask gets 3 frames
// before another replaces it. The pick is asked for after the frame is handed
// over, so that it does not delay the frame, and the first Perceive after its
// answer shows it. It ends the laser at the hit, names the node, and tells a
// take whether that answer stands for the laser's aim. XrPick at hover sets
// its base standing; a hold and the panel suppress it while they have the
// laser.
class HoverPercepto : public Percepto
{
  ID_t     mHover = 0;       // What it points at,
  ID_t     mRefused = 0;     // or skipped as ridden,
  TString  mName;            // its name,
  Double_t mDist  = 0;       // how far along the laser it was hit,
  HTransD  mAim;             // asked for along this aim in gled's world,
  Long64_t mFrame = -1000;   // at this frame.
  bool     bWalked = true;   // The last answer walked the scene.

  bool       bAsk = false;   // A pick is to be asked for along mAskAim, in the reference space.
  HTransD    mAskAim;
  PickHandle mAsked;         // The last ask; resetting it drops the ask.
  bool       bPending = false;   // The last ask is not answered yet.
  bool       bGot = false;   // Its answer, for the next Perceive.
  PickAnswer mGot;

  void Resume() override
  { mHover = mRefused = 0; mFrame = -1000; bAsk = bPending = bGot = false; mAsked.reset(); }

public:
  HoverPercepto(int hand) : Percepto(Impressio::K_Hover, hand) {}
  void AfterHandOver(Cortex& cx) override;
  void Perceive(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
