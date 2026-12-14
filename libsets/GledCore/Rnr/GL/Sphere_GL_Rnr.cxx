// $#Header$
#include "Sphere_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/ResExtensa.h>

using namespace gled;

void Sphere_GL_Rnr::_init()
{
  mQuadric = gluNewQuadric();
  gluQuadricDrawStyle(mQuadric, GLU_FILL);
  gluQuadricNormals(mQuadric, GLU_SMOOTH);
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which lets go first.
  bRexSafe = true;
}

Sphere_GL_Rnr::~Sphere_GL_Rnr()
{
  gluDeleteQuadric(mQuadric);
}

/**************************************************************************/

void Sphere_GL_Rnr::Draw(RnrDriver* rd)
{
  glPushAttrib(GL_CURRENT_BIT);
  rd->GL()->Color(mSphere->mColor);
  if ( ! rd->GL()->DrawByShader(this)) gluSphere(mQuadric, mSphere->mRadius, mSphere->mLOD, mSphere->mLOD);
  glPopAttrib();
}

bool Sphere_GL_Rnr::Fabricate(RnrDriver* rd)
{
  ResExtensa rex(UnitSphereMesh(mSphere->mLOD), ResExtensa::K_LitTriangles, this);
  rex.fLocal.Scale(mSphere->mRadius, mSphere->mRadius, mSphere->mRadius);
  rex.fColor = mSphere->mColor;
  return rd->DrawResExtensa(rex);
}
