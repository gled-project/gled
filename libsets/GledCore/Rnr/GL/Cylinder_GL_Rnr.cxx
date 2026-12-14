// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Cylinder_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/ResExtensa.h>

#include <TMath.h>

#include <algorithm>
#include <bit>
#include <map>
#include <mutex>

using namespace gled;

namespace gled
{
  // The triangles of one shape of cylinder, for the cylinders of that shape in all Eyes.
  struct CylinderRexMesh
  {
    std::array<UInt_t, 8> fKey;
    REveRenderData        fMesh { "Cylinder" };
    TimeStamp_t           fStamp = 0;
    bool                  bOpen  = false;
    bool                  bEmpty = true;
  };
}

namespace
{
  typedef std::array<UInt_t, 8> Key_t;

  // Never destroyed: renderers that outlive the statics at exit still release their meshes.
  std::mutex&                                      meshes_mutex() { static auto *m = new std::mutex; return *m; }
  std::map<Key_t, std::weak_ptr<CylinderRexMesh>>& meshes()
  { static auto *m = new std::map<Key_t, std::weak_ptr<CylinderRexMesh>>; return *m; }

  // Render's parts, in its order, of height 1 and the radii of the key; a part GLU refuses is left out, as by GLU.
  void cylinder_mesh(CylinderRexMesh& m)
  {
    const Key_t &k = m.fKey;
    const Float_t ib = std::bit_cast<Float_t>(k[0]), it = std::bit_cast<Float_t>(k[1]),
                  ob = std::bit_cast<Float_t>(k[2]), ot = std::bit_cast<Float_t>(k[3]);
    const Int_t   slices = k[4], stacks = k[5];
    bool          made   = false;
    if (k[7])
    {
      // Of height 0, the top disk alone.
      m.bOpen = true;
      made    = k[6] && MakeDiskMesh(m.fMesh, it, ot, slices, 1, 0, 360, false, 0);
    }
    else
    {
      if (ib != 0 || it != 0) made = MakeCylinderMesh(m.fMesh, ib, it, 1, slices, stacks, true);
      made    = MakeCylinderMesh(m.fMesh, ob, ot, 1, slices, stacks, false) || made;
      m.bOpen = ! k[6];
      if (k[6])
      {
        // An end whose disk GLU refuses is open, unless both its radii are 0.
        const bool base = MakeDiskMesh(m.fMesh, ib, ob, slices, 1, 0, 360, true, 0);
        const bool top  = MakeDiskMesh(m.fMesh, it, ot, slices, 1, 0, 360, false, 1);
        if ( ! base && (ib > 0 || ob > 0)) m.bOpen = true;
        if ( ! top  && (it > 0 || ot > 0)) m.bOpen = true;
        made = made || base || top;
      }
    }
    m.bEmpty = ! made;
  }

  // The entry of the key, made when there is none. The key goes with the last cylinder that holds it.
  std::shared_ptr<CylinderRexMesh> rex_mesh(const Key_t& key)
  {
    std::lock_guard<std::mutex>       lock(meshes_mutex());
    std::weak_ptr<CylinderRexMesh>   &w = meshes()[key];
    std::shared_ptr<CylinderRexMesh>  m = w.lock();
    if (m) return m;
    m.reset(new CylinderRexMesh, [](CylinderRexMesh* x)
    {
      {
        std::lock_guard<std::mutex> lock(meshes_mutex());
        auto i = meshes().find(x->fKey);
        if (i != meshes().end() && i->second.expired()) meshes().erase(i);
      }
      delete x;
    });
    m->fKey = key;
    cylinder_mesh(*m);
    m->fStamp = NewMeshStamp();
    w = m;
    return m;
  }
}


/**************************************************************************/

void Cylinder_GL_Rnr::_init()
{
  mQuadric = gluNewQuadric();
  gluQuadricDrawStyle(mQuadric, GLU_FILL);
  gluQuadricNormals(mQuadric, GLU_SMOOTH);
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which lets go first.
  bRexSafe = true;
  mRexKey.fill(0);
}

Cylinder_GL_Rnr::~Cylinder_GL_Rnr()
{
  gluDeleteQuadric(mQuadric);
}

/**************************************************************************/

void Cylinder_GL_Rnr::Render(RnrDriver* rd)
{
  Cylinder& C = *mCylinder;
  rd->GL()->Color(C.mColor);
  glPushMatrix();
  switch (C.mOrientation) {
  case Cylinder::O_Z: break;
  case Cylinder::O_Y: glRotatef(90, -1, 0, 0); break;
  case Cylinder::O_X: glRotatef(90,  0, 1, 0); break;
  }
  if(C.mPhiOffset != 0) glRotatef(C.mPhiOffset*360/C.mLodPhi, 0, 0, 1);
  glTranslatef(0,0,-C.mHeight/2);
  // Of height 0, the top disk alone: GLU would draw a flat wall, or none, and the two disks on each other.
  const bool disk_only = C.mHeight == 0;
  // inner cylinder
  if(!disk_only && (C.mRInBase != 0 || C.mRInTop != 0)) {
    gluQuadricOrientation(mQuadric,GLU_INSIDE);
    gluCylinder(mQuadric, C.mRInBase, C.mRInTop, C.mHeight,
                C.mLodPhi, C.mLodH);
  }
  // outer cylinder
  gluQuadricOrientation(mQuadric,GLU_OUTSIDE);
  if(!disk_only)
    gluCylinder(mQuadric, C.mROutBase, C.mROutTop, C.mHeight,
                C.mLodPhi, C.mLodH);
  // base and top plates
  if(C.bRnrDisks){
    if(!disk_only) {
      gluQuadricOrientation(mQuadric,GLU_INSIDE);
      gluDisk(mQuadric, C.mRInBase, C.mROutBase,C.mLodPhi,1);
    }
    gluQuadricOrientation(mQuadric,GLU_OUTSIDE);
    glTranslatef(0,0,C.mHeight);
    gluDisk(mQuadric, C.mRInTop,  C.mROutTop, C.mLodPhi,1);
  }
  glPopMatrix();
}


bool Cylinder_GL_Rnr::Fabricate(RnrDriver* rd)
{
  const Cylinder &C = *mCylinder;
  const Float_t r[4] = { C.mRInBase, C.mRInTop, C.mROutBase, C.mROutTop };
  const Float_t rmax = *std::max_element(r, r + 4);
  // Render's shape is scaled from the key's only with a radius above 0 and a height not below; GLU draws nothing below
  // 2 slices.
  if (C.mHeight < 0 || rmax <= 0 || *std::min_element(r, r + 4) < 0 || C.mLodPhi < 2 || C.mLodH < 1) return false;
  const bool disk_only = C.mHeight == 0;
  auto bits = [](Float_t f) { return std::bit_cast<UInt_t>(f); };
  const Key_t key { bits(r[0] / rmax), bits(r[1] / rmax), bits(r[2] / rmax), bits(r[3] / rmax), (UInt_t) C.mLodPhi,
                    (UInt_t) C.mLodH, (UInt_t) C.bRnrDisks, (UInt_t) disk_only };
  if ( ! mRexMesh || key != mRexKey)
  {
    // An open row may name the mesh, which can go with this cylinder.
    rd->ReleaseRex();
    mRexMesh = rex_mesh(key);
    mRexKey  = key;
  }
  if (mRexMesh->bEmpty) return false;
  ResExtensa rex(&mRexMesh->fMesh, ResExtensa::K_LitTriangles, this);
  rex.fMeshStamp = mRexMesh->fStamp;
  rex.fColor     = C.mColor;
  rex.bOpen      = mRexMesh->bOpen;
  ZTrans &t = rex.fLocal;
  switch (C.mOrientation) {
  case Cylinder::O_Z: break;
  case Cylinder::O_Y: t.RotateLF(2, 3, -TMath::PiOver2()); break;
  case Cylinder::O_X: t.RotateLF(3, 1,  TMath::PiOver2()); break;
  }
  if (C.mPhiOffset != 0) t.RotateLF(1, 2, (Float_t) (C.mPhiOffset*360/C.mLodPhi) * TMath::DegToRad());
  t.MoveLF(3, -C.mHeight/2);
  t.Scale(rmax, rmax, disk_only ? 1 : C.mHeight);
  return rd->DrawResExtensa(rex);
}
