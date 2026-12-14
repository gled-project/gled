// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "SMorph_GL_Rnr.h"
#include "ZImage_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/TubeTvor_GL_Rnr.h>
#include <RnrBase/ResExtensa.h>
#include <Glasses/ZImage.h>

#include <bit>
#include <cmath>
#include <map>
#include <mutex>

using namespace gled;

namespace gled
{
  // The triangles of one shape of tube, for the morphs of that shape in all Eyes, made from the first one's tube.
  struct SMorphRexMesh
  {
    std::array<UInt_t, 16> fKey;
    REveRenderData         fMesh { "SMorph" };
    TimeStamp_t            fStamp = 0; // 0 when the tube has no quad strips to make triangles of.
  };
}

namespace
{
  typedef std::array<UInt_t, 16> Key_t;

  // Never destroyed: renderers that outlive the statics at exit still release their meshes.
  std::mutex&                                    meshes_mutex() { static auto *m = new std::mutex; return *m; }
  std::map<Key_t, std::weak_ptr<SMorphRexMesh>>& meshes()
  { static auto *m = new std::map<Key_t, std::weak_ptr<SMorphRexMesh>>; return *m; }

  // The tube's quad strips as triangles, as GL splits them: both triangles of a quad end on its last vertex, so one
  // index list serves smooth and flat shading; the tube's texture coordinates, when it has them, in uv. False for
  // rings of one vertex or of unequal sizes.
  bool tube_mesh(REveRenderData& rd, const TubeTvor& t)
  {
    typedef REveRenderData RD;
    const Int_t nr = t.mRings.size();
    for (Int_t r = 0; r + 1 < nr; ++r)
    {
      const TubeTvor::RingInfo &a = t.mRings[r], &b = t.mRings[r + 1];
      if (a.fNVert == 1 || b.fNVert == 1 || a.fNVert != b.fNVert) return false;
    }
    RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    if (t.bTexP)
    {
      RD::Entry &uv = rd.NewEntry("uv", RD::EType::kF32, 2).Role(RD::ERole::kVertex);
      uv.Push(t.mT, 2 * t.mI);
    }
    for (Int_t i = 0; i < t.mI; ++i)
    {
      // The tube's normal is the point; GL_NORMALIZE makes it a unit vector.
      const Float_t *n = t.mN + 3 * i;
      const Double_t l = std::sqrt((Double_t) n[0] * n[0] + (Double_t) n[1] * n[1] + (Double_t) n[2] * n[2]);
      pos.Push(t.mV + 3 * i, 3);
      if (l > 0)
        nrm.Push((Float_t) (n[0] / l), (Float_t) (n[1] / l), (Float_t) (n[2] / l));
      else
        nrm.Push(n, 3);
    }
    for (Int_t r = 0; r + 1 < nr; ++r)
    {
      const UInt_t a = t.mRings[r].fIndex, b = t.mRings[r + 1].fIndex;
      for (UInt_t j = 0; j < (UInt_t) t.mRings[r].fNVert; ++j)
      {
        idx.Push(a + j + 1, a + j, b + j + 1);
        idx.Push(a + j, b + j, b + j + 1);
      }
    }
    return idx.Count() > 0;
  }

  // The entry of the key, made from the tube when there is none. The key goes with the last morph that holds it.
  std::shared_ptr<SMorphRexMesh> rex_mesh(const Key_t& key, const TubeTvor& t)
  {
    std::lock_guard<std::mutex>     lock(meshes_mutex());
    std::weak_ptr<SMorphRexMesh>   &w = meshes()[key];
    std::shared_ptr<SMorphRexMesh>  m = w.lock();
    if (m) return m;
    m.reset(new SMorphRexMesh, [](SMorphRexMesh* x)
    {
      {
        std::lock_guard<std::mutex> lock(meshes_mutex());
        auto i = meshes().find(x->fKey);
        if (i != meshes().end() && i->second.expired()) meshes().erase(i);
      }
      delete x;
    });
    m->fKey = key;
    if (tube_mesh(m->fMesh, t)) m->fStamp = NewMeshStamp();
    w = m;
    return m;
  }
}

/**************************************************************************/

void SMorph_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which lets go first.
  bRexSafe = true;
  mRexKey.fill(0);
}

void SMorph_GL_Rnr::Render(RnrDriver* rd)
{
  glPushAttrib(GL_CURRENT_BIT);
  rd->GL()->Color(mSMorph->mColor);
  if(mSMorph->pTuber) TubeTvor_GL_Rnr::Render(mSMorph->pTuber);
  glPopAttrib();
}

void SMorph_GL_Rnr::Triangulate(RnrDriver* rd)
{
  ZNode_GL_Rnr::Triangulate(rd);
  SMorph &M = *mSMorph;
  M.Triangulate();

  // From the members the tube was just made from: one changed before the blended pass must not file this tube.
  auto bits = [](Float_t f) { return std::bit_cast<UInt_t>(f); };
  const bool  tex = M.bTextured;
  const Key_t key { (UInt_t) M.mTLevel, (UInt_t) M.mPLevel, bits(M.mTx), bits(M.mCx), bits(M.mRz), bits(M.mThetaMin),
                    bits(M.mThetaMax), bits(M.mPhiMean), bits(M.mPhiRange), (UInt_t) M.bEquiSurf, (UInt_t) tex,
                    tex ? bits(M.mTexX0) : 0, tex ? bits(M.mTexY0) : 0, tex ? bits(M.mTexXC) : 0,
                    tex ? bits(M.mTexYC) : 0, tex ? bits(M.mTexYOff) : 0 };
  if (key != mRexKey)
  {
    // An open row may name the mesh, which can go with this morph.
    rd->ReleaseRex();
    mRexMesh.reset();
    mRexKey = key;
  }
}

bool SMorph_GL_Rnr::Fabricate(RnrDriver* rd)
{
  SMorph &M = *mSMorph;
  if (M.pTuber == 0 || mStampTring == 0) return false;
  if ( ! mRexMesh) mRexMesh = rex_mesh(mRexKey, *M.pTuber);
  if (mRexMesh->fStamp == 0) return false;
  ResExtensa rex(&mRexMesh->fMesh, ResExtensa::K_LitTriangles, this);
  rex.fMeshStamp = mRexMesh->fStamp;
  rex.fColor     = M.mColor;
  // A tube made before the link was set has no uv, and the driver refuses its texture.
  if (M.mTexture.is_set()) rex.fTex[ResExtensa::TR_Color] = ZImage_GL_Rnr::TextureOf(rd, M.mTexture.get());
  return rd->DrawResExtensa(rex);
}

/**************************************************************************/
