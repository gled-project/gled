// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Pupil.h"
#include "PupilXr.h"
#include "RnrRecordWriter.h"
#include <RnrBase/RnrProfile.h>
#include <Eye/Eye.h>
#include <GledView/MTW_ClassView.h>
#include <GledView/FTW_Shell.h>
#include <GledView/FTW_Window.h>

#include <Glasses/Camera.h>
#include <Glasses/PupilInfo.h>
#include <Gled/GledNS.h>
#include <Rnr/GL/GLTextNS.h>
#include <Ephra/Saturn.h>

#include <Rnr/GL/GLFrameTarget.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/GLQueuePick.h>
#include <Rnr/GL/PupilInfo_GL_Rnr.h>
#include <Rnr/GL/RnrRecordScribe.h>
#include <Rnr/GL/FTGL.h>

#include <Gled/GThread.h>

#include <TVirtualX.h>
#include <TSystem.h>
#include <TMath.h>

#include <FL/Fl.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/x.H>
#if !defined(__APPLE__) and !defined(WIN32)
#include <X11/XKBlib.h>
#endif

#include <GL/glew.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

using namespace gled;


#ifdef __APPLE__
extern "C" GLenum glewContextInit();
#endif

namespace OS = OptoStructs;

/**************************************************************************/
// Creation, and all pupils of the process
/**************************************************************************/
// FTW_Shell finds SubShellCreator_GledCore_Pupil by name, and GledGUI finds RecordCloser_GledCore_Pupil. The set of
// all pupils serves CloseRecords and the redraw after the producer of distance fields made glyphs.

Fl_Gl_Window* Pupil::gl_ctx_holder = 0;
bool          Pupil::glew_init_needed = true;

namespace {
  class pupils_gl_ctx_holder : public Fl_Gl_Window
  {
  public:
    pupils_gl_ctx_holder() : Fl_Gl_Window(1, 1, "GL context holder")
    {
      clear_border();
    }

    virtual void draw()
    {}
  };

  // The pupils, all redrawn when the producer of distance fields made glyphs that a text may wait for.
  std::mutex&       pupils_mutex() { static std::mutex *m = new std::mutex; return *m; }
  std::set<Pupil*>& pupils()       { static std::set<Pupil*> *s = new std::set<Pupil*>; return *s; }

  void redraw_pupils(void*)
  {
    std::lock_guard<std::mutex> lock(pupils_mutex());
    for (Pupil *p : pupils()) p->redraw();
  }

  // The producer calls this on its thread; Fl::awake has FLTK's main thread call redraw_pupils.
  void fields_made() { Fl::awake(redraw_pupils, 0); }
}

FTW_SubShell* Pupil::Create_Pupil(FTW_Shell* sh, OS::ZGlassImg* img)
{
  Pupil* p = new Pupil(sh, img, 640, 480);
  return dynamic_cast<FTW_SubShell*>(p);
}

void *SubShellCreator_GledCore_Pupil = (void*)Pupil::Create_Pupil;

void Pupil::CloseRecords()
{
  std::lock_guard<std::mutex> lock(pupils_mutex());
  for (Pupil *p : pupils()) p->record_close(true);
}

void *RecordCloser_GledCore_Pupil = (void*)Pupil::CloseRecords;

/**************************************************************************/
/**************************************************************************/

namespace
{
  struct tga_header
  {
    typedef unsigned char byte;

    byte  identsize;          // size of ID field that follows 18 byte header (0 usually)
    byte  colourmaptype;      // type of colour map 0=none, 1=has palette
    byte  imagetype;          // type of image 0=none,1=indexed,2=rgb,3=grey,+8=rle packed

    short colourmapstart;     // first colour map entry in palette
    short colourmaplength;    // number of colours in palette
    byte  colourmapbits;      // number of bits per palette entry 15,16,24,32

    short xstart;             // image x origin
    short ystart;             // image y origin
    short width;              // image width in pixels
    short height;             // image height in pixels
    byte  bits;               // image bits per pixel 8,16,24,32
    byte  descriptor;         // image descriptor bits (vh flip bits)

    // pixel data follows header

    tga_header(short w, short h) {
      memset(this, 0, sizeof(tga_header));
      imagetype = 2;
      width = w; height = h; bits = 24;
    }
    void dump(FILE* fp) {
      TBufferFile b(TBuffer::kWrite);
      b << identsize << colourmaptype << imagetype;
      b << host2net(colourmapstart) << host2net(colourmaplength) << colourmapbits;
      b << host2net(xstart) << host2net(ystart) << host2net(width) << host2net(height);
      b << bits << descriptor;
      fwrite(b.Buffer(), 1, b.Length(), fp);
    }
  };
}

/**************************************************************************/
// Construction
/**************************************************************************/
// A pupil is an FLTK GL window that shows one PupilInfo through its own GLRnrDriver and Camera. A 1x1 window without
// a border keeps a GL context of the pupils' share group open all the time.

void Pupil::_build()
{
  {
    std::lock_guard<std::mutex> lock(pupils_mutex());
    if (pupils().empty()) FTSdfAtlas::SetNotify(fields_made);
    pupils().insert(this);
  }
#if !defined(__APPLE__) and !defined(WIN32)
  // A held key repeats key-downs only, without fake key-ups.
  static bool detectable_autorepeat = false;
  if ( ! detectable_autorepeat)
  {
    fl_open_display();
    XkbSetDetectableAutoRepeat(fl_display, True, 0);
    detectable_autorepeat = true;
  }
#endif

  // Hack to keep the same GL context opened all the time.
  // GLEW starts in the first Pupil::draw(); the holder's draw() does nothing.

  if(gl_ctx_holder == 0) {
    Fl_Group *cur = Fl_Group::current();
    Fl_Group::current(0);
    gl_ctx_holder = new pupils_gl_ctx_holder;
    gl_ctx_holder->end();
    Fl_Group::current(cur);
    gl_ctx_holder->show();
    // gl_ctx_holder->iconize();
  }

  mInfo = dynamic_cast<PupilInfo*>(fImg->fLens);
  assert(mInfo);
  bAutoRedraw = false;
  bStereo = mInfo->bStereo;

  label_window();
  mode(FL_RGB | FL_DOUBLE | FL_DEPTH | (bStereo ? FL_STEREO : 0));
  resizable(this);
  size_range(0, 0, 4096, 4096);

  mDriver = new GLRnrDriver(fImg->fEye, "GL");

  mCamera     = new Camera;
  mCameraView = 0;

  mDriver->SetCamFixTrans(&mCamera->ref_trans());
  mDriver->SetCamBaseTrans(&mCamBaseTrans);
  mDriver->SetCamAbsTrans(&mCamAbsTrans);

  mCamBase = mInfo->GetCameraBase();
  if(mCamBase == 0) {
    mCamera->RotateLF(1, 2, TMath::Pi()/2);
    mCamera->MoveLF(1, -5);
    mCamera->MoveLF(3, 2);
    mCamera->RotateLF(3, 1, 30*TMath::DegToRad());
    // CamBaseTrans remains identity.
  } else {
    // Camera remains identity.
    std::unique_ptr<HTransD> t( mInfo->ToPupilFrame(mCamBase) );
    if(t.get() != 0) mCamBaseTrans = *t;
  }
  mCamAbsTrans  = mCamBaseTrans;
  mCamAbsTrans *= mCamera->RefTrans();

  mOverlayImg      = fImg->fEye->DemanglePtr(mInfo->GetOverlay());
  mEventHandlerImg = fImg->fEye->DemanglePtr(mInfo->GetEventHandler());
  mBigSkyImg       = fImg->fEye->DemanglePtr(mInfo->GetBigSky());

  mPickBuffSize = mInfo->GetBuffSize();
  mPickBuff     = 0;

  bMPIn             = false;
  bFullScreen       = false;
  bShowOverlay      = true;
  bUseEventHandler  = true;
  bDumpImage        = false;
  bCopyToScreen     = false;
  bSignalDumpFinish = false;
  mTarget           = new GLFrameTarget;
  mOverlayTarget    = new GLFrameTarget;
  mDumpTarget       = new GLFrameTarget;
  std::fill(mOverlayBox, mOverlayBox + 4, 0);
  mNewContexts      = mErrorsBefore = 0;
  bFrameTarget      = RnrEnvFlag("GLED_PUPIL_FRAMEBUFFER", true);
  mXr               = 0;
  bXrStartPending   = false;

  mCreationThread   = 0;

  _check_auto_redraw();

  TString file;
  {
    GLensReadHolder rd_lck(mInfo);
    file = mInfo->StrRnrRecordFile();
  }
  record_file(file);
}

void Pupil::_check_auto_redraw()
{
  if(bAutoRedraw != mInfo->bAutoRedraw) {
    if(mInfo->bAutoRedraw) {
      mShell->RegisterROARWindow(this);
      bAutoRedraw = true;
    } else {
      mShell->UnregisterROARWindow(this);
      bAutoRedraw = false;
    }
  }
}

/**************************************************************************/

Pupil::Pupil(FTW_Shell* shell, OS::ZGlassImg* infoimg, int w, int h) :
  Fl_Gl_Window(w,h),
  FTW_SubShell(shell, this, this),
  OS::A_View(infoimg),
  mCameraCB(this)
{
  end();
  _build();
  size(mInfo->GetWidth(), mInfo->GetHeight());
}

Pupil::Pupil(FTW_Shell* shell, OS::ZGlassImg* infoimg, int x, int y, int w, int h) :
  Fl_Gl_Window(x, y, w, h),
  FTW_SubShell(shell, this, this),
  OS::A_View(infoimg),
  mCameraCB(this)
{
  end();
  _build();
}

Pupil::~Pupil()
{
  {
    std::lock_guard<std::mutex> lock(pupils_mutex());
    pupils().erase(this);
  }
  Fl::remove_timeout((Fl_Timeout_Handler)redraw_timeout, this);
  if(bAutoRedraw) mShell->UnregisterROARWindow(this);
  // The buffers of the renderables are in the share group of the pupils' contexts, as is the holder's context.
  if (gl_ctx_holder && gl_ctx_holder->shown())
  {
    gl_ctx_holder->make_current();
    mDriver->FreeGLResources();
    mTarget->Release();
    mOverlayTarget->Release();
    mDumpTarget->Release();
  }
  delete mDriver;
  delete mCameraView;
  delete mCamera;
  delete [] mPickBuff;
  delete mXr;
  delete mTarget;
  delete mOverlayTarget;
  delete mDumpTarget;
}

/**************************************************************************/
// Rays from PupilInfo
/**************************************************************************/
// PupilInfo's changes and requests, such as a redraw, an image dump, the camera's return home and the headset's start
// and stop, arrive as rays. Work that draws, or that waits for a thread, runs after the ray, outside PupilInfo's lock.

void Pupil::AbsorbRay(Ray& ray)
{
  static const Exc_t _eh("Pupil::AbsorbRay ");

  using namespace RayNS;

  if (ray.IsBasic())
    label_window();

  if (ray.fFID != PupilInfo::FID())
    return;

  if (ray.IsChangeOf(PupilInfo::FID()) && mInfo->GetBuffSize() != mPickBuffSize)
  {
    mPickBuffSize = mInfo->GetBuffSize();
    delete [] mPickBuff;
    mPickBuff     = 0;
  }

  switch(ray.fRQN)
  {
    case RayNS::RQN_change:
    {
      _check_auto_redraw();
      if (mInfo->GetBuffSize() != mPickBuffSize)
      {
        mPickBuffSize = mInfo->GetBuffSize();
        delete [] mPickBuff;
        mPickBuff     = 0;
      }
      // The record opens and closes after the ray, outside PupilInfo's lock, as a close waits for the writer's thread.
      const TString file = mInfo->StrRnrRecordFile();
      if (file != mRecordFile)
        fImg->fEye->AfterRay([this, file]() { record_file(file); });
      break;
    }

    case RayNS::RQN_link_change:
    {
      if (mOverlayImg.UpdateImg(fImg->fEye->DemanglePtr(mInfo->GetOverlay())))
        bShowOverlay = true;
      mEventHandlerImg.UpdateImg(fImg->fEye->DemanglePtr(mInfo->GetEventHandler()));
      mBigSkyImg.UpdateImg(fImg->fEye->DemanglePtr(mInfo->GetBigSky()));
      break;
    }

    case PupilInfo::PRQN_resize_window:
    {
      if(parent() == 0)
      {
        size(mInfo->GetWidth(), mInfo->GetHeight());
      }
      break;
    }

    case PupilInfo::PRQN_camera_home:
    {
      SetAbsRelCamera();
      mCamera->Home();
      redraw();
      break;
    }

    case PupilInfo::PRQN_smooth_camera_home:
    {
      initiate_smooth_camera_home();
      break;
    }

    case PupilInfo::PRQN_xr_start:
    {
      // Started from draw(), with the GL context current.
      bXrStartPending = true;
      redraw();
      break;
    }

    case PupilInfo::PRQN_xr_stop:
    {
      if (mXr && ! mXr->RequestExit())
      {
        delete mXr;
        mXr = 0;
      }
      break;
    }

    case PupilInfo::PRQN_xr_recenter:
    {
      if (mXr) mXr->Recenter();
      break;
    }

    case PupilInfo::PRQN_redraw:
    {
      bool signal;
      TBuffer &b = ray.LockCustomBuffer();
      b  >> signal;
      ray.UnlockCustomBuffer();

      // The render runs right after this ray, outside the PupilInfo's lock.
      fImg->fEye->AfterRay([this, signal]()
      {
        bSignalDumpFinish = signal;
        if (visible_r())
        {
          // This used to be:
          //   fImg->fEye->BreakManageLoop();
          //   redraw();
          // But then draw() never got called when window was resized to a
          // smaller(!) width/height and ScreenDumper was running in an
          // update thread (Var1, tringula.C demo).

          make_current();
          draw();
          // FLTK's flush sets both flags after draw() too.
          valid(1);
          context_valid(1);
          swap_buffers();
          // Let fltk handle input before the next frame's rays.
          fImg->fEye->BreakManageLoop();
        }
        else if (bSignalDumpFinish)
        {
          mInfo->ReceiveDumpFinishedSignal();
          bSignalDumpFinish = false;
        }
      });
      break;
    }

    case PupilInfo::PRQN_dump_image:
    {
      TBuffer &b = ray.LockCustomBuffer();
      b >> mImageName >> mImgNTiles >> bCopyToScreen >> bSignalDumpFinish;
      ray.UnlockCustomBuffer();
      bDumpImage = true;
      if (bCopyToScreen && mImgNTiles > 1)
      {
        printf("%sdump-image-ray: copy-to-screen requested but n-tiles > 1. Disabling copy-to-screen.\n",
               _eh.Data());
        bCopyToScreen = false;
      }
      fImg->fEye->BreakManageLoop();
      redraw();
      break;
    }
  }
}


/**************************************************************************/
// The camera
/**************************************************************************/
// mCamera is the pupil's own camera, moved by the mouse, on top of PupilInfo's camera base. Before a render,
// SetAbsRelCamera combines the two, with PupilInfo's LookAt and UpReference, into mCamAbsTrans. SetProjection sets
// mRnrCamera's frustum from PupilInfo, SetCameraView its view from mCamAbsTrans, and the driver's SetCamera takes it.

void Pupil::SetProjection(Int_t n_tiles, Int_t x_i, Int_t y_i)
{
  mFAspect = mInfo->GetYFac() * w()/h();
  mFNear   = TMath::Max(mInfo->GetNearClip(), 1e-5f);
  mFFar    = mInfo->GetFarClip();

  const bool ortho = mInfo->GetProjMode() == PupilInfo::P_Orthographic;
  if (ortho)
    mFTop = 0.5 * mInfo->GetZSize();
  else
    mFTop = mFNear * TMath::Tan(0.5*TMath::DegToRad()*mInfo->GetZFov());

  mFBot = -mFTop;
  mFRgt =  mFTop * mFAspect;
  mFLft = -mFRgt;
  if (n_tiles > 1)
  {
    double xs = 2*mFRgt/n_tiles; mFLft += x_i * xs; mFRgt = mFLft + xs;
    double ys = 2*mFTop/n_tiles; mFTop -= y_i * ys; mFBot = mFTop - ys;
  }
  mRnrCamera.fFrustum = { mFLft, mFRgt, mFBot, mFTop, mFNear, mFFar, ortho };
}

void Pupil::SetAbsRelCamera()
{
  static const Exc_t _eh("Pupil::SetAbsRelCamera ");

  ZNode *cam_base, *look_at, *up_ref;
  {
    GLensReadHolder rd_lck(mInfo);

    cam_base = mInfo->GetCameraBase();
    look_at  = mInfo->GetLookAt();
    up_ref   = mInfo->GetUpReference();
  }

  // When PupilInfo's camera base changed, keeps the camera where it was by expressing it relative to the new base.
  if (mCamBase != cam_base)
  {
    if (mCamBase != 0)
      mCamera->SetTrans(mCamBaseTrans * mCamera->RefTrans());

    mCamBase = 0;
    mCamBaseTrans.UnitTrans();
    if (cam_base != 0)
    {
      std::unique_ptr<HTransD> t( ToPupilFrame(cam_base) );
      if (t.get() != 0)
      {
        mCamBase = cam_base;
        mCamBaseTrans = *t;
        t->Invert();
        *t *= mCamera->RefTrans();
        mCamera->SetTrans(*t);
      }
      else
      {
 std::cout << _eh + "CameraBase is not connected ... ignoring.\n";
      }
    }
  }

  // Begin set-up of CamAbsTrans in 'z'.
  HTransD z;
  if (mCamBase)
  {
    std::unique_ptr<HTransD> t( ToPupilFrame(mCamBase) );
    if (t.get() != 0)
    {
      mCamBaseTrans = *t;
      z = *t;
    }
    else
    {
      mCamBaseTrans.UnitTrans();
      std::cout << _eh << "CameraBase is not connected ... ignoring.\n";
    }
    z *= mCamera->RefTrans();
  }
  else
  {
    z = mCamera->RefTrans();
  }

  // Construct fwd/up vectors ... consider LookAt and UpReference.
  HVectorD c_pos( z.GetBaseVec(4) );
  HVectorD x_vec( z.GetBaseVec(1) ); // Forward vector
  HVectorD z_vec( z.GetBaseVec(3) ); // Up vector
  HVectorD y_vec;                    // Deduced from x and z vecs at the end.
  bool abs_cam_changed = false;
  bool look_at_p       = false;

  if (look_at != 0)
  {
    std::unique_ptr<HTransD> t( ToPupilFrame(look_at) );
    if (t.get() != 0)
    {
      HVectorD o_pos((*t)(1,4), (*t)(2,4), (*t)(3,4));
      x_vec = (o_pos - c_pos);
      Double_t min_dist = mInfo->GetLookAtMinDist();
      if (min_dist != 0)
      {
        Double_t dist = x_vec.Mag();
        if (dist < min_dist)
          c_pos = o_pos - min_dist/dist*x_vec;
      }
      abs_cam_changed = true;
      look_at_p       = true;
    }
    else
    {
      std::cout << _eh << "LookAt is not connected ... ignoring.\n";
    }
  }

  if (up_ref != 0)
  {
    std::unique_ptr<HTransD> t( ToPupilFrame(up_ref) );
    if (t.get() != 0)
    {
      z_vec = t->GetBaseVec( mInfo->GetUpRefAxis() );
      abs_cam_changed = true;
    }
    else
    {
      std::cout << _eh << "UpReference not connected ... ignoring.\n";
    }
  }

  // Ortonormalize the vectors.
  if (abs_cam_changed)
  {
    if (x_vec.Mag2() == 0)
      x_vec = mCamAbsTrans.GetBaseVec(1);

    x_vec.Normalize();
    z_vec.Normalize();

    Double_t xz_dp  = z_vec.Dot(x_vec);
    Double_t max_dp = TMath::Cos(TMath::DegToRad()*mInfo->GetUpRefMinAngle());
    if (TMath::Abs(xz_dp) > max_dp)
    {
      if (mInfo->GetUpRefLockDir() && look_at_p == false)
      {
        Double_t sgn_mdp = TMath::Sign(max_dp, xz_dp);
        HVectorD ortog = (x_vec - xz_dp*z_vec);
        ortog.Normalize();
        x_vec  = sgn_mdp*z_vec + TMath::Sqrt(1 - max_dp*max_dp)*ortog;
        x_vec.Normalize();
        xz_dp  = z_vec.Dot(x_vec);
        z_vec -= xz_dp*x_vec;
        z_vec.Normalize();
      }
      else
      {
        z_vec  = mCamAbsTrans.GetBaseVec(3);
        xz_dp  = z_vec.Dot(x_vec);
        z_vec -= xz_dp*x_vec;
        z_vec.Normalize();
      }
    }
    else
    {
      z_vec -= xz_dp*x_vec;
      z_vec.Normalize();
    }
  }
  y_vec.Cross(z_vec, x_vec);

  // Construct absolute CamAbsTrans,
  mCamAbsTrans.UnitTrans();
  mCamAbsTrans.SetBaseVec(1, x_vec);
  mCamAbsTrans.SetBaseVec(2, y_vec);
  mCamAbsTrans.SetBaseVec(3, z_vec);
  mCamAbsTrans.SetBaseVec(4, c_pos);

  // Multiply-out the CamBaseTrans to get true camera for local controls.
  if (mCamBase != 0)
  {
    HTransD t(mCamBaseTrans);
    t.Invert();
    t *= mCamAbsTrans;
    mCamera->SetTrans(t);
  }
  else
  {
    mCamera->SetTrans(mCamAbsTrans);
  }
}

void Pupil::SetCameraView()
{
  // As gluLookAt makes it, in doubles: the camera looks along its x axis with its z axis up.
  HVectorD fwd(mCamAbsTrans.ArrX()), up(mCamAbsTrans.ArrZ()), pos(mCamAbsTrans.ArrT());
  fwd.Normalize();
  HVectorD side = fwd.Cross(up);
  side.Normalize();
  up = side.Cross(fwd);

  HTransD &v = mRnrCamera.fView;
  v.UnitTrans();
  for (int j = 0; j < 3; ++j)
  {
    v.CM(0,j) = side[j];
    v.CM(1,j) = up[j];
    v.CM(2,j) = -fwd[j];
  }
  for (int i = 0; i < 3; ++i)
    v.CM(i,3) = -(v.CM(i,0) * pos[0] + v.CM(i,1) * pos[1] + v.CM(i,2) * pos[2]);
}

HTransD Pupil::RideFrame()
{
  // The camera base, skipping camera nodes, which pitch and orbit, raised to
  // the camera's height above it: a spirit that keeps its base on a surface
  // keeps a headset level on it. Without a base: the camera, levelled to +z.

  SetAbsRelCamera();

  ZNode *n;
  {
    GLensReadHolder _lck(mInfo);
    n = mInfo->GetCameraBase();
  }
  while (n && dynamic_cast<Camera*>(n))
  {
    GLensReadHolder _lck(n);
    n = n->GetParent();
  }
  std::unique_ptr<HTransD> nt(n ? ToPupilFrame(n) : 0);

  const HTransD &cam = mCamAbsTrans;
  HTransD b;
  if (nt)
  {
    b = *nt;
    Double_t h = 0;
    for (int i = 0; i < 3; ++i) h += (cam.CM(i, 3) - b.CM(i, 3)) * b.CM(i, 2);
    for (int i = 0; i < 3; ++i) b.CM(i, 3) += h * b.CM(i, 2);
  }
  else
  {
    HVectorD fwd(cam.CM(0, 0), cam.CM(1, 0), 0);
    if (fwd.Mag2() < 1e-12) fwd.Set(1, 0, 0);
    fwd.Normalize();
    b.SetBaseVec(1, fwd);
    b.SetBaseVec(2, HVectorD(-fwd.y, fwd.x, 0));
    b.SetBaseVec(3, HVectorD(0, 0, 1));
    b.SetBaseVec(4, HVectorD(cam.CM(0, 3), cam.CM(1, 3), cam.CM(2, 3)));
  }
  return b;
}

HTransD* Pupil::ToPupilFrame(ZNode* node)
{
  // The ridden chain runs from the camera base up to its scene. A ridden node's
  // transform is multiplied by those above it, as PupilInfo::ToPupilFrame does.
  const std::vector<RnrRiddenNode> &rc = mDriver->Ridden();
  for (size_t i = 0; i < rc.size(); ++i)
  {
    if (rc[i].fNode != node) continue;
    HTransD *t = new HTransD(rc[i].fTrans);
    for (size_t j = i + 1; j < rc.size(); ++j) t->MultLeft(rc[j].fTrans);
    return t;
  }
  return mInfo->ToPupilFrame(node);
}

/**************************************************************************/

void Pupil::TurnCamTowards(ZGlass* lens, Float_t max_dist)
{
  // Warps camera towards lens.

  ZNode* node = dynamic_cast<ZNode*>(lens);
  if(node == 0) return;
  std::unique_ptr<HTransD> t( mInfo->ToCameraFrame(node) );
  if(t.get() == 0) return;

  HVectorD x = t->GetPos() - mCamera->RefTrans().GetPos();
  Double_t dist = x.Normalize();

  HVectorD y = mCamera->RefTrans().GetBaseVec(2);
  y -= (y.Dot(x))*x;
  y.Normalize();

  Float_t to_move = 0;
  if(dist > max_dist) to_move = dist - max_dist;

  // Now reuse t to hold new camera transformation.
  t->SetBaseVec(1, x);
  t->SetBaseVec(2, y);
  t->SetBaseVec(3, x.Cross(y));
  t->SetPos(mCamera->RefTrans());
  t->MoveLF(1, to_move);
  mCamera->SetTrans(*t);

  // std::cout << "CameraTrans:\n" << *t;

  redraw();
}

/**************************************************************************/

void Pupil::FullScreen(Fl_Window* fsw)
{
  if(bFullScreen) {
    if(fsw == mFullScreenWin)
       fsw->fullscreen_off(mFSx, mFSy, mFSw, mFSh);
    mFullScreenWin = 0;
  } else {
    mFSx = fsw->x(); mFSy = fsw->y(); mFSw = fsw->w(); mFSh = fsw->h();
    fsw->fullscreen();
    mFullScreenWin = fsw;
  }
  bFullScreen = !bFullScreen;
}

/**************************************************************************/
// Render
/**************************************************************************/
// Frames, picks and the headset's eyes and panel all render through Render. When a renderer throws, GLStackDepths
// unwinds GL's stacks, so that the rest of the render still runs.

namespace
{
  // GL stack depths before a render, to unwind to after a renderer throws.
  struct GLStackDepths
  {
    GLint fModelView, fProjection, fAttrib, fName;

    GLStackDepths()
    {
      glGetIntegerv(GL_MODELVIEW_STACK_DEPTH,  &fModelView);
      glGetIntegerv(GL_PROJECTION_STACK_DEPTH, &fProjection);
      glGetIntegerv(GL_ATTRIB_STACK_DEPTH,     &fAttrib);
      glGetIntegerv(GL_NAME_STACK_DEPTH,       &fName);
    }

    void Restore(GLRnrDriver* rd)
    {
      if (rd->GetInDLRebuild())
      {
        glEndList();
        rd->SetInDLRebuild(false);
      }
      GLint d;
      glMatrixMode(GL_PROJECTION);
      for (glGetIntegerv(GL_PROJECTION_STACK_DEPTH, &d); d > fProjection; --d) glPopMatrix();
      glMatrixMode(GL_MODELVIEW);
      for (glGetIntegerv(GL_MODELVIEW_STACK_DEPTH, &d); d > fModelView; --d) glPopMatrix();
      for (glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &d); d > fAttrib; --d) glPopAttrib();
      for (glGetIntegerv(GL_NAME_STACK_DEPTH, &d); d > fName; --d) glPopName();
      while (rd->SizePM() > 1) rd->PopPM();
      rd->UnwindStates();
    }
  };
}

void Pupil::Render(bool rnr_self, bool rnr_overlay)
{
  // Renders the sky and the scene for rnr_self, then the transparent pass, then the overlay for rnr_overlay, into the
  // overlay's target when the pupil has one. Outside picking it also sets mOverlayBox.
  GLED_PROF_ZONE("pupil render");

  static const Exc_t _eh("Pupil::Render ");

  mDriver->SetWidthHeight(w(), h());
  mDriver->SetZFov(mInfo->GetZFov());
  mDriver->SetNearClip(mInfo->GetNearClip());
  mDriver->SetFarClip (mInfo->GetFarClip());
  mDriver->SetMaxDepth(mInfo->GetMaxRnrDepth());

  PupilInfo_GL_Rnr* pupil_rnr = dynamic_cast<PupilInfo_GL_Rnr*>(mDriver->GetRnr(fImg));
  pupil_rnr->InitRendering(mDriver);
  GLStackDepths gl_depths;
  mDriver->SetSceneRender(rnr_self);
  mDriver->BeginRender();
  if (rnr_self)
  {
    try
    {
      RenderBigSky();
    }
    catch(Exc_t &exc)
    {
      std::cout << _eh << "sky exception: '" << exc << "'.\n";
      gl_depths.Restore(mDriver);
      mDriver->SetMaxDepth(mInfo->GetMaxRnrDepth());
    }
    try
    {
      mDriver->Render(pupil_rnr);
    }
    catch(Exc_t &exc)
    {
      std::cout << _eh << "scene exception: '" << exc << "'.\n";
      gl_depths.Restore(mDriver);
      mDriver->SetMaxDepth(mInfo->GetMaxRnrDepth());
    }
  }
  // The transparent pass belongs to the scene.
  try
  {
    mDriver->FlushTransparent();
  }
  catch(Exc_t &exc)
  {
    std::cout << _eh << "transparent pass exception: '" << exc << "'.\n";
    gl_depths.Restore(mDriver);
  }
  const bool picking = mDriver->GetInPicking();
  if ( ! picking)
  {
    std::fill(mOverlayBox, mOverlayBox + 4, 0);
    mOverlayElements.clear();
  }
  if (bShowOverlay && rnr_overlay && mOverlayImg)
  {
    // Draws into the overlay's target when the pupil has one, otherwise in place.
    mDriver->BindRenderTarget(1);
    const Int_t first = mDriver->RenderQueueSize();
    try
    {
      // !!!! Manually call pupil_rnr->Pre/PostDraw().
      // Somewhat hacky ... but can happen that handle is called
      // before the first draw is done and then font is undefined.
      // Should do this in GLRnrDriver::BeginRender()?
      pupil_rnr->PreDraw(mDriver);
      mDriver->Render(mDriver->GetRnr(*mOverlayImg));
      pupil_rnr->PostDraw(mDriver);
    }
    catch (Exc_t &exc)
    {
      std::cout << _eh << "overlay exception: '" << exc << "'.\n";
      gl_depths.Restore(mDriver);
    }
    // The box is the whole window when the overlay's extents are not known, as without renderables.
    if ( ! picking && ( ! mDriver->RenderablesOn() || ! mDriver->ItemsWindowBox(first, mOverlayBox)))
    {
      mOverlayBox[0] = mOverlayBox[1] = 0;
      mOverlayBox[2] = w();
      mOverlayBox[3] = h();
    }
    // The boxes of the overlay's elements serve only the test hook RequestWindowRead.
    if ( ! picking && GLRnrDriver::WindowReadAsked())
    {
      for (Int_t i = first; i < mDriver->RenderQueueSize(); ++i)
      {
        const Renderable &r = mDriver->RenderQueueItem(i).fRenderable;
        Double_t b[4];
        if (r.fText || ! r.fRnr || ! mDriver->ItemWindowBox(i, false, b) || b[2] <= b[0] || b[3] <= b[1]) continue;
        const ID_t id = r.fRnr->fImg->fLens->GetSaturnID();
        auto e = std::find_if(mOverlayElements.begin(), mOverlayElements.end(),
                              [&](const OverlayElement& x) { return x.fLensID == id && x.fUserData == r.fUserData; });
        if (e == mOverlayElements.end())
        {
          mOverlayElements.push_back({ id, r.fUserData, { b[0], b[1], b[2], b[3] } });
          continue;
        }
        for (int j = 0; j < 2; ++j)
        {
          e->fBox[j]     = std::min(e->fBox[j], b[j]);
          e->fBox[j + 2] = std::max(e->fBox[j + 2], b[j + 2]);
        }
      }
    }
  }
  mDriver->EndRender();

  if (mDriver->SizePM() > 0)
  {
    printf("%sposition stack not empty (%d).\n", _eh.Data(), mDriver->SizePM());
    mDriver->ClearPM();
  }

  GLenum gl_err = glGetError();
  if (gl_err)
  {
    printf("%sGL error: %s.\n", _eh.Data(), gluErrorString(gl_err));
  }

}

void Pupil::RenderBigSky()
{
  // An orthographic view looks along parallel rays and sees one colour of a sky at infinity: none is drawn.
  if ( ! mBigSkyImg || mDriver->GetInPicking() || mDriver->mCamera.fFrustum.bOrtho) return;
  mDriver->SetSkyPass(true);
  try
  {
    mDriver->Render(mDriver->GetRnr(*mBigSkyImg));
  }
  catch (...)
  {
    mDriver->SetSkyPass(false);
    throw;
  }
  mDriver->SetSkyPass(false);
}

/**************************************************************************/
// Picking
/**************************************************************************/
// The picks below render the view in GL_SELECT mode (pick_render), and GLRnrDriver::PickById then adds the hits of
// the renderables after GL_SELECT's in mPickBuff. Pick, through pick_at, picks about a window pixel with the window's
// camera, the overlay first. PickLensesInView picks with the camera that the caller gave the driver. PickLaser, for
// the headset's laser, makes the camera from the view it is given (GLQueuePick::PickCamera). The driver's side is
// mapped at the top of the picking section of GLRnrDriver.cxx.

// The callbacks of the entries of PickMenu, the menu of the right mouse button. No entry uses copy_to_clipboard_cb.
void Pupil::cam_towards_cb(Fl_Widget* w, Pupil::pick_menu_data* ud)
{
  ud->pupil->TurnCamTowards(ud->img->fLens, ud->pupil->default_distance());
}

void Pupil::cam_at_cb(Fl_Widget* w, Pupil::pick_menu_data* ud)
{
  ud->pupil->TurnCamTowards(ud->img->fLens, 0);
}

void Pupil::copy_to_clipboard_cb(Fl_Widget* w, Pupil::pick_menu_data* ud)
{
  ud->pupil->GetShell()->X_SetSource(ud->img);
  const char* idstr = GForm("%u", ud->img->fLens->GetSaturnID());
  Fl::copy(idstr, strlen(idstr), 0);
}

void Pupil::deliver_event_cb(Fl_Widget* w, Pupil::pick_menu_data* ud)
{
  printf("deliver event activated ... size=%zu\n", ud->name_stack.size());
  ud->name_stack_iterator->fRnr->HandlePick(ud->pupil->mDriver,
                                            ud->name_stack,
                                            ud->name_stack_iterator);
}

void Pupil::fill_pick_menu(A_Rnr::lNSE_t& ns, A_Rnr::lNSE_i nsi,
                           OS::ZGlassImg* img, Fl_Menu_Button& menu,
                           FTW_Shell::mir_call_data_list& mcdl,
                           const TString& prefix)
{
  mcdl.push_back(new pick_menu_data(this, ns, nsi, img));

  menu.add(GForm("%sJump Towards", prefix.Data()),
           0, (Fl_Callback*)cam_towards_cb, mcdl.back(), 0);
  menu.add(GForm("%sJump At", prefix.Data()),
           0, (Fl_Callback*)cam_at_cb, mcdl.back(), 0);
  menu.add(GForm("%sDeliver Event", prefix.Data()),
           0, (Fl_Callback*)deliver_event_cb, mcdl.back(), FL_MENU_DIVIDER);
}


Int_t Pupil::Pick(int xpick, int ypick, bool rnr_self, bool rnr_overlay)
{
  // Picks the overlay first and the scene only when the overlay gives no lens, each with a depth test of its own.
  if (rnr_self && rnr_overlay && bShowOverlay && mOverlayImg)
  {
    const Int_t n = pick_at(xpick, ypick, false, true);
    if (named_records(n) > 0) return n;
    rnr_overlay = false;
  }
  return pick_at(xpick, ypick, rnr_self, rnr_overlay);
}

Int_t Pupil::named_records(Int_t n) const
{
  Int_t   named = 0;
  UInt_t *x     = mPickBuff;
  for (Int_t i = 0; i < n; ++i)
  {
    if (*x > 0) ++named;
    x += 3 + *x;
  }
  return named;
}

Int_t Pupil::pick_at(int xpick, int ypick, bool rnr_self, bool rnr_overlay)
{
  make_current();
  // The pick's render states start from GL's state, so this sets it as at a frame's start, not as a frame left it.
  rnr_default_init(false);

  // The pick matrix as gluPickMatrix makes it: the PickR by PickR pixels about the pointer fill the view. A PickR of 0
  // leaves the identity.
  GLint vp[4];
  glGetIntegerv(GL_VIEWPORT, vp);
  const Double_t x = xpick, y = vp[3] - ypick, d = mInfo->GetPickR();
  HTransD pick;
  if (d > 0)
  {
    pick.CM(0,0) = vp[2] / d;
    pick.CM(1,1) = vp[3] / d;
    pick.CM(0,3) = (vp[2] - 2 * (x - vp[0])) / d;
    pick.CM(1,3) = (vp[3] - 2 * (y - vp[1])) / d;
  }
  mDriver->SetProjBase(pick);
  SetProjection();
  SetCameraView();
  mDriver->SetCamera(mRnrCamera);

  // Picks the renderables in a target of the pick region's pixels, and the overlay alone in PM_Top by the pointer rule.
  const bool pointer = d > 0 && rnr_overlay && ! rnr_self && mDriver->GetPickMode() == GLRnrDriver::PM_Top;
  return pick_render(rnr_self, rnr_overlay, d > 0 ? (Int_t) std::ceil(d) : 32, pointer);
}

Int_t Pupil::pick_render(bool rnr_self, bool rnr_overlay, Int_t target, bool pointer)
{
  // Renders in GL_SELECT mode with the current matrices; the driver then picks the renderables by ID.
  GLED_PROF_ZONE("pick");

  if (mPickBuff == 0) mPickBuff = new UInt_t[mPickBuffSize];
  glSelectBuffer((GLsizei)mPickBuffSize, (GLuint*)mPickBuff);
  glRenderMode(GL_SELECT);
  mDriver->BeginPick();
  Render(rnr_self, rnr_overlay);
  mDriver->EndPick();
  GLint n = glRenderMode(GL_RENDER);

  if (n < 0)
    printf("Pupil::Pick overflow of selection buffer, %d entries returned.\n", (int)n);
  else
    n = mDriver->PickById(mPickBuff, mPickBuffSize, n, target, target, pointer);

  return n;
}

Int_t Pupil::PickTopNameStack(A_Rnr::lNSE_t& result, float& min_z, float& max_z,
                              int  xpick,    int  ypick,
                              bool rnr_self, bool rnr_overlay)
{
  Int_t n = Pick(xpick, ypick, rnr_self, rnr_overlay);

  if (n > 0)
  {
    min_z = 1e10;
    UInt_t *min_p = 0;
    UInt_t *x     = mPickBuff;

    for (int i = 0; i < n; ++i)
    {
      float zmin = (float) *(x+1)/0x7fffffff;
      if (zmin < min_z)
      {
        min_z = zmin;
        max_z = (float) *(x+2)/0x7fffffff;
        min_p = x;
      }
      x += 3 + *x;
    }
    if (min_p == 0) return 0;

    x = min_p;
    int m = *x; x += 3;
    for (int i = 0; i < m; ++i)
    {
      result.push_front(mDriver->NameStack(x[i]));
    }
  }
  return n;
}

Int_t Pupil::PickLenses(std::list<pick_lens_data>& result,
                        bool sort_z,   bool fill_stack,
                        int  xpick,    int  ypick,
                        bool rnr_self, bool rnr_overlay)
{
  // Fill the 'result' list with data obtained from GL.
  // See definition of the struct pick_lens_data in the header file.
  // With fill_stack, each entry's name stack keeps the user data that the renderers gave with their names.

  Int_t n = Pick(xpick, ypick, rnr_self, rnr_overlay);
  fill_pick_lenses(n, result, sort_z, fill_stack);
  return n;
}

Int_t Pupil::PickLensesInView(std::list<pick_lens_data>& result,
                              bool sort_z,   bool fill_stack,
                              bool rnr_self, bool rnr_overlay)
{
  // As PickLenses(), with the camera that the caller gave the driver's SetCamera, on the projection base of
  // SetProjBase. The renderables are picked in a target of 32 by 32 pixels.

  make_current();
  Int_t n = pick_render(rnr_self, rnr_overlay, 32);
  fill_pick_lenses(n, result, sort_z, fill_stack);
  return n;
}

void Pupil::PickLaser(const HTransD& view, bool box, ID_t& node, ID_t& refused, Double_t& dist)
{
  mDriver->SetProjBase(HTransD());
  mDriver->SetCamera(GLQueuePick::PickCamera(view, box));
  // Lists every hit for the rule of 5 cm, and sets the default mode back after the pick.
  struct ListMode { GLRnrDriver *d; ~ListMode() { d->SetPickMode(GLRnrDriver::PM_Top); } } list_mode { mDriver };
  mDriver->SetPickMode(GLRnrDriver::PM_List);
  std::list<pick_lens_data> picks;
  PickLensesInView(picks, true, true, true, false);
  // The name stack runs from the hit renderer up to the scene.
  std::vector<GLQueuePick::Hit> hits;
  std::vector<ZGlass*> lenses;
  for (pick_lens_data &pld : picks)
  {
    lenses.clear();
    for (A_Rnr::NSE_t &nse : pld.name_stack) lenses.push_back(nse.fRnr->fImg->fLens);
    hits.push_back(GLQueuePick::StackHit(lenses, mDriver->Ridden()));
    hits.back().fDist = GLQueuePick::PickDist(pld.z, box);
  }
  const GLQueuePick::Answer a = GLQueuePick::Choose(hits);
  node = a.fNode;
  refused = a.fRefused;
  dist = a.fDist;
}

void Pupil::fill_pick_lenses(Int_t n, std::list<pick_lens_data>& result,
                             bool sort_z, bool fill_stack)
{
  static const Exc_t _eh("Pupil::PickLenses ");

  // In the driver's PM_Top only the nearest record that has names is kept, with its parents; in PM_List every one.
  const bool top_only = mDriver->GetPickMode() == GLRnrDriver::PM_Top;
  UInt_t    *top      = 0;
  if (n > 0 && top_only)
  {
    UInt_t *x = mPickBuff;
    for (int i = 0; i < n; ++i)
    {
      if (*x > 0 && (UInt_t) (x - mPickBuff) + 3 + *x <= mPickBuffSize && ( ! top || x[1] < top[1])) top = x;
      x += 3 + *x;
    }
  }

  if (n > 0)
  {
    UInt_t* x = mPickBuff;
    for (int i = 0; i < n; ++i)
    {
      UInt_t m = *x; x++;

      if (m == 0 || (top_only && x - 1 != top)) {
        // This is ok ... name-stack ops can be switched off.
        x += 2 + m;
        continue;
      }
      if (x - mPickBuff + 2 + m > mPickBuffSize) {
 std::cout << _eh << "overflow of selection buffer, should not happen.\n";
        x += 2 + m;
        continue;
      }

      float zmin = (float) *x/0x7fffffff;
      x++;
      // float zmax = (float) *x/0x7fffffff;
      x++;

      UInt_t id = x[m-1];

      OS::ZGlassImg *root_img = mDriver->NameStack(id).fRnr->fImg;
      ZGlass        *lens     = root_img->fLens;

      pick_lens_data pld(root_img, zmin, lens->GetName());;

      if (fill_stack)
      {
        pld.name_stack.push_back(mDriver->NameStack(id));
        for (int j = m-2; j >= 0; --j) {
          UInt_t p_id = x[j];
          pld.name_stack.push_back(mDriver->NameStack(p_id));
        }
      }

      if (sort_z) {
 std::list<pick_lens_data>::iterator ins_pos = result.begin();
        while (ins_pos != result.end() && ins_pos->z < pld.z) {
          ++ins_pos;
        }
        result.insert(ins_pos, pld);
      } else {
        result.push_back(pld);
      }

      x += m;
    }
  }
}

OS::ZGlassImg* Pupil::PickTopLens(int xpick, int ypick,
                                  bool rnr_self, bool rnr_overlay)
{
  // Return image of the closest lens that matches selection.

  std::list<pick_lens_data> gdl;
  Int_t n = PickLenses(gdl, true, false, xpick, ypick, rnr_self, rnr_overlay);
  return (n > 0) ? gdl.front().img : 0;
}

/**************************************************************************/
// Test hooks
/**************************************************************************/
// A test macro asks for these through gled::RequestPick, RequestQueuePicks and RequestWindowRead (GLRnrDriver.h)
// from its own thread. draw() serves them after its frame and puts the result back as text for the macro.

void Pupil::serve_pick_request()
{
  // Picks as the pointer does: between frames, with the whole window as the viewport.
  Int_t x, y, n;
  bool  list;
  if ( ! GLRnrDriver::TakePickRequest(x, y, n, list)) return;
  glViewport(0, 0, w(), h());
  const GLRnrDriver::PickMode_e mode = mDriver->GetPickMode();
  mDriver->SetPickMode(list ? GLRnrDriver::PM_List : GLRnrDriver::PM_Top);
  std::list<pick_lens_data> gdl;
  const GTime t0 = GTime::Now();
  for (Int_t i = 0; i < n; ++i)
  {
    gdl.clear();
    PickLenses(gdl, true, true, x, y);
  }
  const Double_t secs = (GTime::Now() - t0).ToDouble();
  mDriver->SetPickMode(mode);
  TString res = TString::Format("seconds %.6f size %d %d\n", secs, w(), h());
  for (pick_lens_data &p : gdl)
  {
    res += TString::Format("%.7f", p.z);
    for (A_Rnr::NSE_t &e : p.name_stack)
      res += TString::Format(" %u:%ld:%d:%d", (unsigned) e.fRnr->fImg->fLens->GetSaturnID(), (long) e.fUserData,
                             e.fSubIdInstance, e.fSubIdTriangle);
    res += "\n";
  }
  GLRnrDriver::PutPickResult(res);
}

void Pupil::serve_queue_picks()
{
  // For each ray, renders the window's view as rnr_standard does but with SetQueuePickable, picks from that render's
  // queue and waits for the answer, then makes the old pick. A headset makes both picks the same way along its laser.
  std::vector<Double_t> rays;
  ID_t ridden;
  if ( ! GLRnrDriver::TakeQueuePicks(rays, ridden)) return;
  ZNode *rnode = ridden ? dynamic_cast<ZNode*>(fImg->fEye->DemangleID2Lens(ridden)) : 0;
  if (rnode)
  {
    GLensReadHolder _lck(rnode);
    mDriver->SetRidden({ { rnode, rnode->RefTrans() } });
  }
  GLQueuePick &qp = mDriver->QueuePick();
  TString res;
  for (size_t r = 0; r + 6 <= rays.size(); r += 6)
  {
    glViewport(0, 0, w(), h());
    mDriver->SetProjBase(HTransD());
    SetProjection();
    try
    {
      SetAbsRelCamera();
      SetCameraView();
    }
    catch (Exc_t& exc) { printf("Pupil::serve_queue_picks camera setup failed: %s.\n", exc.Data()); }
    mDriver->SetFrameHead(mCamAbsTrans.ArrT());
    mDriver->SetCamera(mRnrCamera);
    rnr_default_init();
    mDriver->SetQueuePickable(true);
    Render(true, false);
    mDriver->SetQueuePickable(false);

    // The laser's pose at the ray's point, its -z along the ray.
    HVectorD o(rays[r], rays[r + 1], rays[r + 2]), z(-rays[r + 3], -rays[r + 4], -rays[r + 5]);
    z.Normalize();
    HVectorD x = (std::abs(z.z) < 0.9 ? HVectorD(0, 0, 1) : HVectorD(1, 0, 0)).Cross(z);
    x.Normalize();
    HTransD view;
    view.SetBaseVec(1, x);
    view.SetBaseVec(2, z.Cross(x));
    view.SetBaseVec(3, z);
    view.SetBaseVec(4, o);
    view.Invert();
    const ULong64_t not_whole = qp.GetCounts().fNotWhole;
    Int_t why = -1;
    UInt_t bytes;
    GLQueuePick::Answer q;
    if (const UInt_t id = qp.Ask(view, why)) qp.Collect(id, q, true, bytes);
    const bool whole = qp.GetCounts().fNotWhole == not_whole;
    ID_t node = 0, refused = 0;
    Double_t dist = 0;
    try { PickLaser(view, false, node, refused, dist); }
    catch (Exc_t& exc) { printf("Pupil::serve_queue_picks pick failed: %s.\n", exc.Data()); }
    res += TString::Format("%s;%d;%u %u %.6f;%u %u %.6f\n", why < 0 ? "served" : GLQueuePick::RefusalName(why),
                           whole, q.fNode, q.fRefused, q.fDist, node, refused, dist);
  }
  mDriver->ReleaseFrame();
  mDriver->SetRidden({});
  GLRnrDriver::PutQueuePickResult(res);
}

void Pupil::serve_window_read(bool in_target)
{
  TString file;
  if ( ! GLRnrDriver::TakeWindowRead(file)) return;
  dump_image(file, 0);
  Double_t max  = 0;
  Long64_t over = 0;
  if (in_target)
  {
    std::vector<Float_t> px((size_t) mTarget->GetW() * mTarget->GetH() * 4);
    glGetTextureImage(mTarget->ResultColor(), 0, GL_RGBA, GL_FLOAT, px.size() * sizeof(Float_t), px.data());
    for (size_t i = 0; i < px.size(); i += 4)
    {
      const Float_t m = std::max({ px[i], px[i + 1], px[i + 2] });
      max = std::max<Double_t>(max, m);
      if (m > 1) ++over;
    }
  }
  // Finds the box of the overlay target's pixels with alpha, for a test to compare with mOverlayBox.
  Int_t a[4] = { 0, 0, 0, 0 };
  if (in_target && mOverlayBox[2] > mOverlayBox[0])
  {
    const Int_t tw = mOverlayTarget->GetW(), th = mOverlayTarget->GetH();
    std::vector<UChar_t> alpha((size_t) tw * th);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTextureImage(mOverlayTarget->ResultColor(), 0, GL_ALPHA, GL_UNSIGNED_BYTE, alpha.size(), alpha.data());
    Int_t x0 = tw, y0 = th, x1 = -1, y1 = -1;
    for (Int_t y = 0; y < th; ++y)
    {
      for (Int_t x = 0; x < tw; ++x)
      {
        if ( ! alpha[(size_t) y * tw + x]) continue;
        x0 = std::min(x0, x); x1 = std::max(x1, x);
        y0 = std::min(y0, y); y1 = std::max(y1, y);
      }
    }
    if (x1 >= 0)
    {
      a[0] = x0; a[1] = y0; a[2] = x1 + 1; a[3] = y1 + 1;
    }
  }
  // Lists the pairs of the overlay's elements whose boxes overlap, each by its two keys.
  Int_t   n_overlaps = 0;
  TString overlaps;
  for (size_t i = 0; i < mOverlayElements.size(); ++i)
  {
    for (size_t j = i + 1; j < mOverlayElements.size(); ++j)
    {
      const OverlayElement &p = mOverlayElements[i], &q = mOverlayElements[j];
      if (std::min(p.fBox[2], q.fBox[2]) <= std::max(p.fBox[0], q.fBox[0]) ||
          std::min(p.fBox[3], q.fBox[3]) <= std::max(p.fBox[1], q.fBox[1]))
        continue;
      ++n_overlaps;
      overlaps += TString::Format(" %u:%ld/%u:%ld", (unsigned) p.fLensID, (long) p.fUserData, (unsigned) q.fLensID,
                                  (long) q.fUserData);
    }
  }
  GLRnrDriver::PutWindowReadResult(
    TString::Format("size %d %d target %d %d %d samples %d float %d made %llu contexts %d errors %d max %.4f over %lld "
                    "alpha %d %d %d %d extents %d %d %d %d elements %d overlaps %d%s\n",
                    w(), h(), in_target, in_target ? mTarget->GetW() : 0, in_target ? mTarget->GetH() : 0,
                    in_target ? mTarget->GetSamples() : 1, in_target && mTarget->GetFormat() == GL_RGBA16F,
                    (unsigned long long) mTarget->FramebuffersMade(), mNewContexts, mErrorsBefore, max,
                    (long long) over, a[0], a[1], a[2], a[3], mOverlayBox[0], mOverlayBox[1], mOverlayBox[2],
                    mOverlayBox[3], (int) mOverlayElements.size(), n_overlaps, overlaps.Data()));
}

/**************************************************************************/
// The render record
/**************************************************************************/
// A file name in PupilInfo::RnrRecordFile starts a record. The driver's scribe takes down each render and hands the
// frames to the record's writer, whose thread writes them to an RNTuple. draw() ends a frame of the record; during a
// headset session PupilXr::frame does.

void Pupil::record_file(const TString& file)
{
  if (file == mRecordFile) return;
  record_close(true);
  mRecordFile = file;
  if ( ! file.IsNull()) RnrRecord::StartWriter(*mDriver, file, mInfo->GetName());
}

void Pupil::record_close(bool gl)
{
  if ( ! mDriver->GetScribe()) return;
  // The GPU times are read in this window's context, unless the window is hidden or its context is new and lost the
  // queries.
  gl = gl && shown();
  if (gl) make_current();
  mDriver->StopScribe(gl && context_valid());
}

/**************************************************************************/

void Pupil::PickMenu(int xpick, int ypick, bool rnr_self, bool rnr_overlay)
{
  // Perform picking via PickLenses() and construct context menu for
  // intersected lenses.

  std::list<pick_lens_data> gdl;
  Int_t n = PickLenses(gdl, true, true, xpick, ypick, rnr_self, rnr_overlay);

  if (n > 0)
  {
    Fl_Menu_Button menu(Fl::event_x(), Fl::event_y(), 0, 0, 0);
    menu.textsize(mShell->cell_fontsize());
    FTW_Shell::mir_call_data_list mcdl;

    int loc = 1;
    for (std::list<pick_lens_data>::iterator gdi = gdl.begin();
         gdi != gdl.end(); ++gdi)
    {
      if (mInfo->GetPickDisp() != 0)
      {
        Float_t z_near = mInfo->GetNearClip();
        Float_t z_far  = mInfo->GetFarClip();
        Float_t zdist = z_near*z_far/(z_far - gdi->z/2*(z_far - z_near));
        if (mInfo->GetPickDisp() == 1)
          gdi->name = GForm("%2d. (%6.3f)  %s/",  loc, zdist, gdi->name.Data());
        else
          gdi->name = GForm("%2d. (%6.3f%%)  %s/", loc, 100*(zdist/z_far), gdi->name.Data());
      }
      else
      {
        gdi->name = GForm("%2d. %s/", loc, gdi->name.Data());
      }

      fill_pick_menu(gdi->name_stack, gdi->name_stack.begin(), gdi->img,
                     menu, mcdl, gdi->name);
      mShell->FillLensMenu(gdi->img, menu, mcdl, gdi->name);
      mShell->FillShellVarsMenu(gdi->img, menu, mcdl, gdi->name);

      // iterate through the list of parents
      menu.add(GForm("%sParents", gdi->name.Data()), 0, 0, 0, FL_SUBMENU | FL_MENU_DIVIDER);
      A_Rnr::lNSE_i pe = gdi->name_stack.begin();
      ++pe; // skip top entry
      while (pe != gdi->name_stack.end())
      {
        OS::ZGlassImg *img = pe->fRnr->fImg;
        TString entry(GForm("%sParents/%s/", gdi->name.Data(), img->fLens->GetName()));
        fill_pick_menu(gdi->name_stack, pe, img, menu, mcdl, entry);
        mShell->FillLensMenu(img, menu, mcdl, entry);
        mShell->FillShellVarsMenu(img, menu, mcdl, entry);
        ++pe;
      }

      ++loc;
      if (loc > mInfo->GetPickMaxN()) break;
    }

    menu.popup();
  }
}

/**************************************************************************/
// The window
/**************************************************************************/

void Pupil::label_window(const char* l)
{
  if(l == 0) l = GForm("pupil: %s '%s'", mInfo->GetName(), mInfo->GetTitle());
  FTW_SubShell::label_window(l);
}

/**************************************************************************/
// The frame
/**************************************************************************/
// FLTK calls draw() through flush(), and the PRQN_redraw ray calls it directly. draw() sets up the frame's targets
// and renders through rnr_standard or rnr_stereo, each of which sets the camera and calls Render.

void Pupil::flush()
{
  // Without auto-redraw, redraw rays bring the frames; a draw between them can see lenses mid-change.
  if (bAutoRedraw || bDumpImage || !valid())
    Fl_Gl_Window::flush();
}

void Pupil::draw()
{
  static const Exc_t _eh("Pupil::draw ");

  // --- Before the frame ---
  if(glew_init_needed) {
#ifdef __APPLE__
    // We use GLEW from ROOT which would also try to init GLX -- avoid that.
    // GLenum status = glewContextInit();
    // Not anymore ... but ROOT should stop using GLX ...
    GLenum status = glewInit();
#else
    GLenum status = glewInit();
#endif
    if (status != GLEW_OK)
      std::cout << "glewInit - GLEW initalization failed.\n";
    else
      std::cout << "glewInit - GLEW initalization successful.\n";
    glew_init_needed = false;
  }

  // FLTK's flush calls glDrawBuffer(GL_BACK) before draw(), which fails while a framebuffer object is bound.
  if (GLenum gl_err = glGetError())
  {
    printf("%sGL error before the frame: %s.\n", _eh.Data(), gluErrorString(gl_err));
    ++mErrorsBefore;
  }

  // FLTK turns context_valid() off when it gives the window a new context. A framebuffer object belongs to one
  // context, so in the new one a target's names can mean nothing or another object.
  if ( ! context_valid())
  {
    mTarget->NewContext();
    mOverlayTarget->NewContext();
    mDumpTarget->NewContext();
    if (RnrRecord::Scribe *s = mDriver->GetScribe()) s->NewContext();
    mDriver->QueuePick().DropAll();
    ++mNewContexts;
  }
  const GTime frame_start = GTime::Now();

  if (mCreationThread == 0)
    mCreationThread = GThread::Self();

  // --- The headset ---
  // With GLED_XR set, the first pupil drawn takes the headset.
  static bool s_xr_env = RnrEnvFlag("GLED_XR", false);
  if (s_xr_env)
  {
    s_xr_env        = false;
    bXrStartPending = true;
  }
  if (bXrStartPending && ! mXr)
  {
    mXr = new PupilXr(this);
    if (mXr->Init())
    {
      Fl::add_idle(PupilXr::IdleCallback, mXr);
    }
    else
    {
      delete mXr;
      mXr = 0;
    }
    make_current();
  }
  bXrStartPending = false;

  // During a headset session the window shows a copy of the left eye, or black, unless PupilInfo::XrWindowSource
  // asks for its own camera's view. A redraw that was asked to signal is still signalled: an eventor may wait for it.
  if (mXr && mXr->TakesWindow())
  {
    mXr->DrawWindow(w(), h());
    if (bSignalDumpFinish)
    {
      mInfo->ReceiveDumpFinishedSignal();
      bSignalDumpFinish = false;
    }
    check_driver_redraw();
    return;
  }

  // --- The frame's time and targets ---
  // All renders of this frame, both stereo eyes and every tile, share one time and one head.
  mDriver->SetFrameTime(GTime::Now().ToDouble());

  // Mono frames go through the frame target unless GLED_PUPIL_FRAMEBUFFER=0, and dumps always do. Without the target,
  // as in a context without GL 4.5, everything goes to the window.
  const bool   frames = bFrameTarget && ! bStereo;
  const GLenum format = frames && mInfo->GetColorRange() == PupilInfo::CR_Float ? GL_RGBA16F : GL_RGBA8;
  const GLenum rgba8  = GL_RGBA8;
  bool         target = false;
  if (frames || bDumpImage)
  {
    // A pupil that draws its frames into the window dumps in RGBA8 with one sample, as the window has one.
    const Int_t             samples = frames ? mInfo->GetSamples() : 1;
    GLFrameTarget::Status_e status  = mTarget->Setup(w(), h(), samples, &format, 1);
    if (status == GLFrameTarget::S_Ok && frames) status = mOverlayTarget->Setup(w(), h(), 1, &rgba8, 1);
    target = status == GLFrameTarget::S_Ok;
    static bool s_said = false;
    if ( ! target && ! s_said)
    {
      printf("%sthe frame target is %s; the pupils draw into their windows.\n", _eh.Data(),
             GLFrameTarget::StatusName(status));
      s_said = true;
    }
  }
  // The overlay has a target of its own when the frames go through the frame target; otherwise it draws in place.
  if (target) mDriver->SetRenderTargets({ mTarget, frames ? mOverlayTarget : nullptr });
  // Renders into the frame target and the overlay's and resolves the frame's samples, or renders into the window.
  auto render = [&](bool fake_overlay, Int_t n_tiles, Int_t xi, Int_t yi) -> GTime
  {
    if ( ! mDriver->BindRenderTarget(0)) glBindFramebuffer(GL_FRAMEBUFFER, 0);
    GTime t = rnr_standard(fake_overlay, n_tiles, xi, yi);
    if (target) mTarget->Resolve();
    return t;
  };
  // A dump reads the composite that the full-window passes draw into mDumpTarget, or the frame target alone when
  // mDumpTarget cannot be made.
  auto dump_fb = [&]() -> GLuint
  {
    if ( ! target) return 0;
    if (mDumpTarget->Setup(w(), h(), 1, &rgba8, 1, false) != GLFrameTarget::S_Ok) return mTarget->ResultFramebuffer();
    mDumpTarget->Bind();
    mDriver->CompositeRenderTargets(w(), h());
    return mDumpTarget->Framebuffer();
  };
  auto copy_to_window = [&]()
  {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    mDriver->CompositeRenderTargets(w(), h());
  };

  // --- The frame, as a dump, through the frame target, in stereo or into the window ---
  const bool dump = bDumpImage;
  if (bDumpImage)
  {
    // A dump of one tile has the fake overlay when PupilInfo asks for it; otherwise it is drawn after the dump.
    bool  fake = false;
    GTime rnr_time;
    if (mImgNTiles > 1)
    {
      for (Int_t xi=0; xi<mImgNTiles; ++xi)
      {
        for (Int_t yi=0; yi<mImgNTiles; ++yi)
        {
          rnr_time = render(false, mImgNTiles, xi, yi);
          TString fname(GForm("%s-%d-%d.tga", mImageName.Data(), yi, xi));
          dump_image(fname, dump_fb());
        }
      }
      printf("Merge with: montage -tile %dx%d -geometry %dx%d %s-* %s.png\n",
             mImgNTiles, mImgNTiles, w(), h(), mImageName.Data(), mImageName.Data());
    }
    else
    {
      fake     = mInfo->bRnrFakeOverlayInCapture;
      rnr_time = render(fake, 1, 0, 0);
      dump_image(mImageName + ".tga", dump_fb());
    }
    // With frames in the target, the window shows the dump, or the last tile of a tiled dump. A fake overlay that the
    // dump left out is drawn into the overlay's target first, when the pupil has one.
    if (target && (frames || bCopyToScreen))
    {
      if ( ! fake && frames) rnr_fake_overlay(rnr_time);
      copy_to_window();
    }
    bCopyToScreen = false;
    bDumpImage    = false;
  }
  else if (frames && target)
  {
    render(true, 1, 0, 0);
    copy_to_window();
  }
  else if (bStereo)
  {
    rnr_stereo(true);
  }
  else
  {
    rnr_standard(true);
  }
  // --- After the frame ---
  mDriver->SetRenderTargets({});
  // FLTK's flush calls glDrawBuffer(GL_BACK) on whatever is bound, so draw() must return with framebuffer 0 bound.
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  // The read waits for a frame that is not a dump, as without the frame target a dump does not draw the window.
  if ( ! dump) serve_window_read(frames && target);

  if (bSignalDumpFinish)
  {
    mInfo->ReceiveDumpFinishedSignal();
    bSignalDumpFinish = false;
  }

  // Released, so that a headset's renders never see this frame's head and time.
  mDriver->ReleaseFrame();
  // During a headset session the frames are PupilXr's. The picks served below belong to the next frame, as those
  // made in handle() do.
  if (RnrRecord::Scribe *s = mDriver->GetScribe(); s && ! mXr) s->EndFrame(frame_start);
  serve_pick_request();
  serve_queue_picks();
  check_driver_redraw();
}

/**************************************************************************/

GTime Pupil::rnr_standard(bool rnr_overlay_p, Int_t n_tiles, Int_t x_i, Int_t y_i)
{
  static const Exc_t _eh("Pupil::rnr_standard ");

  glViewport(0, 0, w(), h());
  mDriver->SetProjBase(HTransD());
  SetProjection(n_tiles, x_i, y_i);

  try
  {
    SetAbsRelCamera();
    SetCameraView();
    mDriver->SetFrameHead(mCamAbsTrans.ArrT());
  }
  catch(Exc_t& exc) {
    std::cerr << _eh << "exception during camera setup: " << exc << std::endl;
  }
  mDriver->SetCamera(mRnrCamera);

  rnr_default_init();

  GTime start_time(GTime::I_Now);
  Render();
  GTime stop_time(GTime::I_Now);

  GTime rnr_time = stop_time - start_time;
  if (rnr_overlay_p)
    rnr_fake_overlay(rnr_time);
  return rnr_time;
}

void Pupil::rnr_stereo(bool rnr_overlay_p)
{
  static const Exc_t _eh("Pupil::rnr_stereo ");

  glViewport(0, 0, w(), h());
  mDriver->SetProjBase(HTransD());
  SetProjection();

  try
  {
    SetAbsRelCamera();
    SetCameraView();
    // The camera lies between the two eyes, so it is the head for both.
    mDriver->SetFrameHead(mCamAbsTrans.ArrT());
  }
  catch(Exc_t& exc) {
    std::cerr << _eh << "exception during camera setup: " << exc << std::endl;
  }

  Double_t zero_p_dist   = mFNear + mInfo->GetStereoZeroParallax() * (mFFar - mFNear);
  Double_t x_len_zero_p  = (mFRgt - mFLft) * zero_p_dist / mFNear;
  Double_t stereo_offset = 0.035 * x_len_zero_p * mInfo->GetStereoEyeOffsetFac();
  Double_t frustum_asym  = stereo_offset * mFNear / zero_p_dist * mInfo->GetStereoFrustumAsymFac();

  GTime start_time(GTime::I_Now);

  const Double_t *left_vec = mCamAbsTrans.ArrY();

  // --- Left ---

  glDrawBuffer(GL_BACK_LEFT);

  RnrCamera eye = mRnrCamera;
  eye.fView.Move3LF(stereo_offset*left_vec[0], stereo_offset*left_vec[1], stereo_offset*left_vec[2]);
  eye.fFrustum = { mFLft + frustum_asym, mFRgt + frustum_asym, mFBot, mFTop, mFNear, mFFar, false };
  mDriver->SetCamera(eye);

  rnr_default_init();
  Render();

  // --- Right ---

  glDrawBuffer(GL_BACK_RIGHT);

  eye = mRnrCamera;
  eye.fView.Move3LF(-stereo_offset*left_vec[0], -stereo_offset*left_vec[1], -stereo_offset*left_vec[2]);
  eye.fFrustum = { mFLft - frustum_asym, mFRgt - frustum_asym, mFBot, mFTop, mFNear, mFFar, false };
  mDriver->SetCamera(eye);

  rnr_default_init();
  Render();

  // --- End stuff

  GTime stop_time(GTime::I_Now);

  if (rnr_overlay_p)
  {
    GTime rnr_time = stop_time - start_time;

    glDrawBuffer(GL_BACK_LEFT);
    rnr_fake_overlay(rnr_time);

    glDrawBuffer(GL_BACK_RIGHT);
    rnr_fake_overlay(rnr_time);
  }
}

void Pupil::rnr_default_init(bool clear)
{
  static const GLfloat mat_diffuse[]   = { 1.0, 1.0, 1.0, 1.0 };
  static const GLfloat mat_specular[]  = { 0.2, 0.2, 0.2, 1.0 };
  static const GLfloat mat_shininess[] = { 60.0 };

  { // clear
    const ZColor& c = mInfo->RefClearColor();
    glClearColor(c.r(), c.g(), c.b(), c.a());
    glDepthMask(GL_TRUE);
    if (clear) glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  }

  // Should move this shit somewhere ... and hope other shit cleans up ... naaah
  // i think i would better leave it here a bit longer
  glEnable(GL_DEPTH_TEST);
  glEnable(GL_LIGHTING);

  // The default light, at infinity along the global +z as the view is loaded, with GL's defaults but the ambient; the
  // first lamp's GetLamp takes its slot. Every value is set, as a lamp that held the slot before leaves its own.
  const RnrLamp lamp { .fAmbient = { 0.1, 0.1, 0.1, 1 }, .fDiffuse = { 1, 1, 1, 1 }, .fSpecular = { 1, 1, 1, 1 },
                       .fPos = { 0, 0, 10, 0 }, .fSpotDir = { 0, 0, -1 }, .fSpotCutOff = 180, .fAtten = { 1, 0, 0 } };
  const GLenum  L = GL_LIGHT0 + mDriver->GetLamp(0, lamp);
  glLightfv(L, GL_POSITION, lamp.fPos);
  glLightfv(L, GL_AMBIENT,  lamp.fAmbient);
  glLightfv(L, GL_DIFFUSE,  lamp.fDiffuse);
  glLightfv(L, GL_SPECULAR, lamp.fSpecular);
  glLightfv(L, GL_SPOT_DIRECTION, lamp.fSpotDir);
  glLightf(L, GL_SPOT_CUTOFF,    lamp.fSpotCutOff);
  glLightf(L, GL_SPOT_EXPONENT,  lamp.fSpotExp);
  glLightf(L, GL_CONSTANT_ATTENUATION,  lamp.fAtten[0]);
  glLightf(L, GL_LINEAR_ATTENUATION,    lamp.fAtten[1]);
  glLightf(L, GL_QUADRATIC_ATTENUATION, lamp.fAtten[2]);
  glEnable(L);

  glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, mat_diffuse);
  glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, mat_specular);
  glMaterialfv(GL_FRONT_AND_BACK, GL_SHININESS, mat_shininess);

  glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
  glEnable(GL_COLOR_MATERIAL);

  glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, mInfo->GetLiMo2Side());
  glPolygonMode(GL_FRONT, (GLenum)mInfo->GetFrontMode());
  glPolygonMode(GL_BACK,  (GLenum)mInfo->GetBackMode());

  glPointSize(1);
  glLineWidth(1);

  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glBlendEquation(GL_FUNC_ADD);
  if(mInfo->GetBlend()) {
    glEnable(GL_BLEND);
  } else {
    glDisable(GL_BLEND);
  }
  glDisable(GL_FOG);
}

void Pupil::rnr_fake_overlay(GTime& rnr_time)
{
  // Overlay simulation ... couldn't get draw_overlay working
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_LIGHTING);
  glDisable(GL_COLOR_MATERIAL);

  PupilInfo_GL_Rnr::FakeOverlay fo;
  fo.fCross = mInfo->GetCHSize();
  if (bMPIn && mInfo->GetMPSize() > 0)
  {
    fo.fPointer  = mInfo->GetMPSize();
    fo.fPointerX = mMPX;
    fo.fPointerY = h() - mMPY;
  }
  fo.fTextColor = ZColor(1,1,1) - mInfo->RefClearColor();
  if (mInfo->GetShowRPS())
    fo.fRows.push_back({ GForm("%.1frps", TMath::Min(1/rnr_time.ToDouble(), 999.9)), 2, 0 });
  if (mInfo->GetShowView())
  {
    TString text1, text2;
    fake_overlay_view_text(text1, text2);
    fo.fRows.push_back({ text1, -2, 0 });
    fo.fRows.push_back({ text2, -2, 1 });
  }
  // With nothing to show it leaves the overlay's target alone, so a frame without an overlay skips its composite.
  if (fo.fCross <= 0 && fo.fPointer <= 0 && fo.fRows.empty()) return;

  // Submits the fake overlay into the overlay's target in an uncounted render of its own when the pupil has that
  // target and the renderables are on. It draws the old way otherwise, and when that render does not take it.
  if (mDriver->BindRenderTarget(1) && mDriver->RenderablesOn())
  {
    PupilInfo_GL_Rnr* pupil_rnr = dynamic_cast<PupilInfo_GL_Rnr*>(mDriver->GetRnr(fImg));
    mDriver->SetSceneRender(false);
    mDriver->SetCountedRender(false);
    mDriver->BeginRender();
    const bool taken = pupil_rnr->FabricateFakeOverlay(mDriver, fo);
    mDriver->EndRender();
    if (taken) return;
  }

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();

  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();
  float aspect = (float)w()/h();
  glScalef(1, aspect, 1);

  GLfloat ch_size = mInfo->GetCHSize();
  if(ch_size > 0) {
    glLineWidth(1);
    glColor3f(1,0,0);
    glBegin(GL_LINES); {
      glVertex2f(ch_size, 0);    glVertex2f(ch_size/3,0);
      glVertex2f(-ch_size/3, 0); glVertex2f(-ch_size,0);
      glVertex2f(0, ch_size);    glVertex2f(0,ch_size/3);
      glVertex2f(0, -ch_size/3); glVertex2f(0,-ch_size);
    } glEnd();
  }

  GLfloat mp_size = mInfo->GetMPSize();
  if(bMPIn && mp_size > 0) {
    glColor3f(0, 0.5, 0.8);
    glPushMatrix();
    glTranslatef(2.0*mMPX/w() - 1, (1 - 2.0*mMPY/h())/aspect, 0);
    glBegin(GL_LINE_LOOP);
    glVertex2f(0, 0);
    glVertex2f(0.7*mp_size ,-mp_size);
    glVertex2f(mp_size, -mp_size);
    glVertex2f(mp_size, -0.7*mp_size);
    glEnd();
    glPopMatrix();
  }

  if(mInfo->GetShowRPS() == true) {
    const TString text(GForm("%.1frps", TMath::Min(1/rnr_time.ToDouble(), 999.9)));
    ZColor col = ZColor(1,1,1) - mInfo->RefClearColor();
    GLTextNS::RnrTextAt(mDriver, text, 2, 0, 1e-3, &col, 0);
  }
  if(mInfo->GetShowView() == true) {
    TString text1, text2;
    fake_overlay_view_text(text1, text2);

    ZColor col = ZColor(1,1,1) - mInfo->RefClearColor();
    GLTextNS::RnrTextAt(mDriver, text1, -2, 0, 1e-3, &col, 0);
    GLTextNS::RnrTextAt(mDriver, text2, -2, 1, 1e-3, &col, 0);
  }

  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
}

void Pupil::fake_overlay_view_text(TString& text1, TString& text2)
{
  const char* base = "<null>";
  if(mInfo->GetCameraBase()) base = mInfo->GetCameraBase()->GetName();
  const char *mode, *zstr; float zval;
  if(mInfo->GetProjMode() == PupilInfo::P_Perspective) {
    mode = "persp"; zstr = "zfov"; zval = mInfo->GetZFov();
  } else {
    mode = "orto"; zstr = "zsize"; zval = mInfo->GetZSize();
  }
  HTransD& z( mCamAbsTrans );
  int omw = int(mInfo->GetMoveOM()) - 2;
  omw = (omw < 0) ? -omw : 0;

  text1 = GForm("mode='%s' %s=%.2f clip=(%.3f,%.3f)",
                mode, zstr, zval,
                mInfo->GetNearClip(), mInfo->GetFarClip());
  text2 = GForm("base='%1$s' pos=(%2$.*5$f,%3$.*5$f,%4$.*5$f)",
                base, z(1,4), z(2,4), z(3,4), omw);
}

/**************************************************************************/
// Events
/**************************************************************************/
// handle() gets FLTK's events, and deliver_rnr_event passes each to PupilInfo's renderer, the overlay and the event
// handler in turn, until one takes it. The driver keeps the overlay's element below the mouse and the pushed one.

void Pupil::setup_rnr_event(int ev, A_Rnr::Fl_Event& e)
{
  e.fEvent   = ev;

  e.fState   = Fl::event_state();
  e.fKey     = Fl::event_key();
  e.fButton  = Fl::event_button();
  e.fButtons = Fl::event_buttons();
  e.fClicks  = Fl::event_clicks();
  e.fIsClick = Fl::event_is_click();
  e.fX       = Fl::event_x();
  e.fY       = Fl::event_y();
  e.fDX      = Fl::event_dx();
  e.fDY      = Fl::event_dy();
  e.fText    = TString(Fl::event_text(), Fl::event_length());

  e.fIsKey   = (ev == FL_KEYDOWN || ev == FL_KEYUP);

  e.fIsMouse = (ev == FL_ENTER || ev == FL_MOVE || ev == FL_LEAVE ||
                ev == FL_PUSH  || ev == FL_DRAG || ev == FL_RELEASE ||
                ev == FL_MOUSEWHEEL);

  e.fIsOverlay  = false;
  e.fCurrentNSE = e.fNameStack.end();
  e.fZMin = e.fZMax = 0;
  e.fPickHitPoint.Zero();
  e.fHasPickHitPoint = false;
}

int Pupil::overlay_pick(A_Rnr::Fl_Event& e)
{
  Int_t n = PickTopNameStack(e.fNameStack, e.fZMin, e.fZMax, e.fX, e.fY, false, true);
  e.fHasPickHitPoint = n > 0 && mDriver->HitPoint(e.fPickHitPoint);
  if (n > 0)
  {
    e.fCurrentNSE    = e.fNameStack.begin();
    e.fNameStackSize = n;
  }
  else
  {
    e.fCurrentNSE    = e.fNameStack.end();
    e.fNameStackSize = 0;
  }
  return n;
}

int Pupil::overlay_pick_and_deliver(A_Rnr::Fl_Event& e)
{
  Int_t n = overlay_pick(e);
  if (n > 0)
  {
    while (e.fCurrentNSE != e.fNameStack.end())
    {
      if (e.fCurrentNSE->fRnr->Handle(mDriver, e))
        return 1;
      ++e.fCurrentNSE;
    }
  }
  return 0;
}

int Pupil::handle_overlay(A_Rnr::Fl_Event& e)
{
  // The element below the mouse and the one pushed are kept by the driver, per pupil, by their lenses' IDs.
  int ev = e.fEvent;

  if (ev == FL_ENTER)
  {
    if (overlay_pick_and_deliver(e))
    {
      mDriver->SetBelowMouse(*e.fCurrentNSE);
    }
    // handle() will always return 1 on FL_ENTER to keep getting move events.
    // We return 0 so that event-handler can get it, too.
    return 0;
  }
  else if (ev == FL_LEAVE)
  {
    if (A_Rnr *below_mouse = mDriver->BelowMouseRnr())
    {
      below_mouse->Handle(mDriver, e);
    }
    mDriver->ClearBelowMouse();
    // handle() will always return 1 on FL_LEAVE.
    // We return 0 so that event-handler can get it, too.
    return 0;
  }
  else if (ev == FL_MOVE)
  {
    A_Rnr* below_mouse = mDriver->BelowMouseRnr();
    if (overlay_pick(e) > 0)
    {
      // Simulate ENTER / LEAVE events.
      e.fEvent = FL_ENTER;
      e.fCurrentNSE = e.fNameStack.begin();
      while (e.fCurrentNSE != e.fNameStack.end() && ! mDriver->IsBelowMouse(*e.fCurrentNSE))
      {
        if (e.fCurrentNSE->fRnr->Handle(mDriver, e))
        {
          const A_Rnr::NSE_t entered = *e.fCurrentNSE;
          if (below_mouse)
          {
            e.fEvent = FL_LEAVE;
            below_mouse->Handle(mDriver, e);
          }
          mDriver->SetBelowMouse(entered);
          return 1;
        }
        ++e.fCurrentNSE;
      }
      // Deliver MOVE
      e.fEvent = FL_MOVE;
      if (below_mouse)
      {
        return below_mouse->Handle(mDriver, e);
      }
    }
    else
    {
      mDriver->ClearBelowMouse();
      if (below_mouse)
      {
        e.fEvent = FL_LEAVE;
        below_mouse->Handle(mDriver, e);
        return 1;
      }
    }
    return 0;
  }
  else if (ev == FL_PUSH || ev == FL_RELEASE || ev == FL_DRAG)
  {
    if (mDriver->HasPushed())
    {
      // The pushed element gets the event, with fCurrentNSE at its entry in the pick or at the end when not picked.
      A_Rnr* pushed = mDriver->PushedRnr();
      overlay_pick(e);
      e.fCurrentNSE = std::find_if(e.fNameStack.begin(), e.fNameStack.end(),
                                   [this](const A_Rnr::NSE_t& x) { return mDriver->IsPushed(x); });
      if (pushed) pushed->Handle(mDriver, e);
      if (ev == FL_RELEASE) // as in fltk; would prefer "&& e.fButtons == 0"
      {
        mDriver->ClearPushed();
      }
      return 1;
    }
    else
    {
      if (ev == FL_PUSH)
      {
        if (overlay_pick_and_deliver(e))
        {
          mDriver->SetPushed(*e.fCurrentNSE);
          return 1;
        }
      }
    }
  }
  else if (ev == FL_MOUSEWHEEL || ev == FL_KEYDOWN || ev == FL_KEYUP)
  {
    if (A_Rnr *below_mouse = mDriver->BelowMouseRnr())
      return below_mouse->Handle(mDriver, e);
  }

  return 0;
}

int Pupil::handle(int ev)
{
  static const Exc_t _eh("Pupil::handle ");

  int x = Fl::event_x(); int y = Fl::event_y();
  // printf("PupilEvent %d (%d, %d)\n", ev, x, y);

  // The checks up to make_current() track the pointer, the focus and the keys held, and filter the events. An event
  // that one of them returns on reaches no renderer.
  if (ev == FL_ENTER)
  {
    // Button events also cause enter/leave due to pointer grab (at least on X)
#if !defined(__APPLE__) and !defined(WIN32)
    if (fl_xevent->xcrossing.mode != 0)
      return 1;
#endif
    mMPX = x; mMPY = y;
    bMPIn = true;
  }
  if (ev == FL_LEAVE)
  {
    // Button events also cause enter/leave due to pointer grab (at least on X)
#if !defined(__APPLE__) and !defined(WIN32)
    if (fl_xevent->xcrossing.mode != 0)
      return 1;
#endif
    bMPIn = false;
  }
  if (ev == FL_MOVE && mInfo->mMPSize > 0)
  {
    mMPX = x; mMPY = y;
    redraw();
  }

  // Check for Ctrl-` -- toggle external event handler.
  if (ev == FL_KEYBOARD && Fl::event_key() == '`' && Fl::event_state(FL_CTRL) &&
     mInfo->bAllowHandlerSwitchInPupil)
  {
    bUseEventHandler = !bUseEventHandler;
    return 1;
  }

  if (ev == FL_HIDE || ev == FL_SHOW)
  {
    return Fl_Gl_Window::handle(ev);
  }

  // Take keyboard focus, also on click, so that keys come as FL_KEYDOWN / FL_KEYUP.
  if (ev == FL_FOCUS)
  {
    return 1;
  }
  if (ev == FL_PUSH && Fl::focus() != this)
  {
    take_focus();
  }

  // A window that does not show its own camera's view ignores the mouse, whose picks would not match the picture.
  if (mXr && mXr->TakesWindow() &&
      (ev == FL_PUSH || ev == FL_RELEASE || ev == FL_DRAG || ev == FL_MOVE || ev == FL_MOUSEWHEEL))
  {
    return 1;
  }

  // One key-down and one key-up per key press; drop autorepeat key-downs.
  if (ev == FL_KEYDOWN && ! mKeysDown.insert(Fl::event_key()).second)
  {
    return 1;
  }
  if (ev == FL_KEYUP && mKeysDown.erase(Fl::event_key()) == 0)
  {
    return 1;
  }

  // Maybe should check for something else?
  if (!valid())
  {
    return 1;
  }

  // It can happen that we get called from another thread as ~Fl_Widget()
  // calls fl_throw_focus() which in turn calls handle() on current widget.
  // This seems utterly wrong.
  if (GThread::Self() != mCreationThread)
  {
    // printf("%scalled from *another* thread:\n", _eh.Data());
    // printf("  creation='%s' calling='%s'.\n", mCreationThread->GetName(), GThread::Self()->GetName());
    return 0;
  }

  make_current();

  if (ev == FL_UNFOCUS)
  {
    release_keys();
    return 1;
  }

  // The renderers get the event before the pupil's own controls do.
  A_Rnr::Fl_Event e;
  setup_rnr_event(ev, e);
  if (deliver_rnr_event(e))
  {
    return 1;
  }

  if (ev == FL_ENTER || ev == FL_LEAVE)
  {
    return 1;
  }

  if (ev == FL_SHORTCUT && Fl::event_key() == FL_Escape && parent() == 0)
  {
    iconize();
    return 1;
  }

  // The events that no renderer took drive the pupil's own controls: the camera, the zoom, the pick menu and the keys.
  switch(ev)
  {
    case FL_PUSH:
    {
      mMouseX = x; mMouseY = y; // reset the drag location

      // Raise on click.
      if(Fl::event_button() == 1) {
        show();
      }

      if(Fl::event_button() == 1 && Fl::event_clicks() == 1) {
        Fl::event_clicks(0);
        OS::ZGlassImg* img = PickTopLens(mMouseX, mMouseY);
        if(img) {
          int x = Fl::event_x_root() + mInfo->GetPopupDx();
          int y = Fl::event_y_root() + mInfo->GetPopupDy();
          mShell->SpawnMTW_View(img, true, true,
                                x, y, mInfo->GetPopupFx(), mInfo->GetPopupFy());
        }
      }

      if(Fl::event_button() == 3) {
        PickMenu(mMouseX, mMouseY);
      }

      return 1;
    }

    case FL_DRAG:
    {
      bool chg = 0;
      int dx = x - mMouseX, dy = y - mMouseY;
      mMPX += dx; mMPY += dy;
      // Invert dx/dy from "screen" to "camera" coordinates.
      dx = -dx; dy = -dy;
      mMouseX = x; mMouseY = y;
      Float_t move_fac = mInfo->GetMSMoveFac() *
        TMath::Power(10, mInfo->GetMoveOM());
      Float_t rot_fac  = mInfo->GetMSRotFac() * TMath::TwoPi() / 1000;
      if(Fl::event_state(FL_BUTTON1)) {
        double Dy = dy*move_fac*TMath::Power(abs(dy), mInfo->GetAccelExp());
        if(Dy != 0) {
          chg = 1;
          if(!Fl::event_state(FL_CTRL)) {
            mCamera->MoveLF(1, Dy);
          } else {
            mCamera->MoveLF(3, Dy);
          }
        }
        double Dx = dx*move_fac*TMath::Power(abs(dx), mInfo->GetAccelExp());
        if(Dx != 0) {
          chg = 1;
          mCamera->MoveLF(2, Dx);
        }
      }

      if(Fl::event_state(FL_BUTTON2) && dy!=0) {
        if(!Fl::event_state(FL_CTRL)) {
          mCamera->RotateLF(1,3,dy*rot_fac);
        } else {
          mCamera->RotateLF(1,3,-dy*rot_fac);
        }
        chg=1;
      }
      if(Fl::event_state(FL_BUTTON2) && dx!=0) {
        if(!Fl::event_state(FL_CTRL)) {
          mCamera->RotateLF(1, 2, dx*rot_fac);
        } else {
          mCamera->RotateLF(2, 3, -dx*rot_fac);
        }
        chg=1;
      }
      if(chg) redraw();
      return 1;
    }

    case FL_MOUSEWHEEL:
    {
      if(Fl::event_dy() != 0) {
        Float_t delta = -Fl::event_dy();
        Float_t fac = mInfo->GetZoomFac();
        if(fac != 1) {
          if(Fl::event_state(FL_CTRL))       fac = TMath::Power(fac, 0.25);
          else if(Fl::event_state(FL_SHIFT)) fac = TMath::Power(fac, 4);
          std::unique_ptr<ZMIR> mir( mInfo->S_ZoomFac(TMath::Power(fac, delta)) );
          mShell->Send(*mir);
        } else {
          if(Fl::event_state(FL_CTRL))       delta *= 0.2;
          else if(Fl::event_state(FL_SHIFT)) delta *= 5;
          std::unique_ptr<ZMIR> mir( mInfo->S_Zoom(delta) );
          mShell->Send(*mir);
        }
      }
      return 1;
    }

    case FL_KEYBOARD:
    {
      switch(Fl::event_key())
      {
        case FL_Home:
        {
          bool smooth = Fl::event_state(FL_SHIFT);
          std::unique_ptr<ZMIR> mir( mInfo->S_Home(smooth) );
          mShell->Send(*mir);
          return 1;
        }
        case FL_Tab:
        {
          bShowOverlay = !bShowOverlay; redraw();
          return 1;
        }
        case 'f':
        case FL_F+12:
        {
          Fl_Group* fsg = this;
          while(fsg->parent()) fsg = fsg->parent();
          if(fsg->type() >= FL_WINDOW) {
            Fl_Window* fsw = (Fl_Window*)fsg;
            FullScreen(fsw);
            fsw->redraw();
          }
          return 1;
        }
        case FL_F+1:
        {
          mShell->SpawnMTW_View(fImg, true, true);
          return 1;
        }
        case FL_F+2:
        {
          if(mCameraView == 0) {
            FTW_Window* w = new FTW_Window(0,0);
            MTW_ClassView* cv = new MTW_ClassView(mCamera, mShell);
            mCameraView = cv;
            w->end();
            cv->BuildVerticalView();
            mShell->adopt_window(w);
            mCamera->register_ray_absorber(&mCameraCB);
          }
          mCameraView->GetWindow()->show();
          return 1;
        }
      } // end switch(Fl::event_key())

      return 1;
    } // case FL_KEYBOARD

  } // switch(ev)

  return 0;
}

int Pupil::deliver_rnr_event(A_Rnr::Fl_Event& e, bool to_overlay)
{
  // Delivers the event to the renderers: PupilInfo, overlay, event handler.

  static const Exc_t _eh("Pupil::deliver_rnr_event ");

  const int ev = e.fEvent;

  mDriver->PreEventHandling(e);

  // Call handle in PupilInfo_GL_Rnr ... this should mostly return 0
  // but can process some keyboard shortcuts.
  // It also copies some variables to the other side.
  {
    if (mDriver->GetRnr(fImg)->Handle(mDriver, e))
      return 1;
  }

  if (to_overlay && mOverlayImg && bShowOverlay)
  {
    try
    {
      e.fIsOverlay = true;
      if (handle_overlay(e))
      {
        check_driver_redraw();
        return 1;
      }
      // Restore event-type - handle_overlay() can change MOVE to ENTER/LEAVE.
      e.fEvent     = ev;
      e.fIsOverlay = false;
    }
    catch (Exc_t &exc)
    {
      printf("%sexception in handle_overlay: '%s'.\n", _eh.Data(), exc.Data());
      return 1;
    }
  }

  if (mEventHandlerImg && bUseEventHandler)
  {
    if (mDriver->GetRnr(*mEventHandlerImg)->Handle(mDriver, e))
      return 1;
  }

  return 0;
}

void Pupil::release_keys()
{
  // Sends key-ups for the keys still down when the focus goes elsewhere.

  std::set<int> keys;
  keys.swap(mKeysDown);
  for (int k : keys)
  {
    A_Rnr::Fl_Event e;
    setup_rnr_event(FL_KEYUP, e);
    e.fKey  = k;
    e.fText = "";
    deliver_rnr_event(e);
  }
}

/**************************************************************************/
// Image dumps
/**************************************************************************/
// dump_image writes a framebuffer as a TGA file, for PupilInfo's image dumps and for the test hook RequestWindowRead.

void Pupil::dump_image(const TString& fname, GLuint fb)
{
  static const Exc_t _eh("Pupil::dump_image ");

  printf("%sdumping '%s'.\n", _eh.Data(), fname.Data());

  FILE* img = fopen(fname.Data(), "w");
  if(img == 0) {
    printf("%scan't open screenshot file '%s'.\n", _eh.Data(), fname.Data());
    return;
  }

  tga_header header(w(), h());
  header.dump(img);

  unsigned char* xx = new unsigned char[w()*h()*3];
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
  if (fb == 0) glReadBuffer(GL_BACK);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w(), h(), GL_BGR, GL_UNSIGNED_BYTE, xx);
  fwrite(xx, 3, w()*h(), img);
  delete [] xx;

  fclose(img);
}

/**************************************************************************/
// Driver redraw
/**************************************************************************/
// A renderer asks for another frame by setting the driver's redraw flag. With auto-redraw on, a timeout then redraws
// the pupil.

void Pupil::check_driver_redraw()
{
  if(bAutoRedraw && mDriver->GetRedraw()) {
    Fl::add_timeout(0, (Fl_Timeout_Handler)redraw_timeout, this);
  }
}

void Pupil::redraw_timeout(Pupil* pup)
{
  pup->redraw();
}

/**************************************************************************/
// Camera helpers
/**************************************************************************/
// default_distance is how far the pick menu's Jump Towards stops from a lens. camera_stamp_cb refreshes the camera's
// view window when the camera changes, and the smooth home moves the camera home in steps of a timeout.

float Pupil::default_distance()
{
  return mInfo->GetMSMoveFac() * TMath::Power(10, mInfo->GetMoveOM() + 2);
}

void Pupil::camera_stamp_cb::AbsorbRay(Ray& ray)
{
  pupil->mCameraView->UpdateDataWeeds(FID_t(0,0));
  pupil->redraw();
}

/**************************************************************************/

void Pupil::initiate_smooth_camera_home()
{
  GLensReadHolder _rdlck(mInfo);

  smooth_camera_home_data* data = new smooth_camera_home_data;
  data->pupil    = this;
  data->distance = mCamera->ref_trans().GetPos().Mag();
  data->time     = -0.999;
  data->delta_t  = 2.0/(25*mInfo->GetHomeAnimTime());
  Fl::add_timeout(0, (Fl_Timeout_Handler)smooth_camera_home_cb, data);
}

void Pupil::smooth_camera_home_cb(smooth_camera_home_data* data)
{
  static const float fps_25_dt = 0.04;
  Pupil* P = data->pupil;

  GLensReadHolder _rdlck(P->mInfo);

  if(data->time >= 1) {
    P->mCamera->Home(); delete data;
  } else {
    float    t = data->time;
    float  pos = data->distance*(1 - 0.75*((t - t*t*t/3) + 0.666666667));
    HTransD&  T = P->mCamera->ref_trans();
    HVectorD v = T.GetPos();
    Double_t m2 = v.Mag2();
    // printf("t=%f pos=%f dist=%f m2=%lf\n", t, pos, data->distance, m2);
    if(m2 < 1e-5) {
      delete data; P->mCamera->Home();
    } else {
      v *= pos/TMath::Sqrt(m2);
      T.SetPos(v);
      data->time += data->delta_t;
      Fl::repeat_timeout(fps_25_dt, (Fl_Timeout_Handler)smooth_camera_home_cb, data);
    }
  }
  P->redraw();
}
