// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WGlValuator_GL_Rnr.h"

#include <RnrBase/Fl_Event_Enums.h>
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <Rnr/GL/WGlFrameStyle_GL_Rnr.h>

#include <Stones/ZMIR.h>
#include <Eye/Eye.h>

#include <TDataMember.h>
#include <TDataType.h>
#include <TEnum.h>
#include <TEnumConstant.h>

#include <GL/glew.h>

using namespace gled;


/**************************************************************************/

void WGlValuator_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing except the node markup, which flushes first.
  bBatchSafe = true;
  bBelowMouse = 0;
}

/**************************************************************************/

Double_t WGlValuator_GL_Rnr::get_value()
{
  WGlValuator &V = *mWGlValuator;
  GET_OR_RET_VAL(ZGlass, lens, *V.mCbackAlpha, 0);

  char* addr = (char*)lens + V.mDataMember->GetOffset();
  // A reference member, eg Dynamico::mV, stores a pointer at its offset.
  if (V.mDataMember->Property() & kIsReference)
    addr = *(char**)addr;
  if (get_enum()) return *(Int_t*)addr;
  return GledNS::peek_value(addr, V.mDataMember->GetDataType()->GetType());
}

TEnum* WGlValuator_GL_Rnr::get_enum()
{
  TDataMember *dm = mWGlValuator->mDataMember;
  if (dm != mEnumFor)
  {
    mEnumFor = dm;
    mEnum    = dm && dm->IsEnum() ? TEnum::GetEnum(dm->GetTypeName()) : 0;
  }
  return mEnum;
}

TString WGlValuator_GL_Rnr::enum_name(Long64_t value)
{
  // The constant's name after its prefix: XP_Press is Press.
  TIter next(mEnum->GetConstants());
  while (TEnumConstant *c = (TEnumConstant*) next())
  {
    if (c->GetValue() != value) continue;
    TString n = c->GetName();
    const Ssiz_t u = n.Index('_');
    return u >= 0 ? n(u + 1, n.Length()) : n;
  }
  return GForm("%lld", value);
}

Bool_t WGlValuator_GL_Rnr::send_value(Double_t step_base)
{
  // Returns: true if MIR was sent, false otherwise.

  WGlValuator& V = *mWGlValuator;

  GET_OR_RET_VAL(ZGlass, lens, *V.mCbackAlpha, false);

  if (V.DataOK() == false || V.GetConstVal())
    return false;

  ZMIR mir(lens);
  V.mDataMemberInfo->fSetMethod->ImprintMir(mir);
  if (get_enum())
  {
    // The next constant up or down, around the ends.
    const Long64_t now = (Long64_t) get_value();
    Long64_t lo = 0, hi = 0, up = 0, down = 0;
    bool first = true, has_up = false, has_down = false;
    TIter next(mEnum->GetConstants());
    while (TEnumConstant *c = (TEnumConstant*) next())
    {
      const Long64_t v = c->GetValue();
      if (first) { lo = hi = v; first = false; }
      if (v < lo) lo = v;
      if (v > hi) hi = v;
      if (v > now && ( ! has_up   || v < up))   { up = v;   has_up   = true; }
      if (v < now && ( ! has_down || v > down)) { down = v; has_down = true; }
    }
    if (first) return false;
    const Long64_t val = step_base > 0 ? (has_up ? up : lo) : (has_down ? down : hi);
    mir << (Int_t) val;
    fImg->fEye->Send(mir);
    return true;
  }
  Double_t      val  = step_base*V.mStepA;
  if (V.mStepB) val /= V.mStepB;
  val += get_value();
  if (val > V.mMax) val = V.mMax;
  if (val < V.mMin) val = V.mMin;
  GledNS::stream_value(mir, V.mDataMember->GetDataType()->GetType(), val);
  fImg->fEye->Send(mir);

  return true;
}

/**************************************************************************/

void WGlValuator_GL_Rnr::Draw(RnrDriver* rd)
{
  obtain_rnrmod(rd, mFontRMS);
  obtain_rnrmod(rd, mFrameRMS);

  FTFont *txf = ((ZRlFont_GL_Rnr*)mFontRMS.rnr())->GetFont();
  WGlFrameStyle_GL_Rnr &FSR = *(WGlFrameStyle_GL_Rnr*)mFrameRMS.rnr();

  WGlValuator& V = *mWGlValuator;
  FSR.FullRender(txf, label(), V.mDx, V.mDy, bBelowMouse);
}

TString WGlValuator_GL_Rnr::label()
{
  WGlValuator& V = *mWGlValuator;

  TString label("<no-set>");
  if (V.DataOK())
  {
    if (get_enum())
    {
      const TString n = enum_name((Long64_t) get_value());
      label = V.mFormat.Contains("%s") ? TString(GForm(V.GetFormat(), n.Data())) : n;
    }
    else
    {
      label = GForm(V.GetFormat(), get_value());
    }
  }
  return label;
}

bool WGlValuator_GL_Rnr::Fabricate(RnrDriver* rd)
{
  obtain_rnrmod(rd, mFontRMS);
  obtain_rnrmod(rd, mFrameRMS);

  FTGLSdfFont *f = ((ZRlFont_GL_Rnr*)mFontRMS.rnr())->GetSdfFont();
  if ( ! f) return false;
  WGlFrameStyle_GL_Rnr &FSR = *(WGlFrameStyle_GL_Rnr*)mFrameRMS.rnr();

  WGlValuator& V = *mWGlValuator;
  if ( ! FSR.FabricateLabel(mLabel, rd, f, *(ZRlFont*)mFontRMS.lens(), mFontRMS.fTringTS, label(), V.mDx, V.mDy,
                            bBelowMouse))
    return false;
  std::vector<Renderable> parts;
  FSR.AddLabel(mLabel, this, 0, ZTrans(), parts);
  return WGlFrameStyle_GL_Rnr::SubmitParts(rd, parts);
}

/**************************************************************************/

int WGlValuator_GL_Rnr::Handle(RnrDriver* rd, Fl_Event& ev)
{
  if (ev.fEvent == FL_LEAVE) {
    bBelowMouse = false;
    Redraw(rd);
    return 1;
  }

  if (ev.fEvent == FL_ENTER) {
    bBelowMouse = true;
    Redraw(rd);
    return 1;
  }

  // An enum steps on a press, as a button sends, the right button back; it
  // stays put while the pointer or the laser drags.
  if (mWGlValuator->DataOK() && get_enum()) {
    if (ev.fEvent == FL_PUSH) {
      send_value(ev.fButton == FL_RIGHT_MOUSE ? -1 : 1);
      return 1;
    }
    if (ev.fEvent == FL_DRAG || ev.fEvent == FL_RELEASE)
      return 1;
  }

  if (ev.fEvent == FL_PUSH) {
    switch (ev.fButton)
    {
      case FL_LEFT_MOUSE:   mButtFac = 1;   break;
      case FL_MIDDLE_MOUSE: mButtFac = 10;  break;
      case FL_RIGHT_MOUSE:  mButtFac = 100; break;
    }
    mX = ev.fX; mY = ev.fY;
    // printf("push at %d %d\n", mX, mY);
    return 1;
  }

  if (ev.fEvent == FL_DRAG) {
    Int_t dx = (ev.fX - mX) / 4;
    // printf("drag at %d %d; x=%d, d=%d\n", ev.fX, ev.fX, mX, dx);
    if (dx != 0)
    {
      send_value(dx*mButtFac);
      mX = ev.fX;
    }
    return 1;
  }
  /*
    if(ev.fEvent == FL_RELEASE) {
    bBelowMouse = true;
    Redraw(rd);
    return 1;
    }
  */
  if (ev.fEvent == FL_MOUSEWHEEL) {
    if(ev.fDY) {
      Double_t step = -ev.fDY;
      if (ev.fState & FL_SHIFT) {
        step *= 10;
        if (ev.fState & FL_CTRL)
          step *= 10;
      }
      send_value(step);
    }
    return 1;
  }

  return 0;
}
