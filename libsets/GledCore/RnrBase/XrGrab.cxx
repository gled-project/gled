// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "XrGrab.h"

#include <TMath.h>

#include <cmath>

using namespace gled;

namespace
{
  ZPoint pos_of(const ZTrans& t) { return ZPoint(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }

  Double_t alpha(Double_t cutoff, Double_t dt)
  {
    const Double_t r = TMath::TwoPi() * cutoff * dt;
    return r / (r + 1);
  }
}

void XrGrab::Take(const ZTrans& pose, const ZTrans& ref_from_world,
                  const ZTrans& parent, const ZTrans& local)
{
  ZTrans ref(ref_from_world);
  ref *= parent;
  ref *= local;
  fPose   = pose;
  fInPose = pose;
  fInPose.Invert();
  fInPose *= ref;
}

ZTrans XrGrab::Local(const ZTrans& pose, const ZTrans& ref_from_world,
                     const ZTrans& parent, Double_t* len)
{
  fPose = pose;
  ZTrans ref(pose);
  ref *= fInPose;
  if (len) *len = pos_of(ref).Distance(pos_of(pose));

  ZTrans t(ref_from_world);
  t *= parent;
  t.Invert();
  t *= ref;
  t.Unscale();
  return t;
}

//==============================================================================

void XrDial::Start(Double_t q)
{
  fX = fC = fQ = fRaw = fU = q;
  fDX = 0;
  bStarted = true;
}

Double_t XrDial::Step(Double_t q, Double_t dt, Double_t value)
{
  if ( ! bStarted) { Start(q); return value; }
  if (dt <= 0) return value;
  if (bAngle)
  {
    // Continue from the last input across the jump at +-pi.
    fU  += std::remainder(q - fRaw, TMath::TwoPi());
    fRaw = q;
    q    = fU;
  }

  // One Euro: the speed of the input with a fixed 1 Hz cutoff, the value
  // with a cutoff rising with the speed.
  const Double_t dx = (q - fQ) / dt;
  fQ   = q;
  fDX += alpha(1, dt) * (dx - fDX);
  fX  += alpha(fMinCut + fBeta * std::abs(fDX), dt) * (q - fX);

  Double_t drag = 0;
  const Double_t e = fX - fC;
  if (std::abs(e) > fZone)
  {
    drag = e - (e > 0 ? fZone : -fZone);
    fC  += drag;
  }
  fC += (fX - fC) * (1 - std::exp(-dt / 2));

  const Double_t gain = 1 + TMath::Min(std::abs(fDX) / fFast, 2.0);
  return value + drag / fPerE * gain * (std::abs(value) + 0.1);
}
