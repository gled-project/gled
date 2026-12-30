// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "RnrFrustum.h"

#include <cmath>
#include <cstring>

using namespace gled;

RnrFrustum::RnrFrustum()
{
  std::memset(mPlanes, 0, sizeof(mPlanes));
  std::memset(mClipW, 0, sizeof(mClipW));
  mPadX = mPadY = 0;
}

RnrFrustum::RnrFrustum(const HTransD& m, Int_t w, Int_t h)
{
  // Gribb and Hartmann: plane = row 3 +- row i of the clip matrix. A pad of p pixels moves a side plane from
  // x = -+w_clip to x = -+(1 + 2p / w) w_clip.
  for (int i = 0; i < 3; ++i)
  {
    for (int j = 0; j < 4; ++j)
    {
      mPlanes[2*i    ][j] = m.CM(3, j) + m.CM(i, j);
      mPlanes[2*i + 1][j] = m.CM(3, j) - m.CM(i, j);
    }
  }
  for (int j = 0; j < 4; ++j) mClipW[j] = m.CM(3, j);
  mPadX = w > 0 ? 2.0 / w : 0;
  mPadY = h > 0 ? 2.0 / h : 0;
}

bool RnrFrustum::Intersects(const HTransD& t, const Float_t* ce, Float_t pad) const
{
  // The global axis-aligned box about the local one.
  Double_t c[3], e[3];
  for (int i = 0; i < 3; ++i)
  {
    c[i] = t.CM(i, 3);
    e[i] = 0;
    for (int j = 0; j < 3; ++j)
    {
      c[i] += t.CM(i, j) * ce[j];
      e[i] += std::abs(t.CM(i, j)) * ce[3 + j];
    }
  }
  for (int p = 0; p < 6; ++p)
  {
    const Double_t *n = mPlanes[p];
    const Double_t k = p < 4 ? pad * (p < 2 ? mPadX : mPadY) : 0;
    Double_t padded[4];
    if (k != 0)
    {
      for (int j = 0; j < 4; ++j) padded[j] = n[j] + k * mClipW[j];
      n = padded;
    }
    if (n[0]*c[0] + n[1]*c[1] + n[2]*c[2] + n[3] +
        std::abs(n[0])*e[0] + std::abs(n[1])*e[1] + std::abs(n[2])*e[2] < 0)
      return false;
  }
  return true;
}
