// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Renderable_H
#define GledCore_Renderable_H

#include <RnrBase/REveRenderData.h>
#include <Gled/GledNS.h>
#include <Stones/HTrans.h>
#include <Stones/ZColor.h>

#include <array>
#include <functional>
#include <vector>

namespace gled {

class A_Rnr;
class ZGlass;

// A texture, filled and kept by whoever made it, for as long as it lives; a renderable names it by pointer. A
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
  // The size of level 0. A texture with texels on the CPU can grow in height on another thread, and RowsChangedSince
  // hands over its height with the rows.
  Int_t       fWidth, fHeight;
  // Sampled by the shaders alone, never GL 1's texture on unit 0, as a page of glyphs: its draws need unit 0 to
  // apply none.
  bool        bShaderOnly;

  RnrTexture() : fName(0), fTexels(T_RGB), fEnv(E_Modulate), fEnvColor{0, 0, 0, 0}, fStamp(0), fWidth(0), fHeight(0),
                 bShaderOnly(false) {}
  virtual ~RnrTexture() {}

  // GL leaves DECAL undefined but for RGB and RGBA texels.
  bool DecalDefined() const { return fTexels == T_RGB || fTexels == T_RGBA; }
  // Writes level 0 to an image file, for a backend that reads files, with alpha 1 when opaque; false when it cannot.
  virtual bool WriteImage(const char* file, bool opaque) const { return false; }

  // An owner may keep the texels on the CPU, alpha a byte each in rows of fWidth; their version grows as they change,
  // on any thread. Version() is 0 for a texture whose owner makes its GL object in fName.
  virtual UInt_t Version() const { return 0; }
  typedef std::function<void(Int_t height, Int_t y0, Int_t y1, const UChar_t* rows)> Rows_f;
  // Hands f, under the owner's lock, the texels' height and the rows y0 to y1 - 1: all rows when the texels are not
  // height rows tall, otherwise rows that span every change since version since. Returns the current version.
  virtual UInt_t RowsChangedSince(UInt_t since, Int_t height, const Rows_f& f) const { return 0; }
};

// How to draw text from a texture of FTSdfField's texels, 128 on the outline and 128 / fSpread more per texel
// inwards, through a mesh with uv in texels. The coverage is the texture's alpha; fragments below 1/16 are dropped.
struct RnrText
{
  // An edge one pixel wide, from the field's slope along its gradient; or RenderCore's ZText edge, for comparison.
  enum Edge_e { E_OnePixel, E_ZText };

  Edge_e  fEdge         = E_OnePixel;
  Float_t fSpread       = 1, fTexelsPerEm = 1; // Of the texture's fields.
  Float_t fWeight       = 0; // Screen pixels the edge moves outwards.
  Float_t fSoftness     = 1; // The edge's width in screen pixels.
  // The coverage is raised to 1 / fGamma, which is the font's gamma for light text and 1 for dark text.
  Float_t fGamma        = 1;
  // 2 by 2 samples a pixel below an em of so many pixels, and where a pixel's footprint is twice as long as wide.
  Float_t fSamplesBelow = 0;

  // For a backend that writes text itself: the font file, the em in the mesh's units, each glyph's character, its pen
  // and the left of its outline from the pen.
  struct Glyph { UInt_t fChar; Float_t fX, fY, fZ, fLeft; };
  TString            fFontFile;
  Float_t            fEm = 0;
  std::vector<Glyph> fGlyphs;
};

// One draw of a lens, as its renderer's Fabricate hands it to the driver; nothing of a backend in it.
struct Renderable
{
  // Lit triangles: vertex entries pos, nrm (not if unlit) and col (four bytes, for fColor), drawn as an index entry's
  // primitive says, or pos's in order. A stroke: an instance entry of StrokePoints, each two in a row a segment.
  enum Kind_e { K_LitTriangles, K_Stroke };
  // As the render state's light model says, or as the arrays were made: flat takes a triangle's colour and normal
  // from its last vertex.
  enum Shade_e { S_RenderState, S_Smooth, S_Flat };
  // The roles of textures: the colour texture combines with the draw's colour by its env, as GL 1's unit 0.
  enum TexRole_e { TR_Color, TR_N };
  // P_Lens: fLocal in the lens's frame. P_Sky: fLocal from a sky's frame to the global axes, placed by the view's
  // rotation only, and drawn without depth test or writes, faces filled and none culled.
  // P_Pixels: fLocal in window pixels from the bottom left, z the window depth, drawn with the render's pixel camera,
  // unlit and unclipped. P_Anchored: the mesh in pixels about the anchor, the lens frame's origin in the window, moved
  // by fLocal's x and y translation and rounded with it to a pixel; its window depth the anchor's times fAnchorDepth
  // plus the vertex's z. Unlit, and clipped whole when the anchor is, as glRasterPos.
  enum Place_e { P_Lens, P_Sky, P_Pixels, P_Anchored };
  // A draw's own state, replacing its render state's where a Draw sets GL itself; such a draw is never instanced.
  // B_Alpha is SRC_ALPHA, ONE_MINUS_SRC_ALPHA; B_Premultiplied is ONE, ONE_MINUS_SRC_ALPHA, as for a colour
  // premultiplied by its alpha. fPolygonOffset is part of a draw's own state too.
  enum Cull_e  { C_RenderState, C_None, C_Back, C_Front };
  enum Blend_e { B_RenderState, B_Off, B_Alpha, B_Premultiplied };
  enum Depth_e { D_RenderState, D_On, D_Off };

  const REveRenderData *fMesh;     // Shared by lenses of one shape; the backends keep copies by its address.
  TimeStamp_t           fMeshStamp; // Moves when the mesh's arrays are rebuilt; 0 for a mesh that never changes.
  Kind_e                fKind;
  Shade_e               fShade;
  bool                  bUnlit;    // Coloured as GL colours with lighting off.
  bool                  bOpen;     // A surface whose back faces can be seen: its front faces do not hide them.
  Place_e               fPlace;
  Float_t               fAnchorDepth; // Of P_Anchored.
  Cull_e                fCull;
  Blend_e               fBlend;
  Depth_e               fDepthWrite;
  bool                  bFilled;   // Both faces filled, whatever the render state's polygon modes.
  Int_t                 fPolygonOffset; // On faces as glPolygonOffset(f, f) takes it, from -8 to 7; 0 for none.
  // The line stipple as glLineStipple takes it, factor and pattern; a factor of 0 draws no stipple.
  Int_t                 fStippleFactor;
  UShort_t              fStipplePattern;
  Int_t                 fAlong, fAround; // A stroke's steps per segment; each backend makes the patch they describe.
  const UInt_t         *fRanges;   // fNRanges pairs of first index and index count, the parts drawn; 0 for all.
  Int_t                 fNRanges;
  HTransD               fLocal;    // From the mesh to the lens's frame.
  ZColor                fColor;
  // The material colours that take fColor besides those its render state tracks, by RnrRenderState::fTracked's bits.
  // A cheap stand-in for highlights, such as a hovered handle's glow.
  UChar_t               fExtraTrackedColorBits;
  Float_t               fLineWidth; // Of its lines, as of faces in line mode; 0 leaves the width as it is.
  Float_t               fPointSize; // Of its points, in pixels; 0 leaves the size as the mods set it.
  // By role, 0 for none. A texture is sampled at the vertex entry uv, two floats a vertex, times the scale plus the
  // offset; at a stroke's U and V.
  const RnrTexture     *fTex[TR_N];
  Float_t               fUVScale[2], fUVOffset[2];
  const RnrText        *fText;     // When the colour texture holds distance fields; 0 for none.
  A_Rnr                *fRnr;      // Who it is, for picking, as the name stack holds it.
  void                 *fUserData;
  // When set, a pick that finds it nearest gives its renderer its SubIds, the instance and the triangle under the
  // pick, in the name-stack entry as fSubIdInstance and fSubIdTriangle.
  bool                  bPickSubIds;
  // A bPickOnly part is listed for picks and never drawn; the flush, the transparent pass and a receiver skip it.
  // A bNoPick part is drawn and never picked.
  bool                  bPickOnly, bNoPick;
  // Set by the driver: fLocal in the global frame (a sky's and a P_Pixels draw's is fLocal, a P_Anchored draw's is its
  // anchor's frame), the colour, the line width and the point size times the fader, the render state. A receiver gets
  // a point size of 0 as the size the backend draws with.
  HTransD               fGlobal;
  Int_t                 fRenderState;
  // Set by the driver: the camera it is drawn with, 0 for the render's, else a camera pushed in the render or the
  // render's pixel camera.
  Int_t                 fCameraIndex;

  Renderable(const REveRenderData* mesh, Kind_e kind, A_Rnr* rnr, void* ud = 0) :
    fMesh(mesh), fMeshStamp(0), fKind(kind), fShade(S_RenderState), bUnlit(false), bOpen(false),
    fPlace(P_Lens), fAnchorDepth(1),
    fCull(C_RenderState), fBlend(B_RenderState), fDepthWrite(D_RenderState),
    bFilled(false), fPolygonOffset(0), fStippleFactor(0), fStipplePattern(0xffff), fAlong(0), fAround(0),
    fRanges(0), fNRanges(0),
    fExtraTrackedColorBits(0), fLineWidth(0), fPointSize(0), fTex{}, fUVScale{1, 1}, fUVOffset{0, 0}, fText(0),
    fRnr(rnr), fUserData(ud), bPickSubIds(false), bPickOnly(false), bNoPick(false),
    fRenderState(-1), fCameraIndex(0) {}

  bool OwnState() const
  {
    return fCull != C_RenderState || fBlend != B_RenderState || fDepthWrite != D_RenderState || bFilled ||
           fPolygonOffset != 0 || fStippleFactor > 0;
  }
  // Placed in window pixels, whole or about an anchor.
  bool InPixels() const { return fPlace == P_Pixels || fPlace == P_Anchored; }
};

// An item of the render queue holds a copy of a renderable, made when it was submitted and the driver placed it.
struct RnrRenderItem
{
  Renderable fRenderable;
  bool       bFallback;      // It fell back: the renderer's Draw drew it; only a receiver takes it.
  // Its render state with its own state, numbered per render; -1 for a fallback.
  Int_t      fPipelineState;
  // Where the driver keeps its copy of fRenderable's ranges, as a renderer may refill them in the render; -1 for none.
  // fRenderable.fRanges is the renderer's and is read only when the renderable is submitted.
  Int_t      fRangesAt = -1;
  // RnrDriver::TransparentPass_e: the transparent pass draws it, not the flush; then fPoint is its op's sort point,
  // global.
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
  // Half the opening angle is bound below this, as in WSPoint::Coff.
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

// A lamp that is on, as plain values; fPos and fSpotDir in the global frame, the Eye ones as GL holds them, in the
// eye's frame of the camera on top when the lamp was turned on.
struct RnrLamp
{
  Float_t fAmbient[4], fDiffuse[4], fSpecular[4];
  Float_t fPos[4], fPosEye[4];       // w 0 for a lamp at infinity.
  Float_t fSpotDir[3], fSpotDirEye[3];
  Float_t fSpotCutOff, fSpotExp;     // Cut-off 180 for no spot.
  Float_t fAtten[3];                 // Constant, linear, quadratic.
};

// The values of a render state, taken at its first renderable in a render, for a backend to read later without GL.
struct RnrRenderState
{
  struct StackTop
  {
    GledNS::ClassInfo   *fClass;
    std::vector<ZGlass*> fLenses;  // Copies of the lenses on top of the class's state stack; owned.
  };
  std::vector<StackTop> fStackTops;
  std::vector<RnrLamp>  fLamps;
  // The clip planes on, by slot, in the global frame: GL keeps a point where a x + b y + c z + d >= 0. A free slot
  // below the last one on has a plane of zeros, which clips nothing.
  std::vector<std::array<Double_t, 4>> fClipPlanes;
  // Per face, front and back, the material's colours that take the renderable's colour: bit 0 ambient,
  // 1 diffuse, 2 specular, 3 emission. They are NaN in the stack's lens, as is a colour GL froze.
  UChar_t               fTracked[2];

  RnrRenderState() : fTracked{0, 0} {}
  RnrRenderState(const RnrRenderState&) = delete;
  RnrRenderState& operator=(const RnrRenderState&) = delete;
  ~RnrRenderState();

  // Of the class or of its nearest parent class with a state stack; 0 for none.
  ZGlass* const* Lenses(GledNS::ClassInfo* ci) const;
};

// A camera's projection as glFrustum and glOrtho take it: the window on the near plane in the eye's frame, near, far.
// A tile of a tiled picture or a stereo eye has its window off the view's axis.
struct RnrProjection
{
  Double_t fLeft = 0, fRight = 0, fBottom = 0, fTop = 0, fNear = 0, fFar = 0;
  bool     bOrtho = false;

  // The projection matrix, as glFrustum or glOrtho makes it, in doubles.
  HTransD ProjectionMatrix() const;
};

// The view and the projection that a render is drawn with.
struct RnrCamera
{
  HTransD       fView;        // From the global frame to the eye's: the eye at its origin, looking along -z, y up.
  RnrProjection fProjection;
};

// The render as a whole, for a backend that receives its renderables.
struct RnrView
{
  RnrCamera  fCamera;
  Int_t      fWidth, fHeight; // Of the picture, in pixels.
  ZColor     fBackground;
};

// A backend fed beside the driver that traverses: between BeginRender and EndRender, every renderable that a
// Fabricate submits, placed by the driver, with the values of its render state.
class RnrRenderableReceiver
{
public:
  virtual ~RnrRenderableReceiver() {}
  virtual void BeginRender(const RnrView& view) = 0;
  virtual void ReceiveRenderable(const Renderable& rable, const RnrRenderState& state) = 0;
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
HTransD ViewRotation(const HTransD& view);

} // endnamespace gled

#endif
