// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZGlass_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/SphereTrings.h>
#include <Glasses/ZGlColorFader.h>
#include <Ephra/Saturn.h>

#include <algorithm>
#include <typeinfo>

using namespace gled;

namespace
{
  void fader_factors(const ZGlColorFader& f, Float_t* x)
  {
    for (int i = 0; i < 4; ++i) x[i] = f.RefColorFac()[i];
    x[4] = f.GetPointSizeFac();
    x[5] = f.GetLineWidthFac();
  }
}



//==============================================================================

ZGlass_GL_Rnr::ZGlass_GL_Rnr(ZGlass* d) : A_Rnr(), mGlass(d)
{
  mStampTring = 0;
  mDispList   = glGenLists(1);
  bRebuildDL         = true;
  std::fill(mDLFader, mDLFader + 6, 1.0f);

  bUsesSubPicking    = false;
  bSuppressNameLabel = false;
}

ZGlass_GL_Rnr::~ZGlass_GL_Rnr()
{
  glDeleteLists(mDispList, 1);
}


//==============================================================================
// Protected methods
//==============================================================================

void ZGlass_GL_Rnr::obtain_rnrmod(RnrDriver* rd, RnrModStore& rms)
{
  RnrMod* rm = rd->GetRnrMod(rms.fFid);
  if (rm != rms.fRnrMod || rm->fTringTS > rms.fTringTS)
  {
    bRebuildDL   = true;
    rms.fRnrMod  = rm;
    rms.fTringTS = rm->fTringTS;
  }
}

bool ZGlass_GL_Rnr::check_gl_error(const TString& msg)
{
  // Checks if GL error has occured.
  // Returns true if it did.

  GLenum gl_err = glGetError();
  if (gl_err)
  {
    std::cout << "GL error in " << mGlass->Identify() << ": " << msg << "\n"
              << "  " << gluErrorString(gl_err) << "\n";
    return true;
  }
  return false;
}


//==============================================================================
// Draw commands and its specializations.
//==============================================================================

void ZGlass_GL_Rnr::PreDraw(RnrDriver* rd)
{
  if (mGlass->bUseNameStack) rd->GL()->PushName(this);

  // Nothing submitted may change within a render, so a lens changed after the first visit is triangulated in the
  // next render.
  const bool first = mTringMark.First(rd);
  if (first && mGlass->mStampReqTring > mStampTring)
  {
    Triangulate(rd);
    mStampTring = mGlass->mTimeStamp;
    bRebuildDL  = true;
  }
}

void ZGlass_GL_Rnr::Draw(RnrDriver* rd)
{
  // std::cout <<"ZGlass_GL_Rnr::Draw rendering '"<< mGlass->GetName() <<"'.\n";

  if (mGlass->bUseDispList)
  {
    GLRnrDriver* glrd = rd->GL();
    if (bUsesSubPicking && glrd->PickingP())
    {
      Render(rd);
      return;
    }
    // A list holds what the colour fader in scope scaled at its compile; another fader needs another list.
    Float_t fader[6];
    fader_factors(glrd->PeekColorFader(), fader);
    if ( ! std::equal(fader, fader + 6, mDLFader)) bRebuildDL = true;
    if (bRebuildDL)
    {
      if (glrd->GetInDLRebuild())
      {
        Render(rd);
      }
      else
      {
        glrd->SetInDLRebuild(true);
        // Not GL_COMPILE_AND_EXECUTE: Mesa 26.2 compiles but does not execute the state calls
        // that follow a large draw in such a list.
        glNewList(mDispList, GL_COMPILE);
        Render(rd);
        glEndList();
        glrd->SetInDLRebuild(false);
        bRebuildDL = false;
        std::copy(fader, fader + 6, mDLFader);
        glCallList(mDispList);
      }
    }
    else
    {
      glCallList(mDispList);
    }
  }
  else
  {
    Render(rd);
  }
}

void ZGlass_GL_Rnr::PostDraw(RnrDriver* rd)
{
  if (mGlass->bUseNameStack) rd->GL()->PopName();
}

bool ZGlass_GL_Rnr::Fabricate(RnrDriver* rd)
{
  if (typeid(*this) != typeid(ZGlass_GL_Rnr)) return A_Rnr::Fabricate(rd);
  return true;
}

//------------------------------------------------------------------------------

void ZGlass_GL_Rnr::Render(RnrDriver* rd)
{}

//------------------------------------------------------------------------------

void ZGlass_GL_Rnr::Redraw(RnrDriver* rd)
{
  bRebuildDL = true;
  rd->GL()->SetRedraw(true);
}


//==============================================================================
// Event handling
//==============================================================================

int ZGlass_GL_Rnr::Handle(RnrDriver* rd, Fl_Event& ev)
{
  // Check if the lens is a list and calls forwards Handle() to
  // list elements.
  // Returns 1 when one of the elements returns 1, otherwise 0.
  //
  // This is implemented here to avoid AList_GL_Rnr -- as list rendering
  // is already implemented in base classes.

  if (fImg->IsList())
  {
    namespace OS = OptoStructs;

    OS::lpZGlassImg_t *imgs = fImg->GetElementImgs();
    for (OS::lpZGlassImg_i i = imgs->begin(); i != imgs->end(); ++i)
    {
      A_Rnr *rnr = rd->GetRnr(*i);
      if (rnr->Handle(rd, ev))
        return 1;
    }
  }
  return 0;
}
