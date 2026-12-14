// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZBigSky_H
#define GledCore_ZBigSky_H

#include <Glasses/ZGlColorFader.h>
#include <Stones/ZColor.h>
#include <Stones/ZTrans.h>

namespace gled {

// A sky a PupilInfo links, drawn first by the view's rotation only, unlit, without depth: a gradient by elevation,
// or an image of the whole sphere, its middle column along +x, top row at the zenith, unmirrored from inside.
class ZBigSky : public ZGlass
{
  MAC_RNR_FRIENDS(ZBigSky);

private:
  void _init();

protected:
  // The gradient, linear in elevation, with a step at the horizon: mHorizon above it, mGround below it.
  ZColor            mZenith;  // X{PRGST} 7 ColorButt(-join=>1)
  ZColor            mHorizon; // X{PRGST} 7 ColorButt(-join=>1)
  ZColor            mGround;  // X{PRGST} 7 ColorButt(-join=>1)
  ZColor            mNadir;   // X{PRGST} 7 ColorButt()

  // Times the gradient or the image, as the env of the image has it.
  ZColor            mColor;   // X{PRGS}  7 ColorButt()

  // Applied to the sky's draw only (render rules): an image in place of the gradient, and a fader.
  ZLink<ZGlass>        mImage; // X{GS} L{}
  ZLink<ZGlColorFader> mFader; // X{GS} L{}

  // From the sky's frame, z up, to the global frame; only its rotation is used.
  ZTrans            mRot;     // X{RG}
  // 777 Trans_Rot_Ctrl(Methodbase=>'Rot', Methodname=>'Rot', Transname=>'Rot')

public:
  ZBigSky(const Text_t* n="ZBigSky", const Text_t* t=0) :
    ZGlass(n, t) { _init(); }

  void SetRotByAngles(Float_t a1, Float_t a2, Float_t a3);  // X{E}
  void SetRotByDegrees(Float_t a1, Float_t a2, Float_t a3); // X{E}
  void UnitRot();                                           // X{E} 7 MButt()

  // The gradient's colour at an elevation in radians, as the renderers sample it.
  ZColor GradientAt(Double_t elevation) const;

#include "ZBigSky.h7"
  ClassDef(ZBigSky, 1);
}; // endclass ZBigSky

} // endnamespace gled

#endif
