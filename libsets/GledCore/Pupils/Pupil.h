// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Pupil_H
#define GledCore_Pupil_H

#include <Glasses/ZNode.h>
#include <Glasses/Camera.h>

#include <Eye/OptoStructs.h>
#include <GledView/FTW_Shell.h>
#include <GledView/FTW_SubShell.h>

#include <RnrBase/RnrDriver.h>

#include <GL/glew.h>
#include <FL/Fl_Gl_Window.H>

#include <set>
#include <vector>

namespace gled {

class GTime;
class PupilInfo;
class MTW_ClassView;
class GLFrameTarget;
class PupilXr;


class Pupil : public Fl_Gl_Window,
              public FTW_SubShell,
              public OptoStructs::A_View
{
  // PupilXr runs a headset session on this pupil's GL context and driver. It reads mInfo, mDriver, mRnrCamera,
  // mCamBaseTrans and the overlay's and event handler's members, calls rnr_default_init, and clears mXr when it ends.
  friend class PupilXr;

private:
  static Fl_Gl_Window* gl_ctx_holder;
  static bool          glew_init_needed;

  void _build();
  void _check_auto_redraw();

protected:
  //--------------------------------------------------------------
  // The PupilInfo shown, and the driver that renders it

  PupilInfo*    mInfo;
  Bool_t        bAutoRedraw;

  GLRnrDriver*  mDriver;

  GThread*      mCreationThread;

  //--------------------------------------------------------------
  // The camera
  // mCamera, moved by the mouse, sits on the camera base mCamBase; SetAbsRelCamera combines them into mCamAbsTrans.
  // SetProjection keeps the frustum in the mF values.

  Camera*       mCamera;
  MTW_View*     mCameraView;

  ZNode*        mCamBase;
  HTransD       mCamBaseTrans; // Transformation of camera-base in absolute space
  HTransD       mCamAbsTrans;  // Camera transformation in absolute space

  // The camera the pupil hands the driver: SetProjection sets its frustum, SetCameraView its view.
  RnrCamera     mRnrCamera;

  Bool_t        bStereo;
  Double_t      mFAspect, mFNear, mFFar, mFTop, mFBot, mFLft, mFRgt;

  //--------------------------------------------------------------
  // The lenses that PupilInfo links
  // The overlay lens draws widgets over the scene, and is not the fake overlay that rnr_fake_overlay draws. Tab toggles
  // bShowOverlay, and Ctrl-` bUseEventHandler.

  OptoStructs::ZGlassImgHandle mOverlayImg;
  OptoStructs::ZGlassImgHandle mEventHandlerImg;
  OptoStructs::ZGlassImgHandle mBigSkyImg;

  bool          bShowOverlay;
  bool          bUseEventHandler;

  //--------------------------------------------------------------
  // The mouse, the keys and full screen

  int           mMouseX, mMouseY;
  int           mMPX,    mMPY;    // MousePointer
  bool          bMPIn;            // MousePointer in window

  std::set<int> mKeysDown;

  bool          bFullScreen;
  Fl_Window*    mFullScreenWin;
  int           mFSx, mFSy, mFSw, mFSh;

  //--------------------------------------------------------------
  // The selection buffer that every pick renders into

  UInt_t        mPickBuffSize;
  UInt_t*       mPickBuff;

  //--------------------------------------------------------------
  // The frame's targets and image dumps
  // A mono frame renders into mTarget, the overlay and the fake overlay into mOverlayTarget, and draw() composites
  // them into the window. A dump, which the PRQN_dump_image ray asks for, reads the composite in mDumpTarget.

  bool          bDumpImage;
  bool          bCopyToScreen;
  bool          bSignalDumpFinish;
  TString       mImageName;
  Int_t         mImgNTiles;
  // Mono frames render into it unless GLED_PUPIL_FRAMEBUFFER=0 clears bFrameTarget, and dumps do either way.
  GLFrameTarget* mTarget;
  bool          bFrameTarget;
  // The overlay's target, RGBA8 with a depth of its own, composited over the frames of the frame target.
  GLFrameTarget* mOverlayTarget;
  // Holds the composite, in RGBA8, that a dump reads.
  GLFrameTarget* mDumpTarget;
  // The box x0, y0, x1, y1 of window pixels, from the bottom left, that the last render's overlay covers. It is the
  // whole window when the extents are not known and empty without an overlay. A pick leaves it as it is.
  Int_t         mOverlayBox[4];

  //--------------------------------------------------------------
  // The headset session
  // mXr is 0 without a session. A session that ends deletes itself and clears mXr.

  PupilXr*      mXr;
  bool          bXrStartPending;

  // Starts the headset session that PRQN_xr_start or GLED_XR asked for, in draw(), where the GL context is current.
  void          xr_start();

  //--------------------------------------------------------------
  // The render record

  // The render record's file, from PupilInfo's RnrRecordFile. record_file, given a new file, closes the open record and
  // opens one unless the file is empty; record_close with gl reads the GPU times of the last frames.
  TString       mRecordFile;
  void          record_file(const TString& file);
  void          record_close(bool gl);

  //--------------------------------------------------------------
  // The steps of a frame, called from draw()

  // Writes the pixels of framebuffer fb, the window's back buffer for 0, as a TGA.
  void          dump_image(const TString& fname, GLuint fb);

  // Sets GL's state as a frame starts, and clears the bound framebuffer with clear.
  void rnr_default_init(bool clear = true);
  // Draws the fake overlay: the crosshair, the mouse pointer, the renders per second and the view text that
  // PupilInfo turns on. The pupil draws it itself; it is not the overlay lens of mOverlayImg.
  void rnr_fake_overlay(GTime& rnr_time);
  // Formats the two rows of the fake overlay's view text.
  void fake_overlay_view_text(TString& text1, TString& text2);
  // Renders a frame, and the fake overlay after it with rnr_overlay_p; returns the time Render took.
  GTime rnr_standard(bool rnr_overlay_p, Int_t n_tiles=1, Int_t x_i=0, Int_t y_i=0);
  void rnr_stereo(bool rnr_overlay_p);

  //--------------------------------------------------------------
  // Test hooks, served by draw() after its frame

  // The box of each element of the last render's overlay, by its lens's ID and user data, kept while a window read is
  // asked for. The boxes are ItemWindowBox's without widths and leave out text, whose quads reach past its glyphs.
  struct OverlayElement { ID_t fLensID; void* fUserData; Double_t fBox[4]; };
  std::vector<OverlayElement> mOverlayElements;
  // The new contexts that draw() met and the GL errors it found at its start, which RequestWindowRead reports.
  Int_t         mNewContexts, mErrorsBefore;

  // The picks of the test hooks RequestPick and RequestQueuePicks, when one is asked for.
  void  serve_pick_request();
  void  serve_queue_picks();
  // The read of the test hook RequestWindowRead, when one is asked for; in_target when the frame went through the
  // frame target.
  void  serve_window_read(bool in_target);
  // Adds the window boxes of the render queue's items from first on to mOverlayElements, by lens and user data.
  void  collect_overlay_elements(Int_t first);

public:

  static FTW_SubShell* Create_Pupil(FTW_Shell* sh, OptoStructs::ZGlassImg* img);
  // Closes the render records of all pupils, with their last GPU times. GledGUI calls it when its loop ends.
  static void CloseRecords();

  Pupil(FTW_Shell* shell, OptoStructs::ZGlassImg* infoimg, int w, int h);
  Pupil(FTW_Shell* shell, OptoStructs::ZGlassImg* infoimg, int x, int y, int w, int h);
  virtual ~Pupil();

  virtual void AbsorbRay(Ray& ray);

  //--------------------------------------------------------------
  // The camera
  // RideFrame serves only the headset.

  void SetProjection(Int_t n_tiles=1, Int_t x_i=0, Int_t y_i=0);
  void SetAbsRelCamera();
  void SetCameraView();
  // The frame a headset rides, x forward, y left, z up, in the pupil's world.
  HTransD RideFrame();
  // PupilInfo::ToPupilFrame, except that a node the headset rides keeps the
  // transform read at the start of the frame.
  HTransD* ToPupilFrame(ZNode* node);

  void TurnCamTowards(ZGlass* lens, Float_t max_dist);

  float default_distance();

  //--------------------------------------------------------------
  // Rendering

  void Render(bool rnr_self=true, bool rnr_overlay=true);
  // The pupil's ZBigSky, by the GL matrices loaded, between the driver's BeginRender and the scene; Render calls it
  // for a scene render. Nothing in picking, in an orthographic projection or without a sky.
  void RenderBigSky();

  //--------------------------------------------------------------
  // Picking stuff

  struct pick_lens_data
  {
    OptoStructs::ZGlassImg *img;
    float                   z;
    TString                 name;
    A_Rnr::lNSE_t           name_stack;

    pick_lens_data(OptoStructs::ZGlassImg* i, float depth, const char* n) :
      img(i), z(depth), name(n) {}
  };

  // Picks the overlay first, when asked for both, and the scene only when the overlay gives no lens. With a pick region
  // in PM_Top the overlay goes by the pointer rule: the element under the pointer, else the only one in the region.
  Int_t Pick(int xpick, int ypick,
             bool rnr_self=true, bool rnr_overlay=true);

  Int_t PickTopNameStack(A_Rnr::lNSE_t& result, float& min_z, float& max_z,
                         int  xpick,    int  ypick,
                         bool rnr_self, bool rnr_overlay);

  Int_t PickLenses(std::list<pick_lens_data>& result,
                   bool sort_z,        bool fill_stack,
                   int  xpick,         int  ypick,
                   bool rnr_self=true, bool rnr_overlay=true);

  // As PickLenses(), with the camera that the caller gave the driver's SetCamera, on the base of SetProjBase.
  Int_t PickLensesInView(std::list<pick_lens_data>& result,
                         bool sort_z,        bool fill_stack,
                         bool rnr_self=true, bool rnr_overlay=false);
  // Picks as a headset does, through the camera GLQueuePick::PickCamera makes of view: it lists every hit of the scene
  // without the overlay and chooses by GLQueuePick::Choose. Gives Saturn IDs, 0 for none.
  void  PickLaser(const HTransD& view, bool box, ID_t& node, ID_t& refused, Double_t& dist);

  OptoStructs::ZGlassImg* PickTopLens(int xpick, int ypick,
                                      bool rnr_self=true, bool rnr_overlay=true);

  void PickMenu(int xpick, int ypick,
                bool rnr_self=true, bool rnr_overlay=true);


  //--------------------------------------------------------------
  // Fltk interface

  void FullScreen(Fl_Window* fsw);

  virtual void label_window(const char* l=0);
  virtual void draw();
  virtual void flush();
  // virtual void draw_overlay();
  virtual int  handle(int ev);

  virtual void setup_rnr_event(int ev, A_Rnr::Fl_Event& e);
  virtual int  overlay_pick(A_Rnr::Fl_Event& e);
  virtual int  overlay_pick_and_deliver(A_Rnr::Fl_Event& e);
  virtual int  handle_overlay(A_Rnr::Fl_Event& e);
  virtual int  deliver_rnr_event(A_Rnr::Fl_Event& e, bool to_overlay=true);
  void         release_keys();


  //--------------------------------------------------------------
  // Menu handling, direct picking

  struct pick_menu_data : public FTW_Shell::mir_call_data_img
  {
    Pupil          *pupil;
    A_Rnr::lNSE_t  &name_stack;
    A_Rnr::lNSE_i   name_stack_iterator;

    pick_menu_data(Pupil* p, A_Rnr::lNSE_t& ns, A_Rnr::lNSE_i nsi, OptoStructs::ZGlassImg* i) :
      mir_call_data_img(i, 0, 0),
      pupil(p), name_stack(ns), name_stack_iterator(nsi)
    {}
    virtual ~pick_menu_data() {}
  };

  static void cam_towards_cb(Fl_Widget* w, Pupil::pick_menu_data* ud);
  static void cam_at_cb(Fl_Widget* w, Pupil::pick_menu_data* ud);
  static void copy_to_clipboard_cb(Fl_Widget* w, Pupil::pick_menu_data* ud);
  static void deliver_event_cb(Fl_Widget* w, Pupil::pick_menu_data* ud);

  void fill_pick_menu(A_Rnr::lNSE_t& ns, A_Rnr::lNSE_i nsi,
                      OptoStructs::ZGlassImg* img, Fl_Menu_Button& menu,
                      FTW_Shell::mir_call_data_list& mcdl,
                      const TString& prefix);


  //--------------------------------------------------------------
  // Driver redraw: combo of GLRnrDriver, draw and handle_overlay

  void check_driver_redraw();
  static void redraw_timeout(Pupil* pup);

 protected:

  //--------------------------------------------------------------
  // Picking's internals

  // Picks in one render at window pixel (xpick, ypick), y down.
  Int_t pick_at(int xpick, int ypick, bool rnr_self, bool rnr_overlay);
  // Returns how many of the last pick's n records name a lens.
  Int_t named_records(Int_t n) const;
  // With pointer, the driver picks the renderables by the pointer rule (GLRnrDriver::PickById).
  Int_t pick_render(bool rnr_self, bool rnr_overlay, Int_t target, bool pointer = false);
  void  fill_pick_lenses(Int_t n, std::list<pick_lens_data>& result,
                         bool sort_z, bool fill_stack);

  //--------------------------------------------------------------
  // Camera helpers
  // camera_stamp_cb refreshes the camera's view on its rays; the smooth home takes the camera home in steps.

  class camera_stamp_cb : public ZGlass::RayAbsorber
  {
    Pupil* pupil;
  public:
    camera_stamp_cb(Pupil* p) : pupil(p) {}
    virtual void AbsorbRay(Ray& ray);
  };

  camera_stamp_cb mCameraCB;


  // Smooth camera home
  struct smooth_camera_home_data {
    Pupil*  pupil;
    Float_t distance;
    Float_t time;
    Float_t delta_t;
  };
  void initiate_smooth_camera_home();
  static void smooth_camera_home_cb(smooth_camera_home_data* data);

#include "Pupil.h7"
}; // endclass Pupil

typedef std::list<Pupil*>               lpPupil_t;
typedef std::list<Pupil*>::iterator     lpPupil_i;

} // endnamespace gled

#endif
