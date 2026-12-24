// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PupilInfo_GL_RNR_H
#define GledCore_PupilInfo_GL_RNR_H

#include <Glasses/PupilInfo.h>
#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <Rnr/GL/GLTextNS.h>

#include <optional>
#include <vector>

namespace gled {

class PupilInfo_GL_Rnr : public ZGlass_GL_Rnr
{
private:
  void _init();

protected:
  PupilInfo    *mPupilInfo;

  // The fake overlay's meshes, made anew in each of its renders.
  std::optional<REveRenderData> mFakeCross, mFakePointer;
  TimeStamp_t       mFakeStamp = 0;
  GLTextNS::SdfText mFakeText;

public:
  // What the pupil's fake overlay shows. fCross and fPointer are PupilInfo's CHSize and MPSize, 0 for none, the
  // pointer's tip is in window pixels from the bottom left, and each row is placed as GLTextNS::RnrTextAt places it.
  struct FakeOverlay
  {
    struct Row { TString fText; Int_t fX, fRow; };

    Float_t          fCross = 0, fPointer = 0;
    Float_t          fPointerX = 0, fPointerY = 0;
    std::vector<Row> fRows;
    ZColor           fTextColor;
  };

  PupilInfo_GL_Rnr(PupilInfo* idol) : ZGlass_GL_Rnr(idol), mPupilInfo(idol)
  { _init();}

  virtual void InitRendering(RnrDriver* rd);

  virtual int  Handle(RnrDriver* rd, Fl_Event& ev);

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);
  // Draw is empty, so Fabricate returns true and the driver skips Draw. A derived renderer without a Fabricate of its
  // own draws by its Draw.
  virtual bool Fabricate(RnrDriver* rd);

  // Submits the fake overlay as renderables in pixels, with the text in distance fields of the font in scope. Returns
  // false when it submitted nothing and must draw the old way, as when a glyph's field is not made yet.
  bool FabricateFakeOverlay(RnrDriver* rd, const FakeOverlay& fo);

}; // endclass PupilInfo_GL_Rnr

} // endnamespace gled

#endif
