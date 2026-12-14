// $#Header$
#include "Sphere_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/ResExtensa.h>

#include <map>

using namespace gled;

namespace
{
  // One unit sphere per level of detail, for all spheres; the radius is in the ResExtensa's transform.
  const REveRenderData* unit_sphere(Int_t lod)
  {
    static std::map<Int_t, REveRenderData> s_meshes;
    auto i = s_meshes.find(lod);
    if (i == s_meshes.end())
    {
      i = s_meshes.try_emplace(lod, "sphere").first;
      MakeSphereMesh(i->second, 1, lod, lod);
    }
    return &i->second;
  }
}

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
  ResExtensa rex(unit_sphere(mSphere->mLOD), ResExtensa::K_LitTriangles, this);
  rex.fLocal.Scale(mSphere->mRadius, mSphere->mRadius, mSphere->mRadius);
  rex.fColor = mSphere->mColor;
  return rd->DrawResExtensa(rex);
}
