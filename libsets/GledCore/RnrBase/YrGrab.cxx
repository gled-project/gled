// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "YrGrab.h"

using namespace gled;

namespace
{
  HVectorD pos_of(const ZTrans& t) { return HVectorD(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
}

void YrGrab::Take(const ZTrans& pose, const ZTrans& ref_from_world,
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

ZTrans YrGrab::Local(const ZTrans& pose, const ZTrans& ref_from_world,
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
