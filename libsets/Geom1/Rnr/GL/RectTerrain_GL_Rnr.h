// $Header$
#ifndef Geom1_RectTerrain_GL_Rnr_H
#define Geom1_RectTerrain_GL_Rnr_H

#include <Glasses/RectTerrain.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>

#include <memory>

namespace gled {

class REveRenderData;

class RectTerrain_GL_Rnr : public ZNode_GL_Rnr
{
protected:
  RectTerrain*          mTerrain;

  void MkBox(RnrDriver* rd, Int_t i, Int_t j);
  void MkVN(RnrDriver* rd, Int_t i, Int_t j);
  void MkCol(Float_t z);

  void check(double,double,GLdouble*,GLdouble*,GLint*);

  // Vars needed for coloring/texturing in explicit rendering modes.
  void setup_coltex_vars();
  Bool_t  bColP,  bTexP;
  Int_t   mMinX,  mMinY;
  Int_t   mMaxX,  mMaxY;
  Float_t mTexFx, mTexFy;
  Float_t mTexDx, mTexDy;

  // The renderable's mesh, made anew when the entries it has change, so that none is left from an earlier fill.
  std::unique_ptr<REveRenderData> mMesh;
  TimeStamp_t mMeshReq;      // The lens's mStampReqTring when the mesh was filled.
  TimeStamp_t mMeshStamp;    // The mesh stamp.
  bool        bMeshSmooth, bMeshCol, bMeshUV;

public:
  RectTerrain_GL_Rnr(RectTerrain* rt);
  virtual ~RectTerrain_GL_Rnr();

  virtual void Draw(RnrDriver* rd);

  virtual void Render(RnrDriver* rd);

  // The two triangle modes as lit triangles, textured or not; the quad modes, triangle strips and the size study
  // Draw draws.
  virtual bool Fabricate(RnrDriver* rd);

  // Prints the cell of the triangle that a pick by ID found.
  virtual void HandlePick(RnrDriver* rd, lNSE_t& ns, lNSE_i nsi);

}; // endclass RectTerrain_GL_Rnr

/**************************************************************************/

inline void RectTerrain_GL_Rnr::MkCol(Float_t z)
{
  if(mTerrain->mColSep) {
    Float_t c = (z - mTerrain->mMinZ) * mTerrain->mColSep /
        (mTerrain->mMaxZ - mTerrain->mMinZ);
    c -= (int)c;
    if(mTerrain->mRibbon != 0) {
      glColor4fv(mTerrain->mRibbon->MarkToCol(c)());
    } else {
      ZColor col( (1 - c)*mTerrain->mMinCol + c*mTerrain->mMaxCol );
      glColor4fv(col());
    }
  }
}

} // endnamespace gled

#endif
