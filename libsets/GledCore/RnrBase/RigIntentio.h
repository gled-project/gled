// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RigIntentio_H
#define GledCore_RigIntentio_H

#include <RnrBase/Intentio.h>

namespace gled {

// The scene's placement about the headset (YrRig): A recenters, the grips
// that hold nothing carry the scene, the sticks fly, or go to the pupil's
// spirit, and the headset follows the ridden frame. A held A recenters at
// the last marker entered.
class RigIntentio : public Intentio
{
  bool bCarry[2] = { false, false };   // The grip possesses the squeeze and carries the scene.

public:
  void Intend(Impressio& imp, Cortex& cx) override;
  void Act(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
