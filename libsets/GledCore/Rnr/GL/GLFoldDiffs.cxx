// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLFoldDiffs.h"
#include <Glasses/ZRnrModBase.h>

#include <algorithm>
#include <cmath>

using namespace gled;


namespace
{
  const char* op_name(Int_t op)
  { return op == ZRnrModBase::O_On ? "On" : op == ZRnrModBase::O_Off ? "Off" : "Nop"; }
}

// A resolved lens has no group at Nop; one is a bug of the fold and is reported.
void GLFoldDiffs::Op(const char* g, const char* m, Int_t resolved_op, bool gl_on)
{
  if (resolved_op != ZRnrModBase::O_Nop && (resolved_op == ZRnrModBase::O_On) == gl_on) return;
  fDiffs.push_back({ fStack, g, m, op_name(resolved_op), gl_on ? "On" : "Off" });
}

void GLFoldDiffs::MustBeOn(const char* g, const char* m, Int_t resolved_op)
{
  if (resolved_op == ZRnrModBase::O_On) return;
  fDiffs.push_back({ fStack, g, m, op_name(resolved_op), "-" });
}

void GLFoldDiffs::Flag(const char* g, const char* m, bool resolved, bool gl)
{
  if (resolved == gl) return;
  fDiffs.push_back({ fStack, g, m, resolved ? "1" : "0", gl ? "1" : "0" });
}

void GLFoldDiffs::Enum(const char* g, const char* m, Int_t resolved, Int_t gl)
{
  if (resolved == gl) return;
  fDiffs.push_back({ fStack, g, m, TString::Format("0x%x", resolved), TString::Format("0x%x", gl) });
}

void GLFoldDiffs::Floats(const char* g, const char* m, const Float_t* resolved, const Float_t* gl, Int_t n)
{
  bool same = true;
  for (Int_t i = 0; i < n; ++i)
    if (std::abs(resolved[i] - gl[i]) > 1e-5f * std::max(1.0f, std::abs(resolved[i]))) same = false;
  if (same) return;

  auto text = [n](const Float_t* v)
  {
    TString t(n > 1 ? "(" : "");
    for (Int_t i = 0; i < n; ++i) t += TString::Format(i ? ",%g" : "%g", v[i]);
    if (n > 1) t += ")";
    return t;
  };
  fDiffs.push_back({ fStack, g, m, text(resolved), text(gl) });
}
