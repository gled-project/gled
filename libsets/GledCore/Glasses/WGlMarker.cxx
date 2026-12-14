// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WGlMarker.h"
#include <Stones/ZMIR.h>

using namespace gled;

#include "WGlMarker.c7"

//==============================================================================
// WGlMarker
//==============================================================================

void WGlMarker::_init()
{
  mRadius      = 0.25;
  mRegion      = 1.5;
  mRegionBelow = 2;
  mRegionAbove = 2;
  mPulse       = 1.6;
  mRegionAlpha = 0.12;
  mLOD         = 16;
  mColor.rgba(1, 0.75, 0.2);
  mLeaveMethodInfo = 0;
}

GledNS::MethodInfo* WGlMarker::GetLeaveMethodInfo()
{
  if (mLeaveMethodInfo == 0 && ! mLeaveMethodName.IsNull())
    mLeaveMethodInfo = GledNS::DeduceMethodInfo(*mCbackAlpha, mLeaveMethodName.Data());
  return mLeaveMethodInfo;
}

ZMIR* WGlMarker::MakeLeaveMir()
{
  return make_mir(GetLeaveMethodInfo());
}
