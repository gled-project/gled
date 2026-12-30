// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLValidation_H
#define GledCore_GLValidation_H

#include "GLRnrDriver.h"
#include "GLStateDiffs.h"

#include <map>
#include <set>
#include <span>
#include <vector>

#ifdef GLED_RNR_INSTRUMENTS

namespace gled {

// GLED_RNR_VALIDATION: the GL driver's state stacks, textures, render states and pipeline states against GL, and the
// counts printed at exit. Each difference is printed once.
class GLValidation
{
public:
  enum CompareWhen_e { CW_AtDraw, CW_AfterPre, CW_AfterDraw, CW_AfterPost };

  GLValidation(GLRnrDriver& rd);

  // The state checks and the renderables' counts.
  void PrintCounts();

  void BeginRender();
  void EndRender();
  // The state stacks: the bottoms at BeginRender against the first render's, the calls by mod, the stacks against GL
  // after a call and at a draw, and empty at the end.
  void StacksBegin();
  void StacksEnd();
  void NoteStackCall(GLStateTracker::StateStack& s, const char* call, A_Rnr* rnr);
  void CompareStacks(A_Rnr* rnr, CompareWhen_e when);
  void CheckStacks(A_Rnr* rnr, bool after);

  // GL's lights against the driver's table of lamps, before or after a draw: which are on, and their values.
  void CheckLamps(A_Rnr* rnr, bool after);
  // GL's clip planes against the driver's table, before or after a draw: which are on, and their equations.
  void CheckClipPlanes(A_Rnr* rnr, bool after);

  // Renderables: a part's per-draw block, a listed part against GL, an item at its draw against when it was listed.
  void             CheckPerDrawView(const Renderable& rable, const HTransD& model);
  void             CheckListed(const Renderable& rable);
  // Of the mesh's entries and the ranges drawn.
  static ULong64_t ItemHash(const REveRenderData& mesh, const UInt_t* ranges, Int_t n_ranges);
  void             CheckItem(const Renderable& rable, const UInt_t* ranges, ULong64_t hash);
  void             BeginBatch() { mPipelineStatesChecked.clear(); }
  void             CheckPipelineState(const Renderable& rable, Int_t key);
  void             CheckInstancedDraw(Int_t render_state, Int_t now);
  void             CheckUniformRing();

  // GL's unit 0 against what the driver takes it to apply; the units of the roles against what it bound; the kind of
  // texels against GL's, once per making of the texels, and for texels on the CPU once per version, as they are bound.
  void CheckOwnTexture(const RnrTexture& t);
  void CheckCpuTexture(const RnrTexture& t, GLuint name);
  void CheckUnit0(const char* where);
  void CheckUnits(const char* where, bool batch_open);

  // Before a Draw, that the batch was flushed; programs are the renderable programs.
  void CheckFlushed(A_Rnr* rnr, std::span<const GLuint> programs);
  // Around a safe renderer's PostDraw: what it draws while renderables wait for the flush. The segments are paused
  // while the driver draws itself.
  void CheckPostOp(A_Rnr* rnr, bool after);
  void PostSegment(bool open);

  void CheckEntryFrame(A_Rnr* rnr);
  void CheckCulled(const TString& what, const Float_t* ctr_ext);

private:
  GLRnrDriver                    &fRD;
  std::set<TString>               mWarned;         // Each message printed once.
  std::vector<GLStateDiffs::Diff> mStatePrevDiffs; // The differences at the last check.
  // The counts printed at exit.
  std::map<TString, ULong64_t>    mStateDiffs, mStateCalls;
  ULong64_t                       mStateDrawChecks, mStateCallChecks;
  std::set<std::pair<GLuint, TimeStamp_t>> mTexelsChecked; // Textures compared with GL, by name and stamp.
  std::vector<Int_t>              mPipelineStatesChecked;  // In the batch.
  // The query of CheckPostOp, open from before a post op while a batch is open; it counts while bPostSegOpen, while a
  // batch is open and the driver draws nothing itself.
  GLuint                          mPostQuery;
  bool                            bPostQueryOpen;
  bool                            bPostSegOpen;
  A_Rnr                          *mPostRnr;

  void check_stack_bottoms();
  void check_texels(const RnrTexture& t, GLuint name, TimeStamp_t stamp);
  void print_stack_checks();
  void print_counts();
};

} // endnamespace gled

#endif
#endif
