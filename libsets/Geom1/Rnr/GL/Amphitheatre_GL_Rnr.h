// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_Amphitheatre_GL_RNR_H
#define Geom1_Amphitheatre_GL_RNR_H

#include <Glasses/Amphitheatre.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <RnrBase/REveRenderData.h>

#include <optional>

namespace gled {

class Amphitheatre_GL_Rnr : public ZNode_GL_Rnr {
private:
  void _init();

protected:
  Amphitheatre*  mAmphitheatre;
  GLUquadricObj* mQuadric;
  // The outlines of the stage and of one chair, as Draw's quadric draws them, and the sides and sizes they were
  // built for.
  std::optional<REveRenderData> mStageMesh, mChairMesh;
  Int_t                         mMeshSides;
  Float_t                       mStageMeshSize, mChairMeshSize;
  TimeStamp_t                   mStageMeshStamp, mChairMeshStamp;

public:
  Amphitheatre_GL_Rnr(Amphitheatre* idol) :
    ZNode_GL_Rnr(idol), mAmphitheatre(idol) { _init(); }

  //virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  //virtual void PostDraw(RnrDriver* rd);
  // Hands the stage and each chair as lines lit with the normal (0, 0, 1) that GLU sets.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass Amphitheatre_GL_Rnr

} // endnamespace gled

#endif
