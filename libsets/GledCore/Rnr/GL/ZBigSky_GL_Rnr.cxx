// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZBigSky_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>

#include <TMath.h>

#include <cmath>
#include <cstdio>

using namespace gled;

namespace
{
  typedef REveRenderData RD;

  // The gradient's texels: the horizon's step falls between two of them.
  const Int_t s_gradient_rows = 512;
  const Int_t s_slices = 64, s_stacks = 32;

  void make_sky_mesh(RD& rd)
  {
    // u: 0.5 along +x, rising from +x towards -y; v: 0 at the nadir, 1 at the zenith.
    RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &uv  = rd.NewEntry("uv",  RD::EType::kF32, 2).Role(RD::ERole::kVertex);
    RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    const Int_t S = s_slices, T = s_stacks, row = S + 1;
    for (Int_t i = 0; i <= T; ++i)
    {
      const Double_t el = TMath::Pi() * ((Double_t) i / T - 0.5);
      for (Int_t j = 0; j <= S; ++j)
      {
        // A pole's vertex of a slice takes the slice's middle u.
        const Double_t u  = (i == 0 || i == T) && j < S ? (j + 0.5) / S : (Double_t) j / S;
        const Double_t az = TMath::TwoPi() * (0.5 - u);
        const Double_t c  = i == 0 || i == T ? 0 : std::cos(el);
        const Double_t z  = i == 0 ? -1 : i == T ? 1 : std::sin(el);
        pos.Push((Float_t) (c * std::cos(az)), (Float_t) (c * std::sin(az)), (Float_t) z);
        uv.Push((Float_t) u, (Float_t) i / T);
      }
    }
    for (Int_t i = 0; i < T; ++i)
    {
      for (Int_t j = 0; j < S; ++j)
      {
        // At the poles one triangle a quad, its pole vertex a or d.
        const UInt_t a = i * row + j, b = a + 1, c = b + row, d = a + row;
        if (i == 0)
        {
          idx.Push(a, c, d);
        }
        else if (i == T - 1)
        {
          idx.Push(a, b, d);
        }
        else
        {
          idx.Push(a, b, c);
          idx.Push(a, c, d);
        }
      }
    }
  }
}

const REveRenderData* ZBigSky_GL_Rnr::SkyMesh()
{
  static RD *s_mesh = 0;
  if ( ! s_mesh)
  {
    s_mesh = new RD("ZBigSky sphere");
    make_sky_mesh(*s_mesh);
  }
  return s_mesh;
}

bool ZBigSkyTexture::WriteImage(const char* file, bool opaque) const
{
  if (fWidth <= 0 || fHeight <= 0 || (Int_t) fRGB.size() != 3 * fWidth * fHeight) return false;
  FILE *f = fopen(file, "wb");
  if ( ! f) return false;
  // A TGA of 32 bits, rows from the bottom as GL's t.
  UChar_t hd[18] = { 0 };
  hd[2]  = 2;
  hd[12] = fWidth & 0xff; hd[13] = fWidth >> 8; hd[14] = fHeight & 0xff; hd[15] = fHeight >> 8;
  hd[16] = 32; hd[17] = 8;
  std::vector<UChar_t> px(4 * (size_t) fWidth * fHeight);
  for (size_t i = 0; i < (size_t) fWidth * fHeight; ++i)
  {
    px[4*i] = fRGB[3*i + 2]; px[4*i + 1] = fRGB[3*i + 1]; px[4*i + 2] = fRGB[3*i]; px[4*i + 3] = 255;
  }
  const bool ok = fwrite(hd, 1, 18, f) == 18 && fwrite(px.data(), 1, px.size(), f) == px.size();
  return fclose(f) == 0 && ok;
}

//==============================================================================

void ZBigSky_GL_Rnr::_init()
{
  // Its PreDraw and PostDraw set GL 1's unit 0, which the renderables do not read, and tell the driver.
  bBatchSafe = true;
  bGradient  = false;
}

ZBigSky_GL_Rnr::~ZBigSky_GL_Rnr()
{
  if (mTex.fName) glDeleteTextures(1, &mTex.fName);
}

void ZBigSky_GL_Rnr::Triangulate(RnrDriver* rd)
{
  // An open instanced draw may name the texture made again here.
  rd->FlushBatch();
  const Int_t n = s_gradient_rows;
  mTex.fRGB.resize(3 * n);
  for (Int_t r = 0; r < n; ++r)
  {
    const ZColor c = mBigSky->GradientAt(TMath::Pi() * ((r + 0.5) / n - 0.5));
    for (int k = 0; k < 3; ++k)
      mTex.fRGB[3*r + k] = (UChar_t) TMath::Nint(255 * TMath::Min(1.0f, TMath::Max(0.0f, c[k])));
  }
  if (mTex.fName == 0) glGenTextures(1, &mTex.fName);
  glPushAttrib(GL_TEXTURE_BIT);
  glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
  glBindTexture(GL_TEXTURE_2D, mTex.fName);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 1, n, 0, GL_RGB, GL_UNSIGNED_BYTE, mTex.fRGB.data());
  glPopClientAttrib();
  glPopAttrib();
  mTex.fTexels = RnrTexture::T_RGB;
  mTex.fEnv    = RnrTexture::E_Modulate;
  mTex.fWidth  = 1;
  mTex.fHeight = n;
  mTex.fStamp  = NewMeshStamp();
}

//==============================================================================

void ZBigSky_GL_Rnr::PreDraw(RnrDriver* rd)
{
  if ( ! rd->GL()->GetSkyPass()) return;
  ZGlass_GL_Rnr::PreDraw(rd);
  // A linked image binds its own texture, after this PreDraw.
  bGradient = mBigSky->GetImage() == 0;
  if ( ! bGradient) return;
  if (mTex.fName == 0) Triangulate(rd);
  glPushAttrib(GL_TEXTURE_BIT);
  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, mTex.fName);
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
  rd->GL()->PushTexture(&mTex);
}

void ZBigSky_GL_Rnr::PostDraw(RnrDriver* rd)
{
  if ( ! rd->GL()->GetSkyPass()) return;
  if (bGradient)
  {
    glPopAttrib();
    rd->GL()->PopTexture(&mTex);
  }
  ZGlass_GL_Rnr::PostDraw(rd);
}

void ZBigSky_GL_Rnr::Draw(RnrDriver* rd)
{
  if ( ! rd->GL()->GetSkyPass()) return;
  GLRnrDriver *glrd = rd->GL();

  glPushAttrib(GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT | GL_POLYGON_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT);
  glDisable(GL_LIGHTING);
  glDisable(GL_FOG);
  glDisable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);
  glDisable(GL_CULL_FACE);
  glDisable(GL_BLEND);
  glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  // Near and far do not cut the sphere; the clamped depth is not used.
  const bool clamp = GLEW_VERSION_3_2 || GLEW_ARB_depth_clamp;
  if (clamp) glEnable(GL_DEPTH_CLAMP);

  ZTrans mv, proj;
  glGetDoublev(GL_MODELVIEW_MATRIX,  mv.Array());
  glGetDoublev(GL_PROJECTION_MATRIX, proj.Array());
  ZTrans sky = ViewRotation(mv) * mBigSky->RefRot();
  if ( ! clamp)
  {
    static bool s_told = false;
    if ( ! s_told) printf("ZBigSky_GL_Rnr no depth clamp in this context; the sky is drawn between near and far.\n");
    s_told = true;
    const Double_t n = proj.CM(2,3) / (proj.CM(2,2) - 1), f = proj.CM(2,3) / (proj.CM(2,2) + 1);
    const Double_t r = std::sqrt(n * f);
    sky.Scale(r, r, r);
  }
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadMatrixd(sky.Array());

  glrd->Color(mBigSky->mColor);
  const RD      &m   = *SkyMesh();
  const Float_t *pos = reinterpret_cast<const Float_t*>(m.Find("pos")->RawData());
  const Float_t *uv  = reinterpret_cast<const Float_t*>(m.Find("uv")->RawData());
  const RD::Entry &ie = *m.Find("idx");
  const UInt_t  *idx = reinterpret_cast<const UInt_t*>(ie.RawData());
  glBegin(GL_TRIANGLES);
  for (size_t i = 0; i < 3 * ie.Count(); ++i)
  {
    glTexCoord2fv(uv  + 2 * idx[i]);
    glVertex3fv  (pos + 3 * idx[i]);
  }
  glEnd();

  glPopMatrix();
  glPopAttrib();
}

bool ZBigSky_GL_Rnr::Fabricate(RnrDriver* rd)
{
  if ( ! rd->GL()->GetSkyPass()) return false;
  Renderable rable(SkyMesh(), Renderable::K_LitTriangles, this);
  rable.bUnlit = true;
  rable.fShade = Renderable::S_Smooth;
  rable.fPlace = Renderable::P_Sky;
  rable.fLocal = mBigSky->RefRot();
  rable.fColor = mBigSky->mColor;
  // The gradient's, or the linked image's, which its PreDraw told the driver.
  rable.fTex[Renderable::TR_Color] = rd->GL()->StateTracker().Unit0Texture();
  return rd->SubmitRenderable(rable);
}
