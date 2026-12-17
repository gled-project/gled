// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLStateDiffs.h"

#include <Glasses/ZRnrModBase.h>

#include <algorithm>
#include <cmath>

#ifdef GLED_RNR_INSTRUMENTS

using namespace gled;


namespace
{
  const char* op_name(Int_t op)
  { return op == ZRnrModBase::O_On ? "On" : op == ZRnrModBase::O_Off ? "Off" : "Nop"; }
}

// A stack's lens has no group at Nop; one is a bug of applying a mod and is reported.
void GLStateDiffs::Op(const char* g, const char* m, Int_t stack_op, bool gl_on)
{
  if (stack_op != ZRnrModBase::O_Nop && (stack_op == ZRnrModBase::O_On) == gl_on) return;
  fDiffs.push_back({ fStack, g, m, op_name(stack_op), gl_on ? "On" : "Off" });
}

void GLStateDiffs::MustBeOn(const char* g, const char* m, Int_t stack_op)
{
  if (stack_op == ZRnrModBase::O_On) return;
  fDiffs.push_back({ fStack, g, m, op_name(stack_op), "-" });
}

void GLStateDiffs::Flag(const char* g, const char* m, bool stack, bool gl)
{
  if (stack == gl) return;
  fDiffs.push_back({ fStack, g, m, stack ? "1" : "0", gl ? "1" : "0" });
}

void GLStateDiffs::Enum(const char* g, const char* m, Int_t stack, Int_t gl)
{
  if (stack == gl) return;
  fDiffs.push_back({ fStack, g, m, TString::Format("0x%x", stack), TString::Format("0x%x", gl) });
}

void GLStateDiffs::Floats(const char* g, const char* m, const Float_t* stack, const Float_t* gl, Int_t n)
{
  bool same = true;
  for (Int_t i = 0; i < n; ++i)
    if (std::abs(stack[i] - gl[i]) > 1e-5f * std::max(1.0f, std::abs(stack[i]))) same = false;
  if (same) return;

  auto text = [n](const Float_t* v)
  {
    TString t(n > 1 ? "(" : "");
    for (Int_t i = 0; i < n; ++i) t += TString::Format(i ? ",%g" : "%g", v[i]);
    if (n > 1) t += ")";
    return t;
  };
  fDiffs.push_back({ fStack, g, m, text(stack), text(gl) });
}

#endif
