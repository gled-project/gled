// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZNode_GL_Rnr.h"
#include <Glasses/ZRlNodeMarkup.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/GLTextNS.h>
#include <Ephra/Saturn.h>

#include <TMath.h>

#include <GL/glew.h>

#include <typeinfo>

using namespace gled;

#define PARENT ZGlass_GL_Rnr

/**************************************************************************/

void ZNode_GL_Rnr::_init()
{
  mPMSE.fNode = mNode;
  mExDOM = 0;
}

/**************************************************************************/
// Basic GL Drawing
/**************************************************************************/
// Be reasonable when redefining Pre/Post Draw in derived classes

void ZNode_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);

  PMSEntry& prev_pmse = rd->TopPM();
  Float_t dom = 0;
  if(mNode->bUseOM && prev_pmse.fNode && prev_pmse.fNode->bUseOM) {
    dom = mNode->mOM - prev_pmse.fNode->mOM;
  }

  // A node the headset rides is drawn with the transform the pupil read at the start of the frame.
  // Setting mStampTrans to 0 makes the next render outside that frame read mTrans again.
  const ZTrans* ridden = rd->RiddenTrans(mNode);
  if(ridden || mNode->mStampReqTrans > mStampTrans || dom != mExDOM) {
    mPMSE.fLocal = ridden ? *ridden : mNode->mTrans;
    bNormP = false;
    if(mNode->bUseScale) {
      mPMSE.fLocal.Scale(mNode->mSx, mNode->mSy, mNode->mSz);
      bNormP = true;
    }
    if(dom != 0) {
      const Double_t s = TMath::Power(10, dom);
      mPMSE.fLocal.Scale(s, s, s);
      bNormP = true;
    }
    mExDOM = dom;
    mStampTrans  = ridden ? 0 : mNode->mTimeStamp;
  }
  glPushMatrix();
  glMultMatrixd(mPMSE.fLocal.Array());
  if(bNormP) {
    bNormWasOffP = !glIsEnabled(GL_NORMALIZE);
    if(bNormWasOffP) glEnable(GL_NORMALIZE);
  }

  mPMSE.bTo = false; mPMSE.bFrom = false; // Could be optimized if rnr and pmse separated.
  rd->PushPM(mPMSE);
}

void ZNode_GL_Rnr::PostDraw(RnrDriver* rd)
{
  if(rd->GL()->GetMarkupNodes() == true) {
    rd->ReleaseRex();
    GL_Capability_Switch light_off(GL_LIGHTING, 0);

    RNRDRIVER_GET_RNRMOD_LENS(nrc, rd, ZRlNodeMarkup);
    if(nrc_lens->GetRnrNames() && bSuppressNameLabel == false &&
       mNode->mName != "")
      {
        TString name( mNode->GetName() );
        GLTextNS::RnrTextBar(rd, name);
      }
    if(nrc_lens->GetRnrAxes()) {
      Float_t w = nrc_lens->GetAxeWidth(), wold,
              l = nrc_lens->GetAxeLength();
      if(w != 0) {
        glGetFloatv(GL_LINE_WIDTH, &wold);
        glLineWidth(w);
      }
      glBegin(GL_LINES);
      glColor3f(1,0,0); glVertex3f(0,0,0); glVertex3f(l,0,0);
      glColor3f(0,1,0); glVertex3f(0,0,0); glVertex3f(0,l,0);
      glColor3f(0,0,1); glVertex3f(0,0,0); glVertex3f(0,0,l);
      glEnd();
      if(w != 0) {
        glLineWidth(wold);
      }
    }
  }

  rd->PopPM();
  if(bNormP && bNormWasOffP) glDisable(GL_NORMALIZE);
  glPopMatrix();
  PARENT::PostDraw(rd);
}

bool ZNode_GL_Rnr::Fabricate(RnrDriver* rd)
{
  if (typeid(*this) != typeid(ZNode_GL_Rnr)) return PARENT::Fabricate(rd);
  return true;
}

