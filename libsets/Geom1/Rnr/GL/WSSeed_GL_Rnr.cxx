// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "WSSeed_GL_Rnr.h"
#include "ZImage_GL_Rnr.h"
#include <Rnr/GL/TubeTvor_GL_Rnr.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <Glasses/WSPoint.h>

#include <GL/glew.h>

#include <atomic>
#include <cmath>
#include <vector>

using namespace gled;


#define PARENT ZNode_GL_Rnr

namespace
{
  std::atomic<ULong64_t>   s_tubes_built   { 0 };

  struct PointCopy
  {
    HTransD  fTrans;
    Double_t fW, fS, fT, fTwist, fStretch, fSy, fSz;
  };

  // A segment's cubic as WSPoint::Coff makes it, x(t) = A + Q t + C t^2 + R t^3, the end tangents without the
  // distance, and the chord.
  struct Segment
  {
    Double_t fQ[3], fC[3], fR[3], fTa[3], fTb[3], fP[3];

    Segment(const PointCopy& a, const PointCopy& b)
    {
      const Double_t *AT = a.fTrans.ArrT(), *AX = a.fTrans.ArrX(), *BT = b.fTrans.ArrT(), *BX = b.fTrans.ArrX();
      Double_t d2 = 0;
      for (int i = 0; i < 3; ++i) d2 += (BT[i] - AT[i]) * (BT[i] - AT[i]);
      const Double_t d = std::sqrt(d2);
      for (int i = 0; i < 3; ++i)
      {
        fP[i]  = BT[i] - AT[i];
        fQ[i]  = a.fT * d * AX[i];
        fR[i]  = b.fT * d * BX[i] - 2 * fP[i] + fQ[i];
        fC[i]  = fP[i] - fQ[i] - fR[i];
        fTa[i] = a.fT * AX[i];
        fTb[i] = b.fT * BX[i];
      }
    }

    // The tangent's direction; where it vanishes, as EvalStroke in RnrBase takes it. False when there is none.
    bool Tangent(Double_t t, Double_t* x) const
    {
      auto len2 = [&]() { return x[0]*x[0] + x[1]*x[1] + x[2]*x[2]; };
      const Double_t t2 = t * t;
      for (int i = 0; i < 3; ++i) x[i] = fQ[i] + 2 * fC[i] * t + 3 * fR[i] * t2;
      if (len2() < 1e-30) for (int i = 0; i < 3; ++i) x[i] = (1 - t) * fTa[i] + t * fTb[i];
      if (len2() < 1e-30) for (int i = 0; i < 3; ++i) x[i] = fP[i];
      const Double_t l2 = len2();
      if (l2 < 1e-30) return false;
      const Double_t l = 1 / std::sqrt(l2);
      for (int i = 0; i < 3; ++i) x[i] *= l;
      return true;
    }
  };

  // One ring of WSSeed::ring's slide, as HTransD::OrtoNorm3 makes it: x along the tangent, y made normal to it,
  // z their cross product. Where y falls on x, as in a hairpin, y comes from z; with no tangent, x stays.
  void slide(const Segment& s, Double_t t, Double_t* X, Double_t* Y, Double_t* Z)
  {
    Double_t x[3];
    if (s.Tangent(t, x)) for (int i = 0; i < 3; ++i) X[i] = x[i];
    const Double_t dp = X[0]*Y[0] + X[1]*Y[1] + X[2]*Y[2];
    Double_t y[3] = { Y[0] - X[0]*dp, Y[1] - X[1]*dp, Y[2] - X[2]*dp };
    if (y[0]*y[0] + y[1]*y[1] + y[2]*y[2] < 1e-20)
    {
      y[0] = Z[1]*X[2] - Z[2]*X[1];
      y[1] = Z[2]*X[0] - Z[0]*X[2];
      y[2] = Z[0]*X[1] - Z[1]*X[0];
    }
    const Double_t l = 1 / std::sqrt(y[0]*y[0] + y[1]*y[1] + y[2]*y[2]);
    for (int i = 0; i < 3; ++i) Y[i] = y[i] * l;
    Z[0] = X[1]*Y[2] - X[2]*Y[1];
    Z[1] = X[2]*Y[0] - X[0]*Y[2];
    Z[2] = X[0]*Y[1] - X[1]*Y[0];
  }

  // Fills the line strip as Render draws it: each segment from t = 0 in steps of 1 / t_level, then at t = 1, so inner
  // points come twice. The arithmetic uses Render's float and double types, so both ways compute the same values.
  void fill_line(REveRenderData& line, const std::vector<PointCopy>& pts, const std::vector<Segment>& segs,
                 Int_t t_level)
  {
    REveRenderData::Entry &pos = *line.Find("pos"), &uv = *line.Find("uv");
    pos.ResizeElements(0);
    uv.ResizeElements(0);
    const Float_t delta = 1.0 / t_level, max = 1 - delta / 2;
    Float_t utex = 0, vtex = 0;
    for (size_t k = 0; k < segs.size(); ++k)
    {
      const Segment &s = segs[k];
      const Double_t *A = pts[k].fTrans.ArrT();
      const Float_t stretch = pts[k].fStretch, twist = pts[k].fTwist;
      auto vertex = [&](Float_t t, Float_t u, Float_t v)
      {
        const Double_t t2 = t * t, t3 = t2 * t;
        for (int i = 0; i < 3; ++i) pos.Push(Float_t(A[i] + s.fQ[i] * t + s.fC[i] * t2 + s.fR[i] * t3));
        uv.Push(u, v);
      };
      for (Float_t t = 0; t < max; t += delta) vertex(t, utex + t * stretch, vtex + t * twist);
      utex += stretch;
      vtex += twist;
      vertex(1, utex, vtex);
    }
    for (REveRenderData::Entry *e : { &pos, &uv })
      for (Float_t *f = e->DataAs<Float_t>(), *end = f + e->NElements(); f != end; ++f)
        if ( ! std::isfinite(*f)) *f = 0;
  }
}

ULong64_t gled::WSSeedTubesBuilt()
{
  return s_tubes_built.load();
}

/**************************************************************************/

WSSeed_GL_Rnr::WSSeed_GL_Rnr(WSSeed* idol) :
  ZNode_GL_Rnr(idol), mWSSeed(idol), mStroke("stroke"), mLine("line"),
  mStrokeStamp(0), mStrokeSerial(0), bStrokeUp(false), bStrokeFat(false), bTubeStale(true)
{
  typedef REveRenderData RD;
  mStroke.NewEntry("points", RD::EType::kF32, 16).Role(RD::ERole::kInstance);
  mLine.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex).Prim(RD::EPrim::kLineStrip);
  mLine.NewEntry("uv", RD::EType::kF32, 2).Role(RD::ERole::kVertex);
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
}

/**************************************************************************/

void WSSeed_GL_Rnr::vert(WSPoint* f, Float_t t)
{
  Double_t x[3], t2 = t*t, t3 = t2*t;
  for(UInt_t i=0; i<3; i++)
    x[i] = f->mCoffs(i,0) + f->mCoffs(i,1)*t +
      f->mCoffs(i,2)*t2 + f->mCoffs(i,3)*t3;
  glVertex3dv(x);
}

/**************************************************************************/

void WSSeed_GL_Rnr::Draw(RnrDriver* rd)
{
  // The old way: the tube is built here, so that a seed drawn as a stroke builds none.
  if (bTubeStale)
  {
    mWSSeed->Triangulate();
    bTubeStale = false;
    if (mWSSeed->bFat && mWSSeed->m_num_points >= 2) ++s_tubes_built;
  }

  glMatrixMode(GL_TEXTURE);
  glPushMatrix();
  glTranslatef(mWSSeed->mTexUOffset, mWSSeed->mTexVOffset, 0);
  glScalef(mWSSeed->mTexUScale, mWSSeed->mTexVScale, 1);
  glMatrixMode(GL_MODELVIEW);

  PARENT::Draw(rd);

  glMatrixMode(GL_TEXTURE);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
}

/**************************************************************************/

void WSSeed_GL_Rnr::Render(RnrDriver* rd)
{
  // Self rendering missing. But ... self parameters also missing.

  glPushAttrib(GL_LINE_BIT | GL_CURRENT_BIT | GL_LIGHTING_BIT);

  rd->GL()->LineWidth(mWSSeed->mLineW);
  rd->GL()->Color(mWSSeed->mColor);
  if(mWSSeed->bFat) {
    if(mWSSeed->pTuber) TubeTvor_GL_Rnr::Render(mWSSeed->pTuber);
  } else {
    // The strip has no normal of its own, so it is drawn unlit, as the renderable is.
    glDisable(GL_LIGHTING);
    GMutexHolder lstlck(mWSSeed->mListMutex);
    AList::Stepper<WSPoint> s(mWSSeed);
    s.step();
    WSPoint* a = *s;

    const Float_t delta = 1.0/mWSSeed->mTLevel, max = 1 - delta/2;
    Float_t utex = 0, vtex = 0;
    glBegin(GL_LINE_STRIP);
    while(s.step()) {
      a->Coff(*s);
      for(Float_t t=0; t<max; t+=delta) {
        glTexCoord2f(utex + t*a->mStretch, vtex + t*a->mTwist);
        vert(a, t);
      }
      utex += a->mStretch; vtex += a->mTwist;
      glTexCoord2f(utex, vtex);
      vert(a, 1);
      a = *s;
    }
    glEnd();
  }

  glPopAttrib();
}

void WSSeed_GL_Rnr::Triangulate(RnrDriver* rd)
{
  ZNode_GL_Rnr::Triangulate(rd);
  bTubeStale = true;
}

/**************************************************************************/
// The stroke
/**************************************************************************/

bool WSSeed_GL_Rnr::fill_stroke()
{
  // Copies of the points, each read under its lock. A MIR can hold a point's lock while it waits for the
  // seed's, which the traversal holds; so a point that is busy leaves the stroke as it was, for the next render.
  std::vector<PointCopy> pts;
  pts.reserve(mWSSeed->m_num_points);
  for (WSPoint *p = mWSSeed->m_first_point; p != 0; p = p->mNextPoint)
  {
    if (p->mReadMutex.TryLock() != GMutex::ok) return false;
    pts.push_back({ p->RefTrans(), p->mW, p->mS, p->mT, p->mTwist, p->mStretch,
                    p->bUseScale ? p->mSy : 1.0f, p->bUseScale ? p->mSz : 1.0f });
    p->mReadMutex.Unlock();
  }
  const Int_t n = pts.size();
  if (n < 2) return false;

  std::vector<Segment> segs;
  segs.reserve(n - 1);
  for (Int_t k = 0; k < n - 1; ++k) segs.emplace_back(pts[k], pts[k + 1]);
  if ( ! mWSSeed->bFat)
  {
    fill_line(mLine, pts, segs, mWSSeed->mTLevel);
    return true;
  }

  // The up vector of a point is the frame's z axis there: the point's own, or the one WSSeed::Triangulate's
  // slide reaches with its steps, so that the stroke meets the old tube at the points.
  std::vector<Double_t> up(3 * n);
  if (mWSSeed->bUpFromPoints)
  {
    for (Int_t k = 0; k < n; ++k)
      for (int i = 0; i < 3; ++i) up[3*k + i] = pts[k].fTrans.ArrZ()[i];
  }
  else
  {
    Double_t X[3], Y[3], Z[3];
    for (int i = 0; i < 3; ++i)
    {
      X[i] = pts[0].fTrans.ArrX()[i];
      Y[i] = pts[0].fTrans.ArrY()[i];
      Z[i] = pts[0].fTrans.ArrZ()[i];
    }
    const Float_t delta = 1.0 / mWSSeed->mTLevel, max = 1 - delta / 2;
    for (Int_t k = 0; k < n - 1; ++k)
    {
      bool first = true;
      for (Float_t t = 0; t < max; t += delta)
      {
        slide(segs[k], t, X, Y, Z);
        if (first) for (int i = 0; i < 3; ++i) up[3*k + i] = Z[i];
        first = false;
      }
    }
    slide(segs[n - 2], 1, X, Y, Z);
    for (int i = 0; i < 3; ++i) up[3*(n - 1) + i] = Z[i];
  }

  const Double_t len_fac = mWSSeed->bRenormLen && mWSSeed->mTrueLength != 0 ?
                           mWSSeed->mLength / mWSSeed->mTrueLength : 1;
  std::span<Float_t> rec = mStroke.Find("points")->Alloc<Float_t>(n);
  StrokePoint       *sp  = reinterpret_cast<StrokePoint*>(rec.data());
  Double_t U = 0, V = 0;
  for (Int_t k = 0; k < n; ++k)
  {
    const PointCopy &c = pts[k];
    StrokePoint     &r = sp[k];
    for (int i = 0; i < 3; ++i)
    {
      r.fPos[i] = c.fTrans.ArrT()[i];
      r.fTan[i] = c.fT * c.fTrans.ArrX()[i];
      r.fUp[i]  = up[3*k + i];
    }
    r.fW = c.fW;
    // With the tension's sign, so that tan(S/2) |T| d is Coff's slope in t also for a negative tension.
    r.fS = c.fT < 0 ? -c.fS : c.fS;
    r.fU = U;
    r.fV = V;
    // The point's y and z scales make the sheath an ellipse; the x scale does nothing, the tension is that.
    r.fSy    = c.fSy;
    r.fSz    = c.fSz;
    r.fSpare = 0;
    U += c.fStretch * len_fac;
    V += c.fTwist;
  }
  // What a user set can be anything; nothing that is not finite reaches a buffer.
  for (Float_t &f : rec) if ( ! std::isfinite(f)) f = 0;
  return true;
}

bool WSSeed_GL_Rnr::Fabricate(RnrDriver* rd)
{
  WSSeed &s = *mWSSeed;
  if (s.m_num_points < 2 || s.mTLevel < 1 || (s.bFat && s.mPLevel < 1)) return false;

  // The stamp is taken before the points are read: a change while they are read is filled at the next render.
  const TimeStamp_t stamp = s.mStampReqTring;
  if (mStrokeSerial == 0 || stamp > mStrokeStamp || s.bUpFromPoints != bStrokeUp || s.bFat != bStrokeFat)
  {
    if (fill_stroke())
    {
      mStrokeStamp  = stamp;
      bStrokeUp     = s.bUpFromPoints;
      bStrokeFat    = s.bFat;
      mStrokeSerial = NewMeshStamp();
    }
    else if (mStrokeSerial == 0 || s.bFat != bStrokeFat)
    {
      return false;
    }
  }
  Renderable rable(bStrokeFat ? &mStroke : &mLine, bStrokeFat ? Renderable::K_Stroke : Renderable::K_LitTriangles,
                   this);
  rable.fMeshStamp = mStrokeSerial;
  if (bStrokeFat)
  {
    rable.fAlong = s.mTLevel;
    rable.fAround = s.mPLevel;
    // A pick gives the segment from point k to point k + 1 as instance k.
    rable.bPickSubIds = true;
  }
  else
  {
    rable.bUnlit = true;
  }
  rable.fColor = s.mColor;
  // The old draw sets it for a thin seed's line and for a fat one's faces drawn in line mode, as the pupil draws back
  // faces.
  rable.fLineWidth = s.mLineW;
  // Draw puts the offset and scale of U and V in GL's texture matrix.
  if (s.mTexture.is_set())
  {
    rable.fTex[Renderable::TR_Color] = ZImage_GL_Rnr::TextureOf(rd, s.mTexture.get());
    rable.fUVScale[0] = s.mTexUScale;
    rable.fUVScale[1] = s.mTexVScale;
    rable.fUVOffset[0] = s.mTexUOffset;
    rable.fUVOffset[1] = s.mTexVOffset;
  }
  return rd->SubmitRenderable(rable);
}
