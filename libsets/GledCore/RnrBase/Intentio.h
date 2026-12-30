// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Intentio_H
#define GledCore_Intentio_H

#include <Stones/Impressio.h>

#include <functional>
#include <memory>
#include <vector>

namespace gled {

class Cortex;
class PupilInfo;
class ZGlass;
class ZNode;
class ZMIR;

// What a pick asked for with Effector::AskPick found, as Pick gives it.
struct PickAnswer
{
  ID_t     fNode    = 0;   // The node, 0 for none;
  ID_t     fRefused = 0;   // the node skipped as ridden, when fNode is 0;
  Double_t fDist    = 0;   // how far along the laser it was hit, in metres;
  TString  fName;          // the node's name.
  bool     bWalked  = false;   // The pick walked the scene, as a render does; else it was cheap.
};
using PickDelivery_t = std::function<void(const PickAnswer&)>;
using PickHandle     = std::shared_ptr<void>;

// Acts on what the perceptos recognised. It possesses the parts of a hand it
// uses while its act lasts, one intentio per part, taken in the Cortex's
// order and kept in its Tabula, and acts through the Cortex's effector.
// Intentio percepto agit.
class Intentio
{
  friend class Cortex;
  UChar_t mPlace = 0;   // 1 + its place in the Cortex's order.

public:
  // What an intentio acts through; the pupil gives it.
  struct Effector
  {
    virtual ~Effector() {}
    virtual PupilInfo* Info() = 0;
    virtual bool       Spirit() = 0;     // A spirit moves the camera.
    virtual ZGlass*    Lens(ID_t id) = 0;
    virtual void       Send(ZMIR& mir) = 0;
    // A node along the laser from pose, or in a 10 cm box about it; refused
    // gets one skipped because the headset rides it, dist how far along the
    // laser the node was hit, in metres.
    virtual ZNode*     Pick(const HTransD& pose, bool box, ZNode** refused, Double_t* dist) = 0;
    // Asks for a pick along the laser and gives its answer to deliver at most
    // once, before AskPick returns or before a later Perceive. Letting go of
    // the returned handle drops the ask. deliver must only store the answer.
    virtual PickHandle AskPick(const HTransD& pose, PickDelivery_t deliver);
    virtual void       Buzz(int hand, float amplitude=0.4f, Long64_t ns=15000000) = 0;
    virtual void       Refuse(int hand) = 0;   // Three short pulses.
    // The ridden frame's view, which the headset follows.
    virtual const HTransD& Look() = 0;
    // The transform from node to the pupil's frame. A node the headset rides
    // keeps the transform read at the start of the frame.
    virtual HTransD*    ToPupilFrame(ZNode* node);
    // Whether the pupil shows an overlay; the box of its drawn pixels, x0,
    // y0, x1, y1 (GL's y up), and the window's height.
    virtual bool       Overlay(Int_t box[4], Int_t& win_h) = 0;
    // A mouse event at window pixels (FLTK's y down), to the overlay only.
    virtual void       OverlayEvent(int ev, int x, int y) = 0;
    // A mouse event along the laser from aim, to the scene's handlers; true
    // when one took it.
    virtual bool       LaserEvent(int ev, int button, const HTransD& aim) = 0;

    // A WGlMarker in the pupil's scenes: its frame in gled's world and its
    // region in that frame, a column about z of this radius, reaching this
    // far below and above it.
    struct Marker { ID_t fID; HTransD fFrame; Double_t fRegion, fBelow, fAbove; };
    virtual void       Markers(std::vector<Marker>& markers) = 0;
  };

  virtual ~Intentio() {}
  // First all intend, in order: the face buttons and the grips, before the
  // scene is placed. Then all act: the placement, the lasers, what follows the hands.
  virtual void Intend(Impressio& imp, Cortex& cx) {}
  virtual void Act(Impressio& imp, Cortex& cx) {}

protected:
  // A part of a hand in the Cortex's Tabula: take it when free, give it back
  // at the act's end; free means free or mine, mine means held by me.
  bool Take(Cortex& cx, int hand, Impressio::Part_e p);
  void GiveBack(Cortex& cx, int hand, Impressio::Part_e p);
  bool Free(Cortex& cx, int hand, Impressio::Part_e p) const;
  bool Mine(Cortex& cx, int hand, Impressio::Part_e p) const;
  // A percepto's standing, asked for the length of an act; then withdrawn.
  void Ask(Cortex& cx, Impressio::Kind_e k, int hand, Impressio::Standing_e s);
  void Withdraw(Cortex& cx, Impressio::Kind_e k, int hand);
};

} // endnamespace gled

#endif
