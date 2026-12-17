// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLStateDiffs_H
#define GledCore_GLStateDiffs_H

#include <Rtypes.h>
#include <TString.h>

#include <vector>

#ifdef GLED_RNR_INSTRUMENTS

namespace gled {

// Validation: the differences of a state stack's lens from the GL state, collected by
// the CompareGL of its renderer. Group and member name the mod's.
class GLStateDiffs
{
public:
  struct Diff
  {
    Int_t       fStack;
    const char *fGroup, *fMember; // Literals of the CompareGL calls; compare_stacks compares them by address.
    TString     fStackValue, fGL;
  };
  std::vector<Diff> fDiffs;
  Int_t             fStack = 0;

  void Op      (const char* g, const char* m, Int_t stack_op, bool gl_on); // An enable, On or Off.
  void MustBeOn(const char* g, const char* m, Int_t stack_op);                 // A group without an enable.
  void Flag    (const char* g, const char* m, bool stack, bool gl);
  void Enum    (const char* g, const char* m, Int_t stack, Int_t gl);
  void Floats  (const char* g, const char* m, const Float_t* stack, const Float_t* gl, Int_t n);
}; // endclass GLStateDiffs

} // endnamespace gled

#endif
#endif
