// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrRecord_H
#define GledCore_RnrRecord_H

#include <Stones/Datum.h>
#include <Rtypes.h>

#include <vector>

namespace gled {

// The render record of a pupil, written while PupilInfo::RnrRecordFile is set: an RNTuple entry per frame of the
// pupil, with every render that the pupil made and GLRnrDriver counted since the previous entry. Times are on the
// monotonic clock.
namespace RnrRecord
{
  // What a render drew: the pupil's window, a headset eye, the headset's panel, a pick, or a pick from the last
  // render's queue (GLQueuePick), which walks no lenses and whose scene phase is its ask.
  enum Kind_e  { K_Window, K_Eye, K_Panel, K_Pick, K_QueuePick };
  // The phases of a render in order, each from the end of the one before: GLRnrDriver::BeginRender, the scene up to
  // FlushTransparent, FlushTransparent, the overlay up to EndRender, and EndRender. FlushTransparent flushes the last
  // opaque batch and then draws the transparent parts.
  enum Phase_e { P_Begin, P_Scene, P_Transparent, P_Overlay, P_End, P_N };

  // The GL part of a render: the GPU time of its phases, and what the render added to GLRenderQueue's counts and
  // times and to the driver's fallbacks.
  struct GL
  {
    // GPU ms of each phase, from GL_TIMESTAMP queries; -1 where a result was not available.
    Float_t   fBegin = -1, fScene = -1, fTransparent = -1, fOverlay = -1, fEnd = -1;

    // One per GLRenderQueue::Count_e, named after it.
    UInt_t    fRenders = 0, fDrawn = 0, fProgramBinds = 0, fMeshBinds = 0, fPointBinds = 0, fRenderStateBinds = 0;
    UInt_t    fFlushes = 0, fRenderUploads = 0, fPerDrawUploads = 0, fScopeUploads = 0, fLightsUploads = 0;
    UInt_t    fMeshUploads = 0, fInstancedDraws = 0, fMultiInstanceDraws = 0, fUniformRingWrites = 0;
    UInt_t    fUniformRingWaits = 0, fDrawCalls = 0, fTexBinds = 0, fTexUploads = 0;
    ULong64_t fTexelUploads = 0;

    // Renderables that fell back, one per GLRnrDriver::FallbackReason_e.
    UInt_t    fFallbackDisplayList = 0, fFallbackNoShader = 0, fFallbackNoStack = 0, fFallbackFrozenColour = 0;
    UInt_t    fFallbackTexScope = 0, fFallbackTexNoUV = 0, fFallbackTexDecal = 0, fFallbackSingular = 0;
    UInt_t    fFallbackNoSteps = 0, fFallbackPolygonMode = 0, fFallbackTexture = 0, fFallbackProgram = 0;

    // CPU ms waited for the GPU to free a part of the uniform ring.
    Float_t   fUniformRingWaitTime = 0;
    // A pick's readback of its ID pass, after the render: bytes read and CPU ms.
    UInt_t    fPickReadBytes = 0;
    Float_t   fPickReadTime = 0;
  };

  struct Render
  {
    UChar_t   fKind = K_Window;  // Kind_e.
    UChar_t   fEye  = 0;         // 0 left, 1 right; of a headset eye.
    Bool_t    bScene   = false;  // The render drew the scene, as GLRnrDriver::SetSceneRender said.
    Bool_t    bOverlay = false;  // The overlay phase walked lenses.
    Short_t   fW = 0, fH = 0;    // The viewport at BeginRender, the target's size.
    Double_t  fStart = 0;        // Seconds since the record opened, at BeginRender.
    // CPU ms of each phase.
    Float_t   fBegin = 0, fScene = 0, fTransparent = 0, fOverlay = 0, fEnd = 0;
    // The walk: lenses reached, culled ones included; lenses culled; parts culled by their renderers; parts listed
    // for the transparent pass. Of a K_QueuePick, fWalked holds the items its ID pass could draw, culled ones
    // included, and fCulled those the pick's volume culled.
    UInt_t    fWalked = 0, fCulled = 0, fCulledParts = 0, fTransparentParts = 0;
    GL        fGL;
  };

  // A node held by a hand in a headset frame. The eyes draw it with ZNode's GL renderer's copy of its transform, which
  // the renderer refreshes when the node's transform changes.
  struct Held
  {
    UInt_t    fId    = 0;         // The node's Saturn ID.
    UChar_t   fHand  = 0;         // 0 left, 1 right.
    Bool_t    bLaser = false;     // Held on the laser, else at the hand.
    Bool_t    bSent  = false;     // The hold sent fSent in this frame.
    HTransD   fSent;              // The transform as the hold last set it.
    Bool_t    bDrawn[2] = {};     // Each eye drew the node,
    HTransD   fDrawn[2];          // with this transform.
  };

  // A headset frame's own part: OpenXR's frame state, the times of the frame's steps, the data the cortex perceived,
  // the panel and the held nodes.
  struct Headset
  {
    Long64_t  fDisplayTime   = 0; // The predicted display time, ns on the runtime's clock.
    Long64_t  fDisplayPeriod = 0; // ns.
    Bool_t    bShouldRender  = false;
    // Seconds since the record opened: xrWaitFrame called and returned, the input read, the intentios done, the panel
    // and the eyes rendered, xrEndFrame returned, the work after the hand-over done. A step the frame skipped ends
    // where the one before it ended.
    Double_t  fWaitStart = 0, fWaitEnd = 0, fInputEnd = 0, fActEnd = 0, fPanelEnd = 0, fEyesEnd = 0;
    Double_t  fHandOver = 0, fAfterEnd = 0;
    Double_t  fMetresPerUnit = 1; // The rig's scale, from gled's world to the reference space.
    // The collects of picks from the queue in the frame's input step: their CPU ms and the bytes they read back.
    Float_t   fCollectTime  = 0;
    UInt_t    fCollectBytes = 0;
    Datum     fData[3];           // As perceived, by Datum::Sensor_e; the poses in the reference space, in metres.
    Bool_t    bPanel = false;     // The panel was shown,
    HTransD   fPanelFrame;        // here, in the reference space.
    std::vector<Held> fHeld;
  };

  struct Frame
  {
    Long64_t             fFrame = 0;          // The frame's number in the record, from 0.
    Double_t             fStart = 0, fEnd = 0; // Seconds since the record opened.
    std::vector<Headset> fHeadset;            // One in a headset frame, none otherwise.
    std::vector<Render>  fRenders;            // In the order made.
  };
}

} // endnamespace gled

#endif
