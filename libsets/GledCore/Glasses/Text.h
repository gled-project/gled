// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Text_H
#define GledCore_Text_H

#include <Glasses/ZNode.h>
#include <Glasses/ZRlFont.h>
#include <Stones/ZColor.h>

namespace gled {

class Text : public ZNode {
  MAC_RNR_FRIENDS(Text);

private:
  void _init();

protected:
  TString       mText;          // X{GST}  7 Textor()
  ZLink<ZRlFont>        mFont;          // X{gST} L{}

  Bool_t        bAlpha;         // X{GST}  7 Bool(-join=>1)
  Bool_t        bBlend;         // X{GST}  7 Bool()
  Bool_t        bAbsSize;       // X{GST}  7 Bool(-join=>1)
  Bool_t        bCenter;        // X{GST}  7 Bool()
  Bool_t        bBackPoly;      // X{GST}  7 Bool(-join=>1)
  Bool_t        bFramePoly;     // X{GST}  7 Bool(-join=>1)
  Bool_t        bFillBack;      // X{GST}  7 Bool(=>1)
  Float_t       mXBorder;       // X{GST}  7 Value(-range=>[0,100,1,100], -join=>1)
  Float_t       mYBorder;       // X{GST}  7 Value(-range=>[0,100,1,100])
  ZColor        mFGCol;         // X{PGST} 7 ColorButt(-join=>1)
  ZColor        mBGCol;         // X{PGST} 7 ColorButt()
  Float_t       mFrameW;        // X{GST}  7 Value(-range=>[0,100,1,1000], -join=>1)
  ZColor        mFrameCol;      // X{PGST} 7 ColorButt()

public:
  Text(const Text_t* n="Text", const Text_t* t=0) : ZNode(n,t) { _init(); }


#include "Text.h7"
  ClassDef(Text, 1);
}; // endclass Text


} // endnamespace gled

#endif
