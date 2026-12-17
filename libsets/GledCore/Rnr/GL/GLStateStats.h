// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLStateStats_H
#define GledCore_GLStateStats_H

#include "GLRnrDriver.h"

#include <string>
#include <unordered_map>
#include <vector>

#ifdef GLED_RNR_INSTRUMENTS

namespace gled {

// GLED_RNR_STATE_STATS: the draws of a render that emit primitives, by GL_PRIMITIVES_GENERATED queries,
// and how often the render state changes between them. Not in picking; nothing inside a display-list compile.
class GLStateStats
{
public:
  // Prints every n renders, and the render states of the last render measured at exit.
  GLStateStats(GLRnrDriver& rd, Int_t n);
  ~GLStateStats();

  // False when GL_PRIMITIVES_GENERATED is missing; the census uses the same queries.
  bool    On() const { return mStateStatsEvery > 0; }
  // True for a render it measures, which the driver keeps in bMeasureDraws.
  bool    BeginRender();
  void    EndRender();
  // Before and after a draw op.
  void    MeasureDraw(A_Rnr* rnr, bool after);
  // The draw open, -1 for none, for an item listed for the transparent pass.
  Int_t   OpenDraw() const { return mDrawsOpen.empty() ? -1 : mDrawsOpen.back(); }
  // An item of the transparent pass: the parts of its op count in a query of their own. open is the draw of the
  // item before.
  void    TransparentItem(Int_t draw, Int_t& open);
  void    CloseQueries();

private:
  struct MeasuredDraw
  {
    Int_t              fRenderState;
    Int_t              fRenderStateByRnr; // The render state with the lamps and clip planes by renderer, not by serial.
    GledNS::ClassInfo *fCI;
    ULong64_t          fPrims;
    bool               bInPlace;    // Not in the transparent pass, whose order is by depth.
  };
  GLRnrDriver                           &fRD;
  Int_t                                  mStateStatsEvery, mStateStatsN, mStateStatsId;
  Double_t                               mStateStatsSums[14];
  std::vector<MeasuredDraw>              mDrawsMeasured;
  std::vector<std::pair<Int_t, GLuint>>  mDrawQueries;    // Draw and query; a nested draw splits the outer one's.
  std::vector<Int_t>                     mDrawsOpen;      // Begun and not ended; -1 for one in a display-list compile.
  bool                                   bQueryOpen;
  // Per render state of the render, the mods on top of the stacks.
  std::vector<TString>                   mRenderStatePushers;
  std::unordered_map<std::string, Int_t> mRenderStateByRnrIds;
  std::string                            mRenderStateBytes;
  std::vector<TString>                   mStateStatsTop;      // Of the last render measured.
  // Of the same render: emitting draws and primitives per glass.
  std::vector<TString>                   mStateStatsByClass;

  void         begin_draw_query(Int_t draw);
  TString      render_state_pushers();
  void         print_top();
  static void  print_at_exit();
};

} // endnamespace gled

#endif
#endif
