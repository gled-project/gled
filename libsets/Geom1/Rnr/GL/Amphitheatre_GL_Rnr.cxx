// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Amphitheatre_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>

#include <TMath.h>
#include <cmath>

using namespace gled;

namespace
{
  // Builds the lines gluPartialDisk draws in GLU_SILHOUETTE, in GLU's floats, as GL_LINES with GLU's normal: the
  // radial edges of a partial sweep and both arcs. An arc of radius 0 has no length and is skipped.
  void silhouette_disk(REveRenderData& rd, Double_t inner, Double_t outer, Int_t slices, Double_t start, Double_t sweep)
  {
    typedef REveRenderData RD;
    RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex).Prim(RD::EPrim::kLines);
    RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    const Int_t    cache = 240, loops = 1;
    const Double_t pi    = 3.14159265358979323846;
    if (slices >= cache) slices = cache - 1;
    if (slices < 2 || outer <= 0 || inner < 0 || inner > outer) return;
    Float_t sinc[cache], cosc[cache];
    const Float_t delta = outer - inner, offset = start / 180.0 * pi;
    for (Int_t i = 0; i <= slices; ++i)
    {
      const Float_t angle = offset + ((pi * sweep) / 180.0) * i / slices;
      sinc[i] = std::sin((Double_t) angle);
      cosc[i] = std::cos((Double_t) angle);
    }
    if (sweep == 360.0)
    {
      sinc[slices] = sinc[0];
      cosc[slices] = cosc[0];
    }
    auto segment = [&](Float_t r0, Int_t i0, Float_t r1, Int_t i1)
    {
      pos.Push(r0 * sinc[i0], r0 * cosc[i0], 0.0f, r1 * sinc[i1], r1 * cosc[i1], 0.0f);
      nrm.Push(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    };
    if (sweep < 360.0)
    {
      for (Int_t i = 0; i <= slices; i += slices)
        for (Int_t j = 0; j < loops; ++j)
          segment(outer - delta * ((float) j / loops), i, outer - delta * ((float) (j + 1) / loops), i);
    }
    for (Int_t j = 0; j <= loops; j += loops)
    {
      const Float_t r = outer - delta * ((float) j / loops);
      if (r != 0)
        for (Int_t i = 0; i < slices; ++i) segment(r, i, r, i + 1);
      if (inner == outer) break;
    }
  }
}


/**************************************************************************/

void Amphitheatre_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
  mMeshSides = -1;
  mStageMeshSize = mChairMeshSize = -1;
  mStageMeshStamp = mChairMeshStamp = 0;
  mQuadric = gluNewQuadric();
  gluQuadricDrawStyle(mQuadric, GLU_SILHOUETTE);
  gluQuadricNormals(mQuadric, GLU_FLAT);
}

/**************************************************************************/
/*
void Amphitheatre_GL_Rnr::PreDraw(RnrDriver* rd)
{}
*/

void Amphitheatre_GL_Rnr::Draw(RnrDriver* rd)
{
  Amphitheatre& A = *mAmphitheatre;

  if(A.bRnrStage) {
    rd->GL()->Color(A.mStageCol);
    glPushMatrix();
    glRotated((0.5 + A.mStageRot) * 360 / A.mStageSides - 90, 0, 0, 1);
    gluDisk(mQuadric, 0, A.mStageSize, A.mStageSides, 1);
    glPopMatrix();
  }

  if(A.bRnrChairs) {
    rd->GL()->Color(A.mChairCol);
    for(Amphitheatre::lChair_i i = A.mChairs.begin();
        i != A.mChairs.end(); ++i)
      {
        glPushMatrix();
        HVectorD& p( i->fPos );
        Double_t phi = TMath::ATan2(p.y, p.x) * TMath::RadToDeg();
        glTranslated(p.x, p.y, p.z);
        glRotated(phi, 0, 0, 1);
        gluPartialDisk(mQuadric, 0, A.mChairSize, 7, 1, -45, 270);
        glPopMatrix();
      }
  }
}

/*
void Amphitheatre_GL_Rnr::PostDraw(RnrDriver* rd)
{}
*/

bool Amphitheatre_GL_Rnr::Fabricate(RnrDriver* rd)
{
  Amphitheatre &A = *mAmphitheatre;
  if ((A.bRnrStage && (A.mStageSides != mMeshSides || A.mStageSize != mStageMeshSize)) ||
      (A.bRnrChairs && A.mChairSize != mChairMeshSize))
  {
    // Flush before the arrays are rebuilt at the same address, as an open instanced draw may still point at them.
    rd->FlushBatch();
    if (A.bRnrStage && (A.mStageSides != mMeshSides || A.mStageSize != mStageMeshSize))
    {
      mStageMesh.emplace("Amphitheatre stage");
      silhouette_disk(*mStageMesh, 0, A.mStageSize, A.mStageSides, 0, 360);
      mMeshSides      = A.mStageSides;
      mStageMeshSize  = A.mStageSize;
      mStageMeshStamp = NewMeshStamp();
    }
    if (A.bRnrChairs && A.mChairSize != mChairMeshSize)
    {
      mChairMesh.emplace("Amphitheatre chair");
      silhouette_disk(*mChairMesh, 0, A.mChairSize, 7, -45, 270);
      mChairMeshSize  = A.mChairSize;
      mChairMeshStamp = NewMeshStamp();
    }
  }

  std::vector<Renderable> parts;
  if (A.bRnrStage && mStageMesh->Find("pos")->Count() > 0)
  {
    parts.emplace_back(&*mStageMesh, Renderable::K_LitTriangles, this);
    parts.back().fMeshStamp = mStageMeshStamp;
    parts.back().fColor     = A.mStageCol;
    parts.back().fLocal.RotateLF(1, 2, ((0.5 + A.mStageRot) * 360 / A.mStageSides - 90) * TMath::DegToRad());
  }
  if (A.bRnrChairs && mChairMesh->Find("pos")->Count() > 0)
  {
    for (Amphitheatre::lChair_i i = A.mChairs.begin(); i != A.mChairs.end(); ++i)
    {
      const HVectorD &p = i->fPos;
      parts.emplace_back(&*mChairMesh, Renderable::K_LitTriangles, this);
      parts.back().fMeshStamp = mChairMeshStamp;
      parts.back().fColor     = A.mChairCol;
      parts.back().fLocal.SetPos(p.x, p.y, p.z);
      parts.back().fLocal.RotateLF(1, 2, TMath::ATan2(p.y, p.x));
    }
  }
  if (parts.empty()) return true;
  std::vector<Renderable*> ptrs;
  for (Renderable &r : parts) ptrs.push_back(&r);
  return rd->SubmitRenderables(ptrs.data(), ptrs.size());
}
