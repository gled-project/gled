// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PupilXr.h"
#include "Pupil.h"
#include "YrOverlay.h"
#include <Glasses/PupilInfo.h>
#include <Glasses/ZNode.h>
#include <Glasses/WGlMarker.h>
#include <Stones/ZMIR.h>
#include <Eye/Eye.h>
#include <RnrBase/YrRig.h>
#include <RnrBase/Cortex.h>
#include <RnrBase/RnrProfile.h>
#include <Rnr/GL/GLFrameTarget.h>
#include <Rnr/GL/GLQueuePick.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/GLTextNS.h>
#include <Rnr/GL/RnrRecordScribe.h>
#include <Rnr/GL/ZRlHandleStyle_GL_Rnr.h>
#include <Gled/GTime.h>

#include <TBufferFile.h>
#include <TMath.h>
#include <TSystem.h>

#include <cstdio>

// Without OpenXR's headers only the stubs at the end of this file are built, and Init says so.
#if __has_include(<openxr/openxr.h>)

#include <GL/glew.h>
#include <GL/glxew.h>
#include <FL/Fl.H>
#include <FL/x.H>

#define XR_USE_GRAPHICS_API_OPENGL
#define XR_USE_PLATFORM_XLIB
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <cmath>
#include <list>
#include <memory>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <unistd.h>

using namespace gled;

/**************************************************************************/
// Helpers
/**************************************************************************/
// These functions hold no session state. They turn OpenXR's poses into HTransD and eye cameras, read the ridden chain
// and the markers from the scene, and draw the black window's label. Target is a framebuffer for the left eye's copy.

namespace
{
  // Draws a label in the middle of the black pupil window, saying that the headset session has the window. While the
  // render record is on, a second line says so.
  void draw_black_label(FTFont*& font, bool recording, int w, int h)
  {
    const int size = 24;
    if ( ! font)
      font = GLTextNS::LoadTextureFont(GForm("%s/fonts/texgyreheros-regular.otf", gSystem->Getenv("ROOTSYS")), size);
    if ( ! font) return;
    std::vector<TString> lines { "[ Headset casting in progress ]" };
    if (recording) lines.push_back("[ Recording in progress ]");

    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_TEXTURE_BIT | GL_VIEWPORT_BIT |
                 GL_TRANSFORM_BIT);
    glUseProgram(0);
    glViewport(0, 0, w, h);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glOrtho(0, w, 0, h, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix();
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glColor3f(0.6f, 0.6f, 0.6f);
    const int n = lines.size();
    for (int i = 0; i < n; ++i)
    {
      glLoadIdentity();
      const Float_t x = 0.5f * (w - GLTextNS::MeasureWidth(font, lines[i]));
      glTranslatef(x, 0.5f * h + 1.5f * size * (0.5f * (n - 1) - i), 0);
      GLTextNS::Render(font, lines[i]);
    }
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glPopAttrib();
  }

  const XrSpaceLocationFlags kPoseValid =
    XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;

  // The camera base and its parents up to the pupil's scene, each read under
  // its own lock, one at a time. Empty when there is no base or it is not in a scene.
  std::vector<RnrRiddenNode> read_ridden(PupilInfo* pi)
  {
    std::vector<RnrRiddenNode> rc;
    ZNode *n;
    { GLensReadHolder _lck(pi); n = pi->GetCameraBase(); }
    if ( ! n) return rc;
    lpZGlass_t scenes;
    pi->CopyList(scenes);
    while (n)
    {
      ZNode *p;
      {
        GLensReadHolder _lck(n);
        rc.push_back({ n, n->RefTrans() });
        p = n->GetParent();
      }
      if (std::find(scenes.begin(), scenes.end(), n) != scenes.end()) return rc;
      n = p;
    }
    rc.clear();
    return rc;
  }

  HTransD pose_to_trans(const XrPosef& pose)
  {
    const XrQuaternionf &q = pose.orientation;
    const Double_t x = q.x, y = q.y, z = q.z, w = q.w;
    const Double_t R[3][3] = { { 1 - 2*(y*y + z*z), 2*(x*y - z*w),     2*(x*z + y*w)     },
                               { 2*(x*y + z*w),     1 - 2*(x*x + z*z), 2*(y*z - x*w)     },
                               { 2*(x*z - y*w),     2*(y*z + x*w),     1 - 2*(x*x + y*y) } };
    HTransD t;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        t.CM(i, j) = R[i][j];
    t.CM(0, 3) = pose.position.x;
    t.CM(1, 3) = pose.position.y;
    t.CM(2, 3) = pose.position.z;
    return t;
  }

  // An eye's camera. OpenXR's view space has GL's eye axes, so the view is the inverse eye pose, then the scene's
  // placement and the ridden frame's view. Near and far are in metres, as the scene can be scaled by hand.
  RnrCamera eye_camera(const XrView& v, const HTransD& ref_from_world)
  {
    HTransD view = pose_to_trans(v.pose);
    view.Invert();
    const XrFovf &fov = v.fov;
    const Double_t n = 0.05, f = 1000;
    return { view * ref_from_world, { n*std::tan(fov.angleLeft), n*std::tan(fov.angleRight),
                                      n*std::tan(fov.angleDown), n*std::tan(fov.angleUp), n, f, false } };
  }

  // Global planes about both eyes' views: the left eye's left plane, the right eye's right plane, the top and the
  // bottom of the eye that sees farther up or down, and the right eye's near and far.
  void both_eyes_planes(const XrView v[2], const HTransD& ref_from_world, RnrFrustum& planes)
  {
    RnrFrustum p[2];
    for (int e = 0; e < 2; ++e)
    {
      const RnrCamera c = eye_camera(v[e], ref_from_world);
      p[e] = RnrFrustum(c.fProjection.ProjectionMatrix() * c.fView);
    }
    const int from[6] = { 0, 1, v[0].fov.angleDown < v[1].fov.angleDown ? 0 : 1,
                          v[0].fov.angleUp > v[1].fov.angleUp ? 0 : 1, 1, 1 };
    for (int i = 0; i < 6; ++i) std::copy(p[from[i]].Plane(i), p[from[i]].Plane(i) + 4, planes.Plane(i));
  }

  HVectorD pos_of(const HTransD& t) { return HVectorD(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
  HVectorD axis_of(const HTransD& t, int i) { return HVectorD(t.CM(0, i), t.CM(1, i), t.CM(2, i)); }

  // The markers drawn under node, with their frames in gled's world; the
  // frames are made as ZNode's renderer makes them, with the ridden nodes'
  // transforms read at the start of the frame.
  void find_markers(const RnrDriver& rd, ZNode* node, ZNode* parent, const HTransD& above, int depth,
                    std::vector<Intentio::Effector::Marker>& markers)
  {
    if (depth > 64) return;
    HTransD t(above);
    bool   elements;
    {
      GLensReadHolder _lck(node);
      const HTransD *ridden = rd.RiddenTrans(node);
      t *= ridden ? *ridden : node->RefTrans();
      if (node->GetUseScale()) t.Scale(node->GetSx(), node->GetSy(), node->GetSz());
      if (parent && node->GetUseOM() && parent->GetUseOM() && node->GetOM() != parent->GetOM())
      {
        const Double_t s = TMath::Power(10, node->GetOM() - parent->GetOM());
        t.Scale(s, s, s);
      }
      WGlMarker *m = dynamic_cast<WGlMarker*>(node);
      if (m && m->GetRnrSelf())
        markers.push_back({ m->GetSaturnID(), t, m->GetRegion(), m->GetRegionBelow(), m->GetRegionAbove() });
      elements = node->GetRnrElements();
    }
    if ( ! elements) return;
    lpZGlass_t list;
    node->CopyList(list);
    for (ZGlass *g : list)
      if (ZNode *n = dynamic_cast<ZNode*>(g)) find_markers(rd, n, node, t, depth + 1, markers);
  }

  // A texture to render into, with depth if asked for.
  struct Target
  {
    GLuint fFBO = 0, fTex = 0, fDepth = 0;
    Int_t  fW = 0, fH = 0;

    void ensure(Int_t w, Int_t h, bool depth)
    {
      if (fFBO && w == fW && h == fH) return;
      destroy();
      fW = w; fH = h;
      glGenTextures(1, &fTex);
      glBindTexture(GL_TEXTURE_2D, fTex);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glBindTexture(GL_TEXTURE_2D, 0);
      glGenFramebuffers(1, &fFBO);
      glBindFramebuffer(GL_FRAMEBUFFER, fFBO);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fTex, 0);
      if (depth)
      {
        glGenRenderbuffers(1, &fDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, fDepth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, fDepth);
      }
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    void destroy()
    {
      if (fFBO)   glDeleteFramebuffers(1, &fFBO);
      if (fTex)   glDeleteTextures(1, &fTex);
      if (fDepth) glDeleteRenderbuffers(1, &fDepth);
      fFBO = fTex = fDepth = 0;
      fW = fH = 0;
    }
  };
}

/**************************************************************************/
// The session's state
/**************************************************************************/
// Impl holds the OpenXR handles, the controllers' actions, the cortex and what one frame passes to the next. It keeps
// OpenXR's headers out of PupilXr.h.

struct PupilXr::Impl
{
  struct Eye
  {
    XrSwapchain                            fSwapchain = XR_NULL_HANDLE;
    Int_t                                  fW = 0, fH = 0;
    std::vector<XrSwapchainImageOpenGLKHR> fImages;
    GLuint                                 fFBO = 0, fDepth = 0;
  };

  Pupil          *fPupil;
  // GLED_XR_QUEUE_PICK=0 gives the hover the old pick, and the eyes cull by their own frusta.
  // GLED_XR_PICK_CHECK=1 makes the old pick too at each ask, and prints where the two differ. It also runs the queue
  // pick's exact check. GLED_XR_QUEUE_CULL=0 draws every item of the queue in its ID pass.
  bool            bQueuePick = RnrEnvFlag("GLED_XR_QUEUE_PICK", true);
  bool            bPickCheck = RnrEnvFlag("GLED_XR_PICK_CHECK", false);
  bool            bQueueCull = RnrEnvFlag("GLED_XR_QUEUE_CULL", true);

  // The session.
  XrInstance      fInstance = XR_NULL_HANDLE;
  XrSystemId      fSystem   = XR_NULL_SYSTEM_ID;
  XrSession       fSession  = XR_NULL_HANDLE;
  XrSpace         fSpace    = XR_NULL_HANDLE;
  bool            bRunning  = false;
  bool            bExit     = false;
  GLXDrawable     fDrawable = 0;
  Eye             fEyes[2];
  XrView          fViews[2];
  bool            bViewsOk  = false;
  XrTime          fLastTime = 0;
  ID_t            fRides    = 0;   // The node the headset rides, 0 for none; logged when it changes.

  // Per frame, waiting in xrWaitFrame, rendering and submitting, and the time
  // between frames, when FLTK runs the desktop pupil and the Eye.
  Long64_t        fFrames   = 0;
  GTime           fRateStart, fFrameEnd;
  Double_t        fWaitSum = 0, fWorkSum = 0, fGapSum = 0, fPickSum = 0, fAfterSum = 0;
  Double_t        fMarkSum = 0;   // Listing the markers, fMarkN times.
  Int_t           fMarkN   = 0;
  // The asks along a laser whose first collect found the readback not done, those the queue held and that were let
  // go before an answer, those the check compared and those it found to differ; the frame's collects, in seconds and
  // bytes, for the record.
  ULong64_t       fPickLate = 0, fPickExpired = 0, fPickChecked = 0, fPickDiffer = 0;
  Double_t        fCollectTime  = 0;
  UInt_t          fCollectBytes = 0;
  XrDuration      fPeriod = 0;

  // The controllers: left and right subactions.
  XrActionSet     fActionSet = XR_NULL_HANDLE;
  XrAction        fGripPose = XR_NULL_HANDLE, fGrab = XR_NULL_HANDLE, fStick = XR_NULL_HANDLE,
                  fAimPose = XR_NULL_HANDLE, fTrigger = XR_NULL_HANDLE, fShoot = XR_NULL_HANDLE,
                  fRecenter = XR_NULL_HANDLE, fExitAct = XR_NULL_HANDLE, fPanelAct = XR_NULL_HANDLE,
                  fBuzz = XR_NULL_HANDLE, fBindY = XR_NULL_HANDLE, fBindStick = XR_NULL_HANDLE;
  XrPath          fHand[2]      = { XR_NULL_PATH, XR_NULL_PATH };
  XrSpace         fHandSpace[2] = { XR_NULL_HANDLE, XR_NULL_HANDLE };
  XrSpace         fAimSpace[2]  = { XR_NULL_HANDLE, XR_NULL_HANDLE };
  Cortex          fCortex;
  std::shared_ptr<Impressio> fCur;      // The frame's, from its data to its end.
  std::unique_ptr<Fx>       fFx;       // What the cortex's intentios act through.
  int             fPulses[2]    = { 0, 0 };  // Pulses still to come for a refused grab.
  XrTime          fPulseNext[2] = { 0, 0 };

  // The ridden frame's view and the camera base, the head.
  HTransD         fLook, fBase, fHead;
  Double_t        fHeadAt[3] = { 0, 0, 0 };   // The last located head in the scene, for the renderers,
  bool            bHeadAt    = false;         // once there was one.

  YrOverlay       fOverlay;
  Memoria         fMemoria;     // The last impressios.

  // The overlay for the panel above the left hand, premultiplied by alpha, and the box of window
  // pixels it draws in (GL's y up), taken from the overlay's extents in every panel render.
  GLFrameTarget   fPanel;
  Int_t           fBox[4] = { 0, 0, 0, 0 };   // x0, y0, x1, y1

  // The left eye is copied for the pupil's window, as PupilInfo::XrWindowSource says at the frame's start.
  bool            bCopyEye = true;
  Int_t           fWindowSource = -1;   // The last frame's source; the window is redrawn when it changes.
  FTFont         *fLabelFont = 0;       // For the black window's label, loaded at its first draw.
  Target          fEyeCopy;
  bool            bImagesBad = false;   // The swapchain images cannot be drawn into.

  // While the render record is on: the stamps of the frame's steps, in the order of RnrRecord::Headset's times. A
  // step's stamp stands for the later steps until they are stamped.
  enum FrameStep_e { FS_WaitStart, FS_WaitEnd, FS_InputEnd, FS_ActEnd, FS_PanelEnd, FS_EyesEnd, FS_HandOver,
                     FS_AfterEnd, FS_N };
  GTime           fSteps[FS_N];

  void step(int i)
  {
    if ( ! fPupil->mDriver->GetScribe()) return;
    const GTime t = GTime::Now();
    for (int j = i; j < FS_N; ++j) fSteps[j] = t;
  }

  // Watches the frame's held nodes, so that the record keeps the transforms the eyes draw them with.
  void watch()
  {
    RnrRecord::Scribe *s = fPupil->mDriver->GetScribe();
    if ( ! s || ! fCur) return;
    std::vector<const ZNode*> nodes;
    for (const Impressio::Hand &H : fCur->fHand)
      if (ZNode *n = H.fHeld ? dynamic_cast<ZNode*>(fPupil->fImg->fEye->DemangleID2Lens(H.fHeld)) : 0)
        nodes.push_back(n);
    s->Watch(nodes);
  }

  // Makes the frame's headset part for the record from OpenXR's frame state, the stamps, the rig and the impressio.
  RnrRecord::Headset headset(const RnrRecord::Scribe& s, const XrFrameState& fs)
  {
    RnrRecord::Headset h;
    h.fDisplayTime   = fs.predictedDisplayTime;
    h.fDisplayPeriod = fs.predictedDisplayPeriod;
    h.bShouldRender  = fs.shouldRender;
    Double_t *t[FS_N] = { &h.fWaitStart, &h.fWaitEnd, &h.fInputEnd, &h.fActEnd, &h.fPanelEnd, &h.fEyesEnd,
                          &h.fHandOver, &h.fAfterEnd };
    for (int i = 0; i < FS_N; ++i) *t[i] = s.Clock(fSteps[i]);
    h.fMetresPerUnit = fCortex.fRig.Scale();
    h.fCollectTime   = 1000 * fCollectTime;
    h.fCollectBytes  = fCollectBytes;
    if ( ! fCur) return h;
    std::copy(fCur->fData, fCur->fData + 3, h.fData);
    h.bPanel      = fCur->bPanel;
    h.fPanelFrame = fCur->fPanelFrame;
    for (int k = 0; k < 2; ++k)
    {
      const Impressio::Hand &H = fCur->fHand[k];
      if ( ! H.fHeld) continue;
      RnrRecord::Held &x = h.fHeld.emplace_back();
      x.fId    = H.fHeld;
      x.fHand  = k;
      x.bLaser = H.bLaser;
      x.bSent  = H.bHeldSent;
      x.fSent  = H.fHeldLocal;
    }
    return h;
  }

  // The functions below wrap OpenXR calls; ok() prints a call that failed.
  bool ok(XrResult r, const char* what)
  {
    if (XR_SUCCEEDED(r)) return true;
    char s[XR_MAX_RESULT_STRING_SIZE] = "?";
    if (fInstance) xrResultToString(fInstance, r, s);
    printf("PupilXr: %s failed: %s (%d).\n", what, s, (int) r);
    return false;
  }

  bool make_action(XrActionType type, const char* name, const char* label, XrAction* a)
  {
    XrActionCreateInfo aci { XR_TYPE_ACTION_CREATE_INFO };
    aci.actionType          = type;
    aci.countSubactionPaths = 2;
    aci.subactionPaths      = fHand;
    strcpy(aci.actionName, name);
    strcpy(aci.localizedActionName, label);
    return ok(xrCreateAction(fActionSet, &aci, a), "xrCreateAction");
  }

  bool suggest(const char* profile, const std::vector<std::pair<XrAction, const char*>>& binds)
  {
    std::vector<XrActionSuggestedBinding> sb;
    for (auto &b : binds)
    {
      XrPath p;
      xrStringToPath(fInstance, b.second, &p);
      sb.push_back({ b.first, p });
    }
    XrInteractionProfileSuggestedBinding ipsb { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
    xrStringToPath(fInstance, profile, &ipsb.interactionProfile);
    ipsb.countSuggestedBindings = sb.size();
    ipsb.suggestedBindings      = sb.data();
    return ok(xrSuggestInteractionProfileBindings(fInstance, &ipsb), profile);
  }

  bool make_space(XrAction pose, int hand, XrSpace* s)
  {
    XrActionSpaceCreateInfo ascr { XR_TYPE_ACTION_SPACE_CREATE_INFO };
    ascr.action        = pose;
    ascr.subactionPath = fHand[hand];
    ascr.poseInActionSpace.orientation.w = 1;
    return ok(xrCreateActionSpace(fSession, &ascr, s), "xrCreateActionSpace");
  }

  XrActionStateGetInfo get_info(XrAction a, int hand)
  {
    XrActionStateGetInfo gi { XR_TYPE_ACTION_STATE_GET_INFO };
    gi.action        = a;
    gi.subactionPath = fHand[hand];
    return gi;
  }

  // The state of a button, a value or a stick, as given.
  bool down(XrAction a, int hand)
  {
    XrActionStateGetInfo gi = get_info(a, hand);
    XrActionStateBoolean s { XR_TYPE_ACTION_STATE_BOOLEAN };
    xrGetActionStateBoolean(fSession, &gi, &s);
    return s.isActive && s.currentState;
  }
  Float_t value(XrAction a, int hand)
  {
    XrActionStateGetInfo gi = get_info(a, hand);
    XrActionStateFloat s { XR_TYPE_ACTION_STATE_FLOAT };
    xrGetActionStateFloat(fSession, &gi, &s);
    return s.isActive ? s.currentState : 0;
  }
  void stick(int hand, Float_t& x, Float_t& y)
  {
    XrActionStateGetInfo gi = get_info(fStick, hand);
    XrActionStateVector2f s { XR_TYPE_ACTION_STATE_VECTOR2F };
    xrGetActionStateVector2f(fSession, &gi, &s);
    if (s.isActive) { x = s.currentState.x; y = s.currentState.y; }
  }

  bool locate(XrSpace space, XrTime t, HTransD& pose)
  {
    XrSpaceLocation loc { XR_TYPE_SPACE_LOCATION };
    xrLocateSpace(space, fSpace, t, &loc);
    if ((loc.locationFlags & kPoseValid) != kPoseValid) return false;
    pose = pose_to_trans(loc.pose);
    return true;
  }

  void buzz(int hand, float amplitude=0.4f, XrDuration ns=15000000)
  {
    XrHapticVibration v { XR_TYPE_HAPTIC_VIBRATION };
    v.amplitude = amplitude;
    v.duration  = ns;
    v.frequency = XR_FREQUENCY_UNSPECIFIED;
    XrHapticActionInfo hi { XR_TYPE_HAPTIC_ACTION_INFO };
    hi.action        = fBuzz;
    hi.subactionPath = fHand[hand];
    xrApplyHapticFeedback(fSession, &hi, (XrHapticBaseHeader*) &v);
  }

  // Steps the pulses of a refused grab: three short ones, 80 ms apart.
  void pulse(XrTime t)
  {
    for (int h = 0; h < 2; ++h)
      if (fPulses[h] > 0 && t >= fPulseNext[h]) { buzz(h, 0.5f, 25000000); --fPulses[h]; fPulseNext[h] = t + 80000000; }
  }
};

/**************************************************************************/
// The effector
/**************************************************************************/
// The intentios act on the pupil through Fx. A hover pick is asked after the hand-over, of the render queue that the
// last eye left (GLQueuePick). The next frame's Deliver gives the answer, or the one after it when the readback is
// late. The old pick, Pupil::PickLaser in GL_SELECT mode, runs right after the asks for those that the queue refused,
// and the next frame's Deliver gives its answer. With GLED_XR_PICK_CHECK=1 it runs for every ask, and Deliver prints
// where it differs from the queue's. With GLED_XR_QUEUE_PICK=0 every ask is an old pick, made and answered at once.

// The pupil, its Eye and GL, as the cortex's intentios act through them.
struct PupilXr::Fx : public Intentio::Effector
{
  PupilXr *x;
  Fx(PupilXr* p) : x(p) {}
  Pupil& P() { return *x->m->fPupil; }

  // An ask along a laser: the render queue's ask, 0 when refused; whether the old pick runs after the hand-over, and
  // whether its answer is in fOld; whether a collect found the readback not done.
  struct PickAsk
  {
    Long64_t            fFrame  = 0;
    UInt_t              fId     = 0;
    bool                bOld    = false, bOldDone = false, bLate = false;
    HTransD             fPose;
    std::weak_ptr<void> fHandle;
    PickDelivery_t      fDeliver;
    PickAnswer          fOld;
  };
  std::vector<PickAsk> fAsks;

  GLQueuePick& QP() { return P().mDriver->QueuePick(); }
  // Drops the asks that were let go and, when frame is given, those asked in it or before.
  void drop_asks(Long64_t frame = -1);
  // Makes the old pick for each ask the queue refused, or for every ask with the check. Called after the frame's asks.
  void OldPicks();
  // Gives each ask its answer once it has one. Called before Cortex::Perceive.
  void Deliver();
  PickAnswer answer(const GLQueuePick::Answer& q);

  PupilInfo* Info() override  { return P().mInfo; }
  bool Spirit() override      { return P().mEventHandlerImg && P().bUseEventHandler; }
  ZGlass* Lens(ID_t id) override { return P().fImg->fEye->DemangleID2Lens(id); }
  void Send(ZMIR& mir) override  { P().fImg->fEye->Send(mir); }
  ZNode* Pick(const HTransD& pose, bool box, ZNode** refused, Double_t* dist) override
  { return x->pick_node(pose, box, refused, dist); }
  PickHandle AskPick(const HTransD& pose, PickDelivery_t deliver) override
  {
    Impl &M = *x->m;
    if ( ! M.bQueuePick) return Intentio::Effector::AskPick(pose, std::move(deliver));
    drop_asks();
    PickHandle handle = std::make_shared<char>(0);
    PickAsk &a = fAsks.emplace_back();
    a.fFrame = M.fFrames;
    a.fPose = pose;
    a.fHandle = handle;
    a.fDeliver = std::move(deliver);
    HTransD view = pose;
    view.Invert();
    view *= M.fCortex.fRig.RefFromWorld();
    Int_t why;
    {
      GLED_PROF_ZONE("queue pick");
      a.fId = QP().Ask(view, false, why);
    }
    a.bOld = ! a.fId || M.bPickCheck;
    return handle;
  }
  void Buzz(int hand, float amplitude, Long64_t ns) override { x->m->buzz(hand, amplitude, ns); }
  void Refuse(int hand) override
  {
    x->m->fPulses[hand]    = 3;
    x->m->fPulseNext[hand] = 0;
  }
  const HTransD& Look() override { return x->m->fLook; }
  HTransD* ToPupilFrame(ZNode* node) override { return P().ToPupilFrame(node); }
  bool Overlay(Int_t box[4], Int_t& win_h) override
  {
    for (int i = 0; i < 4; ++i) box[i] = x->m->fBox[i];
    win_h = P().h();
    return P().mOverlayImg && P().bShowOverlay;
  }
  void OverlayEvent(int ev, int px, int py) override { x->overlay_event(ev, px, py); }
  bool LaserEvent(int ev, int button, const HTransD& aim) override { return x->laser_event(ev, button, aim); }
  void Markers(std::vector<Marker>& markers) override
  {
    const GTime t0 = GTime::Now();
    ++x->m->fMarkN;
    struct Timer { Double_t &s; const GTime &t0; ~Timer() { s += (GTime::Now() - t0).ToDouble(); } } timer { x->m->fMarkSum, t0 };
    lpZGlass_t scenes;
    P().mInfo->CopyList(scenes);
    for (ZGlass *g : scenes)
      if (ZNode *n = dynamic_cast<ZNode*>(g)) find_markers(*P().mDriver, n, 0, HTransD(), 0, markers);
  }
};

void PupilXr::Fx::drop_asks(Long64_t frame)
{
  for (auto i = fAsks.begin(); i != fAsks.end(); )
  {
    const bool gone = i->fHandle.expired();
    if ( ! gone && i->fFrame > frame)
    {
      ++i;
      continue;
    }
    if (gone && i->fId) ++x->m->fPickExpired;
    QP().Drop(i->fId);
    i = fAsks.erase(i);
  }
}

void PupilXr::Fx::OldPicks()
{
  for (PickAsk &a : fAsks)
  {
    if ( ! a.bOld || a.bOldDone || a.fHandle.expired()) continue;
    ZNode *refused = 0;
    if (ZNode *node = x->pick_node(a.fPose, false, &refused, &a.fOld.fDist))
    {
      a.fOld.fNode = node->GetSaturnID();
      GLensReadHolder _lck(node);
      a.fOld.fName = node->GetName();
    }
    else if (refused)
    {
      a.fOld.fRefused = refused->GetSaturnID();
    }
    a.fOld.bWalked = true;
    a.bOldDone = true;
  }
}

PickAnswer PupilXr::Fx::answer(const GLQueuePick::Answer& q)
{
  // A node gone since the ask counts as a miss.
  PickAnswer a;
  ZNode *node = q.fNode ? dynamic_cast<ZNode*>(Lens(q.fNode)) : 0;
  if (node)
  {
    a.fNode = q.fNode;
    a.fDist = q.fDist;
    GLensReadHolder _lck(node);
    a.fName = node->GetName();
  }
  else if ( ! q.fNode && q.fRefused && Lens(q.fRefused))
  {
    a.fRefused = q.fRefused;
  }
  return a;
}

void PupilXr::Fx::Deliver()
{
  Impl &M = *x->m;
  drop_asks();
  // The lambdas run after the loop, as they could ask again.
  std::vector<std::pair<PickDelivery_t, PickAnswer>> out;
  for (auto i = fAsks.begin(); i != fAsks.end(); )
  {
    PickAsk &a = *i;
    if ( ! a.fId)
    {
      if (a.bOldDone) out.emplace_back(std::move(a.fDeliver), a.fOld);
      i = fAsks.erase(i);
      continue;
    }
    GLQueuePick::Answer q;
    UInt_t bytes;
    const GTime t0 = GTime::Now();
    const Int_t r = QP().Collect(a.fId, q, false, bytes);
    M.fCollectTime += (GTime::Now() - t0).ToDouble();
    M.fCollectBytes += bytes;
    if (r == 0)
    {
      if ( ! a.bLate) ++M.fPickLate;
      a.bLate = true;
      ++i;
      continue;
    }
    if (r == 1)
    {
      const PickAnswer n = answer(q);
      if (a.bOldDone)
      {
        const PickAnswer &o = a.fOld;
        ++M.fPickChecked;
        if (n.fNode != o.fNode || n.fRefused != o.fRefused ||
            std::abs(n.fDist - o.fDist) > 0.005 * std::max(n.fDist, o.fDist))
        {
          ++M.fPickDiffer;
          printf("PupilXr: pick check at frame %lld: queue %u '%s' refused %u at %.4f m, old %u '%s' refused %u at "
                 "%.4f m.\n", a.fFrame, n.fNode, n.fName.Data(), n.fRefused, n.fDist, o.fNode, o.fName.Data(),
                 o.fRefused, o.fDist);
        }
      }
      out.emplace_back(std::move(a.fDeliver), n);
    }
    i = fAsks.erase(i);
  }
  for (auto &[deliver, a] : out) deliver(a);
}

/**************************************************************************/
// Session start and end, and the pupil's window
/**************************************************************************/
// Init makes the OpenXR instance, session, actions and swapchains on the pupil's GL context, and the destructor
// destroys them. TakesWindow tells Pupil::draw whether the session has the window, and DrawWindow then draws it.

PupilXr::PupilXr(Pupil* pupil) : m(new Impl)
{
  m->fPupil = pupil;
  pupil->mDriver->QueuePick().SetCull(m->bQueueCull);
  pupil->mDriver->QueuePick().SetExactCheck(m->bPickCheck);
  m->fFx.reset(new Fx(this));
  m->fCortex.SetEffector(m->fFx.get());
  for (auto &v : m->fViews) v = { XR_TYPE_VIEW };
  if (const char* s = getenv("GLED_XR_SCALE")) m->fCortex.fRig = YrRig(atof(s));
  if (const char* s = getenv("GLED_XR_FLY"))   m->fCortex.fRig.fFlyAccel = atof(s);
  // The holds send SetTrans MIRs. Streaming an HTransD now makes ROOT build its StreamerInfo at the session's start,
  // and not in the frame of the first hold.
  {
    TBufferFile b(TBuffer::kWrite);
    HTransD t;
    t.Streamer(b);
  }
}

PupilXr::~PupilXr()
{
  Fl::remove_idle(IdleCallback, this);
  m->fPupil->make_current();
  // Drops the pending asks without delivering, and the queue pick's buffers and fences.
  m->fFx->fAsks.clear();
  m->fPupil->mDriver->QueuePick().DropAll();
  if (m->fDrawable) glXSwapIntervalEXT(fl_display, m->fDrawable, 1);
  if (ZRlHandleStyle_GL_Rnr *hs = handle_style()) hs->SetActive(false);
  m->fPanel.Release();
  m->fEyeCopy.destroy();
  if (m->fLabelFont) GLTextNS::DeleteFont(m->fLabelFont);
  for (auto &e : m->fEyes)
  {
    if (e.fFBO)   glDeleteFramebuffers(1, &e.fFBO);
    if (e.fDepth) glDeleteRenderbuffers(1, &e.fDepth);
    if (e.fSwapchain) xrDestroySwapchain(e.fSwapchain);
  }
  for (auto s : m->fHandSpace) if (s) xrDestroySpace(s);
  for (auto s : m->fAimSpace)  if (s) xrDestroySpace(s);
  if (m->fActionSet) xrDestroyActionSet(m->fActionSet);
  if (m->fSpace)     xrDestroySpace(m->fSpace);
  if (m->fSession)   xrDestroySession(m->fSession);
  if (m->fInstance)  xrDestroyInstance(m->fInstance);
  delete m;
}

bool PupilXr::Init()
{
  Impl &M = *m;

  const char* exts[] = { XR_KHR_OPENGL_ENABLE_EXTENSION_NAME };
  XrInstanceCreateInfo ici { XR_TYPE_INSTANCE_CREATE_INFO };
  strcpy(ici.applicationInfo.applicationName, "gled");
  ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
  ici.enabledExtensionCount      = 1;
  ici.enabledExtensionNames      = exts;
  if ( ! M.ok(xrCreateInstance(&ici, &M.fInstance), "xrCreateInstance")) return false;

  XrSystemGetInfo sgi { XR_TYPE_SYSTEM_GET_INFO };
  sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  if ( ! M.ok(xrGetSystem(M.fInstance, &sgi, &M.fSystem), "xrGetSystem")) return false;

  // Required before xrCreateSession.
  PFN_xrGetOpenGLGraphicsRequirementsKHR get_reqs = 0;
  xrGetInstanceProcAddr(M.fInstance, "xrGetOpenGLGraphicsRequirementsKHR", (PFN_xrVoidFunction*) &get_reqs);
  XrGraphicsRequirementsOpenGLKHR reqs { XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR };
  if ( ! get_reqs || ! M.ok(get_reqs(M.fInstance, M.fSystem, &reqs), "xrGetOpenGLGraphicsRequirementsKHR"))
    return false;

  // The pupil's context, from FLTK.
  M.fPupil->make_current();
  Display     *dpy = fl_display;
  GLXContext   ctx = glXGetCurrentContext();
  GLXDrawable  drw = glXGetCurrentDrawable();
  int fb_id = 0, n_cfg = 0, vis_id = 0;
  glXQueryContext(dpy, ctx, GLX_FBCONFIG_ID, &fb_id);
  int          attrs[] = { GLX_FBCONFIG_ID, fb_id, None };
  GLXFBConfig *cfgs = glXChooseFBConfig(dpy, DefaultScreen(dpy), attrs, &n_cfg);
  GLXFBConfig  cfg  = n_cfg > 0 ? cfgs[0] : 0;
  if (cfg) glXGetFBConfigAttrib(dpy, cfg, GLX_VISUAL_ID, &vis_id);
  if (cfgs) XFree(cfgs);

  // The desktop window's vsync would hold the headset to the monitor's rate:
  // the next GL call after a swap, a headset render, waits for the blank.
  if (GLXEW_EXT_swap_control)
  {
    glXSwapIntervalEXT(dpy, drw, 0);
    M.fDrawable = drw;
  }

  XrGraphicsBindingOpenGLXlibKHR gb { XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR };
  gb.xDisplay    = dpy;
  gb.visualid    = vis_id;
  gb.glxFBConfig = cfg;
  gb.glxDrawable = drw;
  gb.glxContext  = ctx;
  XrSessionCreateInfo sci { XR_TYPE_SESSION_CREATE_INFO };
  sci.next     = &gb;
  sci.systemId = M.fSystem;
  if ( ! M.ok(xrCreateSession(M.fInstance, &sci, &M.fSession), "xrCreateSession")) return false;

  XrReferenceSpaceCreateInfo rsci { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
  rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
  rsci.poseInReferenceSpace.orientation.w = 1;
  if ( ! M.ok(xrCreateReferenceSpace(M.fSession, &rsci, &M.fSpace), "xrCreateReferenceSpace")) return false;

  // Controllers: grip, squeeze, stick and its click, aim and trigger on both
  // hands; menu, X and Y on the left; A and B on the right.
  xrStringToPath(M.fInstance, "/user/hand/left",  &M.fHand[0]);
  xrStringToPath(M.fInstance, "/user/hand/right", &M.fHand[1]);
  XrActionSetCreateInfo asci { XR_TYPE_ACTION_SET_CREATE_INFO };
  strcpy(asci.actionSetName, "gled");
  strcpy(asci.localizedActionSetName, "Gled");
  if ( ! M.ok(xrCreateActionSet(M.fInstance, &asci, &M.fActionSet), "xrCreateActionSet")) return false;
  if ( ! M.make_action(XR_ACTION_TYPE_POSE_INPUT,       "grip",     "Grip pose", &M.fGripPose) ||
       ! M.make_action(XR_ACTION_TYPE_FLOAT_INPUT,      "grab",     "Grab",      &M.fGrab)     ||
       ! M.make_action(XR_ACTION_TYPE_VECTOR2F_INPUT,   "stick",    "Stick",     &M.fStick)    ||
       ! M.make_action(XR_ACTION_TYPE_POSE_INPUT,       "aim",      "Aim pose",  &M.fAimPose)  ||
       ! M.make_action(XR_ACTION_TYPE_FLOAT_INPUT,      "trigger",  "Pick",      &M.fTrigger)  ||
       ! M.make_action(XR_ACTION_TYPE_BOOLEAN_INPUT,    "shoot",    "Shoot",     &M.fShoot)    ||
       ! M.make_action(XR_ACTION_TYPE_BOOLEAN_INPUT,    "recenter", "Recenter",  &M.fRecenter) ||
       ! M.make_action(XR_ACTION_TYPE_BOOLEAN_INPUT,    "exit",     "Exit",      &M.fExitAct)  ||
       ! M.make_action(XR_ACTION_TYPE_BOOLEAN_INPUT,    "panel",    "Panel",     &M.fPanelAct) ||
       ! M.make_action(XR_ACTION_TYPE_BOOLEAN_INPUT,    "bind_y",   "Button Y",  &M.fBindY)    ||
       ! M.make_action(XR_ACTION_TYPE_BOOLEAN_INPUT,    "bind_stick", "Stick click", &M.fBindStick) ||
       ! M.make_action(XR_ACTION_TYPE_VIBRATION_OUTPUT, "buzz",     "Buzz",      &M.fBuzz))
    return false;
  M.suggest("/interaction_profiles/oculus/touch_controller",
            { { M.fGripPose, "/user/hand/left/input/grip/pose"      }, { M.fGripPose, "/user/hand/right/input/grip/pose"      },
              { M.fGrab,     "/user/hand/left/input/squeeze/value"  }, { M.fGrab,     "/user/hand/right/input/squeeze/value"  },
              { M.fStick,    "/user/hand/left/input/thumbstick"     }, { M.fStick,    "/user/hand/right/input/thumbstick"     },
              { M.fAimPose,  "/user/hand/left/input/aim/pose"       }, { M.fAimPose,  "/user/hand/right/input/aim/pose"       },
              { M.fTrigger,  "/user/hand/left/input/trigger/value"  }, { M.fTrigger,  "/user/hand/right/input/trigger/value"  },
              { M.fShoot,    "/user/hand/right/input/b/click"       }, { M.fRecenter, "/user/hand/right/input/a/click"        },
              { M.fExitAct,  "/user/hand/left/input/menu/click"     }, { M.fPanelAct, "/user/hand/left/input/x/click"         },
              { M.fBindY,    "/user/hand/left/input/y/click"        },
              { M.fBindStick, "/user/hand/left/input/thumbstick/click" }, { M.fBindStick, "/user/hand/right/input/thumbstick/click" },
              { M.fBuzz,     "/user/hand/left/output/haptic"        }, { M.fBuzz,     "/user/hand/right/output/haptic"        } });
  // Valve Index: the left a and b stand for X and Y, the left system button for menu.
  M.suggest("/interaction_profiles/valve/index_controller",
            { { M.fGripPose, "/user/hand/left/input/grip/pose"      }, { M.fGripPose, "/user/hand/right/input/grip/pose"      },
              { M.fGrab,     "/user/hand/left/input/squeeze/value"  }, { M.fGrab,     "/user/hand/right/input/squeeze/value"  },
              { M.fStick,    "/user/hand/left/input/thumbstick"     }, { M.fStick,    "/user/hand/right/input/thumbstick"     },
              { M.fAimPose,  "/user/hand/left/input/aim/pose"       }, { M.fAimPose,  "/user/hand/right/input/aim/pose"       },
              { M.fTrigger,  "/user/hand/left/input/trigger/value"  }, { M.fTrigger,  "/user/hand/right/input/trigger/value"  },
              { M.fShoot,    "/user/hand/right/input/b/click"       }, { M.fRecenter, "/user/hand/right/input/a/click"        },
              { M.fExitAct,  "/user/hand/left/input/system/click"   }, { M.fPanelAct, "/user/hand/left/input/a/click"         },
              { M.fBindY,    "/user/hand/left/input/b/click"        },
              { M.fBindStick, "/user/hand/left/input/thumbstick/click" }, { M.fBindStick, "/user/hand/right/input/thumbstick/click" },
              { M.fBuzz,     "/user/hand/left/output/haptic"        }, { M.fBuzz,     "/user/hand/right/output/haptic"        } });
  M.suggest("/interaction_profiles/khr/simple_controller",
            { { M.fGripPose, "/user/hand/left/input/grip/pose"      }, { M.fGripPose, "/user/hand/right/input/grip/pose"      },
              { M.fGrab,     "/user/hand/left/input/select/click"   }, { M.fGrab,     "/user/hand/right/input/select/click"   },
              { M.fExitAct,  "/user/hand/left/input/menu/click"     },
              { M.fBuzz,     "/user/hand/left/output/haptic"        }, { M.fBuzz,     "/user/hand/right/output/haptic"        } });
  if ( ! M.make_space(M.fGripPose, 0, &M.fHandSpace[0]) ||
       ! M.make_space(M.fGripPose, 1, &M.fHandSpace[1]) ||
       ! M.make_space(M.fAimPose,  0, &M.fAimSpace[0])  ||
       ! M.make_space(M.fAimPose,  1, &M.fAimSpace[1]))
    return false;
  XrSessionActionSetsAttachInfo sasai { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
  sasai.countActionSets = 1;
  sasai.actionSets      = &M.fActionSet;
  if ( ! M.ok(xrAttachSessionActionSets(M.fSession, &sasai), "xrAttachSessionActionSets")) return false;

  uint32_t n_views = 0;
  XrViewConfigurationView vcv[2] = { { XR_TYPE_VIEW_CONFIGURATION_VIEW }, { XR_TYPE_VIEW_CONFIGURATION_VIEW } };
  if ( ! M.ok(xrEnumerateViewConfigurationViews(M.fInstance, M.fSystem, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                                2, &n_views, vcv), "xrEnumerateViewConfigurationViews"))
    return false;

  // sRGB without GL_FRAMEBUFFER_SRGB: the colours look as on the desktop.
  uint32_t n_fmt = 0;
  xrEnumerateSwapchainFormats(M.fSession, 0, &n_fmt, 0);
  std::vector<int64_t> fmts(n_fmt);
  xrEnumerateSwapchainFormats(M.fSession, n_fmt, &n_fmt, fmts.data());
  int64_t fmt = fmts.empty() ? GL_RGBA8 : fmts[0];
  for (int64_t want : { (int64_t) GL_SRGB8_ALPHA8, (int64_t) GL_RGBA8 })
  {
    bool found = false;
    for (int64_t f : fmts) if (f == want) found = true;
    if (found) { fmt = want; break; }
  }

  for (int e = 0; e < 2; ++e)
  {
    Impl::Eye &E = M.fEyes[e];
    E.fW = vcv[e].recommendedImageRectWidth;
    E.fH = vcv[e].recommendedImageRectHeight;

    XrSwapchainCreateInfo sc { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    sc.usageFlags  = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    sc.format      = fmt;
    sc.sampleCount = 1;
    sc.width       = E.fW;
    sc.height      = E.fH;
    sc.faceCount   = 1;
    sc.arraySize   = 1;
    sc.mipCount    = 1;
    if ( ! M.ok(xrCreateSwapchain(M.fSession, &sc, &E.fSwapchain), "xrCreateSwapchain")) return false;

    uint32_t n_img = 0;
    xrEnumerateSwapchainImages(E.fSwapchain, 0, &n_img, 0);
    E.fImages.assign(n_img, { XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR });
    xrEnumerateSwapchainImages(E.fSwapchain, n_img, &n_img, (XrSwapchainImageBaseHeader*) E.fImages.data());

    glGenFramebuffers(1, &E.fFBO);
    glGenRenderbuffers(1, &E.fDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, E.fDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, E.fW, E.fH);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
  }

  XrInstanceProperties ip { XR_TYPE_INSTANCE_PROPERTIES };
  xrGetInstanceProperties(M.fInstance, &ip);
  printf("PupilXr: %s, %dx%d per eye, format 0x%llx, %.3g m per unit.\n", ip.runtimeName,
         M.fEyes[0].fW, M.fEyes[0].fH, (unsigned long long) fmt, M.fCortex.fRig.Scale());
  fflush(stdout);
  return true;
}

bool PupilXr::RequestExit()
{
  if ( ! m->bRunning) return false;
  return XR_SUCCEEDED(xrRequestExitSession(m->fSession));
}

bool PupilXr::TakesWindow() const
{
  return m->fPupil->mInfo->GetXrWindowSource() != PupilInfo::XWS_Own;
}

void PupilXr::DrawWindow(int w, int h)
{
  // The window is also black between a switch to XWS_Eye and the next frame's copy, as bCopyEye is set at the
  // frame's start.
  if (m->fEyeCopy.fFBO == 0 || ! m->bCopyEye)
  {
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    draw_black_label(m->fLabelFont, m->fPupil->mDriver->GetScribe() != 0, w, h);
    return;
  }
  // Its middle at the window's aspect; all of it when it was made at the window's size.
  const Target &T = m->fEyeCopy;
  Int_t sw = T.fW, sh = T.fH;
  if ((Double_t) w / h > (Double_t) sw / sh) sh = sw * h / w; else sw = sh * w / h;
  const Int_t sx = (T.fW - sw) / 2, sy = (T.fH - sh) / 2;
  glBindFramebuffer(GL_READ_FRAMEBUFFER, T.fFBO);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  glBlitFramebuffer(sx, sy, sx + sw, sy + sh, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/**************************************************************************/
// Input and action
/**************************************************************************/
// poll_events follows the session's state. read_input reads the controllers into the frame's Impressio and lets the
// cortex perceive it, and act lets the intentios act. laser_event and overlay_event send their events through the
// pupil's own event delivery, and pick_node picks along a laser for the old pick.

bool PupilXr::poll_events()
{
  Impl &M = *m;
  XrEventDataBuffer ev { XR_TYPE_EVENT_DATA_BUFFER };
  while (xrPollEvent(M.fInstance, &ev) == XR_SUCCESS)
  {
    if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
    {
      XrSessionState s = ((XrEventDataSessionStateChanged*) &ev)->state;
      if (s == XR_SESSION_STATE_READY)
      {
        XrSessionBeginInfo bi { XR_TYPE_SESSION_BEGIN_INFO };
        bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        M.bRunning = M.ok(xrBeginSession(M.fSession, &bi), "xrBeginSession");
      }
      else if (s == XR_SESSION_STATE_STOPPING)
      {
        xrEndSession(M.fSession);
        M.bRunning = false;
      }
      else if (s == XR_SESSION_STATE_EXITING || s == XR_SESSION_STATE_LOSS_PENDING)
      {
        M.bExit = true;
      }
    }
    else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
    {
      M.bExit = true;
    }
    ev = { XR_TYPE_EVENT_DATA_BUFFER };
  }
  return ! M.bExit;
}

void PupilXr::read_input(long long t)
{
  Impl &M = *m;
  M.pulse(t);

  // The data of the frame, as given, and what the Cortex recognises in them.
  auto imp = std::make_shared<Impressio>();
  imp->fFrame = M.fFrames;
  M.fCur = imp;
  XrActiveActionSet aas { M.fActionSet, XR_NULL_PATH };
  XrActionsSyncInfo si { XR_TYPE_ACTIONS_SYNC_INFO };
  si.countActiveActionSets = 1;
  si.activeActionSets      = &aas;
  imp->bFocused = xrSyncActions(M.fSession, &si) == XR_SUCCESS;
  for (int h = 0; h < 2 && imp->bFocused; ++h)
  {
    Datum &d = imp->fData[h];
    d.fTime   = t;
    d.fSensor = h == 0 ? Datum::S_LeftHand : Datum::S_RightHand;
    HTransD pose;
    bool   ok = M.locate(M.fHandSpace[h], t, pose);
    d.SetPose(0, pose, ok);
    ok = M.locate(M.fAimSpace[h], t, pose);
    d.SetPose(1, pose, ok);
    if (M.down(h == 1 ? M.fRecenter : M.fPanelAct, h)) d.fButtons |= Datum::B_Lower;
    if (M.down(h == 1 ? M.fShoot    : M.fBindY,    h)) d.fButtons |= Datum::B_Upper;
    if (M.down(M.fBindStick, h))                       d.fButtons |= Datum::B_StickClick;
    if (h == 0 && M.down(M.fExitAct, h))               d.fButtons |= Datum::B_Menu;
    M.stick(h, d.fAxis[0], d.fAxis[1]);
    d.fAxis[2] = M.value(M.fTrigger, h);
    d.fAxis[3] = M.value(M.fGrab, h);
  }
  Datum &head = imp->fData[Datum::S_Head];
  head.fTime   = t;
  head.fSensor = Datum::S_Head;
  head.SetPose(0, M.fHead, M.bViewsOk);
  {
    GLED_PROF_ZONE("pick deliver");
    M.fFx->Deliver();
  }
  M.fCortex.Perceive(*imp);

  // The grip's closing, felt.
  for (int h = 0; h < 2; ++h)
    if (imp->fHand[h].bGrab && imp->fHand[h].bGrabChanged) M.buzz(h);
}

void PupilXr::act(double dt)
{
  // The left menu button ends the session; the cortex's intentios do the rest.
  Impl &M = *m;
  Impressio &imp = *M.fCur;
  if (imp.fHand[0].fMenu.bDown) xrRequestExitSession(M.fSession);
  M.fCortex.Intend(imp, dt);
  if (imp.bFocused && ! M.bViewsOk) return;
  publish_holds();
  M.fMemoria.Remember(M.fCur);
}

void PupilXr::publish_holds()
{
  // To the renderer of PupilInfo::XrHandles in this pupil, for the handles.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  ZRlHandleStyle_GL_Rnr *hs = handle_style();
  if ( ! hs) return;
  hs->SetActive(true);
  for (int h = 0; h < 2; ++h)
  {
    const Impressio::Hand &H = M.fCur->fHand[h];
    hs->SetHand(h, H.fHeld ? P.fImg->fEye->DemangleID2Lens(H.fHeld) : 0, (ZRlHandleStyle::State_e) H.fState,
                H.fHover && ! H.fHeld ? P.fImg->fEye->DemangleID2Lens(H.fHover) : 0);
  }
}

ZRlHandleStyle_GL_Rnr* PupilXr::handle_style()
{
  Pupil &P = *m->fPupil;
  ZRlHandleStyle *hs;
  {
    GLensReadHolder _lck(P.mInfo);
    hs = P.mInfo->GetXrHandles();
  }
  return hs ? dynamic_cast<ZRlHandleStyle_GL_Rnr*>(P.mDriver->GetLensRnr(hs)) : 0;
}

ZColor PupilXr::hold_color(int state)
{
  ZRlHandleStyle_GL_Rnr *hs = handle_style();
  return hs ? hs->Color(state) : ZRlHandleStyle::DefaultColor((ZRlHandleStyle::State_e) state);
}

ZNode* PupilXr::pick_node(const HTransD& pose, bool box, ZNode** refused, Double_t* dist_hit)
{
  // Picks along the laser from pose, in a frustum 1 degree across, or in a
  // 10 cm box about a hand, and returns a node that has a parent, by the rule
  // of 5 cm (GLQueuePick::Choose), so a WSPoint's collar wins over its seed's
  // tube. Without one, refused gets the first node it skipped as ridden.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  const GTime t0 = GTime::Now();
  struct Timer { Double_t &s; const GTime &t0; ~Timer() { s += (GTime::Now() - t0).ToDouble(); } } timer { M.fPickSum, t0 };

  HTransD mv = pose;
  mv.Invert();
  mv *= M.fCortex.fRig.RefFromWorld();
  ID_t node, skipped;
  Double_t dist;
  try { P.PickLaser(mv, box, node, skipped, dist); }
  catch (Exc_t& exc) { printf("PupilXr: pick failed: %s.\n", exc.Data()); return 0; }
  auto lens = [&](ID_t id) { return id ? dynamic_cast<ZNode*>(P.fImg->fEye->DemangleID2Lens(id)) : (ZNode*) 0; };
  if (refused)  *refused  = lens(skipped);
  if (dist_hit) *dist_hit = dist;
  return lens(node);
}

void PupilXr::Recenter()
{
  m->fCortex.fRig.Recenter();
}

void PupilXr::sticks_off()
{
  PupilInfo &PI = *m->fPupil->mInfo;
  PI.fXrSticksOn = false;
  for (auto &s : PI.fXrSticks) s = 0;
}

int PupilXr::laser_event(int ev, int button, const HTransD& aim)
{
  // A mouse event along the laser, with the ray in the camera-base frame,
  // through the pupil's normal event delivery.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;

  HTransD inv = M.fCortex.fRig.RefFromWorld() * M.fBase;
  inv.Invert();
  HVectorD pos = pos_of(aim), dir = axis_of(aim, 2) * -1.0;
  inv.MultiplyIP(pos);
  inv.RotateIP(dir);
  dir.Normalize();

  A_Rnr::Fl_Event e;
  P.setup_rnr_event(ev, e);
  e.fButton  = button;
  e.fButtons = ev == FL_PUSH ? FL_BUTTON(button) : 0;
  e.fState   = e.fButtons;
  P.mDriver->SetFixedMouseRay(pos, dir);
  // Not to the overlay, which picks at window pixels; the panel works it.
  const int r = P.deliver_rnr_event(e, false);
  P.mDriver->ReleaseFixedMouseRay();
  return r;
}

void PupilXr::overlay_event(int ev, int x, int y)
{
  // A mouse event at window pixels of the panel, to the overlay only. Overlay
  // picking uses the window's viewport.
  Pupil &P = *m->fPupil;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, P.w(), P.h());

  A_Rnr::Fl_Event e;
  P.setup_rnr_event(ev, e);
  e.fX         = x;
  e.fY         = y;
  e.fButton    = 1;
  e.fButtons   = (ev == FL_PUSH || ev == FL_DRAG) ? FL_BUTTON1 : 0;
  e.fState     = e.fButtons;
  e.fText      = "";
  e.fIsOverlay = true;
  P.mDriver->PreEventHandling(e);
  P.handle_overlay(e);
}

/**************************************************************************/
// The panel and the eyes
/**************************************************************************/
// The panel is the pupil's overlay lens rendered alone into fPanel, which YrOverlay shows above the left hand. Each
// eye renders the scene through the pupil's driver into its swapchain image, then YrOverlay's aids over it.

void PupilXr::render_panel()
{
  // The overlay alone, as the pupil's window draws it, on a clear background.
  GLED_PROF_ZONE("xr panel");
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  if ( ! M.fCur || ! M.fCur->bPanel) return;

  const GLenum rgba8 = GL_RGBA8;
  if (M.fPanel.Setup(P.w(), P.h(), 1, &rgba8, 1) != GLFrameTarget::S_Ok) return;
  // The panel's quad samples the texture between texels.
  glTextureParameteri(M.fPanel.ResultColor(), GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTextureParameteri(M.fPanel.ResultColor(), GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  M.fPanel.Bind();
  glViewport(0, 0, P.w(), P.h());
  P.mDriver->SetProjBase(HTransD());
  P.SetProjection();
  P.mDriver->SetCamera({ HTransD(), P.mRnrCamera.fProjection });
  P.rnr_default_init();
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  // Render draws the overlay into its target, the panel.
  P.mDriver->SetRenderTargets({ nullptr, &M.fPanel });
  if (RnrRecord::Scribe *s = P.mDriver->GetScribe()) s->SetKind(RnrRecord::K_Panel);
  P.Render(false, true);
  P.mDriver->SetRenderTargets({});

  // Takes the box of the overlay's items that the render found, in window pixels, with a margin.
  const Int_t  w = P.w(), h = P.h(), mg = 8;
  const Int_t *b = P.mOverlayBox;
  if (b[2] <= b[0] || b[3] <= b[1])
  {
    M.fBox[0] = M.fBox[1] = M.fBox[2] = M.fBox[3] = 0;
  }
  else
  {
    M.fBox[0] = TMath::Max(b[0] - mg, 0); M.fBox[1] = TMath::Max(b[1] - mg, 0);
    M.fBox[2] = TMath::Min(b[2] + mg, w); M.fBox[3] = TMath::Min(b[3] + mg, h);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void PupilXr::render_eye(int e)
{
  GLED_PROF_ZONE("xr eye");
  Impl      &M = *m;
  Impl::Eye &E = M.fEyes[e];
  Pupil     &P = *M.fPupil;

  uint32_t idx = 0;
  XrSwapchainImageAcquireInfo ai { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
  if ( ! M.ok(xrAcquireSwapchainImage(E.fSwapchain, &ai, &idx), "xrAcquireSwapchainImage")) return;
  XrSwapchainImageWaitInfo wi { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
  wi.timeout = XR_INFINITE_DURATION;
  xrWaitSwapchainImage(E.fSwapchain, &wi);

  glBindFramebuffer(GL_FRAMEBUFFER, E.fFBO);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, E.fImages[idx].image, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, E.fDepth);
  // Without usable images (in the harness, Mesa's llvmpipe refuses lavapipe's
  // memory) the left eye is drawn for the pupil window only.
  const bool direct = glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
  if (direct)
  {
    if ( ! M.bImagesBad)
    {
      printf("PupilXr: the eye images cannot be drawn into; the left eye goes to the pupil window only.\n");
      fflush(stdout);
      M.bImagesBad = true;
    }
    if (e != 0 || ! M.bCopyEye)
    {
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
      xrReleaseSwapchainImage(E.fSwapchain, &ri);
      return;
    }
    M.fEyeCopy.ensure(E.fW, E.fH, true);
    glBindFramebuffer(GL_FRAMEBUFFER, M.fEyeCopy.fFBO);
  }
  glViewport(0, 0, E.fW, E.fH);

  HTransD view = pose_to_trans(M.fViews[e].pose);
  view.Invert();
  P.mDriver->SetProjBase(HTransD());
  P.mDriver->SetCamera(eye_camera(M.fViews[e], M.fCortex.fRig.RefFromWorld()));

  P.rnr_default_init();
  // The placement scales, so normals need renormalising for lighting.
  glEnable(GL_NORMALIZE);
  {
    GLED_PROF_ZONE("eye scene");
    if (RnrRecord::Scribe *s = P.mDriver->GetScribe()) s->SetKind(RnrRecord::K_Eye, e);
    // The last eye drawn leaves its render queue for the hover's pick: the right eye, culled by planes about both eyes'
    // views, or the left one when the images cannot be drawn into.
    struct Pickable { GLRnrDriver *d; ~Pickable() { d->SetQueuePickable(false); } } pickable { P.mDriver };
    if (M.bQueuePick && (e == 1 || M.bImagesBad))
    {
      P.mDriver->SetQueuePickable(true);
      if (e == 1)
      {
        RnrFrustum both;
        both_eyes_planes(M.fViews, M.fCortex.fRig.RefFromWorld(), both);
        P.mDriver->SetCullPlanes(both);
      }
    }
    P.Render(true, false);
  }
  glDisable(GL_NORMALIZE);

  glLoadMatrixd(view.Array());
  if (Memoria::Ptr now = M.fMemoria.Now())
  {
    YrOverlay::Look look;
    for (int st = 0; st < 6; ++st) look.fColor[st] = hold_color(st);
    look.fPanelTex   = M.fPanel.ResultColor();
    look.fPanelUV[0] = (Float_t) M.fBox[0] / P.w();
    look.fPanelUV[1] = (Float_t) M.fBox[1] / P.h();
    look.fPanelUV[2] = (Float_t) M.fBox[2] / P.w();
    look.fPanelUV[3] = (Float_t) M.fBox[3] / P.h();
    GLED_PROF_ZONE("eye overlay");
    M.fOverlay.Draw(*now, M.fMemoria, look);
  }

  if (e == 0 && M.bCopyEye && ! direct)
  {
    // The middle of the left eye, at the window's aspect, for the desktop.
    const Int_t w = P.w(), h = P.h();
    M.fEyeCopy.ensure(w, h, false);
    Int_t sw = E.fW, sh = E.fH;
    if ((Double_t) w / h > (Double_t) sw / sh) sh = sw * h / w; else sw = sh * w / h;
    const Int_t sx = (E.fW - sw) / 2, sy = (E.fH - sh) / 2;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, E.fFBO);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, M.fEyeCopy.fFBO);
    glBlitFramebuffer(sx, sy, sx + sw, sy + sh, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
  xrReleaseSwapchainImage(E.fSwapchain, &ri);
}

/**************************************************************************/
// The frame
/**************************************************************************/
// FLTK's idle loop calls frame(). It waits for OpenXR's frame, locates the eyes and the ride, reads the input and
// acts, renders and hands over the panel and the eyes, then does the work that can wait, such as the picks.

void PupilXr::frame()
{
  Impl  &M = *m;
  Pupil &P = *M.fPupil;

  if ( ! poll_events())
  {
    printf("PupilXr: session ended after %lld frames.\n", M.fFrames);
    fflush(stdout);
    sticks_off();
    P.mXr = 0;
    // Deletes this session with its Impl; only P may be used after it.
    delete this;
    P.redraw();
    return;
  }
  if ( ! M.bRunning)
  {
    usleep(10000);
    return;
  }

  const GTime t0 = GTime::Now();
  if (M.fFrames > 0) M.fGapSum += (t0 - M.fFrameEnd).ToDouble();
  const Int_t source = P.mInfo->GetXrWindowSource();
  M.bCopyEye = source == PupilInfo::XWS_Eye;
  if (source != M.fWindowSource) P.redraw();
  M.fWindowSource = source;

  P.make_current();
  // The Eye may have deleted renderers since the last frame's eyes, whose queue no pick may read now.
  P.mDriver->QueuePick().Forget();
  M.fCollectTime = 0;
  M.fCollectBytes = 0;

  XrFrameWaitInfo wi { XR_TYPE_FRAME_WAIT_INFO };
  XrFrameState    fs { XR_TYPE_FRAME_STATE };
  M.step(Impl::FS_WaitStart);
  {
    GLED_PROF_ZONE("xr wait");
    if ( ! M.ok(xrWaitFrame(M.fSession, &wi, &fs), "xrWaitFrame")) return;
  }
  M.step(Impl::FS_WaitEnd);
  const GTime t1 = GTime::Now();
  M.fWaitSum += (t1 - t0).ToDouble();
  M.fPeriod   = fs.predictedDisplayPeriod;
  XrFrameBeginInfo bi { XR_TYPE_FRAME_BEGIN_INFO };
  if ( ! M.ok(xrBeginFrame(M.fSession, &bi), "xrBeginFrame")) return;

  const XrTime   t  = fs.predictedDisplayTime;
  const Double_t dt = M.fLastTime ? TMath::Min(1e-9 * (t - M.fLastTime), 0.1) : 0;
  M.fLastTime = t;

  // The eyes, the head between them, and the frame the headset rides.
  M.bViewsOk = false;
  // The ride, the cortex and both eyes use the ridden chain read below, so they
  // see a moving base at one place. The guard clears it when the frame ends.
  struct RiddenGuard { RnrDriver *d; ~RiddenGuard() { d->SetRidden({}); } } ridden_guard { P.mDriver };
  if (fs.shouldRender)
  {
    XrViewLocateInfo li { XR_TYPE_VIEW_LOCATE_INFO };
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime           = t;
    li.space                 = M.fSpace;
    XrViewState vs { XR_TYPE_VIEW_STATE };
    uint32_t    n_views = 0;
    M.ok(xrLocateViews(M.fSession, &li, &vs, 2, &n_views, M.fViews), "xrLocateViews");
    const XrViewStateFlags valid = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    if (n_views == 2 && (vs.viewStateFlags & valid) == valid)
    {
      M.fHead = pose_to_trans(M.fViews[0].pose);
      const XrVector3f &a = M.fViews[0].pose.position, &b = M.fViews[1].pose.position;
      M.fHead.CM(0, 3) = (a.x + b.x) / 2;
      M.fHead.CM(1, 3) = (a.y + b.y) / 2;
      M.fHead.CM(2, 3) = (a.z + b.z) / 2;
      try
      {
        std::vector<RnrRiddenNode> ridden = read_ridden(P.mInfo);
        const ID_t rides = ridden.empty() ? 0 : ridden.front().fNode->GetSaturnID();
        if (rides != M.fRides)
        {
          if (rides) printf("PupilXr: the headset rides %s now.\n", ridden.front().fNode->Identify().Data());
          else printf("PupilXr: the headset rides nothing now.\n");
          fflush(stdout);
          M.fRides = rides;
        }
        P.mDriver->SetRidden(std::move(ridden));
        HTransD ride = P.RideFrame();
        ride.Invert();
        // Gled's frame (x forward, y left, z up) to GL's eye axes (x right, y up, -z forward).
        HTransD axes;
        axes.CM(0, 0) = 0; axes.CM(0, 1) = -1;
        axes.CM(1, 1) = 0; axes.CM(1, 2) =  1;
        axes.CM(2, 2) = 0; axes.CM(2, 0) = -1;
        M.fLook  = axes * ride;
        M.fBase  = P.mCamBaseTrans;
        M.bViewsOk = true;
      }
      catch (Exc_t& exc)
      {
        printf("PupilXr: camera setup failed: %s.\n", exc.Data());
      }
    }
  }

  {
    GLED_PROF_ZONE("xr input");
    read_input(t);
  }
  M.step(Impl::FS_InputEnd);
  {
    GLED_PROF_ZONE("xr act");
    act(dt);
  }
  M.step(Impl::FS_ActEnd);

  // Both eyes take the head as the rig placed it this frame, and one time.
  // A head not located keeps the last one, held here because the desktop
  // Pupil's frames release the driver's.
  if (M.fCur && M.fCur->Located())
  {
    HTransD world_from_ref = M.fCortex.fRig.RefFromWorld();
    world_from_ref.Invert();
    const HVectorD head = world_from_ref.Multiply(M.fCur->fData[Datum::S_Head].fPose[0].GetPos());
    M.fHeadAt[0] = head.x; M.fHeadAt[1] = head.y; M.fHeadAt[2] = head.z;
    M.bHeadAt = true;
  }
  if (M.bHeadAt) P.mDriver->SetFrameHead(M.fHeadAt);
  P.mDriver->SetFrameTime(GTime::Now().ToDouble());

  XrCompositionLayerProjectionView pv[2];
  XrCompositionLayerProjection     layer { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
  const XrCompositionLayerBaseHeader *layers[1];
  uint32_t n_layers = 0;
  M.watch();
  if (M.bViewsOk)
  {
    // Every xrBeginFrame needs its xrEndFrame.
    try { render_panel(); }
    catch (Exc_t& exc) { printf("PupilXr: panel render failed: %s.\n", exc.Data()); }
    M.step(Impl::FS_PanelEnd);
    for (int e = 0; e < 2; ++e)
    {
      try { render_eye(e); }
      catch (Exc_t& exc) { printf("PupilXr: render failed: %s.\n", exc.Data()); }

      pv[e] = { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW };
      pv[e].pose                      = M.fViews[e].pose;
      pv[e].fov                       = M.fViews[e].fov;
      pv[e].subImage.swapchain        = M.fEyes[e].fSwapchain;
      pv[e].subImage.imageRect.extent = { M.fEyes[e].fW, M.fEyes[e].fH };
    }
    M.step(Impl::FS_EyesEnd);
    layer.space     = M.fSpace;
    layer.viewCount = 2;
    layer.views     = pv;
    layers[n_layers++] = (const XrCompositionLayerBaseHeader*) &layer;
  }

  XrFrameEndInfo ei { XR_TYPE_FRAME_END_INFO };
  ei.displayTime          = t;
  ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  ei.layerCount           = n_layers;
  ei.layers               = layers;
  M.ok(xrEndFrame(M.fSession, &ei), "xrEndFrame");
  M.step(Impl::FS_HandOver);
  GLED_PROF_FRAME();
  if (M.bCopyEye) P.redraw();

  M.fFrameEnd = GTime::Now();
  M.fWorkSum += (M.fFrameEnd - t1).ToDouble();
  // Work that can wait a frame, such as the hover picks, in time the next
  // xrWaitFrame would spend waiting. Here, before returning, because the
  // ridden guard clears the ridden chain, which the picks skip, on return.
  {
    // The picks after the hand-over count in fAfterSum, so fPickSum keeps only the picks made before the hand-over.
    const Double_t picking = M.fPickSum;
    GLED_PROF_ZONE("xr after hand-over");
    try
    {
      M.fCortex.AfterHandOver();
      M.fFx->OldPicks();
    }
    catch (Exc_t& exc) { printf("PupilXr: work after the hand-over failed: %s.\n", exc.Data()); }
    // Drops the asks that were let go, and those made two frames ago or earlier that are still unanswered.
    M.fFx->drop_asks(M.fFrames - 2);
    M.fPickSum   = picking;
    M.fAfterSum += (GTime::Now() - M.fFrameEnd).ToDouble();
  }
  M.step(Impl::FS_AfterEnd);
  // Every 600 frames, prints the rates and times per frame, and the counts of the picks from the queue.
  if (M.fFrames++ % 600 == 0) report();
  if (RnrRecord::Scribe *s = P.mDriver->GetScribe())
  {
    RnrRecord::Headset h = M.headset(*s, fs);
    s->EndFrame(t0, &h);
  }
}

void PupilXr::report()
{
  Impl &M = *m;
  Pupil &P = *M.fPupil;
  if (M.fFrames > 1)
    printf("PupilXr: %.1f frames per second, display period %.2f ms; per frame: "
           "wait %.2f ms, render %.2f ms (of it picking %.2f ms), "
           "between frames %.2f ms (of it after the hand-over %.2f ms); "
           "listing the markers %.2f ms, %d times.\n",
           600 / (M.fFrameEnd - M.fRateStart).ToDouble(), 1e-6 * M.fPeriod,
           1e3 * M.fWaitSum / 600, 1e3 * M.fWorkSum / 600, 1e3 * M.fPickSum / 600,
           1e3 * M.fGapSum / 600, 1e3 * M.fAfterSum / 600, M.fMarkN ? 1e3 * M.fMarkSum / M.fMarkN : 0.0, M.fMarkN);
  if (M.fFrames > 1 && M.bQueuePick)
  {
    GLQueuePick &qp = P.mDriver->QueuePick();
    const GLQueuePick::Counts &c = qp.GetCounts();
    TString refused;
    ULong64_t n_refused = 0;
    for (int r = 0; r < GLQueuePick::R_N; ++r)
    {
      refused += TString::Format("%s %s %llu", r ? "," : "", GLQueuePick::RefusalName(r), c.fRefused[r]);
      n_refused += c.fRefused[r];
    }
    // The asked ones are the served, dropped, refused and pending ones; the dropped include those let go.
    printf("PupilXr: picks from the queue: asked %llu, served %llu, dropped %llu (let go %llu), refused %llu, "
           "pending %u; late %llu; refused by reason:%s; not wholly in view %llu; checked %llu, differing %llu.\n",
           c.fAsked, c.fServed, c.fDropped, M.fPickExpired, n_refused, qp.Pending(), M.fPickLate, refused.Data(),
           c.fNotWhole, M.fPickChecked, M.fPickDiffer);
    const Double_t passes = std::max<ULong64_t>(c.fPassed, 1);
    printf("PupilXr: queue picks' items per ID pass, over %llu passes: could draw %.1f, culled %.1f, drawn %.1f; the "
           "exact check compared %llu, culled with a fragment %llu, drawn with other depths %llu.\n",
           c.fPassed, c.fQueued / passes, c.fCulled / passes, c.fDrawn / passes, c.fChecked, c.fCheckCulledHit,
           c.fCheckDiffer);
    qp.ResetCounts();
    M.fPickLate = M.fPickExpired = M.fPickChecked = M.fPickDiffer = 0;
  }
  fflush(stdout);
  M.fRateStart = M.fFrameEnd;
  M.fWaitSum   = M.fWorkSum = M.fGapSum = M.fPickSum = M.fAfterSum = M.fMarkSum = 0;
  M.fMarkN     = 0;
}

void PupilXr::IdleCallback(void* pxr)
{
  ((PupilXr*) pxr)->frame();
}

#else

using namespace gled;

struct PupilXr::Impl {};

PupilXr::PupilXr(Pupil* pupil) : m(0) {}
PupilXr::~PupilXr() {}

bool PupilXr::Init()
{
  printf("PupilXr: gled was built without OpenXR.\n");
  return false;
}

bool PupilXr::RequestExit()          { return false; }
void PupilXr::Recenter()             {}
bool PupilXr::TakesWindow() const    { return false; }
void PupilXr::DrawWindow(int, int)   {}
void PupilXr::IdleCallback(void*)    {}

#endif
