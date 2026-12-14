// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_SqueezePercepto_H
#define GledCore_SqueezePercepto_H

#include <RnrBase/Percepto.h>

namespace gled {

// A hand's trigger or squeeze, held once past 0.6 and until it drops below 0.4.
class SqueezePercepto : public Percepto
{
public:
  enum Which_e { W_Trigger, W_Squeeze };

private:
  Which_e mWhich;
  bool    bWas    = false;
  bool    bResync = false;   // Runs again after suppression: report no change.

  void Resume() override { bResync = true; }

public:
  SqueezePercepto(int hand, Which_e which) :
    Percepto(which == W_Trigger ? Impressio::K_Trigger : Impressio::K_Squeeze, hand), mWhich(which) {}
  void Perceive(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
