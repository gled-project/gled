// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_YrGrab_H
#define GledCore_YrGrab_H

#include <Stones/HTrans.h>

namespace gled {

// A node held by a headset's controller, at the hand or on its laser:
// rigidly in the pose's frame, so moving and turning the hand moves and turns
// it. No OpenXR and no GL, so test/regress/yr_grab.C can check it without a
// headset. Poses are in the reference space (metres); see YrRig.
class YrGrab
{
  HTransD   fInPose;  // The node in the pose's frame.
  HTransD   fPose;    // The pose of the last Take or Local,
  HTransD   fWorld;   // and the node in gled's world then.

public:
  // pose: the hand's or the laser's; ref_from_world: YrRig::RefFromWorld();
  // parent: the node's parent in gled's world; local: the node's own transform.
  void Take(const HTransD& pose, const HTransD& ref_from_world,
            const HTransD& parent, const HTransD& local);

  // Takes again at the last pose and the node's last place in gled's world,
  // for the placement of now: a change of the placement (flying, riding)
  // leaves the node where it is, and so does a move of its parent.
  void Stay(const HTransD& ref_from_world);

  // The node's transform in its parent for the pose and placement of now,
  // without scale; len, when given, gets the distance from the pose to the node.
  HTransD Local(const HTransD& pose, const HTransD& ref_from_world,
               const HTransD& parent, Double_t* len=0);

  // The node in gled's world, as of the last Take or Local.
  const HTransD& World() const { return fWorld; }
};

} // endnamespace gled

#endif
