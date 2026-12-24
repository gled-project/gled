// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PupilInfo_GL_Rnr.h"
#include "ZRlFont_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/GLTextNS.h>
#include <GL/glew.h>

#include <Gled/Gled.h>

#include <TMath.h>

#include <typeinfo>

#include "FTGL.h"

using namespace gled;


namespace
{
  ZRlFont*        def_font = 0;
  ZRlFont_GL_Rnr* def_font_rnr = 0;
  RnrMod          font_rnrmod;
}

void PupilInfo_GL_Rnr::_init()
{
  static const Exc_t _eh("PupilInfo_GL_Rnr::_init ");

  if(def_font == 0) {
    def_font = new ZRlFont();
    def_font_rnr = new ZRlFont_GL_Rnr(def_font);
    if(def_font_rnr->LoadFont() == false) {
      throw(_eh + "default font not found.");
    }
    font_rnrmod.fLens = def_font;
    font_rnrmod.fRnr  = def_font_rnr;
  }
}

//==============================================================================

void PupilInfo_GL_Rnr::InitRendering(RnrDriver* rd)
{
  // Virtual method called before rendering starts.
  // GL is already initialized and camera is set-up.
  // Thus this is a good place to extract values from RnrDriver.

  // Extract camera params and copy them to the other side.

  PupilInfo& PI = * mPupilInfo;
  PI.mRnrCamFix  = rd->GetCamFixTrans();
  PI.mRnrScreenW = rd->GetWidth();
  PI.mRnrScreenH = rd->GetHeight();
}

//==============================================================================

int PupilInfo_GL_Rnr::Handle(RnrDriver* rd, Fl_Event& ev)
{
  // Handle event -- just copy some data over to the other side.
  // Always return 0 so that the event will be processed further.

  PupilInfo& PI = * mPupilInfo;

  PI.mMouseX      = rd->GL()->GetMouseX();
  PI.mMouseY      = rd->GL()->GetMouseY();
  PI.mMouseDragDX = rd->GL()->GetMDragDX();
  PI.mMouseDragDY = rd->GL()->GetMDragDY();
  PI.mMouseRayPos = rd->GL()->RefMouseRayPos();
  PI.mMouseRayDir = rd->GL()->RefMouseRayDir();

  return 0;
}

//==============================================================================

void PupilInfo_GL_Rnr::PreDraw(RnrDriver* rd)
{
  rd->CleanUpRnrModDefaults();
  // Default font
  rd->SetDefRnrMod(ZRlFont::FID(), &font_rnrmod);
  // Default node markup: name-rendering on/off
  rd->GL()->SetMarkupNodes(mPupilInfo->GetRnrNames());
}

void PupilInfo_GL_Rnr::Draw(RnrDriver* rd)
{}

bool PupilInfo_GL_Rnr::Fabricate(RnrDriver* rd)
{
  if (typeid(*this) != typeid(PupilInfo_GL_Rnr)) return ZGlass_GL_Rnr::Fabricate(rd);
  return true;
}

void PupilInfo_GL_Rnr::PostDraw(RnrDriver* rd)
{
  // Reset def font for overlay rendering.
  rd->SetDefRnrMod(ZRlFont::FID(), &font_rnrmod);
}

//==============================================================================

bool PupilInfo_GL_Rnr::FabricateFakeOverlay(RnrDriver* rd, const FakeOverlay& fo)
{
  typedef REveRenderData RD;
  typedef Renderable     R;

  RNRDRIVER_GET_RNRMOD_BOTH(font, rd, ZRlFont);
  FTGLSdfFont *f = font_rnr->GetSdfFont();
  if ( ! f) return false;
  GLTextNS::SdfText &S = mFakeText;

  // Places the rows as GLTextNS::RnrTextAt does: x from the left, or from the right when negative, and a row from the
  // top, or from the bottom when negative. The scale makes the ascender as high as the font's size.
  const Float_t ascent = f->Ascender(), descent = - f->Descender(), h_box = ascent + descent;
  const Float_t scale  = Float_t(font_lens->GetSize()) / ascent;
  ULong64_t key = GLTextNS::SdfKey(f, font->fTringTS, rd->GetWidth(), rd->GetHeight(), fo.fTextColor);
  for (const FakeOverlay::Row &r : fo.fRows)
    key = GLTextNS::SdfHash(GLTextNS::SdfHash(GLTextNS::SdfHash(key, r.fText), r.fX), r.fRow);
  const GLTextNS::SdfText::Visit_e v = S.Visit(rd, key);
  if (v == GLTextNS::SdfText::V_Refuse) return false;
  if (v == GLTextNS::SdfText::V_Remake)
  {
    S.fGlyphs.Begin(false, true);
    for (const FakeOverlay::Row &r : fo.fRows)
    {
      Int_t x = r.fX, y;
      if (x < 0) x = rd->GetWidth() - TMath::Nint(f->Advance(r.fText) * scale) + x;
      if (r.fRow < 0)
        y = TMath::Nint((-(1 + r.fRow) * h_box + descent) * scale);
      else
        y = TMath::Nint(rd->GetHeight() - (r.fRow * h_box + ascent) * scale);
      S.fGlyphs.Add(f, r.fText, x, y, 1e-3, scale, fo.fTextColor);
    }
    // When a glyph's field is not made yet, the fake overlay draws the old way until the producer's notice brings a
    // render.
    if ( ! S.fGlyphs.bComplete) return false;
  }
  if ( ! fo.fRows.empty() && ! S.fGlyphs.Prepare(f, *font_lens, fo.fTextColor)) return false;

  // Makes the crosshair and the pointer as Pupil's old way draws them, where a unit is half the window's width in both
  // directions.
  mFakeStamp = NewMeshStamp();
  const Float_t u = 0.5f * rd->GetWidth(), cx = u, cy = 0.5f * rd->GetHeight();
  auto lines = [](std::optional<RD>& o, const char* name, std::initializer_list<Float_t> xy, bool loop)
  {
    RD &m = o.emplace(name);
    RD::Entry &pos = m.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &idx = m.NewEntry("idx", RD::EType::kU32, 1).Role(RD::ERole::kIndex)
                      .Prim(loop ? RD::EPrim::kLineLoop : RD::EPrim::kLines);
    UInt_t n = 0;
    for (const Float_t *p = xy.begin(); p + 1 < xy.end(); p += 2)
    {
      pos.Push(p[0], p[1], 0.0f);
      idx.Push(n++);
    }
  };
  std::vector<R> parts;
  parts.reserve(2 + S.fGlyphs.fPages.size());
  auto part = [&](const RD* mesh, TimeStamp_t stamp) -> R&
  {
    R &r = parts.emplace_back(mesh, R::K_LitTriangles, this);
    r.fMeshStamp = stamp;
    r.fPlace     = R::P_Pixels;
    return r;
  };
  if (fo.fCross > 0)
  {
    const Float_t l = fo.fCross * u;
    lines(mFakeCross, "Fake overlay crosshair", { cx + l, cy, cx + l/3, cy, cx - l/3, cy, cx - l, cy,
                                                  cx, cy + l, cx, cy + l/3, cx, cy - l/3, cx, cy - l }, false);
    R &r = part(&*mFakeCross, mFakeStamp);
    r.fColor     = ZColor(1, 0, 0);
    r.fLineWidth = 1;
  }
  if (fo.fPointer > 0)
  {
    const Float_t m = fo.fPointer * u, x = fo.fPointerX, y = fo.fPointerY;
    lines(mFakePointer, "Fake overlay pointer", { x, y, x + 0.7f*m, y - m, x + m, y - m, x + m, y - 0.7f*m }, true);
    part(&*mFakePointer, mFakeStamp).fColor = ZColor(0, 0.5, 0.8);
  }
  // RnrTextAt fills front faces; without depth test the render state's back faces in line mode would make the glyphs
  // fall back.
  for (Int_t i = 0; i < (Int_t) S.fGlyphs.fPages.size(); ++i)
  {
    R &r = part(0, 0);
    S.fGlyphs.Fill(i, r);
    r.fBlend  = R::B_Alpha;
    r.bFilled = true;
  }
  if (parts.empty()) return true;
  std::vector<R*> ptrs;
  for (R &r : parts) ptrs.push_back(&r);
  return rd->SubmitRenderables(ptrs.data(), ptrs.size());
}
