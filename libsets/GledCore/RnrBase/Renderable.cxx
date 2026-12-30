// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Renderable.h"
#include <Glasses/ZGlass.h>

#include <TMath.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>

using namespace gled;

TimeStamp_t gled::NewMeshStamp()
{
  static std::atomic<TimeStamp_t> s_stamp { 0 };
  return ++s_stamp;
}

//==============================================================================
// RnrProjection
//==============================================================================

HTransD RnrProjection::ProjectionMatrix() const
{
  const Double_t w = fRight - fLeft, h = fTop - fBottom, d = fFar - fNear;
  HTransD m;
  if (bOrtho)
  {
    m.CM(0,0) =  2 / w; m.CM(0,3) = -(fRight + fLeft) / w;
    m.CM(1,1) =  2 / h; m.CM(1,3) = -(fTop + fBottom) / h;
    m.CM(2,2) = -2 / d; m.CM(2,3) = -(fFar + fNear) / d;
  }
  else
  {
    m.CM(0,0) = 2 * fNear / w; m.CM(0,2) = (fRight + fLeft) / w;
    m.CM(1,1) = 2 * fNear / h; m.CM(1,2) = (fTop + fBottom) / h;
    m.CM(2,2) = -(fFar + fNear) / d; m.CM(2,3) = -2 * fFar * fNear / d;
    m.CM(3,2) = -1;                  m.CM(3,3) = 0;
  }
  return m;
}

//==============================================================================
// RnrRenderState
//==============================================================================

RnrRenderState::~RnrRenderState()
{
  for (StackTop &f : fStackTops)
    for (ZGlass *g : f.fLenses) delete g;
}

ZGlass* const* RnrRenderState::Lenses(GledNS::ClassInfo* ci) const
{
  for ( ; ci != 0; ci = ci->GetParentCI())
    for (const StackTop &f : fStackTops)
      if (f.fClass == ci) return f.fLenses.data();
  return 0;
}

//==============================================================================
// GLU's sphere on the CPU
//==============================================================================

void gled::MakeSphereMesh(REveRenderData& rd, Double_t radius, Int_t slices, Int_t stacks)
{
  typedef REveRenderData RD;

  const int cache = 240;
  if (slices >= cache) slices = cache - 1;
  if (stacks >= cache) stacks = cache - 1;
  if (slices < 2 || stacks < 1 || radius < 0.0) return;

  Float_t sin1a[cache], cos1a[cache], sin2a[cache], cos2a[cache];
  Float_t sin1b[cache], cos1b[cache], sin2b[cache], cos2b[cache];
  const Double_t pi = 3.14159265358979323846;
  for (int i = 0; i < slices; ++i)
  {
    const Float_t angle = 2 * pi * i / slices;
    sin1a[i] = sin2a[i] = std::sin((Double_t) angle);
    cos1a[i] = cos2a[i] = std::cos((Double_t) angle);
  }
  for (int j = 0; j <= stacks; ++j)
  {
    const Float_t angle = pi * j / stacks;
    sin2b[j] = std::sin((Double_t) angle);
    cos2b[j] = std::cos((Double_t) angle);
    sin1b[j] = radius * std::sin((Double_t) angle);
    cos1b[j] = radius * std::cos((Double_t) angle);
  }
  sin1b[0] = sin1b[stacks] = 0;
  sin1a[slices] = sin2a[slices] = sin1a[0];
  cos1a[slices] = cos2a[slices] = cos1a[0];

  RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
  UInt_t n_vert = 0;
  auto vertex = [&](Float_t x, Float_t y, Float_t z, Float_t nx, Float_t ny, Float_t nz)
  {
    pos.Push(x, y, z);
    nrm.Push(nx, ny, nz);
    return n_vert++;
  };
  std::map<int, UInt_t> rings;
  auto ring = [&](int j)
  {
    auto r = rings.find(j);
    if (r != rings.end()) return r->second;
    const UInt_t first = n_vert;
    for (int i = 0; i <= slices; ++i)
      vertex(sin1b[j] * sin1a[i], sin1b[j] * cos1a[i], cos1b[j], sin2a[i] * sin2b[j], cos2a[i] * sin2b[j], cos2b[j]);
    rings[j] = first;
    return first;
  };

  // The fans; GLU reads the slice cache at index stacks for the lower pole's normal, and Sphere has
  // as many stacks as slices.
  const int    sa  = stacks <= slices ? stacks : slices;
  const UInt_t top = vertex(0, 0, radius, sin2a[0] * sin2b[0], cos2a[0] * sin2b[0], cos2b[0]);
  const UInt_t r1  = ring(1);
  for (int i = slices; i > 0; --i) idx.Push(top, r1 + i, r1 + i - 1);
  const UInt_t bot = vertex(0, 0, -radius, sin2a[sa] * sin2b[stacks], cos2a[sa] * sin2b[stacks], cos2b[stacks]);
  const UInt_t rl  = ring(stacks - 1);
  for (int i = 0; i < slices; ++i) idx.Push(bot, rl + i, rl + i + 1);
  // The quad strips. Mesa splits quad (a_i, b_i, a_i+1, b_i+1) along a_i, b_i+1, and both triangles
  // end on b_i+1, the quad's provoking vertex.
  for (int j = 1; j < stacks - 1; ++j)
  {
    const UInt_t a = ring(j + 1), b = ring(j);
    for (int i = 0; i < slices; ++i)
    {
      idx.Push(a + i + 1, a + i, b + i + 1);
      idx.Push(a + i, b + i, b + i + 1);
    }
  }
}

const REveRenderData* gled::UnitSphereMesh(Int_t lod)
{
  static std::mutex                      s_mutex;
  static std::map<Int_t, REveRenderData> s_meshes;
  std::lock_guard<std::mutex> lock(s_mutex);
  auto i = s_meshes.find(lod);
  if (i == s_meshes.end())
  {
    i = s_meshes.try_emplace(lod, "sphere").first;
    MakeSphereMesh(i->second, 1, lod, lod);
  }
  return &i->second;
}

//==============================================================================
// GLU's cylinder and disk on the CPU
//==============================================================================

namespace
{
  typedef REveRenderData RD;

  struct MeshAppender
  {
    RD::Entry &fPos, &fNrm, &fIdx;

    static RD::Entry& entry(RD& rd, const char* tag, RD::EType type, int size)
    {
      RD::Entry *e = rd.Find(tag);
      return e ? *e : rd.NewEntry(tag, type, size);
    }

    MeshAppender(RD& rd) :
      fPos(entry(rd, "pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex)),
      fNrm(entry(rd, "nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex)),
      fIdx(entry(rd, "idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles)) {}

    UInt_t vertex(Float_t x, Float_t y, Float_t z, Float_t nx, Float_t ny, Float_t nz)
    {
      fPos.Push(x, y, z);
      fNrm.Push(nx, ny, nz);
      return fPos.Count() - 1;
    }

    // A quad strip from vertex s on, of n quads, as Mesa splits it: both triangles of a quad end on its last vertex.
    void quad_strip(UInt_t s, int n)
    {
      for (int i = 0; i < n; ++i, s += 2)
      {
        fIdx.Push(s + 2, s, s + 3);
        fIdx.Push(s, s + 1, s + 3);
      }
    }
  };
}

bool gled::MakeCylinderMesh(REveRenderData& rd, Double_t base, Double_t top, Double_t height, Int_t slices,
                            Int_t stacks, bool inside, Double_t z0)
{
  // The arithmetic is GLU's, in its float and double steps; the inside's normals keep the outside's z, as GLU's do.
  const int cache = 240;
  if (slices >= cache) slices = cache - 1;
  if (slices < 2 || stacks < 1 || base < 0.0 || top < 0.0 || height < 0.0) return false;
  const Float_t delta  = base - top;
  const Float_t length = std::sqrt(delta * delta + height * height);
  if (length == 0.0) return false;

  Float_t sin1[cache], cos1[cache], sin2[cache], cos2[cache];
  const Float_t z_normal = delta / length, xy_ratio = height / length;
  const Double_t pi = 3.14159265358979323846;
  for (int i = 0; i < slices; ++i)
  {
    const Float_t angle = 2 * pi * i / slices;
    sin2[i] = (inside ? -xy_ratio : xy_ratio) * std::sin((Double_t) angle);
    cos2[i] = (inside ? -xy_ratio : xy_ratio) * std::cos((Double_t) angle);
    sin1[i] = std::sin((Double_t) angle);
    cos1[i] = std::cos((Double_t) angle);
  }
  sin1[slices] = sin1[0];
  cos1[slices] = cos1[0];
  sin2[slices] = sin2[0];
  cos2[slices] = cos2[0];

  MeshAppender m(rd);
  for (int j = 0; j < stacks; ++j)
  {
    const Float_t z_low  = j * height / stacks, z_high = (j + 1) * height / stacks;
    const Float_t r_low  = base - delta * ((float) j / stacks);
    const Float_t r_high = base - delta * ((float) (j + 1) / stacks);
    UInt_t s = 0;
    for (int i = 0; i <= slices; ++i)
    {
      const Float_t r1 = inside ? r_high : r_low, r2 = inside ? r_low : r_high;
      const Float_t h1 = inside ? z_high : z_low, h2 = inside ? z_low : z_high;
      const UInt_t  v  = m.vertex(r1 * sin1[i], r1 * cos1[i], h1 + z0, sin2[i], cos2[i], z_normal);
      m.vertex(r2 * sin1[i], r2 * cos1[i], h2 + z0, sin2[i], cos2[i], z_normal);
      if (i == 0) s = v;
    }
    m.quad_strip(s, slices);
  }
  return true;
}

bool gled::MakeDiskMesh(REveRenderData& rd, Double_t inner, Double_t outer, Int_t slices, Int_t loops,
                        Double_t start, Double_t sweep, bool inside, Double_t z0)
{
  const int cache = 240;
  if (slices >= cache) slices = cache - 1;
  if (slices < 2 || loops < 1 || outer <= 0.0 || inner < 0.0 || inner > outer) return false;
  if (sweep < -360.0) sweep = 360.0;
  if (sweep > 360.0)  sweep = 360.0;
  if (sweep < 0)
  {
    start += sweep;
    sweep  = -sweep;
  }

  const Float_t  delta  = outer - inner;
  const Double_t pi     = 3.14159265358979323846;
  const Float_t  offset = start / 180.0 * pi;
  Float_t sin1[cache], cos1[cache];
  for (int i = 0; i <= slices; ++i)
  {
    const Float_t angle = offset + ((pi * sweep) / 180.0) * i / slices;
    sin1[i] = std::sin((Double_t) angle);
    cos1[i] = std::cos((Double_t) angle);
  }
  if (sweep == 360.0)
  {
    sin1[slices] = sin1[0];
    cos1[slices] = cos1[0];
  }
  const Float_t nz = inside ? -1 : 1;

  MeshAppender m(rd);
  int finish = loops;
  if (inner == 0.0)
  {
    finish = loops - 1;
    const Float_t r = outer - delta * ((float) (loops - 1) / loops);
    const UInt_t  c = m.vertex(0, 0, z0, 0, 0, nz);
    for (int k = 0; k <= slices; ++k)
    {
      const int i = inside ? k : slices - k;
      m.vertex(r * sin1[i], r * cos1[i], z0, 0, 0, nz);
    }
    for (int k = 0; k < slices; ++k) m.fIdx.Push(c, c + 1 + k, c + 2 + k);
  }
  for (int j = 0; j < finish; ++j)
  {
    const Float_t r_low  = outer - delta * ((float) j / loops);
    const Float_t r_high = outer - delta * ((float) (j + 1) / loops);
    const Float_t r1 = inside ? r_high : r_low, r2 = inside ? r_low : r_high;
    UInt_t s = 0;
    for (int i = 0; i <= slices; ++i)
    {
      const UInt_t v = m.vertex(r1 * sin1[i], r1 * cos1[i], z0, 0, 0, nz);
      m.vertex(r2 * sin1[i], r2 * cos1[i], z0, 0, 0, nz);
      if (i == 0) s = v;
    }
    m.quad_strip(s, slices);
  }
  return true;
}

//==============================================================================
// Flat triangles and their edges
//==============================================================================

void gled::MakeFlatMesh(REveRenderData& rd, const Double_t* pos, const UInt_t* idx, Int_t stride,
                        const Double_t* nrm, Int_t n_tri, const UChar_t* flags)
{
  typedef REveRenderData RD;

  RD::Entry &p = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &n = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &x = flags ? rd.NewEntry("idx", RD::EType::kU32, 2).Role(RD::ERole::kIndex).Prim(RD::EPrim::kLines) :
                         rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
  for (Int_t t = 0; t < n_tri; ++t)
  {
    const Double_t *tn = nrm + 3 * t;
    for (Int_t k = 0; k < 3; ++k)
    {
      const Double_t *v = pos + 3 * idx[stride * t + k];
      p.Push((Float_t) v[0], (Float_t) v[1], (Float_t) v[2]);
      n.Push((Float_t) tn[0], (Float_t) tn[1], (Float_t) tn[2]);
    }
    const UInt_t v0 = 3 * t;
    if (flags)
    {
      for (UInt_t k = 0; k < 3; ++k)
        if (flags[3 * t + k]) x.Push(v0 + k, v0 + (k + 1) % 3);
    }
    else
    {
      x.Push(v0, v0 + 1, v0 + 2);
    }
  }
}

//==============================================================================
// Strokes on the CPU
//==============================================================================

namespace
{
  Double_t dot3(const Double_t* a, const Double_t* b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
  Double_t len3(const Float_t* a)
  { return std::sqrt((Double_t) a[0]*a[0] + (Double_t) a[1]*a[1] + (Double_t) a[2]*a[2]); }

  void normalise3(Double_t* v)
  {
    const Double_t l = std::sqrt(dot3(v, v));
    for (int i = 0; i < 3; ++i) v[i] /= l;
  }

  // The width's slope in t at a point, from the slope per unit of length, tan(S/2), as WSPoint::Coff makes it.
  Double_t width_slope(const StrokePoint& p, Double_t d)
  {
    const Double_t h = std::clamp(0.5 * p.fS, -StrokePoint::sMaxHalfOpening, StrokePoint::sMaxHalfOpening);
    return std::tan(h) * len3(p.fTan) * d;
  }

  // A unit vector normal to the unit x, for a frame that has nothing else to turn by.
  void normal_to(const Double_t* x, Double_t* z)
  {
    int k = 0;
    for (int i = 1; i < 3; ++i) if (std::abs(x[i]) < std::abs(x[k])) k = i;
    for (int i = 0; i < 3; ++i) z[i] = (i == k) - x[i] * x[k];
    normalise3(z);
  }
}

bool gled::EvalStroke(const StrokePoint& a, const StrokePoint& b, Double_t t, Double_t around, StrokeSample& s)
{
  Double_t P[3], x[3], y[3], z[3], d2 = 0;
  for (int i = 0; i < 3; ++i)
  {
    P[i] = b.fPos[i] - a.fPos[i];
    d2  += P[i] * P[i];
  }
  if (d2 == 0) return false;

  const Double_t d = std::sqrt(d2), t2 = t * t, t3 = t2 * t;
  for (int i = 0; i < 3; ++i)
  {
    const Double_t Q = a.fTan[i] * d, R = b.fTan[i] * d - 2 * P[i] + Q, C = P[i] - Q - R;
    s.fPos[i] = a.fPos[i] + Q * t + C * t2 + R * t3;
    x[i]      = Q + 2 * C * t + 3 * R * t2;
  }
  const Double_t sa = width_slope(a, d), sb = width_slope(b, d);
  const Double_t A  = sb - 2 * (b.fW - a.fW) + sa, C = (b.fW - a.fW) - sa - A;
  const Double_t w  = a.fW + sa * t + C * t2 + A * t3;
  const Double_t dw = sa + 2 * C * t + 3 * A * t2;
  const Double_t speed = std::max(std::sqrt(dot3(x, x)), 1e-12);

  // Where the tangent vanishes, the end tangents without the distance, then the chord.
  if (dot3(x, x) < 1e-30) for (int i = 0; i < 3; ++i) x[i] = (1 - t) * a.fTan[i] + t * b.fTan[i];
  if (dot3(x, x) < 1e-30) for (int i = 0; i < 3; ++i) x[i] = P[i];
  normalise3(x);
  // The up vectors mixed and made normal to the tangent, as WSSeed::TransAtTime under UpFromPoints.
  for (int i = 0; i < 3; ++i) z[i] = (1 - t) * a.fUp[i] + t * b.fUp[i];
  const Double_t zx = dot3(z, x);
  for (int i = 0; i < 3; ++i) z[i] -= x[i] * zx;
  if (dot3(z, z) < 1e-12)
    normal_to(x, z);
  else
    normalise3(z);
  y[0] = z[1] * x[2] - z[2] * x[1];
  y[1] = z[2] * x[0] - z[0] * x[2];
  y[2] = z[0] * x[1] - z[1] * x[0];

  // The half-widths w sy and w sz along y and z; the normal of that ellipse, tilted by their slopes.
  const Double_t sy  = (1 - t) * a.fSy + t * b.fSy, sz = (1 - t) * a.fSz + t * b.fSz;
  const Double_t dsy = b.fSy - a.fSy, dsz = b.fSz - a.fSz;
  const Double_t phi = -2 * TMath::Pi() * around, c = std::cos(phi), sn = std::sin(phi);
  // Tilted by the slopes per unit of length, their derivatives in t over the axis's.
  const Double_t tilt = -(dw * sy * sz + w * (dsy * sz * c * c + sy * dsz * sn * sn)) / speed;
  for (int i = 0; i < 3; ++i)
  {
    s.fPos[i] += w * (sy * c * y[i] + sz * sn * z[i]);
    s.fNrm[i]  = tilt * x[i] + sz * c * y[i] + sy * sn * z[i];
  }
  // A scale of zero makes a ribbon, whose edges have no normal: there the radial direction.
  if (dot3(s.fNrm, s.fNrm) < 1e-20)
    for (int i = 0; i < 3; ++i) s.fNrm[i] = c * y[i] + sn * z[i];
  normalise3(s.fNrm);
  s.fU = a.fU + t * (b.fU - a.fU);
  s.fV = a.fV + t * (b.fV - a.fV) + around;
  return true;
}

void gled::MakeStrokeMesh(REveRenderData& rd, const StrokePoint* p, Int_t n, Int_t along, Int_t around)
{
  typedef REveRenderData RD;

  RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  RD::Entry &uv  = rd.NewEntry("uv",  RD::EType::kF32, 2).Role(RD::ERole::kVertex);
  RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
  if (along < 1 || around < 1) return;

  UInt_t       n_vert = 0;
  StrokeSample s;
  for (Int_t k = 0; k + 1 < n; ++k)
  {
    if ( ! EvalStroke(p[k], p[k + 1], 0, 0, s)) continue;
    const UInt_t first = n_vert;
    for (Int_t i = 0; i <= along; ++i)
    {
      for (Int_t j = 0; j <= around; ++j, ++n_vert)
      {
        EvalStroke(p[k], p[k + 1], (Double_t) i / along, (Double_t) j / around, s);
        pos.Push((Float_t) s.fPos[0], (Float_t) s.fPos[1], (Float_t) s.fPos[2]);
        nrm.Push((Float_t) s.fNrm[0], (Float_t) s.fNrm[1], (Float_t) s.fNrm[2]);
        uv.Push((Float_t) s.fU, (Float_t) s.fV);
      }
    }
    // A quad of rings i and i + 1 as GL splits it in a quad strip: both triangles end on its last vertex.
    for (Int_t i = 0; i < along; ++i)
    {
      const UInt_t r0 = first + i * (around + 1), r1 = r0 + around + 1;
      for (UInt_t j = 0; j < (UInt_t) around; ++j)
      {
        idx.Push(r0 + j + 1, r0 + j, r1 + j + 1);
        idx.Push(r0 + j, r1 + j, r1 + j + 1);
      }
    }
  }
}

HTransD gled::ViewRotation(const HTransD& view)
{
  HTransD r(view);
  for (int c = 0; c < 3; ++c)
  {
    Double_t l = 0;
    for (int i = 0; i < 3; ++i) l += r.CM(i, c) * r.CM(i, c);
    l = std::sqrt(l);
    if (l > 0)
      for (int i = 0; i < 3; ++i) r.CM(i, c) /= l;
    r.CM(c, 3) = 0;
  }
  return r;
}
