// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "CosmicBall_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>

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
    // The renderer is BatchSafe, as Sphere's: the strip flushes the ball's renderable itself. The flush also
    // frees the history's arrays from an open instanced draw before they are rebuilt at the same address.
    rd->FlushBatch();
    if (rd->IsFabricating() && fabricate_history(rd)) return;
    // Draw the strip unlit, since it has no normal of its own.
    GL_Capability_Switch light_off(GL_LIGHTING, false);
    rd->GL()->Color(0, 1, 0);
    glBegin(GL_LINE_STRIP);

    Int_t n_to_draw = CB.mHistoryStored;

    HVectorF *p   = &CB.mHistory[CB.mHistoryFirst];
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

bool CosmicBall_GL_Rnr::fabricate_history(RnrDriver* rd)
{
  typedef REveRenderData RD;
  CosmicBall &CB = *mCosmicBall;
  mHistoryMesh.emplace("CosmicBall history");
  RD::Entry &pos = mHistoryMesh->NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex)
                                .Prim(RD::EPrim::kLineStrip);
  // Copy the points from the newest one on, in the order the old strip draws them.
  const Int_t lim_up = TMath::Min(CB.mHistoryFirst + CB.mHistoryStored, CB.mHistorySize);
  for (Int_t i = CB.mHistoryFirst; i < lim_up; ++i) pos.Push((const Float_t*) CB.mHistory[i], 3);
  for (Int_t i = 0; i < CB.mHistoryStored - (lim_up - CB.mHistoryFirst); ++i) pos.Push((const Float_t*) CB.mHistory[i], 3);
  Renderable rable(&*mHistoryMesh, Renderable::K_LitTriangles, this);
  rable.fMeshStamp = NewMeshStamp();
  rable.bUnlit   = true;
  rable.fColor.rgba(0, 1, 0, 1);
  return rd->SubmitRenderable(rable);
}
