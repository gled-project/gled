// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_LaserIntentio_H
#define GledCore_LaserIntentio_H

#include <RnrBase/Intentio.h>

namespace gled {

// The right laser in the scene: the trigger and B as mouse buttons 1 and 3,
// through the pupil's event handlers.
class LaserIntentio : public Intentio
{
  bool bPress  = false;   // The trigger's press went to the scene, which took it,
  bool bPushed = false;   // or which did not, and a hold could take it.
  bool bShoot  = false;   // B's press went to the scene.

public:
  void Act(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
