// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Moonraker_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>

#include <TMath.h>

using namespace gled;


void Moonraker_GL_Rnr::_init()
{
  mQuadric = gluNewQuadric();
  gluQuadricDrawStyle(mQuadric, GLU_FILL);
  gluQuadricNormals(mQuadric, GLU_SMOOTH);
}

Moonraker_GL_Rnr::~Moonraker_GL_Rnr()
{
  gluDeleteQuadric(mQuadric);
}

/**************************************************************************/

void Moonraker_GL_Rnr::Draw(RnrDriver* rd)
{
  Moonraker      &M = *mMoonraker;
  const Double_t  T =  M.mT;

  glPushAttrib(GL_CURRENT_BIT | GL_LINE_BIT | GL_LIGHTING_BIT);
  glPushMatrix();
  glScalef(M.mScale, M.mScale, M.mScale);
  rd->GL()->Color(M.mEColor);

  gluSphere(mQuadric, 1, M.mLOD, M.mLOD);

  // Moon
  glPushMatrix();
  Double_t mp[3]; M.MoonPos(mp, T);
  glTranslated(mp[0], mp[1], mp[2]);
  rd->GL()->Color(M.mMColor);
  gluSphere(mQuadric, M.mRMoon, M.mLOD, M.mLOD);
  glPopMatrix();

  // Trajectory

  if (*M.mODECrawler)
  {
    ODEStorageD* S = dynamic_cast<ODEStorageD*>(M.mODECrawler->GetStorage());
    if (S && S->Size() > 0)
    {
      UInt_t N = S->Size();
      const Double_t *X = S->GetXArr();

      // Shell at mT
      if (T >= X[0] && T <= X[N-1])
      {
        // Bisect
        Int_t l = 0, h = N-1;
        while (h-l > 1)
        {
          Int_t m = TMath::Nint((T - X[l]) / (X[h] - X[l])*(h-l)) + l;
          if (m==l) m++;
          if (m==h) m--;
          if (X[m] <= T) l = m; else h = m;
        }
        Float_t f = (T - X[l]) / (X[h] - X[l]); // assume linear
        rd->GL()->Color(M.mSColor);
        glPushMatrix();
        HVectorD yl(S->GetY(l)), p(S->GetY(h));
        p -= yl; p *= f; p += yl;
        glTranslated(p.x, p.y, p.z);
        gluSphere(mQuadric, M.mRShell, M.mLOD, M.mLOD);
        glPopMatrix();
      }

      // Trajectory
      glDisable(GL_LIGHTING);
      rd->GL()->LineWidth(M.mTWidth);
      rd->GL()->Color(M.mTColor);
      glBegin(GL_LINE_STRIP);
      for (UInt_t i=0; i<N; ++i)
      {
        //printf("\t%u\t%f\t%f\t%f\t%f\n", i, (*x)(i), (y[i])(0u), (y[i])(1u), (y[i])(2u));
        glVertex3dv(S->GetY(i));
      }
      glEnd();
    }
  }

  glPopMatrix();
  glPopAttrib();
}
