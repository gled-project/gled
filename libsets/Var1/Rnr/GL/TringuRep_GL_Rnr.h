// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_TringuRep_GL_RNR_H
#define Var1_TringuRep_GL_RNR_H

#include <Glasses/TringuRep.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <RnrBase/REveRenderData.h>

#include <array>
#include <memory>

namespace gled {

class TringTvor_GL_Rnr;

class Extendio;
class ExtendioExplosion;

class AlBuffer;
class AlSource;

class TringuRep_GL_Rnr : public ZNode_GL_Rnr
{
protected:
  class TringulaSpy : public OptoStructs::A_View
  {
  protected:
    TringuRep_GL_Rnr *mMaster;

  public:
    TringulaSpy(OptoStructs::ZGlassImg* i, TringuRep_GL_Rnr* m);
    virtual ~TringulaSpy();

    virtual void AbsorbRay(Ray& ray);
  };

  TringuRep        *mTringuRep;
  TringulaSpy   *mTringulaSpy;

  TringTvor_GL_Rnr *mTTvorRnr;
  TringTvor        *mTTvor;      // The one mTTvorRnr was made for.
  UInt_t            mPatchStamp;
  TimeStamp_t       mTringulaStamp; // The Tringula's tring stamp, which moves when it takes another mesh.
  std::vector<Int_t> mVisPatches;

  // The terrain as a ResExtensa: arrays with the view's colours, and what they were made of.
  std::unique_ptr<REveRenderData>   mRexMesh;
  std::unique_ptr<TringTvor_GL_Rnr> mRexTvorRnr; // Set up as for the old draw; selects the patches.
  TringTvor                        *mRexTvor;
  Int_t                             mRexNVerts, mRexNTrings;
  UInt_t                            mRexPatchStamp;
  // The tring stamps of the TringuRep, its Tringula and the mesh; the Tringula's moves when it takes another mesh.
  TimeStamp_t                       mRexStampTring, mRexTringulaStampTring, mRexMeshStampTring;
  TimeStamp_t                       mRexStamp;   // ResExtensa::fMeshStamp; 0 when none could be made.
  bool                              bRexSmooth;
  std::vector<std::array<Int_t, 4>> mRexRuns;
  std::vector<UInt_t>               mRexRanges;

  void setup_tvor_rnr(TringTvor_GL_Rnr& r);
  void make_rex_mesh(TringTvor* tt);
  void move_sounds(RnrDriver* rd);

  typedef std::unordered_multimap<Extendio*, AlSource*> hExt2AlSrc_t;
  typedef hExt2AlSrc_t::iterator                        hExt2AlSrc_i;
  typedef std::pair<hExt2AlSrc_i, hExt2AlSrc_i>         hExt2AlSrc_ip;

  hExt2AlSrc_t mExtendioSounds;

  AList    *mSoundDir;
  AlBuffer* find_sound(const TString& effect);

public:
  TringuRep_GL_Rnr(TringuRep* idol);
  virtual ~TringuRep_GL_Rnr();

  virtual void SetImg(OptoStructs::ZGlassImg* newimg);

  virtual void CreateRnrScheme(RnrDriver* rd, RnrScheme* sch);

  //virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  //virtual void PostDraw(RnrDriver* rd);
  // The terrain, its visible patches as index ranges; then the sound sources. False with a selection or strips, and
  // without a light field under a label that lights nothing, as Draw lights it then.
  virtual bool Fabricate(RnrDriver* rd);

  virtual void Triangulate(RnrDriver* rd);
  virtual void Render(RnrDriver* rd);

  void WipeSpy() { mTringulaSpy = 0; }
  void ExtendioExploding(Extendio* ext, ExtendioExplosion* exp);
  void ExtendioDying(Extendio* ext);
  void ExtendioSound(Extendio* ext, const TString& effect);

}; // endclass TringuRep_GL_Rnr

} // endnamespace gled

#endif
