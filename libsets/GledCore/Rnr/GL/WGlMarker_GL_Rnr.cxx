// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WGlMarker_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>

#include <TMath.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

using namespace gled;

namespace
{
  // The region's unit wall (radius and height 1) and ring, one pair per level of detail; never freed.
  const REveRenderData* region_mesh(Int_t lod, bool ring)
  {
    static std::mutex                      s_mutex;
    static std::map<Int_t, REveRenderData> s_meshes;
    std::lock_guard<std::mutex> lock(s_mutex);
    const Int_t key = 2 * lod + ring;
    auto i = s_meshes.find(key);
    if (i == s_meshes.end())
    {
      i = s_meshes.try_emplace(key, ring ? "WGlMarker ring" : "WGlMarker wall").first;
      if (ring) MakeDiskMesh(i->second, 0.93, 1, 4 * lod, 1, 0, 360, false);
      else      MakeCylinderMesh(i->second, 1, 1, 1, 2 * lod, 1, false);
    }
    return &i->second;
  }
}

void WGlMarker_GL_Rnr::_init()
{
  mQuadric = gluNewQuadric();
  gluQuadricDrawStyle(mQuadric, GLU_FILL);
  gluQuadricNormals(mQuadric, GLU_SMOOTH);
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
}

WGlMarker_GL_Rnr::~WGlMarker_GL_Rnr()
{
  gluDeleteQuadric(mQuadric);
}

/**************************************************************************/

bool WGlMarker_GL_Rnr::region_shows() const
{
  const WGlMarker &M = *mWGlMarker;
  return M.mRegionAlpha > 0 && M.mRegion > M.mRadius;
}

bool WGlMarker_GL_Rnr::IsBlended(RnrDriver* rd)
{
  return region_shows() || ZNode_GL_Rnr::IsBlended(rd);
}

void WGlMarker_GL_Rnr::marker_state(RnrDriver* rd, bool& inside, Float_t& s, ZColor& c)
{
  WGlMarker &M = *mWGlMarker;
  // The head in the marker's frame: the camera, or the midpoint of a headset's eyes.
  Double_t h[3];
  rd->GetLocalHeadPos(h);
  inside = std::sqrt(h[0]*h[0] + h[1]*h[1]) < M.mRegion && h[2] > -M.mRegionBelow && h[2] < M.mRegionAbove;

  s = 0;
  if (M.mPulse > 0)
  {
    const Double_t f = (inside ? 2 : 1) / M.mPulse;
    s = 0.5 + 0.5 * std::sin(TMath::TwoPi() * std::fmod(rd->FrameTime() * f, 1.0));
  }
  c = M.mColor;
  if (inside) c = 0.5f * (c + ZColor(1, 1, 1, c.a()));
}

void WGlMarker_GL_Rnr::Draw(RnrDriver* rd)
{
  WGlMarker &M = *mWGlMarker;

  // Picking takes the sphere alone, so the region hides nothing inside it.
  if (rd->GL()->GetInPicking())
  {
    gluSphere(mQuadric, M.mRadius, M.mLOD, M.mLOD);
    return;
  }

  bool    inside;
  Float_t s;
  ZColor  c;
  marker_state(rd, inside, s, c);

  glPushAttrib(GL_CURRENT_BIT | GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT |
               GL_LIGHTING_BIT | GL_POLYGON_BIT);
  glEnable(GL_CULL_FACE);
  glCullFace(GL_BACK);
  // The sphere writes depth even in the transparent pass, so it hides the ring and walls behind it.
  glDepthMask(GL_TRUE);
  rd->GL()->Color(c);
  gluSphere(mQuadric, M.mRadius * (1 + 0.15 * s), M.mLOD, M.mLOD);

  // The region, unlit: a faint wall seen from outside, and a ring on its
  // floor seen from both sides, brighter inside.
  if (region_shows())
  {
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glPushMatrix();
    glTranslated(0, 0, -M.mRegionBelow);
    rd->GL()->Color(c.r(), c.g(), c.b(), M.mRegionAlpha * (0.7 + 0.3 * s));
    gluCylinder(mQuadric, M.mRegion, M.mRegion, M.mRegionBelow + M.mRegionAbove, 2 * M.mLOD, 1);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    const Float_t ring = std::min(1.0f, M.mRegionAlpha * (inside ? 6 : 4)) * (0.8 + 0.2 * s);
    rd->GL()->Color(c.r(), c.g(), c.b(), ring);
    gluDisk(mQuadric, 0.93 * M.mRegion, M.mRegion, 4 * M.mLOD, 1);
    glPopMatrix();
  }
  glPopAttrib();
}

bool WGlMarker_GL_Rnr::Fabricate(RnrDriver* rd)
{
  WGlMarker &M = *mWGlMarker;
  typedef Renderable R;
  // Picking takes the sphere alone, as Draw does.
  if (rd->GL()->GetInPicking())
  {
    R sphere(UnitSphereMesh(M.mLOD), R::K_LitTriangles, this);
    sphere.fLocal.Scale(M.mRadius, M.mRadius, M.mRadius);
    return rd->SubmitRenderable(sphere);
  }

  bool    inside;
  Float_t s;
  ZColor  c;
  marker_state(rd, inside, s, c);

  // Picks and renders made with SetQueuePickable list a pick-only sphere of the marker's radius, because the drawn
  // sphere pulses. The drawn parts are never picked.
  R pick(UnitSphereMesh(M.mLOD), R::K_LitTriangles, this);
  pick.fLocal.Scale(M.mRadius, M.mRadius, M.mRadius);
  pick.bPickOnly = true;
  const Int_t first = rd->GL()->PickPartsP() ? 0 : 1;
  R sphere(UnitSphereMesh(M.mLOD), R::K_LitTriangles, this);
  const Double_t r = M.mRadius * (1 + 0.15 * s);
  sphere.fLocal.Scale(r, r, r);
  sphere.fColor      = c;
  sphere.fCull       = R::C_Back;
  sphere.fDepthWrite = R::D_On;
  sphere.bNoPick     = true;
  if ( ! region_shows())
  {
    R *parts[2] = { &pick, &sphere };
    return rd->SubmitRenderables(parts + first, 2 - first);
  }

  R wall(region_mesh(M.mLOD, false), R::K_LitTriangles, this), ring(region_mesh(M.mLOD, true), R::K_LitTriangles, this);
  for (R *x : { &wall, &ring })
  {
    x->bUnlit      = true;
    x->bOpen       = true;
    x->fBlend      = R::B_Alpha;
    x->fDepthWrite = R::D_Off;
    x->bNoPick     = true;
    x->fLocal.MoveLF(3, -M.mRegionBelow);
  }
  wall.fCull = R::C_Back;
  wall.fLocal.Scale(M.mRegion, M.mRegion, M.mRegionBelow + M.mRegionAbove);
  wall.fColor.rgba(c.r(), c.g(), c.b(), M.mRegionAlpha * (0.7 + 0.3 * s));
  ring.fCull   = R::C_None;
  ring.bFilled = true;
  ring.fLocal.Scale(M.mRegion, M.mRegion, 1);
  ring.fColor.rgba(c.r(), c.g(), c.b(), std::min(1.0f, M.mRegionAlpha * (inside ? 6 : 4)) * (0.8 + 0.2 * s));
  R *parts[4] = { &pick, &sphere, &wall, &ring };
  return rd->SubmitRenderables(parts + first, 4 - first);
}
