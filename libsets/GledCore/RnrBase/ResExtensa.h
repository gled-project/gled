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

// A texture, filled and kept by whoever made it, for as long as it lives; a ResExtensa names it by pointer. A
// ZImage's renderer owns one, and so can a maker of textures that no ZImage owns. Nothing of a backend in it but fName.
struct RnrTexture
{
  // What the texels hold, as GL's base internal formats.
  enum Texels_e { T_RGB, T_RGBA, T_Luminance, T_LuminanceAlpha, T_Intensity, T_Alpha };
  // How the texels combine with the colour of a draw, as GL 1's texture environment does.
  enum Env_e    { E_Modulate, E_Decal, E_Blend, E_Replace };

  UInt_t      fName;           // The GL texture, in the Eye's share group; 0 for none, which draws untextured.
  Texels_e    fTexels;
  Env_e       fEnv;
  Float_t     fEnvColor[4];    // Of E_Blend.
  TimeStamp_t fStamp;          // From NewMeshStamp() each time the texels are made.
  Int_t       fWidth, fHeight; // Of level 0.

  RnrTexture() : fName(0), fTexels(T_RGB), fEnv(E_Modulate), fEnvColor{0, 0, 0, 0}, fStamp(0), fWidth(0), fHeight(0) {}
  virtual ~RnrTexture() {}

  // GL leaves DECAL undefined but for RGB and RGBA texels.
  bool DecalDefined() const { return fTexels == T_RGB || fTexels == T_RGBA; }
  // Writes level 0 to an image file, for a backend that reads files, with alpha 1 when opaque; false when it cannot.
  virtual bool WriteImage(const char* file, bool opaque) const { return false; }
};

// One draw of a lens, as its renderer's Fabricate hands it to the driver; nothing of a backend in it.
struct ResExtensa
{
  // Lit triangles: vertex entries pos, nrm (not if unlit) and col (four bytes, for fColor), drawn as an index entry's
  // primitive says, or pos's in order. A stroke: an instance entry of StrokePoints, each two in a row a segment.
  enum Kind_e { K_LitTriangles, K_Stroke };
  // As the label's light model says, or as the arrays were made: flat takes a triangle's colour and normal
  // from its last vertex.
  enum Shade_e { S_Label, S_Smooth, S_Flat };
  // The roles of textures: the colour texture combines with the draw's colour by its env, as GL 1's unit 0.
  enum TexRole_e { TR_Color, TR_N };
  // P_Lens: fLocal in the lens's frame. P_Sky: fLocal from a sky's frame to the global axes, placed by the view's
  // rotation only, and drawn without depth test or writes, faces filled and none culled.
  enum Place_e { P_Lens, P_Sky };
  // A draw's own state, replacing its label's where a Draw sets GL itself; such a draw is never in a row.
  // B_Alpha is SRC_ALPHA, ONE_MINUS_SRC_ALPHA.
  enum Cull_e  { C_Label, C_None, C_Back, C_Front };
  enum Blend_e { B_Label, B_Off, B_Alpha };
  enum Depth_e { D_Label, D_On, D_Off };

  const REveRenderData *fMesh;     // Shared by lenses of one shape; the backends keep copies by its address.
  TimeStamp_t           fMeshStamp; // Moves when the mesh's arrays are rebuilt; 0 for a mesh that never changes.
  Kind_e                fKind;
  Shade_e               fShade;
  bool                  bUnlit;    // Coloured as GL colours with lighting off.
  bool                  bOpen;     // A surface whose back faces can be seen: its front faces do not hide them.
  Place_e               fPlace;
  Cull_e                fCull;
  Blend_e               fBlend;
  Depth_e               fDepthWrite;
  bool                  bFilled;   // Both faces filled, whatever the label's polygon modes.
  // The line stipple as glLineStipple takes it, factor and pattern; a factor of 0 draws no stipple.
  Int_t                 fStippleFactor;
  UShort_t              fStipplePattern;
  Int_t                 fAlong, fAround; // A stroke's steps per segment; each backend makes the patch they describe.
  const UInt_t         *fRanges;   // fNRanges pairs of first index and index count, the parts drawn; 0 for all.
  Int_t                 fNRanges;
  ZTrans                fLocal;    // From the mesh to the lens's frame.
  ZColor                fColor;
  Float_t               fLineWidth; // Of its lines, as of faces in line mode; 0 leaves the width as it is.
  Float_t               fPointSize; // Of its points, in pixels; 0 leaves the size as the mods set it.
  // By role, 0 for none. A texture is sampled at the vertex entry uv, two floats a vertex, times the scale plus the
  // offset; at a stroke's U and V.
  const RnrTexture     *fTex[TR_N];
  Float_t               fUVScale[2], fUVOffset[2];
  A_Rnr                *fRnr;      // Who it is, for picking, as the name stack holds it.
  void                 *fUserData;
  // Set by the driver: fLocal in the global frame (a sky's is fLocal), the colour, the line width and the point size
  // times the fader, the label. A receiver gets a point size of 0 as the size the backend draws with.
  ZTrans                fGlobal;
  Int_t                 fLabel;

  ResExtensa(const REveRenderData* mesh, Kind_e kind, A_Rnr* rnr, void* ud = 0) :
    fMesh(mesh), fMeshStamp(0), fKind(kind), fShade(S_Label), bUnlit(false), bOpen(false), fPlace(P_Lens),
    fCull(C_Label), fBlend(B_Label), fDepthWrite(D_Label), bFilled(false), fStippleFactor(0), fStipplePattern(0xffff),
    fAlong(0), fAround(0), fRanges(0),
    fNRanges(0), fLineWidth(0), fPointSize(0), fTex{}, fUVScale{1, 1}, fUVOffset{0, 0}, fRnr(rnr), fUserData(ud),
    fLabel(-1) {}

  bool OwnState() const
  {
    return fCull != C_Label || fBlend != B_Label || fDepthWrite != D_Label || bFilled || fStippleFactor > 0;
  }
};

// An item of a render's frame list holds a copy of a ResExtensa, made at its hand-over after the driver placed it.
struct RnrFrameItem
{
  ResExtensa fRex;
  bool       bRefused;  // GL refused it, and the renderer's Draw drew it; only a receiver takes it.
  Int_t      fState;    // The pipeline-state key: its label with its own state, numbered per render; -1 when refused.
  // Where the driver keeps its copy of fRex's ranges, as a renderer may refill them in the render; -1 for none.
  // fRex.fRanges is the renderer's and is read only at the hand-over.
  Int_t      fRangesAt = -1;
  // RnrDriver::BlendedPass_e: the blended pass draws it, not the let-go; then fPoint is its op's sort point, global.
  UChar_t    fPass     = 0;
  Double_t   fPoint[3] = {};
};

// A mesh stamp not given out before in the process, for arrays that are made again: the backends keep meshes
// by address, and an address can be used again.
TimeStamp_t NewMeshStamp();

// A point of a stroke, sixteen floats. A segment is the cubic Hermite curve between two points, sheathed as
// WSPoint::Coff and WSSeed::ring make it, an ellipse by the scales, in a frame mixing the two up vectors.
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

// Triangles, corner k of triangle t at pos[idx[stride * t + k]], as three vertices each with its normal in entries pos,
// nrm and idx; with flags, idx holds as lines the edges GL draws of faces in line mode by their edge flags.
void MakeFlatMesh(REveRenderData& rd, const Double_t* pos, const UInt_t* idx, Int_t stride, const Double_t* nrm,
                  Int_t n_tri, const UChar_t* flags = 0);

// GLU's gluSphere for GLU_FILL, GLU_SMOOTH and GLU_OUTSIDE, without texture coordinates, in entries
// pos, nrm and idx: its vertices and normals bit for bit, its fans and quad strips as triangles.
void MakeSphereMesh(REveRenderData& rd, Double_t radius, Int_t slices, Int_t stacks);
// The sphere of radius 1 with lod slices and stacks, one for all renderers; never freed.
const REveRenderData* UnitSphereMesh(Int_t lod);

// GLU's gluCylinder and gluPartialDisk for GLU_FILL, GLU_SMOOTH and either orientation, without texture coordinates,
// appended to entries pos, nrm and idx, moved by z0 along z; false, appending nothing, where GLU draws nothing.
bool MakeCylinderMesh(REveRenderData& rd, Double_t base, Double_t top, Double_t height, Int_t slices, Int_t stacks,
                      bool inside, Double_t z0 = 0);
bool MakeDiskMesh(REveRenderData& rd, Double_t inner, Double_t outer, Int_t slices, Int_t loops, Double_t start,
                  Double_t sweep, bool inside, Double_t z0 = 0);

// A view as a sky is placed by it: its translation dropped and the columns of its rotation made unit, as a headset's
// view carries the scale of the scene's placement.
ZTrans ViewRotation(const ZTrans& view);

} // endnamespace gled

#endif
