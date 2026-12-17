// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "TringTvor_GL_Rnr.h"
#include <GL/glew.h>

#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <Rnr/GL/SphereTrings.h>
#include <RnrBase/RnrDriver.h>
#include <RnrBase/REveRenderData.h>

#include <cmath>
#include <cstdlib>

using namespace gled;


//______________________________________________________________________________
// TringTvor_GL_Rnr
//

typedef TringTvor TT;

TringTvor_GL_Rnr::TringTvor_GL_Rnr(TringTvor* tvor) :
  mTT(*tvor), bBuffers(false)
{}

TringTvor_GL_Rnr::~TringTvor_GL_Rnr()
{
  if (bBuffers) glDeleteBuffers(B_N, mBufs);
}

void TringTvor_GL_Rnr::BeginSetup()
{
  // Clear internal state, prepare for new setup.

  mNMode = mCMode = mTMode = TT::M_None;
  mNArr  = 0;
  mCArr  = 0;
  mTArr  = 0;

  bTriangleStripsRequested = bTriangleStrips = false;
}

void TringTvor_GL_Rnr::SetupStandard(Bool_t color_p, Bool_t texture_p)
{
  // Set in accordance with default normal, color and texture modes in TringTvor.

  static const Exc_t _eh("TringTvor_GL_Rnr::SetupStandard ");

  SetNormalArray (mTT.mNormalMode);
  SetColorArray  (mTT.mColorMode);
  SetTextureArray(mTT.mTextureMode);
}

void TringTvor_GL_Rnr::SetupStandardSmooth(Bool_t color_p, Bool_t texture_p)
{
  // Set for smooth rendering -- only existing arrays from TringTvor are used.

  static const Exc_t _eh("TringTvor_GL_Rnr::SetupStandardSmooth ");

  if (mTT.HasNorms())
  {
    mNMode = TT::M_PerVertex;
    mNArr  = mTT.Norms();
  }
  else
  {
    throw _eh + "vertex normal array does not exist.";
  }

  if (color_p && mTT.HasCols())
  {
    mCMode = TT::M_PerVertex;
    mCArr  = mTT.Cols();
  }
  if (mTT.HasTexs())
  {
    mTMode = TT::M_PerVertex;
    mTArr  = mTT.Texs();
  }
}

void TringTvor_GL_Rnr::SetupStandardFlat(Bool_t color_p, Bool_t texture_p)
{
  // Set for flat rendering -- only existing arrays from TringTvor are used.

  static const Exc_t _eh("TringTvor_GL_Rnr::SetupStandardFlat ");

  if (mTT.HasTringNorms())
  {
    mNMode = TT::M_PerTriangle;
    mNArr  = mTT.TringNorms();
  }
  else
  {
    throw _eh + "triangle normal array does not exist.";
  }

  if (color_p && mTT.HasTringCols())
  {
    mCMode = TT::M_PerTriangle;
    mCArr  = mTT.TringCols();
  }
  if (mTT.HasTexs())
  {
    mTMode = TT::M_PerVertex;
    mTArr  = mTT.Texs();
  }
}

void TringTvor_GL_Rnr::SetNormalArray(TringTvor::Mode_e mode, Float_t* narr)
{
  static const Exc_t _eh("TringTvor_GL_Rnr::SetNormalArray ");

  if (mode == TT::M_PerVertex)
  {
    if (narr == 0)
    {
      if (! mTT.HasNorms())
        throw _eh + "No vertex normals.";
      narr = mTT.Norms();
    }
    mNMode = mode;
    mNArr  = narr;
  }
  else if (mode == TT::M_PerTriangle)
  {
    if (narr == 0)
    {
      if (! mTT.HasTringNorms())
        throw _eh + "No triangle normals.";
      narr = mTT.TringNorms();
    }
    mNMode = mode;
    mNArr  = narr;
  }
}

void TringTvor_GL_Rnr::SetColorArray(TringTvor::Mode_e mode, UChar_t* carr)
{
  if (carr == 0)
  {
    if      (mode == TT::M_PerVertex)   carr = mTT.Cols();
    else if (mode == TT::M_PerTriangle) carr = mTT.TringCols();
  }
  if (carr != 0)
  {
    mCMode = mode;
    mCArr  = carr;
  }
}

void TringTvor_GL_Rnr::SetTextureArray(TringTvor::Mode_e mode, Float_t* tarr)
{
  if (tarr == 0)
  {
    if      (mode == TT::M_PerVertex)   tarr = mTT.Texs();
    else if (mode == TT::M_PerTriangle) tarr = mTT.TringTexs();
  }
  if (tarr != 0)
  {
    mTMode = mode;
    mTArr  = tarr;
  }
}

void TringTvor_GL_Rnr::RequestTriangleStrips()
{
  bTriangleStripsRequested = true;
}

void TringTvor_GL_Rnr::EndSetup()
{
  // Check requested setup sanity, set rendering mode.

  static const Exc_t _eh("TringTvor_GL_Rnr::EndSetup ");

  // Check smooth / flat / mixed mode.
  if ((mNMode == TT::M_PerVertex) &&
      (mCMode == TT::M_PerVertex || mCMode == TT::M_None) &&
      (mTMode == TT::M_PerVertex || mTMode == TT::M_None))
  {
    mRenderMode = RM_Smooth;
    if (bTriangleStripsRequested && mTT.HasTrianlgeStrips())
      bTriangleStrips = true;
  }
  else if ((mNMode == TT::M_PerTriangle) &&
           (mCMode == TT::M_PerTriangle || mCMode == TT::M_None) &&
           (mTMode == TT::M_PerVertex   || mTMode == TT::M_None))
  {
    // Flat
    mRenderMode = RM_Flat;
    if (bTriangleStripsRequested && mTT.HasTrianlgeStrips())
      bTriangleStrips = true;
  }
  else
  {
    mRenderMode = RM_Mixed;
    if (bTriangleStripsRequested)
      throw _eh + "Triangle-strips requested -- not possible in mixed mode.";
  }
}

//==============================================================================

bool TringTvor_GL_Rnr::MakeArrays(Arrays& a, bool last_corner) const
{
  if (bTriangleStrips || (mRenderMode != RM_Smooth && mRenderMode != RM_Flat))
    return false;

  const Int_t    NT = mTT.mNTrings;
  const Int_t   *T  = mTT.mTrings.data();
  const Float_t *P  = mTT.mVerts.data();

  // src: the TringTvor vertex of each array vertex; owner: its flat triangle.
  std::vector<Int_t>    src(mTT.mNVerts), owner;
  std::vector<Int_t>   &idx = a.fIdx;
  std::vector<Float_t> &pos = a.fPos, &nrm = a.fNrm, &tex = a.fTex;
  std::vector<UChar_t> &col = a.fCol;
  for (Int_t v = 0; v < mTT.mNVerts; ++v) src[v] = v;
  if (mRenderMode == RM_Smooth)
  {
    idx.assign(T, T + 3*NT);
  }
  else
  {
    // GL_FLAT takes a triangle's colour and lit normal from its last vertex.
    // Each vertex serves one triangle; triangles left without one get a copy.
    owner.assign(mTT.mNVerts, -1);
    idx.resize(3*NT);
    for (Int_t t = 0; t < NT; ++t)
    {
      const Int_t *X = T + 3*t;
      Int_t k = last_corner ? 2 : 0;
      if ( ! last_corner)
        while (k < 3 && owner[X[k]] >= 0) ++k;
      Int_t pv;
      if (k < 3 && owner[X[k]] < 0)
      {
        pv = X[k];
        owner[pv] = t;
      }
      else
      {
        if ( ! last_corner) k = 0;
        pv = src.size();
        src.push_back(X[k]);
        owner.push_back(t);
      }
      idx[3*t]     = X[(k + 1) % 3];
      idx[3*t + 1] = X[(k + 2) % 3];
      idx[3*t + 2] = pv;
    }
  }

  const Int_t nv = src.size();
  pos.resize(3*nv);
  nrm.assign(3*nv, 0);
  col.clear();
  tex.clear();
  if (mCArr) col.assign(4*nv, 255);
  if (mTArr) tex.resize(2*nv);
  for (Int_t v = 0; v < nv; ++v)
  {
    const Int_t s = src[v];
    for (Int_t i = 0; i < 3; ++i) pos[3*v + i] = P[3*s + i];
    if (mTArr) for (Int_t i = 0; i < 2; ++i) tex[2*v + i] = mTArr[2*s + i];
    const Int_t o = owner.empty() ? s : owner[v];
    if (o < 0) continue;
    for (Int_t i = 0; i < 3; ++i) nrm[3*v + i] = mNArr[3*o + i];
    if (mCArr) for (Int_t i = 0; i < 4; ++i) col[4*v + i] = mCArr[4*o + i];
  }

#ifdef GLED_RNR_INSTRUMENTS
  if (RnrEnvFlag("GLED_RNR_VALIDATION", false) && ! owner.empty())
  {
    // Same corners in the same cyclic order; the last carries the triangle's attributes.
    for (Int_t t = 0; t < NT; ++t)
    {
      const Int_t *X = T + 3*t, *Y = &idx[3*t];
      bool cyc = false;
      for (Int_t r = 0; r < 3; ++r)
        cyc = cyc || (src[Y[r]] == X[0] && src[Y[(r+1)%3]] == X[1] && src[Y[(r+2)%3]] == X[2]);
      if (owner[Y[2]] != t || ! cyc || (last_corner && src[Y[2]] != X[2]))
      {
        printf("TringTvor_GL_Rnr::MakeArrays flat triangle %d not confirmed.\n", t);
        break;
      }
    }
  }
#endif
  return true;
}

void TringTvor_GL_Rnr::BuildBuffers()
{
  if (bBuffers || bTriangleStrips || (mRenderMode != RM_Smooth && mRenderMode != RM_Flat))
    return;
  if ( ! RnrEnvFlag("GLED_RNR_VBO", true))
    return;

  Arrays a;
  MakeArrays(a, false);
  const std::vector<Float_t> &pos = a.fPos, &nrm = a.fNrm, &tex = a.fTex;
  const std::vector<UChar_t> &col = a.fCol;
  const std::vector<Int_t>   &idx = a.fIdx;

  glGenBuffers(B_N, mBufs);
  glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Pos]);
  glBufferData(GL_ARRAY_BUFFER, pos.size() * sizeof(Float_t), pos.data(), GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Nrm]);
  glBufferData(GL_ARRAY_BUFFER, nrm.size() * sizeof(Float_t), nrm.data(), GL_STATIC_DRAW);
  if (mCArr)
  {
    glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Col]);
    glBufferData(GL_ARRAY_BUFFER, col.size(), col.data(), GL_STATIC_DRAW);
  }
  if (mTArr)
  {
    glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Tex]);
    glBufferData(GL_ARRAY_BUFFER, tex.size() * sizeof(Float_t), tex.data(), GL_STATIC_DRAW);
  }
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mBufs[B_Idx]);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(Int_t), idx.data(), GL_STATIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

  bBuffers = true;
}

const void* TringTvor_GL_Rnr::tring_ptr(Int_t t) const
{
  // Into the bound index buffer, or into the triangle array.
  if (bBuffers) return (const void*) (sizeof(Int_t) * 3 * size_t(t));
  return mTT.mTrings.data() + 3*t;
}

void TringTvor_GL_Rnr::BeginRender()
{
  glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);

  if (bBuffers)
  {
    glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Pos]);
    glVertexPointer(3, GL_FLOAT, 0, 0);
    glEnableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Nrm]);
    glNormalPointer(GL_FLOAT, 0, 0);
    glEnableClientState(GL_NORMAL_ARRAY);
    if (mCArr)
    {
      glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Col]);
      glColorPointer(4, GL_UNSIGNED_BYTE, 0, 0);
      glEnableClientState(GL_COLOR_ARRAY);
    }
    if (mTArr)
    {
      glBindBuffer(GL_ARRAY_BUFFER, mBufs[B_Tex]);
      glTexCoordPointer(2, GL_FLOAT, 0, 0);
      glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mBufs[B_Idx]);
    return;
  }
  glVertexPointer(3, GL_FLOAT, 0, mTT.Verts());
  glEnableClientState(GL_VERTEX_ARRAY);

  if (mNMode == TT::M_PerVertex)
  {
    glNormalPointer(GL_FLOAT, 0, mNArr);
    glEnableClientState(GL_NORMAL_ARRAY);
  }
  if (mCMode == TT::M_PerVertex)
  {
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, mCArr);
    glEnableClientState(GL_COLOR_ARRAY);
  }
  if (mTMode == TT::M_PerVertex)
  {
    glTexCoordPointer(2, GL_FLOAT, 0, mTArr);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
  }
}

void TringTvor_GL_Rnr::Render()
{
  static const Exc_t _eh("TringTvor_GL_Rnr::Render ");

  switch (mRenderMode)
  {
    case RM_Smooth: RenderSmooth(); break;
    case RM_Flat:   RenderFlat();   break;
    case RM_Mixed:  RenderMixed();  break;
    default:        throw _eh + "Bad render mode.";
  }
}

void TringTvor_GL_Rnr::RenderSmooth()
{
  render_smooth(0, mTT.mNTrings, 0, mTT.mNStrips);
}

void TringTvor_GL_Rnr::RenderFlat()
{
  render_flat(0, mTT.mNTrings, 0, mTT.mNStrips);
}

void TringTvor_GL_Rnr::RenderMixed()
{
  render_mixed(0, mTT.mNTrings);
}

void TringTvor_GL_Rnr::render_smooth(Int_t t0, Int_t nt, Int_t s0, Int_t ns)
{
  if (bTriangleStrips)
  {
    glMultiDrawElements(GL_TRIANGLE_STRIP, mTT.mStripLens + s0, GL_UNSIGNED_INT,
                        (const GLvoid**) (mTT.mStripBegs + s0), ns);
  }
  else
  {
    glDrawElements(GL_TRIANGLES, 3*nt, GL_UNSIGNED_INT, tring_ptr(t0));
  }
}

void TringTvor_GL_Rnr::render_flat(Int_t t0, Int_t nt, Int_t s0, Int_t ns)
{
  if (bBuffers)
  {
    glDrawElements(GL_TRIANGLES, 3*nt, GL_UNSIGNED_INT, tring_ptr(t0));
    return;
  }

  const Bool_t col_p = mCMode == TT::M_PerTriangle;

  if (bTriangleStrips)
  {
    for (Int_t i=s0; i<s0+ns; ++i)
    {
      glBegin(GL_TRIANGLE_STRIP);
      Int_t* idxp = mTT.mStripBegs[i];

      glArrayElement(*(idxp++));
      glArrayElement(*(idxp++));

      Int_t* tring_idxp = mTT.mStripTrings + (idxp - mTT.mStripEls);
      Int_t  n          = mTT.mStripLens[i] - 2;
      while (n-- > 0)
      {
        glNormal3fv(mTT.TriangleNormal(*tring_idxp));
        if (col_p) glColor4ubv(TriangleColor(*tring_idxp));
        ++tring_idxp;
        glArrayElement(*(idxp++));
      }
      glEnd();
    }
  }
  else
  {
    glBegin(GL_TRIANGLES);
    Int_t*   T = mTT.Trings() + 3*t0;
    Float_t* N = mNArr + 3*t0;
    UChar_t* C = col_p ? mCArr + 4*t0 : 0;
    for (Int_t t=0; t<nt; ++t)
    {
      glNormal3fv(N); N += 3;
      if (col_p) { glColor4ubv(C);  C += 4; }
      glArrayElement(T[0]);
      glArrayElement(T[1]);
      glArrayElement(T[2]);
      T += 3;
    }
    glEnd();
  }
}

void TringTvor_GL_Rnr::render_mixed(Int_t t0, Int_t nt)
{
  const Bool_t norm_p = mNMode == TT::M_PerTriangle;
  const Bool_t col_p  = mCMode == TT::M_PerTriangle;
  const Bool_t tex_p  = mTMode == TT::M_PerTriangle;

  Float_t* na = norm_p ? mNArr + 3*t0 : 0;
  UChar_t* ca = col_p  ? mCArr + 4*t0 : 0;
  Float_t* ta = tex_p  ? mTArr + 6*t0 : 0;

  glBegin(GL_TRIANGLES);
  Int_t* T = mTT.Trings() + 3*t0;

  for (Int_t t = 0; t < nt; ++t)
  {
    if (norm_p) { glNormal3fv(na); na += 3; }
    if (col_p)  { glColor4ubv(ca); ca += 4; }
    if (tex_p)  
    {
      glTexCoord2fv(ta); ta += 2;
      glArrayElement(T[0]);
      glTexCoord2fv(ta); ta += 2;
      glArrayElement(T[1]);
      glTexCoord2fv(ta); ta += 2;
      glArrayElement(T[2]);
    }
    else
    {
      glArrayElement(T[0]);
      glArrayElement(T[1]);
      glArrayElement(T[2]);
    }
    T += 3;
  }
  glEnd();
}

void TringTvor_GL_Rnr::EndRender()
{
  if (bBuffers) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
  glPopClientAttrib();
}

//==============================================================================
// Patches
//==============================================================================

bool TringTvor_GL_Rnr::faces_away(const TringTvor::Patch& p, const Double_t* e) const
{
  // Every normal of the cone points away from every point of the box's sphere.
  const Float_t *c = p.fCtrExt, *x = p.fCtrExt + 3, *a = p.fConeAxis;
  Double_t v[3] = { e[0] - e[3]*c[0], e[1] - e[3]*c[1], e[2] - e[3]*c[2] };
  Double_t vlen = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
  Double_t r    = std::sqrt(x[0]*x[0] + x[1]*x[1] + x[2]*x[2]);
  return a[0]*v[0] + a[1]*v[1] + a[2]*v[2] < - p.fConeSin * vlen - e[3] * r * (1 + p.fConeSin);
}

#ifdef GLED_RNR_INSTRUMENTS
void TringTvor_GL_Rnr::check_away(const TringTvor::Patch& p, const Double_t* e,
                                  const TString& what) const
{
  // Every triangle, by its winding, must face away from the eye.
  for (Int_t t = p.fFirstT; t < p.fFirstT + p.fNT; ++t)
  {
    const Int_t   *T  = &mTT.mTrings[3*t];
    const Float_t *v0 = &mTT.mVerts[3*T[0]], *v1 = &mTT.mVerts[3*T[1]], *v2 = &mTT.mVerts[3*T[2]];
    Double_t a[3] = { v1[0]-v0[0], v1[1]-v0[1], v1[2]-v0[2] };
    Double_t b[3] = { v2[0]-v0[0], v2[1]-v0[1], v2[2]-v0[2] };
    Double_t n[3] = { a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0] };
    Double_t u[3] = { e[0]-e[3]*v0[0], e[1]-e[3]*v0[1], e[2]-e[3]*v0[2] };
    if (n[0]*u[0] + n[1]*u[1] + n[2]*u[2] > 0)
    {
      printf("TringTvor_GL_Rnr::check_away cone cull of %s not confirmed (triangle %d).\n",
             what.Data(), t);
      return;
    }
  }
}
#endif

void TringTvor_GL_Rnr::SelectVisiblePatches(RnrDriver* rd, std::vector<Int_t>& vis,
                                            const TString& what)
{
  bool cone = false;
  if (rd->CullingActive())
  {
    GLint cull_mode, front_face;
    glGetIntegerv(GL_CULL_FACE_MODE, &cull_mode);
    glGetIntegerv(GL_FRONT_FACE,     &front_face);
    cone = glIsEnabled(GL_CULL_FACE) && cull_mode != GL_FRONT && front_face == GL_CCW;
  }
  rd->AddCulledParts(SelectPatches(rd, vis, what, cone));
}

Int_t TringTvor_GL_Rnr::SelectPatches(RnrDriver* rd, std::vector<Int_t>& vis, const TString& what, bool cone)
{
  const Int_t np = mTT.mPatches.size();
  vis.clear();
  if ( ! rd->CullingActive())
  {
    for (Int_t i = 0; i < np; ++i) vis.push_back(i);
    return 0;
  }

  Double_t eye[4];
  if (cone) rd->GetLocalEyePos(eye);

  Int_t n_culled = 0;
  for (Int_t i = 0; i < np; ++i)
  {
    const TringTvor::Patch &p = mTT.mPatches[i];
    if ( ! rd->IsVisible(p.fCtrExt))
    {
      RNR_INSTRUMENT(if (rd->ValidationOn()) rd->CheckCulled(GForm("%s patch %d", what.Data(), i), p.fCtrExt));
      ++n_culled;
    }
    else if (cone && p.fConeSin < 1 && faces_away(p, eye))
    {
      RNR_INSTRUMENT(if (rd->ValidationOn()) check_away(p, eye, GForm("%s patch %d", what.Data(), i)));
      ++n_culled;
    }
    else
    {
      vis.push_back(i);
    }
  }
  return n_culled;
}

void TringTvor_GL_Rnr::PatchRuns(const std::vector<Int_t>& vis, std::vector<std::array<Int_t, 4>>& runs,
                                 bool strips) const
{
  runs.clear();
  for (Int_t k : vis)
  {
    const TringTvor::Patch &p = mTT.mPatches[k];
    if ( ! runs.empty())
    {
      std::array<Int_t, 4> &r = runs.back();
      if (r[1] > 0 && p.fFirstT == r[0] + r[1] && ( ! strips || p.fFirstStrip == r[2] + r[3]))
      {
        r[1] += p.fNT;
        r[3] += p.fNStrips;
        continue;
      }
    }
    runs.push_back({ p.fFirstT, p.fNT, p.fFirstStrip, p.fNStrips });
  }
}

void TringTvor_GL_Rnr::RenderPatches(const std::vector<Int_t>& vis)
{
  // Adjacent patches are drawn as one run.
  const bool strips = bTriangleStrips;
  mCounts.clear();
  mOffsets.clear();
  PatchRuns(vis, mRuns, strips);
  for (const std::array<Int_t, 4> &r : mRuns)
  {
    const Int_t t0 = r[0], nt = r[1], s0 = r[2], ns = r[3];
    if (nt <= 0) continue;
    if ((mRenderMode == RM_Smooth && ! strips) || bBuffers)
    {
      mCounts.push_back(3*nt);
      mOffsets.push_back(tring_ptr(t0));
    }
    else if (mRenderMode == RM_Smooth) render_smooth(t0, nt, s0, ns);
    else if (mRenderMode == RM_Flat)   render_flat  (t0, nt, s0, ns);
    else                               render_mixed (t0, nt);
  }
  if ( ! mCounts.empty())
  {
    glMultiDrawElements(GL_TRIANGLES, (const GLsizei*) mCounts.data(), GL_UNSIGNED_INT,
                        (const GLvoid**) mOffsets.data(), mCounts.size());
  }
}


//==============================================================================
// Static, all inclusive methods
//==============================================================================

void TringTvor_GL_Rnr::Render(TringTvor* ttvor)
{
  TringTvor_GL_Rnr rnr(ttvor);

  rnr.BeginSetup();
  rnr.SetupStandard();
  rnr.EndSetup();

  GL_Enum_Holder shade(GL_SHADE_MODEL, rnr.mRenderMode == RM_Flat ? GL_FLAT : GL_SMOOTH, glShadeModel);

  rnr.BeginRender();
  rnr.Render();
  rnr.EndRender();
}

void TringTvor_GL_Rnr::Render(TringTvor* ttvor, Bool_t smoothp, Bool_t colp, Bool_t texp)
{
  TringTvor_GL_Rnr rnr(ttvor);

  rnr.BeginSetup();
  if (smoothp)
    rnr.SetupStandardSmooth(colp, texp);
  else
    rnr.SetupStandardFlat(colp, texp);
  rnr.EndSetup();

  GL_Enum_Holder shade(GL_SHADE_MODEL, smoothp ? GL_SMOOTH : GL_FLAT, glShadeModel);

  rnr.BeginRender();
  rnr.Render();
  rnr.EndRender();
}

bool TringTvor_GL_Rnr::MakeStandardArrays(TringTvor& ttvor, Arrays& a, bool& flat)
{
  TringTvor_GL_Rnr rnr(&ttvor);
  try
  {
    rnr.BeginSetup();
    rnr.SetupStandard();
    rnr.EndSetup();
  }
  catch (Exc_t&)
  {
    return false;
  }
  flat = rnr.IsFlat();
  return rnr.MakeArrays(a, true);
}

bool TringTvor_GL_Rnr::MakeRenderArrays(TringTvor& ttvor, Bool_t smoothp, Arrays& a)
{
  TringTvor_GL_Rnr rnr(&ttvor);
  try
  {
    rnr.BeginSetup();
    if (smoothp)
      rnr.SetupStandardSmooth();
    else
      rnr.SetupStandardFlat();
    rnr.EndSetup();
  }
  catch (Exc_t&)
  {
    return false;
  }
  return rnr.MakeArrays(a, true);
}

void TringTvor_GL_Rnr::FillMesh(REveRenderData& rd, const Arrays& a, bool uv)
{
  typedef REveRenderData RD;
  auto entry = [&](const char* tag, RD::EType type, int item) -> RD::Entry&
  {
    RD::Entry *e = rd.Find(tag);
    return e ? *e : rd.NewEntry(tag, type, item);
  };
  RD::Entry &pos = entry("pos", RD::EType::kF32, 3), &nrm = entry("nrm", RD::EType::kF32, 3);
  std::copy(a.fPos.begin(), a.fPos.end(), pos.Alloc<Float_t>(a.fPos.size() / 3).begin());
  std::copy(a.fNrm.begin(), a.fNrm.end(), nrm.Alloc<Float_t>(a.fNrm.size() / 3).begin());
  if ( ! a.fCol.empty())
  {
    RD::Entry &col = entry("col", RD::EType::kU8, 4);
    std::copy(a.fCol.begin(), a.fCol.end(), col.Alloc<UChar_t>(a.fCol.size() / 4).begin());
  }
  if (uv && ! a.fTex.empty())
  {
    RD::Entry &t = entry("uv", RD::EType::kF32, 2);
    std::copy(a.fTex.begin(), a.fTex.end(), t.Alloc<Float_t>(a.fTex.size() / 2).begin());
  }
  RD::Entry &idx = entry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
  std::copy(a.fIdx.begin(), a.fIdx.end(), idx.Alloc<UInt_t>(a.fIdx.size() / 3).begin());
}

//------------------------------------------------------------------------------

void TringTvor_GL_Rnr::RenderCEBBox(const Float_t* x, Float_t f, Bool_t pushpop)
{
  // Render center-extents axis-aligned bounding-box.
  // f is additional scale of the extents.

  f *= 2;
  if (pushpop) glPushMatrix();
  glTranslatef(x[0]-x[3], x[1]-x[4], x[2]-x[5]);
  glScalef(f*x[3], f*x[4], f*x[5]);
  SphereTrings::UnitFrameBox();
  if (pushpop) glPopMatrix();
}
