// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "CrawlerSpiritio_GL_Rnr.h"
#include <RnrBase/Fl_Event_Enums.h>

#include <RnrBase/RnrDriver.h>
#include <Rnr/GL/GLRnrDriver.h>

#include <Glasses/Crawler.h>
#include <Glasses/TSPupilInfo.h> // Should notify glass, really, for FOV.
#include <Glasses/Camera.h>
#include <Glasses/AlSource.h>

#include <GL/glew.h>

#include <algorithm>

using namespace gled;

namespace
{
  // Places the bars' unit boxes in the -1, 1 mapping with the origin at the centre, as Draw moves and scales them.
  HTransD bar_place(Float_t x, Float_t y, Float_t sx, Float_t sy)
  {
    HTransD t;
    t.SetPos(x, y, 0);
    t.Scale(sx, sy, 1);
    return t;
  }
  const HTransD throttle_place     = bar_place(0.5f,  0.0f,  0.25f,  0.5f);
  const HTransD wheel_place        = bar_place(0.0f, -0.5f, -0.5f,  -0.22f);
  const HTransD laser_charge_place = bar_place(0.6f,  0.0f,  0.125f, 0.25f);

  // Returns the bar's value at the hit point h, given in the spiritio's frame, from where h lies along the bar.
  Float_t bar_value(const SDesireVarF& v, const HTransD& place, const HVectorD& h, bool vertical)
  {
    HTransD to_bar(place);
    to_bar.Invert();
    const HVectorD u = to_bar.Multiply(h);
    const Double_t f = std::clamp((vertical ? u.y : u.x) + 0.5, 0.0, 1.0);
    return v.GetMin() + f * (v.GetMax() - v.GetMin());
  }
}


//==============================================================================

void CrawlerSpiritio_GL_Rnr::_init()
{
  RegisterKey('w', "IncThrottle");
  RegisterKey('s', "DecThrottle");

  RegisterKey('q', "LeftWheel");
  RegisterKey('e', "RightWheel");

  RegisterKey(FL_Up,    "LaserUp");
  RegisterKey(FL_Down,  "LaserDown");
  RegisterKey(FL_Left,  "LaserLeft");
  RegisterKey(FL_Right, "LaserRight");

  RegisterKey(' ', "FireGun");

  RegisterKey(FL_Home, "TurretHome");
}

CrawlerSpiritio_GL_Rnr::CrawlerSpiritio_GL_Rnr(CrawlerSpiritio* idol) :
  Spiritio_GL_Rnr(idol),
  mCrawlerSpiritio(idol)
{
  _init();
}

CrawlerSpiritio_GL_Rnr::~CrawlerSpiritio_GL_Rnr()
{}

//==============================================================================

void CrawlerSpiritio_GL_Rnr::Draw(RnrDriver* rd)
{
  // Assume we are in -1, 1 mapping with origin at center.

  REF_OR_RET(Crawler, C, mCrawlerSpiritio->get_crawler());

  bool picking = rd->GL()->PickingP();

  // Throttle bar
  glPushMatrix();
  glTranslatef(0.5f, 0.0f, 0.0f);
  glScalef(0.25f, 0.5f, 1.0f);
  draw_vertical_desirevar(C.RefThrottle(), rd, picking);
  glPopMatrix();

  // Wheel bar
  glPushMatrix();
  glTranslatef(0.0f, -0.5f, 0.0f);
  glScalef(-0.5f, -0.22f, 1.0f); // Smaller height then width of throttle ... looks better.
  draw_horizontal_desirevar(C.RefWheel(), rd, picking);
  glPopMatrix();

  // LaserCharge bar
  glPushMatrix();
  glTranslatef(0.6f, 0.0f, 0.0f);
  glScalef(0.125f, 0.25f, 1.0f);
  draw_vertical_minmaxvar(C.RefLaserCharge(), rd, picking);
  glPopMatrix();

  // Laser stuff
  {
    glColor3f(1.0f, 0.0f, 0.0f);

    Float_t dd = 0.05f;
    glBegin(GL_LINE_LOOP);
    glVertex2f(-dd, -dd);
    glVertex2f( dd, -dd);
    glVertex2f( dd,  dd);
    glVertex2f(-dd,  dd);
    glEnd();

    const Float_t x0 = -2.0f * tanf(C.RefLaserLtRt().Get() - C.RefLaserLtRt().GetDesire()) * rd->GetAspect();
    const Float_t y0 =  2.0f * tanf(C.RefLaserUpDn().Get() - C.RefLaserUpDn().GetDesire());
    dd = 0.04f;
    glBegin(GL_LINES);
    glVertex2f(x0, y0 + dd);
    glVertex2f(x0, y0 - dd);
    glVertex2f(x0 - dd, y0);
    glVertex2f(x0 + dd, y0);
    glEnd();
  }

  HTransD dyno2cam;
  dyno2cam.SetTrans(mCrawlerSpiritio->GetCamera()->RefTrans());
  dyno2cam.MultRight(*rd->GetCamFixTrans());
  dyno2cam.Invert();

  update_al_src(mCrawlerSpiritio->GetEngineSrc(), dyno2cam, rd);
}

bool CrawlerSpiritio_GL_Rnr::Fabricate(RnrDriver* rd)
{
  REF_OR_RET_VAL(Crawler, C, mCrawlerSpiritio->get_crawler(), true);

  if ( ! hud_begin(rd)) return false;

  GLRnrDriver *gl = rd->GL();
  if (gl->PickingP())
  {
    // Submits each bar's quad under its name, as Draw draws it in picking.
    bool taken = true;
    auto bar = [&](const void* ud, const HTransD& t, bool vertical)
    {
      const size_t first = mHud.fParts.size();
      if (vertical) fab_vertical_picking_quad(t);
      else          fab_horizontal_picking_quad(t);
      gl->PushName(this, (void*) ud);
      taken = hud_submit(rd, first) && taken;
      gl->PopName();
    };
    bar(&C.RefThrottle(), throttle_place, true);
    bar(&C.RefWheel(), wheel_place, false);
    bar(&C.RefLaserCharge(), laser_charge_place, true);
    return taken;
  }

  fab_vertical_desirevar(C.RefThrottle(), throttle_place);
  fab_horizontal_desirevar(C.RefWheel(), wheel_place);
  fab_vertical_minmaxvar(C.RefLaserCharge(), laser_charge_place);

  // Makes the laser's square and cross in the line width of 1 that Draw's bars leave.
  {
    const HTransD t;
    const ZColor  red(1.0f, 0.0f, 0.0f);
    Float_t       dd = 0.05f;
    hud_lines(t, { -dd, -dd, dd, -dd, dd, dd, -dd, dd }, true, 1, red);

    const Float_t x0 = -2.0f * tanf(C.RefLaserLtRt().Get() - C.RefLaserLtRt().GetDesire()) * rd->GetAspect();
    const Float_t y0 =  2.0f * tanf(C.RefLaserUpDn().Get() - C.RefLaserUpDn().GetDesire());
    dd = 0.04f;
    hud_lines(t, { x0, y0 + dd, x0, y0 - dd, x0 - dd, y0, x0 + dd, y0 }, false, 1, red);
  }

  if ( ! hud_submit(rd)) return false;

  HTransD dyno2cam;
  dyno2cam.SetTrans(mCrawlerSpiritio->GetCamera()->RefTrans());
  dyno2cam.MultRight(*rd->GetCamFixTrans());
  dyno2cam.Invert();

  update_al_src(mCrawlerSpiritio->GetEngineSrc(), dyno2cam, rd);
  return true;
}

//==============================================================================

int CrawlerSpiritio_GL_Rnr::HandleMouse(RnrDriver* rd, Fl_Event& ev)
{
  // Prevents further mouse interaction.

  CrawlerSpiritio &S = * mCrawlerSpiritio;

  REF_OR_RET_VAL(Crawler, C, S.get_crawler(), 0);

  if (ev.fIsOverlay)
  {
    // A push or a drag on a bar sets its value at the hit point. Without the bar's entry or a hit point nothing
    // changes, as when a drag has left the pushed bar.
    if ((ev.fEvent == FL_PUSH || ev.fEvent == FL_DRAG) && ev.fHasPickHitPoint && ev.fCurrentNSE != ev.fNameStack.end())
    {
      if (ev.fCurrentNSE->fUserData == &C.RefThrottle())
      {
        S.SetThrottle(bar_value(C.RefThrottle(), throttle_place, ev.fPickHitPoint, true));
        return 1;
      }
      else if (ev.fCurrentNSE->fUserData == &C.RefWheel())
      {
        S.SetWheel(bar_value(C.RefWheel(), wheel_place, ev.fPickHitPoint, false));
        return 1;
      }
    }
  }
  else
  {
    if (ev.fEvent == FL_MOUSEWHEEL)
    {
      Float_t delta = -5.0f * ev.fDY;
      Float_t ex_fov = S.GetPupilInfo()->GetZFov();
      if (delta > 0)
      {
        if (ex_fov < 120.0f)
          S.GetPupilInfo()->SetZFov(TMath::Min(120.0f, ex_fov+delta));
      }
      else
      {
        if (ex_fov > 30.0f)
          S.GetPupilInfo()->SetZFov(TMath::Max(30.0f, ex_fov+delta));
      }
    }
  }

  return 1;
}
