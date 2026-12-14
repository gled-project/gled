// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_YrDial_H
#define GledCore_YrDial_H

#include <Rtypes.h>

namespace gled {

// A knob worked by one motion of the hand, eg its height. The motion is
// smoothed by a One Euro filter. Within a dead zone around a centre it does
// nothing; past the zone's edge it drags the zone along, and the drag changes
// the value by an e-fold per fPerE, more when the hand moves faster. The
// centre also follows the hand with a time constant of 2 s, which absorbs
// slow drift.
class YrDial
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

  YrDial(Double_t zone=0, Double_t per_e=1, Double_t fast=1,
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
