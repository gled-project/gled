// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZRlFont_H
#define GledCore_ZRlFont_H

#include <Glasses/ZRnrModBase.h>
#include <Eye/Ray.h>

namespace gled {

class ZRlFont : public ZRnrModBase
{
  MAC_RNR_FRIENDS(ZRlFont);

public:
  // FM_Sdf draws distance fields as renderables. The other modes draw FTGL's fonts the old way: textured glyphs,
  // contour lines, flat or extruded triangles.
  enum FontMode_e { FM_Sdf, FM_Texture, FM_Outline, FM_Polygon, FM_Extrude };
  // The edge of FM_Sdf's distance fields: one pixel wide, or RenderCore's ZText edge.
  enum EdgeMode_e { EM_OnePixel, EM_ZText };

private:
  enum PrivRayQN_e  { PRQN_offset = RayNS::RQN_user_0,
                      PRQN_font_change,
                      PRQN_size_change,
                      PRQN_depth_change               
  };

  void _init();

protected:
  FontMode_e    mMode;        // X{GST} Ray{FontChange}  7 PhonyEnum()
  TString       mFontFile;    // X{GET}                  7 Filor(-pat=>"*.ttf")
  Int_t         mSize;        // X{GST} Ray{SizeChange}  7 Value(-range=>[4,512,1])
  Float_t       mDepthFac;    // X{GST} Ray{DepthChange} 7 Value(-range=>[0,10, 1,100])
  // The edge of the distance fields moves outwards by mWeight screen pixels and is mSoftness pixels wide; only light
  // text's coverage is raised to 1 / mGamma. A pixel takes 2 by 2 samples below an em of mSamplesBelow pixels.
  EdgeMode_e    mEdgeMode;    // X{GS}  7 PhonyEnum(-join=>1)
  Float_t       mWeight;      // X{GS}  7 Value(-range=>[-2,2, 1,100])
  Float_t       mSoftness;    // X{GS}  7 Value(-range=>[0.25,4, 1,100], -join=>1)
  Float_t       mGamma;       // X{GS}  7 Value(-range=>[0.25,4, 1,100])
  Float_t       mSamplesBelow; // X{GS} 7 Value(-range=>[0,1000, 1,10])
  // The atlas of the fields, shared by the fonts of a file at these values.
  Int_t         mTexelsPerEm; // X{GST} Ray{FontChange} 7 Value(-range=>[32,512,1], -join=>1)
  Int_t         mSpread;      // X{GST} Ray{FontChange} 7 Value(-range=>[2,32,1])

public:
  ZRlFont(const Text_t* n="ZRlFont", const Text_t* t=0) :
    ZRnrModBase(n,t) { _init(); }

  void SetFontFile(const Text_t* f);

  void EmitFontChangeRay();
  void EmitSizeChangeRay();
  void EmitDepthChangeRay();

#include "ZRlFont.h7"
  ClassDef(ZRlFont, 1);
}; // endclass ZRlFont


} // endnamespace gled

#endif
