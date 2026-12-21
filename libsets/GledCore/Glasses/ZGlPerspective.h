// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZGlPerspective_H
#define GledCore_ZGlPerspective_H

#include <Glasses/ZRnrModBase.h>

namespace gled {

class ZGlPerspective : public ZRnrModBase
{
  MAC_RNR_FRIENDS(ZGlPerspective);

public:
  // VM_Nop pushes no camera: what is under it draws with the camera in scope, without the offset.
  enum ViewMode_e { VM_Nop, VM_OrthoPixel, VM_OrthoFixed, VM_OrthoTrueAspect, VM_Perspective };

private:
  void _init();

protected:
  ViewMode_e        mViewMode;     // X{GS} 7 PhonyEnum()
  Float_t           mOrthoW;       // X{GS} 7 Value(-range=>[-1000,1000,1,1000], -join=>1)
  Float_t           mOrthoH;       // X{GS} 7 Value(-range=>[-1000,1000,1,1000])
  Float_t           mPerspZFov;    // X{GS} 7 Value(-range=>[0.001,179,1,1000])
  Float_t           mNear;         // X{GS} 7 Value(-range=>[-1e6,1e6,1,1000], -join=>1)
  Float_t           mFar;          // X{GS} 7 Value(-range=>[-1e6,1e6,1,1000])

  Float_t           mOx;           // X{GS} 7 Value(-range=>[-1000,1000,1,1000], -join=>1)
  Float_t           mOy;           // X{GS} 7 Value(-range=>[-1000,1000,1,1000], -join=>1)
  Float_t           mOz;           // X{GS} 7 Value(-range=>[-1000,1000,1,1000])

public:
  ZGlPerspective(const Text_t* n="ZGlPerspective", const Text_t* t=0) :
    ZRnrModBase(n,t) { _init(); }

  void StandardPersp();      //  X{E} 7 MButt(-join=>1)
  void StandardFixed();      //  X{E} 7 MButt()
  void StandardTrueAspect(); //  X{E} 7 MButt(-join=>1)
  void StandardPixel();      //  X{E} 7 MButt()

#include "ZGlPerspective.h7"
  ClassDef(ZGlPerspective, 1);
}; // endclass ZGlPerspective


} // endnamespace gled

#endif
