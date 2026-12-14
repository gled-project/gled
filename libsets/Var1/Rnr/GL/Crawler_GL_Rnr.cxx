// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Crawler_GL_Rnr.h"
#include <Rnr/GL/TringTvor_GL_Rnr.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/ResExtensa.h>
#include <RnrBase/RnrDriver.h>
#include <GL/glew.h>

#include <cmath>

using namespace gled;


#define PARENT Extendio_GL_Rnr

namespace
{
  // A box a unit long along x from 0, 0.06 wide and high about the axis; four vertices a face, each with its
  // face's normal.
  const REveRenderData* barrel_mesh()
  {
    typedef REveRenderData RD;
    static RD s_box("barrel");
    static bool s_made = []()
    {
      RD::Entry &pos = s_box.NewEntry("pos", RD::EType::kF32, 3);
      RD::Entry &nrm = s_box.NewEntry("nrm", RD::EType::kF32, 3);
      RD::Entry &idx = s_box.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
      const Float_t lo[3] = { 0, -0.03f, -0.03f }, hi[3] = { 1, 0.03f, 0.03f };
      // A face's corners in the plane of the other two axes, counter-clockwise seen from outside.
      const int corners[2][4][2] = { { {0, 0}, {0, 1}, {1, 1}, {1, 0} }, { {0, 0}, {1, 0}, {1, 1}, {0, 1} } };
      UInt_t n = 0;
      for (int a = 0; a < 3; ++a)
      {
        const int b = (a + 1) % 3, c = (a + 2) % 3;
        for (int s = -1; s <= 1; s += 2)
        {
          for (int k = 0; k < 4; ++k)
          {
            Float_t p[3], q[3] = { 0, 0, 0 };
            p[a] = s > 0 ? hi[a] : lo[a];
            p[b] = corners[s > 0][k][0] ? hi[b] : lo[b];
            p[c] = corners[s > 0][k][1] ? hi[c] : lo[c];
            q[a] = s;
            pos.Push(p, 3);
            nrm.Push(q, 3);
          }
          idx.Push(n, n + 1, n + 2, n, n + 2, n + 3);
          n += 4;
        }
      }
      return true;
    }();
    return s_made ? &s_box : 0;
  }

  // As TringTvor_GL_Rnr::Render and TriMesh_GL_Rnr::RexMesh shade a mesh, by its own modes.
  bool shaded_flat(TringTvor* tt)
  {
    if ( ! tt) return false;
    TringTvor_GL_Rnr r(tt);
    try
    {
      r.BeginSetup();
      r.SetupStandard();
      r.EndSetup();
    }
    catch (Exc_t&)
    {
      return false;
    }
    return r.IsFlat();
  }
}

//==============================================================================

Crawler_GL_Rnr::Crawler_GL_Rnr(Crawler* idol) :
  Extendio_GL_Rnr(idol),
  mCrawler(idol)
{}

Crawler_GL_Rnr::~Crawler_GL_Rnr()
{}

//==============================================================================

void Crawler_GL_Rnr::barrel_frame(ZTrans& t) const
{
  // Aimed as Crawler::ShootLaser aims its ray, mLaserLen long.
  const Crawler  &C  = * mCrawler;
  const Double_t  p  = C.mLaserLtRt.Get(), e = C.mLaserUpDn.Get(), l = C.mLaserLen;
  const Double_t  cp = std::cos(p), sp = std::sin(p), ce = std::cos(e), se = std::sin(e);
  t.SetBaseVec(1,  l*ce*cp,  l*ce*sp, l*se);
  t.SetBaseVec(2, -l*sp,     l*cp,    0);
  t.SetBaseVec(3, -l*se*cp, -l*se*sp, l*ce);
  t.SetPos(C.mLaserBeg);
}

void Crawler_GL_Rnr::draw_barrel(RnrDriver* rd, bool flat)
{
  typedef REveRenderData RD;
  const RD        &m   = * barrel_mesh();
  const RD::Entry &idx = * m.Find("idx");
  const Float_t   *pos = reinterpret_cast<const Float_t*>(m.Find("pos")->RawData());
  const Float_t   *nrm = reinterpret_cast<const Float_t*>(m.Find("nrm")->RawData());
  const UInt_t    *ii  = reinterpret_cast<const UInt_t*>(idx.RawData());
  ZTrans t;
  barrel_frame(t);

  rd->GL()->Color(mCrawler->RefColor());
  // The frame scales the normals by mLaserLen; the shader normalises them as well.
  GL_Capability_Switch normalize(GL_NORMALIZE, true);
  GL_Enum_Holder       shade(GL_SHADE_MODEL, flat ? GL_FLAT : GL_SMOOTH, glShadeModel);
  glPushMatrix();
  glMultMatrixd(t.Array());
  glBegin(GL_TRIANGLES);
  for (size_t i = 0; i < idx.NElements(); ++i)
  {
    glNormal3fv(nrm + 3 * ii[i]);
    glVertex3fv(pos + 3 * ii[i]);
  }
  glEnd();
  glPopMatrix();
}

//==============================================================================

// void Crawler_GL_Rnr::PreDraw(RnrDriver* rd) {}

void Crawler_GL_Rnr::Draw(RnrDriver* rd)
{
  PARENT::Draw(rd);
  GET_OR_RET(TriMesh, mesh, mCrawler->GetMesh());
  draw_barrel(rd, shaded_flat(mesh->GetTTvor()));
}

bool Crawler_GL_Rnr::Fabricate(RnrDriver* rd)
{
  const bool drawn = PARENT::Fabricate(rd);
  if ( ! bRexHanded) return false;
  // Handed also when the driver refused the body, so that a receiver of the render gets it; Draw then draws
  // both. After a drawn body the driver draws it by the body's program.
  ResExtensa rex(barrel_mesh(), ResExtensa::K_LitTriangles, this);
  barrel_frame(rex.fLocal);
  rex.fShade = bRexFlat ? ResExtensa::S_Flat : ResExtensa::S_Smooth;
  rex.fColor = mCrawler->RefColor();
  rd->DrawResExtensa(rex);
  return drawn;
}

// void Crawler_GL_Rnr::PostDraw(RnrDriver* rd) {}

// void Crawler_GL_Rnr::Render(RnrDriver* rd) {}
