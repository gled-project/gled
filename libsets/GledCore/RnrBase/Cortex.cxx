// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Cortex.h"
#include "SqueezePercepto.h"
#include "PressPercepto.h"
#include "HoverPercepto.h"
#include "PanelPercepto.h"
#include "PlacePercepto.h"
#include "RigIntentio.h"
#include "PanelIntentio.h"
#include "LaserIntentio.h"
#include "HoldIntentio.h"
#include "BindIntentio.h"
#include "MarkerIntentio.h"
#include <Glasses/PupilInfo.h>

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
    mPerceptos.emplace_back(new HoverPercepto(h));
  }
  mPerceptos.emplace_back(new PanelPercepto);
  mPerceptos.emplace_back(new PlacePercepto);
  for (auto &p : mPerceptos) mByKind[p->Hand()][p->Kind()] = p.get();

  // The order in which they may take the parts of a hand. Intending, the
  // holds take B and Y and the grips before the bindings and the rig.
  // Acting, the rig places the scene first; then the right trigger goes to
  // the panel, the scene's handlers, and a laser's hold, in this order; then
  // the held nodes follow their hands. The markers the head entered take no
  // part of a hand.
  HoldIntentio *left = new HoldIntentio(0), *right = new HoldIntentio(1);
  HoldIntentio::Pair(*left, *right);
  add(new RigIntentio);
  add(new PanelIntentio);
  add(new LaserIntentio);
  add(left);
  add(right);
  add(new BindIntentio);
  add(new MarkerIntentio);
}

Cortex::~Cortex() {}

void Cortex::add(Intentio* i)
{
  mIntentios.emplace_back(i);
  i->mPlace = mIntentios.size();
}

void Cortex::Perceive(Impressio& imp)
{
  // The user's settings: XrPick at hover lets the lasers hover. Losing focus
  // ends every act, and what the acts asked of attention with them.
  if (mFx)
  {
    const bool hover = mFx->Info()->GetXrPick() == PupilInfo::XP_Hover;
    for (int h = 0; h < 2; ++h)
      mByKind[h][Impressio::K_Hover]->SetBase(hover ? Impressio::S_Normal : Impressio::S_Suppressed);
  }
  if ( ! imp.bFocused)
    for (auto &p : mPerceptos) p->mAsks.clear();

  for (auto &p : mPerceptos) imp.fHand[p->Hand()].fStanding[p->Kind()] = p->Standing();
  for (int pass = 0; pass < 2; ++pass)
    for (auto &p : mPerceptos)
    {
      const Impressio::Standing_e s = p->Standing();
      if (s == Impressio::S_Suppressed) { p->bRan = false; continue; }
      if ((pass == 0) != (s == Impressio::S_Promoted)) continue;
      if ( ! p->bRan) { p->Resume(); p->bRan = true; }
      p->Perceive(imp, *this);
    }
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

void Cortex::AfterHandOver()
{
  // Not for a suppressed percepto: what it asked for is stale, and it starts
  // afresh when it runs again.
  for (auto &p : mPerceptos)
    if (p->Standing() != Impressio::S_Suppressed) p->AfterHandOver(*this);
}
