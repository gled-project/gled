// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_HoverIntentio_H
#define GledCore_HoverIntentio_H

#include <RnrBase/Intentio.h>

namespace gled {

// With XrPick at hover, what each free laser points at, picked as for
// grabbing, one laser every other frame; again only when the laser moved in
// gled's world, by 3 mm or 0.3 degrees, or 30 frames passed.
class HoverIntentio : public Intentio
{
  ID_t     mHover[2] = { 0, 0 };            // What a free laser points at,
  ZTrans   mAim[2];                         // picked along this aim in gled's world,
  Long64_t mFrame[2] = { -1000, -1000 };    // at this frame.

public:
  void Act(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
