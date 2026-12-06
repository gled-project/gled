// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PupilXr_H
#define GledCore_PupilXr_H

namespace gled {

class Pupil;
class ZGlass;
class ZNode;
class ZTrans;
class ZColor;
class ZRlHandleStyle_GL_Rnr;

// An OpenXR session that renders a pupil's scene into a headset, from an
// FLTK idle callback. Started through PupilInfo::XrStart() or GLED_XR.
// Controls: the grips move, turn and scale the scene (XrRig), or take a node
// next to the hand; a trigger takes the node on its hand's laser. A held
// node moves with the hand, and with both buttons down the hand's motion
// works its knobs; B and Y toggle carrying it and reset it (see act()). A
// recenters, or realigns when there is no spirit; held, it recenters. The
// left menu button ends. The sticks go to the pupil's event handler through
// PupilInfo, or fly. The right laser picks with the trigger and shoots with
// B, as mouse buttons 1 and 3; on the overlay panel above the left hand,
// which X shows and hides, it works the overlay's widgets. Y and the stick
// clicks send the callbacks of buttons bound in PupilInfo.
// The pupil's window mirrors the left eye, unless GLED_XR_DESKTOP is set.
class PupilXr
{
  struct Impl;
  struct Input;
  struct Press;
  struct Knob;
  struct Hold;
  Impl  *m;

  // Per frame, in this order.
  void frame();
  bool poll_events();
  void read_input(Input& in, long long display_time);
  void act(const Input& in, double dt);
  void render_panel();
  void render_eye(int eye);
  void render_readout(int hand);

  void sticks_off();
  void press_binding(int i);
  int  laser_event(int ev, int button);
  void overlay_event(int ev, int x, int y);

  bool   grab_on_laser(int hand, bool other_down);
  bool   start_hold(int hand, ZNode* node, bool laser, bool other_down);
  void   refuse(int hand, bool laser, ZNode* node, const char* why);
  ZNode* pick_node(const ZTrans& pose, bool box, ZNode** refused=0);
  bool   take(Hold& hold, const ZTrans& pose);
  void   move_held(Hold& hold, const ZTrans& pose);
  void   adjust_held(Hold& hold, const ZTrans& aim, bool aim_valid, double dt);
  void   hold_button(int hand, const Press& press);
  void   push_state(Hold& hold);
  void   find_knobs(Hold& hold, ZGlass* lens);
  void   send_knob(ZGlass* lens, const Knob& knob);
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

  bool Mirroring() const;
  void DrawMirror(int w, int h);

  static void IdleCallback(void* pxr);
};

} // endnamespace gled

#endif
