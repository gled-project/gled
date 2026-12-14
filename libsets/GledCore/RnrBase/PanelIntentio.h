// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PanelIntentio_H
#define GledCore_PanelIntentio_H

#include <RnrBase/Intentio.h>

namespace gled {

// The overlay panel above the left hand (PanelPercepto places it), which X
// shows and hides; the right laser works the overlay's widgets on it.
class PanelIntentio : public Intentio
{
  bool  bOn    = true;
  bool  bPress = false;      // The right trigger went down on it.
  bool  bHit   = false;      // The right laser was on it,
  Int_t mX = 0, mY = 0;      // at these window pixels (FLTK's y down).

public:
  void Intend(Impressio& imp, Cortex& cx) override;
  void Act(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
