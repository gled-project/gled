// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Intentio.h"
#include "Cortex.h"
#include <Glasses/PupilInfo.h>

using namespace gled;

ZTrans* Intentio::Effector::ToPupilFrame(ZNode* node)
{ return Info()->ToPupilFrame(node); }

bool Intentio::Take(Cortex& cx, int hand, Impressio::Part_e p)
{ return cx.fTabula.Take(hand, p, mPlace); }

void Intentio::GiveBack(Cortex& cx, int hand, Impressio::Part_e p)
{ cx.fTabula.GiveBack(hand, p, mPlace); }

bool Intentio::Free(Cortex& cx, int hand, Impressio::Part_e p) const
{ return cx.fTabula.Free(hand, p, mPlace); }

bool Intentio::Mine(Cortex& cx, int hand, Impressio::Part_e p) const
{ return cx.fTabula.At(hand, p).fHolder == mPlace; }

void Intentio::Ask(Cortex& cx, Impressio::Kind_e k, int hand, Impressio::Standing_e s)
{ if (Percepto *p = cx.Find(k, hand)) p->Ask(mPlace, s); }

void Intentio::Withdraw(Cortex& cx, Impressio::Kind_e k, int hand)
{ if (Percepto *p = cx.Find(k, hand)) p->Withdraw(mPlace); }
