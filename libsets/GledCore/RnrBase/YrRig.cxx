// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "YrRig.h"

#include <TMath.h>

#include <algorithm>
#include <cmath>

using namespace gled;

namespace
{
  HVectorD pos_of(const HTransD& t) { return HVectorD(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }

  // A stick's axis past its dead zone, from 0 at the zone's edge to 1 at full push.
  Double_t past_dead(Double_t v, Double_t dead)
  {
    const Double_t a = std::abs(v);
    return a <= dead ? 0 : std::copysign(std::min(1.0, (a - dead) / (1 - dead)), v);
  }

  // The rotation taking the unit vector u to +y, about the axis u x y.
  HTransD to_up(const HVectorD& u)
  {
    HTransD t;
    const Double_t a[3] = { -u.z, 0, u.x }, s2 = a[0]*a[0] + a[2]*a[2], c = u.y;
    if (s2 < 1e-18) return t;
    const Double_t f = (1 - c) / s2;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        t.CM(i, j) = (i == j ? c : 0) + f * a[i] * a[j];
    t.CM(0, 1) -= a[2]; t.CM(0, 2) += a[1];
    t.CM(1, 0) += a[2]; t.CM(1, 2) -= a[0];
    t.CM(2, 0) -= a[1]; t.CM(2, 1) += a[0];
    return t;
  }
}

HTransD YrRig::Translation(Double_t x, Double_t y, Double_t z)
{ HTransD t; t.CM(0, 3) = x; t.CM(1, 3) = y; t.CM(2, 3) = z; return t; }

HTransD YrRig::Scaling(Double_t s)
{ HTransD t; for (int i = 0; i < 3; ++i) t.CM(i, i) = s; return t; }

HTransD YrRig::Yaw(Double_t a)
{
  HTransD t;
  t.CM(0, 0) =  std::cos(a); t.CM(0, 2) = std::sin(a);
  t.CM(2, 0) = -std::sin(a); t.CM(2, 2) = std::cos(a);
  return t;
}

Double_t YrRig::YawOf(const HTransD& t)
{ return std::atan2(t.CM(0, 2) - t.CM(2, 0), t.CM(0, 0) + t.CM(2, 2)); }

//==============================================================================

YrRig::YrRig(Double_t metres_per_unit) :
  bRecenter(true), bAt(false), bRealign(false), bLevel(false), bKeepUp(false),
  fGrabMask(0), fDist0(1), fYaw0(0),
  fSpeed(0), bPlaced(false), fFlyAccel(3), fTurnRate(1.6), fSlideRate(2), fClimbRate(1)
{
  fW = fWStart = Scaling(metres_per_unit);
}

HTransD YrRig::RefFromWorld() const
{
  HTransD w(fW);
  return w * fLook;
}

Double_t YrRig::Scale() const
{
  return std::sqrt(fW.CM(0, 0)*fW.CM(0, 0) + fW.CM(1, 0)*fW.CM(1, 0) + fW.CM(2, 0)*fW.CM(2, 0));
}

void YrRig::Recenter()
{
  bRecenter = true;
  bAt       = false;
  fSpeed    = 0;
}

void YrRig::RecenterAt(const HTransD& frame)
{
  fAt       = frame;
  bRecenter = bAt = true;
  fSpeed    = 0;
}

void YrRig::Realign()
{
  bRealign = true;
  fSpeed   = 0;
}

void YrRig::SetLevel(bool level)
{
  if (level && ! bLevel) bKeepUp = true;
  bLevel = level;
}

void YrRig::Follow(const HTransD& look, const HTransD& head)
{
  const HVectorD h = pos_of(head);
  fLook   = look;
  bPlaced = true;
  if (bRecenter || bKeepUp)
  {
    // The ridden frame's up, GL's +y, in world coordinates.
    HTransD inv(fLook);
    inv.Invert();
    fUp.Set(0, 1, 0);
    inv.RotateIP(fUp);
    fUp.Normalize();
    bKeepUp = false;
  }
  if (bRecenter)
  {
    fW        = Translation(h.x, h.y, h.z) * Yaw(YawOf(head)) * fWStart;
    if (bAt)
    {
      // fAt's place and x in the ridden frame's eye coordinates, where -z is forward.
      HVectorD p = pos_of(fAt), x(fAt.CM(0, 0), fAt.CM(1, 0), fAt.CM(2, 0));
      fLook.MultiplyIP(p);
      fLook.RotateIP(x);
      fW  = fW * Yaw(-std::atan2(-x.x, -x.z)) * Translation(-p.x, 0, -p.z);
      bAt = false;
    }
    fGrabMask = -1;
    bRecenter = bRealign = false;
  }
  else if (bLevel)
  {
    // Undo the tilt about the ridden frame's place: the up of recentering stays up.
    HVectorD u(fUp), c = pos_of(fW);
    (fW * fLook).RotateIP(u);
    u.Normalize();
    fW = Translation(c.x, c.y, c.z) * to_up(u) * Translation(-c.x, -c.y, -c.z) * fW;
  }
  if (bRealign)
  {
    const Double_t a = YawOf(head) - YawOf(fW);
    fW        = Translation(h.x, 0, h.z) * Yaw(a) * Translation(-h.x, 0, -h.z) * fW;
    fGrabMask = -1;
    bRealign  = false;
  }
}

bool YrRig::Grab(const HTransD* hands[2])
{
  const Int_t mask = (hands[0] ? 1 : 0) | (hands[1] ? 2 : 0);
  if (mask) fSpeed = 0;

  HVectorD pl, pr, mid;
  Double_t dist = 0, ang = 0;
  if (mask == 3)
  {
    pl   = pos_of(*hands[0]);
    pr   = pos_of(*hands[1]);
    mid.Set((pl.x + pr.x) / 2, (pl.y + pr.y) / 2, (pl.z + pr.z) / 2);
    dist = pl.Distance(pr);
    ang  = std::atan2(pl.x - pr.x, pl.z - pr.z);
  }

  if (mask != fGrabMask)
  {
    // A hand took hold or let go: anchor at the current placement.
    fW0       = fW;
    fGrabMask = mask;
    if (mask == 1 || mask == 2)
    {
      const HTransD &h = *hands[mask - 1];
      fMid0 = pos_of(h);
      fYaw0 = YawOf(h);
    }
    else if (mask == 3)
    {
      fMid0  = mid;
      fDist0 = TMath::Max(dist, 1e-3);
      fYaw0  = ang;
    }
  }
  else if (mask == 1 || mask == 2)
  {
    // The scene follows the hand's position and heading, and stays level.
    const HTransD &h = *hands[mask - 1];
    fW = Translation(h.CM(0, 3), h.CM(1, 3), h.CM(2, 3)) * Yaw(YawOf(h) - fYaw0) *
         Translation(-fMid0.x, -fMid0.y, -fMid0.z) * fW0;
  }
  else if (mask == 3)
  {
    // Scale by the hands' distance, turn about the vertical, move with their midpoint.
    fW = Translation(mid.x, mid.y, mid.z) * Yaw(ang - fYaw0) * Scaling(dist / fDist0) *
         Translation(-fMid0.x, -fMid0.y, -fMid0.z) * fW0;
  }
  return mask != 0;
}

void YrRig::Fly(const HTransD& head, const Float_t stick[4], Double_t dt)
{
  // Left: y speeds up along the gaze, x slides sideways. Right: x turns
  // about the head, y climbs as the push squared, for fine steps; within 27
  // degrees of sideways it only turns, within 27 of up or down it only climbs.
  Double_t rx = stick[2], ry = stick[3];
  if      (std::abs(ry) < 0.5 * std::abs(rx)) ry = 0;
  else if (std::abs(rx) < 0.5 * std::abs(ry)) rx = 0;
  if (std::abs(stick[1]) > 0.15)
    fSpeed = TMath::Range(-50.0, 50.0, fSpeed + stick[1] * fFlyAccel * dt);
  else
    fSpeed *= std::exp(-dt / 0.4);
  const Double_t slide = fSlideRate * past_dead(stick[0], 0.15);
  const Double_t turn  = fTurnRate  * past_dead(rx, 0.15);
  const Double_t climb = past_dead(ry, 0.2);

  // The world moves against the head, along the gaze and sideways, both kept
  // level; up and down only by the right stick.
  const Double_t f = fSpeed * dt, s = slide * dt, u = fClimbRate * climb * std::abs(climb) * dt;
  const Double_t a = YawOf(head), sa = std::sin(a), ca = std::cos(a);
  HTransD move = Translation(f * sa - s * ca, u, f * ca + s * sa);
  if (turn != 0)
  {
    const HVectorD h = pos_of(head);
    move = Translation(h.x, h.y, h.z) * Yaw(turn * dt) * Translation(-h.x, -h.y, -h.z) * move;
  }
  fW = move * fW;
}
