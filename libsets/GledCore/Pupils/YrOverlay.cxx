// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "YrOverlay.h"
#include <Glasses/ZRlHandleStyle.h>
#include <Rnr/GL/GLTextNS.h>

#include <TMath.h>
#include <TSystem.h>

#include <GL/glew.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace gled;

namespace
{
  ZPoint pos_of(const ZTrans& t) { return ZPoint(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
  ZPoint axis_of(const ZTrans& t, int i) { return ZPoint(t.CM(0, i), t.CM(1, i), t.CM(2, i)); }
}

YrOverlay::~YrOverlay()
{
  if (mFont) GLTextNS::DeleteFont(mFont);
}

void YrOverlay::Draw(const Impressio& now, const Memoria& memoria, const Look& look)
{
  glPushAttrib(GL_ENABLE_BIT | GL_LINE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_TEXTURE_BIT);
  glDisable(GL_LIGHTING);
  if (now.bPanel && now.fPanelHW > 0)
  {
    // The panel: a dim backing, then the overlay's box over it.
    glPushMatrix();
    glMultMatrixd(now.fPanelFrame.Array());
    const Double_t hw = now.fPanelHW, hh = now.fPanelHH;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.1f, 0.1f, 0.15f, 0.35f);
    glBegin(GL_QUADS);
    glVertex3d(-hw, -hh, 0); glVertex3d(hw, -hh, 0); glVertex3d(hw, hh, 0); glVertex3d(-hw, hh, 0);
    glEnd();
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, look.fPanelTex);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1, 1, 1, 1);
    const Float_t u0 = look.fPanelUV[0], v0 = look.fPanelUV[1], u1 = look.fPanelUV[2], v1 = look.fPanelUV[3];
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex3d(-hw, -hh, 0.001);
    glTexCoord2f(u1, v0); glVertex3d( hw, -hh, 0.001);
    glTexCoord2f(u1, v1); glVertex3d( hw,  hh, 0.001);
    glTexCoord2f(u0, v1); glVertex3d(-hw,  hh, 0.001);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glPopMatrix();
  }
  glLineWidth(3);
  for (int h = 0; h < 2; ++h)
  {
    const Datum &d = now.fData[h];
    if ( ! d.Valid(1)) continue;
    // The lasers, in the handle style's colour of the hold, of hover on a
    // node it would take, or of free with the trigger down; else grey.
    const Impressio::Hand &H = now.fHand[h];
    const ZPoint a = pos_of(d.fPose[1]), dir = axis_of(d.fPose[1], 2) * -H.fLaserLen;
    ZColor c(0.7f, 0.7f, 0.7f);
    if      (H.fHeld)    c = look.fColor[H.fState];
    else if (H.fHover)   c = look.fColor[ZRlHandleStyle::S_Hover];
    else if (H.bTrigger) c = look.fColor[ZRlHandleStyle::S_Free];
    glColor3f(c.r(), c.g(), c.b());
    glBegin(GL_LINES);
    glVertex3d(a.x, a.y, a.z);
    glVertex3d(a.x + dir.x, a.y + dir.y, a.z + dir.z);
    glEnd();
  }
  for (int h = 0; h < 2; ++h) draw_readout(h, now, memoria, look);
  glPopAttrib();
}

void YrOverlay::draw_readout(int h, const Impressio& now, const Memoria& memoria, const Look& look)
{
  // Above a hand that holds a node, facing the head: its x, y and z in its
  // parent and its knobs, each with its value, its last 6 s, and a line at
  // the value a long B or Y goes back to, with that value on the right.
  const Impressio::Hand &H = now.fHand[h];
  const Datum          &D = now.fData[h];
  if ( ! H.fHeld || ! D.Valid(0)) return;

  // The impressios of this hold, oldest first.
  std::vector<const Impressio*> past;
  const auto &all = memoria.Impressios();
  for (auto i = all.rbegin(); i != all.rend() && (*i)->fHand[h].fHeld == H.fHeld; ++i)
    past.push_back(i->get());
  if (past.empty()) return;
  std::reverse(past.begin(), past.end());

  int n = 3;
  for (auto &name : H.fName) if ( ! name.IsNull()) ++n;

  if ( ! mFont)
  {
    mFont = GLTextNS::LoadTextureFont(GForm("%s/fonts/arial.ttf", gSystem->Getenv("ROOTSYS")), 48);
    if ( ! mFont) return;
  }

  const Double_t row = 0.026, w = 0.22, hh = 0.5 * row * n + 0.006;
  ZPoint c = pos_of(D.fPose[0]);
  c.y += 0.08 + hh;
  if (h == 0 && now.bPanel) c.y = pos_of(now.fPanelFrame).y + now.fPanelHH + 0.02 + hh;
  ZPoint z = pos_of(now.fData[Datum::S_Head].fPose[0]);
  z -= c;
  if (z.Mag2() < 1e-6) z.Set(0, 0, 1);
  z.Normalize();
  ZPoint x = ZPoint(0, 1, 0).Cross(z);
  if (x.Mag2() < 1e-6) x.Set(1, 0, 0);
  x.Normalize();
  ZPoint y = z.Cross(x);
  ZTrans fr;
  fr.SetBaseVec(1, x); fr.SetBaseVec(2, y); fr.SetBaseVec(3, z); fr.SetBaseVec(4, c);

  glPushMatrix();
  glMultMatrixd(fr.Array());
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glColor4f(0.05f, 0.05f, 0.08f, 0.6f);
  glBegin(GL_QUADS);
  glVertex3d(-0.5 * w, -hh, 0); glVertex3d(0.5 * w, -hh, 0); glVertex3d(0.5 * w, hh, 0); glVertex3d(-0.5 * w, hh, 0);
  glEnd();

  const ZColor   col = look.fColor[H.fState];
  const Double_t gx0 = -0.5 * w + 0.075, gx1 = 0.5 * w - 0.052;
  auto text = [&](Double_t x, Double_t y, const char* s)
  {
    // FTGL's units are pixels of the face size.
    glPushMatrix();
    glTranslated(x, y, 0.002);
    const Double_t sc = 0.011 / 48;
    glScaled(sc, sc, sc);
    glEnable(GL_TEXTURE_2D);
    GLTextNS::Render(mFont, s);
    glDisable(GL_TEXTURE_2D);
    glPopMatrix();
  };
  Double_t top = hh - 0.006;
  static const char* const xyz[3] = { "x", "y", "z" };
  for (int i = 0; i < 6; ++i)
  {
    if (i >= 3 && H.fName[i - 3].IsNull()) continue;
    const char    *name = i < 3 ? xyz[i] : H.fName[i - 3].Data();
    const Double_t v    = H.fValue[i];
    const Double_t vb   = H.fBack[i];
    const Double_t y0 = top - row, y1 = top - 0.004;
    top -= row;

    // The graph, scaled to its range, at least 5% of the value about it.
    Double_t lo = v, hi = v;
    for (auto p : past) { lo = TMath::Min(lo, p->fHand[h].fValue[i]); hi = TMath::Max(hi, p->fHand[h].fValue[i]); }
    if (H.bBack) { lo = TMath::Min(lo, vb); hi = TMath::Max(hi, vb); }
    const Double_t span = TMath::Max(hi - lo, 0.05 * (std::abs(v) + 0.1)), mid = 0.5 * (lo + hi);
    lo = mid - 0.5 * span;
    glColor4f(1, 1, 1, 0.15f);
    glBegin(GL_LINE_LOOP);
    glVertex3d(gx0, y0, 0.001); glVertex3d(gx1, y0, 0.001); glVertex3d(gx1, y1, 0.001); glVertex3d(gx0, y1, 0.001);
    glEnd();
    if (H.bBack)
    {
      const Double_t yb = y0 + (vb - lo) / span * (y1 - y0);
      glLineWidth(1);
      glColor4f(1, 1, 1, 0.5f);
      glBegin(GL_LINES);
      glVertex3d(gx0, yb, 0.0015); glVertex3d(gx1, yb, 0.0015);
      glEnd();
    }
    glLineWidth(2);
    glColor3f(col.r(), col.g(), col.b());
    glBegin(GL_LINE_STRIP);
    for (auto p : past)
      glVertex3d(gx1 - (now.fTime - p->fTime) / memoria.Span() * (gx1 - gx0),
                 y0 + (p->fHand[h].fValue[i] - lo) / span * (y1 - y0), 0.002);
    glEnd();

    glColor3f(1, 1, 1);
    text(-0.5 * w + 0.006, y0 + 0.006, GForm("%s %.3g", name, v));
    if (H.bBack)
    {
      glColor4f(1, 1, 1, 0.6f);
      text(gx1 + 0.005, y0 + 0.006, GForm("%.3g", vb));
    }
  }
  glPopMatrix();
}
