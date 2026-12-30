// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PupilXr_H
#define GledCore_PupilXr_H

namespace gled {

class Pupil;
class ZNode;
class HTransD;
class ZColor;
class ZRlHandleStyle_GL_Rnr;

// An OpenXR session that renders a pupil's scene into a headset, from an
// FLTK idle callback. Started through PupilInfo::XrStart() or GLED_XR.
// It polls the controllers into the data of each frame, which its Cortex
// perceives and acts on (see RnrBase/Cortex.cxx for the intentios and their
// order), draws the eyes and the aids, and ends at the left menu button.
// PupilInfo::XrWindowSource chooses what the pupil's window shows meanwhile.
class PupilXr
{
  struct Impl;
  struct Fx;
  Impl  *m;

  // Per frame, in this order.
  void frame();
  bool poll_events();
  void read_input(long long display_time);
  void act(double dt);
  void render_panel();
  void render_eye(int eye);

  void   sticks_off();
  int    laser_event(int ev, int button, const HTransD& aim);
  void   overlay_event(int ev, int x, int y);
  ZNode* pick_node(const HTransD& pose, bool box, ZNode** refused=0, double* dist=0);
  void   publish_holds();
  ZRlHandleStyle_GL_Rnr* handle_style();
  ZColor hold_color(int state);

public:
  PupilXr(Pupil* pupil);
  ~PupilXr();

  // Needs the pupil's GL context current.
  bool Init();
  // False when no session runs; then the caller deletes this.
  bool RequestExit();
  // As holding A.
  void Recenter();

  // True while the session takes the pupil's window, drawing a copy of the left eye or black in place of the pupil's
  // own view.
  bool TakesWindow() const;
  void DrawWindow(int w, int h);

  static void IdleCallback(void* pxr);
};

} // endnamespace gled

#endif
