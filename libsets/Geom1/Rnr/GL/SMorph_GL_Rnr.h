// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_SMorph_GL_Rnr_H
#define Geom1_SMorph_GL_Rnr_H

#include <Glasses/SMorph.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>

#include <array>
#include <memory>

namespace gled {

struct SMorphRexMesh;

class SMorph_GL_Rnr : public ZNode_GL_Rnr {
private:
  void _init();

protected:
  SMorph*       mSMorph;
  // The bytes of the members the tube was last made from, taken with it; the key of the shared meshes.
  std::array<UInt_t, 16>         mRexKey;
  std::shared_ptr<SMorphRexMesh> mRexMesh; // Shared by the morphs of the key's shape; 0 until the next Fabricate.

public:
  SMorph_GL_Rnr(SMorph* m) : ZNode_GL_Rnr(m), mSMorph(m) { _init(); }

  virtual void Render(RnrDriver* rd);
  virtual void Triangulate(RnrDriver* rd);
  // The tube as lit triangles; false for a textured morph, which Draw draws.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass SMorph_GL_Rnr

} // endnamespace gled

#endif
