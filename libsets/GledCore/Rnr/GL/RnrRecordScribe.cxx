// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "RnrRecordScribe.h"
#include <Glasses/ZNode.h>

#include <GL/glew.h>

#include <algorithm>
#include <cstdio>
#include <iterator>

using namespace gled;
using namespace gled::RnrRecord;

namespace
{
  // The record's fields of GLRenderQueue's counts, by Count_e.
  UInt_t GL::* const s_counts[] = {
    &GL::fRenders, &GL::fDrawn, &GL::fProgramBinds, &GL::fMeshBinds, &GL::fPointBinds, &GL::fRenderStateBinds,
    &GL::fFlushes, &GL::fRenderUploads, &GL::fPerDrawUploads, &GL::fScopeUploads, &GL::fLightsUploads,
    &GL::fMeshUploads, &GL::fInstancedDraws, &GL::fMultiInstanceDraws, &GL::fUniformRingWrites,
    &GL::fUniformRingWaits, &GL::fDrawCalls, &GL::fTexBinds, &GL::fTexUploads };
  static_assert(std::size(s_counts) + 1 == GLRenderQueue::RC_N && GLRenderQueue::RC_TexelUploads + 1 ==
                GLRenderQueue::RC_N, "the record's counts");
  // The record's fields of the driver's fallbacks, by GLRnrDriver::FallbackReason_e.
  UInt_t GL::* const s_fallbacks[] = {
    &GL::fFallbackDisplayList, &GL::fFallbackNoShader, &GL::fFallbackNoStack, &GL::fFallbackFrozenColour,
    &GL::fFallbackTexScope, &GL::fFallbackTexNoUV, &GL::fFallbackTexDecal, &GL::fFallbackSingular,
    &GL::fFallbackNoSteps, &GL::fFallbackPolygonMode, &GL::fFallbackTexture, &GL::fFallbackProgram };

  bool available(UInt_t q)
  {
    GLint a = 0;
    if (q) glGetQueryObjectiv(q, GL_QUERY_RESULT_AVAILABLE, &a);
    return a;
  }
}

Scribe::Scribe(const GLRnrDriver& rd, Sink_t sink) :
  mRD(rd), mSink(std::move(sink)), mOrigin(std::chrono::steady_clock::now())
{
  static_assert(std::size(s_fallbacks) == GLRnrDriver::FR_N, "the record's fallbacks");
  mKind   = K_Window;
  mEye    = 0;
  mFrames = 0;
  mTimer  = -1;
  mDepth  = 0;
  bOpen   = bLast = false;
  mPhase  = -1;
  mRingWait  = 0;
  mWalked    = 0;
  mPickBytes = rd.mGLRenderQueue.PickReadBytes();
  mPickTime  = rd.mGLRenderQueue.PickReadTime();
  mMade      = 0;
}

Double_t Scribe::now() const
{
  return std::chrono::duration<Double_t>(std::chrono::steady_clock::now() - mOrigin).count();
}

UInt_t Scribe::query()
{
  if (mTimer < 0)
  {
    mTimer = GLEW_VERSION_3_3 || GLEW_ARB_timer_query;
    if ( ! mTimer) printf("RnrRecord::Scribe: GL has no timestamp queries; the render record has no GPU times.\n");
  }
  if ( ! mTimer) return 0;
  if (mFree.empty() && mMade < MaxQueries)
  {
    GLuint q[64];
    glGenQueries(64, q);
    mFree.insert(mFree.end(), q, q + 64);
    mMade += 64;
  }
  if (mFree.empty()) return 0;
  const GLuint q = mFree.back();
  mFree.pop_back();
  glQueryCounter(q, GL_TIMESTAMP);
  return q;
}

void Scribe::stamp(Int_t p)
{
  // The phases skipped before p end where the last one ended.
  const UInt_t q = query();
  for (Int_t i = mPhase + 1; i < p; ++i)
  {
    mStamp[i + 1]      = mStamp[mPhase + 1];
    mQueries.fQ[i + 1] = mQueries.fQ[mPhase + 1];
  }
  mStamp[p + 1]      = now();
  mQueries.fQ[p + 1] = q;
  mPhase             = p;
}

void Scribe::read(Render& r, Queries& qs)
{
  // The GPU times from the queries, -1 where one is not available; the queries are freed.
  GLuint64 t[P_N + 1];
  bool     ok[P_N + 1];
  for (Int_t i = 0; i <= P_N; ++i)
  {
    ok[i] = available(qs.fQ[i]);
    if (ok[i]) glGetQueryObjectui64v(qs.fQ[i], GL_QUERY_RESULT, &t[i]);
  }
  Float_t *gpu[P_N] = { &r.fGL.fBegin, &r.fGL.fScene, &r.fGL.fTransparent, &r.fGL.fOverlay, &r.fGL.fEnd };
  for (Int_t i = 0; i < P_N; ++i)
    *gpu[i] = ok[i] && ok[i + 1] ? (t[i + 1] > t[i] ? 1e-6 * (t[i + 1] - t[i]) : 0) : -1;
  // A query whose result is pending is deleted rather than issued again.
  for (Int_t i = 0; i <= P_N; ++i)
  {
    const GLuint q = qs.fQ[i];
    if ( ! q || (i > 0 && q == qs.fQ[i - 1])) continue;
    if (ok[i])
    {
      mFree.push_back(q);
    }
    else
    {
      glDeleteQueries(1, &q);
      --mMade;
    }
  }
  qs = Queries();
}

void Scribe::read_pending(bool give_up)
{
  // Reads the frames in order while the last query of each is available or its age passes GiveUpAge; with give_up,
  // reads them all.
  for (Pending &p : mPending)
  {
    if (p.bRead) continue;
    UInt_t last = 0;
    for (const Queries &qs : p.fQueries)
      for (UInt_t q : qs.fQ)
        if (q) last = q;
    if (last && ! available(last) && ! give_up && p.fAge <= GiveUpAge) break;
    for (size_t i = 0; i < p.fFrame.fRenders.size(); ++i) read(p.fFrame.fRenders[i], p.fQueries[i]);
    p.bRead = true;
  }
}

void Scribe::settle_pick()
{
  // The readbacks since the last render closed belong to it, as the ID pass reads back after a pick's EndRender.
  const GLRenderQueue &q = mRD.mGLRenderQueue;
  if (bLast)
  {
    mRenders.back().fGL.fPickReadBytes = q.PickReadBytes() - mPickBytes;
    mRenders.back().fGL.fPickReadTime  = 1000 * (q.PickReadTime() - mPickTime);
  }
  mPickBytes = q.PickReadBytes();
  mPickTime  = q.PickReadTime();
  bLast      = false;
}

Double_t Scribe::Clock(const GTime& t) const
{
  return now() - (GTime::Now() - t).ToDouble();
}

void Scribe::Watch(const std::vector<const ZNode*>& nodes)
{
  mWatched = nodes;
  mDrawn.assign(nodes.size(), Held());
  for (size_t i = 0; i < nodes.size(); ++i) mDrawn[i].fId = nodes[i]->GetSaturnID();
}

void Scribe::drew(const ZNode* node, const HTransD& local)
{
  // Only the recorded eye renders count; the panel and the picks draw the nodes too.
  if ( ! bOpen || mDepth != 1 || mRender.fKind != K_Eye || mRender.fEye > 1) return;
  for (size_t i = 0; i < mWatched.size(); ++i)
  {
    if (mWatched[i] != node) continue;
    mDrawn[i].bDrawn[mRender.fEye] = true;
    mDrawn[i].fDrawn[mRender.fEye] = local;
  }
}

void Scribe::EndFrame(const GTime& start, Headset* part)
{
  settle_pick();
  const Double_t end = now();
  for (Pending &p : mPending) ++p.fAge;
  Pending &p = mPending.emplace_back();
  p.fFrame.fFrame   = mFrames++;
  p.fFrame.fStart   = end - (GTime::Now() - start).ToDouble();
  p.fFrame.fEnd     = end;
  if (part)
  {
    Headset &h = p.fFrame.fHeadset.emplace_back(std::move(*part));
    for (Held &x : h.fHeld)
      for (const Held &d : mDrawn)
        if (d.fId == x.fId)
          for (int e = 0; e < 2; ++e) { x.bDrawn[e] = d.bDrawn[e]; x.fDrawn[e] = d.fDrawn[e]; }
  }
  mWatched.clear();
  mDrawn.clear();
  p.fFrame.fRenders.swap(mRenders);
  p.fQueries.swap(mRenderQueries);
  read_pending(false);
  while ( ! mPending.empty() && mPending.front().bRead)
  {
    mSink(std::move(mPending.front().fFrame));
    mPending.pop_front();
  }
}

void Scribe::NewContext()
{
  for (Pending &p : mPending)
    for (Queries &qs : p.fQueries) qs = Queries();
  for (Queries &qs : mRenderQueries) qs = Queries();
  mQueries = Queries();
  mFree.clear();
  mMade = 0;
}

void Scribe::Finish(bool gl)
{
  if (gl)
  {
    glFinish();
    read_pending(true);
    for (size_t i = 0; i < mRenders.size(); ++i) read(mRenders[i], mRenderQueries[i]);
    if ( ! mFree.empty()) glDeleteQueries(mFree.size(), mFree.data());
    mFree.clear();
  }
  else
  {
    NewContext();
    read_pending(true);
  }
  for (Pending &p : mPending) mSink(std::move(p.fFrame));
  mPending.clear();
}

void Scribe::Open()
{
  settle_pick();
  if (mDepth++ > 0 || ! mRD.bCountedRender) return;
  if (mRD.bInPicking)
  {
    open(K_Pick, 0);
    return;
  }
  open(mKind, mEye);
  mKind = K_Window;
  mEye = 0;
}

void Scribe::OpenQueuePick(Short_t w, Short_t h)
{
  settle_pick();
  if (mDepth++ > 0) return;
  open(K_QueuePick, 0);
  mRender.bScene = false;
  mRender.fW = w;
  mRender.fH = h;
  stamp(P_Begin);
}

void Scribe::CloseQueuePick(UInt_t items, UInt_t culled)
{
  EndPhase(P_Scene);
  if (bOpen && mDepth == 1 && mRender.fKind == K_QueuePick)
  {
    mRender.fWalked = items;
    mRender.fCulled = culled;
  }
  Close();
}

void Scribe::open(UChar_t kind, UChar_t eye)
{
  bOpen    = true;
  mRender  = Render();
  mQueries = Queries();
  mPhase   = -1;
  mStamp[0]      = now();
  mQueries.fQ[0] = query();
  Render &r = mRender;
  r.fStart  = mStamp[0];
  r.fKind   = kind;
  r.fEye    = eye;
  r.bScene  = mRD.bSceneRender;
  GLint vp[4];
  glGetIntegerv(GL_VIEWPORT, vp);
  r.fW = vp[2];
  r.fH = vp[3];
  const GLRenderQueue &q = mRD.mGLRenderQueue;
  std::copy(q.Counts(), q.Counts() + GLRenderQueue::RC_N, mCounts);
  std::copy(mRD.mFallbacks, mRD.mFallbacks + GLRnrDriver::FR_N, mFallbacks);
  mRingWait = q.UniformRingWaitTime();
  mWalked   = 0;
}

void Scribe::EndPhase(Int_t phase)
{
  if ( ! bOpen || mDepth != 1 || phase <= mPhase || phase >= P_End) return;
  if (phase == P_Overlay) mRender.bOverlay = mRD.mWalkCount > mWalked;
  mWalked = mRD.mWalkCount;
  stamp(phase);
}

void Scribe::Close()
{
  if (mDepth > 0) --mDepth;
  if (mDepth > 0 || ! bOpen) return;
  bOpen = false;
  stamp(P_End);
  Render &r = mRender;
  Float_t *cpu[P_N] = { &r.fBegin, &r.fScene, &r.fTransparent, &r.fOverlay, &r.fEnd };
  for (Int_t i = 0; i < P_N; ++i) *cpu[i] = 1000 * (mStamp[i + 1] - mStamp[i]);
  if (r.fKind != K_QueuePick)
  {
    r.fWalked           = mRD.mWalkCount;
    r.fCulled           = mRD.mCullCount;
    r.fCulledParts      = mRD.mCullPartCount;
    r.fTransparentParts = mRD.mTransparentCount;
  }
  const GLRenderQueue &q = mRD.mGLRenderQueue;
  const ULong64_t     *c = q.Counts();
  for (size_t k = 0; k < std::size(s_counts); ++k) r.fGL.*s_counts[k] = c[k] - mCounts[k];
  r.fGL.fTexelUploads = c[GLRenderQueue::RC_TexelUploads] - mCounts[GLRenderQueue::RC_TexelUploads];
  for (Int_t k = 0; k < GLRnrDriver::FR_N; ++k) r.fGL.*s_fallbacks[k] = mRD.mFallbacks[k] - mFallbacks[k];
  r.fGL.fUniformRingWaitTime = 1000 * (q.UniformRingWaitTime() - mRingWait);
  mPickBytes = q.PickReadBytes();
  mPickTime  = q.PickReadTime();
  mRenders.push_back(r);
  mRenderQueries.push_back(mQueries);
  bLast = true;
}
