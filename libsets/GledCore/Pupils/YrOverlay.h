// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_YrOverlay_H
#define GledCore_YrOverlay_H

#include <Stones/Memoria.h>
#include <Stones/ZColor.h>

namespace gled {

class FTFont;

// The aids drawn into a headset's view: the lasers, the panel, a readout
// beside each held node, and a disk and a name where a hovering laser hits.
// Drawn from an Impressio and the Memoria alone, in the reference space, with
// GL's modelview at the eye's view.
class YrOverlay
{
public:
  // What the impressios do not carry: the colours of ZRlHandleStyle's states,
  // indexed by its State_e, and the panel's image with the part of it shown.
  struct Look
  {
    ZColor  fColor[6];
    UInt_t  fPanelTex = 0;
    Float_t fPanelUV[4] = { 0, 0, 1, 1 };   // u0, v0, u1, v1
  };

private:
  FTFont *mFont = 0;   // Loaded at the first text.

  bool font();
  void draw_readout(int hand, const Impressio& now, const Memoria& memoria, const Look& look);
  void draw_hover(int hand, const Impressio& now, const Look& look);

public:
  YrOverlay() {}
  ~YrOverlay();
  YrOverlay(const YrOverlay&) = delete;
  YrOverlay& operator=(const YrOverlay&) = delete;

  void Draw(const Impressio& now, const Memoria& memoria, const Look& look);
};

} // endnamespace gled

#endif
