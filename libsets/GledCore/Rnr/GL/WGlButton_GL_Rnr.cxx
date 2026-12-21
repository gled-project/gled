// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WGlButton_GL_Rnr.h"

#include <RnrBase/Fl_Event_Enums.h>
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <Rnr/GL/WGlFrameStyle_GL_Rnr.h>

#include <Stones/ZMIR.h>
#include <Eye/Eye.h>

#include <GL/glew.h>

#include <memory>

using namespace gled;


/**************************************************************************/

void WGlButton_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing except the node markup, which flushes first.
  bBatchSafe = true;
  bBelowMouse = false;
}

// direct connect to bool data-member, for light button:
// dm=foo->Class()->GetDataMember("bAlpha")
// *(Bool_t*)((char* foo) + dm->GetOffset())


/**************************************************************************/

void WGlButton_GL_Rnr::Draw(RnrDriver* rd)
{
  obtain_rnrmod(rd, mFontRMS);
  obtain_rnrmod(rd, mFrameRMS);

  FTFont *txf = ((ZRlFont_GL_Rnr*)mFontRMS.rnr())->GetFont();
  WGlFrameStyle_GL_Rnr &FSR = *(WGlFrameStyle_GL_Rnr*)mFrameRMS.rnr();

  WGlButton& B = *mWGlButton;
  FSR.FullRender(txf, B.RefName(), B.mDx, B.mDy, bBelowMouse);
}

bool WGlButton_GL_Rnr::Fabricate(RnrDriver* rd)
{
  obtain_rnrmod(rd, mFontRMS);
  obtain_rnrmod(rd, mFrameRMS);

  FTGLSdfFont *f = ((ZRlFont_GL_Rnr*)mFontRMS.rnr())->GetSdfFont();
  if ( ! f) return false;
  WGlFrameStyle_GL_Rnr &FSR = *(WGlFrameStyle_GL_Rnr*)mFrameRMS.rnr();

  WGlButton& B = *mWGlButton;
  if ( ! FSR.FabricateLabel(mLabel, rd, f, *(ZRlFont*)mFontRMS.lens(), mFontRMS.fTringTS, B.RefName(), B.mDx, B.mDy,
                            bBelowMouse))
    return false;
  std::vector<Renderable> parts;
  FSR.AddLabel(mLabel, this, 0, ZTrans(), parts);
  return WGlFrameStyle_GL_Rnr::SubmitParts(rd, parts);
}

/**************************************************************************/

int WGlButton_GL_Rnr::Handle(RnrDriver* rd, Fl_Event& ev)
{
  WGlButton& B = *mWGlButton;

  if(ev.fEvent == FL_LEAVE) {
    bBelowMouse = false;
    Redraw(rd);
    return 1;
  }

  if(ev.fEvent == FL_ENTER) {
    bBelowMouse = true;
    Redraw(rd);
    return 1;
  }

  if(ev.fEvent == FL_PUSH && ev.fButton == FL_LEFT_MOUSE) {
    std::unique_ptr<ZMIR> mir(B.MakeCbackMir());
    if(! mir) return 0;
    fImg->fEye->Send(*mir);

    bBelowMouse = false;
    Redraw(rd);
    return 1;
  }
  if(ev.fEvent == FL_RELEASE) {
    bBelowMouse = true;
    Redraw(rd);
    return 1;
  }

  return 0;
}
