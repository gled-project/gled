// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_TriMesh_GL_RNR_H
#define Var1_TriMesh_GL_RNR_H

#include <Glasses/TriMesh.h>
#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <RnrBase/REveRenderData.h>

#include <memory>

namespace gled {

// Draws as ZGlass_GL_Rnr; keeps the renderable mesh of the TringTvor, which the lenses using the mesh share.
class TriMesh_GL_Rnr : public ZGlass_GL_Rnr
{
protected:
  TriMesh                        *mTriMesh;
  std::unique_ptr<REveRenderData> mMesh;
  TringTvor                      *mMeshTvor; // What mMesh was made of: the TringTvor, its sizes, the mesh's stamp.
  Int_t                           mMeshNVerts, mMeshNTrings;
  TimeStamp_t                     mMeshStampTring;
  TimeStamp_t                     mMeshStamp; // Renderable::fMeshStamp of mMesh; 0 before the first.
  bool                            bMeshNone; // The TringTvor's modes give no arrays.
  bool                            bMeshFlat;
  RnrRenderMark                   mMeshMark; // Its stamps are compared at the first use in a render.

public:
  TriMesh_GL_Rnr(TriMesh* idol);
  virtual ~TriMesh_GL_Rnr();

  // The arrays of the TringTvor as its own modes draw it, flat triangles lit at their last corner; made again, after
  // a flush, when the mesh's triangulation stamp moved, at most once per render. 0 for mixed modes and strips. Reads
  // no GL.
  const REveRenderData* Mesh(RnrDriver* rd, TimeStamp_t& stamp, bool& flat);

}; // endclass TriMesh_GL_Rnr

} // endnamespace gled

#endif
