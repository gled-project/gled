// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Intentio.h"
#include "Cortex.h"

using namespace gled;

bool Intentio::Take(Cortex& cx, int hand, Impressio::Part_e p)
{ return cx.fTabula.Take(hand, p, mPlace); }

void Intentio::GiveBack(Cortex& cx, int hand, Impressio::Part_e p)
{ cx.fTabula.GiveBack(hand, p, mPlace); }

bool Intentio::Free(Cortex& cx, int hand, Impressio::Part_e p) const
{ return cx.fTabula.Free(hand, p, mPlace); }

bool Intentio::Mine(Cortex& cx, int hand, Impressio::Part_e p) const
{ return cx.fTabula.At(hand, p).fHolder == mPlace; }
