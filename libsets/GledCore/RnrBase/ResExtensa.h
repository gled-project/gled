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
  // Lit triangles: fMesh has the vertex entries pos and nrm and an index entry, whose primitive says triangles,
  // lines or points; without an index entry, pos is drawn in order as its primitive says, and an unlit mesh needs
  // no nrm. A vertex entry col, four bytes a vertex, takes the place of fColor. A stroke: fMesh has one
  // instance entry of StrokePoints, and each two consecutive points are a segment.
  enum Kind_e { K_LitTriangles, K_Stroke };
  // As the label's light model says, or as the arrays were made: flat takes a triangle's colour and normal
  // from its last vertex.
  enum Shade_e { S_Label, S_Smooth, S_Flat };

  const REveRenderData *fMesh;     // Shared by lenses of one shape; the backends keep copies by its address.
  TimeStamp_t           fMeshStamp; // Moves when the mesh's arrays are rebuilt; 0 for a mesh that never changes.
  Kind_e                fKind;
  Shade_e               fShade;
  bool                  bUnlit;    // Coloured as GL colours with lighting off.
  Int_t                 fAlong, fAround; // A stroke's steps per segment; each backend makes the patch they describe.
  const UInt_t         *fRanges;   // fNRanges pairs of first index and index count, the parts drawn; 0 for all.
  Int_t                 fNRanges;
  ZTrans                fLocal;    // From the mesh to the lens's frame.
  ZColor                fColor;
  Float_t               fLineWidth; // Of its lines, as of faces in line mode; 0 leaves the width as it is.
  Float_t               fPointSize; // Of its points, in pixels; 0 leaves the size as the mods set it.
  A_Rnr                *fRnr;      // Who it is, for picking, as the name stack holds it.
  void                 *fUserData;
  // Set by the driver: fLocal in the global frame, the colour, the line width and the point size times the fader,
  // the label. A receiver gets a point size of 0 as the size the backend draws with.
  ZTrans                fGlobal;
  Int_t                 fLabel;

  ResExtensa(const REveRenderData* mesh, Kind_e kind, A_Rnr* rnr, void* ud = 0) :
    fMesh(mesh), fMeshStamp(0), fKind(kind), fShade(S_Label), bUnlit(false), fAlong(0), fAround(0), fRanges(0),
    fNRanges(0), fLineWidth(0), fPointSize(0), fRnr(rnr), fUserData(ud), fLabel(-1) {}
};

// A mesh stamp not given out before in the process, for arrays that are made again: the backends keep meshes
// by address, and an address can be used again.
TimeStamp_t NewMeshStamp();

// A point of a stroke, sixteen floats. A segment is the cubic Hermite curve between two points with a sheath of
// the width around it, as WSPoint::Coff and WSSeed::ring make it, an ellipse by the scales; its frame mixes
// the two up vectors.
struct StrokePoint
{
  // Half the opening angle is held below this, as in WSPoint::Coff.
  static constexpr Double_t sMaxHalfOpening = 80 * 3.14159265358979323846 / 180;

  Float_t fPos[3], fW;          // Position and width.
  Float_t fTan[3], fS;          // Tension times the point's x axis; the opening angle times the tension's sign.
  Float_t fUp[3],  fU;          // The frame's z axis at the point; the texture's U reached there.
  Float_t fV, fSy, fSz, fSpare; // The texture's V reached there; the sheath's scales along the frame's y and z.
};

// The sheath of the segment from a to b at t along it and at a fraction of a turn around it, from the frame's y
// axis towards -z as WSSeed::ring winds. False for a segment of length zero, which draws nothing.
struct StrokeSample { Double_t fPos[3], fNrm[3], fU, fV; };
bool EvalStroke(const StrokePoint& a, const StrokePoint& b, Double_t t, Double_t around, StrokeSample& s);

// The sheath of n points as triangles, in entries pos, nrm, uv and idx: along and around steps per segment,
// GL's front faces outside. For a backend that runs no shader, and for an export as a mesh.
void MakeStrokeMesh(REveRenderData& rd, const StrokePoint* p, Int_t n, Int_t along, Int_t around);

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
  // Per face, front and back, the material's colours that take the ResExtensa's colour: bit 0 ambient,
  // 1 diffuse, 2 specular, 3 emission. They are NaN in the resolved lens, as is a colour GL froze.
  UChar_t              fTracked[2];

  RnrLabelState() : fTracked{0, 0} {}
  RnrLabelState(const RnrLabelState&) = delete;
  RnrLabelState& operator=(const RnrLabelState&) = delete;
  ~RnrLabelState();

  // Of the class or of its nearest parent class with a fold stack; 0 for none.
  ZGlass* const* Lenses(GledNS::ClassInfo* ci) const;
};

// The render as a whole, for a backend that receives its ResExtensas.
struct RnrView
{
  ZTrans  fView;           // From the global frame to the eye's: the eye at its origin, looking along -z, y up.
  Float_t fZFov;           // Vertical, in degrees; 0 for an orthographic view.
  Float_t fZSize;          // Height of an orthographic view; 0 for a perspective one.
  Float_t fAspect;         // Width over height of the view.
  Float_t fNear, fFar;
  Int_t   fWidth, fHeight; // Of the picture, in pixels.
  ZColor  fBackground;
};

// A backend fed beside the driver that walks: between BeginRender and EndRender, every ResExtensa that a
// Fabricate hands over, placed by the driver, with the state of its label.
class RnrRexReceiver
{
public:
  virtual ~RnrRexReceiver() {}
  virtual void BeginRender(const RnrView& view) = 0;
  virtual void ReceiveRex(const ResExtensa& rex, const RnrLabelState& state) = 0;
  virtual void EndRender() = 0;
};

// Triangles of shared vertices as three vertices each with the triangle's normal, in entries pos, nrm and idx;
// corner k of triangle t is vertex idx[stride * t + k] of pos. With flags, idx holds as lines the edges from each
// corner whose flag is set to the next corner, as GL draws faces in line mode by their edge flags.
void MakeFlatMesh(REveRenderData& rd, const Double_t* pos, const UInt_t* idx, Int_t stride, const Double_t* nrm,
                  Int_t n_tri, const UChar_t* flags = 0);

// GLU's gluSphere for GLU_FILL, GLU_SMOOTH and GLU_OUTSIDE, without texture coordinates, in entries
// pos, nrm and idx: its vertices and normals bit for bit, its fans and quad strips as triangles.
void MakeSphereMesh(REveRenderData& rd, Double_t radius, Int_t slices, Int_t stacks);

} // endnamespace gled

#endif
