// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "TriMesh_GL_Rnr.h"
#include <Rnr/GL/TringTvor_GL_Rnr.h>
#include <RnrBase/ResExtensa.h>
#include <RnrBase/RnrDriver.h>

using namespace gled;

//==============================================================================

TriMesh_GL_Rnr::TriMesh_GL_Rnr(TriMesh* idol) :
  ZGlass_GL_Rnr(idol), mTriMesh(idol),
  mRexTvor(0), mRexNVerts(0), mRexNTrings(0), mRexStampTring(0), mRexStamp(0), bRexNone(false), bRexFlat(false)
{}

TriMesh_GL_Rnr::~TriMesh_GL_Rnr()
{}

//==============================================================================

const REveRenderData* TriMesh_GL_Rnr::RexMesh(RnrDriver* rd, TimeStamp_t& stamp, bool& flat)
{
  // Read without the mesh's lock, as the old draw reads it.
  TringTvor *tt = mTriMesh->GetTTvor();
  if ( ! tt) return 0;
  if (mRexMark.First(rd) &&
      (mRexStamp == 0 || tt != mRexTvor || tt->mNVerts != mRexNVerts || tt->mNTrings != mRexNTrings ||
       mTriMesh->GetStampReqTring() != mRexStampTring))
  {
    // An open row names the mesh, which is refilled or freed here.
    if (mRexMesh) rd->ReleaseRex();
    mRexTvor       = tt;
    mRexNVerts     = tt->mNVerts;
    mRexNTrings    = tt->mNTrings;
    mRexStampTring = mTriMesh->GetStampReqTring();
    mRexStamp      = NewMeshStamp();
    TringTvor_GL_Rnr::Arrays a;
    bRexNone = ! TringTvor_GL_Rnr::MakeStandardArrays(*tt, a, bRexFlat);
    if ( ! bRexNone)
    {
      if ( ! mRexMesh || (mRexMesh->Find("col") != 0) != ! a.fCol.empty())
        mRexMesh.reset(new REveRenderData("TriMesh"));
      TringTvor_GL_Rnr::FillRexMesh(*mRexMesh, a);
    }
  }
  if (bRexNone) return 0;
  stamp = mRexStamp;
  flat  = bRexFlat;
  return mRexMesh.get();
}
