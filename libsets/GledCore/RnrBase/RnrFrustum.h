// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrFrustum_H
#define GledCore_RnrFrustum_H

#include <Stones/HTrans.h>

namespace gled {

// A view volume as six planes in the global frame, normals inwards: left, right, bottom, top, near and far. A pad in
// pixels of the target that the volume is drawn into widens the four side planes.
class RnrFrustum
{
public:
  // Planes of zeros, which keep every box.
  RnrFrustum();
  // The volume of clip_from_global, a camera's projection times its view, drawn into a target of w by h pixels.
  // Without the target's size a pad widens nothing.
  explicit RnrFrustum(const HTransD& clip_from_global, Int_t w = 0, Int_t h = 0);

  Double_t*       Plane(Int_t i)       { return mPlanes[i]; }
  const Double_t* Plane(Int_t i) const { return mPlanes[i]; }

  // Whether a box, its centre and half-extents in ctr_ext in the frame that t takes to the global frame, may reach into
  // the volume with the side planes widened by pad pixels. The test is conservative: it gives false only when the box
  // lies wholly outside one plane, so a box just off a corner can pass.
  bool Intersects(const HTransD& t, const Float_t* ctr_ext, Float_t pad = 0) const;

private:
  Double_t mPlanes[6][4];
  // The clip matrix's last row, and how much of it a pixel of pad adds to the side planes across and up.
  Double_t mClipW[4];
  Double_t mPadX, mPadY;
};

} // endnamespace gled

#endif
