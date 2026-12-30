// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_HoldIntentio_H
#define GledCore_HoldIntentio_H

#include <RnrBase/Intentio.h>
#include <RnrBase/YrGrab.h>
#include <RnrBase/YrDial.h>
#include <Gled/GledNS.h>

#include <vector>

namespace gled {

// A node held by one hand, taken by its grip next to it or by its trigger on
// its laser. It moves with the hand while one of the two is down, and stays
// put while both are, when the hand's motion works its knobs. B or Y,
// pressed while it holds, toggles carrying it and puts it back.
class HoldIntentio : public Intentio
{
  // A member of the held node that the hand's motion works; see PupilInfo::XrKnobs.
  struct Knob
  {
    GledNS::DataMemberInfo *fInfo = 0;          // 0 for none.
    Int_t                   fType = 0;          // As GledNS::numeric_type gives it.
    Double_t                fMin = 0, fMax = 0; // The member's range, else its type's limits.
    bool                    bIntegral = false;
    Double_t                fValue = 0;         // The value the dial works; within the range once the dial moves it.

    Double_t Shown(Double_t v) const;           // v as the member takes it: rounded for an integral member.
  };

  struct Hold
  {
    ID_t   fId    = 0;
    YrGrab fGrab;
    bool   bLaser = false;               // Held on the laser, else at the hand.
    bool   bGrip  = false, bTrig = false; // The buttons that hold it: pressed at or after the take.
    bool   bAdjust = false;
    bool   bCarry  = false;              // Flying and riding carry it; else it stays in the world.
    bool   bTake   = false;              // Take it from the lens at the next move,
    bool   bRetake = false;              // or again from fLocal.
    HTransD fLocal;                       // Its transform as last sent.
    bool   bSent   = false;              // The transform was sent in this frame.
    Double_t fLen  = 0;                  // From the hand, for the laser.
    HVectorD fAt;                        // The hand, or the laser's end,
    Char_t   fSide[2] = { 1, 1 };        // and the readout's side of it.
    Knob   fKnobs[3];
    YrDial fDials[3];                    // The aim's height, pitch and roll; set up at the take.

    // States a long B or Y goes back to: at the take, and at each switch
    // between moving and adjusting.
    struct State { HTransD fLocal; Double_t fValue[3]; };
    std::vector<State> fUndo;

    UChar_t HandleState() const;
    bool    Same(const State& s) const;
  };

  int           mHand;
  HoldIntentio *mOther = 0;
  Hold          mHold;
  bool          bHandDown = false;   // The grip, as last seen.
  bool          bUpper    = false;   // B or Y went down while the hand held, until it is up.
  Long64_t      mActed    = -1;      // The frame this hold last acted in,
  Long64_t      mMoved    = -1;      // and the one its move last sent its node a transform in.
  bool          bWaiting  = false;   // Its move waits for the other hand's, which holds an ancestor,
  HTransD       mWaitPose;           // with this pose.

  bool take_on_laser(const Impressio& imp, Cortex& cx);
  bool start(Cortex& cx, ZNode* node, bool laser, bool other_down);
  void refuse(Cortex& cx, bool laser, ZNode* node, const char* why);
  bool take(Cortex& cx, const HTransD& pose);
  ZNode* other_ancestor(ZNode* node) const;
  void move(Cortex& cx, const HTransD& pose, Long64_t frame);
  void adjust(Cortex& cx, const HTransD& aim, bool aim_valid);
  void upper(Cortex& cx, const Impressio::Press& p);
  void push_state();
  void find_knobs(Cortex& cx, ZGlass* lens);
  void send_knob(Cortex& cx, ZGlass* lens, const Knob& k);
  void possess(Cortex& cx);
  void let_go(Cortex& cx);
  void place_readout(const Impressio& imp);
  void report(Impressio& imp);

public:
  HoldIntentio(int hand) : mHand(hand) {}
  static void Pair(HoldIntentio& a, HoldIntentio& b) { a.mOther = &b; b.mOther = &a; }

  void Intend(Impressio& imp, Cortex& cx) override;
  void Act(Impressio& imp, Cortex& cx) override;
};

} // endnamespace gled

#endif
