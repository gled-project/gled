// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Extendio_GL_Rnr.h"
#include "TriMesh_GL_Rnr.h"

#include <Glasses/Tringula.h>

#include <Rnr/GL/TringTvor_GL_Rnr.h>
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>

#include <GL/glew.h>

using namespace gled;


#define PARENT ZGlass_GL_Rnr

/**************************************************************************/

void Extendio_GL_Rnr::_init()
{
  bRnrBBoxes = false;
  // PreDraw draws nothing; PostDraw flushes before the debug boxes.
  bBatchSafe = true;
}

Extendio_GL_Rnr::Extendio_GL_Rnr(Extendio* idol) :
    ZGlass_GL_Rnr(idol), mExtendio(idol)
{
  _init();
}

Extendio_GL_Rnr::~Extendio_GL_Rnr()
{}

/**************************************************************************/

bool Extendio_GL_Rnr::GetCullBox(RnrDriver* rd, Float_t* ctr_ext)
{
  if (mExtendio->GetMesh() == 0) return false;
  Opcode::Point c, e;
  mExtendio->RefLastAABB().GetCenter(c);
  mExtendio->RefLastAABB().GetExtents(e);
  ctr_ext[0] = c.x; ctr_ext[1] = c.y; ctr_ext[2] = c.z;
  ctr_ext[3] = e.x; ctr_ext[4] = e.y; ctr_ext[5] = e.z;
  return true;
}

void Extendio_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  glPushMatrix();
  glMultMatrixf(mExtendio->RefLastTrans().Array());
  // The same frame on the driver's stack, which places what is drawn in it.
  mPMSE.fNode = rd->TopPMNode();
  mPMSE.fLocal.SetFromArray(mExtendio->RefLastTrans().Array());
  mPMSE.bTo = mPMSE.bFrom = false;
  rd->PushPM(mPMSE);
}

void Extendio_GL_Rnr::Draw(RnrDriver* rd)
{
  GET_OR_RET(TriMesh, mesh, mExtendio->GetMesh());

  rd->GL()->Color(mExtendio->mColor);

  PARENT::Draw(rd);

  Extendio &E = * mExtendio;

  bRnrBBoxes = E.mTringula && E.mTringula->GetRnrBBoxes();

  if (bRnrBBoxes)
  {
    GL_Capability_Switch ligt_off(GL_LIGHTING, false);
    glColor3f(1, 0, 0);
    TringTvor_GL_Rnr::RenderCEBBox(mesh->GetTTvor()->mCtrExtBox, 1.01f);
  }
}

void Extendio_GL_Rnr::Render(RnrDriver* rd)
{
  GET_OR_RET(TriMesh, mesh, mExtendio->GetMesh());

  TringTvor_GL_Rnr::Render(mesh->GetTTvor());
}

bool Extendio_GL_Rnr::fill_body(RnrDriver* rd, Renderable& rable)
{
  Extendio &E    = * mExtendio;
  TriMesh  *mesh = E.GetMesh();
  if ( ! mesh || (E.mTringula && E.mTringula->GetRnrBBoxes())) return false;

  TriMesh_GL_Rnr       *mr     = dynamic_cast<TriMesh_GL_Rnr*>(rd->GetLensRnr(mesh));
  TimeStamp_t           stamp  = 0;
  bool                  flat   = false;
  const REveRenderData *arrays = mr ? mr->Mesh(rd, stamp, flat) : 0;
  if ( ! arrays) return false;

  rable.fMesh    = arrays;
  rable.fMeshStamp = stamp;
  rable.fShade   = flat ? Renderable::S_Flat : Renderable::S_Smooth;
  rable.fColor   = E.mColor;
  return true;
}

bool Extendio_GL_Rnr::Fabricate(RnrDriver* rd)
{
  Renderable rable(0, Renderable::K_LitTriangles, this);
  if ( ! fill_body(rd, rable) || ! rd->SubmitRenderable(rable)) return false;
  bRnrBBoxes = false;
  return true;
}

void Extendio_GL_Rnr::PostDraw(RnrDriver* rd)
{
  glPopMatrix();
  rd->PopPM();

  Extendio &E = * mExtendio;

  if (bRnrBBoxes)
  {
    rd->FlushBatch();
    GL_Capability_Switch ligt_off(GL_LIGHTING, false);
    glColor3f(0, 0, 1);
    TringTvor_GL_Rnr::RenderCEBBox((Float_t*)&E.RefLastAABB(), 1.01f);
  }

  PARENT::PostDraw(rd);
}
