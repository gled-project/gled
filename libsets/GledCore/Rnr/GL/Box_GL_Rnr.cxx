// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Box_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>
#include <GL/glew.h>

using namespace gled;


/**************************************************************************/

namespace
{
  const GLubyte I_Cube[] = { 0,1,2,3,   3,2,6,7, 2,1,5,6,
                             6,5,4,7, 7,4,0,3, 0,4,5,1 };

  const GLfloat N_Cube[][3] = { { 1,0,0}, {0,0,-1}, {0,-1,0},
                                {-1,0,0}, {0,1, 0}, {0, 0,1} };

  // Draw's box with sides 1, scaled by the renderable's transform, four vertices a face with its normal. Mesa splits a
  // quad from its first vertex, shading it flat by its last; flat, the other diagonal ends both triangles there.
  void make_box(REveRenderData& box, bool flat)
  {
    typedef REveRenderData RD;
    const Float_t h = 0.5f;
    const Float_t V[8][3] = { { h,h,h}, { h,-h,h}, { h,-h,-h}, { h,h,-h},
                              {-h,h,h}, {-h,-h,h}, {-h,-h,-h}, {-h,h,-h} };
    RD::Entry &pos = box.NewEntry("pos", RD::EType::kF32, 3);
    RD::Entry &nrm = box.NewEntry("nrm", RD::EType::kF32, 3);
    RD::Entry &idx = box.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    for (UInt_t i = 0; i < 6; ++i)
    {
      for (int j = 0; j < 4; ++j)
      {
        pos.Push(V[I_Cube[4*i + j]], 3);
        nrm.Push(N_Cube[i], 3);
      }
      const UInt_t n = 4 * i;
      if (flat)
        idx.Push(n, n + 1, n + 3, n + 1, n + 2, n + 3);
      else
        idx.Push(n, n + 1, n + 2, n, n + 2, n + 3);
    }
  }

  const REveRenderData* unit_box(bool flat)
  {
    static REveRenderData s_box("box"), s_flat("flat box");
    static bool s_made = []() { make_box(s_box, false); make_box(s_flat, true); return true; }();
    return s_made ? (flat ? &s_flat : &s_box) : 0;
  }
}

void Box_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
}

void Box_GL_Rnr::Draw(RnrDriver* rd)
{
  GLfloat a = 0.5f * mBox->mA;
  GLfloat b = 0.5f * mBox->mB;
  GLfloat c = 0.5f * mBox->mC;

  GLfloat V_Cube[][3] = { { a,b,c}, { a,-b,c}, { a,-b,-c}, { a,b,-c},
                          {-a,b,c}, {-a,-b,c}, {-a,-b,-c}, {-a,b,-c} };

  rd->GL()->Color(mBox->mColor);

  glEnableClientState(GL_VERTEX_ARRAY);
  glVertexPointer(3, GL_FLOAT, 0, V_Cube);

  glBegin(GL_QUADS);
  int idx = 0;
  for (int i=0; i<6; ++i)
  {
    glNormal3fv(N_Cube[i]);
    for (int j=0; j<4; ++j, ++idx)
      glArrayElement(I_Cube[idx]);
  }
  glEnd();

  glDisableClientState(GL_VERTEX_ARRAY);
}

bool Box_GL_Rnr::Fabricate(RnrDriver* rd)
{
  const Box &B = *mBox;
  // A side of 0 has no inverse for the normals, and a negative one would turn them, which Draw does not.
  if (B.mA <= 0 || B.mB <= 0 || B.mC <= 0) return false;
  Renderable rable(unit_box(rd->ShadesFlat()), Renderable::K_LitTriangles, this);
  rable.fLocal.Scale(B.mA, B.mB, B.mC);
  rable.fColor = B.mColor;
  return rd->SubmitRenderable(rable);
}
