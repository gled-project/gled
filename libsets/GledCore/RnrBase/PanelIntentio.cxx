// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PanelIntentio.h"
#include "Cortex.h"
#include "Fl_Event_Enums.h"

using namespace gled;

void PanelIntentio::Intend(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused) return;
  if (imp.fHand[0].fLower.bDown) bOn = ! bOn;
  // Hidden, the panel is not perceived.
  if (bOn) Withdraw(cx, Impressio::K_Panel, 0);
  else     Ask(cx, Impressio::K_Panel, 0, Impressio::S_Suppressed);
}

void PanelIntentio::Act(Impressio& imp, Cortex& cx)
{
  Intentio::Effector &fx = cx.Fx();
  if ( ! imp.bFocused)
  {
    // The acts end; the overlay is told.
    if (bPress) fx.OverlayEvent(FL_RELEASE, mX, mY);
    if (bHit)   fx.OverlayEvent(FL_LEAVE, mX, mY);
    bPress = bHit = false;
    return;
  }
  if ( ! imp.Located()) return;

  // Shown when on and placed (PanelPercepto); the right laser works it
  // where it meets it, unless a hold has the laser.
  const int R = 1;
  imp.bPanel = bOn && imp.bPanelPlaced;
  const bool  hit = imp.bPanel && imp.bPanelHit && Free(cx, R, Impressio::P_Aim);
  const Int_t px  = imp.fPanelX, py = imp.fPanelY;
  if (hit) imp.fHand[R].fLaserLen = imp.fPanelT;

  const bool moved = hit && (! bHit || px != mX || py != mY);
  if (bPress)
  {
    if (moved) fx.OverlayEvent(FL_DRAG, px, py);
  }
  else if (moved)
  {
    fx.OverlayEvent(FL_MOVE, px, py);
  }
  else if ( ! hit && bHit)
  {
    fx.OverlayEvent(FL_LEAVE, mX, mY);
  }
  if (hit) { mX = px; mY = py; }
  // While the laser is on the panel it is the panel's, and does not hover.
  if (hit && ! bHit) { Take(cx, R, Impressio::P_Aim); Ask(cx, Impressio::K_Hover, R, Impressio::S_Suppressed); }
  if ( ! hit && bHit) { GiveBack(cx, R, Impressio::P_Aim); Withdraw(cx, Impressio::K_Hover, R); }
  bHit = hit;

  // The right trigger, pressed on the panel, through its release.
  const Impressio::Hand &I = imp.fHand[R];
  if (bPress)
  {
    if (I.bTriggerChanged && ! I.bTrigger)
    {
      fx.OverlayEvent(FL_RELEASE, mX, mY);
      GiveBack(cx, R, Impressio::P_Trigger);
      bPress = false;
    }
  }
  else if (hit && I.bTrigger && I.bTriggerChanged && Take(cx, R, Impressio::P_Trigger))
  {
    fx.OverlayEvent(FL_PUSH, px, py);
    bPress = true;
  }
}
