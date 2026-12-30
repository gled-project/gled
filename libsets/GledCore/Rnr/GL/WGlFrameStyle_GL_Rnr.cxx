// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WGlFrameStyle_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>

#include <Rnr/GL/GLTextNS.h>
#include <Glasses/ZRlFont.h>

#include <GL/glew.h>

#include <TMath.h>

#include <algorithm>

#include "FTGL.h"

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

/**************************************************************************/

void WGlFrameStyle_GL_Rnr::_init()
{}

/**************************************************************************/

void WGlFrameStyle_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  update_tring_stamp(rd);
  rd->PushRnrMod(WGlFrameStyle::FID(), mRnrMod);
}

void WGlFrameStyle_GL_Rnr::Draw(RnrDriver* rd)
{
  update_tring_stamp(rd);
  rd->SetDefRnrMod(WGlFrameStyle::FID(), mRnrMod);
}

void WGlFrameStyle_GL_Rnr::PostDraw(RnrDriver* rd)
{
  rd->PopRnrMod(WGlFrameStyle::FID());
  PARENT::PostDraw(rd);
}

/**************************************************************************/

void WGlFrameStyle_GL_Rnr::BoxLimits(float& dx, float& dy,
                                     float&  x, float&  y, float& w, float& h)
{
  // Sets-up full-frame extent (dx, dy) and inner region limits (x,y,w,h).

  WGlFrameStyle& FS = *mWGlFrameStyle;
  if(dx == 0) dx = FS.mDefDx;
  if(dy == 0) dy = FS.mTextYSize + 2*FS.mYBorder;
  x = FS.mXBorder;
  y = FS.mYBorder;
  w = dx - 2*FS.mXBorder;
  h = dy - 2*FS.mYBorder;
}

void WGlFrameStyle_GL_Rnr::StudyText(FTFont *txf, const TString& label,
                                     float& scale,
                                     float& x, float& y, float& w, float& h)
{
  // Places text in the given box. Returns text-box and sets scale to
  // be used for text drawing.

  float width, ascent, descent;
  width = GLTextNS::MeasureWidth(txf, label, ascent, descent);
  StudyText(width, ascent, descent, scale, x, y, w, h);
}

void WGlFrameStyle_GL_Rnr::StudyText(float width, float ascent, float descent, float& scale,
                                     float& x, float& y, float& w, float& h)
{
  WGlFrameStyle& FS = *mWGlFrameStyle;

  float text_h  = FS.mTextYSize;
  bool  fullh_p = false;
  if(h < text_h) {
    text_h  = h;
    fullh_p = true;
  }
  float height   = ascent + descent;
        scale    = text_h / height;
  float scaled_w = width  * scale;
  bool  fullw_p  = false;
  if(scaled_w > w) {
    scaled_w = w;
    fullw_p  = true;
  }

  if(!fullw_p) {
    switch(FS.mHAlign) {
    case WGlFrameStyle::HA_Center: x += (w-scaled_w)/2; break;
    case WGlFrameStyle::HA_Right:  x += (w-scaled_w);   break;
    default: break;
    }
  }
  if(!fullh_p) {
    switch(FS.mVAlign) {
    case WGlFrameStyle::VA_Center: y += (h - text_h)/2; break;
    case WGlFrameStyle::VA_Top:    y += (h - text_h);   break;
    default: break;
    }
  }
  y += descent*scale;
  w = scaled_w;
  h = text_h;
}

/**************************************************************************/

void WGlFrameStyle_GL_Rnr::RenderTile(float dx, float dy, bool belowmouse,
                                      const ZColor* col)
{
   WGlFrameStyle& FS = *mWGlFrameStyle;
   if(FS.bDrawTile) {
     if(belowmouse) {
       glColor4fv(FS.mBelowMColor());
     } else {
       if(col) glColor4fv((*col)());
       else    glColor4fv(FS.mTileColor());
     }
     glBegin(GL_QUADS);
     glVertex2f(0, 0);   glVertex2f(dx, 0);
     glVertex2f(dx, dy); glVertex2f(0, dy);
     glEnd();
   }
}

void WGlFrameStyle_GL_Rnr::RenderFrame(float dx, float dy)
{
  WGlFrameStyle& FS = *mWGlFrameStyle;
   if(FS.bDrawFrame) {
     glColor4fv(FS.mFrameColor());
     if(FS.mFrameW) glLineWidth(FS.mFrameW);
     glBegin(GL_LINE_LOOP);
     glVertex2f(0, 0);   glVertex2f(dx, 0);
     glVertex2f(dx, dy); glVertex2f(0, dy);
     glEnd();
   }
}

void WGlFrameStyle_GL_Rnr::RenderText(FTFont *txf, const TString& label,
                                      float scale,
                                      float x, float y, float max_w)
{
  WGlFrameStyle& FS = *mWGlFrameStyle;

  glPushMatrix();
  glTranslatef(x, y, 0);

  glScalef(scale, scale, 1);
  glColor4fv(FS.mTextColor());
  GL_Capability_Switch texure_on(GL_TEXTURE_2D, true);

  float end_w = max_w / scale;
  txf->Render(label, end_w,  FS.mTextFadeW * end_w);

  glPopMatrix();
}

/**************************************************************************/

void WGlFrameStyle_GL_Rnr::FullRender(FTFont *txf, const TString& label,
                                      float dx, float dy, bool belowmouse)
{
  WGlFrameStyle& FS = *mWGlFrameStyle;

  glPushAttrib(GL_COLOR_BUFFER_BIT | GL_POLYGON_BIT);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

  float x, y, w, h, scale, xt, yt, wt, ht;
  BoxLimits(dx, dy, x, y, w, h);
  xt = x; yt = y; wt = w; ht = h;

  StudyText(txf, label, scale, xt, yt, wt, ht);
  if(FS.bMinTile && FS.mHAlign == WGlFrameStyle::HA_Left)
    dx -= (x + w) - (xt + wt);

  glNormal3f(0, 0, 1);

  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(2, 2);
  RenderTile(dx, dy, belowmouse);
  glDisable(GL_POLYGON_OFFSET_FILL);

  RenderFrame(dx, dy);

  RenderText(txf, label, scale, xt, yt, w);

  glPopAttrib();
}

/**************************************************************************/

void WGlFrameStyle_GL_Rnr::FullSymbolRender(FTFont *txf, const TString& label,
                                            float dx, float dy, bool belowmouse,
                                            const ZColor* back_col, const ZColor* sym_color)
{
  WGlFrameStyle& FS = *mWGlFrameStyle;

  glPushAttrib(GL_COLOR_BUFFER_BIT | GL_POLYGON_BIT);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

  float x, y, w, h, scale, xt, yt, wt, ht;
  BoxLimits(dx, dy, x, y, w, h);
  xt = x; yt = y; wt = w; ht = h;

  StudyText(txf, label, scale, xt, yt, wt, ht);
  if(FS.bMinTile && FS.mHAlign == WGlFrameStyle::HA_Left)
    dx -= (x + w) - (xt + wt);

  glNormal3f(0, 0, 1);
  glEnable(GL_POLYGON_OFFSET_FILL);

  glPolygonOffset(1, 1);
  RenderTile(dx, dy, belowmouse, back_col);

  RenderFrame(dx, dy);

  glPolygonOffset(-1, -1);
  if (label == "<" ) {
    render_triangle(1, dx, dy, sym_color);
  } else if (label == "<<" ) {
    render_triangle(2, dx, dy, sym_color);
  } else if (label == ">" ) {
    render_triangle(3, dx, dy, sym_color);
  } else if (label == ">>") {
    render_triangle(4, dx, dy, sym_color);
  } else {
    RenderText(txf, label, scale, xt, yt, w);
  }
  glDisable(GL_POLYGON_OFFSET_FILL);
  glPopAttrib();
}

/**************************************************************************/

void WGlFrameStyle_GL_Rnr::render_triangle(int id, float dx, float dy,
                                           const ZColor* col)
{
  glColor4fv((*col)());
  float xs = 0.25f*dx, ys = 0.25f*dy;

  glBegin(GL_TRIANGLES);
  switch (id)
  {
    case 1:
    {
      glVertex2f(xs*2.5, ys*3); glVertex2f(xs*1.5, ys*2); glVertex2f(xs*2.5, ys);
      break;
    }
    case 2:
    {
      glVertex2f(xs*2, ys*3); glVertex2f(xs, ys*2);   glVertex2f(xs*2, ys);
      glVertex2f(xs*3, ys*3); glVertex2f(xs*2, ys*2); glVertex2f(xs*3, ys);
      break;
    }
    case 3:
    {
      glVertex2f(xs*1.5, ys); glVertex2f(xs*2.5, ys*2); glVertex2f(xs*1.5, ys*3);
      break;
    }
    case 4:
    {
      glVertex2f(xs, ys);   glVertex2f(xs*2, ys*2); glVertex2f(xs, ys*3);
      glVertex2f(xs*2, ys); glVertex2f(xs*3, ys*2); glVertex2f(xs*2, ys*3);
      break;
    }
    default:
      break;
  }
  glEnd();
}

/**************************************************************************/
// A framed label as renderables
/**************************************************************************/

namespace
{
  // Returns the arrow that FullSymbolRender draws for a symbol label, or 0 for a label that draws as text.
  int arrow_id(const TString& label)
  {
    if (label == "<")  return 1;
    if (label == "<<") return 2;
    if (label == ">")  return 3;
    if (label == ">>") return 4;
    return 0;
  }

  // Makes render_triangle's triangles in the entries pos, nrm, col and idx of rd.
  void arrow_mesh(REveRenderData& rd, int id, float dx, float dy, const ZColor& col)
  {
    typedef REveRenderData RD;
    const float xs = 0.25f*dx, ys = 0.25f*dy;
    std::vector<float> xy;
    switch (id)
    {
      case 1: xy = { xs*2.5f, ys*3, xs*1.5f, ys*2, xs*2.5f, ys }; break;
      case 2: xy = { xs*2, ys*3, xs, ys*2, xs*2, ys,  xs*3, ys*3, xs*2, ys*2, xs*3, ys }; break;
      case 3: xy = { xs*1.5f, ys, xs*2.5f, ys*2, xs*1.5f, ys*3 }; break;
      case 4: xy = { xs, ys, xs*2, ys*2, xs, ys*3,  xs*2, ys, xs*3, ys*2, xs*2, ys*3 }; break;
      default: break;
    }
    RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &c   = rd.NewEntry("col", RD::EType::kU8, 4).Role(RD::ERole::kVertex);
    RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    auto byte = [](Float_t x) { return (UChar_t) TMath::Nint(255 * std::min(std::max(x, 0.0f), 1.0f)); };
    for (size_t i = 0; i < xy.size(); i += 2)
    {
      pos.Push(xy[i], xy[i + 1], 0.0f);
      nrm.Push(0.0f, 0.0f, 1.0f);
      c.PushRGBA(byte(col.r()), byte(col.g()), byte(col.b()), byte(col.a()));
    }
    for (UInt_t v = 0; v < xy.size() / 2; v += 3) idx.Push(v, v + 1, v + 2);
  }
}

bool WGlFrameStyle_GL_Rnr::FabricateLabel(Label& L, RnrDriver* rd, FTGLSdfFont* f, const ZRlFont& font_lens,
                                          ULong64_t font_key, const TString& label, float dx, float dy,
                                          bool symbol, const ZColor* col1, const ZColor* col2)
{
  WGlFrameStyle &FS = *mWGlFrameStyle;
  GLTextNS::SdfText &S = L.fSdf;

  const int     arrow = symbol && col2 ? arrow_id(label) : 0;
  const ZColor  c1 = col1 ? *col1 : ZColor(0, 0, 0, 0), c2 = col2 ? *col2 : ZColor(0, 0, 0, 0);
  const ULong64_t key = GLTextNS::SdfKey(font_key, f, mWGlFrameStyle, FS.GetTimeStamp(), label, dx, dy,
                                         symbol, col1 != 0, c1, col2 != 0, c2);
  const GLTextNS::SdfText::Visit_e v = S.Visit(rd, key);
  if (v == GLTextNS::SdfText::V_Refuse) return false;
  if (v == GLTextNS::SdfText::V_Remake)
  {
    // Lays the label out as FullRender and FullSymbolRender do.
    float x, y, w, h, scale, xt, yt, wt, ht;
    BoxLimits(dx, dy, x, y, w, h);
    xt = x; yt = y; wt = w; ht = h;
    StudyText(f->Advance(label), f->Ascender(), - f->Descender(), scale, xt, yt, wt, ht);
    if (FS.bMinTile && FS.mHAlign == WGlFrameStyle::HA_Left)
      dx -= (x + w) - (xt + wt);

    L.bSymbol = symbol;
    S.fGlyphs.Begin(true, true);
    if (arrow == 0)
    {
      // Fades the text out as RenderText's FTFont::Render(label, w_max, w_fade) does, in the units of the face size.
      const float end_w = w / scale;
      S.fWidth = S.fGlyphs.Add(f, label, xt, yt, 0, scale, FS.mTextColor, end_w, FS.mTextFadeW * end_w);
      // When a glyph's field is not made yet, the label draws the old way until the producer's notice brings a render.
      if ( ! S.fGlyphs.bComplete) return false;
    }
    S.fBox[0].reset();
    S.fBox[1].reset();
    L.fTileBelow.reset();
    L.fArrows.reset();
    if (FS.bDrawTile)
    {
      S.fBox[0].emplace("WGlFrameStyle tile");
      GLTextNS::BoxMesh(*S.fBox[0], 0, 0, dx, dy, 0, false, true, col1 ? col1 : &FS.mTileColor);
      L.fTileBelow.emplace("WGlFrameStyle tile below the mouse");
      GLTextNS::BoxMesh(*L.fTileBelow, 0, 0, dx, dy, 0, false, true, &FS.mBelowMColor);
    }
    if (FS.bDrawFrame)
    {
      S.fBox[1].emplace("WGlFrameStyle frame");
      GLTextNS::BoxMesh(*S.fBox[1], 0, 0, dx, dy, 0, true, true, &FS.mFrameColor);
    }
    if (arrow)
    {
      L.fArrows.emplace("WGlFrameStyle arrows");
      arrow_mesh(*L.fArrows, arrow, dx, dy, *col2);
    }
  }
  return S.fGlyphs.Prepare(f, font_lens, FS.mTextColor);
}

void WGlFrameStyle_GL_Rnr::AddLabel(const Label& L, A_Rnr* rnr, void* ud, const HTransD& local, bool belowmouse,
                                    std::vector<Renderable>& parts)
{
  // Blends as FullRender does: GL_ONE for the tile, frame and arrows, FTGL's blending for the glyphs. A polygon offset
  // puts the tile behind the frame and the text, and another puts FullSymbolRender's text and arrows before the frame.
  typedef Renderable R;
  const GLTextNS::SdfText &S = L.fSdf;
  auto part = [&](const REveRenderData* mesh, R::Blend_e blend, Int_t offset) -> R&
  {
    R &r = parts.emplace_back(mesh, R::K_LitTriangles, rnr, ud);
    r.fMeshStamp     = S.fGlyphs.fStamp;
    r.fLocal         = local;
    r.fBlend         = blend;
    r.fPolygonOffset = offset;
    return r;
  };
  const std::optional<REveRenderData> &tile = belowmouse ? L.fTileBelow : S.fBox[0];
  if (tile) part(&*tile, R::B_Premultiplied, L.bSymbol ? 1 : 2);
  if (S.fBox[1]) part(&*S.fBox[1], R::B_Premultiplied, 0).fLineWidth = mWGlFrameStyle->mFrameW;
  if (L.fArrows) part(&*L.fArrows, R::B_Premultiplied, -1);
  for (Int_t i = 0; i < (Int_t) S.fGlyphs.fPages.size(); ++i)
    S.fGlyphs.Fill(i, part(0, R::B_Alpha, L.bSymbol ? -1 : 0));
}

bool WGlFrameStyle_GL_Rnr::SubmitParts(RnrDriver* rd, std::vector<Renderable>& parts)
{
  if (parts.empty()) return true;
  std::vector<Renderable*> ptrs;
  ptrs.reserve(parts.size());
  for (Renderable &r : parts) ptrs.push_back(&r);
  return rd->SubmitRenderables(ptrs.data(), ptrs.size());
}
