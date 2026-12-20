// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ScreenText_GL_Rnr.h"
#include <Rnr/GL/GLTextNS.h>
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <RnrBase/RnrDriver.h>
#include <GL/glew.h>

#include <TMath.h>

#include "FTGL.h"

using namespace gled;


/**************************************************************************/

void ScreenText_GL_Rnr::_init()
{}

/**************************************************************************/

//void ScreenText_GL_Rnr::PreDraw(RnrDriver* rd)
//{}

void ScreenText_GL_Rnr::Draw(RnrDriver* rd)
{
  ScreenText& T = *mScreenText;
  GLTextNS::RnrTextAt(rd, T.RefText(), T.mX, T.mY, T.mZ, T.PtrFgCol(), T.PtrBgCol());
}

//void ScreenText_GL_Rnr::PostDraw(RnrDriver* rd)
//{}

bool ScreenText_GL_Rnr::Fabricate(RnrDriver* rd)
{
  RNRDRIVER_GET_RNRMOD_BOTH(font, rd, ZRlFont);
  FTGLSdfFont *f = font_rnr->GetSdfFont();
  if ( ! f) return false;
  ScreenText &T = *mScreenText;
  GLTextNS::SdfText &S = mSdf;

  const GLTextNS::SdfText::Visit_e v = S.Visit(rd, GLTextNS::SdfKey(f, font->fTringTS, T.mText, T.mFgCol, T.mBgCol));
  if (v == GLTextNS::SdfText::V_Refuse) return false;
  if (v == GLTextNS::SdfText::V_Remake)
  {
    // As GLTextNS::RnrTextAt, whose colours are not faded: a colour per vertex.
    S.fGlyphs.Begin(false, true);
    S.fWidth = S.fGlyphs.Add(f, T.mText, 0, 0, 0, 1, T.mFgCol);
    // A glyph's field is not made yet, so the text draws the old way until the producer's notice brings a render.
    if ( ! S.fGlyphs.bComplete) return false;
    S.fBox[0].emplace("ScreenText back");
    GLTextNS::BoxMesh(*S.fBox[0], -1, f->Descender(), S.fWidth + 1, f->Ascender(), 0, false, false, &T.mBgCol);
  }
  if ( ! S.fGlyphs.Prepare(f, *font_lens, T.mFgCol)) return false;

  // As GLTextNS::RnrTextAt: x from the left, or from the right when negative; a row from the top, or from the bottom
  // when negative; the face size scaled to the font's size at its ascender.
  const Float_t ascent = f->Ascender(), descent = - f->Descender(), h_box = ascent + descent;
  const Float_t scale  = Float_t(font_lens->GetSize()) / ascent;
  Int_t x = T.mX, y;
  if (x < 0) x = rd->GetWidth() - TMath::Nint(S.fWidth * scale) + x;
  if (T.mY < 0)
    y = TMath::Nint((-(1 + T.mY) * h_box + descent) * scale);
  else
    y = TMath::Nint(rd->GetHeight() - (T.mY * h_box + ascent) * scale);

  typedef Renderable R;
  std::vector<R> parts;
  parts.reserve(1 + S.fGlyphs.fPages.size());
  auto part = [&](const REveRenderData* mesh, Int_t offset) -> R&
  {
    R &r = parts.emplace_back(mesh, R::K_LitTriangles, this);
    r.fMeshStamp     = S.fGlyphs.fStamp;
    r.fPlace         = R::P_Pixels;
    r.fBlend         = R::B_Alpha;
    r.fPolygonOffset = offset;
    r.fLocal.SetPos(x, y, T.mZ);
    r.fLocal.Scale(scale, scale, 1);
    return r;
  };
  part(&*S.fBox[0], -1);
  for (Int_t i = 0; i < (Int_t) S.fGlyphs.fPages.size(); ++i) S.fGlyphs.Fill(i, part(0, -2));
  std::vector<R*> ptrs;
  for (R &r : parts) ptrs.push_back(&r);
  return rd->SubmitRenderables(ptrs.data(), ptrs.size());
}
