// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLQueuePick_H
#define GledCore_GLQueuePick_H

#include <RnrBase/RnrDriver.h>
#include <RnrBase/Renderable.h>

#include <GL/glew.h>

#include <vector>

namespace gled {

class GLRnrDriver;

// Picks along a laser, or in a grip's box, from the render queue of the last render, when that render was made with
// GLRnrDriver::SetQueuePickable: the ID pass draws the queue's items again with the pick's camera, and a later Collect
// reads their depths back without waiting for the GPU.
// Owned by a GL driver.
class GLQueuePick
{
public:
  // Why an ask is refused: no render to pick from is noted; a render ran since; it drew the old way; it culled a lens
  // or a part and no part of the pick's volume is in its view; every slot holds an ask not collected yet; the ID pass
  // cannot run.
  enum Refusal_e { R_NoRender, R_Stale, R_OldDraws, R_OutOfView, R_Busy, R_NoPass, R_N };

  // A hit as the rule of 5 cm takes it: its distance along the pick's camera in metres; the node its lenses give, 0 for
  // none, and that node's depth among them; the first ridden node before it, 0 for none.
  struct Hit    { Double_t fDist = 0; ID_t fNode = 0; Int_t fDepth = 0; ID_t fRidden = 0; };
  // What a pick finds, as Intentio::Effector::Pick gives it, by Saturn IDs.
  struct Answer { ID_t fNode = 0, fRefused = 0; Double_t fDist = 0; };
  // Since ResetCounts: asks, answers given, asks dropped without one, refusals by reason, and the asks whose volume
  // is not wholly in view, which a test of the whole volume would refuse. The asks are the served, dropped, refused
  // and pending ones together.
  // The asks that ran the ID pass, and over them the items the pass could draw, those the pick's volume culled and
  // those drawn. The asks the exact check compared, its culled items with a fragment in the pass without the cull,
  // and its drawn items whose depths differ between the two passes.
  struct Counts
  {
    ULong64_t fAsked = 0, fServed = 0, fDropped = 0, fRefused[R_N] = {}, fNotWhole = 0;
    ULong64_t fPassed = 0, fQueued = 0, fCulled = 0, fDrawn = 0;
    ULong64_t fChecked = 0, fCheckCulledHit = 0, fCheckDiffer = 0;
  };

  GLQueuePick(GLRnrDriver& rd);
  ~GLQueuePick();

  // Notes a render to pick from, at its end: its count, old draws, whether it culled a lens or a part, and the planes
  // it culled its camera's draws by.
  void   NoteRender();
  // Forgets the noted render, as when the Eye may have deleted renderers since.
  void   Forget() { mRender = 0; }
  // With the cull, the ID pass draws only the items whose boxes may reach into the pick's volume. With the exact
  // check, each ask also draws the pass without the cull, and Collect compares the two item by item.
  void   SetCull(bool on)       { bCull = on; }
  void   SetExactCheck(bool on) { bExactCheck = on; }
  bool   GetExactCheck() const  { return bExactCheck; }
  // Issues the pick of a camera with this view over the noted render's queue, along its laser or, with box, in the
  // cube about its origin (PickCamera). Returns the ask's number, or 0 when it refuses, with the reason in why.
  UInt_t Ask(const HTransD& view, bool box, Int_t& why);
  // Gives the answer of an ask when its readback is done and frees the ask: 1 with the answer in a, 0 while not done,
  // -1 for an ask not held. With wait it waits for the GPU. bytes gets the bytes read back.
  Int_t  Collect(UInt_t id, Answer& a, bool wait, UInt_t& bytes);
  // Drops an ask, or all of them and their buffers, without an answer. The pupils' share group must be current.
  void   Drop(UInt_t id);
  void   DropAll();

  const Counts& GetCounts() const { return mCounts; }
  // Starts new counts, in which the asks still pending count as asked.
  void          ResetCounts()     { mCounts = Counts(); mCounts.fAsked = Pending(); }
  // Counts the asks that were not refused and are not yet served or dropped.
  UInt_t        Pending() const;
  static const char* RefusalName(Int_t why);

  // The camera of a headset's pick with this view: the laser's frustum, 1 degree across from 0.05 to 100 m, or with
  // box an orthographic box of 5 cm each way.
  static RnrCamera PickCamera(const HTransD& view, bool box);
  // The distance in metres along the pick's camera to a selection depth in [0, 2].
  static Double_t  PickDist(Float_t z, bool box);
  // The hit of a name stack's lenses, or of a lens and its parents, innermost first: the first ZNode with a parent that
  // the headset does not ride, its depth counted from the outermost lens as 1, and the first ridden node before it.
  static Hit       StackHit(const std::vector<ZGlass*>& lenses, const std::vector<RnrRiddenNode>& ridden);
  // The rule of 5 cm over hits ordered by distance: of the hits within 5 cm of the nearest, it takes the node deepest
  // among its lenses, the first of equal depth; without one, it gives the first ridden node skipped as refused.
  static Answer    Choose(const std::vector<Hit>& hits);

private:
  GLRnrDriver &fRD;

  // The noted render: its count, 0 for none; whether it culled a lens or a part, and its planes; its old draws.
  UInt_t      mRender;
  bool        bCulled;
  RnrFrustum  mPlanes;
  UInt_t      mOldDraws;
  bool        bCull, bExactCheck;

  // An ask, fId 0 for a free slot: the buffer that the ID pass writes two depths per item into, its size, and the
  // fence after the pass; the render queue's length; per item, the index of its hit in fHits, -1 for none. With the
  // exact check, the buffer of the pass without the cull and its size, and per item whether the culled pass drew it.
  // Whether the pick is a box.
  struct Slot
  {
    UInt_t             fId     = 0;
    GLuint             fBuffer = 0;
    GLsizeiptr         fCap    = 0;
    GLsync             fFence  = 0;
    UInt_t             fItems  = 0;
    std::vector<Int_t> fItemHit;
    std::vector<Hit>   fHits;
    bool               bChecked     = false;
    GLuint             fCheckBuffer = 0;
    GLsizeiptr         fCheckCap    = 0;
    std::vector<char>  fDrawn;
    bool               bBox         = false;
  };
  static constexpr size_t MaxSlots = 8;
  std::vector<Slot>    mSlots;
  UInt_t               mLastId;
  Counts               mCounts;
  // Scratch of the ask and the collect.
  std::vector<std::pair<ZGlass*, Int_t>> mLensHit;
  std::vector<ZGlass*> mLenses;
  std::vector<UInt_t>  mDepths, mCheckDepths;

  Slot* find(UInt_t id);
  void  free_slot(Slot& s);
  // Whether a part of the pick's volume, or all of it, is inside the noted planes.
  bool  part_in_view(const RnrCamera& c) const;
  bool  whole_in_view(const RnrCamera& c) const;
};

} // endnamespace gled

#endif
