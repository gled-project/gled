// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PressPercepto_H
#define GledCore_PressPercepto_H

#include <RnrBase/Percepto.h>
#include <Rtypes.h>

namespace gled {

// One button of a hand: when it goes down and up, and whether its press was
// short, or is long when it has been held for 0.6 s.
class PressPercepto : public Percepto
{
public:
  enum Which_e { W_Lower, W_Upper, W_StickClick, W_Menu };

private:
  Which_e  mWhich;
  bool     bWas    = false;
  Long64_t mDownAt = 0;       // When it went down, ns; 0 once the press is long.
  bool     bResync = false;   // Runs again after suppression: no press, short or long.

  void Resume() override { bResync = true; }

  static Impressio::Kind_e kind(Which_e w)
  {
    return w == W_Lower ? Impressio::K_Lower : w == W_Upper ? Impressio::K_Upper :
           w == W_StickClick ? Impressio::K_StickClick : Impressio::K_Menu;
  }

public:
  PressPercepto(int hand, Which_e which) : Percepto(kind(which), hand), mWhich(which) {}
  void Perceive(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
