// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PanelIntentio.h"
#include "Cortex.h"
#include "Fl_Event_Enums.h"

#include <TMath.h>
#include <cmath>

using namespace gled;

namespace
{
  ZPoint pos_of(const ZTrans& t) { return ZPoint(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
  ZPoint axis_of(const ZTrans& t, int i) { return ZPoint(t.CM(0, i), t.CM(1, i), t.CM(2, i)); }
}

void PanelIntentio::Intend(Impressio& imp, Cortex& cx)
{
  if (imp.bFocused && imp.fHand[0].fLower.bDown) bOn = ! bOn;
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

  // Its lower edge 8 cm above the left hand, facing the head, at 0.5 mm per
  // window pixel and at most 40 cm wide.
  Int_t box[4], win_h;
  const bool overlay = fx.Overlay(box, win_h);
  imp.bPanel = bOn && overlay && imp.fData[0].Valid(0);
  if (imp.bPanel)
  {
    const Int_t bw = box[2] - box[0], bh = box[3] - box[1];
    const Double_t mpp = TMath::Min(0.0005, 0.4 / TMath::Max(bw, 1));
    imp.fPanelHW = 0.5 * mpp * bw;
    imp.fPanelHH = 0.5 * mpp * bh;
    ZPoint c = pos_of(imp.fData[0].fPose[0]);
    c.y += 0.08 + imp.fPanelHH;
    ZPoint z = pos_of(imp.fData[Datum::S_Head].fPose[0]);
    z -= c;
    if (z.Mag2() < 1e-6) z.Set(0, 0, 1);
    z.Normalize();
    ZPoint x = ZPoint(0, 1, 0).Cross(z);
    if (x.Mag2() < 1e-6) x.Set(1, 0, 0);
    x.Normalize();
    ZPoint y = z.Cross(x);
    imp.fPanelFrame.SetBaseVec(1, x);
    imp.fPanelFrame.SetBaseVec(2, y);
    imp.fPanelFrame.SetBaseVec(3, z);
    imp.fPanelFrame.SetBaseVec(4, c);
  }

  // Where the right laser, unless a hold has it, meets the panel.
  const int    R  = 1;
  const Datum &dr = imp.fData[R];
  bool  hit = false;
  Int_t px = 0, py = 0;
  if (imp.bPanel && imp.fPanelHW > 0 && dr.Valid(1) && Free(cx, R, Impressio::P_Aim))
  {
    const ZTrans &aim = dr.fPose[1], &pf = imp.fPanelFrame;
    const ZPoint o = pos_of(aim), d = axis_of(aim, 2) * -1.0;
    const ZPoint n = axis_of(pf, 2), c = pos_of(pf);
    const Double_t dn = d.Dot(n);
    if (dn < -1e-6)
    {
      ZPoint oc(c);
      oc -= o;
      const Double_t t = oc.Dot(n) / dn;
      ZPoint q = d * t;
      q += o;
      q -= c;
      const Double_t lx = q.Dot(axis_of(pf, 0)), ly = q.Dot(axis_of(pf, 1));
      if (t > 0 && std::abs(lx) <= imp.fPanelHW && std::abs(ly) <= imp.fPanelHH)
      {
        hit = true;
        imp.fHand[R].fLaserLen = t;
        px = box[0] + (Int_t) ((lx + imp.fPanelHW) / (2 * imp.fPanelHW) * (box[2] - box[0]));
        py = win_h - (box[1] + (Int_t) ((ly + imp.fPanelHH) / (2 * imp.fPanelHH) * (box[3] - box[1])));
      }
    }
  }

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
  if (hit && ! bHit) Take(cx, R, Impressio::P_Aim);
  if ( ! hit && bHit) GiveBack(cx, R, Impressio::P_Aim);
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
