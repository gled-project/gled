// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PupilXr.h"
#include "Pupil.h"
#include <Glasses/PupilInfo.h>
#include <Glasses/ZNode.h>
#include <Glasses/WGlButton.h>
#include <Stones/ZMIR.h>
#include <Eye/Eye.h>
#include <RnrBase/XrRig.h>
#include <RnrBase/XrGrab.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/GLTextNS.h>
#include <Rnr/GL/ZRlHandleStyle_GL_Rnr.h>
#include <Gled/GTime.h>
#include <Gled/GledNS.h>

#include <TMath.h>
#include <TDataMember.h>
#include <TDataType.h>
#include <TPRegexp.h>
#include <TSystem.h>

#include <cstdio>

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
#include <deque>
#include <cmath>
#include <list>
#include <memory>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <unistd.h>

using namespace gled;

namespace
{
  const XrSpaceLocationFlags kPoseValid =
    XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;

  // Read locks on the camera base and its parents for one frame, so the
  // ridden frame and both eyes see a moving base at the same place. The
  // PupilInfo goes first, as in its MIRs that lock the chain (SetCameraBase).
  struct BaseChainLock
  {
    std::vector<ZGlass*> fLocked;
    BaseChainLock(PupilInfo* pi)
    {
      pi->ReadLock(); fLocked.push_back(pi);
      ZNode *n = pi->GetCameraBase();
      while (n) { n->ReadLock(); fLocked.push_back(n); n = n->GetParent(); }
    }
    ~BaseChainLock() { for (auto i = fLocked.rbegin(); i != fLocked.rend(); ++i) (*i)->ReadUnlock(); }
  };

  ZTrans pose_to_trans(const XrPosef& pose)
  {
    const XrQuaternionf &q = pose.orientation;
    const Double_t x = q.x, y = q.y, z = q.z, w = q.w;
    const Double_t R[3][3] = { { 1 - 2*(y*y + z*z), 2*(x*y - z*w),     2*(x*z + y*w)     },
                               { 2*(x*y + z*w),     1 - 2*(x*x + z*z), 2*(y*z - x*w)     },
                               { 2*(x*z - y*w),     2*(y*z + x*w),     1 - 2*(x*x + y*y) } };
    ZTrans t;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        t.CM(i, j) = R[i][j];
    t.CM(0, 3) = pose.position.x;
    t.CM(1, 3) = pose.position.y;
    t.CM(2, 3) = pose.position.z;
    return t;
  }

  ZPoint pos_of(const ZTrans& t) { return ZPoint(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
  ZPoint axis_of(const ZTrans& t, int i) { return ZPoint(t.CM(0, i), t.CM(1, i), t.CM(2, i)); }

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

// A button's press in one frame: down, up after less than 0.6 s, or held for 0.6 s.
struct PupilXr::Press
{
  bool bDown = false, bShort = false, bUp = false, bLong = false;
};

// The controllers in one frame: poses in the reference space, buttons, sticks.
// Arrays are left, right.
struct PupilXr::Input
{
  bool    bFocused      = false;
  ZTrans  fGrip[2];
  bool    bGripValid[2] = { false, false };
  bool    bGrab[2]      = { false, false };
  Float_t fStick[4]     = { 0, 0, 0, 0 };    // left x, y, right x, y
  ZTrans  fAim[2];
  bool    bAimValid[2]  = { false, false };
  bool    bTrigger[2]   = { false, false }, bTriggerChanged[2] = { false, false };
  Press   fB, fY;
  bool    bExit         = false, bRecenter = false, bHome = false, bPanelToggle = false;
  bool    bBind[2]      = { false, false };   // left and right stick clicks
};

// A member of a held node that a motion of the hand works; see PupilInfo::XrKnobs.
struct PupilXr::Knob
{
  GledNS::DataMemberInfo *fInfo = 0;
  Int_t                   fType = 0;
  Double_t                fValue = 0;   // As last sent.
};

// A node held by a hand, taken by its grip next to it or by its trigger on
// its laser. It moves with the hand while one of the two is down, and stays
// put while both are, when the hand's motion works its knobs.
struct PupilXr::Hold
{
  ID_t   fId    = 0;
  XrGrab fGrab;
  bool   bLaser = false;               // Held on the laser, else at the hand.
  bool   bGrip  = false, bTrig = false; // The buttons that hold it: pressed at or after the take.
  bool   bAdjust = false;
  bool   bCarry  = false;              // Flying and riding carry it; else it stays in the world.
  bool   bTake   = false;              // Take it from the lens at the next move,
  bool   bRetake = false;              // or again from fLocal.
  ZTrans fLocal;                       // Its transform as last sent.
  Double_t fLen  = 0;                  // From the hand, for the laser.
  Knob   fKnobs[3];
  XrDial fDials[3];                    // The aim's height, pitch and roll; set up at the take.

  // States a long B or Y goes back to: at the take, and at each switch
  // between moving and adjusting.
  struct State { ZTrans fLocal; Double_t fValue[3]; };
  std::vector<State> fUndo;
  ZRlHandleStyle::State_e HandleState() const
  {
    return bCarry ? (bAdjust ? ZRlHandleStyle::S_CarryAdjust : ZRlHandleStyle::S_CarryMove)
                  : (bAdjust ? ZRlHandleStyle::S_Adjust      : ZRlHandleStyle::S_Move);
  }
  bool Same(const State& s) const
  {
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 4; ++j)
        if (std::abs(fLocal.CM(i, j) - s.fLocal.CM(i, j)) > 1e-4) return false;
    for (int i = 0; i < 3; ++i)
      if (std::abs(fKnobs[i].fValue - s.fValue[i]) > 1e-6 * (std::abs(s.fValue[i]) + 1)) return false;
    return true;
  }
  // The position in the parent and the knobs over the last 6 s, for the readout.
  struct Sample { Double_t fT; Double_t fValue[6]; };
  std::deque<Sample> fHistory;
  Double_t fT = 0;
};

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

  // Per frame, waiting in xrWaitFrame, rendering and submitting, and the time
  // between frames, when FLTK runs the desktop pupil and the Eye.
  Long64_t        fFrames   = 0;
  GTime           fRateStart, fFrameEnd;
  Double_t        fWaitSum = 0, fWorkSum = 0, fGapSum = 0, fHoverSum = 0;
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
  bool            bGrabPrev[2]  = { false, false };
  bool            bTriggerPrev[2] = { false, false };
  XrTime          fADown        = 0;     // When A went down, 0 once its press is used.
  XrTime          fBDown = 0, fYDown = 0;
  int             fPulses[2]    = { 0, 0 };  // Pulses still to come for a refused grab.
  XrTime          fPulseNext[2] = { 0, 0 };

  // The placement, the ridden frame's view and the camera base, the head.
  XrRig           fRig;
  ZTrans          fLook, fBase, fHead;

  // The lasers of this frame, left and right; the right one's press on the
  // panel or in the scene.
  ZTrans          fAim[2];
  bool            bAimValid[2] = { false, false };
  Double_t        fLaserLen[2] = { 30, 30 };
  bool            bPanelPress = false, bScenePress = false;

  // The nodes the hands hold; a grip's hold is taken after the frame's
  // placement is known. B and Y pressed while their hand held work the hold.
  Hold            fHolds[2];
  bool            bHandDown[2] = { false, false };
  ZTrans          fGrip[2];
  bool            bGripValid[2] = { false, false };
  FTFont         *fFont = 0;     // For the readouts, loaded at the first.
  ID_t            fHover[2]    = { 0, 0 };   // What a free laser points at, every fourth frame,
  ZTrans          fHoverAim[2];               // picked along this aim in gled's world,
  Long64_t        fHoverFrame[2] = { -1000, -1000 };   // at this frame.
  bool            bBForHold = false, bYForHold = false;

  // The overlay panel above the left hand: the box of window pixels the
  // overlay draws in (GL's y up), found from the texture's alpha every few
  // frames; its frame (z toward the head) and half sizes in metres; and where
  // the laser is on it, in window pixels (FLTK's y down).
  Target          fPanel;
  bool            bPanelOn = true, bPanelShown = false;
  Int_t           fBox[4] = { 0, 0, 0, 0 };   // x0, y0, x1, y1
  Long64_t        fBoxFrame = -1000;
  ZTrans          fPanelFrame;
  Double_t        fPanelHW = 0, fPanelHH = 0;
  bool            bPanelHit = false;
  Int_t           fPanelX = 0, fPanelY = 0;

  // The pupil's window mirrors the left eye.
  bool            bMirror = true;
  Target          fMirror;
  bool            bImagesBad = false;   // The swapchain images cannot be drawn into.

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

  // A button that went down since the last sync.
  bool pressed(XrAction a, int hand)
  {
    XrActionStateGetInfo gi = get_info(a, hand);
    XrActionStateBoolean s { XR_TYPE_ACTION_STATE_BOOLEAN };
    xrGetActionStateBoolean(fSession, &gi, &s);
    return s.isActive && s.changedSinceLastSync && s.currentState;
  }

  // A squeeze or trigger past 0.6, held until it drops below 0.4.
  bool held(XrAction a, int hand, bool was)
  {
    XrActionStateGetInfo gi = get_info(a, hand);
    XrActionStateFloat s { XR_TYPE_ACTION_STATE_FLOAT };
    xrGetActionStateFloat(fSession, &gi, &s);
    return s.isActive && s.currentState > (was ? 0.4f : 0.6f);
  }

  // A button's press, timed from down_at, which is 0 once the press is used.
  PupilXr::Press press(XrAction a, int hand, XrTime t, XrTime& down_at)
  {
    XrActionStateGetInfo gi = get_info(a, hand);
    XrActionStateBoolean s { XR_TYPE_ACTION_STATE_BOOLEAN };
    xrGetActionStateBoolean(fSession, &gi, &s);
    PupilXr::Press p;
    const bool down = s.isActive && s.currentState;
    if (down && s.changedSinceLastSync) { p.bDown = true; down_at = t; }
    if (down && down_at && t - down_at > 600000000) { p.bLong = true; down_at = 0; }
    if ( ! down && s.changedSinceLastSync) { p.bUp = true; p.bShort = down_at != 0; down_at = 0; }
    return p;
  }

  bool locate(XrSpace space, XrTime t, ZTrans& pose)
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

//==============================================================================

PupilXr::PupilXr(Pupil* pupil) : m(new Impl)
{
  m->fPupil = pupil;
  for (auto &v : m->fViews) v = { XR_TYPE_VIEW };
  if (const char* s = getenv("GLED_XR_SCALE")) m->fRig = XrRig(atof(s));
  if (const char* s = getenv("GLED_XR_FLY"))   m->fRig.fFlyAccel = atof(s);
  m->bMirror = getenv("GLED_XR_DESKTOP") == 0;
}

PupilXr::~PupilXr()
{
  Fl::remove_idle(IdleCallback, this);
  m->fPupil->make_current();
  if (m->fDrawable) glXSwapIntervalEXT(fl_display, m->fDrawable, 1);
  if (ZRlHandleStyle_GL_Rnr *hs = handle_style()) hs->SetActive(false);
  m->fPanel.destroy();
  m->fMirror.destroy();
  if (m->fFont) GLTextNS::DeleteFont(m->fFont);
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
         M.fEyes[0].fW, M.fEyes[0].fH, (unsigned long long) fmt, M.fRig.Scale());
  fflush(stdout);
  return true;
}

bool PupilXr::RequestExit()
{
  if ( ! m->bRunning) return false;
  return XR_SUCCEEDED(xrRequestExitSession(m->fSession));
}

bool PupilXr::Mirroring() const
{
  return m->bMirror;
}

void PupilXr::DrawMirror(int w, int h)
{
  if (m->fMirror.fFBO == 0)
  {
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    return;
  }
  // Its middle at the window's aspect; all of it when it was made at the window's size.
  const Target &T = m->fMirror;
  Int_t sw = T.fW, sh = T.fH;
  if ((Double_t) w / h > (Double_t) sw / sh) sh = sw * h / w; else sw = sh * w / h;
  const Int_t sx = (T.fW - sw) / 2, sy = (T.fH - sh) / 2;
  glBindFramebuffer(GL_READ_FRAMEBUFFER, T.fFBO);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  glBlitFramebuffer(sx, sy, sx + sw, sy + sh, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

//==============================================================================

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

void PupilXr::read_input(Input& in, long long t)
{
  Impl &M = *m;
  M.pulse(t);

  XrActiveActionSet aas { M.fActionSet, XR_NULL_PATH };
  XrActionsSyncInfo si { XR_TYPE_ACTIONS_SYNC_INFO };
  si.countActiveActionSets = 1;
  si.activeActionSets      = &aas;
  if (xrSyncActions(M.fSession, &si) != XR_SUCCESS)
  {
    M.bGrabPrev[0] = M.bGrabPrev[1] = M.bTriggerPrev[0] = M.bTriggerPrev[1] = false;
    return;
  }
  in.bFocused = true;

  in.bExit        = M.pressed(M.fExitAct,  0);
  in.bPanelToggle = M.pressed(M.fPanelAct, 0);
  in.bBind[0]     = M.pressed(M.fBindStick, 0);
  in.bBind[1]     = M.pressed(M.fBindStick, 1);
  in.fB           = M.press(M.fShoot, 1, t, M.fBDown);
  in.fY           = M.press(M.fBindY, 0, t, M.fYDown);

  // A: a press shorter than 0.6 s on release, or a long one when it reaches 0.6 s.
  {
    XrActionStateGetInfo gi = M.get_info(M.fRecenter, 1);
    XrActionStateBoolean a { XR_TYPE_ACTION_STATE_BOOLEAN };
    xrGetActionStateBoolean(M.fSession, &gi, &a);
    const bool down = a.isActive && a.currentState;
    if (down && a.changedSinceLastSync) M.fADown = t;
    if (down && M.fADown && t - M.fADown > 600000000) { in.bHome = true; M.fADown = 0; }
    if ( ! down && a.changedSinceLastSync && M.fADown) { in.bRecenter = true; M.fADown = 0; }
  }

  for (int h = 0; h < 2; ++h)
  {
    in.bGripValid[h] = M.locate(M.fHandSpace[h], t, in.fGrip[h]);
    const bool grab = M.held(M.fGrab, h, M.bGrabPrev[h]);
    if (grab && ! M.bGrabPrev[h]) M.buzz(h);
    M.bGrabPrev[h] = grab;
    in.bGrab[h]    = grab && in.bGripValid[h];

    XrActionStateGetInfo gi = M.get_info(M.fStick, h);
    XrActionStateVector2f st { XR_TYPE_ACTION_STATE_VECTOR2F };
    xrGetActionStateVector2f(M.fSession, &gi, &st);
    if (st.isActive)
    {
      in.fStick[2*h]     = st.currentState.x;
      in.fStick[2*h + 1] = st.currentState.y;
    }

    in.bAimValid[h]       = M.locate(M.fAimSpace[h], t, in.fAim[h]);
    in.bTrigger[h]        = M.held(M.fTrigger, h, M.bTriggerPrev[h]);
    in.bTriggerChanged[h] = in.bTrigger[h] != M.bTriggerPrev[h];
    M.bTriggerPrev[h]     = in.bTrigger[h];
  }
}

void PupilXr::act(const Input& in, double dt)
{
  Impl  &M = *m;
  Pupil &P = *M.fPupil;

  if ( ! in.bFocused)
  {
    // Let go of everything.
    const ZTrans* none[2] = { 0, 0 };
    M.fRig.Grab(none);
    sticks_off();
    M.bAimValid[0] = M.bAimValid[1] = M.bPanelShown = false;
    for (auto &h : M.fHolds) h = Hold();
    M.bHandDown[0] = M.bHandDown[1] = false;
    M.fHover[0] = M.fHover[1] = 0;
    publish_holds();
    return;
  }

  if (in.bExit)        xrRequestExitSession(M.fSession);
  // A held recenters. A short press recenters when a spirit moves the camera,
  // and otherwise only realigns, keeping where flying and grabbing put the scene.
  const bool spirit = P.mEventHandlerImg && P.bUseEventHandler;
  const PupilInfo::XrPick_e pick = P.mInfo->GetXrPick();
  M.fRig.SetLevel(P.mInfo->GetXrTilt() == PupilInfo::XT_Level);
  if (in.bHome || (in.bRecenter && spirit)) M.fRig.Recenter();
  else if (in.bRecenter)                    M.fRig.Realign();
  if (in.bPanelToggle) M.bPanelOn = ! M.bPanelOn;
  for (int i = 0; i < 2; ++i)
    if (in.bBind[i]) press_binding(i + 1);

  // Y and B pressed while their hand holds: a short press toggles carrying, a
  // long one puts the node back as it was taken. Otherwise Y's binding, and
  // B shoots, below.
  if (in.fY.bDown) M.bYForHold = M.fHolds[0].fId != 0;
  if (in.fB.bDown) M.bBForHold = M.fHolds[1].fId != 0;
  if (in.fY.bDown && ! M.bYForHold) press_binding(0);
  if (M.bYForHold) hold_button(0, in.fY);
  if (M.bBForHold) hold_button(1, in.fB);

  for (int h = 0; h < 2; ++h)
  {
    M.bAimValid[h] = in.bAimValid[h];
    M.fAim[h]      = in.fAim[h];
    M.fLaserLen[h] = 30;
  }

  // Unless XrPick is off, a grip closing next to a node, without a spirit,
  // takes it, as does the left trigger with its laser on one; the right
  // trigger's press goes to the panel and the scene first, below. A hold's other button pressed too
  // adjusts it; it is let go when both are up.
  for (int h = 0; h < 2; ++h)
  {
    Hold &H = M.fHolds[h];
    const bool grip_down = in.bGrab[h] && ! M.bHandDown[h];
    const bool trig_down = in.bTrigger[h] && in.bTriggerChanged[h];
    M.bHandDown[h] = in.bGrab[h];
    if (H.fId)
    {
      if (grip_down) H.bGrip = true;
      if (trig_down) H.bTrig = true;
      if ( ! in.bGrab[h])    H.bGrip = false;
      if ( ! in.bTrigger[h]) H.bTrig = false;
      if ( ! H.bGrip && ! H.bTrig) { H.fId = 0; continue; }
      const bool adjust = H.bGrip && H.bTrig;
      if (adjust != H.bAdjust)
      {
        push_state(H);
        H.bAdjust = adjust;
        if (adjust) for (auto &d : H.fDials) d.Reset();
        else        H.bRetake = true;
        M.buzz(h, 0.25f);
      }
    }
    else if (grip_down && ! spirit && pick != PupilInfo::XP_Off)
    {
      ZNode *refused = 0;
      if (ZNode *node = pick_node(in.fGrip[h], true, &refused))
        start_hold(h, node, false, in.bTrigger[h]);
      else if (refused)
        refuse(h, false, refused, "the headset rides it or a node in it");
    }
    else if (trig_down && h == 0 && pick != PupilInfo::XP_Off)
    {
      grab_on_laser(0, in.bGrab[h]);
    }
  }

  // A grip that does not hold carries the scene.
  const ZTrans* hands[2] = { in.bGrab[0] && ! M.fHolds[0].bGrip ? &in.fGrip[0] : 0,
                             in.bGrab[1] && ! M.fHolds[1].bGrip ? &in.fGrip[1] : 0 };
  const bool holding = M.fRig.Grab(hands);

  if (spirit)
  {
    // The pupil's spirit reads the sticks and moves the camera, which the headset rides.
    PupilInfo &PI = *P.mInfo;
    for (int i = 0; i < 4; ++i) PI.fXrSticks[i] = in.fStick[i];
    PI.fXrSticksOn = true;
  }
  else if ( ! holding)
  {
    M.fRig.Fly(M.fHead, in.fStick, dt);
  }

  if ( ! M.bViewsOk) return;
  M.fRig.Follow(M.fLook, M.fHead);

  // The overlay panel, its lower edge 8 cm above the left hand, facing the
  // head, at 0.5 mm per window pixel and at most 40 cm wide.
  M.bPanelShown = M.bPanelOn && P.mOverlayImg && P.bShowOverlay && in.bGripValid[0];
  if (M.bPanelShown)
  {
    const Int_t bw = M.fBox[2] - M.fBox[0], bh = M.fBox[3] - M.fBox[1];
    const Double_t mpp = TMath::Min(0.0005, 0.4 / TMath::Max(bw, 1));
    M.fPanelHW = 0.5 * mpp * bw;
    M.fPanelHH = 0.5 * mpp * bh;
    ZPoint c = pos_of(in.fGrip[0]);
    c.y += 0.08 + M.fPanelHH;
    ZPoint z = pos_of(M.fHead);
    z -= c;
    if (z.Mag2() < 1e-6) z.Set(0, 0, 1);
    z.Normalize();
    ZPoint x = ZPoint(0, 1, 0).Cross(z);
    if (x.Mag2() < 1e-6) x.Set(1, 0, 0);
    x.Normalize();
    ZPoint y = z.Cross(x);
    M.fPanelFrame.SetBaseVec(1, x);
    M.fPanelFrame.SetBaseVec(2, y);
    M.fPanelFrame.SetBaseVec(3, z);
    M.fPanelFrame.SetBaseVec(4, c);
  }

  // The right laser: on the panel it works the overlay; elsewhere it picks
  // and shoots, and a press that no handler takes grabs. While the right
  // hand holds, its trigger belongs to the hold.
  const int R = 1;
  bool  hit = false;
  Int_t px = 0, py = 0;
  if (M.bPanelShown && M.fPanelHW > 0 && M.bAimValid[R])
  {
    const ZPoint o = pos_of(M.fAim[R]), d = axis_of(M.fAim[R], 2) * -1.0;
    const ZPoint n = axis_of(M.fPanelFrame, 2), c = pos_of(M.fPanelFrame);
    const Double_t dn = d.Dot(n);
    if (dn < -1e-6)
    {
      ZPoint oc(c);
      oc -= o;
      const Double_t t = oc.Dot(n) / dn;
      ZPoint q = d * t;
      q += o;
      q -= c;
      const Double_t lx = q.Dot(axis_of(M.fPanelFrame, 0)), ly = q.Dot(axis_of(M.fPanelFrame, 1));
      if (t > 0 && std::abs(lx) <= M.fPanelHW && std::abs(ly) <= M.fPanelHH)
      {
        hit            = true;
        M.fLaserLen[R] = t;
        px = M.fBox[0] + (Int_t) ((lx + M.fPanelHW) / (2 * M.fPanelHW) * (M.fBox[2] - M.fBox[0]));
        py = P.h() - (M.fBox[1] + (Int_t) ((ly + M.fPanelHH) / (2 * M.fPanelHH) * (M.fBox[3] - M.fBox[1])));
      }
    }
  }

  const bool moved = hit && (! M.bPanelHit || px != M.fPanelX || py != M.fPanelY);
  if (M.bPanelPress)
  {
    if (moved) overlay_event(FL_DRAG, px, py);
  }
  else if (moved)
  {
    overlay_event(FL_MOVE, px, py);
  }
  else if ( ! hit && M.bPanelHit)
  {
    overlay_event(FL_LEAVE, M.fPanelX, M.fPanelY);
  }
  if (hit) { M.fPanelX = px; M.fPanelY = py; }
  M.bPanelHit = hit;

  if (in.bTriggerChanged[R] && ! in.bTrigger[R])
  {
    if (M.bPanelPress) overlay_event(FL_RELEASE, M.fPanelX, M.fPanelY);
    if (M.bScenePress) laser_event(FL_RELEASE, 1);
    M.bPanelPress = M.bScenePress = false;
  }
  else if (in.bTriggerChanged[R] && hit && ! M.fHolds[R].fId)
  {
    overlay_event(FL_PUSH, px, py);
    M.bPanelPress = true;
  }
  else if (in.bTriggerChanged[R] && ! M.fHolds[R].fId)
  {
    // The scene's handlers first; when none takes the press, the laser grabs.
    M.bScenePress = laser_event(FL_PUSH, 1) || pick == PupilInfo::XP_Off || ! grab_on_laser(R, in.bGrab[R]);
  }
  if ( ! M.bBForHold && (in.fB.bDown || in.fB.bUp) && ! hit)
    laser_event(in.fB.bDown ? FL_PUSH : FL_RELEASE, 3);

  // With XrPick at hover, what each free laser points at, picked as for
  // grabbing, one laser every other frame; again only when the laser moved
  // in gled's world, by 3 mm or 0.3 degrees, or 30 frames passed.
  if (pick != PupilInfo::XP_Hover)
  {
    M.fHover[0] = M.fHover[1] = 0;
  }
  else if (M.fFrames % 2 == 0)
  {
    const int h = M.fFrames % 4 == 0 ? 0 : 1;
    if (M.fHolds[h].fId || ! M.bAimValid[h] || (h == R && hit))
    {
      M.fHover[h] = 0;
      M.fHoverFrame[h] = -1000;
    }
    else
    {
      const ZTrans rfw = M.fRig.RefFromWorld();
      ZTrans last(rfw);
      last *= M.fHoverAim[h];
      ZPoint a = axis_of(last, 2), b = axis_of(M.fAim[h], 2);
      a.Normalize(); b.Normalize();
      if (M.fFrames - M.fHoverFrame[h] >= 30 || pos_of(last).Distance(pos_of(M.fAim[h])) > 0.003 ||
          a.Dot(b) < std::cos(0.3 * TMath::DegToRad()))
      {
        const GTime t0 = GTime::Now();
        ZNode *node = pick_node(M.fAim[h], false);
        M.fHoverSum += (GTime::Now() - t0).ToDouble();
        M.fHover[h] = node ? node->GetSaturnID() : 0;
        ZTrans inv(rfw);
        inv.Invert();
        M.fHoverAim[h]   = inv * M.fAim[h];
        M.fHoverFrame[h] = M.fFrames;
      }
    }
  }

  // The held nodes follow their hands, or are adjusted.
  for (int h = 0; h < 2; ++h)
  {
    Hold &H = M.fHolds[h];
    if ( ! H.fId) continue;
    const ZTrans &pose  = H.bLaser ? in.fAim[h]      : in.fGrip[h];
    const bool    valid = H.bLaser ? in.bAimValid[h] : in.bGripValid[h];
    if ( ! valid) continue;
    if (H.bTake && ! take(H, pose)) { H.fId = 0; continue; }
    if (H.bAdjust) adjust_held(H, in.fAim[h], in.bAimValid[h], dt);
    else           move_held(H, pose);
    H.fT += dt;
    H.fHistory.push_back({ H.fT, { H.fLocal.CM(0, 3), H.fLocal.CM(1, 3), H.fLocal.CM(2, 3),
                                   H.fKnobs[0].fValue, H.fKnobs[1].fValue, H.fKnobs[2].fValue } });
    while (H.fHistory.front().fT < H.fT - 6) H.fHistory.pop_front();
  }
  for (int h = 0; h < 2; ++h)
  {
    M.fGrip[h]      = in.fGrip[h];
    M.bGripValid[h] = in.bGripValid[h];
  }
  publish_holds();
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
    const Hold &H = M.fHolds[h];
    hs->SetHand(h, H.fId ? P.fImg->fEye->DemangleID2Lens(H.fId) : 0, H.HandleState(),
                M.fHover[h] && ! H.fId ? P.fImg->fEye->DemangleID2Lens(M.fHover[h]) : 0);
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

bool PupilXr::grab_on_laser(int h, bool other_down)
{
  Impl &M = *m;
  if ( ! M.bAimValid[h]) return false;
  ZNode *refused = 0;
  ZNode *node = pick_node(M.fAim[h], false, &refused);
  if ( ! node && refused) refuse(h, true, refused, "the headset rides it or a node in it");
  return node && start_hold(h, node, true, other_down);
}

bool PupilXr::start_hold(int h, ZNode* node, bool laser, bool other_down)
{
  // The hold is taken at its first move, when the frame's placement is known.
  // With the hand's other button already down it starts adjusting.
  Impl &M = *m;
  const ID_t id = node->GetSaturnID();
  if (M.fHolds[1 - h].fId == id) { refuse(h, laser, node, "the other hand holds it"); return false; }
  Hold &H = M.fHolds[h];
  H = Hold();
  H.fId    = id;
  H.bLaser = laser;
  H.bGrip  = ! laser || other_down;
  H.bTrig  = laser || other_down;
  H.bAdjust = other_down;
  H.bTake  = true;
  M.buzz(h);
  printf("PupilXr: %s %s took %s.\n", h ? "right" : "left", laser ? "laser" : "grip", node->Identify().Data());
  fflush(stdout);
  return true;
}

void PupilXr::refuse(int h, bool laser, ZNode* node, const char* why)
{
  // Three short pulses in the hand, and why in the log.
  Impl &M = *m;
  M.fPulses[h]    = 3;
  M.fPulseNext[h] = 0;
  printf("PupilXr: %s %s did not take %s: %s.\n", h ? "right" : "left", laser ? "laser" : "grip",
         node->Identify().Data(), why);
  fflush(stdout);
}

ZNode* PupilXr::pick_node(const ZTrans& pose, bool box, ZNode** refused)
{
  // Picks along the laser from pose, in a frustum 1 degree across, or in a
  // 10 cm box about a hand, and returns a node that has a parent: of the
  // hits within 5 cm of the nearest, the one deepest in the hierarchy, so a
  // WSPoint's collar wins over its seed's tube. Without one, refused gets the
  // first node it skipped as ridden.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;

  const Double_t n = 0.05, f = 100, a = n * std::tan(0.5 * TMath::DegToRad());
  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  if (box) glOrtho(-n, n, -n, n, -n, n);
  else     glFrustum(-a, a, -a, a, n, f);
  ZTrans mv = pose;
  mv.Invert();
  mv *= M.fRig.RefFromWorld();
  glMatrixMode(GL_MODELVIEW);
  glLoadMatrixd(mv.Array());

  std::list<Pupil::pick_lens_data> picks;
  try { P.PickLensesInView(picks, true, true, true, false); }
  catch (Exc_t& exc) { printf("PupilXr: pick failed: %s.\n", exc.Data()); return 0; }

  // Not the camera base or its parents: the headset rides them, so moving
  // them would move the hand's place and them again.
  std::vector<ZGlass*> ridden;
  {
    ZNode *b;
    { GLensReadHolder _lck(P.mInfo); b = P.mInfo->GetCameraBase(); }
    for ( ; b; b = b->GetParent()) ridden.push_back(b);
  }
  auto is_ridden = [&](ZGlass* g) { return std::find(ridden.begin(), ridden.end(), g) != ridden.end(); };

  // Selection depths are in [0, 2]; to metres from the pose.
  auto dist = [&](float z) { return box ? (0.5 * z - 0.5) * 2 * n : n * f / (f - 0.5 * z * (f - n)); };
  ZNode   *best = 0, *skipped = 0;
  size_t   best_depth = 0;
  Double_t near = 0;
  bool     first = true;
  for (auto &pld : picks)
  {
    if (first) { near = dist(pld.z); first = false; }
    if (dist(pld.z) > near + 0.05) break;
    // The name stack runs from the hit renderer up to the scene.
    size_t depth = pld.name_stack.size();
    for (auto &nse : pld.name_stack)
    {
      ZNode *node = dynamic_cast<ZNode*>(nse.fRnr->fImg->fLens);
      if (node && node->GetParent())
      {
        if ( ! is_ridden(node))
        {
          if ( ! best || depth > best_depth) { best = node; best_depth = depth; }
          break;
        }
        if ( ! skipped) skipped = node;
      }
      --depth;
    }
  }
  if (refused) *refused = best ? 0 : skipped;
  return best;
}

bool PupilXr::take(Hold& H, const ZTrans& pose)
{
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  ZNode *node = dynamic_cast<ZNode*>(P.fImg->fEye->DemangleID2Lens(H.fId));
  if ( ! node || ! node->GetParent()) return false;

  std::unique_ptr<ZTrans> pw(P.mInfo->ToPupilFrame(node->GetParent()));
  if ( ! pw) return false;

  // Slowly, 20 cm, 60 and 90 degrees double a value; dead zones of 8 mm and
  // 2 degrees; PupilInfo scales both.
  Float_t zone, rate;
  {
    GLensReadHolder _lck(P.mInfo);
    zone = P.mInfo->GetXrDialZone();
    rate = TMath::Max(P.mInfo->GetXrDialRate(), 1e-3f);
  }
  const Double_t deg = TMath::DegToRad();
  H.fDials[0] = XrDial(0.008 * zone,   0.20 / M_LN2 / rate,      0.25, 1, 5);
  H.fDials[1] = XrDial(2 * deg * zone, 60 * deg / M_LN2 / rate, 1.5,  1, 0.5);
  H.fDials[2] = XrDial(2 * deg * zone, 90 * deg / M_LN2 / rate, 2,    1, 0.5, true);

  GLensReadHolder _lck(node);
  H.fLocal = node->RefTrans();
  H.fGrab.Take(pose, M.fRig.RefFromWorld(), *pw, H.fLocal);
  find_knobs(H, node);
  H.fUndo.clear();
  push_state(H);
  H.bTake = H.bRetake = false;
  return true;
}

void PupilXr::move_held(Hold& H, const ZTrans& pose)
{
  // The held node follows the hand or the laser, rigidly. Unless carried, it
  // is taken again at every frame, so a change of the placement leaves it.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  ZNode *node = dynamic_cast<ZNode*>(P.fImg->fEye->DemangleID2Lens(H.fId));
  if ( ! node || ! node->GetParent()) { H.fId = 0; return; }

  std::unique_ptr<ZTrans> pw(P.mInfo->ToPupilFrame(node->GetParent()));
  if ( ! pw) return;
  const ZTrans rfw = M.fRig.RefFromWorld();
  if (H.bRetake)       { H.fGrab.Take(pose, rfw, *pw, H.fLocal); H.bRetake = false; }
  else if ( ! H.bCarry) H.fGrab.Stay(rfw, *pw, H.fLocal);
  H.fLocal = H.fGrab.Local(pose, rfw, *pw, &H.fLen);
  std::unique_ptr<ZMIR> mir(node->S_SetTrans(H.fLocal));
  P.fImg->fEye->Send(*mir);
}

void PupilXr::adjust_held(Hold& H, const ZTrans& aim, bool aim_valid, double dt)
{
  // The node stays put; the aim's height, pitch and roll, clockwise as the
  // hand sees it, work the knobs.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  if ( ! aim_valid) return;
  ZGlass *lens = P.fImg->fEye->DemangleID2Lens(H.fId);
  if ( ! lens) { H.fId = 0; return; }

  const ZPoint f = axis_of(aim, 2) * -1.0, x = axis_of(aim, 0), y = axis_of(aim, 1);
  const Double_t q[3] = { aim.CM(1, 3), std::asin(TMath::Range(-1.0, 1.0, f.y)), -std::atan2(x.y, y.y) };
  for (int i = 0; i < 3; ++i)
  {
    Knob &k = H.fKnobs[i];
    const Double_t v = H.fDials[i].Step(q[i], dt, k.fValue);
    if ( ! k.fInfo || v == k.fValue) continue;
    k.fValue = v;
    send_knob(lens, k);
  }
}

void PupilXr::hold_button(int h, const Press& p)
{
  Impl &M = *m;
  Hold &H = M.fHolds[h];
  if ( ! H.fId) return;
  if (p.bShort)
  {
    H.bCarry = ! H.bCarry;
    M.buzz(h, 0.25f);
  }
  if (p.bLong && ! H.fUndo.empty())
  {
    // Back to the last state, or to the one before when nothing changed
    // since; the transform and the knobs, then held from there.
    Pupil &P = *M.fPupil;
    ZNode *node = dynamic_cast<ZNode*>(P.fImg->fEye->DemangleID2Lens(H.fId));
    if ( ! node) return;
    if (H.fUndo.size() > 1 && H.Same(H.fUndo.back())) H.fUndo.pop_back();
    const Hold::State &s = H.fUndo.back();
    std::unique_ptr<ZMIR> mir(node->S_SetTrans(s.fLocal));
    P.fImg->fEye->Send(*mir);
    H.fLocal  = s.fLocal;
    H.bRetake = true;
    for (int i = 0; i < 3; ++i)
    {
      Knob &k = H.fKnobs[i];
      if ( ! k.fInfo || k.fValue == s.fValue[i]) continue;
      k.fValue = s.fValue[i];
      send_knob(node, k);
    }
    for (auto &d : H.fDials) d.Reset();
    M.buzz(h, 0.8f, 60000000);
  }
}

void PupilXr::push_state(Hold& H)
{
  Hold::State s { H.fLocal, { H.fKnobs[0].fValue, H.fKnobs[1].fValue, H.fKnobs[2].fValue } };
  if ( ! H.fUndo.empty() && H.Same(H.fUndo.back())) return;
  if (H.fUndo.size() >= 64) H.fUndo.erase(H.fUndo.begin() + 1);
  H.fUndo.push_back(s);
}


void PupilXr::send_knob(ZGlass* lens, const Knob& k)
{
  ZMIR mir(lens);
  k.fInfo->fSetMethod->ImprintMir(mir);
  GledNS::stream_value(mir, k.fType, k.fValue);
  m->fPupil->fImg->fEye->Send(mir);
}

void PupilXr::find_knobs(Hold& H, ZGlass* lens)
{
  // The members named in PupilInfo::XrKnobs that the lens has and can set,
  // and their values; called with the lens read-locked.
  Impl &M = *m;
  TString names;
  {
    GLensReadHolder _lck(M.fPupil->mInfo);
    names = M.fPupil->mInfo->GetXrKnobs();
  }
  TPMERegexp re("[\\s,]+");
  const Int_t n = names.IsWhitespace() ? 0 : re.Split(names.Strip(TString::kBoth));
  for (int i = 0; i < 3; ++i)
  {
    Knob &k = H.fKnobs[i];
    k = Knob();
    if (i >= n || re[i] == "-") continue;
    // DeduceDataMemberInfo throws for a member the lens does not have.
    GledNS::DataMemberInfo *dmi = 0;
    try { dmi = GledNS::DeduceDataMemberInfo(lens, re[i]); } catch (Exc_t&) {}
    TDataMember            *dm  = dmi ? dmi->GetTDataMember() : 0;
    if ( ! dm || ! dmi->fSetMethod || ! dm->GetDataType() || (dm->Property() & kIsReference)) continue;
    k.fInfo  = dmi;
    k.fType  = dm->GetDataType()->GetType();
    k.fValue = GledNS::peek_value((char*) lens + dm->GetOffset(), k.fType);
  }
}

void PupilXr::press_binding(int i)
{
  // Sends the callback of the button bound to Y or a stick click.
  Impl      &M = *m;
  Pupil     &P = *M.fPupil;
  PupilInfo &PI = *P.mInfo;
  WGlButton *b;
  {
    GLensReadHolder _lck(&PI);
    b = i == 0 ? PI.GetXrBindY() : i == 1 ? PI.GetXrBindLStick() : PI.GetXrBindRStick();
  }
  if ( ! b) return;
  std::unique_ptr<ZMIR> mir;
  {
    GLensReadHolder _lck(b);
    mir.reset(b->MakeCbackMir());
  }
  if ( ! mir) return;
  P.fImg->fEye->Send(*mir);
  M.buzz(i == 2 ? 1 : 0);
}

void PupilXr::Recenter()
{
  m->fRig.Recenter();
}

void PupilXr::sticks_off()
{
  PupilInfo &PI = *m->fPupil->mInfo;
  PI.fXrSticksOn = false;
  for (auto &s : PI.fXrSticks) s = 0;
}

int PupilXr::laser_event(int ev, int button)
{
  // A mouse event along the laser, with the ray in the camera-base frame,
  // through the pupil's normal event delivery.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  if ( ! M.bAimValid[1]) return 0;

  ZTrans inv = M.fRig.RefFromWorld() * M.fBase;
  inv.Invert();
  ZPoint pos = pos_of(M.fAim[1]), dir = axis_of(M.fAim[1], 2) * -1.0;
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

//==============================================================================

void PupilXr::render_panel()
{
  // The overlay alone, as the pupil's window draws it, on a clear background.
  Impl  &M = *m;
  Pupil &P = *M.fPupil;
  if ( ! M.bPanelShown) return;

  M.fPanel.ensure(P.w(), P.h(), true);
  glBindFramebuffer(GL_FRAMEBUFFER, M.fPanel.fFBO);
  glViewport(0, 0, P.w(), P.h());
  // The overlay's projection starts from the pupil's base projection, which an
  // overlay pick leaves as its pick matrix; SetProjection resets it.
  glMatrixMode(GL_PROJECTION); glLoadIdentity();
  P.SetProjection();
  glMatrixMode(GL_MODELVIEW);  glLoadIdentity();
  P.rnr_default_init();
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  P.Render(false, true);

  // The box of drawn pixels, with a margin; re-found every 15 frames.
  if (M.fFrames - M.fBoxFrame >= 15)
  {
    const Int_t w = P.w(), h = P.h();
    std::vector<unsigned char> a(w * h);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_ALPHA, GL_UNSIGNED_BYTE, a.data());
    Int_t x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (Int_t y = 0; y < h; ++y)
      for (Int_t x = 0; x < w; ++x)
        if (a[y * w + x])
        {
          if (x < x0) x0 = x;
          if (x > x1) x1 = x;
          if (y < y0) y0 = y;
          if (y > y1) y1 = y;
        }
    const Int_t mg = 8;
    if (x1 < 0)
    {
      M.fBox[0] = M.fBox[1] = M.fBox[2] = M.fBox[3] = 0;
    }
    else
    {
      M.fBox[0] = TMath::Max(x0 - mg, 0); M.fBox[1] = TMath::Max(y0 - mg, 0);
      M.fBox[2] = TMath::Min(x1 + 1 + mg, w); M.fBox[3] = TMath::Min(y1 + 1 + mg, h);
    }
    M.fBoxFrame = M.fFrames;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void PupilXr::render_readout(int h)
{
  // Above a hand that holds a node, facing the head: its x, y and z in its
  // parent and its knobs, each with its value, its last 6 s, and a line at
  // the value a long B or Y goes back to, with that value on the right. In
  // the reference space, lighting off.
  Impl       &M = *m;
  const Hold &H = M.fHolds[h];
  if ( ! H.fId || ! M.bGripValid[h] || H.fHistory.empty()) return;
  int n = 3;
  for (auto &k : H.fKnobs) if (k.fInfo) ++n;

  if ( ! M.fFont)
  {
    M.fFont = GLTextNS::LoadTextureFont(GForm("%s/fonts/arial.ttf", gSystem->Getenv("ROOTSYS")), 48);
    if ( ! M.fFont) return;
  }

  const Double_t row = 0.026, w = 0.22, hh = 0.5 * row * n + 0.006;
  ZPoint c = pos_of(M.fGrip[h]);
  c.y += 0.08 + hh;
  if (h == 0 && M.bPanelShown) c.y = pos_of(M.fPanelFrame).y + M.fPanelHH + 0.02 + hh;
  ZPoint z = pos_of(M.fHead);
  z -= c;
  if (z.Mag2() < 1e-6) z.Set(0, 0, 1);
  z.Normalize();
  ZPoint x = ZPoint(0, 1, 0).Cross(z);
  if (x.Mag2() < 1e-6) x.Set(1, 0, 0);
  x.Normalize();
  ZPoint y = z.Cross(x);
  ZTrans fr;
  fr.SetBaseVec(1, x); fr.SetBaseVec(2, y); fr.SetBaseVec(3, z); fr.SetBaseVec(4, c);

  glPushMatrix();
  glMultMatrixd(fr.Array());
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glColor4f(0.05f, 0.05f, 0.08f, 0.6f);
  glBegin(GL_QUADS);
  glVertex3d(-0.5 * w, -hh, 0); glVertex3d(0.5 * w, -hh, 0); glVertex3d(0.5 * w, hh, 0); glVertex3d(-0.5 * w, hh, 0);
  glEnd();

  const ZColor col = hold_color(H.HandleState());
  const Double_t gx0 = -0.5 * w + 0.075, gx1 = 0.5 * w - 0.052;
  const Hold::State *back = H.fUndo.empty() ? 0 : &H.fUndo.back();
  auto text = [&](Double_t x, Double_t y, const char* s)
  {
    // FTGL's units are pixels of the face size.
    glPushMatrix();
    glTranslated(x, y, 0.002);
    const Double_t sc = 0.011 / 48;
    glScaled(sc, sc, sc);
    glEnable(GL_TEXTURE_2D);
    GLTextNS::Render(M.fFont, s);
    glDisable(GL_TEXTURE_2D);
    glPopMatrix();
  };
  Double_t top = hh - 0.006;
  static const char* const xyz[3] = { "x", "y", "z" };
  for (int i = 0; i < 6; ++i)
  {
    const Knob *k = i < 3 ? 0 : &H.fKnobs[i - 3];
    if (k && ! k->fInfo) continue;
    const char    *name = k ? k->fInfo->fName.Data() : xyz[i];
    const Double_t v    = k ? k->fValue : H.fLocal.CM(i, 3);
    const Double_t vb   = ! back ? 0 : k ? back->fValue[i - 3] : back->fLocal.CM(i, 3);
    const Double_t y0 = top - row, y1 = top - 0.004;
    top -= row;

    // The graph, scaled to its range, at least 5% of the value about it.
    Double_t lo = v, hi = v;
    for (auto &s : H.fHistory) { lo = TMath::Min(lo, s.fValue[i]); hi = TMath::Max(hi, s.fValue[i]); }
    if (back) { lo = TMath::Min(lo, vb); hi = TMath::Max(hi, vb); }
    const Double_t span = TMath::Max(hi - lo, 0.05 * (std::abs(v) + 0.1)), mid = 0.5 * (lo + hi);
    lo = mid - 0.5 * span;
    glColor4f(1, 1, 1, 0.15f);
    glBegin(GL_LINE_LOOP);
    glVertex3d(gx0, y0, 0.001); glVertex3d(gx1, y0, 0.001); glVertex3d(gx1, y1, 0.001); glVertex3d(gx0, y1, 0.001);
    glEnd();
    if (back)
    {
      const Double_t yb = y0 + (vb - lo) / span * (y1 - y0);
      glLineWidth(1);
      glColor4f(1, 1, 1, 0.5f);
      glBegin(GL_LINES);
      glVertex3d(gx0, yb, 0.0015); glVertex3d(gx1, yb, 0.0015);
      glEnd();
    }
    glLineWidth(2);
    glColor3f(col.r(), col.g(), col.b());
    glBegin(GL_LINE_STRIP);
    for (auto &s : H.fHistory)
      glVertex3d(gx1 - (H.fT - s.fT) / 6 * (gx1 - gx0), y0 + (s.fValue[i] - lo) / span * (y1 - y0), 0.002);
    glEnd();

    glColor3f(1, 1, 1);
    text(-0.5 * w + 0.006, y0 + 0.006, GForm("%s %.3g", name, v));
    if (back)
    {
      glColor4f(1, 1, 1, 0.6f);
      text(gx1 + 0.005, y0 + 0.006, GForm("%.3g", vb));
    }
  }
  glPopMatrix();
}

void PupilXr::render_eye(int e)
{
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
    if (e != 0 || ! M.bMirror)
    {
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
      xrReleaseSwapchainImage(E.fSwapchain, &ri);
      return;
    }
    M.fMirror.ensure(E.fW, E.fH, true);
    glBindFramebuffer(GL_FRAMEBUFFER, M.fMirror.fFBO);
  }
  glViewport(0, 0, E.fW, E.fH);

  // Near and far in metres, as the scene can be scaled by hand.
  const XrFovf  &fov = M.fViews[e].fov;
  const Double_t n = 0.05, f = 1000;
  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glFrustum(n*std::tan(fov.angleLeft), n*std::tan(fov.angleRight),
            n*std::tan(fov.angleDown), n*std::tan(fov.angleUp), n, f);

  // OpenXR's view space has GL's eye axes: the inverse eye pose, then the
  // scene's placement and the ridden frame's view.
  ZTrans view = pose_to_trans(M.fViews[e].pose);
  view.Invert();
  ZTrans mv = view * M.fRig.RefFromWorld();
  glMatrixMode(GL_MODELVIEW);
  glLoadMatrixd(mv.Array());

  P.rnr_default_init();
  // The placement scales, so normals need renormalising for lighting.
  glEnable(GL_NORMALIZE);
  P.Render(true, false);
  glDisable(GL_NORMALIZE);

  glLoadMatrixd(view.Array());
  glPushAttrib(GL_ENABLE_BIT | GL_LINE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_TEXTURE_BIT);
  glDisable(GL_LIGHTING);
  if (M.bPanelShown && M.fPanelHW > 0)
  {
    // The panel: a dim backing, then the overlay's box over it.
    glPushMatrix();
    glMultMatrixd(M.fPanelFrame.Array());
    const Double_t hw = M.fPanelHW, hh = M.fPanelHH;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.1f, 0.1f, 0.15f, 0.35f);
    glBegin(GL_QUADS);
    glVertex3d(-hw, -hh, 0); glVertex3d(hw, -hh, 0); glVertex3d(hw, hh, 0); glVertex3d(-hw, hh, 0);
    glEnd();
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, M.fPanel.fTex);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1, 1, 1, 1);
    const Float_t u0 = (Float_t) M.fBox[0] / P.w(), u1 = (Float_t) M.fBox[2] / P.w();
    const Float_t v0 = (Float_t) M.fBox[1] / P.h(), v1 = (Float_t) M.fBox[3] / P.h();
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex3d(-hw, -hh, 0.001);
    glTexCoord2f(u1, v0); glVertex3d( hw, -hh, 0.001);
    glTexCoord2f(u1, v1); glVertex3d( hw,  hh, 0.001);
    glTexCoord2f(u0, v1); glVertex3d(-hw,  hh, 0.001);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glPopMatrix();
  }
  glLineWidth(3);
  for (int h = 0; h < 2; ++h)
  {
    if ( ! M.bAimValid[h]) continue;
    // The lasers, to the panel when on it or to the node held on them; a
    // stub for a node held at the hand. In the handle style's colour of the
    // hold, of hover on a node it would take, or of free with the trigger
    // down; else grey.
    const Hold &H = M.fHolds[h];
    const Double_t len = H.fId ? (H.bLaser ? H.fLen : 0.1) : M.fLaserLen[h];
    const ZPoint a = pos_of(M.fAim[h]), d = axis_of(M.fAim[h], 2) * -len;
    ZColor c(0.7f, 0.7f, 0.7f);
    if      (H.fId)             c = hold_color(H.HandleState());
    else if (M.fHover[h])       c = hold_color(ZRlHandleStyle::S_Hover);
    else if (M.bTriggerPrev[h]) c = hold_color(ZRlHandleStyle::S_Free);
    glColor3f(c.r(), c.g(), c.b());
    glBegin(GL_LINES);
    glVertex3d(a.x, a.y, a.z);
    glVertex3d(a.x + d.x, a.y + d.y, a.z + d.z);
    glEnd();
  }
  for (int h = 0; h < 2; ++h) render_readout(h);
  glPopAttrib();

  if (e == 0 && M.bMirror && ! direct)
  {
    // The middle of the left eye, at the window's aspect, for the desktop.
    const Int_t w = P.w(), h = P.h();
    M.fMirror.ensure(w, h, false);
    Int_t sw = E.fW, sh = E.fH;
    if ((Double_t) w / h > (Double_t) sw / sh) sh = sw * h / w; else sw = sh * w / h;
    const Int_t sx = (E.fW - sw) / 2, sy = (E.fH - sh) / 2;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, E.fFBO);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, M.fMirror.fFBO);
    glBlitFramebuffer(sx, sy, sx + sw, sy + sh, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
  xrReleaseSwapchainImage(E.fSwapchain, &ri);
}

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

  P.make_current();

  XrFrameWaitInfo wi { XR_TYPE_FRAME_WAIT_INFO };
  XrFrameState    fs { XR_TYPE_FRAME_STATE };
  if ( ! M.ok(xrWaitFrame(M.fSession, &wi, &fs), "xrWaitFrame")) return;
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
  std::unique_ptr<BaseChainLock> chain_lock;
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
        chain_lock.reset(new BaseChainLock(P.mInfo));
        ZTrans ride = P.RideFrame();
        ride.Invert();
        // Gled's frame (x forward, y left, z up) to GL's eye axes (x right, y up, -z forward).
        ZTrans axes;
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

  Input in;
  read_input(in, t);
  act(in, dt);

  XrCompositionLayerProjectionView pv[2];
  XrCompositionLayerProjection     layer { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
  const XrCompositionLayerBaseHeader *layers[1];
  uint32_t n_layers = 0;
  if (M.bViewsOk)
  {
    // Every xrBeginFrame needs its xrEndFrame.
    try { render_panel(); }
    catch (Exc_t& exc) { printf("PupilXr: panel render failed: %s.\n", exc.Data()); }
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
    chain_lock.reset();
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
  if (M.bMirror) P.redraw();

  M.fFrameEnd = GTime::Now();
  M.fWorkSum += (M.fFrameEnd - t1).ToDouble();
  if (M.fFrames++ % 600 == 0)
  {
    if (M.fFrames > 1)
      printf("PupilXr: %.1f frames per second, display period %.2f ms; per frame: "
             "wait %.2f ms, render %.2f ms (of it hover %.2f ms), between frames %.2f ms.\n",
             600 / (M.fFrameEnd - M.fRateStart).ToDouble(), 1e-6 * M.fPeriod,
             1e3 * M.fWaitSum / 600, 1e3 * M.fWorkSum / 600, 1e3 * M.fHoverSum / 600,
             1e3 * M.fGapSum / 600);
    fflush(stdout);
    M.fRateStart = M.fFrameEnd;
    M.fWaitSum   = M.fWorkSum = M.fGapSum = M.fHoverSum = 0;
  }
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
bool PupilXr::Mirroring() const      { return false; }
void PupilXr::DrawMirror(int, int)   {}
void PupilXr::IdleCallback(void*)    {}

#endif
