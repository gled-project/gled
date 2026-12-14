// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "CosmicBall_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>

using namespace gled;


typedef Sphere_GL_Rnr PARENT_CLASS;

/**************************************************************************/

void CosmicBall_GL_Rnr::PostDraw(RnrDriver* rd)
{
  PARENT_CLASS::PostDraw(rd);

  CosmicBall& CB = *mCosmicBall;

  GMutexHolder histo_lock(CB.mHistoryMoo);

  if (CB.mHistoryStored > 0)
  {
    // The renderer is RexSafe, as Sphere's: the strip lets go of the ball's ResExtensa itself.
    rd->ReleaseRex();
    glColor3f(0, 1, 0);
    glBegin(GL_LINE_STRIP);

    Int_t n_to_draw = CB.mHistoryStored;

    HPointF *p   = &CB.mHistory[CB.mHistoryFirst];
    Int_t lim_up = TMath::Min(CB.mHistoryFirst + n_to_draw, CB.mHistorySize);
    Int_t n_draw = lim_up - CB.mHistoryFirst;
    for (Int_t i = n_draw; i != 0; --i, ++p)
    {
      glVertex3fv(*p);
    }
    n_to_draw -= n_draw;

    if (n_to_draw > 0)
    {
      p = &CB.mHistory[0];
      for (Int_t i = n_to_draw; i != 0; --i, ++p)
      {
        glVertex3fv(*p);
      }
    }

    glEnd();
  }
}
