// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLShaderNS_H
#define GledCore_GLShaderNS_H

#include <RnrBase/Renderable.h>
#include <GL/glew.h>

#include <string>
#include <vector>

namespace gled {

class ZGlass;
class ZGlBlending;
class ZGlLightModel;

// Lit triangles and strokes by GL 4.5 shaders that compute GL 1.x per-vertex lighting from the lenses on top of the
// state stacks and the lamps, for the GL driver's renderables.
namespace GLShaderNS
{
  //----------------------------------------------------------------------------
  // The uniform blocks, std140, grouped by how often they change
  //----------------------------------------------------------------------------

  enum Block_e { B_Render, B_PerDraw, B_Scope, B_Lights, B_Glass, B_N };

  // fProj is fProjBase times fCamProj; fViewport the window's width and height in pixels, then 1 for a target of
  // floats, where the lit colours are not clamped.
  struct BlockRender { Float_t fProj[16], fView[16], fViewNormal[16], fProjBase[16], fCamProj[16], fViewport[4]; };
  // fPlace: the placement, 0 in the lens's frame, 1 in pixels, 2 anchored; of an anchored draw also its depth factor
  // and its x and y translation in pixels.
  struct BlockPerDraw { Float_t fModel[16], fNormal[16], fColor[4], fPlace[4]; };
  struct Std140Mat    { Float_t fAmb[4], fDif[4], fSpe[4], fEmi[4], fShin[4]; };
  // fFlags: fog on, its mode (0 linear, 1 exp, 2 exp2). fParams: density, end, 1 / (end - start).
  struct Std140Fog    { Int_t fFlags[4]; Float_t fParams[4], fColor[4]; };
  // fClipPlanes: by slot, a draw record's position dotted with the plane is its clip distance; zeros clip nothing.
  struct BlockScope   { Float_t fLmAmbient[4]; Int_t fLmFlags[4], fCmFlags[4]; Std140Mat fMat[2];
                        Float_t fClipPlanes[6][4]; Std140Fog fFog; };
  struct Std140Light { Float_t fPos[4], fAmb[4], fDif[4], fSpe[4], fSpot[4], fAtten[4]; Int_t fFlags[4]; };
  struct BlockLights { Int_t fN[4]; Std140Light fLight[8]; };
  struct BlockGlass   { Int_t fFlags[4]; };

  // The colour texture of a textured program, at TextureBinding: the env and the texels as RnrTexture's enums, and the
  // edge of a texture of distance fields (0 none, 1 RnrText::E_OnePixel, 2 E_ZText); the env colour, U and V's scale
  // then offset; the field's values and the edge's knobs from RnrText. Sampled from unit TextureUnit.
  struct BlockTexture { Int_t fFlags[4]; Float_t fEnvColor[4]; Float_t fUV[4], fSdf[4], fEdge[4]; };
  const GLuint TextureBinding = 5, TextureUnit = 1;
  void TextureBlock(const RnrTexture& t, const Float_t* uv_scale, const Float_t* uv_offset, const RnrText* text,
                    BlockTexture& b);

  // A draw's eye position is view times model times its vertex; without a view the model is the model-view. The
  // projection is base, the driver's projection base, times cam_proj; w and h are the window's size in pixels. With
  // float_range the lit colours keep values above 1.
  void RenderBlock(const HTransD& base, const HTransD& cam_proj, const HTransD& view, Int_t w, Int_t h, bool float_range,
                   BlockRender& b);
  // The normal matrix is the inverse transpose of the model; the colour is col times fac. False when the model has
  // no inverse with finite values.
  bool PerDrawBlock(const HTransD& model, const ZColor& col, const ZColor& fac, BlockPerDraw& b);
  // mat is the front and the back ZGlMaterial; the fog is the ZGlBlending's. A colour that colour material froze is
  // read back from GL.
  void ScopeBlock(const ZGlBlending& bl, const ZGlLightModel& l, ZGlass* const* mat, BlockScope& b, ULong64_t& frozen);
  void LightsBlock(const std::vector<RnrLamp>& lamps, BlockLights& b);

  // A colour of mat that colour material froze: it has no value in the stack's lens, only in GL.
  bool HasFrozenColour(ZGlass* const* mat);
  // Per face, the colours of mat that colour material tracks, as RnrRenderState::fTracked has them.
  void TrackedColours(ZGlass* const* mat, UChar_t* tracked);

  //----------------------------------------------------------------------------
  // What the shader does not do
  //----------------------------------------------------------------------------

  // What a pipeline would bind, from the lenses on top of the state stacks; the draws leave it in GL as the mods set
  // it.
  struct PipelineState
  {
    bool   fBlend;
    GLenum fBlendSrc, fBlendDst, fBlendEq;
    bool   fDepthTest, fDepthWrite;
    GLenum fDepthFunc;
    bool   fCull;
    GLenum fCullMode, fFrontFace, fFrontMode, fBackMode;
    bool   fDepthClamp;
    Int_t  fStippleFactor;  // 0 for no line stipple.
    UShort_t fStipplePattern;
    Int_t  fPolygonOffset;  // On faces, as Renderable's; 0 for none.

    // A triangle mesh shows its diagonals in line mode and draws its points in another order in point
    // mode. Filled front faces of a closed mesh hide its back faces but for a few pixels at the outline.
    bool UnfilledFacesShow(bool open = false) const;
  };
  void GetPipelineState(const ZGlBlending& b, const ZGlLightModel& l, PipelineState& p);

  enum Fallback_e { F_PolygonMode, F_Texture, F_Program, F_N };
  // A texture or a program in GL; -1 for none. With tex_2d, GL_TEXTURE_2D is not a reason; it says whether that is on.
  int  GLFallbackReason(bool* tex_2d = 0);
  // Says once, as who, when the context has no GL 4.5.
  bool HasGL45(const char* who);

  //----------------------------------------------------------------------------
  // Programs
  //----------------------------------------------------------------------------

  // Variants by shading, kind, colours, unlit, instanced and textured. 0 when it does not build. The pick variant of
  // picking by ID writes an item's slot, the depth range of its slot, or its instance and triangle, as the Pick block
  // says; it shades nothing.
  GLuint BuildProgram(bool flat, Renderable::Kind_e kind = Renderable::K_LitTriangles, bool vertex_colour = false,
                      bool unlit = false, bool instanced = false, bool textured = false, bool pick = false);
  // Builds the program of the full-window pass, which draws one triangle over the viewport without vertex buffers and
  // gives each pixel the texel under it on unit FullWindowUnit, clamped to [0, 1]. Returns 0 when it does not build.
  GLuint BuildFullWindowProgram();
  const GLuint FullWindowUnit = 0;
  // An instanced program reads a BlockPerDraw per instance from this storage binding, by base instance and
  // gl_InstanceID (GL_ARB_shader_draw_parameters), and the colour per vertex unless the attribute's alpha is negative.
  const GLuint InstanceBinding = 0;

  // The pick variant's uniform block at PickBinding: what a fragment gives (PickWhat_e), the slot of an item drawn
  // without records, and the first triangle of the index range drawn. Its instanced records are BlockPerDraw with the
  // slot where the colour is. The list's depth ranges are at storage binding PickDepthBinding, two unsigned integers
  // per slot. PW_SubIds writes the SubIds: the instance to colour 0 and the triangle in the mesh to colour 1.
  enum PickWhat_e { PW_Slot, PW_DepthRange, PW_SubIds };
  struct BlockPick { UInt_t fPick[4]; };
  const GLuint PickBinding = 6, PickDepthBinding = 1;

  //----------------------------------------------------------------------------
  // Meshes in GL buffers
  //----------------------------------------------------------------------------

  // Each vertex and index entry in a buffer of its own.
  struct GLEntry
  {
    std::string           fTag;
    REveRenderData::ERole fRole;   // Vertex, index or instance.
    GLenum                fType;
    GLint                 fItemSize;
    GLsizei               fNElements;
    GLuint                fBuffer;
    GLenum                fPrim;   // Of an index entry: GL_TRIANGLES unless the entry says another.
  };

  struct GLMesh
  {
    std::vector<GLEntry> fEntries;
    TimeStamp_t          fStamp = 0; // Renderable::fMeshStamp of the arrays uploaded.

    const GLEntry* Find(const char* tag) const;
    const GLEntry* Index() const;
    const GLEntry* Instances() const;
  };

  // Binds no vertex array state. Entries of role data are left out.
  GLMesh Upload(const REveRenderData& rd);
  void   Delete(GLMesh& m);
  // The vertex shader's location of an entry, by tag; -1 for none. Locations 2 to 9 are a stroke's points, 10 the
  // colour, 11 the texture coordinate.
  GLint  AttribLocation(const std::string& tag);
  const GLint MaxAttribLocation = 11;

  //----------------------------------------------------------------------------
  // Strokes: a segment between two StrokePoints is the instance, a unit patch the mesh
  //----------------------------------------------------------------------------

  // Entries patch, at location 0, and idx: along by around steps, triangles as GL splits WSSeed's quad strips.
  void MakeStrokePatch(REveRenderData& rd, Int_t along, Int_t around);
  // The two points of a segment at locations 2 to 9, from vertex buffer bindings 2 and 3, one per instance.
  void StrokeFormat(GLuint vao);
  void BindStrokePoints(GLuint vao, GLuint buffer);
}

} // endnamespace gled

#endif
