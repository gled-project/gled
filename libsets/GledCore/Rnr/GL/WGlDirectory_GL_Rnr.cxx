// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WGlDirectory_GL_Rnr.h"

#include <RnrBase/Fl_Event_Enums.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/SphereTrings.h>
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <Rnr/GL/WGlFrameStyle_GL_Rnr.h>

#include <Stones/SGridStepper.h>

#include <Stones/ZMIR.h>
#include <Eye/Eye.h>

#include <GL/glew.h>

#include <TMath.h>

using namespace gled;


//------------------------------------------------------------------------------

void WGlDirectory_GL_Rnr::_init()
{
  // From ZGlass_GL_Rnr
  bUsesSubPicking = true;
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing except the node markup, which flushes first.
  bBatchSafe = true;

  m_current   = 0;
  m_prev_page = &m_prev_page;
  m_next_page = &m_next_page;
  m_prev = &m_prev;
  m_next = &m_next;
}

//------------------------------------------------------------------------------

// void WGlDirectory_GL_Rnr::PreDraw(RnrDriver* rd) {}

void WGlDirectory_GL_Rnr::Draw(RnrDriver* rd)
{
  WGlDirectory& M = *mWGlDirectory;
  if ((M.bDrawPageCtrl == false) && (M.mContents == 0 || M.mContents->IsEmpty()))
    return;

  obtain_rnrmod(rd, mFontRMS);
  obtain_rnrmod(rd, mFrameRMS);

  FTFont *txf = ((ZRlFont_GL_Rnr*)mFontRMS.rnr())->GetFont();
  WGlFrameStyle_GL_Rnr &FSR = *(WGlFrameStyle_GL_Rnr*)mFrameRMS.rnr();

  glPushAttrib(GL_COLOR_BUFFER_BIT | GL_POLYGON_BIT);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

  SGridStepper stepper(M.mStepMode);
  stepper.SetNs(M.mNx, M.mNy, M.mNz);
  stepper.SetDs(M.mDx, M.mDy, M.mDz);

  int all_count = M.count_entries();
  int first     = M.mFirst;
  int count     = 0;

  GledNS::ClassInfo* bci = M.GetCbackBetaClassInfo();
  lpZGlass_t cont; M.mContents->CopyList(cont);
  for (lpZGlass_i i=cont.begin(); i!=cont.end(); ++i)
  {
    if (bci && ! GledNS::IsA(*i, bci->fFid)) continue;
    count ++;
    if (count < first) continue;

    ZColor back_color = M.mBoxColor;
    bool belowmouse = (*i == m_current);

    glPushMatrix();
    Float_t pos[3];
    stepper.GetPosition(pos);
    glTranslatef(pos[0], pos[1], pos[2]);
    rd->GL()->PushName(this, *i);

    if (M.bDrawBox)
    {
      glColor4fv(back_color());
      glPushMatrix();
      glTranslatef(M.mBoxOx, M.mBoxOy, M.mBoxOz);
      glScalef(M.mBoxDx, M.mBoxDy, M.mBoxDz);
      SphereTrings::UnitBox();
      glPopMatrix();
    }

    if (M.bDrawText)
    {
      TString lens_name((*i)->GetName());
      if (M.bDrawTitle)
      {
        // name
        Float_t ntw = M.mTextDx*M.mNameFraction;
        glPushMatrix();
        glTranslatef(M.mTextOx, M.mTextOy, M.mTextOz);
        glRotatef( M.mTextA1, 0, 0, 1);
        glRotatef(-M.mTextA2, 0, 1, 0);
        glRotatef( M.mTextA3, 1, 0, 0);
        FSR.FullRender(txf, lens_name, ntw, M.mTextDy, belowmouse);
        glPopMatrix();
        // title
        glPushMatrix();
        glTranslatef( ntw + M.mTextOx, M.mTextOy, M.mTextOz);
        glRotatef( M.mTextA1, 0, 0, 1);
        glRotatef(-M.mTextA2, 0, 1, 0);
        glRotatef( M.mTextA3, 1, 0, 0);
        TString lens_title((*i)->GetTitle());
        FSR.FullRender(txf, lens_title,  M.mTextDx-ntw, M.mTextDy, belowmouse);
        glPopMatrix();
      }
      else
      {
        // name
        glPushMatrix();
        glTranslatef(M.mTextOx, M.mTextOy, M.mTextOz);
        glRotatef( M.mTextA1, 0, 0, 1);
        glRotatef(-M.mTextA2, 0, 1, 0);
        glRotatef( M.mTextA3, 1, 0, 0);
        FSR.FullRender(txf, lens_name, M.mTextDx, M.mTextDy, belowmouse);
        glPopMatrix();
      }
    }
    rd->GL()->PopName();
    glPopMatrix();

    if(stepper.Step() == false)
      break;
  }


  if (M.bDrawPageCtrl)
  {
    ZColor ptc = M.mPageColor;
    ZColor psc = M.mSymColor;
    glPushMatrix();
    glTranslatef(0, M.mNy*M.mDy, 0);
    float pcw =  M.mPageCtrlWidth*M.mTextDx;
    float piw =  M.mPageInfoWidth*M.mTextDx;
    float pco =  M.mPageCtrlOff*M.mTextDx;
    float pio =  M.mPageInfoOff*M.mTextDx;

    rd->GL()->PushName(this, m_prev_page);
    FSR.FullSymbolRender(txf, "<<", pcw, M.mTextDy, m_current == m_prev_page, &ptc, &psc);
    rd->GL()->PopName();

    glTranslatef(pcw + pco, 0, 0);
    rd->GL()->PushName(this, m_prev);
    FSR.FullSymbolRender(txf, "<", pcw, M.mTextDy, m_current == m_prev, &ptc, &psc);
    rd->GL()->PopName();

    glTranslatef(pcw + pio, 0, 0);
    rd->GL()->PushName(this, 0);
    FSR.FullSymbolRender(txf,  GForm("%d/%d", M.mFirst, all_count), piw, M.mTextDy, false, &ptc);
    rd->GL()->PopName();

    glTranslatef(piw + pio, 0, 0);
    rd->GL()->PushName(this, m_next);
    FSR.FullSymbolRender(txf, ">", pcw, M.mTextDy, m_current == m_next, &ptc, &psc);
    rd->GL()->PopName();

    glTranslatef(pcw + pco, 0, 0);
    rd->GL()->PushName(this, m_next_page);
    FSR.FullSymbolRender(txf, ">>", pcw, M.mTextDy, m_current == m_next_page, &ptc, &psc);
    rd->GL()->PopName();
    glPopMatrix();
  }

  glPopAttrib();
}

// void WGlDirectory_GL_Rnr::PostDraw(RnrDriver* rd) {}

namespace
{
  // Returns SphereTrings::UnitBox, from (0,0,0) to (1,1,1), as a mesh of triangles with the entries pos, nrm and idx.
  const REveRenderData* unit_box()
  {
    typedef REveRenderData RD;
    static RD s_box("WGlDirectory box");
    static const bool s_made = []()
    {
      static const Float_t v[8][3] = { {1,1,1}, {1,0,1}, {1,0,0}, {1,1,0}, {0,1,1}, {0,0,1}, {0,0,0}, {0,1,0} };
      static const UInt_t  f[6][4] = { {0,1,2,3}, {3,2,6,7}, {2,1,5,6}, {6,5,4,7}, {7,4,0,3}, {0,4,5,1} };
      static const Float_t n[6][3] = { {1,0,0}, {0,0,-1}, {0,-1,0}, {-1,0,0}, {0,1,0}, {0,0,1} };
      RD::Entry &pos = s_box.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
      RD::Entry &nrm = s_box.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
      RD::Entry &idx = s_box.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
      for (UInt_t i = 0; i < 6; ++i)
      {
        for (int k = 0; k < 4; ++k)
        {
          pos.Push(v[f[i][k]][0], v[f[i][k]][1], v[f[i][k]][2]);
          nrm.Push(n[i][0], n[i][1], n[i][2]);
        }
        idx.Push(4*i, 4*i + 1, 4*i + 2);
        idx.Push(4*i, 4*i + 2, 4*i + 3);
      }
      return true;
    }();
    return s_made ? &s_box : 0;
  }

  // Returns the transform of glTranslatef(x, y, z) and the rotations of a text, as Draw places names and titles.
  ZTrans text_place(Float_t x, Float_t y, Float_t z, const WGlDirectory& M)
  {
    ZTrans t;
    t.SetPos(x, y, z);
    t.RotateLF(1, 2,  M.GetTextA1() * TMath::DegToRad());
    t.RotateLF(3, 1, -M.GetTextA2() * TMath::DegToRad());
    t.RotateLF(2, 3,  M.GetTextA3() * TMath::DegToRad());
    return t;
  }
}

bool WGlDirectory_GL_Rnr::Fabricate(RnrDriver* rd)
{
  WGlDirectory& M = *mWGlDirectory;
  if ((M.bDrawPageCtrl == false) && (M.mContents == 0 || M.mContents->IsEmpty()))
    return true;

  obtain_rnrmod(rd, mFontRMS);
  obtain_rnrmod(rd, mFrameRMS);

  FTGLSdfFont *f = ((ZRlFont_GL_Rnr*)mFontRMS.rnr())->GetSdfFont();
  if ( ! f) return false;
  WGlFrameStyle_GL_Rnr &FSR = *(WGlFrameStyle_GL_Rnr*)mFrameRMS.rnr();
  const ZRlFont        &font_lens = *(ZRlFont*)mFontRMS.lens();
  const ULong64_t       font_key  = mFontRMS.fTringTS;

  typedef Renderable R;
  // The parts under each name that Draw pushes, in the order it pushes them.
  struct Group { void* fUd; std::vector<R> fParts; };
  std::vector<Group> groups;
  size_t n_labels = 0;
  auto label = [&](void* ud, const TString& text, float dx, float dy, bool below, const ZTrans& place, bool symbol,
                   const ZColor* col1, const ZColor* col2) -> bool
  {
    if (mLabels.size() <= n_labels) mLabels.emplace_back();
    WGlFrameStyle_GL_Rnr::Label &L = mLabels[n_labels++];
    if ( ! FSR.FabricateLabel(L, rd, f, font_lens, font_key, text, dx, dy, below, symbol, col1, col2)) return false;
    FSR.AddLabel(L, this, ud, place, groups.back().fParts);
    return true;
  };

  SGridStepper stepper(M.mStepMode);
  stepper.SetNs(M.mNx, M.mNy, M.mNz);
  stepper.SetDs(M.mDx, M.mDy, M.mDz);

  int all_count = M.count_entries();
  int first     = M.mFirst;
  int count     = 0;

  GledNS::ClassInfo* bci = M.GetCbackBetaClassInfo();
  lpZGlass_t cont; M.mContents->CopyList(cont);
  for (lpZGlass_i i=cont.begin(); i!=cont.end(); ++i)
  {
    if (bci && ! GledNS::IsA(*i, bci->fFid)) continue;
    count ++;
    if (count < first) continue;

    bool belowmouse = (*i == m_current);
    groups.push_back({ *i, {} });

    Float_t pos[3];
    stepper.GetPosition(pos);

    if (M.bDrawBox)
    {
      R &r = groups.back().fParts.emplace_back(unit_box(), R::K_LitTriangles, this, *i);
      r.fColor = M.mBoxColor;
      r.fBlend = R::B_Premultiplied;
      r.fLocal.SetPos(pos[0] + M.mBoxOx, pos[1] + M.mBoxOy, pos[2] + M.mBoxOz);
      r.fLocal.Scale(M.mBoxDx, M.mBoxDy, M.mBoxDz);
    }

    if (M.bDrawText)
    {
      TString lens_name((*i)->GetName());
      if (M.bDrawTitle)
      {
        Float_t ntw = M.mTextDx*M.mNameFraction;
        if ( ! label(*i, lens_name, ntw, M.mTextDy, belowmouse,
                     text_place(pos[0] + M.mTextOx, pos[1] + M.mTextOy, pos[2] + M.mTextOz, M), false, 0, 0) ||
             ! label(*i, (*i)->GetTitle(), M.mTextDx-ntw, M.mTextDy, belowmouse,
                     text_place(pos[0] + ntw + M.mTextOx, pos[1] + M.mTextOy, pos[2] + M.mTextOz, M), false, 0, 0))
          return false;
      }
      else
      {
        if ( ! label(*i, lens_name, M.mTextDx, M.mTextDy, belowmouse,
                     text_place(pos[0] + M.mTextOx, pos[1] + M.mTextOy, pos[2] + M.mTextOz, M), false, 0, 0))
          return false;
      }
    }

    if(stepper.Step() == false)
      break;
  }

  if (M.bDrawPageCtrl)
  {
    ZColor ptc = M.mPageColor;
    ZColor psc = M.mSymColor;
    float pcw =  M.mPageCtrlWidth*M.mTextDx;
    float piw =  M.mPageInfoWidth*M.mTextDx;
    float pco =  M.mPageCtrlOff*M.mTextDx;
    float pio =  M.mPageInfoOff*M.mTextDx;
    float x   = 0;
    const float y = M.mNy*M.mDy;
    auto control = [&](void* ud, const TString& text, float w, const ZColor* sym) -> bool
    {
      groups.push_back({ ud, {} });
      ZTrans place;
      place.SetPos(x, y, 0);
      return label(ud, text, w, M.mTextDy, ud != 0 && m_current == ud, place, true, &ptc, sym);
    };
    if ( ! control(m_prev_page, "<<", pcw, &psc)) return false;
    x += pcw + pco;
    if ( ! control(m_prev, "<", pcw, &psc)) return false;
    x += pcw + pio;
    if ( ! control(0, GForm("%d/%d", M.mFirst, all_count), piw, 0)) return false;
    x += piw + pio;
    if ( ! control(m_next, ">", pcw, &psc)) return false;
    x += pcw + pco;
    if ( ! control(m_next_page, ">>", pcw, &psc)) return false;
  }

  // In picking each group goes under its name; otherwise all go at once.
  GLRnrDriver *gl = rd->GL();
  if ( ! gl->PickingP())
  {
    std::vector<R> parts;
    for (Group &g : groups) for (R &r : g.fParts) parts.push_back(r);
    return WGlFrameStyle_GL_Rnr::SubmitParts(rd, parts);
  }
  bool taken = true;
  for (Group &g : groups)
  {
    if (g.fParts.empty()) continue;
    gl->PushName(this, g.fUd);
    taken = WGlFrameStyle_GL_Rnr::SubmitParts(rd, g.fParts) && taken;
    gl->PopName();
  }
  return taken;
}

//------------------------------------------------------------------------------

int WGlDirectory_GL_Rnr::Handle(RnrDriver* rd, Fl_Event& ev)
{
  // printf("Handloo: %d %d 0x%x 0x%x %p '%s'\n", ev.fEvent,
  // ev.fKey, ev.fButton, ev.fState, ev.fBelowMouse,
  // ev.fBelowMouse ? ev.fBelowMouse->fLens->GetName() : "-");

  WGlDirectory& M = *mWGlDirectory;

  if (ev.fEvent == FL_LEAVE)
  {
    if (m_current) {
      m_current = 0;
      Redraw(rd);
    }
    return 1;
  }

  if (ev.fEvent == FL_ENTER || ev.fEvent == FL_MOVE)
  {
    if (ev.fCurrentNSE->fUserData != m_current) {
      m_current = ev.fCurrentNSE->fUserData;
      Redraw(rd);
    }
    return 1;
  }

  if (ev.fEvent == FL_DRAG)
  {
    if (ev.fCurrentNSE->fUserData != m_current) {
      m_current = ev.fCurrentNSE->fUserData;
      Redraw(rd);
    }
    return 1;
  }

  if (ev.fEvent == FL_PUSH && ev.fButton == FL_LEFT_MOUSE)
  {
    if (m_current == m_prev_page) {
      std::unique_ptr<ZMIR> mir( M.S_PrevPage() );
      fImg->fEye->Send(*mir);
    } else if (m_current == m_next_page) {
      std::unique_ptr<ZMIR> mir( M.S_NextPage() );
      fImg->fEye->Send(*mir);
    } else if (m_current == m_next) {
      std::unique_ptr<ZMIR> mir( M.S_Next() );
      fImg->fEye->Send(*mir);
    } else if (m_current == m_prev) {
      std::unique_ptr<ZMIR> mir( M.S_Prev() );
      fImg->fEye->Send(*mir);
    } else if (m_current != 0) {
      ZGlass* lens = (ZGlass*)m_current;
      std::unique_ptr<ZMIR> clicked( M.S_SetLastClicked(lens) );
      fImg->fEye->Send(*clicked);
      GledNS::MethodInfo* mi = M.GetCbackMethodInfo();
      if (mi == 0) return 0;
      ZMIR cback(M.mCbackAlpha.get(), lens);
      mi->ImprintMir(cback);
      fImg->fEye->Send(cback);
    }
    m_current = 0;
    Redraw(rd);
    return 1;
  }

  return 0;
}

void WGlDirectory_GL_Rnr::HandlePick(RnrDriver* rd, lNSE_t& ns, lNSE_i nsi)
{
  // Only here as demonstration: trace pick event delivery.

  static const Exc_t _eh("WGlDirectory_GL_Rnr::HandlePick ");

  // It can be called on WGlDirectory itself, user-data of NameStackEntry
  // will be 0 in this case.
  // Otherwise it is one of the dependant items, as pushed on namestack in
  // Draw().
  // There can, of course, also be several relevant entries in the namestack.
  // Use iterator++ to move on.
  // NOTE: Order in the list is *reversed*, as returned by GL selection.

  if (nsi->fUserData == 0)
    printf("%sDeliver to WGlDirectory itself.\n", _eh.Data());
  else if (nsi->fUserData == m_prev_page)
    printf("%sDeliver to m_prev_page.\n", _eh.Data());
  else if (nsi->fUserData == m_next_page)
    printf("%sDeliver to m_next_page.\n", _eh.Data());
  else if (nsi->fUserData == m_prev)
    printf("%sDeliver to m_prev.\n", _eh.Data());
  else if (nsi->fUserData == m_next)
    printf("%sDeliver to m_next.\n", _eh.Data());
  else {
    ZGlass* lens = (ZGlass*) nsi->fUserData;
    printf("%sDeliver to dir entry: '%s'.\n", _eh.Data(), lens->GetName());
  }
}
