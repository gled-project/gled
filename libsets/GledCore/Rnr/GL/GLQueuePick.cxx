// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLQueuePick.h"
#include "GLRnrDriver.h"
#include "RnrRecordScribe.h"
#include <Glasses/ZNode.h>
#include <RnrBase/RnrProfile.h>

#include <TMath.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

using namespace gled;

namespace
{
  const char* const s_refusal_names[] = { "no render", "stale", "old draws", "out of view", "busy", "no pass" };

  // The corners of a camera's volume in the global frame, the near ones first, each far one 4 after its near one, and
  // the ends of its axis.
  void volume(const RnrCamera& c, HVectorD corner[8], HVectorD axis[2])
  {
    HTransD inv(c.fView);
    inv.Invert();
    const RnrProjection &F = c.fProjection;
    for (int k = 0; k < 8; ++k)
    {
      const Double_t z = k < 4 ? F.fNear : F.fFar, s = F.bOrtho ? 1 : z / F.fNear;
      corner[k] = inv.Multiply(HVectorD((k & 1 ? F.fRight : F.fLeft) * s, (k & 2 ? F.fTop : F.fBottom) * s, -z));
    }
    axis[0] = inv.Multiply(HVectorD(0, 0, -F.fNear));
    axis[1] = inv.Multiply(HVectorD(0, 0, -F.fFar));
  }

  Double_t side(const Double_t* p, const HVectorD& x) { return p[0]*x.x + p[1]*x.y + p[2]*x.z + p[3]; }

  // Whether a part of the segment from a to b is inside all planes, by clipping it to each.
  bool segment_in(const RnrFrustum& planes, const HVectorD& a, const HVectorD& b)
  {
    Double_t t0 = 0, t1 = 1;
    for (int i = 0; i < 6; ++i)
    {
      const Double_t da = side(planes.Plane(i), a), db = side(planes.Plane(i), b);
      if (da < 0 && db < 0) return false;
      if (da < 0) t0 = std::max(t0, da / (da - db));
      else if (db < 0) t1 = std::min(t1, da / (da - db));
      if (t0 > t1) return false;
    }
    return true;
  }
}

GLQueuePick::GLQueuePick(GLRnrDriver& rd) : fRD(rd)
{
  static_assert(sizeof(s_refusal_names) == R_N * sizeof(const char*), "refusal names");
  mRender = 0;
  bCulled = false;
  mOldDraws = 0;
  bCull = true;
  bExactCheck = false;
  mLastId = 0;
}

GLQueuePick::~GLQueuePick()
{
  // No context may be current here, so the buffers stay unless DropAll deleted them.
}

const char* GLQueuePick::RefusalName(Int_t why)
{
  return why >= 0 && why < R_N ? s_refusal_names[why] : "?";
}

void GLQueuePick::NoteRender()
{
  mRender = fRD.mRnrCount;
  mOldDraws = fRD.mOldDraws;
  bCulled = fRD.CullingActive() && fRD.mCullCount + fRD.mCullPartCount > 0;
  if (fRD.bCullPlanes)
  {
    mPlanes = fRD.mCullPlanes;
  }
  else
  {
    const GLRnrDriver::RenderCamera &c = fRD.mRenderCameras[0];
    HTransD clip(c.fProj);
    clip *= c.fCamera.fView;
    mPlanes = RnrFrustum(clip);
  }
}

GLQueuePick::Slot* GLQueuePick::find(UInt_t id)
{
  for (Slot &s : mSlots)
    if (s.fId == id) return &s;
  return 0;
}

void GLQueuePick::free_slot(Slot& s)
{
  if (s.fFence) glDeleteSync(s.fFence);
  s.fFence = 0;
  s.fId = 0;
  s.fItems = 0;
  s.fItemHit.clear();
  s.fHits.clear();
  s.bChecked = false;
  s.fDrawn.clear();
  s.bBox = false;
}

bool GLQueuePick::part_in_view(const RnrCamera& c) const
{
  // The axis and the four edges.
  HVectorD corner[8], axis[2];
  volume(c, corner, axis);
  if (segment_in(mPlanes, axis[0], axis[1])) return true;
  for (int k = 0; k < 4; ++k)
    if (segment_in(mPlanes, corner[k], corner[k + 4])) return true;
  return false;
}

bool GLQueuePick::whole_in_view(const RnrCamera& c) const
{
  HVectorD corner[8], axis[2];
  volume(c, corner, axis);
  for (int k = 0; k < 8; ++k)
    for (int i = 0; i < 6; ++i)
      if (side(mPlanes.Plane(i), corner[k]) < 0) return false;
  return true;
}

UInt_t GLQueuePick::Ask(const HTransD& view, bool box, Int_t& why)
{
  ++mCounts.fAsked;
  auto refuse = [&](Int_t r) { why = r; ++mCounts.fRefused[r]; return 0u; };
  if (mRender == 0) return refuse(R_NoRender);
  if (mRender != fRD.mRnrCount) return refuse(R_Stale);
  if (mOldDraws > 0) return refuse(R_OldDraws);
  const RnrCamera cam = PickCamera(view, box);
  if (bCulled && ! whole_in_view(cam)) ++mCounts.fNotWhole;
  if (bCulled && ! part_in_view(cam)) return refuse(R_OutOfView);
  Slot *s = find(0);
  if ( ! s && mSlots.size() < MaxSlots) s = &mSlots.emplace_back();
  if ( ! s) return refuse(R_Busy);

  // The pick's camera takes the place of the render's for the pass, with the render's camera origin, to which the
  // per-draw blocks are relative. The record takes the items the pass could draw and those it culled.
  UInt_t queued = 0, culled = 0;
  if (fRD.mScribe) fRD.mScribe->OpenQueuePick(32, 32);
  struct Closer
  {
    RnrRecord::Scribe *s;
    const UInt_t &items, &culled;
    ~Closer() { if (s) s->CloseQueuePick(items, culled); }
  } closer { fRD.mScribe, queued, culled };
  GLRnrDriver::RenderCamera &c0 = fRD.mRenderCameras[0];
  const GLRnrDriver::RenderCamera render = c0;
  c0 = fRD.render_camera(cam, HTransD());
  // With the size of the pass's target, 32 by 32, the cull can widen the volume's side planes in pixels.
  const RnrFrustum volume(cam.fProjection.ProjectionMatrix() * cam.fView, 32, 32);
  GLRenderQueue &q = fRD.mGLRenderQueue;
  Int_t drawn, checked = 0;
  {
    GLED_PROF_ZONE("id pass");
    if (bExactCheck) checked = q.PickQueue(32, 32, 0, s->fCheckBuffer, s->fCheckCap);
    drawn = checked < 0 ? checked : q.PickQueue(32, 32, bCull ? &volume : 0, s->fBuffer, s->fCap);
  }
  c0 = render;
  if (drawn < 0) return refuse(R_NoPass);
  queued = q.PickQueued();
  culled = q.PickCulled();
  ++mCounts.fPassed;
  mCounts.fQueued += queued;
  mCounts.fCulled += culled;
  mCounts.fDrawn += drawn;
  if (drawn > 0 || checked > 0)
  {
    s->fFence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
  }
  if (++mLastId == 0) ++mLastId;
  s->fId = mLastId;
  s->fItems = drawn > 0 || checked > 0 ? fRD.mRenderQueue.size() : 0;
  s->fItemHit.assign(s->fItems, -1);
  s->fHits.clear();
  s->bChecked = bExactCheck;
  s->bBox = box;

  // Takes the hits of the drawn items as Saturn IDs now, while their renderers surely live. An item's hit comes from
  // its renderer's lens and that lens's parents; the items of one lens share it.
  std::vector<UInt_t> slots;
  if (drawn > 0) slots = q.PickedSlots();
  if (s->bChecked)
  {
    s->fDrawn.assign(s->fItems, 0);
    for (UInt_t i : slots) s->fDrawn[i] = 1;
  }
  std::sort(slots.begin(), slots.end());
  mLensHit.clear();
  for (UInt_t i : slots)
  {
    const A_Rnr *rnr = fRD.mRenderQueue[i].fRenderable.fRnr;
    ZGlass *lens = rnr && rnr->fImg ? rnr->fImg->fLens : 0;
    if ( ! lens) continue;
    auto lh = std::find_if(mLensHit.begin(), mLensHit.end(), [&](const auto& x) { return x.first == lens; });
    if (lh == mLensHit.end())
    {
      mLenses.assign(1, lens);
      for (ZNode *n = dynamic_cast<ZNode*>(lens); n && n->GetParent(); n = n->GetParent())
        mLenses.push_back(n->GetParent());
      lh = mLensHit.insert(mLensHit.end(), { lens, (Int_t) s->fHits.size() });
      s->fHits.push_back(StackHit(mLenses, fRD.Ridden()));
    }
    s->fItemHit[i] = lh->second;
  }
  return s->fId;
}

Int_t GLQueuePick::Collect(UInt_t id, Answer& a, bool wait, UInt_t& bytes)
{
  bytes = 0;
  Slot *s = id ? find(id) : 0;
  if ( ! s) return -1;
  if (s->fFence)
  {
    const GLenum r = glClientWaitSync(s->fFence, wait ? GL_SYNC_FLUSH_COMMANDS_BIT : 0, wait ? 1000000000 : 0);
    if (r == GL_TIMEOUT_EXPIRED) return 0;
    if (r == GL_WAIT_FAILED)
    {
      Drop(id);
      return -1;
    }
  }
  const size_t n = 2 * (size_t) s->fItems;
  mDepths.resize(n);
  if (n > 0)
  {
    bytes = n * sizeof(UInt_t);
    glGetNamedBufferSubData(s->fBuffer, 0, bytes, mDepths.data());
  }
  // The exact check counts the culled items with a fragment in the pass without the cull, and the drawn items whose
  // two depths differ between the passes.
  if (s->bChecked && n > 0)
  {
    mCheckDepths.resize(n);
    glGetNamedBufferSubData(s->fCheckBuffer, 0, n * sizeof(UInt_t), mCheckDepths.data());
    bytes += n * sizeof(UInt_t);
    ++mCounts.fChecked;
    for (UInt_t i = 0; i < s->fItems; ++i)
    {
      const UInt_t *culled = &mDepths[2*i], *full = &mCheckDepths[2*i];
      if (s->fDrawn[i])
        mCounts.fCheckDiffer += culled[0] != full[0] || culled[1] != full[1];
      else
        mCounts.fCheckCulledHit += full[0] != 0xffffffff;
    }
  }
  // A record per hit, its least depth over its items, as PickById makes one per name stack.
  const size_t nh = s->fHits.size();
  std::vector<UInt_t> zmin(nh, 0xffffffff);
  std::vector<char> got(nh, 0);
  for (UInt_t i = 0; i < s->fItems; ++i)
  {
    const Int_t k = s->fItemHit[i];
    if (k < 0 || mDepths[2*i] == 0xffffffff) continue;
    zmin[k] = std::min(zmin[k], GLRnrDriver::SelectDepth(std::bit_cast<Float_t>(mDepths[2*i])));
    got[k] = 1;
  }
  // The depths as Pupil::fill_pick_lenses takes them, and its order: a later record before an earlier one of equal
  // depth.
  std::vector<std::pair<Float_t, Hit>> by_z;
  for (size_t k = nh; k-- > 0; )
  {
    if ( ! got[k]) continue;
    const Float_t z = (Float_t) zmin[k] / 0x7fffffff;
    by_z.emplace_back(z, s->fHits[k]);
    by_z.back().second.fDist = PickDist(z, s->bBox);
  }
  std::stable_sort(by_z.begin(), by_z.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
  std::vector<Hit> hits;
  for (const auto &h : by_z) hits.push_back(h.second);
  a = Choose(hits);
  ++mCounts.fServed;
  free_slot(*s);
  return 1;
}

void GLQueuePick::Drop(UInt_t id)
{
  Slot *s = id ? find(id) : 0;
  if ( ! s) return;
  ++mCounts.fDropped;
  free_slot(*s);
}

UInt_t GLQueuePick::Pending() const
{
  UInt_t n = 0;
  for (const Slot &s : mSlots)
  {
    if (s.fId) ++n;
  }
  return n;
}

void GLQueuePick::DropAll()
{
  for (Slot &s : mSlots)
  {
    if (s.fId) ++mCounts.fDropped;
    free_slot(s);
    if (s.fBuffer) glDeleteBuffers(1, &s.fBuffer);
    if (s.fCheckBuffer) glDeleteBuffers(1, &s.fCheckBuffer);
  }
  mSlots.clear();
  Forget();
}

RnrCamera GLQueuePick::PickCamera(const HTransD& view, bool box)
{
  const Double_t n = 0.05, f = 100, a = n * std::tan(0.5 * TMath::DegToRad());
  if (box) return { view, { -n, n, -n, n, -n, n, true } };
  return { view, { -a, a, -a, a, n, f, false } };
}

Double_t GLQueuePick::PickDist(Float_t z, bool box)
{
  const Double_t n = 0.05, f = 100;
  return box ? (0.5 * z - 0.5) * 2 * n : n * f / (f - 0.5 * z * (f - n));
}

GLQueuePick::Hit GLQueuePick::StackHit(const std::vector<ZGlass*>& lenses, const std::vector<RnrRiddenNode>& ridden)
{
  // Not the camera base or its parents: the headset rides them, so moving them would move the hand's place and them
  // again.
  Hit h;
  const Int_t n = lenses.size();
  for (Int_t i = 0; i < n; ++i)
  {
    ZNode *node = dynamic_cast<ZNode*>(lenses[i]);
    if ( ! node || ! node->GetParent()) continue;
    if (std::none_of(ridden.begin(), ridden.end(), [&](const RnrRiddenNode& r) { return r.fNode == node; }))
    {
      h.fNode = node->GetSaturnID();
      h.fDepth = n - i;
      break;
    }
    if ( ! h.fRidden) h.fRidden = node->GetSaturnID();
  }
  return h;
}

GLQueuePick::Answer GLQueuePick::Choose(const std::vector<Hit>& hits)
{
  Answer a;
  ID_t skipped = 0;
  Int_t depth = 0;
  for (const Hit &h : hits)
  {
    if (h.fDist > hits.front().fDist + 0.05) break;
    if (h.fNode && ( ! a.fNode || h.fDepth > depth))
    {
      a.fNode = h.fNode;
      a.fDist = h.fDist;
      depth = h.fDepth;
    }
    if (h.fRidden && ! skipped) skipped = h.fRidden;
  }
  a.fRefused = a.fNode ? 0 : skipped;
  return a;
}
