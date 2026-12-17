// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLDrawCensus_H
#define GledCore_GLDrawCensus_H

#include "GLRnrDriver.h"

#include <array>
#include <atomic>
#include <map>
#include <unordered_map>
#include <vector>

#ifdef GLED_RNR_INSTRUMENTS

namespace gled {

// GLED_RNR_CENSUS: what became of each draw op, by the lens's class, and what the old way emitted, by queries around
// the old draws, the other ops and the code between them. Not in picking; no query in a display-list compile.
class GLDrawCensus
{
public:
  typedef RnrDriver::CensusKind_e    CensusKind_e;
  typedef RnrDriver::CensusOutcome_e CensusOutcome_e;

  // Reads GLED_RNR_CENSUS=N, which counts from the start and prints every N renders and at exit.
  GLDrawCensus(GLRnrDriver& rd);
  ~GLDrawCensus();

  // From the next render.
  void      SetOn(bool on) { mCensusAsked = on; }
  // A count since the census started: of a glass, or of all with glass 0; RnrCensus says what.
  ULong64_t Count(const char* glass, const char* what);

  // Sets the driver's bCensus for a render it counts.
  void      BeginRender();
  void      EndRender();
  void      Push(A_Rnr* rnr, CensusKind_e kind);
  void      Pop();
  void      Outcome(CensusOutcome_e o);
  // Around what the driver draws itself, which is not counted as draws of the old way.
  void      Suspend();
  void      Resume();
  // Of the draw op on top.
  void      CountFallback(Int_t reason);
  void      CountRenderable();
  void      CountTransparent();
  // A batch that drew items.
  void      CountBatch() { ++mBatchesInRender; }

private:
  enum CensusCol_e { CC_Draws, CC_Taken, CC_Renderables, CC_Fallback, CC_Declined, CC_Without, CC_Off, CC_Listed,
                     CC_Mixed, CC_Old, CC_OldEmitting, CC_OldPrims, CC_Transparent, CC_OtherEmitting, CC_OtherPrims,
                     CC_FallbackReason, CC_N = CC_FallbackReason + GLRnrDriver::FR_N };
  typedef std::array<ULong64_t, CC_N> CensusCounts;
  struct CensusClass
  {
    GledNS::ClassInfo *fCI;      // 0 for the code outside the ops.
    TString            fRnrName; // Of its renderer, when not <glass>_GL_Rnr.
    CensusCounts       fRender = {}, fWindow = {}, fAll = {};
  };
  struct CensusFrame
  {
    Int_t   fClass, fRec;  // fRec: the record of its queries, -1 before the first.
    UChar_t fKind, fOutcome;
    bool    bOld, bListed;
    // fTransparent: of fRenderables, those listed for the transparent pass.
    UInt_t  fRenderables, fFallbacks, fTransparent;
  };
  struct CensusRec { Int_t fClass; bool bOld; ULong64_t fPrims; };

  GLRnrDriver                                  &fRD;
  std::atomic<Int_t>                            mCensusAsked;   // -1, or the switch from SetOn.
  Int_t                                         mCensusEvery;   // Renders a census line is printed after; 0 for none.
  bool                                          bCensusOn;
  Int_t                                         mCensusId;
  Int_t                                         mCensusQuery;   // The frame whose query is open; -1 for none.
  std::vector<CensusClass>                      mCensusClasses;
  std::unordered_map<GledNS::ClassInfo*, Int_t> mCensusIdx;
  std::vector<CensusFrame>                      mCensusFrames;
  std::vector<CensusRec>                        mCensusRecs;
  std::vector<std::pair<Int_t, GLuint>>         mCensusQueries; // Record and query.
  ULong64_t                                     mCensusRenders[2], mCensusPure[2], mCensusPicks[2]; // Window, all.
  // The items of the render queue and the batches drawn, window and all; a batch that drew items counts.
  ULong64_t                                     mCensusItems[2], mCensusBatches[2];
  UInt_t                                        mBatchesInRender;
  std::map<TString, CensusCounts>               mCensusPub;     // fAll by glass, for RnrCensus; under its mutex.
  ULong64_t                                     mCensusPubTot[5];

  Int_t        census_class(A_Rnr* rnr);
  void         print(bool all);
  static void  print_at_exit();
};

} // endnamespace gled

#endif
#endif
