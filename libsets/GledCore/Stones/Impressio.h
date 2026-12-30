// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Impressio_H
#define GledCore_Impressio_H

#include <Stones/Datum.h>
#include <Stones/Possessio.h>
#include <Gled/GledTypes.h>
#include <TString.h>

#include <vector>

namespace gled {

// One frame as perceived: its data and what the actions made of them. Nodes
// are named by ID, never by pointer, as one can go away between frames.
struct Impressio
{
  // A button's press, as recognised: it went down or up in this frame, it
  // was released before 0.6 s, or it has just been held for 0.6 s.
  struct Press
  {
    bool bDown = false, bShort = false, bUp = false, bLong = false;
  };

  // The parts of a hand that intentios possess, one intentio each.
  enum Part_e { P_Squeeze, P_Trigger, P_Upper, P_Aim, P_N };

  // The kinds of perceptos, each per hand; the panel's and the place's are
  // the left hand's.
  enum Kind_e { K_Trigger, K_Squeeze, K_Lower, K_Upper, K_StickClick, K_Menu, K_Hover, K_Panel,
                K_Place, K_N };
  // A percepto's standing in attention: a suppressed one does not run, the
  // promoted ones run first. None: the hand has no percepto of that kind.
  enum Standing_e { S_None, S_Suppressed, S_Normal, S_Promoted };

  struct Hand
  {
    Possessio fPossessio[P_N];   // The frame's page of the Cortex's Tabula.
    UChar_t  fStanding[K_N] = {};    // Each kind's Standing_e in this frame.
    bool     bGrab     = false;  // The squeeze is held,
    bool     bGrabChanged = false;
    Press    fLower, fUpper, fStickClick, fMenu;
    ID_t     fHeld     = 0;      // The node the hand holds, or 0,
    UChar_t  fState    = 0;      // as a ZRlHandleStyle::State_e,
    bool     bLaser    = false;  // on its laser, else at the hand.
    HVectorD fHeldAt;            // Where it is held, the hand or the laser's end, in the reference space,
    Char_t   fReadoutSide[2] = { 1, 1 };  // and its readout's side of that: right 1, left -1; up 1, down -1.
    HTransD  fHeldLocal;         // The held node's transform in its parent, as the hold last set it.
    bool     bHeldSent = false;  // The hold sent fHeldLocal in this frame.
    ID_t     fHover    = 0;      // The node a free laser points at,
    TString  fHoverName;         // and its name;
    ID_t     fHoverRefused = 0;  // else the node it skipped because the headset rides it.
    bool     bHoverCurrent = false;  // The hover stands for this frame's aim, so a take may use it.
    bool     bTrigger  = false;  // The trigger is held,
    bool     bTriggerChanged = false;
    Double_t fLaserLen = 30;     // The laser's length, m.
    Double_t fValue[6] = {};     // The held node's x, y, z in its parent and three knobs,
    TString  fName[3];           // the knobs' names, empty for none.
    bool     bBack     = false;  // A long B or Y goes back to these values.
    Double_t fBack[6]  = {};
  };

  bool     bFocused = false;      // The session has the controllers.
  Long64_t fFrame = 0;
  Double_t fTime  = 0;           // Seconds since the session began.
  Datum    fData[3];             // Indexed by Datum::Sensor_e.
  Hand     fHand[2];

  // The head is located, and the eyes and the ridden frame with it.
  bool Located() const { return fData[Datum::S_Head].Valid(0); }
  // The overlay panel: where it is, 8 cm above the left hand, and whether
  // it is shown; where the right laser meets it.
  bool     bPanelPlaced = false;  // There is an overlay and the left hand is located,
  HTransD  fPanelFrame;           // so the panel is here,
  Double_t fPanelHW = 0, fPanelHH = 0;   // with these half sizes, m.
  bool     bPanel    = false;     // It is shown.
  bool     bPanelHit = false;     // The right laser meets it,
  Int_t    fPanelX = 0, fPanelY = 0;     // at these window pixels (FLTK's y down),
  Double_t fPanelT = 0;           // at this distance, m.

  // The markers whose regions the head is in, and those it entered and left
  // in this frame.
  std::vector<ID_t> fMarkersIn, fMarkersEntered, fMarkersLeft;
};

} // endnamespace gled

#endif
