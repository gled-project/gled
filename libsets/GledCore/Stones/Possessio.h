// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Possessio_H
#define GledCore_Possessio_H

#include <Rtypes.h>

namespace gled {

// A part of a hand as an intentio possesses it, for the length of its act.
// The hand owns the part; the intentio only holds it, as in Roman law.
struct Possessio
{
  UChar_t  fHolder = 0;      // 1 + the intentio's place in the Cortex, 0 for none.
  Long64_t fSince  = 0;      // The frame it was taken in.
  bool     bGiven  = false;  // Given back in this frame; free at its end.
};

} // endnamespace gled

#endif
