// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Tabula_H
#define GledCore_Tabula_H

#include <Stones/Impressio.h>

namespace gled {

// Which intentio possesses which part of each hand. An intentio takes a free
// part when its act starts and gives it back when the act ends; a part given
// back is free from the end of that frame, so the whole frame sees it held.
class Tabula
{
  Possessio mPart[2][Impressio::P_N];
  Long64_t  mFrame = 0;

public:
  const Possessio& At(int hand, Impressio::Part_e p) const { return mPart[hand][p]; }

  // Free, or the holder's already.
  bool Free(int hand, Impressio::Part_e p, UChar_t holder) const
  {
    const Possessio &x = mPart[hand][p];
    return ! x.fHolder || x.fHolder == holder;
  }
  bool Take(int hand, Impressio::Part_e p, UChar_t holder)
  {
    if ( ! Free(hand, p, holder)) return false;
    Possessio &x = mPart[hand][p];
    if (x.fHolder != holder) { x.fHolder = holder; x.fSince = mFrame; }
    x.bGiven = false;
    return true;
  }
  void GiveBack(int hand, Impressio::Part_e p, UChar_t holder)
  {
    Possessio &x = mPart[hand][p];
    if (x.fHolder == holder) x.bGiven = true;
  }

  void NewFrame(Long64_t frame) { mFrame = frame; }
  // The frame's page into imp; then what was given back is free.
  void EndFrame(Impressio& imp)
  {
    for (int h = 0; h < 2; ++h)
      for (int p = 0; p < Impressio::P_N; ++p)
      {
        imp.fHand[h].fPossessio[p] = mPart[h][p];
        if (mPart[h][p].bGiven) mPart[h][p] = Possessio();
      }
  }
  // Everything free at once, as when the controllers lose focus.
  void Clear() { for (auto &h : mPart) for (auto &x : h) x = Possessio(); }
};

} // endnamespace gled

#endif
