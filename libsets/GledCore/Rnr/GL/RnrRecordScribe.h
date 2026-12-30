// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrRecordScribe_H
#define GledCore_RnrRecordScribe_H

#include <Stones/RnrRecord.h>
#include <Gled/GTime.h>
#include "GLRnrDriver.h"

#include <chrono>
#include <deque>
#include <functional>
#include <vector>

namespace gled {

class ZNode;

namespace RnrRecord
{
  // Takes down a GL driver's counted renders for the render record, with the GPU times of their phases from
  // GL_TIMESTAMP queries, and hands the pupil's frames to a sink. The queries are read at later frames without waiting,
  // except in Finish.
  class Scribe
  {
  public:
    typedef std::function<void(Frame&&)> Sink_t;

    Scribe(const GLRnrDriver& rd, Sink_t sink);

    // Sets the kind and eye of the next render that is recorded and not a pick; the renders after it are K_Window.
    void SetKind(UChar_t kind, UChar_t eye = 0) { mKind = kind; mEye = eye; }
    // Ends a frame of the pupil that began at start: the renders closed since the last frame and a headset frame's part
    // go into it. Frames go to the sink in order, when their GPU times are read or a few frames later without them.
    void EndFrame(const GTime& start, Headset* part = 0);
    // Watches nodes until the frame ends. The transform each eye draws a watched node with goes into the node's Held
    // in the frame's headset part.
    void Watch(const std::vector<const ZNode*>& nodes);
    // ZNode's GL renderer calls Drew with the transform it draws a node with. Drew is inert while no node is watched.
    void Drew(const ZNode* node, const HTransD& local) { if ( ! mWatched.empty()) drew(node, local); }
    // Converts a time of the GTime clock to the record's clock, in seconds since the record opened.
    Double_t Clock(const GTime& t) const;
    // Forgets the queries after the pupil's context was made anew, as they belonged to the old one.
    void NewContext();
    // Gives the frames still held to the sink and drops the renders after the last frame. With gl, the queries'
    // context is current, and their times are read after waiting for the GPU.
    void Finish(bool gl);

    // The driver's calls: at BeginRender's entry, at the end of each phase before P_End, at EndRender's exit.
    void Open();
    void EndPhase(Int_t phase);
    void Close();
    // Called by GLQueuePick around an ask, recorded as a render of kind K_QueuePick into a target of w by h pixels.
    // The close takes the items the ID pass could draw and those the pick's volume culled.
    void OpenQueuePick(Short_t w, Short_t h);
    void CloseQueuePick(UInt_t items, UInt_t culled);

  private:
    // A render's queries at its start and at the end of each phase; a skipped phase ends with the query before it.
    struct Queries { UInt_t fQ[P_N + 1] = {}; };
    // A frame held until it and the frames before it have their GPU times read, and its age in frames ended since.
    struct Pending
    {
      Frame                fFrame;
      std::vector<Queries> fQueries;
      Int_t                fAge  = 0;
      bool                 bRead = false;
    };

    // A frame whose times are not available after more than this many later frames gets -1 for them.
    static constexpr Int_t  GiveUpAge  = 6;
    // At most this many queries are made; a render beyond them has no GPU times.
    static constexpr UInt_t MaxQueries = 4096;

    const GLRnrDriver &mRD;
    Sink_t             mSink;
    std::chrono::steady_clock::time_point mOrigin;
    UChar_t            mKind, mEye;
    Long64_t           mFrames;
    Int_t              mTimer;  // Whether GL has timestamp queries; -1 until the first query.
    Int_t              mDepth;  // BeginRender calls not ended yet; a nested render is not recorded.
    bool               bOpen;   // mRender is open.
    bool               bLast;   // mRenders.back() was closed by the last EndRender.

    // The open render: its record, its start and the end of each phase, the last phase ended, its queries, the
    // driver's counts at its start and the lenses walked when its last phase ended.
    Render             mRender;
    Double_t           mStamp[P_N + 1];
    Int_t              mPhase;
    Queries            mQueries;
    ULong64_t          mCounts[GLRenderQueue::RC_N];
    ULong64_t          mFallbacks[GLRnrDriver::FR_N];
    Double_t           mRingWait;
    UInt_t             mWalked;
    // The render queue's pick readback totals at the last Open, Close or EndFrame. A pick's ID pass reads back after
    // its EndRender, so settle_pick gives the readbacks made since a render closed to that render.
    ULong64_t          mPickBytes;
    Double_t           mPickTime;

    std::vector<Render>  mRenders;  // The renders closed since the last frame.
    std::vector<Queries> mRenderQueries;
    std::deque<Pending>  mPending;
    std::vector<UInt_t>  mFree;     // Queries made and free for a render.
    UInt_t               mMade;
    // The nodes watched in this frame, and their IDs and the transforms each eye drew them with.
    std::vector<const ZNode*> mWatched;
    std::vector<Held>         mDrawn;

    Double_t now() const;
    void     open(UChar_t kind, UChar_t eye);
    UInt_t   query();
    void     stamp(Int_t p);
    void     read(Render& r, Queries& qs);
    void     read_pending(bool give_up);
    void     settle_pick();
    void     drew(const ZNode* node, const HTransD& local);
  };
}

} // endnamespace gled

#endif
