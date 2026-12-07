// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Tmp1_ShaderRnrMod_H
#define Tmp1_ShaderRnrMod_H

#include <Glasses/ZRnrModBase.h>

namespace gled {

// Provisional, for a test: how GledCore's Sphere is drawn under this mod; see test/README.md.
class ShaderRnrMod : public ZRnrModBase
{
  MAC_RNR_FRIENDS(ShaderRnrMod);

public:
  // Off draws with gluSphere, the others the same mesh from buffers. The last three are for timing only: they
  // reuse the state of an earlier draw, and are wrong when a lamp or a mod changes after it.
  enum Path_e     { P_Off, P_FixedFromBuffers, P_Shader, P_ShaderStatePerRender, P_ShaderStateCompiled,
                    P_ShaderStateCompiledBound };
  enum Lighting_e { L_Vertex, L_Fragment };
  enum Debug_e    { D_Off, D_Normals };

private:
  void _init();

protected:
  Path_e        mPath;     // X{GS} 7 PhonyEnum()
  Lighting_e    mLighting; // X{GS} 7 PhonyEnum(-join=>1)
  Debug_e       mDebug;    // X{GS} 7 PhonyEnum()

public:
  ShaderRnrMod(const Text_t* n="ShaderRnrMod", const Text_t* t=0) : ZRnrModBase(n, t) { _init(); }

#include "ShaderRnrMod.h7"
  ClassDef(ShaderRnrMod, 1);
}; // endclass ShaderRnrMod

} // endnamespace gled

#endif
