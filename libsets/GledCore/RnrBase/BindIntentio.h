// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_BindIntentio_H
#define GledCore_BindIntentio_H

#include <RnrBase/Intentio.h>

namespace gled {

// Y, when it does not work a hold, and the stick clicks send the callbacks of
// the buttons bound in PupilInfo.
class BindIntentio : public Intentio
{
  bool bY = false;   // Y went to its binding, until it is up.

  void press(Cortex& cx, int i);

public:
  void Intend(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
