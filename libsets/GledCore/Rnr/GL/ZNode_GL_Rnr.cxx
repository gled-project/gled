// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZNode_GL_Rnr.h"
#include <Glasses/ZRlNodeMarkup.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/GLTextNS.h>
#include <Rnr/GL/RnrRecordScribe.h>
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <Ephra/Saturn.h>

#include <TMath.h>

#include <GL/glew.h>

#include <typeinfo>

#include "FTGL.h"

using namespace gled;

#define PARENT ZGlass_GL_Rnr

/**************************************************************************/

void ZNode_GL_Rnr::_init()
{
  mPMSE.fNode = mNode;
  mExDOM = 0;
  mLabel = 0;
  mLabelCorner[0] = mLabelCorner[1] = 0;
}

ZNode_GL_Rnr::~ZNode_GL_Rnr()
{
  delete mLabel;
}

/**************************************************************************/
// Basic GL Drawing
/**************************************************************************/
// Be reasonable when redefining Pre/Post Draw in derived classes

void ZNode_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);

  PMSEntry& prev_pmse = rd->TopPM();
  Float_t dom = 0;
  if(mNode->bUseOM && prev_pmse.fNode && prev_pmse.fNode->bUseOM) {
    dom = mNode->mOM - prev_pmse.fNode->mOM;
  }

  // A node the headset rides is drawn with the transform the pupil read at the start of the frame.
  // Setting mStampTrans to 0 makes the next render outside that frame read mTrans again.
  const HTransD* ridden = rd->RiddenTrans(mNode);
  if(ridden || mNode->mStampReqTrans > mStampTrans || dom != mExDOM) {
    mPMSE.fLocal = ridden ? *ridden : mNode->mTrans;
    bNormP = false;
    if(mNode->bUseScale) {
      mPMSE.fLocal.Scale(mNode->mSx, mNode->mSy, mNode->mSz);
      bNormP = true;
    }
    if(dom != 0) {
      const Double_t s = TMath::Power(10, dom);
      mPMSE.fLocal.Scale(s, s, s);
      bNormP = true;
    }
    mExDOM = dom;
    mStampTrans  = ridden ? 0 : mNode->mTimeStamp;
  }
  if (RnrRecord::Scribe *s = rd->GL()->GetScribe()) s->Drew(mNode, mPMSE.fLocal);
  glPushMatrix();
  glMultMatrixd(mPMSE.fLocal.Array());
  if(bNormP) {
    bNormWasOffP = !glIsEnabled(GL_NORMALIZE);
    if(bNormWasOffP) glEnable(GL_NORMALIZE);
  }

  mPMSE.bTo = false; mPMSE.bFrom = false; // Could be optimized if rnr and pmse separated.
  rd->PushPM(mPMSE);
}

void ZNode_GL_Rnr::PostDraw(RnrDriver* rd)
{
  if(rd->GL()->GetMarkupNodes() == true) {
    RNRDRIVER_GET_RNRMOD_LENS(nrc, rd, ZRlNodeMarkup);
    const bool label = nrc_lens->GetRnrNames() && bSuppressNameLabel == false && mNode->mName != "";
    const bool taken = label && rd->IsFabricating() && fabricate_label(rd, mNode->GetName());
    // What draws the old way flushes first.
    if ((label && ! taken) || nrc_lens->GetRnrAxes())
    {
      rd->FlushBatch();
      rd->NoteOldDraw();
    }
    GL_Capability_Switch light_off(GL_LIGHTING, 0);

    if(label && ! taken)
      {
        TString name( mNode->GetName() );
        GLTextNS::RnrTextBar(rd, name);
      }
    if(nrc_lens->GetRnrAxes()) {
      Float_t w = nrc_lens->GetAxeWidth(), wold,
              l = nrc_lens->GetAxeLength();
      if(w != 0) {
        glGetFloatv(GL_LINE_WIDTH, &wold);
        glLineWidth(w);
      }
      glBegin(GL_LINES);
      glColor3f(1,0,0); glVertex3f(0,0,0); glVertex3f(l,0,0);
      glColor3f(0,1,0); glVertex3f(0,0,0); glVertex3f(0,l,0);
      glColor3f(0,0,1); glVertex3f(0,0,0); glVertex3f(0,0,l);
      glEnd();
      if(w != 0) {
        glLineWidth(wold);
      }
    }
  }

  rd->PopPM();
  if(bNormP && bNormWasOffP) glDisable(GL_NORMALIZE);
  glPopMatrix();
  PARENT::PostDraw(rd);
}

bool ZNode_GL_Rnr::Fabricate(RnrDriver* rd)
{
  if (typeid(*this) != typeid(ZNode_GL_Rnr)) return PARENT::Fabricate(rd);
  return true;
}


bool ZNode_GL_Rnr::fabricate_label(RnrDriver* rd, const TString& name)
{
  RNRDRIVER_GET_RNRMOD_LENS(nrc, rd, ZRlNodeMarkup);
  RNRDRIVER_GET_RNRMOD_BOTH(font, rd, ZRlFont);
  FTGLSdfFont *f = font_rnr->GetSdfFont();
  if ( ! f) return false;
  if ( ! mLabel) mLabel = new GLTextNS::SdfText;
  GLTextNS::SdfText &L = *mLabel;

  // The markup's stamp moves when its tile position or its colours change.
  const GLTextNS::SdfText::Visit_e v =
    L.Visit(rd, GLTextNS::SdfKey(f, font->fTringTS, nrc_lens, nrc_lens->GetTimeStamp(), name));
  if (v == GLTextNS::SdfText::V_Refuse) return false;
  if (v == GLTextNS::SdfText::V_Remake)
  {
    // As GLTextNS::RnrTextBar with its default box: lines left aligned, the margins in units of the face size, the
    // corner placed by halves of the unscaled box.
    const GLTextNS::BoxSpecs bs;
    lStr_t lines;
    GledNS::split_string(name, lines, '\n');
    const Float_t ascent = f->Ascender(), descent = - f->Descender(), interline = ascent + descent + bs.lineskip;
    const Float_t scale  = Float_t(font_lens->GetSize()) / ascent;
    Float_t max_width = 0;
    for (const TString &l : lines) max_width = std::max(max_width, f->Advance(l));
    const Float_t height = lines.size() * interline + bs.tm + descent + bs.bm, width = max_width + bs.lm + bs.rm;
    const Float_t halfw = width / 2, halfh = height / 2;
    mLabelCorner[0] = -halfw;
    mLabelCorner[1] = halfh;
    const TString &pos = nrc_lens->RefTilePos();
    for (Ssiz_t i = 0; i < pos.Length(); ++i)
    {
      switch (pos(i))
      {
        case 'l': case 'L': mLabelCorner[0] += halfw; break;
        case 'r': case 'R': mLabelCorner[0] -= halfw; break;
        case 't': case 'T': mLabelCorner[1] -= halfh; break;
        case 'b': case 'B': mLabelCorner[1] += halfh; break;
      }
    }
    // The text and the frame a millionth of the depth before the tile, as RnrTextBar translates them.
    L.fGlyphs.Begin(false, true);
    Float_t y = -(bs.tm + descent + ascent);
    for (const TString &l : lines)
    {
      L.fGlyphs.Add(f, l, scale * bs.lm, scale * y, -1e-6, scale, nrc_lens->RefTextCol());
      y -= interline;
    }
    // A glyph's field is not made yet, so the label draws the old way until the producer's notice brings a render.
    if ( ! L.fGlyphs.bComplete) return false;
    // The tile in fBox[0] and the frame in fBox[1], of whole units, as RnrTextBar draws them by glVertex2i.
    const Int_t w = width, h = height;
    L.fBox[0].emplace("Label tile");
    GLTextNS::BoxMesh(*L.fBox[0], 0, -scale * h, scale * w, 0, 0, false, false, &nrc_lens->RefTileCol());
    L.fBox[1].emplace("Label frame");
    GLTextNS::BoxMesh(*L.fBox[1], 0, -scale * h, scale * w, 0, -1e-6, true, false, &nrc_lens->RefTextCol());
  }
  if ( ! L.fGlyphs.Prepare(f, *font_lens, nrc_lens->RefTextCol())) return false;

  typedef Renderable R;
  std::vector<R> parts;
  parts.reserve(2 + L.fGlyphs.fPages.size());
  auto part = [&](const REveRenderData* mesh) -> R&
  {
    R &r = parts.emplace_back(mesh, R::K_LitTriangles, this);
    r.fMeshStamp   = L.fGlyphs.fStamp;
    r.fPlace       = R::P_Anchored;
    r.fAnchorDepth = nrc_lens->GetNameOffset();
    r.fLocal.SetPos(mLabelCorner[0], mLabelCorner[1], 0);
    return r;
  };
  if (nrc_lens->GetRnrTiles()) part(&*L.fBox[0]);
  if (nrc_lens->GetRnrFrames()) part(&*L.fBox[1]).fLineWidth = 1;
  for (Int_t i = 0; i < (Int_t) L.fGlyphs.fPages.size(); ++i)
  {
    R &r = part(0);
    L.fGlyphs.Fill(i, r);
    r.fBlend = R::B_Alpha;
  }
  if (parts.empty()) return true;
  std::vector<R*> ptrs;
  for (R &r : parts) ptrs.push_back(&r);
  return rd->SubmitRenderables(ptrs.data(), ptrs.size());
}
