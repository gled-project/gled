// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ResExtensa_H
#define GledCore_ResExtensa_H

#include <RnrBase/REveRenderData.h>
#include <Gled/GledNS.h>
#include <Stones/ZTrans.h>
#include <Stones/ZColor.h>

#include <vector>

namespace gled {

class A_Rnr;
class ZGlass;

// One draw of a lens, as its renderer's Fabricate hands it to the driver; nothing of a backend in it.
struct ResExtensa
{
  enum Kind_e { K_LitTriangles };

  const REveRenderData *fMesh;     // Shared by lenses of one shape; the backends keep copies by its address.
  Kind_e                fKind;
  ZTrans                fLocal;    // From the mesh to the lens's frame.
  // Point size and line width will be values of the ResExtensa too: GL multiplies them by the colour fader.
  ZColor                fColor;
  A_Rnr                *fRnr;      // Who it is, for picking, as the name stack holds it.
  void                 *fUserData;
  // Set by the driver: fLocal in the global frame, the colour times the fader, the state label.
  ZTrans                fGlobal;
  Int_t                 fLabel;

  ResExtensa(const REveRenderData* mesh, Kind_e kind, A_Rnr* rnr, void* ud = 0) :
    fMesh(mesh), fKind(kind), fRnr(rnr), fUserData(ud), fLabel(-1) {}
};

// A lamp that is on, as plain values; fPos and fSpotDir in the global frame, the Eye ones in the eye's.
struct RnrLamp
{
  Float_t fAmbient[4], fDiffuse[4], fSpecular[4];
  Float_t fPos[4], fPosEye[4];       // w 0 for a lamp at infinity.
  Float_t fSpotDir[3], fSpotDirEye[3];
  Float_t fSpotCutOff, fSpotExp;     // Cut-off 180 for no spot.
  Float_t fAtten[3];                 // Constant, linear, quadratic.
};

// The state of a label, taken at its first ResExtensa in a render, for a backend to read later without GL.
struct RnrLabelState
{
  struct Fold
  {
    GledNS::ClassInfo   *fClass;
    std::vector<ZGlass*> fLenses;  // Copies of the resolved lenses on top of the class's fold stack; owned.
  };
  std::vector<Fold>    fFolds;
  std::vector<RnrLamp> fLamps;

  RnrLabelState() {}
  RnrLabelState(const RnrLabelState&) = delete;
  RnrLabelState& operator=(const RnrLabelState&) = delete;
  ~RnrLabelState();

  // Of the class or of its nearest parent class with a fold stack; 0 for none.
  ZGlass* const* Lenses(GledNS::ClassInfo* ci) const;
};

// GLU's gluSphere for GLU_FILL, GLU_SMOOTH and GLU_OUTSIDE, without texture coordinates, in entries
// pos, nrm and idx: its vertices and normals bit for bit, its fans and quad strips as triangles.
void MakeSphereMesh(REveRenderData& rd, Double_t radius, Int_t slices, Int_t stacks);

} // endnamespace gled

#endif
