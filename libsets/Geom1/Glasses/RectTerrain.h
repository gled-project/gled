// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_RectTerrain_H
#define Geom1_RectTerrain_H

#include <Glasses/ZNode.h>
#include <Stones/ZColor.h>
#include <Glasses/RGBAPalette.h>

#include <TMatrixF.h>
#include <TH2.h>

namespace gled {

class ZImage;
class TringTvor;

class RectTerrain : public ZNode
{
  MAC_RNR_FRIENDS(RectTerrain);

 public:
  enum RnrMode_e { RM_Histo, RM_SmoothSquare, RM_SmoothTring, RM_FlatTring };

  enum BorderCond_e { BC_Zero,  BC_Const, BC_External,
                      BC_Equal, BC_Sym, BC_ASym, BC_Wrap };

  enum OriginMode_e { OM_Edge, OM_Border, OM_Center };

 private:
  void _init();

 protected:
  Int_t         mNx;    // X{gST} 7 ValOut(-join=>1)
  Int_t         mNy;    // X{gST} 7 ValOut()
  Float_t       mDx;    // X{gST} 7 Value(-range=>[0,1000,1,1000],-join=>1)
  Float_t       mDy;    // X{gST} 7 Value(-range=>[0,1000,1,1000])
  TMatrixF      mP;

  Float_t       mMinZ;   // X{gST} 7 ValOut(-join=>1)
  Float_t       mMaxZ;   // X{gST} 7 ValOut()

  ZColor         mMinCol;  // X{PGST} 7 ColorButt(-join=>1)
  ZColor         mMaxCol;  // X{PGST} 7 ColorButt()
  Float_t        mColSep;  // X{gST}  7 Value(-range=>[0,100,1,1000])
  ZLink<RGBAPalette> mRibbon;  // X{gST} L{}

  ZLink<ZImage>  mTexture; // X{gST} L{}

  UChar_t       mRnrMode;     // X{gST} 7 PhonyEnum(-type=>RnrMode_e)
  UChar_t       mBorderCond;  // X{gS}  7 PhonyEnum(-type=>BorderCond_e)
  UChar_t       mOriginMode;  // X{gS}  7 PhonyEnum(-type=>OriginMode_e)
  Float_t       mBValue;      // X{gS}  7 Value(-range=>[-1000,1000,1,1000], -join=>1)
  Bool_t        bBorder;      // X{gST} 7 Bool()

  Float_t       mSmoothFac;   // X{gS}  7 Value(-range=>[0,1,1,1000])

  Bool_t        bStudySize;   // X{gS} 7 Bool()

  TringTvor*    pTTvor;          //! X{g}
  TimeStamp_t   mTTvorStamp;     //!
  Bool_t        bUseTringStrips; //  X{GST} 7 Bool(-join=>1)
  Int_t         mMaxTSVerts;     //  X{GST} 7 Value(-range=>[3,32767,1])
  Bool_t        bRndColTringStrips; //  X{GST} 7 Bool()

  ZColor make_color(Float_t z);
  static void color_filler(Float_t* v, UChar_t* c, void* rt);

 public:
  RectTerrain(const Text_t* n="RectTerrain", const Text_t* t=0) : ZNode(n,t) { _init(); }
  virtual ~RectTerrain();

  void ApplyBorderCondition(); // X{E} 7 MButt()

  void SetFromImage(ZImage* image, Float_t zfac=1); // X{E} C{1} 7 MCWButt()
  void SetFromHisto(TH2* histo);                    // X{E}
  void SetFromArray(Int_t nx, Int_t ny, const Float_t* data, Float_t zfac=1);

  void Smooth(Float_t fac=0); // X{E} 7 MButt(-join=>1)
  void RecalcMinMax();        // X{E} 7 MButt()

  void ReTring(); // X{E} 7 MButt(-join=>1)
  void Edenify(); // X{ED} 7 MButt()

  TringTvor* SpawnTringTvor(Bool_t smoothp, Bool_t flatp, Bool_t colp, Bool_t texp);
  // The cell (i, j) of triangle t of SpawnTringTvor's mesh, indexed as the heights are; false for no such triangle.
  Bool_t     TriangleCell(Int_t t, Int_t& i, Int_t& j) const;

  void MakeTringTvor();

  Float_t GetMinX(Bool_t include_border=true) const;
  Float_t GetMaxX(Bool_t include_border=true) const;
  Float_t GetMinY(Bool_t include_border=true) const;
  Float_t GetMaxY(Bool_t include_border=true) const;

  static Float_t sMaxEpsilon;

#include "RectTerrain.h7"
  ClassDef(RectTerrain, 1);
}; // endclass RectTerrain


/**************************************************************************/

inline ZColor RectTerrain::make_color(Float_t z)
{
  if(mColSep > 0) {
    Float_t c = (z - mMinZ) * mColSep / (mMaxZ - mMinZ);
    c -= (int)c;
    if(mRibbon != 0) {
      return mRibbon->MarkToCol(c);
    } else {
      return (1 - c)*mMinCol + c*mMaxCol;
    }
  } else {
    return mMinCol;
  }
}

} // endnamespace gled

#endif
