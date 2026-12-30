// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Datum_H
#define GledCore_Datum_H

#include <Stones/HTrans.h>

namespace gled {

// One sensor's value in one frame, as given: today the headset's two hands
// and its head, with a pose or two each. Plain data, to keep and pass on.
struct Datum
{
  enum Sensor_e { S_LeftHand, S_RightHand, S_Head };
  // A hand's buttons: the lower face button (A, X), the upper (B, Y), the
  // stick's click, the menu.
  enum Button_e { B_Lower = 1, B_Upper = 2, B_StickClick = 4, B_Menu = 8 };

  Long64_t fTime    = 0;   // When, in the device's clock, ns.
  Short_t  fSensor  = 0;   // A Sensor_e.
  UShort_t fValid   = 0;   // Bit i set: fPose[i] is valid.
  HTransD  fPose[2];       // A hand's grip and aim, the head's pose; in the reference space.
  UInt_t   fButtons = 0;   // Button_e bits of the buttons down.
  Float_t  fAxis[4] = {};  // A hand's stick x and y, its trigger's and squeeze's values.

  bool Valid(int i)      const { return fValid & (1 << i); }
  bool Down(UInt_t bits) const { return fButtons & bits; }
  void SetPose(int i, const HTransD& t, bool valid)
  {
    fPose[i] = t;
    if (valid) fValid |= 1 << i; else fValid &= ~(1 << i);
  }
};

} // endnamespace gled

#endif
