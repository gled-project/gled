// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Percepto_H
#define GledCore_Percepto_H

#include <Stones/Impressio.h>

#include <utility>
#include <vector>

namespace gled {

class Cortex;

// Is given the data of a frame and recognises something in them, which it
// writes into the frame's Impressio. Keeps what it needs from frame to frame.
// Datum percepto: the given, to the perceiver.
//
// Its standing in attention is the user's setting, the base, unless an
// intentio's act asks otherwise for as long as the act lasts: a suppression
// asked by an act wins, then a promotion, then the base.
class Percepto
{
  friend class Cortex;
  typedef std::pair<UChar_t, Impressio::Standing_e> Ask_t;

  Impressio::Standing_e mBase = Impressio::S_Normal;
  std::vector<Ask_t>    mAsks;          // By the asking intentio's place in the Cortex.
  bool                  bRan = true;    // It ran in the last frame.

protected:
  Impressio::Kind_e mKind;
  int               mHand;

  // It runs again after it was suppressed: what it saw before is stale.
  virtual void Resume() {}

public:
  Percepto(Impressio::Kind_e kind, int hand) : mKind(kind), mHand(hand) {}
  virtual ~Percepto() {}

  // imp has the frame's data; cx gives the effector's picks and the rig.
  virtual void Perceive(Impressio& imp, Cortex& cx) = 0;
  // After the frame is handed over to the runtime: work that can wait a frame,
  // such as a pick. The next Perceive takes its result.
  virtual void AfterHandOver(Cortex& cx) {}

  Impressio::Kind_e Kind() const { return mKind; }
  int               Hand() const { return mHand; }

  Impressio::Standing_e Standing() const
  {
    bool promoted = false;
    for (auto &a : mAsks)
    {
      if (a.second == Impressio::S_Suppressed) return Impressio::S_Suppressed;
      if (a.second == Impressio::S_Promoted)   promoted = true;
    }
    return promoted ? Impressio::S_Promoted : mBase;
  }
  void SetBase(Impressio::Standing_e s) { mBase = s; }
  void Ask(UChar_t holder, Impressio::Standing_e s)
  {
    for (auto &a : mAsks) if (a.first == holder) { a.second = s; return; }
    mAsks.push_back(Ask_t(holder, s));
  }
  void Withdraw(UChar_t holder)
  {
    for (auto i = mAsks.begin(); i != mAsks.end(); ++i) if (i->first == holder) { mAsks.erase(i); return; }
  }
};

} // endnamespace gled

#endif
