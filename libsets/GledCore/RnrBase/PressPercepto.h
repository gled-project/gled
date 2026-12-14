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
  int      mHand;
  Which_e  mWhich;
  bool     bWas    = false;
  Long64_t mDownAt = 0;    // When it went down, ns; 0 once the press is long.

public:
  PressPercepto(int hand, Which_e which) : mHand(hand), mWhich(which) {}
  void Perceive(Impressio& imp) override;
};

} // endnamespace gled

#endif
