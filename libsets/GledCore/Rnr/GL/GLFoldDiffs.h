// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLFoldDiffs_H
#define GledCore_GLFoldDiffs_H

#include <Rtypes.h>
#include <TString.h>

#include <vector>

namespace gled {

// Check mode: the differences of a resolved lens from the GL state, collected by
// the CompareGL of its renderer. Group and member name the mod's.
class GLFoldDiffs
{
public:
  struct Diff
  {
    Int_t       fStack;
    const char *fGroup, *fMember; // Literals of the CompareGL calls; fold_compare compares them by address.
    TString     fResolved, fGL;
  };
  std::vector<Diff> fDiffs;
  Int_t             fStack = 0;

  void Op      (const char* g, const char* m, Int_t resolved_op, bool gl_on); // An enable, On or Off.
  void MustBeOn(const char* g, const char* m, Int_t resolved_op);              // A group without an enable.
  void Flag    (const char* g, const char* m, bool resolved, bool gl);
  void Enum    (const char* g, const char* m, Int_t resolved, Int_t gl);
  void Floats  (const char* g, const char* m, const Float_t* resolved, const Float_t* gl, Int_t n);
}; // endclass GLFoldDiffs

} // endnamespace gled

#endif
