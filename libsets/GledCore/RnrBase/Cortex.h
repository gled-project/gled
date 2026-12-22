// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Cortex_H
#define GledCore_Cortex_H

#include <RnrBase/Intentio.h>
#include <RnrBase/YrRig.h>
#include <RnrBase/Tabula.h>

#include <RnrBase/Percepto.h>

#include <memory>
#include <vector>

namespace gled {

// Where the data of a frame become its Impressio: the perceptos recognise
// what is in them, and the intentios act on it, in a fixed order that says
// who may take a part of a hand first. No OpenXR and no GL, so a test can
// feed it data and give it its own effector.
class Cortex
{
  std::vector<std::unique_ptr<Percepto>> mPerceptos;
  std::vector<std::unique_ptr<Intentio>> mIntentios;
  Percepto           *mByKind[2][Impressio::K_N] = {};
  Intentio::Effector *mFx   = 0;
  Double_t            mTime = 0, mDt = 0;

  void add(Intentio* i);

public:
  YrRig  fRig;     // The scene's placement about the headset.
  Tabula fTabula;  // Which intentio possesses which part of a hand.

  // The marker that holding A returns to, the last one the head entered, and
  // the camera base then. Holding A under another base drops the marker.
  ID_t   fJumpBack     = 0;
  ZNode *fJumpBackBase = 0;

  Cortex();     // With the perceptos and intentios of a headset's two hands.
  ~Cortex();
  Cortex(const Cortex&) = delete;
  Cortex& operator=(const Cortex&) = delete;

  void SetEffector(Intentio::Effector* fx) { mFx = fx; }
  Intentio::Effector& Fx() { return *mFx; }
  Percepto* Find(Impressio::Kind_e k, int hand) const { return mByKind[hand][k]; }
  Double_t Dt() const { return mDt; }   // The frame's step, s.

  // imp has the frame's data; the perceptos add what they recognise, the
  // promoted ones first, the suppressed ones not at all.
  void Perceive(Impressio& imp);
  // Then the intentios: all intend, then all act. dt is the time since the
  // last frame, s.
  void Intend(Impressio& imp, Double_t dt);
  // After the frame is handed over: the work that can wait a frame, of the
  // perceptos that are not suppressed.
  void AfterHandOver();
};

} // endnamespace gled

#endif
