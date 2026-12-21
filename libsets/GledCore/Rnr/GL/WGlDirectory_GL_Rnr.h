// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_WGlDirectory_GL_RNR_H
#define GledCore_WGlDirectory_GL_RNR_H

#include <Glasses/WGlDirectory.h>
#include <Glasses/WGlFrameStyle.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <Rnr/GL/WGlFrameStyle_GL_Rnr.h>

#include <deque>

namespace gled {

class WGlDirectory_GL_Rnr : public ZNode_GL_Rnr
{
private:
  void _init();

protected:
  WGlDirectory*       mWGlDirectory;
  RnrModStore         mFontRMS;
  RnrModStore         mFrameRMS;

  void* m_prev_page;
  void* m_next_page;
  void* m_prev;
  void* m_next;

  // The labels of the last Fabricate in the order it made them: names and titles, then the page controls. A deque
  // keeps them in place as it grows, since the render's renderables point to their meshes.
  std::deque<WGlFrameStyle_GL_Rnr::Label> mLabels;

  // Returns true when the entry or control of user data ud is below the mouse in the pupil of rd and not pushed.
  bool below_mouse(RnrDriver* rd, void* ud);

public:
  WGlDirectory_GL_Rnr(WGlDirectory* idol) :
    ZNode_GL_Rnr(idol), mWGlDirectory(idol),
    mFontRMS(ZRlFont::FID()), mFrameRMS(WGlFrameStyle::FID())
  { _init(); }

  // virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  // virtual void PostDraw(RnrDriver* rd);
  // Submits the entries' boxes and labels and the page controls as renderables when the font's mode is FM_Sdf. In
  // picking each entry and control goes under the name that Draw pushes for it.
  virtual bool Fabricate(RnrDriver* rd);

  virtual int  Handle(RnrDriver* rd, Fl_Event& ev);
  virtual void HandlePick(RnrDriver* rd, lNSE_t& ns, lNSE_i nsi);

}; // endclass WGlDirectory_GL_Rnr

} // endnamespace gled

#endif
