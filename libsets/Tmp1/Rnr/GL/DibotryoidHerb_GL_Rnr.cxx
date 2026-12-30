// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "TVector3.h"
#include "DibotryoidHerb_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <GL/glew.h>

using namespace gled;

static int kLineWidth = 1;
static int kLineWidthB = 3;
//==============================================================================

void DibotryoidHerb_GL_Rnr::_init()
{
  mIAsForward = true;
}

DibotryoidHerb_GL_Rnr::DibotryoidHerb_GL_Rnr(DibotryoidHerb* idol) :
  GrowingPlant_GL_Rnr(idol),
  mDibotryoidHerb(idol)
{
  _init();
   mLighting = false;
}

DibotryoidHerb_GL_Rnr::~DibotryoidHerb_GL_Rnr()
{}

//==============================================================================
/*
void DibotryoidHerb_GL_Rnr::PreDraw(RnrDriver* rd) {}

void DibotryoidHerb_GL_Rnr::Draw(RnrDriver* rd) {}

void DibotryoidHerb_GL_Rnr::PostDraw(RnrDriver* rd) {}

void DibotryoidHerb_GL_Rnr::Render(RnrDriver* rd) {}
*/

//-------------------------------------------------------------------------------
void DibotryoidHerb_GL_Rnr::DrawStep(RnrDriver* rd, Turtle& turtle, GrowingPlant::Segment& p) 
{ 
  rd->GL()->Color(mDibotryoidHerb->GetLineColor());
  
  HVectorD pos0 = turtle.mTrans.GetPos();
  HVectorD dir  = turtle.mTrans.GetBaseVec(1);
  HVectorD pos1 = pos0 + dir;
  
  rd->GL()->LineWidth(kLineWidth);
  glBegin(GL_LINES);
  glVertex3dv(&pos0[0]);   
  glVertex3dv(&pos1[0]);
  glEnd();
  
  rd->GL()->LineWidth(kLineWidthB);
  glBegin(GL_LINES);
  glVertex3dv(&pos0[0]);
  
  // param2 == -1 main, else lateral
  float delay = p.mParam2 == -1 ? mDibotryoidHerb->GetSignalDelayMainAxis() :  mDibotryoidHerb->GetSignalDelayLateralAxis();
  double f = p.mParam1*1.0f/delay;
  HVectorD pos2 = pos0;
  pos2 += f*dir;
  glVertex3dv(&pos2[0]);
  glEnd(); 
  
  turtle.mTrans.Move3LF(1, 0, 0);
}

void DibotryoidHerb_GL_Rnr::DrawSymbol(RnrDriver* rd, Turtle& turtle, GrowingPlant::Segment& p) 
{
  // Debug   
  glPushMatrix( );
  glMultMatrixd(turtle.mTrans.Array());
 // glRotatef(90, 0, 1, 0);
  
  if (p.mType == 'B')
  { 
    glColor3f(1, 1, 1);
    
    //gluSphere(mQuadric, 0.2 ,4, 4); 
    
    glLineWidth(kLineWidth);   
    glBegin(GL_LINES);
    /*
    float a = 0.5;
    glVertex3f(0, -a, -a);
    glVertex3f(0, a, a);
    
    glVertex3f(-a, -a, 0);
    glVertex3f(a, a, 0);
    */
    glVertex3f(0, 0, 0);
    glVertex3f(1, 0, 0);
    
    glEnd();
   // printf("draw B \n");

  }
  else if (p.mType == 'K')
  {     
    glColor3f(1, 1, 1);
   // glColor4fv(mDibotryoidHerb->GetAColor().array());
    glLineWidth(kLineWidth);
    glBegin(GL_LINES);
    float a = 0.5;
    glVertex3f(0, 0, 0);
    glVertex3f(a, -a, 0);
    glEnd();
    
    glTranslatef(a, -a, 0);
    gluSphere(mQuadric, a*0.3 ,4, 4); 
    // printf("Draw K \n");
  }
  
  else if (p.mType == 'L')
  {
  //  glColor3f(1, 0, 0);
    glRotatef(90, 1, 1, 0);

    rd->GL()->Color(mDibotryoidHerb->GetLColor());
    float x = 0.21;
    gluCylinder(mQuadric, 0 , x*0.2, x, 8, 4);
    // printf("Draw L \n");
  } 
  
  else if (p.mType == 'a' || p.mType == 'b')
  {
    float s = 0;
    if (p.mType == 'a') 
    {      
      rd->GL()->Color(mDibotryoidHerb->GetAColor());
      s = p.mParam1*1.f/mDibotryoidHerb->mPlastocronMainAxis;
    }
    else
    {
      rd->GL()->Color(mDibotryoidHerb->GetBColor());
      s = p.mParam1*1.f/mDibotryoidHerb->mPlastocronLateralAxis;
    }
    
    
    rd->GL()->LineWidth(kLineWidth);
    glBegin(GL_LINES);
    glVertex3f(0, 0, 0);
    glVertex3f(1, 0, 0);
    glEnd();
    
    rd->GL()->LineWidth(kLineWidthB);
    glBegin(GL_LINES);
    glVertex3f(0, 0, 0);
    glVertex3f(s, 0, 0);
    glEnd();
    glLineWidth(1);
  }
  
  glPopMatrix();
}

