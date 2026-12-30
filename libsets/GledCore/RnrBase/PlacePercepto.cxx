// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PlacePercepto.h"
#include "Cortex.h"

#include <algorithm>
#include <cmath>

using namespace gled;

void PlacePercepto::Perceive(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused || ! imp.Located() || ! cx.fRig.Placed()) return;

  if (imp.fFrame - mListed >= 30)
  {
    mMarkers.clear();
    cx.Fx().Markers(mMarkers);
    mFromWorld.resize(mMarkers.size());
    for (size_t i = 0; i < mMarkers.size(); ++i)
    {
      mFromWorld[i] = mMarkers[i].fFrame;
      mFromWorld[i].Invert();
    }
    mListed = imp.fFrame;
  }

  HTransD world_from_ref = cx.fRig.RefFromWorld();
  world_from_ref.Invert();
  const HVectorD head = world_from_ref.Multiply(imp.fData[Datum::S_Head].fPose[0].GetPos());

  auto has = [](const std::vector<ID_t>& v, ID_t id) { return std::find(v.begin(), v.end(), id) != v.end(); };
  std::vector<ID_t> in;
  for (size_t i = 0; i < mMarkers.size(); ++i)
  {
    const Intentio::Effector::Marker &m = mMarkers[i];
    const HVectorD p = mFromWorld[i].Multiply(head);
    const Double_t e = has(mIn, m.fID) ? 0.05 * m.fRegion : 0;
    if (std::sqrt(p.x*p.x + p.y*p.y) < m.fRegion + e && p.z > -m.fBelow - e && p.z < m.fAbove + e)
      in.push_back(m.fID);
  }
  for (ID_t id : in)  if ( ! has(mIn, id)) imp.fMarkersEntered.push_back(id);
  for (ID_t id : mIn) if ( ! has(in, id))  imp.fMarkersLeft.push_back(id);
  mIn.swap(in);
  imp.fMarkersIn = mIn;
}
