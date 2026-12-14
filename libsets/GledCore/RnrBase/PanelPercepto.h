// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PanelPercepto_H
#define GledCore_PanelPercepto_H

#include <RnrBase/Percepto.h>

namespace gled {

// Where the overlay panel is, its lower edge 8 cm above the left hand,
// facing the head, at 0.5 mm per window pixel and at most 40 cm wide; and
// where the right laser meets it. Whether it is shown, and what the laser
// does on it, is the Panel intentio's, which suppresses it while X hides it.
class PanelPercepto : public Percepto
{
public:
  PanelPercepto() : Percepto(Impressio::K_Panel, 0) {}
  void Perceive(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
