// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGeoNode_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <Glasses/ZGlColorFader.h>
#include <RnrBase/Renderable.h>

using namespace gled;

#include <Stones/GeoMesh.h>

#include <GL/glew.h>

#include <map>
#include <mutex>

namespace gled
{
  // The arrays of one GeoMesh, each made at its first use: the faces, and the edges of its polygons as lines.
  struct GeoMeshes
  {
    ULong64_t      fSerial;
    REveRenderData fFaces { "ZGeoNode faces" }, fEdges { "ZGeoNode edges" };
    TimeStamp_t    fFacesStamp = 0, fEdgesStamp = 0;
    std::once_flag fFacesMade, fEdgesMade;

    const REveRenderData* Arrays(const GeoMesh& m, bool edges, TimeStamp_t& stamp)
    {
      REveRenderData &rd = edges ? fEdges : fFaces;
      TimeStamp_t    &st = edges ? fEdgesStamp : fFacesStamp;
      std::call_once(edges ? fEdgesMade : fFacesMade, [&]()
      {
        MakeFlatMesh(rd, m.fVertices.data(), m.fPolyDesc.data() + 1, 4, m.fNormals.data(), m.fNPolys,
                     edges ? m.fEdgeFlags.data() : 0);
        st = NewMeshStamp();
      });
      stamp = st;
      return &rd;
    }
  };
}

namespace
{
  // By the serial of the GeoMesh, for all Eyes. The arrays go with the last renderer that holds them; their key
  // stays, and is not asked for again.
  std::mutex                                       s_shared_meshes_mutex;
  std::map<ULong64_t, std::weak_ptr<GeoMeshes>> s_shared_meshes;

  std::shared_ptr<GeoMeshes> shared_meshes(ULong64_t serial)
  {
    std::lock_guard<std::mutex>   lock(s_shared_meshes_mutex);
    std::weak_ptr<GeoMeshes>     &w = s_shared_meshes[serial];
    std::shared_ptr<GeoMeshes> m = w.lock();
    if ( ! m)
    {
      m = std::make_shared<GeoMeshes>();
      m->fSerial = serial;
      w = m;
    }
    return m;
  }
}

/**************************************************************************/

void ZGeoNode_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
}

/**************************************************************************/

void ZGeoNode_GL_Rnr::Draw(RnrDriver* rd)
{
  ZGeoNode& N(*mZGeoNode);
  GeoUserData *ud = dynamic_cast<GeoUserData*>(N.GetVolumeField());
  if ( ud == 0 ) return;

  const GeoMesh* mesh = ud->fMesh;
  if (mesh == 0 || mesh->fNPolys == 0) return;

  // Alpha below 1 blends as the render state says, as for every glass. The colour stays current after the node.
  rd->GL()->Color(N.mColor);
  glPushAttrib(GL_CURRENT_BIT);

  const Double_t *pnts  = &mesh->fVertices[0];
  const Double_t *norms = &mesh->fNormals[0];
  const UInt_t   *pols  = &mesh->fPolyDesc[0];
  const UChar_t  *edges = &mesh->fEdgeFlags[0];
  // Edge flags keep the triangulation out of GL_LINE polygon mode.
  glBegin(GL_TRIANGLES);
  for (Int_t i = 0, j = 0; i < mesh->fNPolys; ++i, j += 4)
  {
    glNormal3dv(norms + 3 * i);
    for (Int_t k = 0; k < 3; ++k)
    {
      glEdgeFlag(edges[3 * i + k]);
      glVertex3dv(pnts + 3 * pols[j + 1 + k]);
    }
  }
  glEdgeFlag(GL_TRUE);
  glEnd();

  glPopAttrib();
}

bool ZGeoNode_GL_Rnr::Fabricate(RnrDriver* rd)
{
  ZGeoNode &N = *mZGeoNode;
  GeoUserData *ud = dynamic_cast<GeoUserData*>(N.GetVolumeField());
  const GeoMesh *mesh = ud ? ud->fMesh : 0;
  if (mesh == 0 || mesh->fNPolys == 0) return false;

  if ( ! mMeshes || mMeshes->fSerial != mesh->fSerial)
  {
    // The arrays go with the last node that holds them, while an open instanced draw may name them.
    if (mMeshes) rd->FlushBatch();
    mMeshes = shared_meshes(mesh->fSerial);
  }
  TimeStamp_t stamp = 0;
  Renderable  rable(mMeshes->Arrays(*mesh, rd->FacesAsLines(), stamp), Renderable::K_LitTriangles, this);
  rable.fMeshStamp = stamp;
  rable.fColor   = N.mColor;
  return rd->SubmitRenderable(rable);
}
