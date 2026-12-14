// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Impressio_H
#define GledCore_Impressio_H

#include <Stones/Datum.h>
#include <Stones/Possessio.h>
#include <Gled/GledTypes.h>
#include <TString.h>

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

  struct Hand
  {
    Possessio fPossessio[P_N];   // The frame's page of the Cortex's Tabula.
    bool     bGrab     = false;  // The squeeze is held,
    bool     bGrabChanged = false;
    Press    fLower, fUpper, fStickClick, fMenu;
    ID_t     fHeld     = 0;      // The node the hand holds, or 0,
    UChar_t  fState    = 0;      // as a ZRlHandleStyle::State_e,
    bool     bLaser    = false;  // on its laser, else at the hand.
    ID_t     fHover    = 0;      // The node a free laser points at.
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
  bool     bPanel  = false;      // The panel is shown, in this frame,
  ZTrans   fPanelFrame;
  Double_t fPanelHW = 0, fPanelHH = 0;   // with these half sizes, m.
};

} // endnamespace gled

#endif
