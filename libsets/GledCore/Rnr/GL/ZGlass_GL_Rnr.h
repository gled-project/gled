// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZGlass_GL_Rnr_H
#define GledCore_ZGlass_GL_Rnr_H

#include <Glasses/ZGlass.h>
#include <RnrBase/A_Rnr.h>

#include <GL/glew.h>

namespace gled {

class ZGlass_GL_Rnr : public A_Rnr
{
protected:
  ZGlass      *mGlass;
  TimeStamp_t  mStampTring;
  RnrRenderMark mTringMark; // Triangulate runs only at the first visit in a render.
  GLuint       mDispList;
  bool         bRebuildDL;
  Float_t      mDLFader[6]; // The colour fader's factors at the list's compile: colour, point size, line width.

  bool         bUsesSubPicking;
  bool         bSuppressNameLabel;

  void obtain_rnrmod(RnrDriver* rd, RnrModStore& rms);
  bool check_gl_error(const TString& msg);

public:
  ZGlass_GL_Rnr(ZGlass* d=0);
  virtual ~ZGlass_GL_Rnr();

  // Virtuals from A_Rnr

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);
  // Render is empty in this class, so Fabricate returns true and the driver skips Draw. A derived renderer without a
  // Fabricate of its own draws by its Draw.
  virtual bool Fabricate(RnrDriver* rd);

  virtual int  Handle(RnrDriver* rd, Fl_Event& ev);

  // New virtuals

  virtual void Render(RnrDriver* rd);
  virtual void Triangulate(RnrDriver* rd) {}

  virtual void Redraw(RnrDriver* rd);

  //----------------------------------------------------------------------------


}; // endclass ZGlass_GL_Rnr


#define GET_OR_RET(_t, _v, _p)         _t * _v = _p; if (!_v) return;
#define GET_OR_RET_VAL(_t, _v, _p, _r) _t * _v = _p; if (!_v) return _r;

#define REF_OR_RET(_t, _v, _p)         _t * _v##_ptr = _p; if (!_v##_ptr) return;    _t & _v = *_v##_ptr;
#define REF_OR_RET_VAL(_t, _v, _p, _r) _t * _v##_ptr = _p; if (!_v##_ptr) return _r; _t & _v = *_v##_ptr;


//==============================================================================
// GL state holders
//==============================================================================

class GL_Capability_Switch
{
  GLenum    fWhat;
  GLboolean fState;
  bool      fFlip;

  void set_state(GLboolean s)
  { if(s) glEnable(fWhat); else glDisable(fWhat); }

public:
  GL_Capability_Switch(GLenum what, GLboolean state) : fWhat(what)
  {
    fState = glIsEnabled(fWhat);
    fFlip  = (fState != state);
    if(fFlip)   set_state(state);
  }
  ~GL_Capability_Switch()
  { if(fFlip) set_state(fState); }
};

class GL_Boolean_Holder
{
  GLenum    fWhat;
  GLboolean fState;
  bool      fFlip;
  void    (*fFoo)(GLboolean);

public:
  GL_Boolean_Holder(GLenum what, GLboolean state, void (*foo)(GLboolean)) :
    fWhat(what), fFoo(foo)
  {
    glGetBooleanv(fWhat, &fState);
    fFlip = (fState != state);
    if(fFlip) fFoo(state);
  }
  ~GL_Boolean_Holder()
  { if(fFlip) fFoo(fState); }
};

class GL_Float_Holder
{
  GLenum    fWhat;
  GLfloat   fState;
  bool      fFlip;
  void    (*fFoo)(GLfloat);

public:
  GL_Float_Holder(GLenum what, GLfloat state, void (*foo)(GLfloat)) :
    fWhat(what), fFoo(foo)
  {
    glGetFloatv(fWhat, &fState);
    fFlip = (fState != state);
    if(fFlip) fFoo(state);
  }
  ~GL_Float_Holder()
  { if(fFlip) fFoo(fState); }
};

class GL_Int_Holder
{
  GLenum    fWhat;
  GLint     fState;
  bool      fFlip;
  void    (*fFoo)(GLint);

public:
  GL_Int_Holder(GLenum what, GLint state, void (*foo)(GLint)) :
    fWhat(what), fFoo(foo)
  {
    glGetIntegerv(fWhat, &fState);
    fFlip = (fState != state);
    if(fFlip) fFoo(state);
  }
  ~GL_Int_Holder()
  { if(fFlip) fFoo(fState); }
};

class GL_Enum_Holder
{
  GLenum    fWhat;
  GLint     fState;
  bool      fFlip;
  void    (*fFoo)(GLenum);

public:
  GL_Enum_Holder(GLenum what, GLint state, void (*foo)(GLenum)) :
    fWhat(what), fFoo(foo)
  {
    glGetIntegerv(fWhat, &fState);
    fFlip = (fState != state);
    if(fFlip) fFoo(state);
  }
  ~GL_Enum_Holder()
  { if(fFlip) fFoo(fState); }
};

} // endnamespace gled

#endif
