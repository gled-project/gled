// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_TringTvor_GL_Rnr_H
#define Geom1_TringTvor_GL_Rnr_H

#include <Stones/TringTvor.h>

#include <array>
#include <vector>

namespace gled {

class RnrDriver;
class REveRenderData;

class TringTvor_GL_Rnr
{
protected:
  TringTvor            &mTT;

  Float_t              *mNArr;
  UChar_t              *mCArr;
  Float_t              *mTArr;

  TringTvor::Mode_e     mNMode;
  TringTvor::Mode_e     mCMode;
  TringTvor::Mode_e     mTMode;

  enum RenderMode_e { RM_Unknown, RM_Smooth, RM_Flat, RM_Mixed };

  RenderMode_e mRenderMode;

  Bool_t       bTriangleStripsRequested;
  Bool_t       bTriangleStrips;

  UChar_t* TriangleColor(Int_t i) const { return &(mCArr[4*i]); }

  std::vector<Int_t>        mCounts;
  std::vector<const void*>  mOffsets;
  std::vector<std::array<Int_t, 4>> mRuns;

  enum Buffer_e { B_Pos, B_Nrm, B_Col, B_Tex, B_Idx, B_N };
  UInt_t       mBufs[B_N];
  Bool_t       bBuffers;

  const void* tring_ptr(Int_t t) const;

  void render_smooth(Int_t t0, Int_t nt, Int_t s0, Int_t ns);
  void render_flat  (Int_t t0, Int_t nt, Int_t s0, Int_t ns);
  void render_mixed (Int_t t0, Int_t nt);

  bool faces_away   (const TringTvor::Patch& p, const Double_t* eye) const;
  void check_away   (const TringTvor::Patch& p, const Double_t* eye, const TString& what) const;

public:
  TringTvor_GL_Rnr(TringTvor* tvor);
  ~TringTvor_GL_Rnr();

  // Setup functions

  void BeginSetup();

  void SetupStandard      (Bool_t color_p=true, Bool_t texture_p=true);
  void SetupStandardSmooth(Bool_t color_p=true, Bool_t texture_p=true);
  void SetupStandardFlat  (Bool_t color_p=true, Bool_t texture_p=true);

  void SetNormalArray (TringTvor::Mode_e mode, Float_t* narr=0);
  void SetColorArray  (TringTvor::Mode_e mode, UChar_t* carr=0);
  void SetTextureArray(TringTvor::Mode_e mode, Float_t* tarr=0);

  void RequestTriangleStrips();

  void EndSetup();

  // The arrays BuildBuffers uploads, made without GL.
  struct Arrays
  {
    std::vector<Float_t> fPos, fNrm, fTex;
    std::vector<UChar_t> fCol;
    std::vector<Int_t>   fIdx;
  };
  // False for strips and mixed mode. Flat: each triangle's last vertex, one of its own, carries its normal and
  // colour. With last_corner that is the triangle's last corner, copied where another triangle has it, as
  // GL_FLAT lights the immediate draws; otherwise a corner not yet taken is turned last, as BuildBuffers does.
  bool MakeArrays(Arrays& a, bool last_corner) const;
  bool IsFlat() const { return mRenderMode == RM_Flat; }

  // Uploads the arrays into vertex buffers; not for strips or mixed mode.
  void BuildBuffers();

  // Render functions

  void BeginRender();
  void Render();
  void RenderSmooth();
  void RenderFlat();
  void RenderMixed();

  // Patches in the frustum and, while GL culls back faces, not facing away.
  void SelectVisiblePatches(RnrDriver* rd, std::vector<Int_t>& vis, const TString& what);
  // The same without GL, the cone test when cone is true; returns the patches culled, which it does not count.
  Int_t SelectPatches(RnrDriver* rd, std::vector<Int_t>& vis, const TString& what, bool cone);
  // Adjacent patches of vis joined: first triangle, triangles, first strip, strips.
  void PatchRuns(const std::vector<Int_t>& vis, std::vector<std::array<Int_t, 4>>& runs, bool strips) const;
  void RenderPatches(const std::vector<Int_t>& vis);
  void EndRender();

  // Static, all inclusive methods

  static void Render(TringTvor* ttvor);
  static void Render(TringTvor* ttvor, Bool_t smoothp, Bool_t colp=true, Bool_t texp=true);

  // The arrays of Render(ttvor), by the TringTvor's own modes; false when it draws none of them. Reads no GL.
  static bool MakeStandardArrays(TringTvor& ttvor, Arrays& a, bool& flat);
  // The arrays of Render(ttvor, smoothp), from its smooth or flat set-up; false when it draws none of them.
  static bool MakeRenderArrays(TringTvor& ttvor, Bool_t smoothp, Arrays& a);
  // Entries pos, nrm, col when a has colours, uv when asked and a has texture coordinates, and idx of triangles, in
  // rd, made or refilled.
  static void FillRexMesh(REveRenderData& rd, const Arrays& a, bool uv = false);

  static void RenderCEBBox(const Float_t* x, Float_t f=1.0f, Bool_t pushpop=true);

}; // endclass TringTvor_GL_Rnr

} // endnamespace gled

#endif
