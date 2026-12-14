// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZBigSky.h"

#include <TMath.h>

#include <cmath>

using namespace gled;

#include "ZBigSky.c7"

void ZBigSky::_init()
{
  mZenith .rgba(0.20, 0.40, 0.80);
  mHorizon.rgba(0.75, 0.85, 0.95);
  mGround .rgba(0.45, 0.45, 0.42);
  mNadir  .rgba(0.25, 0.25, 0.23);
}

//==============================================================================

void ZBigSky::SetRotByAngles(Float_t a1, Float_t a2, Float_t a3)
{
  mRot.SetRotByAngles(a1, a2, a3);
  Stamp(FID());
}

void ZBigSky::SetRotByDegrees(Float_t a1, Float_t a2, Float_t a3)
{
  const Float_t f = TMath::DegToRad();
  SetRotByAngles(f*a1, f*a2, f*a3);
}

void ZBigSky::UnitRot()
{
  mRot.UnitRot();
  Stamp(FID());
}

//==============================================================================

ZColor ZBigSky::GradientAt(Double_t elevation) const
{
  const Double_t t = TMath::Min(1.0, std::abs(elevation) / TMath::PiOver2());
  const ZColor  &a = elevation >= 0 ? mHorizon : mGround, &b = elevation >= 0 ? mZenith : mNadir;
  ZColor c;
  for (int i = 0; i < 4; ++i) c[i] = (1 - t) * a[i] + t * b[i];
  return c;
}
