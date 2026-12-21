// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_WGlValuator_GL_RNR_H
#define GledCore_WGlValuator_GL_RNR_H

#include <Glasses/WGlValuator.h>
#include <Glasses/WGlFrameStyle.h>
#include <Glasses/ZRlFont.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <Rnr/GL/WGlFrameStyle_GL_Rnr.h>

class TEnum;

namespace gled {

class WGlValuator_GL_Rnr : public ZNode_GL_Rnr
{
private:
  void _init();

protected:
  WGlValuator*  mWGlValuator;

  RnrModStore   mFontRMS;
  RnrModStore   mFrameRMS;

  Bool_t        bBelowMouse;

  WGlFrameStyle_GL_Rnr::Label mLabel;

  Int_t         mX, mY;
  Double_t      mButtFac;

  // An enum member shows its constant's name, and a click steps to the next.
  TDataMember  *mEnumFor = 0;
  TEnum        *mEnum    = 0;

  Double_t get_value();
  Bool_t   send_value(Double_t step_base);
  TEnum*   get_enum();
  TString  enum_name(Long64_t value);
  // Returns the label's text: the value or its enum's name as the format shows it, or <no-set>.
  TString  label();

public:
  WGlValuator_GL_Rnr(WGlValuator* idol) :
    ZNode_GL_Rnr(idol), mWGlValuator(idol),
    mFontRMS(ZRlFont::FID()), mFrameRMS(WGlFrameStyle::FID())
  { _init(); }

  virtual void Draw(RnrDriver* rd);
  // Submits the frame style's tile, frame and label as renderables when the font's mode is FM_Sdf.
  virtual bool Fabricate(RnrDriver* rd);

  virtual int  Handle(RnrDriver* rd, Fl_Event& ev);

}; // endclass WGlValuator_GL_Rnr

} // endnamespace gled

#endif
