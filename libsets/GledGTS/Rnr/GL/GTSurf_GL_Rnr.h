// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GTS_GTSurf_GL_RNR_H
#define GTS_GTSurf_GL_RNR_H

#include <Glasses/GTSurf.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <RnrBase/REveRenderData.h>

#include <optional>

namespace gled {

class GTSurf_GL_Rnr : public ZNode_GL_Rnr
{
protected:
  GTSurf*       mGTSurf;

  // The arrays of the surface's renderables, each made again in place, so that the backends that keep it by its
  // address replace it.
  std::optional<REveRenderData> mFacesMesh, mPointsMesh;
  TimeStamp_t   mMeshStampTring;                 // The surface's when the arrays were made.
  TimeStamp_t   mFacesMeshStamp, mPointsMeshStamp; // Renderable::fMeshStamp of each; 0 before it is made.

  void make_faces_mesh(GTS::Mesh& m);
  void make_points_mesh(GTS::Mesh& m);

public:
  GTSurf_GL_Rnr(GTSurf* idol);

  virtual void Draw(RnrDriver* rd);
  virtual void Render(RnrDriver* rd);
  // The faces, with each face's normal at its corners, and the points, unlit: the driver draws both, or neither and
  // Draw draws both.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass GTSurf_GL_Rnr

} // endnamespace gled

#endif
