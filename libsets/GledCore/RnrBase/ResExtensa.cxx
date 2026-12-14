// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ResExtensa.h"
#include <Glasses/ZGlass.h>

#include <cmath>
#include <map>

using namespace gled;

//==============================================================================
// RnrLabelState
//==============================================================================

RnrLabelState::~RnrLabelState()
{
  for (Fold &f : fFolds)
    for (ZGlass *g : f.fLenses) delete g;
}

ZGlass* const* RnrLabelState::Lenses(GledNS::ClassInfo* ci) const
{
  for ( ; ci != 0; ci = ci->GetParentCI())
    for (const Fold &f : fFolds)
      if (f.fClass == ci) return f.fLenses.data();
  return 0;
}

//==============================================================================
// GLU's sphere on the CPU
//==============================================================================

void gled::MakeSphereMesh(REveRenderData& rd, Double_t radius, Int_t slices, Int_t stacks)
{
  typedef REveRenderData RD;

  const int cache = 240;
  if (slices >= cache) slices = cache - 1;
  if (stacks >= cache) stacks = cache - 1;
  if (slices < 2 || stacks < 1 || radius < 0.0) return;

  Float_t sin1a[cache], cos1a[cache], sin2a[cache], cos2a[cache];
  Float_t sin1b[cache], cos1b[cache], sin2b[cache], cos2b[cache];
  const Double_t pi = 3.14159265358979323846;
  for (int i = 0; i < slices; ++i)
  {
    const Float_t angle = 2 * pi * i / slices;
    sin1a[i] = sin2a[i] = std::sin((Double_t) angle);
    cos1a[i] = cos2a[i] = std::cos((Double_t) angle);
  }
  for (int j = 0; j <= stacks; ++j)
  {
    const Float_t angle = pi * j / stacks;
    sin2b[j] = std::sin((Double_t) angle);
    cos2b[j] = std::cos((Double_t) angle);
    sin1b[j] = radius * std::sin((Double_t) angle);
    cos1b[j] = radius * std::cos((Double_t) angle);
  }
  sin1b[0] = sin1b[stacks] = 0;
  sin1a[slices] = sin2a[slices] = sin1a[0];
  cos1a[slices] = cos2a[slices] = cos1a[0];

  RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
  UInt_t n_vert = 0;
  auto vertex = [&](Float_t x, Float_t y, Float_t z, Float_t nx, Float_t ny, Float_t nz)
  {
    pos.Push(x, y, z);
    nrm.Push(nx, ny, nz);
    return n_vert++;
  };
  std::map<int, UInt_t> rings;
  auto ring = [&](int j)
  {
    auto r = rings.find(j);
    if (r != rings.end()) return r->second;
    const UInt_t first = n_vert;
    for (int i = 0; i <= slices; ++i)
      vertex(sin1b[j] * sin1a[i], sin1b[j] * cos1a[i], cos1b[j], sin2a[i] * sin2b[j], cos2a[i] * sin2b[j], cos2b[j]);
    rings[j] = first;
    return first;
  };

  // The fans; GLU reads the slice cache at index stacks for the lower pole's normal, and Sphere has
  // as many stacks as slices.
  const int    sa  = stacks <= slices ? stacks : slices;
  const UInt_t top = vertex(0, 0, radius, sin2a[0] * sin2b[0], cos2a[0] * sin2b[0], cos2b[0]);
  const UInt_t r1  = ring(1);
  for (int i = slices; i > 0; --i) idx.Push(top, r1 + i, r1 + i - 1);
  const UInt_t bot = vertex(0, 0, -radius, sin2a[sa] * sin2b[stacks], cos2a[sa] * sin2b[stacks], cos2b[stacks]);
  const UInt_t rl  = ring(stacks - 1);
  for (int i = 0; i < slices; ++i) idx.Push(bot, rl + i, rl + i + 1);
  // The quad strips. Mesa splits quad (a_i, b_i, a_i+1, b_i+1) along a_i, b_i+1, and both triangles
  // end on b_i+1, the quad's provoking vertex.
  for (int j = 1; j < stacks - 1; ++j)
  {
    const UInt_t a = ring(j + 1), b = ring(j);
    for (int i = 0; i < slices; ++i)
    {
      idx.Push(a + i + 1, a + i, b + i + 1);
      idx.Push(a + i, b + i, b + i + 1);
    }
  }
}
