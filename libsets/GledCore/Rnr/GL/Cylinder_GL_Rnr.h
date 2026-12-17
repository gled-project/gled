// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Cylinder_GL_RNR_H
#define GledCore_Cylinder_GL_RNR_H

#include <Glasses/Cylinder.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>

#include <GL/glew.h>

#include <array>
#include <memory>

namespace gled {

struct CylinderMesh;

class Cylinder_GL_Rnr : public ZNode_GL_Rnr {
 private:
  void _init();

 protected:
  Cylinder*      mCylinder;
  GLUquadricObj* mQuadric;
  // The shared mesh of the cylinder's shape, and its key: the radii over the largest, slices, stacks, disks, height 0.
  std::array<UInt_t, 8>            mMeshKey;
  std::shared_ptr<CylinderMesh> mMesh;

 public:
  Cylinder_GL_Rnr(Cylinder* idol) :
    ZNode_GL_Rnr(idol), mCylinder(idol) { _init(); }
  virtual ~Cylinder_GL_Rnr();

  virtual void Render(RnrDriver* rd);
  virtual bool Fabricate(RnrDriver* rd);
};

} // endnamespace gled

#endif
