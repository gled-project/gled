// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GTSurf_GL_Rnr.h"
#include <GTS/GTS.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/ResExtensa.h>
#include <GL/glew.h>

#include <vector>

using namespace gled;


#define PARENT ZNode_GL_Rnr

/**************************************************************************/

GTSurf_GL_Rnr::GTSurf_GL_Rnr(GTSurf* idol) :
  ZNode_GL_Rnr(idol), mGTSurf(idol), mRexStampTring(0), mRexFacesStamp(0), mRexPointsStamp(0)
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which lets go first.
  bRexSafe = true;
}

/**************************************************************************/

void GTSurf_GL_Rnr::Draw(RnrDriver* rd)
{
  GL_Capability_Switch _auto_norm(GL_NORMALIZE, true);
  PARENT::Draw(rd);
}

void GTSurf_GL_Rnr::Render(RnrDriver* rd)
{
  GTS::Mesh* m = mGTSurf->pMesh;
  if (!m) return;

  const gts::Geometrium& g = m->geo();

  rd->GL()->Color(mGTSurf->mColor);
  glBegin(GL_TRIANGLES);
  for (gts::FaceId f : m->surf().faces())
  {
    const gts::Vec3 n = g.normal(f);
    glNormal3dv(&n.x);
    for (gts::VertexId v : g.vertices_of(f))
      glVertex3dv(&g.vertex(v).p.x);
  }
  glEnd();

  if (mGTSurf->bRnrPoints)
  {
    glPushAttrib(GL_ENABLE_BIT);
    glDisable(GL_LIGHTING);
    rd->GL()->Color(mGTSurf->mPointColor);
    glBegin(GL_POINTS);
    for (gts::VertexId v : m->surf().vertices())
      glVertex3dv(&g.vertex(v).p.x);
    glEnd();
    glPopAttrib();
  }
}

/**************************************************************************/

void GTSurf_GL_Rnr::make_rex_faces(GTS::Mesh& m)
{
  // As Render draws them: three corners with the face's normal, which the shader normalises as GL_NORMALIZE does.
  const gts::Geometrium &g = m.geo();
  std::vector<Double_t> pos(3 * g.vertex_capacity()), nrm;
  std::vector<UInt_t>   idx;
  for (gts::FaceId f : m.surf().faces())
  {
    const gts::Vec3 n = g.normal(f);
    nrm.insert(nrm.end(), { n.x, n.y, n.z });
    for (gts::VertexId v : g.vertices_of(f))
    {
      const gts::Vec3 &p = g.vertex(v).p;
      pos[3 * v.i] = p.x; pos[3 * v.i + 1] = p.y; pos[3 * v.i + 2] = p.z;
      idx.push_back(v.i);
    }
  }
  mRexFaces.emplace("GTSurf faces");
  MakeFlatMesh(*mRexFaces, pos.data(), idx.data(), 3, nrm.data(), idx.size() / 3);
  mRexFacesStamp = NewMeshStamp();
}

void GTSurf_GL_Rnr::make_rex_points(GTS::Mesh& m)
{
  typedef REveRenderData RD;
  const gts::Geometrium &g = m.geo();
  mRexPoints.emplace("GTSurf points");
  RD::Entry &pos = mRexPoints->NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex).Prim(RD::EPrim::kPoints);
  for (gts::VertexId v : m.surf().vertices())
  {
    const gts::Vec3 &p = g.vertex(v).p;
    pos.Push((Float_t) p.x, (Float_t) p.y, (Float_t) p.z);
  }
  mRexPointsStamp = NewMeshStamp();
}

bool GTSurf_GL_Rnr::Fabricate(RnrDriver* rd)
{
  GTSurf    &S = *mGTSurf;
  GTS::Mesh *m = S.pMesh;
  if ( ! m || m->surf().face_number() == 0) return false;

  // Every change of the mesh stamps the triangulation, a change of a colour or of RnrPoints too.
  if (S.GetStampReqTring() != mRexStampTring)
  {
    mRexStampTring = S.GetStampReqTring();
    mRexFacesStamp = mRexPointsStamp = 0;
  }
  // The arrays are made again in place, where an open row may name them.
  if ((mRexFaces && mRexFacesStamp == 0) || (mRexPoints && S.bRnrPoints && mRexPointsStamp == 0)) rd->ReleaseRex();
  if (mRexFacesStamp == 0) make_rex_faces(*m);
  ResExtensa faces(&*mRexFaces, ResExtensa::K_LitTriangles, this);
  faces.fMeshStamp = mRexFacesStamp;
  faces.fColor     = S.mColor;
  if ( ! S.bRnrPoints) return rd->DrawResExtensa(faces);

  if (mRexPointsStamp == 0) make_rex_points(*m);
  ResExtensa points(&*mRexPoints, ResExtensa::K_LitTriangles, this);
  points.fMeshStamp = mRexPointsStamp;
  points.bUnlit     = true;
  points.fColor     = S.mPointColor;
  ResExtensa *parts[2] = { &faces, &points };
  return rd->DrawResExtensas(parts, 2);
}
