// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PanelPercepto.h"
#include "Cortex.h"

#include <TMath.h>
#include <cmath>

using namespace gled;

void PanelPercepto::Perceive(Impressio& imp, Cortex& cx)
{
  if ( ! imp.bFocused || ! imp.Located()) return;

  Int_t box[4], win_h;
  imp.bPanelPlaced = cx.Fx().Overlay(box, win_h) && imp.fData[0].Valid(0);
  if ( ! imp.bPanelPlaced) return;

  const Int_t bw = box[2] - box[0], bh = box[3] - box[1];
  const Double_t mpp = TMath::Min(0.0005, 0.4 / TMath::Max(bw, 1));
  imp.fPanelHW = 0.5 * mpp * bw;
  imp.fPanelHH = 0.5 * mpp * bh;
  HVectorD c = imp.fData[0].fPose[0].GetPos();
  c.y += 0.08 + imp.fPanelHH;
  HVectorD z = imp.fData[Datum::S_Head].fPose[0].GetPos();
  z -= c;
  if (z.Mag2() < 1e-6) z.Set(0, 0, 1);
  z.Normalize();
  HVectorD x = HVectorD(0, 1, 0).Cross(z);
  if (x.Mag2() < 1e-6) x.Set(1, 0, 0);
  x.Normalize();
  HVectorD y = z.Cross(x);
  HTransD &pf = imp.fPanelFrame;
  pf.SetBaseVec(1, x);
  pf.SetBaseVec(2, y);
  pf.SetBaseVec(3, z);
  pf.SetBaseVec(4, c);

  // Where the right laser meets it.
  const Datum &dr = imp.fData[1];
  if (imp.fPanelHW <= 0 || ! dr.Valid(1)) return;
  const HTransD &aim = dr.fPose[1];
  const HVectorD  o = aim.GetPos(), d = HVectorD(aim.GetBaseVec(3)) * -1.0;
  const HVectorD  n = pf.GetBaseVec(3);
  const Double_t dn = d.Dot(n);
  if (dn >= -1e-6) return;
  HVectorD oc(c);
  oc -= o;
  const Double_t t = oc.Dot(n) / dn;
  HVectorD q = d * t;
  q += o;
  q -= c;
  const Double_t lx = q.Dot(pf.GetBaseVec(1)), ly = q.Dot(pf.GetBaseVec(2));
  if (t <= 0 || std::abs(lx) > imp.fPanelHW || std::abs(ly) > imp.fPanelHH) return;
  imp.bPanelHit = true;
  imp.fPanelT   = t;
  imp.fPanelX   = box[0] + (Int_t) ((lx + imp.fPanelHW) / (2 * imp.fPanelHW) * (box[2] - box[0]));
  imp.fPanelY   = win_h - (box[1] + (Int_t) ((ly + imp.fPanelHH) / (2 * imp.fPanelHH) * (box[3] - box[1])));
}
