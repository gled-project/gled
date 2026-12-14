// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Cortex.h"
#include "SqueezePercepto.h"
#include "PressPercepto.h"
#include "RigIntentio.h"
#include "PanelIntentio.h"
#include "LaserIntentio.h"
#include "HoldIntentio.h"
#include "BindIntentio.h"
#include "HoverIntentio.h"

using namespace gled;

Cortex::Cortex()
{
  for (int h = 0; h < 2; ++h)
  {
    mPerceptos.emplace_back(new SqueezePercepto(h, SqueezePercepto::W_Trigger));
    mPerceptos.emplace_back(new SqueezePercepto(h, SqueezePercepto::W_Squeeze));
    mPerceptos.emplace_back(new PressPercepto(h, PressPercepto::W_Lower));
    mPerceptos.emplace_back(new PressPercepto(h, PressPercepto::W_Upper));
    mPerceptos.emplace_back(new PressPercepto(h, PressPercepto::W_StickClick));
    mPerceptos.emplace_back(new PressPercepto(h, PressPercepto::W_Menu));
  }

  // The order in which they may take the parts of a hand. Intending, the
  // holds take B and Y and the grips before the bindings and the rig.
  // Acting, the rig places the scene first; then the right trigger goes to
  // the panel, the scene's handlers, and a laser's hold, in this order; then
  // the held nodes follow their hands, and a laser that is free hovers.
  HoldIntentio *left = new HoldIntentio(0), *right = new HoldIntentio(1);
  HoldIntentio::Pair(*left, *right);
  add(new RigIntentio);
  add(new PanelIntentio);
  add(new LaserIntentio);
  add(left);
  add(right);
  add(new BindIntentio);
  add(new HoverIntentio);
}

Cortex::~Cortex() {}

void Cortex::add(Intentio* i)
{
  mIntentios.emplace_back(i);
  i->mPlace = mIntentios.size();
}

void Cortex::Perceive(Impressio& imp)
{
  for (auto &p : mPerceptos) p->Perceive(imp);
}

void Cortex::Intend(Impressio& imp, Double_t dt)
{
  mDt   = dt;
  mTime += dt;
  imp.fTime = mTime;
  fTabula.NewFrame(imp.fFrame);
  if ( ! imp.bFocused) fTabula.Clear();   // Losing focus ends every act.
  for (auto &i : mIntentios) i->Intend(imp, *this);
  for (auto &i : mIntentios) i->Act(imp, *this);
  fTabula.EndFrame(imp);
}
