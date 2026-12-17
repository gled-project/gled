// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "TriMesh_GL_Rnr.h"
#include <Rnr/GL/TringTvor_GL_Rnr.h>
#include <RnrBase/Renderable.h>
#include <RnrBase/RnrDriver.h>

using namespace gled;

//==============================================================================

TriMesh_GL_Rnr::TriMesh_GL_Rnr(TriMesh* idol) :
  ZGlass_GL_Rnr(idol), mTriMesh(idol),
  mMeshTvor(0), mMeshNVerts(0), mMeshNTrings(0), mMeshStampTring(0), mMeshStamp(0), bMeshNone(false), bMeshFlat(false)
{}

TriMesh_GL_Rnr::~TriMesh_GL_Rnr()
{}

//==============================================================================

const REveRenderData* TriMesh_GL_Rnr::Mesh(RnrDriver* rd, TimeStamp_t& stamp, bool& flat)
{
  // Read without the mesh's lock, as the old draw reads it.
  TringTvor *tt = mTriMesh->GetTTvor();
  if ( ! tt) return 0;
  if (mMeshMark.First(rd) &&
      (mMeshStamp == 0 || tt != mMeshTvor || tt->mNVerts != mMeshNVerts || tt->mNTrings != mMeshNTrings ||
       mTriMesh->GetStampReqTring() != mMeshStampTring))
  {
    // An open instanced draw names the mesh, which is refilled or freed here.
    if (mMesh) rd->FlushBatch();
    mMeshTvor      = tt;
    mMeshNVerts    = tt->mNVerts;
    mMeshNTrings   = tt->mNTrings;
    mMeshStampTring = mTriMesh->GetStampReqTring();
    mMeshStamp     = NewMeshStamp();
    TringTvor_GL_Rnr::Arrays a;
    bMeshNone = ! TringTvor_GL_Rnr::MakeStandardArrays(*tt, a, bMeshFlat);
    if ( ! bMeshNone)
    {
      if ( ! mMesh || (mMesh->Find("col") != 0) != ! a.fCol.empty())
        mMesh.reset(new REveRenderData("TriMesh"));
      TringTvor_GL_Rnr::FillMesh(*mMesh, a);
    }
  }
  if (bMeshNone) return 0;
  stamp = mMeshStamp;
  flat  = bMeshFlat;
  return mMesh.get();
}
