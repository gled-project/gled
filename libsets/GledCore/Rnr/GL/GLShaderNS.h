// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLShaderNS_H
#define GledCore_GLShaderNS_H

#include <RnrBase/ResExtensa.h>
#include <GL/glew.h>

#include <string>
#include <vector>

namespace gled {

class ZGlass;
class ZGlBlending;
class ZGlLightModel;

// Lit triangles through GL 4.5 shaders that compute GL 1.x per-vertex lighting from the resolved lenses
// and the lamps: the GLSL, its std140 uniform blocks and what fills them, the meshes in GL buffers. Used
// by the GL driver's ResExtensa draws and by Tmp1's ShaderRnrMod.
namespace GLShaderNS
{
  //----------------------------------------------------------------------------
  // The uniform blocks, std140, grouped by how often they change
  //----------------------------------------------------------------------------

  enum Block_e { B_Render, B_Draw, B_Scope, B_Lights, B_Glass, B_N };
  extern const char* const BlockNames[B_N];

  struct BlockRender { Float_t fProj[16]; };
  struct BlockDraw   { Float_t fModelView[16], fNormal[16], fColor[4]; };
  struct Std140Mat   { Float_t fAmb[4], fDif[4], fSpe[4], fEmi[4], fShin[4]; };
  struct BlockScope  { Float_t fLmAmbient[4]; Int_t fLmFlags[4], fCmFlags[4]; Std140Mat fMat[2]; };
  struct Std140Light { Float_t fPos[4], fAmb[4], fDif[4], fSpe[4], fSpot[4], fAtten[4]; Int_t fFlags[4]; };
  struct BlockLights { Int_t fN[4]; Std140Light fLight[8]; };
  struct BlockGlass  { Int_t fFlags[4]; };
  extern const size_t BlockSizes[B_N];

  void RenderBlock(const ZTrans& proj, BlockRender& b);
  // The normal matrix is the inverse transpose of the model-view; the colour is col times fac.
  void DrawBlock(const ZTrans& mv, const ZColor& col, const ZColor& fac, BlockDraw& b);
  // mat is the front and the back ZGlMaterial. A colour that colour material froze is read back from GL.
  void ScopeBlock(const ZGlLightModel& l, ZGlass* const* mat, BlockScope& b, ULong64_t& frozen);
  void LightsBlock(const std::vector<RnrLamp>& lamps, BlockLights& b);

  // A colour of mat that colour material froze: it has no value in the resolved lens, only in GL.
  bool HasFrozenColour(ZGlass* const* mat);
  // Per face, the colours of mat that colour material tracks, as RnrLabelState::fTracked has them.
  void TrackedColours(ZGlass* const* mat, UChar_t* tracked);
  // The enabled lights as GL holds them, in eye coordinates; with view, the eye's matrix, also global.
  void ReadLamps(std::vector<RnrLamp>& lamps, const ZTrans* view);

  //----------------------------------------------------------------------------
  // What the shader does not do
  //----------------------------------------------------------------------------

  // What a pipeline would bind, from the resolved lenses; the draws leave it in GL as the mods set it.
  struct PipelineState
  {
    bool   fBlend;
    GLenum fBlendSrc, fBlendDst, fBlendEq;
    bool   fDepthTest, fDepthWrite;
    GLenum fDepthFunc;
    bool   fCull;
    GLenum fCullMode, fFrontFace, fFrontMode, fBackMode;

    // A triangle mesh shows its diagonals in line mode and draws its points in another order in point
    // mode. Filled front faces of a closed mesh hide its back faces but for a few pixels at the outline.
    bool UnfilledFacesShow() const;
  };
  void GetPipelineState(const ZGlBlending& b, const ZGlLightModel& l, PipelineState& p);

  enum Fallback_e { F_PolygonMode, F_ClipPlane, F_Texture, F_Program, F_Fog, F_N };
  extern const char* const FallbackNames[F_N];
  // A clip plane, a texture or a program in GL; -1 for none.
  int  GLFallbackReason();
  // GLFallbackReason, then fog.
  int  FallbackReason(const ZGlBlending& blend);
  // Says once, as who, when the context has no GL 4.5.
  bool HasGL45(const char* who);

  //----------------------------------------------------------------------------
  // Programs
  //----------------------------------------------------------------------------

  // Variants by shade model and by where lighting is evaluated; state, when given, holds GlslConstants in
  // place of the scope, lights and glass blocks. 0 when it does not build.
  GLuint BuildProgram(bool flat, bool per_fragment, const std::string& state = "");
  // The scope, lights and glass blocks as GLSL constants, which the compiler can fold into the lighting.
  std::string GlslConstants(const BlockScope& s, const BlockLights& l, const BlockGlass& g);

  //----------------------------------------------------------------------------
  // Meshes in GL buffers
  //----------------------------------------------------------------------------

  // Each vertex and index entry in a buffer of its own.
  struct GLEntry
  {
    std::string           fTag;
    REveRenderData::ERole fRole;
    GLenum                fType;
    GLint                 fItemSize;
    GLsizei               fNElements;
    GLuint                fBuffer;
  };

  struct GLMesh
  {
    std::vector<GLEntry> fEntries;

    const GLEntry* Find(const char* tag) const;
    const GLEntry* Index() const;
  };

  // Binds no vertex array state. Other roles than vertex and index are not used yet.
  GLMesh Upload(const REveRenderData& rd);
  void   Delete(GLMesh& m);
  // The vertex shader's location of an entry, by tag; -1 for none.
  GLint  AttribLocation(const std::string& tag);
}

} // endnamespace gled

#endif
