// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Lamp_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>

#include <GL/glew.h>

#include <TMath.h>

using namespace gled;

namespace
{
  // The marker: an unlit bulb, and for a spot a flared tube along x, the spot's direction, from inside the bulb.
  const Float_t s_bulb_r   = 0.35;
  const Int_t   s_bulb_lod = 16, s_tube_lod = 16;
  const Float_t s_tube_x0 = 0.275, s_tube_len = 0.45;
  const Float_t s_tube_in[2] = { 0.1, 0.3 }, s_tube_out[2] = { 0.12, 0.32 };
  const Float_t s_tube_shade = 0.55;

  GLUquadricObj* marker_quadric()
  {
    static GLUquadricObj *q = []()
    {
      GLUquadricObj *x = gluNewQuadric();
      gluQuadricDrawStyle(x, GLU_FILL);
      gluQuadricNormals(x, GLU_SMOOTH);
      return x;
    }();
    return q;
  }

  const REveRenderData* bulb_mesh()
  {
    static REveRenderData s_mesh("Lamp bulb");
    static bool s_made = []() { MakeSphereMesh(s_mesh, s_bulb_r, s_bulb_lod, s_bulb_lod); return true; }();
    return s_made ? &s_mesh : 0;
  }

  // The tube as Draw makes it, its base at z = 0.
  const REveRenderData* tube_mesh()
  {
    static REveRenderData s_mesh("Lamp tube");
    static bool s_made = []()
    {
      MakeCylinderMesh(s_mesh, s_tube_in[0], s_tube_in[1], s_tube_len, s_tube_lod, 1, true);
      MakeCylinderMesh(s_mesh, s_tube_out[0], s_tube_out[1], s_tube_len, s_tube_lod, 1, false);
      MakeDiskMesh(s_mesh, s_tube_in[0], s_tube_out[0], s_tube_lod, 1, 0, 360, true, 0);
      MakeDiskMesh(s_mesh, s_tube_in[1], s_tube_out[1], s_tube_lod, 1, 0, 360, false, s_tube_len);
      return true;
    }();
    return s_made ? &s_mesh : 0;
  }
}


//__________________________________________________________________________
// Lamp_GL_Rnr
//
//

/**************************************************************************/

void Lamp_GL_Rnr::PreDraw(RnrDriver* rd)
{
  if (mLampID == -1 && mLamp->bOnIfOff)      LampOn(rd);
  else if (mLampID != -1 && mLamp->bOffIfOn) LampOff(rd);
  ZNode_GL_Rnr::PreDraw(rd);
}

void Lamp_GL_Rnr::Draw(RnrDriver* rd)
{
  if(mLampID != -1 && mLamp->bDrawLamp) {
    GLRnrDriver   *gl = rd->GL();
    GLUquadricObj *q  = marker_quadric();
    const ZColor  &c  = mLamp->mDiffuse;
    glPushAttrib(GL_CURRENT_BIT | GL_ENABLE_BIT);
    glDisable(GL_LIGHTING);
    gl->Color(c);
    gluSphere(q, s_bulb_r, s_bulb_lod, s_bulb_lod);
    if(is_spot()) {
      gl->Color(s_tube_shade * c.r(), s_tube_shade * c.g(), s_tube_shade * c.b(), c.a());
      glPushMatrix();
      glRotatef(90, 0, 1, 0);
      glTranslatef(0, 0, s_tube_x0);
      gluQuadricOrientation(q, GLU_INSIDE);
      gluCylinder(q, s_tube_in[0], s_tube_in[1], s_tube_len, s_tube_lod, 1);
      gluQuadricOrientation(q, GLU_OUTSIDE);
      gluCylinder(q, s_tube_out[0], s_tube_out[1], s_tube_len, s_tube_lod, 1);
      gluQuadricOrientation(q, GLU_INSIDE);
      gluDisk(q, s_tube_in[0], s_tube_out[0], s_tube_lod, 1);
      gluQuadricOrientation(q, GLU_OUTSIDE);
      glTranslatef(0, 0, s_tube_len);
      gluDisk(q, s_tube_in[1], s_tube_out[1], s_tube_lod, 1);
      glPopMatrix();
    }
    glPopAttrib();
  }
}

bool Lamp_GL_Rnr::is_spot() const
{
  return mLamp->mLampScale > 0 && mLamp->mSpotCutOff <= 90;
}

bool Lamp_GL_Rnr::Fabricate(RnrDriver* rd)
{
  // Draw draws nothing then.
  if (mLampID == -1 || ! mLamp->bDrawLamp) return true;
  const ZColor &c = mLamp->mDiffuse;
  Renderable bulb(bulb_mesh(), Renderable::K_LitTriangles, this), tube(tube_mesh(), Renderable::K_LitTriangles, this);
  bulb.bUnlit = tube.bUnlit = true;
  bulb.fColor = c;
  tube.fColor.rgba(s_tube_shade * c.r(), s_tube_shade * c.g(), s_tube_shade * c.b(), c.a());
  tube.fLocal.RotateLF(3, 1, TMath::PiOver2());
  tube.fLocal.MoveLF(3, s_tube_x0);
  Renderable *parts[2] = { &bulb, &tube };
  return rd->SubmitRenderables(parts, is_spot() ? 2 : 1);
}

void Lamp_GL_Rnr::CleanUp(RnrDriver* rd)
{
  LampOff(rd);
}

/**************************************************************************/

int Lamp_GL_Rnr::LampOn(RnrDriver* rd, const HTransD* t)
{
  if(mLampID != -1) {
    return 1;
  }

  if(t == 0) t = mLamp->PtrTrans();

  // GL's model-view is the view times the global transform of the position stack's top, and t is in the top's frame.
  // The driver gets the position and the spot direction global, and GL's defaults of a spot for a lamp that is not one.
  const HTransD &g = rd->ToGCS();
  const Float_t w = mLamp->mLampScale;
  RnrLamp l {};
  for (int i = 0; i < 4; ++i)
  {
    l.fAmbient[i]  = mLamp->mAmbient()[i];
    l.fDiffuse[i]  = mLamp->mDiffuse()[i];
    l.fSpecular[i] = mLamp->mSpecular()[i];
    l.fPos[i]      = g.CM(i,0) * (*t)(1,4) + g.CM(i,1) * (*t)(2,4) + g.CM(i,2) * (*t)(3,4) + g.CM(i,3) * w;
  }
  if (is_spot())
  {
    for (int i = 0; i < 3; ++i)
      l.fSpotDir[i] = g.CM(i,0) * (*t)(1,1) + g.CM(i,1) * (*t)(2,1) + g.CM(i,2) * (*t)(3,1);
    l.fSpotCutOff = mLamp->mSpotCutOff;
    l.fSpotExp    = mLamp->mSpotExp;
  }
  else
  {
    l.fSpotDir[2] = -1;
    l.fSpotCutOff = 180;
  }
  l.fAtten[0] = mLamp->mConstAtt;
  l.fAtten[1] = mLamp->mLinAtt;
  l.fAtten[2] = mLamp->mQuadAtt;

  mLampID = rd->GL()->GetLamp(this, l);
  if(mLampID == -1) {
    std::cout <<"Lamp_GL_Rnr::LampOn No more available lights.\n";
    return 1;
  }

  GLfloat x[4], d[4];
  x[0]=(*t)(1,4); x[1]=(*t)(2,4); x[2]=(*t)(3,4); x[3]=mLamp->mLampScale;
  d[0]=(*t)(1,1); d[1]=(*t)(2,1); d[2]=(*t)(3,1); d[3]=1;

  //printf("Lamp_GL_Rnr::LampOn turning on lamp id=%d (%.3f,%.3f,%.3f;%.3f)\n",
  //  mLampID, x[0], x[1], x[2], x[3]);

  GLenum L = (GLenum)(GL_LIGHT0 + mLampID);

  glLightfv(L, GL_POSITION, x);
  glLightfv(L, GL_DIFFUSE, mLamp->mDiffuse());
  glLightfv(L, GL_AMBIENT, mLamp->mAmbient());
  glLightfv(L, GL_SPECULAR, mLamp->mSpecular());

  if(mLamp->mLampScale > 0) {
    glLightfv(L, GL_SPOT_DIRECTION, d);
  }
  if(mLamp->mLampScale > 0 && mLamp->mSpotCutOff <= 90) {
    glLightf (L, GL_SPOT_CUTOFF, mLamp->mSpotCutOff);
    glLightf (L, GL_SPOT_EXPONENT, mLamp->mSpotExp);
  } else {
    glLightf (L, GL_SPOT_CUTOFF, 180);
  }

  glLightf(L, GL_CONSTANT_ATTENUATION, mLamp->mConstAtt);
  glLightf(L, GL_LINEAR_ATTENUATION, mLamp->mLinAtt);
  glLightf(L, GL_QUADRATIC_ATTENUATION, mLamp->mQuadAtt);

  glEnable(L);
  return 0;
}

int Lamp_GL_Rnr::LampOff(RnrDriver* rd)
{
  if(mLampID == -1) {
    return 1;
  }

  // std::cout <<"Lamp_GL_Rnr::LampOn turning off lamp id="<< mLampID <<endl;
  glDisable((GLenum)(GL_LIGHT0 + mLampID));
  rd->GL()->ReturnLamp(mLampID);
  mLampID = -1;
  return 0;
}
