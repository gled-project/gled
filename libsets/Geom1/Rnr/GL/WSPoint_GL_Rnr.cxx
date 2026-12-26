// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WSPoint_GL_Rnr.h"
#include <Glasses/WSSeed.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>
#include <GL/glew.h>

#include <TMath.h>

#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <mutex>

using namespace gled;

namespace gled
{
  // The triangles of the collar of one pair of radii, for the points with those radii in all Eyes.
  struct WSCollarMesh
  {
    std::array<UInt_t, 2> fKey;
    REveRenderData        fMesh { "WSPoint" };
    TimeStamp_t           fStamp = 0;
  };
}

namespace
{
  typedef std::array<UInt_t, 2> Key_t;

  // The mutex and the map are never destroyed, as renderers that outlive the statics at exit still release meshes.
  std::mutex& collars_mutex()
  { static auto *m = new std::mutex; return *m; }
  std::map<Key_t, std::weak_ptr<WSCollarMesh>>& collars()
  { static auto *m = new std::map<Key_t, std::weak_ptr<WSCollarMesh>>; return *m; }

  // Render's quad strips as triangles with its vertices and normals, split as Mesa splits quads (MakeSphereMesh).
  void collar_mesh(WSCollarMesh& m)
  {
    typedef REveRenderData RD;
    const Float_t R = std::bit_cast<Float_t>(m.fKey[0]), r = std::bit_cast<Float_t>(m.fKey[1]);
    const int nR = 32, nr = 8;
    RD::Entry &pos = m.fMesh.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &nrm = m.fMesh.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &idx = m.fMesh.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    for (int i = 0; i <= nR; ++i)
    {
      const Float_t u = 2 * M_PI * i / nR, cu = std::cos(u), su = std::sin(u);
      for (int k = 0; k <= nr; ++k)
      {
        const Float_t v = 2 * M_PI * k / nr, cv = std::cos(v), sv = std::sin(v);
        pos.Push(r*sv, (R + r*cv)*cu, (R + r*cv)*su);
        nrm.Push(sv, cv*cu, cv*su);
      }
    }
    // Strip j's quad i is (a_i, b_i, a_i+1, b_i+1), a at k = j + 1 and b at k = j.
    for (int j = 0; j < nr; ++j)
    {
      for (int i = 0; i < nR; ++i)
      {
        const UInt_t a = i * (nr + 1) + j + 1, b = a - 1, a1 = a + nr + 1, b1 = b + nr + 1;
        idx.Push(a1, a, b1);
        idx.Push(a, b, b1);
      }
    }
  }

  // The mesh of the key, made when there is none. The map drops the key when the last renderer releases the mesh.
  std::shared_ptr<WSCollarMesh> shared_collar(const Key_t& key)
  {
    std::lock_guard<std::mutex> lock(collars_mutex());
    std::weak_ptr<WSCollarMesh> &w = collars()[key];
    std::shared_ptr<WSCollarMesh> m = w.lock();
    if (m) return m;
    m.reset(new WSCollarMesh, [](WSCollarMesh* x)
    {
      {
        std::lock_guard<std::mutex> lock(collars_mutex());
        auto i = collars().find(x->fKey);
        if (i != collars().end() && i->second.expired()) collars().erase(i);
      }
      delete x;
    });
    m->fKey = key;
    collar_mesh(*m);
    m->fStamp = NewMeshStamp();
    w = m;
    return m;
  }

  // The disk and the sphere that Render's GLU calls draw in a pick, made with radius 1.
  struct PickMeshes
  {
    REveRenderData fDisk { "WSPoint" }, fSphere { "WSPoint" };
    PickMeshes() { MakeDiskMesh(fDisk, 0, 1, 32, 1, 0, 360, false); MakeSphereMesh(fSphere, 1, 16, 8); }
  };
  const PickMeshes& pick_meshes() { static PickMeshes s; return s; }
}


/**************************************************************************/

WSPoint_GL_Rnr::WSPoint_GL_Rnr(WSPoint* idol) : ZNode_GL_Rnr(idol), mWSPoint(idol)
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
}

bool WSPoint_GL_Rnr::Fabricate(RnrDriver* rd)
{
  // Without a handle a point draws nothing, so the seed's stroke stays bound across its points.
  obtain_rnrmod(rd, mHandleRMS);
  ZRlHandleStyle_GL_Rnr &HS = *mHandleRMS.rnr();
  WSSeed* seed = dynamic_cast<WSSeed*>(mWSPoint->GetParent());
  if (seed == 0 || HS.HandleR() <= 0) return true;

  const Float_t r = 0.5f * HS.HandleR(), R = std::abs(mWSPoint->GetW()) + HS.HandleR();
  const Key_t key { std::bit_cast<UInt_t>(R), std::bit_cast<UInt_t>(r) };
  if ( ! mCollar || key != mCollar->fKey)
  {
    // An open instanced draw may name the old mesh, which is freed here if this renderer held it last.
    rd->FlushBatch();
    mCollar = shared_collar(key);
  }
  Renderable collar(&mCollar->fMesh, Renderable::K_LitTriangles, this);
  collar.fMeshStamp = mCollar->fStamp;
  const int xr = HS.StateOf(mWSPoint);
  if (xr >= 0)
  {
    const ZColor &x = HS.Color(xr);
    collar.fColor.rgba(x.r(), x.g(), x.b(), 1);
    // Emission takes the colour too, so the hovered collar glows whatever the lamps.
    if (xr == ZRlHandleStyle::S_Hover) collar.fExtraTrackedColorBits = 1 << 3;
  }
  else
  {
    ZColor c = seed->GetColor();
    collar.fColor.rgba(0.5f + 0.5f*c.r(), 0.5f + 0.5f*c.g(), 0.5f + 0.5f*c.b(), 1);
  }
  if ( ! rd->GL()->PickPartsP()) return rd->SubmitRenderable(collar);

  // A pick also takes the point through the collar's hole and just around it, ahead of the seed's tube, as in Render.
  // A render made with SetQueuePickable lists the disk and the sphere and does not draw them.
  const PickMeshes &pm = pick_meshes();
  Renderable disk(&pm.fDisk, Renderable::K_LitTriangles, this), sphere(&pm.fSphere, Renderable::K_LitTriangles, this);
  disk.bPickOnly = sphere.bPickOnly = ! rd->GL()->GetInPicking();
  // The ID pass draws the faces of every part filled. With bFilled, the pupil's back faces in line mode never send
  // the disk to the old way.
  disk.bFilled = true;
  disk.fLocal.RotateLF(3, 1, TMath::PiOver2());
  sphere.fLocal = disk.fLocal;
  disk.fLocal.Scale(R, R, R);
  sphere.fLocal.Scale(R + r, R + r, R + r);
  Renderable* const parts[3] = { &disk, &sphere, &collar };
  return rd->SubmitRenderables(parts, 3);
}

void WSPoint_GL_Rnr::Render(RnrDriver* rd)
{
  // A handle when the handle style above asks for one (ZRlHandleStyle): a
  // collar around the tube, in the point's y-z plane, of the width plus the
  // style's radius. In a headset session it shows what the hands do with it.
  obtain_rnrmod(rd, mHandleRMS);
  ZRlHandleStyle_GL_Rnr &HS = *mHandleRMS.rnr();
  WSSeed* seed = dynamic_cast<WSSeed*>(mWSPoint->GetParent());
  if (seed == 0 || HS.HandleR() <= 0) return;

  const Float_t r = 0.5f * HS.HandleR(), R = std::abs(mWSPoint->GetW()) + HS.HandleR();
  const int     nR = 32, nr = 8;
  GLRnrDriver  *gl = rd->GL();
  glPushAttrib(GL_CURRENT_BIT | GL_LIGHTING_BIT);
  if (gl->GetInPicking())
  {
    // Picked also through the collar's hole and just around it, before the tube.
    glPushMatrix();
    glRotatef(90, 0, 1, 0);
    gluDisk(gl->GetQuadricStd(), 0, R, nR, 1);
    gluSphere(gl->GetQuadricStd(), R + r, 16, 8);
    glPopMatrix();
  }
  const int xr = HS.StateOf(mWSPoint);
  if (xr >= 0)
  {
    const ZColor &x = HS.Color(xr);
    gl->Color(x.r(), x.g(), x.b(), 1);
    if (xr == ZRlHandleStyle::S_Hover)
    {
      // Glowing, whatever the lamps.
      const Float_t e[4] = { 0.7f * x.r(), 0.7f * x.g(), 0.7f * x.b(), 1 };
      glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, e);
    }
  }
  else
  {
    ZColor c = seed->GetColor();
    gl->Color(0.5f + 0.5f*c.r(), 0.5f + 0.5f*c.g(), 0.5f + 0.5f*c.b(), 1);
  }
  for (int j = 0; j < nr; ++j)
  {
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= nR; ++i)
    {
      const Float_t u = 2 * M_PI * i / nR, cu = std::cos(u), su = std::sin(u);
      for (int k = j + 1; k >= j; --k)
      {
        const Float_t v = 2 * M_PI * k / nr, cv = std::cos(v), sv = std::sin(v);
        glNormal3f(sv, cv*cu, cv*su);
        glVertex3f(r*sv, (R + r*cv)*cu, (R + r*cv)*su);
      }
    }
    glEnd();
  }
  glPopAttrib();
}
