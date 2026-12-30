// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PlacePercepto_H
#define GledCore_PlacePercepto_H

#include <RnrBase/Percepto.h>
#include <RnrBase/Intentio.h>

#include <vector>

namespace gled {

// The markers whose regions the head is in, and those it entered and left.
// The pupil lists the markers every 30 frames; the head is placed among them
// every frame. A region is left 5 % of its radius beyond its edge, so the
// edge does not flicker. Without focus or tracking, before the rig has
// placed the scene, or while suppressed, the head is not placed and what it
// was in is kept; placed again, it has entered and left what differs.
class PlacePercepto : public Percepto
{
  std::vector<Intentio::Effector::Marker> mMarkers;
  std::vector<HTransD> mFromWorld;    // Each marker's frame from gled's world.
  std::vector<ID_t>   mIn;
  Long64_t mListed = -1000;          // The frame the markers were listed at.

  void Resume() override { mListed = -1000; }

public:
  PlacePercepto() : Percepto(Impressio::K_Place, 0) {}
  void Perceive(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
