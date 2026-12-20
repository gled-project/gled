// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Text_GL_Rnr.h"
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <Rnr/GL/GLRnrDriver.h>

#include <Rnr/GL/GLTextNS.h>

#include <GL/glew.h>

#include "FTGL.h"

using namespace gled;


#define PARENT ZNode_GL_Rnr

/**************************************************************************/

void Text_GL_Rnr::_init()
{}

/**************************************************************************/

void Text_GL_Rnr::Draw(RnrDriver* rd)
{
  obtain_rnrmod(rd, mFontRMS);
  PARENT::Draw(rd);
}

void Text_GL_Rnr::Render(RnrDriver* rd)
{
  FTFont *txf = ((ZRlFont_GL_Rnr*)mFontRMS.rnr())->GetFont();

  glPushAttrib(GL_COLOR_BUFFER_BIT | GL_ENABLE_BIT | GL_POLYGON_BIT);

  glNormal3f(0, 0, 1);

  glPolygonMode(GL_FRONT, GL_FILL);
  if(mText->bFillBack) {
    glPolygonMode(GL_BACK, GL_FILL);
  }

  if(mText->bAlpha) {
    glAlphaFunc(GL_GEQUAL, 0.0625);
    glEnable(GL_ALPHA_TEST);
  } else {
    glDisable(GL_ALPHA_TEST);
  }
  if(mText->bBlend) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  } else {
    glDisable(GL_BLEND);
  }

  float width, ascent, descent;
  width = GLTextNS::MeasureWidth(txf, mText->mText, ascent, descent);
  if (mText->bAbsSize) {
    ascent  =   txf->Ascender();
    descent = - txf->Descender();
  }
  int   h_box = ascent + descent;
  float scale = 1.0/h_box;

  glPushMatrix();
  if(mText->bCenter) {
    glTranslatef(-width/2.0*scale, 0, 0);
  }

  Float_t poly_offa = 0;

  if(mText->bBackPoly || mText->bFramePoly) {

    float x0 = -mText->mXBorder;
    float x1 = (float)width/h_box + mText->mXBorder;
    float y0 = -mText->mYBorder   - float(descent)/(h_box);
    float y1 =  mText->mYBorder   + float(ascent)/(h_box);

    if(mText->bFramePoly) {
      rd->GL()->Color(mText->mFrameCol);
      Float_t w = mText->mFrameW;
      glBegin(GL_QUADS);
      glVertex2f(x0-w, y0-w);  glVertex2f(x1+w, y0-w);
      glVertex2f(x1+w, y1+w);  glVertex2f(x0-w, y1+w);
      glEnd();
      poly_offa -= 1;
    }

    if(poly_offa != 0) {
      glEnable(GL_POLYGON_OFFSET_FILL);
      glPolygonOffset(poly_offa, poly_offa);
    }

    if(mText->bBackPoly) {
      rd->GL()->Color(mText->mBGCol);
      glBegin(GL_QUADS);
      glVertex2f(x0, y0);  glVertex2f(x1, y0);
      glVertex2f(x1, y1);  glVertex2f(x0, y1);
      glEnd();
      poly_offa -= 1;
    }
  }

  if(poly_offa != 0) {
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(poly_offa, poly_offa);
  }

  rd->GL()->Color(mText->mFGCol);
  glScalef(scale, scale, 1);
  glEnable(GL_TEXTURE_2D);
  txf->Render(mText->mText);
  glPopMatrix();

  glPopAttrib();
}

/**************************************************************************/

bool Text_GL_Rnr::make_sdf(RnrDriver* rd, FTGLSdfFont* font, TimeStamp_t tring)
{
  Text &T = *mText;
  GLTextNS::SdfText &S = mSdf;
  const GLTextNS::SdfText::Visit_e v =
    S.Visit(rd, GLTextNS::SdfKey(font, tring, T.mText, T.mXBorder, T.mYBorder, T.mFrameW));
  if (v != GLTextNS::SdfText::V_Remake) return v == GLTextNS::SdfText::V_Keep;

  // As Render: a unit per line height, the height cut to whole units of the face size.
  const Float_t ascent = font->Ascender(), descent = - font->Descender();
  const Int_t   h_box  = ascent + descent;
  const Float_t scale  = 1.0 / h_box;
  S.fGlyphs.Begin(true, false);
  S.fWidth = scale * S.fGlyphs.Add(font, T.mText, 0, 0, 0, scale, ZColor(1, 1, 1, 1));
  // A glyph's field is not made yet, so the text draws the old way until the producer's notice brings a render.
  if ( ! S.fGlyphs.bComplete) return false;
  const Float_t x0 = -T.mXBorder, x1 = S.fWidth + T.mXBorder;
  const Float_t y0 = -T.mYBorder - descent * scale, y1 = T.mYBorder + ascent * scale, w = T.mFrameW;
  S.fBox[0].emplace("Text frame");
  GLTextNS::BoxMesh(*S.fBox[0], x0 - w, y0 - w, x1 + w, y1 + w, 0, false, true, 0);
  S.fBox[1].emplace("Text back");
  GLTextNS::BoxMesh(*S.fBox[1], x0, y0, x1, y1, 0, false, true, 0);
  return true;
}

bool Text_GL_Rnr::Fabricate(RnrDriver* rd)
{
  RnrMod         *rm   = rd->GetRnrMod(ZRlFont::FID());
  ZRlFont_GL_Rnr *fr   = (ZRlFont_GL_Rnr*) rm->fRnr;
  FTGLSdfFont    *font = fr->GetSdfFont();
  if ( ! font || ! make_sdf(rd, font, rm->fTringTS)) return false;
  Text &T = *mText;
  GLTextNS::SdfText &S = mSdf;
  if ( ! S.fGlyphs.Prepare(font, *(ZRlFont*) rm->fLens, T.mFGCol)) return false;

  typedef Renderable R;
  std::vector<R>  parts;
  parts.reserve(2 + S.fGlyphs.fPages.size());
  // As Render: the frame, the back above it and the glyphs above that, by polygon offsets.
  Int_t offset = 0;
  auto part = [&](const REveRenderData* mesh, const ZColor& col, R::Blend_e blend) -> R&
  {
    R &r = parts.emplace_back(mesh, R::K_LitTriangles, this);
    r.fMeshStamp     = S.fGlyphs.fStamp;
    r.fColor         = col;
    r.fBlend         = blend;
    r.fPolygonOffset = offset;
    // Front faces filled, as Render forces; the back faces filled with bFillBack, else not drawn.
    r.bOpen          = true;
    r.bFilled        = true;
    r.fCull          = T.bFillBack ? R::C_RenderState : R::C_Back;
    if (T.bCenter) r.fLocal.SetPos(-0.5 * S.fWidth, 0, 0);
    return r;
  };
  const R::Blend_e box_blend = T.bBlend ? R::B_Alpha : R::B_Off;
  if (T.bFramePoly)
  {
    part(&*S.fBox[0], T.mFrameCol, box_blend);
    --offset;
  }
  if (T.bBackPoly)
  {
    part(&*S.fBox[1], T.mBGCol, box_blend);
    --offset;
  }
  // The glyphs blend by their alpha, as FTGL's texture font does.
  for (Int_t i = 0; i < (Int_t) S.fGlyphs.fPages.size(); ++i)
    S.fGlyphs.Fill(i, part(0, T.mFGCol, R::B_Alpha));
  if (parts.empty()) return true;
  std::vector<R*> ptrs;
  for (R &r : parts) ptrs.push_back(&r);
  return rd->SubmitRenderables(ptrs.data(), ptrs.size());
}
