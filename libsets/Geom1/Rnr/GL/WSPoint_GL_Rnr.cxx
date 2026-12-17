// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WSPoint_GL_Rnr.h"
#include <Glasses/WSSeed.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <GL/glew.h>

#include <cmath>

using namespace gled;


/**************************************************************************/

WSPoint_GL_Rnr::WSPoint_GL_Rnr(WSPoint* idol) : ZNode_GL_Rnr(idol), mWSPoint(idol)
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
}

bool WSPoint_GL_Rnr::Fabricate(RnrDriver* rd)
{
  // Without a handle a point draws nothing, so the seed's stroke stays bound across its points.
  // A handle is drawn the old way, by Render.
  obtain_rnrmod(rd, mHandleRMS);
  return dynamic_cast<WSSeed*>(mWSPoint->GetParent()) == 0 || mHandleRMS.rnr()->HandleR() <= 0;
}

void WSPoint_GL_Rnr::Render(RnrDriver* rd)
{
  // A handle when the handle style above asks for one (ZRlHandleStyle): a
  // collar around the tube, in the point's y-z plane, of the width plus the
  // style's radius. In a headset session it shows what the hands do with it.
  obtain_rnrmod(rd, mHandleRMS);
  ZRlHandleStyle_GL_Rnr &HS = *mHandleRMS.rnr();
  WSSeed* seed = dynamic_cast<WSSeed*>(mWSPoint->GetParent());
  if (seed == 0 || HS.HandleR() <= 0) return;

  const Float_t r = 0.5f * HS.HandleR(), R = std::abs(mWSPoint->GetW()) + HS.HandleR();
  const int     nR = 32, nr = 8;
  GLRnrDriver  *gl = rd->GL();
  glPushAttrib(GL_CURRENT_BIT | GL_LIGHTING_BIT);
  if (gl->GetInPicking())
  {
    // Picked also through the collar's hole and just around it, before the tube.
    glPushMatrix();
    glRotatef(90, 0, 1, 0);
    gluDisk(gl->GetQuadricStd(), 0, R, nR, 1);
    gluSphere(gl->GetQuadricStd(), R + r, 16, 8);
    glPopMatrix();
  }
  const int xr = HS.StateOf(mWSPoint);
  if (xr >= 0)
  {
    const ZColor &x = HS.Color(xr);
    gl->Color(x.r(), x.g(), x.b(), 1);
    if (xr == ZRlHandleStyle::S_Hover)
    {
      // Glowing, whatever the lamps.
      const Float_t e[4] = { 0.7f * x.r(), 0.7f * x.g(), 0.7f * x.b(), 1 };
      glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, e);
    }
  }
  else
  {
    ZColor c = seed->GetColor();
    gl->Color(0.5f + 0.5f*c.r(), 0.5f + 0.5f*c.g(), 0.5f + 0.5f*c.b(), 1);
  }
  for (int j = 0; j < nr; ++j)
  {
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= nR; ++i)
    {
      const Float_t u = 2 * M_PI * i / nR, cu = std::cos(u), su = std::sin(u);
      for (int k = j + 1; k >= j; --k)
      {
        const Float_t v = 2 * M_PI * k / nr, cv = std::cos(v), sv = std::sin(v);
        glNormal3f(sv, cv*cu, cv*su);
        glVertex3f(r*sv, (R + r*cv)*cu, (R + r*cv)*su);
      }
    }
    glEnd();
  }
  glPopAttrib();
}
