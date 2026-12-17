// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "SolarSystem_GL_Rnr.h"
#include <Glasses/CosmicBall.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>
#include <TMath.h>

using namespace gled;


/**************************************************************************/

void SolarSystem_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe     = true;
  mMeshMaxR      = -1;
  mRingMeshesStamp = mVelocityMeshStamp = 0;
}

/**************************************************************************/

//void SolarSystem_GL_Rnr::PreDraw(RnrDriver* rd){}

void SolarSystem_GL_Rnr::Draw(RnrDriver* rd)
{
  SolarSystem& SS = *mSolarSystem;

  const Double_t two_pi = TMath::TwoPi(), phi_step = two_pi/60.0;

  glPushAttrib(GL_CURRENT_BIT | GL_LINE_BIT | GL_ENABLE_BIT);
  // Draw the lines unlit, since they have no normal of their own.
  glDisable(GL_LIGHTING);
  rd->GL()->Color(SS.RefColor());

  Double_t max_r = SS.mOrbitMaxR;

  rd->GL()->LineWidth(2);
  for (Double_t r = 100; r <= max_r; r += 100)
  {
    glBegin(GL_LINE_LOOP);
    for (Double_t phi = 0; phi < two_pi; phi += phi_step)
    {
      glVertex3d(r*TMath::Cos(phi), r*TMath::Sin(phi), 0);
    }
    glEnd();
  }
  rd->GL()->LineWidth(1);
  glLineStipple(4, 0x5555);
  glEnable(GL_LINE_STIPPLE);
  for (Double_t r = 20; r <= max_r; r += 20)
  {
    glBegin(GL_LINE_LOOP);
    for (Double_t phi = 0; phi < two_pi; phi += phi_step)
    {
      glVertex3d(r*TMath::Cos(phi), r*TMath::Sin(phi), 0);
    }
    glEnd();
  }
  glDisable(GL_LINE_STIPPLE);

  rd->GL()->LineWidth(2);
  rd->GL()->Color(1, 0, 0);
  glBegin(GL_LINES);
  AList::Stepper<CosmicBall> stepper(SS.GetBalls());
  while (stepper.step())
  {
    const Double_t *P = stepper->RefTrans().ArrT();
    const HPointD  &V = stepper->RefV();
    glVertex3d(P[0], P[1], P[2]);
    glVertex3d(P[0] + 100*V.x, P[1] + 100*V.y, P[2] + 100*V.z);
  }
  glEnd();

  glPopAttrib();
}

//void SolarSystem_GL_Rnr::PostDraw(RnrDriver* rd){}

bool SolarSystem_GL_Rnr::Fabricate(RnrDriver* rd)
{
  typedef REveRenderData RD;
  SolarSystem &SS = *mSolarSystem;

  const bool     first = mMeshMark.First(rd);
  const Double_t max_r = SS.mOrbitMaxR;
  if (first && max_r != mMeshMaxR)
  {
    // Flush before the arrays are rebuilt at the same address, as an open instanced draw may still point at them.
    if (mRingMeshesStamp) rd->FlushBatch();
    // Run Draw's own loops, so that each ring gets Draw's vertices and is a loop of its own.
    const Double_t two_pi = TMath::TwoPi(), phi_step = two_pi/60.0;
    for (int k = 0; k < 2; ++k)
    {
      mRingMeshes[k].emplace(k ? "SolarSystem stippled rings" : "SolarSystem rings");
      RD::Entry &pos = mRingMeshes[k]->NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
      RD::Entry &idx = mRingMeshes[k]->NewEntry("idx", RD::EType::kU32, 1).Role(RD::ERole::kIndex)
                                     .Prim(RD::EPrim::kLineLoop);
      mRingRanges[k].clear();
      UInt_t n = 0;
      for (Double_t r = k ? 20 : 100; r <= max_r; r += k ? 20 : 100)
      {
        const UInt_t first = n;
        for (Double_t phi = 0; phi < two_pi; phi += phi_step)
        {
          pos.Push((Float_t) (r*TMath::Cos(phi)), (Float_t) (r*TMath::Sin(phi)), 0.0f);
          idx.Push(n++);
        }
        mRingRanges[k].push_back(first);
        mRingRanges[k].push_back(n - first);
      }
    }
    mMeshMaxR      = max_r;
    mRingMeshesStamp = NewMeshStamp();
  }

  Renderable rings(&*mRingMeshes[0], Renderable::K_LitTriangles, this),
             dashed(&*mRingMeshes[1], Renderable::K_LitTriangles, this);
  rings.fLineWidth = 2;
  dashed.fLineWidth      = 1;
  dashed.fStippleFactor  = 4;
  dashed.fStipplePattern = 0x5555;
  Renderable *parts[3];
  Int_t       n = 0;
  for (int k = 0; k < 2; ++k)
  {
    Renderable &r = k ? dashed : rings;
    if (mRingRanges[k].empty()) continue;
    r.fMeshStamp = mRingMeshesStamp;
    r.bUnlit     = true;
    r.fColor     = SS.RefColor();
    r.fRanges    = mRingRanges[k].data();
    r.fNRanges   = mRingRanges[k].size() / 2;
    parts[n++]   = &r;
  }

  // The balls move between renders, so their lines are made again in each.
  if (first)
  {
    if (mVelocityMesh) rd->FlushBatch();
    mVelocityMesh.emplace("SolarSystem velocities");
    RD::Entry &pos = mVelocityMesh->NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex)
                                                                       .Prim(RD::EPrim::kLines);
    AList::Stepper<CosmicBall> stepper(SS.GetBalls());
    while (stepper.step())
    {
      const Double_t *P = stepper->RefTrans().ArrT();
      const HPointD  &V = stepper->RefV();
      pos.Push((Float_t) P[0], (Float_t) P[1], (Float_t) P[2]);
      pos.Push((Float_t) (P[0] + 100*V.x), (Float_t) (P[1] + 100*V.y), (Float_t) (P[2] + 100*V.z));
    }
    mVelocityMeshStamp = NewMeshStamp();
  }
  Renderable velocities(&*mVelocityMesh, Renderable::K_LitTriangles, this);
  velocities.fMeshStamp = mVelocityMeshStamp;
  velocities.bUnlit     = true;
  velocities.fColor.rgba(1, 0, 0, 1);
  velocities.fLineWidth = 2;
  if (mVelocityMesh->Find("pos")->Count() > 0) parts[n++] = &velocities;
  return n == 0 || rd->SubmitRenderables(parts, n);
}
