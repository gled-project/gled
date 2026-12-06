// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_XrGrab_H
#define GledCore_XrGrab_H

#include <Stones/ZTrans.h>

namespace gled {

// A node held by a headset's controller, at the hand or on its laser:
// rigidly in the pose's frame, so moving and turning the hand moves and turns
// it. No OpenXR and no GL, so test/regress/xr_grab.C can check it without a
// headset. Poses are in the reference space (metres); see XrRig.
class XrGrab
{
  ZTrans    fInPose;  // The node in the pose's frame.
  ZTrans    fPose;    // The pose of the last Take or Local.

public:
  // pose: the hand's or the laser's; ref_from_world: XrRig::RefFromWorld();
  // parent: the node's parent in gled's world; local: the node's own transform.
  void Take(const ZTrans& pose, const ZTrans& ref_from_world,
            const ZTrans& parent, const ZTrans& local);

  // Takes again at the last pose for the placement of now, so that a change
  // of the placement (flying, riding) leaves the node where it is in the world.
  void Stay(const ZTrans& ref_from_world, const ZTrans& parent, const ZTrans& local)
  { Take(fPose, ref_from_world, parent, local); }

  // The node's transform in its parent for the pose and placement of now,
  // without scale; len, when given, gets the distance from the pose to the node.
  ZTrans Local(const ZTrans& pose, const ZTrans& ref_from_world,
               const ZTrans& parent, Double_t* len=0);
};

// A knob worked by one motion of the hand, eg its height. The motion is
// smoothed by a One Euro filter. Within a dead zone around a centre it does
// nothing; past the zone's edge it drags the zone along, and the drag changes
// the value by an e-fold per fPerE, more when the hand moves faster. The
// centre also follows the hand with a time constant of 2 s, which absorbs
// slow drift.
class XrDial
{
  Double_t  fX = 0, fDX = 0;    // The filter's value and speed,
  Double_t  fQ = 0;             // and its last input.
  Double_t  fRaw = 0, fU = 0;   // The last input and its unwrapped value, for angles.
  Double_t  fC = 0;             // The dead zone's centre.
  bool      bStarted = false;

public:
  Double_t  fZone;    // Half width of the dead zone.
  Double_t  fPerE;    // Motion for an e-fold of the value, at low speed.
  Double_t  fFast;    // Speed that doubles the gain; it is at most 3.
  Double_t  fMinCut;  // The filter's cutoff at rest, Hz,
  Double_t  fBeta;    // and its rise with speed.
  bool      bAngle;   // The input is an angle, unwrapped across +-pi.

  XrDial(Double_t zone=0, Double_t per_e=1, Double_t fast=1,
         Double_t min_cut=1, Double_t beta=0, bool angle=false) :
    fZone(zone), fPerE(per_e), fFast(fast), fMinCut(min_cut), fBeta(beta), bAngle(angle) {}

  // The motion's value when adjusting starts: the zone centres on it.
  void Start(Double_t q);
  // Start again at the next step.
  void Reset() { bStarted = false; }
  // The value for the motion's value q of now, dt after the last step.
  Double_t Step(Double_t q, Double_t dt, Double_t value);
};

} // endnamespace gled

#endif
