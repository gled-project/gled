// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_YrRig_H
#define GledCore_YrRig_H

#include <Stones/HTrans.h>

namespace gled {

// The placement of a gled scene in a headset's reference space (metres, +y up),
// and the interactions that change it: recentering, realigning, grabbing with
// one or two hands, and flying. Otherwise the head keeps its place in the
// ridden frame. No OpenXR and no GL, so test/regress/yr_rig.C can check it
// without a headset.
class YrRig
{
  HTransD   fW, fWStart;   // Ridden frame's GL eye coordinates, gled units, to metres.
  HTransD   fLook;
  HTransD   fAt;           // Where a recentering puts the head, in gled's world, with bAt.
  bool      bRecenter, bAt, bRealign, bLevel, bKeepUp;
  HVectorD  fUp;           // The world's up kept in level mode, in world coordinates.

  Int_t     fGrabMask;     // Hands holding: 1 left, 2 right; -1 to re-anchor.
  HTransD   fW0;           // fW when the hands took hold,
  HVectorD  fMid0;         // and their position or midpoint, distance and heading.
  Double_t  fDist0, fYaw0;

  Double_t  fSpeed;        // Flying along the gaze, in metres per second.
  bool      bPlaced;       // A Follow has placed the scene.

public:
  // At full push of a stick: the acceleration along the gaze, m/s^2, the
  // turn, rad/s, the slide sideways and the climb, m/s.
  Double_t  fFlyAccel, fTurnRate, fSlideRate, fClimbRate;

  YrRig(Double_t metres_per_unit=0.2);

  // Once per frame, before rendering. look: GL eye coordinates of the ridden
  // frame from gled's world; head: the head's pose in the reference space.
  void Follow(const HTransD& look, const HTransD& head);

  // At the next Follow: the ridden frame at the head, facing the gaze.
  void Recenter();
  // At the next Follow: the head at the frame's place, at the ridden frame's
  // height, facing along the frame's x, at the starting scale.
  void RecenterAt(const HTransD& frame);
  // At the next Follow: turn the scene about the head so the ridden frame
  // faces the gaze; keeps the place and the scale.
  void Realign();
  // Undo the ridden frame's tilts, keeping its up of now, or let them reach the head.
  void SetLevel(bool level);

  // Hands that hold, in the reference space, 0 for one that does not.
  // Returns whether any holds.
  bool Grab(const HTransD* hands[2]);

  // For scenes without a spirit to move the camera. Sticks: left x, y, right
  // x, y. Left y speeds up along the gaze, left x slides, both level; right x
  // turns, right y goes down when pushed. The right stick near sideways only
  // turns and near up or down only climbs.
  void Fly(const HTransD& head, const Float_t stick[4], Double_t dt);

  // Reference-space coordinates of a point in gled's world; valid once
  // placed, after the first Follow.
  HTransD  RefFromWorld() const;
  bool     Placed() const { return bPlaced; }
  Double_t Scale() const;

  static HTransD  Translation(Double_t x, Double_t y, Double_t z);
  static HTransD  Scaling(Double_t s);
  static HTransD  Yaw(Double_t a);
  // The turn of a rotation about the vertical, stable however a hand is held.
  static Double_t YawOf(const HTransD& t);
};

} // endnamespace gled

#endif
