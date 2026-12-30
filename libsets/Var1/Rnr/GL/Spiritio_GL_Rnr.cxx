// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Spiritio_GL_Rnr.h"
#include <RnrBase/RnrDriver.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Fl_Event_Enums.h>
#include <Glasses/AlSource.h>

#include <GL/glew.h>

using namespace gled;


//==============================================================================

void Spiritio_GL_Rnr::_init()
{}

Spiritio_GL_Rnr::Spiritio_GL_Rnr(Spiritio* idol) :
  ZNode_GL_Rnr(idol),
  mSpiritio(idol)
{
  _init();
}

Spiritio_GL_Rnr::~Spiritio_GL_Rnr()
{}

//==============================================================================

void Spiritio_GL_Rnr::AbsorbRay(Ray& ray)
{
  if (ray.fRQN == Spiritio::PRQN_release_keys)
  {
    for (mK2KIRep_i i = mKeyReps.begin(); i != mKeyReps.end(); ++i)
    {
      if (i->second.fIsDown)
        i->second.fIsDown = false;
    }
    return;
  }

  ZNode_GL_Rnr::AbsorbRay(ray);
}

//==============================================================================

int Spiritio_GL_Rnr::Handle(RnrDriver* rd, Fl_Event& ev)
{
  if ( ! mSpiritio->bActive)
  {
    return 0;
  }

  if (ev.fIsKey)
  {
    return HandleKey(rd, ev);
  }
  else if (ev.fIsMouse)
  {
    return HandleMouse(rd, ev);
  }
  else
  {
    return 0;
  }
}

int Spiritio_GL_Rnr::HandleKey(RnrDriver* rd, Fl_Event& ev)
{
  // Here we always call registered functions directly.
  // Alternatively, we could send MIRs.

  Spiritio &S = * mSpiritio;

  int non_handled = S.mEatNonBoundKeyEvents ? 1 : 0;

  if (ev.fEvent == FL_KEYDOWN)
  {
    mK2KIRep_i i = mKeyReps.find(ev.fKey);
    if (i == mKeyReps.end())
      return non_handled;

    if( ! i->second.fIsDown)
    {
      GTime now(GTime::I_Now);
      UInt_t elapsed = (now - i->second.fLastTime).ToMiliSec(10);

      // printf("Key down, idx=%d, elapsed=%u\n", i->second.fIndex, elapsed);

      S.HandleKey(i->second.fIndex, true, elapsed);

      i->second.fIsDown   = true;
      i->second.fLastTime = now;
    }
    return 1;
  }
  else if (ev.fEvent == FL_KEYUP)
  {
    mK2KIRep_i i = mKeyReps.find(ev.fKey);
    if (i == mKeyReps.end())
      return non_handled;

    if (i->second.fIsDown)
    {
      GTime now(GTime::I_Now);
      UInt_t elapsed = (now - i->second.fLastTime).ToMiliSec(10);

      // printf("keyup, idx=%d, elapsed=%u\n", i->second.fIndex, elapsed);

      S.HandleKey(i->second.fIndex, false, elapsed);

      i->second.fIsDown = false;
      // Do not store last up key, for doble-click need dt between two
      // button-downs.
      // i->second.fLastTime = now;
    }
    return 1;
  }
  else
  {
    assert(false);
    return 0;
  }
}

//==============================================================================

void Spiritio_GL_Rnr::RegisterKey(Int_t k, const TString& tag)
{
  static const Exc_t _eh("Spiritio_GL_Rnr::RegisterKey ");

  Int_t idx = mSpiritio->FindKey(tag);
  if (idx != -1)
    mKeyReps.insert(std::make_pair(k, KeyHandling::KeyInfoRep(idx)));
  else
    ISwarn(_eh + "tag '" + tag + "' requested for key '" + char(k) + "' not found.");
}


//==============================================================================
// Functions for drawing overlay valuators
//==============================================================================

void Spiritio_GL_Rnr::draw_vertical_outline_value_quads
  (Float_t bar_hw, Float_t yzero, Float_t yval)
{
  glPushAttrib(GL_POLYGON_BIT);
  glEnable(GL_POLYGON_OFFSET_FILL);

  glPolygonOffset(4, 4);
  glColor4f(0.8, 0.8, 0.8, 0.4);
  glBegin(GL_QUADS);
  glVertex2f(-bar_hw, -0.5f); glVertex2f( bar_hw, -0.5f);
  glVertex2f( bar_hw,  0.5f); glVertex2f(-bar_hw,  0.5f);
  glEnd();

  glPolygonOffset(2, 2);
  glColor4f(0.8, 0.4, 0.4, 0.8);
  glBegin(GL_QUADS);
  if (yval >= yzero)
  {
    glVertex2f(-bar_hw, yzero); glVertex2f( bar_hw, yzero);
    glVertex2f( bar_hw, yval);  glVertex2f(-bar_hw, yval);
  }
  else
  {
    glVertex2f(-bar_hw, yval);  glVertex2f( bar_hw, yval);
    glVertex2f( bar_hw, yzero); glVertex2f(-bar_hw, yzero);
  }
  glEnd();

  glPopAttrib();
}

void Spiritio_GL_Rnr::draw_horizontal_outline_value_quads
  (Float_t bar_hh, Float_t xzero, Float_t xval)
{
  glPushAttrib(GL_POLYGON_BIT);
  glEnable(GL_POLYGON_OFFSET_FILL);

  glPolygonOffset(4, 4);
  glColor4f(0.8, 0.8, 0.8, 0.4);
  glBegin(GL_QUADS);
  glVertex2f(-0.5f,  bar_hh); glVertex2f(-0.5f, -bar_hh);
  glVertex2f( 0.5f, -bar_hh); glVertex2f( 0.5f,  bar_hh);
  glEnd();

  glPolygonOffset(2, 2);
  glColor4f(0.8, 0.4, 0.4, 0.8);
  glBegin(GL_QUADS);
  if (xval >= xzero)
  {
    glVertex2f(xzero, bar_hh); glVertex2f(xzero, -bar_hh);
    glVertex2f(xval, -bar_hh); glVertex2f(xval,   bar_hh);
  }
  else
  {
    glVertex2f(xval,   bar_hh); glVertex2f(xval, -bar_hh);
    glVertex2f(xzero, -bar_hh); glVertex2f(xzero, bar_hh);
  }
  glEnd();

  glPopAttrib();
}

//------------------------------------------------------------------------------

void Spiritio_GL_Rnr::draw_vertical_picking_quad
  (RnrDriver* rd, void* user_data, Float_t bar_hw)
{
  rd->GL()->PushName(this, user_data);
  glBegin(GL_QUADS);
  glVertex2f(-bar_hw, -0.5f); glVertex2f( bar_hw, -0.5f);
  glVertex2f( bar_hw,  0.5f); glVertex2f(-bar_hw,  0.5f);
  glEnd();
  rd->GL()->PopName();
}

void Spiritio_GL_Rnr::draw_horizontal_picking_quad
  (RnrDriver* rd, void* user_data, Float_t bar_hh)
{
  rd->GL()->PushName(this, user_data);
  glBegin(GL_QUADS);
  glVertex2f(-0.5f,  bar_hh); glVertex2f(-0.5f, -bar_hh);
  glVertex2f( 0.5f, -bar_hh); glVertex2f( 0.5f,  bar_hh);
  glEnd();
  rd->GL()->PopName();
}

//------------------------------------------------------------------------------

void Spiritio_GL_Rnr::draw_vertical_minmaxvar(const SMinMaxVarF& v, RnrDriver* rd, bool pick)
{
  // Draws into unit box x(-0.5, 0.5), y (-0.5, 0.5).  
  // Blending should be enabled from outside.
  //
  // If pick is true only the bar's quad is drawn, under its name.

  static const Float_t bar_hw  = 0.1f;  // bar half-width
  static const Float_t line_hw = 0.25f; // line half-width for val / des marks

  if (pick)
  {
    draw_vertical_picking_quad(rd, (void*) &v, bar_hw);
    return;
  }

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get();

  const Float_t dinv = 1.0f / (max - min);

  const Float_t yzero = -0.5f - min * dinv;
  const Float_t yval  = -0.5f + (val - min) * dinv;

  draw_vertical_outline_value_quads(bar_hw, yzero, yval);

  glLineWidth(4);
  glColor4f(0.4, 0.4, 0.8, 1.0);
  glBegin(GL_LINES);
  glVertex2f(-bar_hw,  yval);
  glVertex2f( line_hw, yval);  
  glEnd();

  glLineWidth(1);
  glColor4f(1.0, 0.4, 0.4, 1.0);
  glBegin(GL_LINE_LOOP);
  glVertex2f(-bar_hw, -0.5f); glVertex2f( bar_hw, -0.5f);
  glVertex2f( bar_hw,  0.5f); glVertex2f(-bar_hw,  0.5f);
  glEnd();
}

void Spiritio_GL_Rnr::draw_horizontal_minmaxvar(const SMinMaxVarF& v, RnrDriver* rd, bool pick)
{
  // Draws into unit box x(-0.5, 0.5), y (-0.5, 0.5).
  //
  // See comments in draw_vertical_desirevar.

  static const Float_t bar_hh  = 0.1f;  // bar half-width
  static const Float_t line_hh = 0.25f; // line half-width for val / des marks

  if (pick)
  {
    draw_horizontal_picking_quad(rd, (void*) &v, bar_hh);
    return;
  }

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get();

  const Float_t dinv = 1.0f / (max - min);

  const Float_t xzero = -0.5f - min * dinv;
  const Float_t xval  = -0.5f + (val - min) * dinv;

  draw_horizontal_outline_value_quads(bar_hh, xzero, xval);

  glLineWidth(4);
  glColor4f(0.4, 0.4, 0.8, 1.0);
  glBegin(GL_LINES);
  glVertex2f(xval, -bar_hh);
  glVertex2f(xval,  line_hh);  
  glEnd();

  glLineWidth(1);
  glColor4f(1.0, 0.4, 0.4, 1.0);
  glBegin(GL_LINE_LOOP);
  glVertex2f(-0.5f,  bar_hh); glVertex2f(-0.5f, -bar_hh);
  glVertex2f( 0.5f, -bar_hh); glVertex2f( 0.5f,  bar_hh);
  glEnd();
}

//==============================================================================

void Spiritio_GL_Rnr::draw_vertical_desirevar(const SDesireVarF& v, RnrDriver* rd, bool pick)
{
  // Draws into unit box x(-0.5, 0.5), y (-0.5, 0.5).  
  // Blending should be enabled from outside.
  //
  // If pick is true only the bar's quad is drawn, under its name.

  static const Float_t bar_hw  = 0.1f;  // bar half-width
  static const Float_t line_hw = 0.25f; // line half-width for val / des marks

  if (pick)
  {
    draw_vertical_picking_quad(rd, (void*) &v, bar_hw);
    return;
  }

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get(),    des = v.GetDesire();

  const Float_t dinv = 1.0f / (max - min);

  const Float_t yzero = -0.5f - min * dinv;
  const Float_t yval  = -0.5f + (val - min) * dinv;
  const Float_t ydes  = -0.5f + (des - min) * dinv;

  draw_vertical_outline_value_quads(bar_hw, yzero, yval);

  glLineWidth(2);
  glColor4f(0.4, 0.8, 0.4, 1.0);
  glBegin(GL_LINES);
  glVertex2f(-line_hw, ydes);
  glVertex2f( bar_hw,  ydes);
  glEnd();

  glLineWidth(4);
  glColor4f(0.4, 0.4, 0.8, 1.0);
  glBegin(GL_LINES);
  glVertex2f(-bar_hw,  yval);
  glVertex2f( line_hw, yval);  
  glEnd();

  glLineWidth(1);
  glColor4f(1.0, 0.4, 0.4, 1.0);
  glBegin(GL_LINE_LOOP);
  glVertex2f(-bar_hw, -0.5f); glVertex2f( bar_hw, -0.5f);
  glVertex2f( bar_hw,  0.5f); glVertex2f(-bar_hw,  0.5f);
  glEnd();
}

void Spiritio_GL_Rnr::draw_horizontal_desirevar(const SDesireVarF& v, RnrDriver* rd, bool pick)
{
  // Draws into unit box x(-0.5, 0.5), y (-0.5, 0.5).
  //
  // See comments in draw_vertical_desirevar.

  static const Float_t bar_hh  = 0.1f;  // bar half-width
  static const Float_t line_hh = 0.25f; // line half-width for val / des marks

  if (pick)
  {
    draw_horizontal_picking_quad(rd, (void*) &v, bar_hh);
    return;
  }

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get(),    des = v.GetDesire();

  const Float_t dinv = 1.0f / (max - min);

  const Float_t xzero = -0.5f - min * dinv;
  const Float_t xval  = -0.5f + (val - min) * dinv;
  const Float_t xdes  = -0.5f + (des - min) * dinv;

  draw_horizontal_outline_value_quads(bar_hh, xzero, xval);

  glLineWidth(2);
  glColor4f(0.4, 0.8, 0.4, 1.0);
  glBegin(GL_LINES);
  glVertex2f(xdes, -line_hh);
  glVertex2f(xdes,  bar_hh);
  glEnd();

  glLineWidth(4);
  glColor4f(0.4, 0.4, 0.8, 1.0);
  glBegin(GL_LINES);
  glVertex2f(xval, -bar_hh);
  glVertex2f(xval,  line_hh);  
  glEnd();

  glLineWidth(1);
  glColor4f(1.0, 0.4, 0.4, 1.0);
  glBegin(GL_LINE_LOOP);
  glVertex2f(-0.5f,  bar_hh); glVertex2f(-0.5f, -bar_hh);
  glVertex2f( 0.5f, -bar_hh); glVertex2f( 0.5f,  bar_hh);
  glEnd();
}

//==============================================================================

void Spiritio_GL_Rnr::update_al_src(AlSource* src, const HTransD& t, RnrDriver* rd)
{
  if (src)
  {
    src->ref_trans().SetTrans(t);
    src->MarkStampReqTrans();
    rd->Render(rd->GetLensRnr(src));
  }
}

//==============================================================================
// The overlay valuators as renderables
//==============================================================================

bool Spiritio_GL_Rnr::hud_begin(RnrDriver* rd)
{
  // Only the first visit of a render clears the meshes, as the render's renderables point to them until it ends.
  if ( ! mHud.fMark.First(rd)) return false;
  mHud.fMeshes.clear();
  mHud.fParts.clear();
  mHud.fStamp = NewMeshStamp();
  return true;
}

void Spiritio_GL_Rnr::hud_quad(const HTransD& t, std::initializer_list<Float_t> xy, const ZColor& col, Int_t offset)
{
  typedef REveRenderData RD;
  RD &m = mHud.fMeshes.emplace_back("Spiritio quad");
  RD::Entry &pos = m.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  for (const Float_t *p = xy.begin(); p + 1 < xy.end(); p += 2)
  {
    const HVectorD q = t.Multiply(HVectorD(p[0], p[1], 0));
    pos.Push((Float_t) q.x, (Float_t) q.y, (Float_t) q.z);
  }
  RD::Entry &idx = m.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
  idx.Push(0u, 1u, 2u);
  idx.Push(0u, 2u, 3u);
  Renderable &r = mHud.fParts.emplace_back(&m, Renderable::K_LitTriangles, this);
  r.fMeshStamp     = mHud.fStamp;
  r.bUnlit         = true;
  r.fColor         = col;
  r.fPolygonOffset = offset;
}

void Spiritio_GL_Rnr::hud_lines(const HTransD& t, std::initializer_list<Float_t> xy, bool loop, Float_t width,
                                const ZColor& col)
{
  typedef REveRenderData RD;
  RD &m = mHud.fMeshes.emplace_back("Spiritio lines");
  RD::Entry &pos = m.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &idx = m.NewEntry("idx", RD::EType::kU32, 1).Role(RD::ERole::kIndex)
                    .Prim(loop ? RD::EPrim::kLineLoop : RD::EPrim::kLines);
  UInt_t n = 0;
  for (const Float_t *p = xy.begin(); p + 1 < xy.end(); p += 2)
  {
    const HVectorD q = t.Multiply(HVectorD(p[0], p[1], 0));
    pos.Push((Float_t) q.x, (Float_t) q.y, (Float_t) q.z);
    idx.Push(n++);
  }
  Renderable &r = mHud.fParts.emplace_back(&m, Renderable::K_LitTriangles, this);
  r.fMeshStamp = mHud.fStamp;
  r.bUnlit     = true;
  r.fColor     = col;
  r.fLineWidth = width;
}

bool Spiritio_GL_Rnr::hud_submit(RnrDriver* rd, size_t first)
{
  if (mHud.fParts.size() <= first) return true;
  std::vector<Renderable*> ptrs;
  for (size_t i = first; i < mHud.fParts.size(); ++i) ptrs.push_back(&mHud.fParts[i]);
  return rd->SubmitRenderables(ptrs.data(), ptrs.size());
}

void Spiritio_GL_Rnr::fab_vertical_outline_value_quads(const HTransD& t, Float_t bar_hw, Float_t yzero, Float_t yval)
{
  hud_quad(t, { -bar_hw, -0.5f, bar_hw, -0.5f, bar_hw, 0.5f, -bar_hw, 0.5f }, ZColor(0.8, 0.8, 0.8, 0.4), 4);
  if (yval >= yzero)
    hud_quad(t, { -bar_hw, yzero, bar_hw, yzero, bar_hw, yval, -bar_hw, yval }, ZColor(0.8, 0.4, 0.4, 0.8), 2);
  else
    hud_quad(t, { -bar_hw, yval, bar_hw, yval, bar_hw, yzero, -bar_hw, yzero }, ZColor(0.8, 0.4, 0.4, 0.8), 2);
}

void Spiritio_GL_Rnr::fab_horizontal_outline_value_quads(const HTransD& t, Float_t bar_hh, Float_t xzero, Float_t xval)
{
  hud_quad(t, { -0.5f, bar_hh, -0.5f, -bar_hh, 0.5f, -bar_hh, 0.5f, bar_hh }, ZColor(0.8, 0.8, 0.8, 0.4), 4);
  if (xval >= xzero)
    hud_quad(t, { xzero, bar_hh, xzero, -bar_hh, xval, -bar_hh, xval, bar_hh }, ZColor(0.8, 0.4, 0.4, 0.8), 2);
  else
    hud_quad(t, { xval, bar_hh, xval, -bar_hh, xzero, -bar_hh, xzero, bar_hh }, ZColor(0.8, 0.4, 0.4, 0.8), 2);
}

void Spiritio_GL_Rnr::fab_vertical_minmaxvar(const SMinMaxVarF& v, const HTransD& t)
{
  // Makes what draw_vertical_minmaxvar draws.
  static const Float_t bar_hw  = 0.1f;
  static const Float_t line_hw = 0.25f;

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get();
  const Float_t dinv  = 1.0f / (max - min);
  const Float_t yzero = -0.5f - min * dinv;
  const Float_t yval  = -0.5f + (val - min) * dinv;

  fab_vertical_outline_value_quads(t, bar_hw, yzero, yval);
  hud_lines(t, { -bar_hw, yval, line_hw, yval }, false, 4, ZColor(0.4, 0.4, 0.8, 1.0));
  hud_lines(t, { -bar_hw, -0.5f, bar_hw, -0.5f, bar_hw, 0.5f, -bar_hw, 0.5f }, true, 1, ZColor(1.0, 0.4, 0.4, 1.0));
}

void Spiritio_GL_Rnr::fab_horizontal_minmaxvar(const SMinMaxVarF& v, const HTransD& t)
{
  // Makes what draw_horizontal_minmaxvar draws.
  static const Float_t bar_hh  = 0.1f;
  static const Float_t line_hh = 0.25f;

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get();
  const Float_t dinv  = 1.0f / (max - min);
  const Float_t xzero = -0.5f - min * dinv;
  const Float_t xval  = -0.5f + (val - min) * dinv;

  fab_horizontal_outline_value_quads(t, bar_hh, xzero, xval);
  hud_lines(t, { xval, -bar_hh, xval, line_hh }, false, 4, ZColor(0.4, 0.4, 0.8, 1.0));
  hud_lines(t, { -0.5f, bar_hh, -0.5f, -bar_hh, 0.5f, -bar_hh, 0.5f, bar_hh }, true, 1, ZColor(1.0, 0.4, 0.4, 1.0));
}

void Spiritio_GL_Rnr::fab_vertical_desirevar(const SDesireVarF& v, const HTransD& t)
{
  // Makes what draw_vertical_desirevar draws.
  static const Float_t bar_hw  = 0.1f;
  static const Float_t line_hw = 0.25f;

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get(),    des = v.GetDesire();
  const Float_t dinv  = 1.0f / (max - min);
  const Float_t yzero = -0.5f - min * dinv;
  const Float_t yval  = -0.5f + (val - min) * dinv;
  const Float_t ydes  = -0.5f + (des - min) * dinv;

  fab_vertical_outline_value_quads(t, bar_hw, yzero, yval);
  hud_lines(t, { -line_hw, ydes, bar_hw, ydes }, false, 2, ZColor(0.4, 0.8, 0.4, 1.0));
  hud_lines(t, { -bar_hw, yval, line_hw, yval }, false, 4, ZColor(0.4, 0.4, 0.8, 1.0));
  hud_lines(t, { -bar_hw, -0.5f, bar_hw, -0.5f, bar_hw, 0.5f, -bar_hw, 0.5f }, true, 1, ZColor(1.0, 0.4, 0.4, 1.0));
}

void Spiritio_GL_Rnr::fab_horizontal_desirevar(const SDesireVarF& v, const HTransD& t)
{
  // Makes what draw_horizontal_desirevar draws.
  static const Float_t bar_hh  = 0.1f;
  static const Float_t line_hh = 0.25f;

  const Float_t min = v.GetMin(), max = v.GetMax();
  const Float_t val = v.Get(),    des = v.GetDesire();
  const Float_t dinv  = 1.0f / (max - min);
  const Float_t xzero = -0.5f - min * dinv;
  const Float_t xval  = -0.5f + (val - min) * dinv;
  const Float_t xdes  = -0.5f + (des - min) * dinv;

  fab_horizontal_outline_value_quads(t, bar_hh, xzero, xval);
  hud_lines(t, { xdes, -line_hh, xdes, bar_hh }, false, 2, ZColor(0.4, 0.8, 0.4, 1.0));
  hud_lines(t, { xval, -bar_hh, xval, line_hh }, false, 4, ZColor(0.4, 0.4, 0.8, 1.0));
  hud_lines(t, { -0.5f, bar_hh, -0.5f, -bar_hh, 0.5f, -bar_hh, 0.5f, bar_hh }, true, 1, ZColor(1.0, 0.4, 0.4, 1.0));
}

void Spiritio_GL_Rnr::fab_vertical_picking_quad(const HTransD& t)
{
  static const Float_t bar_hw = 0.1f;
  hud_quad(t, { -bar_hw, -0.5f, bar_hw, -0.5f, bar_hw, 0.5f, -bar_hw, 0.5f }, ZColor(1, 1, 1, 1), 0);
}

void Spiritio_GL_Rnr::fab_horizontal_picking_quad(const HTransD& t)
{
  static const Float_t bar_hh = 0.1f;
  hud_quad(t, { -0.5f, bar_hh, -0.5f, -bar_hh, 0.5f, -bar_hh, 0.5f, bar_hh }, ZColor(1, 1, 1, 1), 0);
}
