// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "YrGrab.h"

using namespace gled;

namespace
{
  HVectorD pos_of(const HTransD& t) { return HVectorD(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
}

void YrGrab::Take(const HTransD& pose, const HTransD& ref_from_world,
                  const HTransD& parent, const HTransD& local)
{
  fWorld = parent;
  fWorld *= local;
  fPose = pose;
  Stay(ref_from_world);
}

void YrGrab::Stay(const HTransD& ref_from_world)
{
  fInPose = fPose;
  fInPose.Invert();
  fInPose *= ref_from_world;
  fInPose *= fWorld;
}

HTransD YrGrab::Local(const HTransD& pose, const HTransD& ref_from_world,
                     const HTransD& parent, Double_t* len)
{
  fPose = pose;
  HTransD ref(pose);
  ref *= fInPose;
  if (len) *len = pos_of(ref).Distance(pos_of(pose));

  HTransD world(ref_from_world);
  world.Invert();
  world *= ref;
  fWorld = world;
  HTransD t(parent);
  t.Invert();
  t *= world;
  t.Unscale();
  return t;
}
