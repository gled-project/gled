// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_MarkerIntentio_H
#define GledCore_MarkerIntentio_H

#include <RnrBase/Intentio.h>

namespace gled {

// Pushes the markers the head entered and left: sends each one's callback
// or leave method, and gives both hands a light pulse, lighter for leaving.
// It records in the Cortex the last marker entered, where holding A returns
// to. It possesses no part of a hand.
class MarkerIntentio : public Intentio
{
public:
  void Act(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
