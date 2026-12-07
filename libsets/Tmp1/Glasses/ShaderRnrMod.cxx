// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ShaderRnrMod.h"
using namespace gled;
#include "ShaderRnrMod.c7"

//==============================================================================

void ShaderRnrMod::_init()
{
  mPath     = P_Off;
  mLighting = L_Vertex;
  mDebug    = D_Off;
}
