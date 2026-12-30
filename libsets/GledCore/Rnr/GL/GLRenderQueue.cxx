// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLRenderQueue.h"
#include "GLDrawCensus.h"
#include "GLRnrDriver.h"
#include "GLResourceCache.h"
#include "GLStateStats.h"
#include "GLValidation.h"
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlColorFader.h>
#include <Glasses/ZGlLightModel.h>
#include <Glasses/ZGlMaterial.h>

#include <TMath.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>

using namespace gled;
using namespace GLShaderNS;

namespace gled
{
  // The textures of a textured draw by role, and its texture block, copied, as the owner can change them before an
  // instanced draw is drawn; compared by bytes.
  struct GLDrawTextures
  {
    GLuint                   fName[Renderable::TR_N];
    const RnrTexture        *fCpu[Renderable::TR_N]; // A texture with texels on the CPU, which bind_tex uploads.
    GLShaderNS::BlockTexture fBlock;
  };

  // An instanced draw: renderables of one render state, mesh, program, widths and textures, each a per-draw block.
  struct GLInstancedDraw
  {
    const REveRenderData                 *fMesh;
    TimeStamp_t                           fMeshStamp;
    Int_t                                 fRenderState, fVariant;
    Float_t                               fLineWidth, fPointSize;
    GLDrawTextures                        fTex;    // Zero unless the variant is textured.
    std::vector<GLShaderNS::BlockPerDraw> fInstances;
  };

  // The open instanced draws of a driver are the first fN; the rest is kept as storage.
  struct GLInstancedDraws
  {
    std::vector<GLInstancedDraw> fDraws;
    Int_t                        fN = 0;
    // The open instanced draw is one of adjacent draws under a render state that is not opaque.
    bool                         bInOrder = false;
  };

  // An item of the render queue as GL draws it: the checked part, its textures and whether its render state is opaque.
  struct GLDrawCommand
  {
    GLDrawPart     fPart;
    GLDrawTextures fTex;
    bool           bOpaque;
#ifdef GLED_RNR_INSTRUMENTS
    ULong64_t      fHash;   // Validation: of the mesh's entries and the ranges when the item was submitted.
#endif
    // In the transparent pass: GL's line width and point size when the item was submitted, for a draw of no width of
    // its own.
    Float_t        fLineWidth, fPointSize;
#ifdef GLED_RNR_INSTRUMENTS
    // In the transparent pass: the state-change statistics' draw of its op, -1 for none.
    Int_t          fMeasured = -1;
#endif
  };
}

GLRenderQueue::GLRenderQueue(GLRnrDriver& rd) : fRD(rd)
{
  bInTransparentPass   = false;
  mResourceCache       = 0;
  bInstancingOn        = RnrEnvFlag("GLED_RNR_INSTANCING", true);
  mInstanced           = new GLInstancedDraws;
  mDrawCommands        = new std::vector<GLDrawCommand>;
  bBatchBound          = false;
  mInstancingAsked     = -1;
  mInstancingGL        = -1;
  mUniformRing         = 0;
  mUniformRingPtr      = 0;
  mUniformRingPartSize = mUniformRingUsed = 0;
  mUniformRingPart     = -1;
  mUniformRingRender   = 0;
  std::fill(mUniformRingFence, mUniformRingFence + UniformRingParts, (GLsync) 0);
  bUniformRingFailed   = false;
  mVAO                 = 0;
  std::fill(mUBO, mUBO + 5, 0);
  std::fill(mUnitName, mUnitName + Renderable::TR_N, 0);
  mUnitsUsed           = 0;
  mTexBlockRender      = 0;
  std::fill(mTexBlockLast, mTexBlockLast + 20, 0);
  bTexBlockLast        = false;
  mBatchRender         = 0;
  mBatchCamera         = 0;
  mBlockCamera         = mSkyCamera = -1;
  mBoundProgram        = 0;
  mBoundMesh           = mBoundPoints = 0;
  mBoundMeshStamp      = mBoundPointsStamp = 0;
  mVAOAttribs          = 0;
  mBoundRenderState    = -1;
  mBoundIndexCount     = mBoundSegments = mBoundVertexCount = 0;
  mBoundIndexType      = GL_NONE;
  mBaseLineWidth       = mBasePointSize = 1;
  bBaseWidths          = false;
  bColNegative         = false;
  bLastColour          = false;
  std::fill(mCounts, mCounts + RC_N, 0);
  mUniformRingWaitTime = 0;
  mPickReadBytes       = 0;
  mPickReadTime        = 0;
  bBoundColours        = false;
  mBoundPrim           = GL_TRIANGLES;
  mPickFBO             = mPickRecords = mPickDepths = 0;
  std::fill(mPickRB, mPickRB + 3, 0);
  std::fill(mPickUBO, mPickUBO + 2, 0);
  mPickW               = mPickH = 0;
  std::fill(mPickPrevFB, mPickPrevFB + 2, 0);
  mPickLast            = {};
}

GLRenderQueue::~GLRenderQueue()
{
  // Without FreeGLResources no context was current: the buffers stay, the Eye's for its next pupil.
  if (mResourceCache) mResourceCache->Release(false);
  delete mInstanced;
  delete mDrawCommands;
}

void GLRenderQueue::BeginRender()
{
  const Int_t instancing_asked = mInstancingAsked.exchange(-1);
  if (instancing_asked >= 0) bInstancingOn = instancing_asked;
  mDrawCommands->clear();
  mPipelineStates.clear();
}

void GLRenderQueue::EndRender()
{
  // The GPU reads this render's part of the uniform ring until the fence.
  if (mUniformRing && mUniformRingRender == fRD.mRnrCount && mUniformRingPart >= 0)
  {
    if (mUniformRingFence[mUniformRingPart]) glDeleteSync(mUniformRingFence[mUniformRingPart]);
    mUniformRingFence[mUniformRingPart] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  }
}

void GLRenderQueue::RestoreUnits(const GLuint* units)
{
  // The pop of GL_TEXTURE_BIT gave the units back what they bound at the push, which a batch since may have unbound.
  for (int k = 0; k < Renderable::TR_N; ++k)
  {
    if (units[k] == 0) continue;
    if (fRD.bBatchOpen)
      mUnitsUsed |= 1u << k;
    else
      glBindTextureUnit(TextureUnit + k, 0);
  }
  if (fRD.bBatchOpen) std::copy(units, units + Renderable::TR_N, mUnitName);
}

void GLRenderQueue::UnbindUnits()
{
  for (int k = 0; k < Renderable::TR_N && mResourceCache; ++k) glBindTextureUnit(GLShaderNS::TextureUnit + k, 0);
}

namespace
{
  // The primitive of a mesh: its index entry's, or without one its entry pos's.
  REveRenderData::EPrim mesh_prim(const REveRenderData& rd)
  {
    for (const REveRenderData::Entry &e : rd.RefEntries())
      if (e.GetRole() == REveRenderData::ERole::kIndex) return e.GetPrim();
    const REveRenderData::Entry *pos = rd.Find("pos");
    return pos ? pos->GetPrim() : REveRenderData::EPrim::kNone;
  }

  // As GLShaderNS draws a mesh: faces unless it names points or lines.
  bool draws_faces(const REveRenderData& rd)
  {
    typedef REveRenderData::EPrim P;
    const P p = mesh_prim(rd);
    return p != P::kPoints && p != P::kLines && p != P::kLineStrip && p != P::kLineLoop;
  }
}

namespace
{
  // Sets a draw's own state, or a sky's fixed one, before the draw and restores GL after it. A sky has no depth
  // test or writes, both faces filled, no culling or blending, and depth clamped.
  struct DrawState
  {
    bool fOn;
    DrawState(const Renderable& rable, GLRnrDriver& rd) : fOn(rable.fPlace == Renderable::P_Sky || rable.OwnState())
    {
      if ( ! fOn) return;
      glPushAttrib(GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT | GL_POLYGON_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
      if (rable.fPlace == Renderable::P_Sky)
      {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glEnable(GL_DEPTH_CLAMP);
        return;
      }
      if (rable.fCull == Renderable::C_None) glDisable(GL_CULL_FACE);
      if (rable.fCull == Renderable::C_Back || rable.fCull == Renderable::C_Front)
      {
        glEnable(GL_CULL_FACE);
        glCullFace(rable.fCull == Renderable::C_Back ? GL_BACK : GL_FRONT);
      }
      if (rable.fBlend == Renderable::B_Off) glDisable(GL_BLEND);
      if (rable.fBlend == Renderable::B_Alpha || rable.fBlend == Renderable::B_Premultiplied)
      {
        glEnable(GL_BLEND);
        rd.BlendFunc(rable.fBlend == Renderable::B_Alpha ? GL_SRC_ALPHA : GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glBlendEquation(GL_FUNC_ADD);
      }
      if (rable.fDepthWrite != Renderable::D_RenderState) glDepthMask(rable.fDepthWrite == Renderable::D_On);
      if (rable.bFilled) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
      if (rable.fPolygonOffset != 0)
      {
        glPolygonOffset(rable.fPolygonOffset, rable.fPolygonOffset);
        glEnable(GL_POLYGON_OFFSET_FILL);
      }
      if (rable.fStippleFactor > 0)
      {
        glLineStipple(rable.fStippleFactor, rable.fStipplePattern);
        glEnable(GL_LINE_STIPPLE);
      }
    }
    ~DrawState() { if (fOn) glPopAttrib(); }
  };

  // Replaces the render state's pipeline state with a draw's own state, or with a sky's fixed state, as DrawState
  // sets them.
  void own_state(GLShaderNS::PipelineState& ps, const Renderable& rable)
  {
    if (rable.fPlace == Renderable::P_Sky)
    {
      ps.fDepthTest  = ps.fDepthWrite = ps.fCull = ps.fBlend = false;
      ps.fFrontMode  = ps.fBackMode = GL_FILL;
      ps.fDepthClamp = true;
      return;
    }
    if (rable.fCull == Renderable::C_None) ps.fCull = false;
    if (rable.fCull == Renderable::C_Back || rable.fCull == Renderable::C_Front)
    {
      ps.fCull     = true;
      ps.fCullMode = rable.fCull == Renderable::C_Back ? GL_BACK : GL_FRONT;
    }
    if (rable.fBlend == Renderable::B_Off) ps.fBlend = false;
    if (rable.fBlend == Renderable::B_Alpha || rable.fBlend == Renderable::B_Premultiplied)
    {
      ps.fBlend    = true;
      ps.fBlendSrc = rable.fBlend == Renderable::B_Alpha ? GL_SRC_ALPHA : GL_ONE;
      ps.fBlendDst = GL_ONE_MINUS_SRC_ALPHA;
      ps.fBlendEq  = GL_FUNC_ADD;
    }
    if (rable.fDepthWrite != Renderable::D_RenderState) ps.fDepthWrite = rable.fDepthWrite == Renderable::D_On;
    if (rable.bFilled) ps.fFrontMode = ps.fBackMode = GL_FILL;
    if (rable.fPolygonOffset != 0) ps.fPolygonOffset = rable.fPolygonOffset;
    if (rable.fStippleFactor > 0)
    {
      ps.fStippleFactor  = rable.fStippleFactor;
      ps.fStipplePattern = rable.fStipplePattern;
    }
  }

  // Whether faces in line or point mode can show, with the draw's own state replacing the render state's.
  bool own_unfilled(GLShaderNS::PipelineState ps, const Renderable& rable)
  {
    own_state(ps, rable);
    return ps.UnfilledFacesShow(rable.bOpen);
  }
}

namespace
{
  // The clip planes of a render state in the frame of the draw records, the global ones less the camera origin.
  void scope_planes(const RnrRenderState& st, const Double_t* origin, Float_t (*planes)[4])
  {
    for (size_t i = 0; i < st.fClipPlanes.size() && i < 6; ++i)
    {
      const std::array<Double_t, 4> &c = st.fClipPlanes[i];
      for (int j = 0; j < 3; ++j) planes[i][j] = c[j];
      planes[i][3] = c[3] + c[0] * origin[0] + c[1] * origin[1] + c[2] * origin[2];
    }
  }

  // Two floats for every vertex of pos.
  bool uv_per_vertex(const REveRenderData& rd)
  {
    const REveRenderData::Entry *uv = rd.Find("uv"), *pos = rd.Find("pos");
    return uv && pos && uv->GetType() == REveRenderData::EType::kF32 && uv->GetItemSize() == 2 && uv->Count() > 0 &&
           uv->Count() == pos->Count();
  }
}

const RnrRenderState* GLRenderQueue::RenderStateOf(Int_t rs)
{
  if (rs < 0 || rs >= (Int_t) mRenderStates.size() || mRenderStates[rs].fRender != fRD.mRnrCount) return 0;
  return &mRenderStates[rs].fState;
}

GLRenderQueue::RenderState& GLRenderQueue::GetRenderState(Int_t rs, UChar_t extra_bits)
{
  // The values at the render state's first renderable in this render: the later ones have equal stack tops and lamps.
  while ((Int_t) mRenderStates.size() <= rs) mRenderStates.emplace_back();
  RenderState &L = mRenderStates[rs];
  if (L.fRender == fRD.mRnrCount) return L;
  L.fRender = fRD.mRnrCount;

  RnrRenderState &st = L.fState;
  fRD.mStateTracker.RenderStateValues(st);

  ZGlass* const *bl  = st.Lenses(ZGlBlending::GlassInfo());
  ZGlass* const *lm  = st.Lenses(ZGlLightModel::GlassInfo());
  ZGlass* const *mat = st.Lenses(ZGlMaterial::GlassInfo());
  st.fTracked[0] = st.fTracked[1] = 0;
  if (mat) TrackedColours(mat, st.fTracked);
  // The extra bits join the colours of the faces the material tracks, or of both faces when the material tracks none.
  L.fExtraTrackedColorBits = extra_bits;
  const bool none = ! (st.fTracked[0] | st.fTracked[1]);
  for (int k = 0; k < 2; ++k) if (none || st.fTracked[k]) st.fTracked[k] |= extra_bits;
  L.fFallback = -1;
  L.bUnfilled = L.bUnfilledOpen = false;
  L.bOpaque   = false;
  if ( ! bl || ! lm || ! mat)
  {
    L.fFallback = GLRnrDriver::FR_NoStack;
    return L;
  }
  const ZGlBlending   &blend = *static_cast<ZGlBlending*>(bl[0]);
  const ZGlLightModel &limo  = *static_cast<ZGlLightModel*>(lm[0]);
  PipelineState ps;
  GetPipelineState(blend, limo, ps);
  // Polygon mode acts on faces only: draws of faces fall back.
  L.bUnfilled     = ps.UnfilledFacesShow();
  L.bUnfilledOpen = ps.UnfilledFacesShow(true);
  L.fPS           = ps;
  // Only GL holds a frozen colour, and the draws of another render state can change it.
  if (HasFrozenColour(mat)) L.fFallback = GLRnrDriver::FR_FrozenColour;
  L.bFlat = limo.GetShadeModel() == GL_FLAT;
  L.bOpaque = ! ps.fBlend && ps.fDepthTest && ps.fDepthWrite && (ps.fDepthFunc == GL_LESS || ps.fDepthFunc == GL_LEQUAL);
  return L;
}

HTransD GLRenderQueue::global_of(const Renderable& rable)
{
  switch (rable.fPlace)
  {
    case Renderable::P_Sky:
    case Renderable::P_Pixels:   return rable.fLocal;
    case Renderable::P_Anchored: return fRD.ToGCS();
    default:                     return fRD.ToGCS() * rable.fLocal;
  }
}

void GLRenderQueue::set_world_transform(Renderable& rable, Int_t rs, bool fade, bool global_set)
{
  rable.fRenderState = rs;
  rable.fCameraIndex = rable.fPlace == Renderable::P_Pixels ? fRD.pixel_camera() : fRD.top_camera();
  if ( ! global_set) rable.fGlobal = global_of(rable);
  if ( ! fade) return;
  const ZGlColorFader &fader = fRD.ColorFader();
  const ZColor        &fac   = fader.RefColorFac();
  rable.fColor.rgba(rable.fColor.r() * fac.r(), rable.fColor.g() * fac.g(), rable.fColor.b() * fac.b(),
                  rable.fColor.a() * fac.a());
  rable.fLineWidth *= fader.GetLineWidthFac();
  rable.fPointSize *= fader.GetPointSizeFac();
}

void GLRenderQueue::BeginReceiver(RnrRenderableReceiver* r)
{
  fRD.mReceiver = r;
  if ( ! fRD.mReceiver) return;
  RnrView v;
  v.fCamera = fRD.mCamera;
  v.fWidth  = fRD.mWidth;
  v.fHeight = fRD.mHeight;
  GLfloat c[4];
  glGetFloatv(GL_COLOR_CLEAR_VALUE, c);
  v.fBackground.rgba(c[0], c[1], c[2], c[3]);
  fRD.mReceiver->BeginRender(v);
}

bool GLRenderQueue::FallBack(Renderable* const* parts, Int_t n, Int_t reason)
{
  if (fRD.mReceiver && ! fRD.bInDLRebuild)
  {
    const Int_t rs = fRD.mStateTracker.CurrentRenderState();
    for (Int_t i = 0; rs >= 0 && i < n; ++i)
    {
      if (parts[i]->bPickOnly) continue;
      // Places a copy, so that the renderer's renderable stays as the renderer made it.
      Renderable r(*parts[i]);
      set_world_transform(r, rs, r.fKind == Renderable::K_Stroke || ! r.fMesh->Find("col"));
      fRD.mRenderQueue.push_back({ r, true, -1 });
      mDrawCommands->emplace_back();
      FeedReceiver(fRD.mRenderQueue.back().fRenderable);
    }
  }
  return reason >= 0 ? fRD.count_fallback(reason) : false;
}

void GLRenderQueue::FeedReceiver(const Renderable& rable)
{
  // Points of no size of their own are drawn at GL's point size, which the receiver gets in their place.
  if (rable.fPointSize <= 0 && rable.fKind != Renderable::K_Stroke &&
      mesh_prim(*rable.fMesh) == REveRenderData::EPrim::kPoints)
  {
    Renderable r(rable);
    glGetFloatv(GL_POINT_SIZE, &r.fPointSize);
    fRD.mReceiver->ReceiveRenderable(r, GetRenderState(r.fRenderState).fState);
    return;
  }
  fRD.mReceiver->ReceiveRenderable(rable, GetRenderState(rable.fRenderState).fState);
}

int GLRenderQueue::CheckPart(Renderable& rable, const RenderState& L, GLDrawPart& p, bool depth_off)
{
  if ( ! mResourceCache) mResourceCache = GLResourceCache::Acquire(fRD.mEye);
  p.bStroke = rable.fKind == Renderable::K_Stroke;
  if (p.bStroke && (rable.fAlong < 1 || rable.fAround < 1)) return GLRnrDriver::FR_NoSteps;
  // A sky fills its faces itself.
  const bool sky = rable.fPlace == Renderable::P_Sky;
  PipelineState ps = L.fPS;
  if (depth_off) ps.fDepthWrite = false;
  const bool unfilled = rable.OwnState() ? own_unfilled(ps, rable) : depth_off ? ps.UnfilledFacesShow(rable.bOpen) :
                        rable.bOpen ? L.bUnfilledOpen : L.bUnfilled;
  if (unfilled && ! sky && (p.bStroke || draws_faces(*rable.fMesh))) return GLRnrDriver::FR_PolygonMode;
  // A colour per vertex takes the place of the draw's colour. The bound mesh was looked at when it was bound.
  p.bColours = ! p.bStroke && (fRD.bBatchOpen && rable.fMesh == mBoundMesh && rable.fMeshStamp == mBoundMeshStamp ?
                               bBoundColours : rable.fMesh->Find("col") != 0);
  // The colour texture; one with neither a name nor texels on the CPU draws untextured, as GL 1 with GL_TEXTURE_2D off.
  p.fOwn = rable.fTex[Renderable::TR_Color];
  if (p.fOwn && p.fOwn->fName == 0 && p.fOwn->Version() == 0) p.fOwn = 0;
  if (p.fOwn)
  {
    // A stroke's points carry U and V.
    if ( ! p.bStroke && ! uv_per_vertex(*rable.fMesh)) return GLRnrDriver::FR_TexNoUV;
    if (p.fOwn->fEnv == RnrTexture::E_Decal && ! p.fOwn->DecalDefined()) return GLRnrDriver::FR_TexDecal;
  }
  const bool flat = rable.fShade == Renderable::S_RenderState ? L.bFlat : rable.fShade == Renderable::S_Flat;
  const bool unlit = rable.bUnlit || rable.InPixels();
  p.fVariant = (flat ? 1 : 0) | (p.bColours ? 2 : 0) | (unlit ? 4 : 0) | (p.fOwn ? 16 : 0);
  if ( ! mResourceCache->Program(p.bStroke, p.fVariant)) return GLRnrDriver::FR_NoShader;
  // The normal matrix inverts the model, which a scale or a size of zero makes singular. A sky and a draw in pixels
  // keep their local transform as the model, without the origin; an anchored draw's model is its anchor's frame.
  p.fPerDraw = BlockPerDraw {};
  // The global transform is computed once here; ListPart's set_world_transform takes it from rable.
  rable.fGlobal = global_of(rable);
  HTransD model = rable.fGlobal;
  const bool lens = rable.fPlace == Renderable::P_Lens;
  if (lens || rable.fPlace == Renderable::P_Anchored)
    for (int i = 0; i < 3; ++i) model.CM(i,3) -= fRD.mCameraOrigin[i];
  if ( ! PerDrawBlock(model, rable.fColor, ZColor(1, 1, 1, 1), p.fPerDraw)) return GLRnrDriver::FR_Singular;
  if (rable.fPlace == Renderable::P_Pixels)
  {
    p.fPerDraw.fPlace[0] = 1;
  }
  else if (rable.fPlace == Renderable::P_Anchored)
  {
    p.fPerDraw.fPlace[0] = 2;
    p.fPerDraw.fPlace[1] = rable.fAnchorDepth;
    p.fPerDraw.fPlace[2] = rable.fLocal.CM(0,3);
    p.fPerDraw.fPlace[3] = rable.fLocal.CM(1,3);
  }
  RNR_INSTRUMENT(if (fRD.mValidation && lens) fRD.mValidation->CheckPerDrawView(rable, model));
  return -1;
}

void GLRenderQueue::ListPart(Renderable& rable, Int_t rs, bool opaque, GLDrawPart& p, UChar_t pass, bool depth_off)
{
  if (rable.bPickOnly) pass = RnrDriver::TP_None;
  GLDrawCommand r {};
  if (p.fOwn)
  {
    r.fTex.fName[Renderable::TR_Color] = p.fOwn->fName;
    if (p.fOwn->Version()) r.fTex.fCpu[Renderable::TR_Color] = p.fOwn;
    TextureBlock(*p.fOwn, rable.fUVScale, rable.fUVOffset, rable.fText, r.fTex.fBlock);
    RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckOwnTexture(*p.fOwn));
  }
  set_world_transform(rable, rs, ! p.bColours, true);
  BlockPerDraw &bd = p.fPerDraw;
  bd.fColor[0] = rable.fColor.r();
  bd.fColor[1] = rable.fColor.g();
  bd.fColor[2] = rable.fColor.b();
  bd.fColor[3] = rable.fColor.a();
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckListed(rable));
  // A pick render's items are not drawn in it, but by the ID pass after it.
  if ( ! fRD.bInPicking && ! rable.bPickOnly) ++mCounts[RC_Drawn];
  RNR_INSTRUMENT(if (fRD.bCensus) fRD.mCensus->CountRenderable());
  r.fPart   = p;
  r.bOpaque = opaque && pass == RnrDriver::TP_None;
  RNR_INSTRUMENT(if (fRD.mValidation) r.fHash = GLValidation::ItemHash(*rable.fMesh, rable.fRanges, rable.fNRanges));
  if (pass != RnrDriver::TP_None || fRD.bInPicking || fRD.bQueuePickable)
  {
    // GL's widths as the state stack has them, which validation confirms at each draw.
    const ZGlBlending   &b = fRD.mStateTracker.BlendTop();
    const ZGlColorFader &f = fRD.PeekColorFader();
    r.fLineWidth = b.GetLineWidth() * f.GetLineWidthFac();
    r.fPointSize = b.GetPointSize() * f.GetPointSizeFac();
  }
  if (pass != RnrDriver::TP_None)
  {
    RNR_INSTRUMENT(if (fRD.bMeasureDraws) r.fMeasured = fRD.mStateStats->OpenDraw());
    ++fRD.mTransparentCount;
    RNR_INSTRUMENT(if (fRD.bCensus) fRD.mCensus->CountTransparent());
  }
  fRD.mRenderQueue.push_back({ rable, false, pipeline_state(rable, mRenderStates[rs], depth_off) });
  RnrRenderItem &it = fRD.mRenderQueue.back();
  if (rable.fRanges)
  {
    it.fRangesAt = fRD.mQueueRanges.size();
    fRD.mQueueRanges.insert(fRD.mQueueRanges.end(), rable.fRanges, rable.fRanges + 2 * rable.fNRanges);
  }
  it.fPass = pass;
  if (pass != RnrDriver::TP_None) std::copy(fRD.mOpPoint, fRD.mOpPoint + 3, it.fPoint);
  mDrawCommands->push_back(r);
}

Int_t GLRenderQueue::pipeline_state(const Renderable& rable, const RenderState& L, bool depth_off)
{
  // The key packs a sky in bit 0, the stipple pattern in bits 1 to 16 and its factor in 17 to 25, and filled faces in
  // bit 26. The draw's own depth writes, blending and culling take two bits each from bit 27, the transparent pass's
  // depth writes off bit 33, the polygon offset plus 8 in bits 34 to 37; the render state starts at 38.
  const bool      sky = rable.fPlace == Renderable::P_Sky;
  const ULong64_t fac = rable.fStippleFactor > 0 ? std::min(rable.fStippleFactor, 256) : 0;
  const ULong64_t off = std::min(std::max(rable.fPolygonOffset, -8), 7) + 8;
  const ULong64_t own = sky ? 1 : (fac ? (ULong64_t) rable.fStipplePattern << 1 : 0) | fac << 17 |
                                  (ULong64_t) rable.bFilled << 26 | (ULong64_t) rable.fDepthWrite << 27 |
                                  (ULong64_t) rable.fBlend << 29 | (ULong64_t) rable.fCull << 31 | off << 34;
  const ULong64_t key = (ULong64_t) rable.fRenderState << 38 | (ULong64_t) depth_off << 33 | own;
  auto [i, fresh] = mPipelineStateIds.try_emplace(key);
  if ( ! fresh && i->second.fRender == fRD.mRnrCount) return i->second.fId;
  GLShaderNS::PipelineState ps = L.fPS;
  if (depth_off) ps.fDepthWrite = false;
  own_state(ps, rable);
  mPipelineStates.push_back(ps);
  i->second = PipelineStateId { fRD.mRnrCount, (Int_t) mPipelineStates.size() - 1 };
  return i->second.fId;
}

void GLRenderQueue::BeginBatch()
{
  if (mBatchRender != fRD.mRnrCount)
  {
    // A pupil's context can be made anew, as when it goes full screen; the buffers are in the share group.
    if (mVAO == 0 || ! glIsVertexArray(mVAO))
    {
      glCreateVertexArrays(1, &mVAO);
      StrokeFormat(mVAO);
      mBoundMesh  = mBoundPoints = 0;
      mVAOAttribs = 0;
    }
    if (mUBO[0] == 0)
    {
      const size_t sizes[5] = { sizeof(BlockRender), sizeof(BlockPerDraw), sizeof(BlockGlass), sizeof(BlockTexture),
                                sizeof(BlockRender) };
      glCreateBuffers(5, mUBO);
      for (int i = 0; i < 5; ++i) glNamedBufferData(mUBO[i], sizes[i], 0, GL_DYNAMIC_DRAW);
      const BlockGlass bg {};
      glNamedBufferSubData(mUBO[2], 0, sizeof(bg), &bg);
    }
    if ( ! fRD.bInPicking) ++mCounts[RC_Renders];
    mBatchRender = fRD.mRnrCount;
    mBlockCamera = mSkyCamera = -1;
    if (mInstancingGL < 0)
    {
      GLint n = 0;
      glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &n);
      // The instanced program asks for the extension, also under GL 4.6.
      mInstancingGL = n > 0 && GLEW_ARB_shader_draw_parameters;
      if ( ! mInstancingGL)
        printf("GLRnrDriver instancing needs a shader storage block in the vertex stage and "
               "GL_ARB_shader_draw_parameters; not here.\n");
    }
  }
  // The driver flushes at a push and a pop of a camera.
  mBatchCamera   = fRD.top_camera();
  fRD.bBatchOpen = true;
}

void GLRenderQueue::render_block()
{
  if (mBatchCamera == mBlockCamera) return;
  const GLRnrDriver::RenderCamera &c = fRD.mRenderCameras[mBatchCamera];
  BlockRender br {};
  RenderBlock(c.fProjBase, c.fCamera.fProjection.ProjectionMatrix(), c.fOriginView, fRD.mWidth, fRD.mHeight,
              fRD.bFloatRange, br);
  glNamedBufferSubData(mUBO[0], 0, sizeof(br), &br);
  mBlockCamera = mBatchCamera;
  ++mCounts[RC_RenderUploads];
}

void GLRenderQueue::bind_batch()
{
  render_block();
  glBindVertexArray(mVAO);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, mUBO[0]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_PerDraw, mUBO[1]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Glass,   mUBO[2]);
  if (mUniformRing) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, InstanceBinding, mUniformRing);
  bBaseWidths  = false;
  bColNegative = false;
  // The flush bound 0 on the units it used; a glPopAttrib since restored what was bound before, 0 as well.
  std::fill(mUnitName, mUnitName + Renderable::TR_N, 0);
  mUnitsUsed   = 0;
  // The vertex array keeps the mesh and a stroke's points bound in it; nothing else binds it.
  mBoundProgram     = 0;
  mBoundRenderState = -1;
  bBatchBound       = true;
}

void GLRenderQueue::base_widths()
{
  if (bBaseWidths) return;
  glGetFloatv(GL_LINE_WIDTH, &mBaseLineWidth);
  glGetFloatv(GL_POINT_SIZE, &mBasePointSize);
  bBaseWidths = true;
}

void GLRenderQueue::Flush()
{
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->PostSegment(false));
  // The census does not count the batch's renderables as draws of the old way.
  RNR_INSTRUMENT(if (fRD.bCensus) fRD.mCensus->Suspend());
  draw_batch();
  RNR_INSTRUMENT(if (fRD.bCensus) fRD.mCensus->Resume());
  fRD.bBatchOpen = false;
  ++mCounts[RC_Flushes];
}

void GLRenderQueue::draw_batch()
{
  const Int_t first = fRD.mQueueFlushed, n = fRD.mRenderQueue.size();
  fRD.mQueueFlushed = n;
  // The ID pass after a pick render draws its items.
  if (fRD.bInPicking) return;
  // A traversal that throws ends with its batch undrawn. An item that fell back was drawn by its renderer and went to
  // a receiver at once; an item of the transparent pass waits for FlushTransparent.
  auto here = [this](Int_t i)
  {
    const RnrRenderItem &it = fRD.mRenderQueue[i];
    return ! it.bFallback && it.fPass == RnrDriver::TP_None && ! it.fRenderable.bPickOnly;
  };
  Int_t drawn = 0;
  for (Int_t i = first; i < n; ++i) drawn += here(i);
  if (drawn == 0 || std::uncaught_exceptions() > 0) return;
  bind_batch();
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->BeginBatch());
  RNR_INSTRUMENT(if (fRD.bCensus) fRD.mCensus->CountBatch());
  for (Int_t i = first; i < n; ++i)
  {
    if ( ! here(i)) continue;
    // Draws in pixels have a camera of their own; the open instanced draws were made with the one before.
    const Int_t camera = fRD.mRenderQueue[i].fRenderable.fCameraIndex;
    if (camera != mBatchCamera)
    {
      flush_instanced();
      mBatchCamera = camera;
      render_block();
    }
    draw_item(fRD.mRenderQueue[i], (*mDrawCommands)[i]);
  }
  flush_instanced();
  unbind_batch();
}

void GLRenderQueue::unbind_batch()
{
  // Texture bindings are attribute state: the old way's pushes are not to keep the new path's names.
  for (int k = 0; k < Renderable::TR_N; ++k)
    if (mUnitsUsed & (1u << k)) glBindTextureUnit(TextureUnit + k, 0);
  mUnitsUsed = 0;
  std::fill(mUnitName, mUnitName + Renderable::TR_N, 0);
  // The old way draws with no program and the default vertex array; the buffer bindings, which it does not read,
  // stay, and the next batch binds them again.
  glUseProgram(0);
  glBindVertexArray(0);
  // The colour gluSphere would have left in a material that colour material tracks.
  if (bLastColour)
  {
    glPushAttrib(GL_CURRENT_BIT);
    glColor4fv(mLastColour);
    glPopAttrib();
    bLastColour = false;
  }
  bBatchBound = false;
}

void GLRenderQueue::draw_item(const RnrRenderItem& it, const GLDrawCommand& r)
{
  GLResourceCache  &store   = *mResourceCache;
  const Renderable &rable   = it.fRenderable;
  const GLDrawPart &p       = r.fPart;
  const bool        stroke  = p.bStroke;
  const int         variant = p.fVariant;
  const Int_t       rs       = rable.fRenderState;
  const GLDrawTextures *texp = p.fOwn ? &r.fTex : 0;
  const BlockPerDraw &bd     = p.fPerDraw;
  const UInt_t       *ranges   = it.fRangesAt >= 0 ? &fRD.mQueueRanges[it.fRangesAt] : 0;
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckItem(rable, ranges, r.fHash));
  // Lit triangles leave their colour for Flush, as gluSphere leaves it in GL; a stroke leaves the colour
  // as it was, as a seed's old draw pops what it set, and so does a colour per vertex, as arrays leave it.
  if ( ! stroke && ! p.bColours)
  {
    for (int i = 0; i < 4; ++i) mLastColour[i] = bd.fColor[i];
    bLastColour = true;
  }
  // Under an opaque render state the order of draws decides only where faces lie on each other; under any other
  // render state only adjacent draws join, which an instanced call draws in their order.
  const bool own = rable.fPlace == Renderable::P_Sky || rable.OwnState();
  if (bInstancingOn && mInstancingGL > 0 && ! fRD.bMeasureDraws && ! stroke && ! ranges && ! own)
  {
    RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckPipelineState(rable, it.fPipelineState));
    add_instance(rable, rs, variant, bd, r.bOpaque, texp);
    return;
  }
  flush_instanced();
  DrawState _state(rable, fRD);
  // A sky is placed by the view's rotation alone, with a render block of its own.
  struct SkyBlock
  {
    GLRenderQueue *fQ;
    bool         bOn;
    SkyBlock(GLRenderQueue* q, bool on) : fQ(q), bOn(on)
    {
      if ( ! bOn) return;
      if (fQ->mBatchCamera != fQ->mSkyCamera)
      {
        const GLRnrDriver::RenderCamera &c = fQ->fRD.mRenderCameras[fQ->mBatchCamera];
        BlockRender br {};
        RenderBlock(c.fProjBase, c.fCamera.fProjection.ProjectionMatrix(), ViewRotation(fQ->fRD.mCamera.fView),
                    fQ->fRD.mWidth, fQ->fRD.mHeight, fQ->fRD.bFloatRange, br);
        glNamedBufferSubData(fQ->mUBO[4], 0, sizeof(br), &br);
        fQ->mSkyCamera = fQ->mBatchCamera;
        ++fQ->mCounts[RC_RenderUploads];
      }
      glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, fQ->mUBO[4]);
    }
    ~SkyBlock() { if (bOn) glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, fQ->mUBO[0]); }
  } _sky(this, rable.fPlace == Renderable::P_Sky);
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckPipelineState(rable, it.fPipelineState));
  // Without instancing, an instance of the instanced program, its per-draw block in the uniform ring.
  const Int_t first = mInstancingGL > 0 && ! stroke && ! ranges ? uniform_ring_alloc(1) : -1;
  if (first >= 0)
  {
    mUniformRingPtr[first] = bd;
    ++mCounts[RC_UniformRingWrites];
    draw_instanced(variant, rs, rable.fMesh, rable.fMeshStamp, rable.fLineWidth, rable.fPointSize, 1, first, &bd, texp);
    return;
  }
  if ( ! stroke)
  {
    draw_single(variant, rs, rable.fMesh, rable.fMeshStamp, bd, rable.fLineWidth, rable.fPointSize, ranges,
                rable.fNRanges, texp);
    return;
  }

  // A stroke's mesh is the unit patch of its steps, shared by all strokes with those; its points come apart.
  bind_draw(store.FindProgram(true, variant), rs, store.StrokePatch(rable.fAlong, rable.fAround), 0, true);
  bind_points(rable);
  if (texp) bind_tex(*texp);
  glNamedBufferSubData(mUBO[1], 0, sizeof(bd), &bd);
  ++mCounts[RC_PerDrawUploads];
  // The line width is the mods' state: given back at once, as the old draws pop it.
  if (rable.fLineWidth > 0) base_widths();
  const bool line_width = rable.fLineWidth > 0 && rable.fLineWidth != mBaseLineWidth;
  if (line_width) glLineWidth(rable.fLineWidth);
  if (mBoundIndexCount > 0 && mBoundSegments > 0)
    glDrawElementsInstanced(GL_TRIANGLES, mBoundIndexCount, mBoundIndexType, 0, mBoundSegments);
  ++mCounts[RC_DrawCalls];
  if (line_width) glLineWidth(mBaseLineWidth);
}

void GLRenderQueue::bind_tex(const GLDrawTextures& t)
{
  for (int k = 0; k < Renderable::TR_N; ++k)
  {
    // Texels on the CPU are uploaded here, at the draw, when their owner changed them.
    const GLuint name = t.fCpu[k] ? mResourceCache->Texture(t.fCpu[k], mCounts[RC_TexelUploads]) : t.fName[k];
    RNR_INSTRUMENT(if (fRD.mValidation && t.fCpu[k]) fRD.mValidation->CheckCpuTexture(*t.fCpu[k], name));
    if (name == mUnitName[k]) continue;
    glBindTextureUnit(TextureUnit + k, name);
    mUnitName[k] = name;
    mUnitsUsed  |= 1u << k;
    ++mCounts[RC_TexBinds];
  }
  static_assert(sizeof(mTexBlockLast) == sizeof(BlockTexture), "texture block");
  if (mTexBlockRender != fRD.mRnrCount)
  {
    // Nothing else binds the texture block's binding.
    glBindBufferBase(GL_UNIFORM_BUFFER, TextureBinding, mUBO[3]);
    mTexBlockRender = fRD.mRnrCount;
  }
  if ( ! bTexBlockLast || std::memcmp(mTexBlockLast, &t.fBlock, sizeof(BlockTexture)) != 0)
  {
    glNamedBufferSubData(mUBO[3], 0, sizeof(BlockTexture), &t.fBlock);
    std::memcpy(mTexBlockLast, &t.fBlock, sizeof(BlockTexture));
    bTexBlockLast = true;
    ++mCounts[RC_TexUploads];
  }
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckUnits("bind_tex", true));
}

void GLRenderQueue::bind_points(const Renderable& rable)
{
  if (rable.fMesh == mBoundPoints && rable.fMeshStamp == mBoundPointsStamp) return;
  const GLMesh  &gm = mResourceCache->Mesh(rable.fMesh, rable.fMeshStamp, mCounts[RC_MeshUploads]);
  const GLEntry *pe = gm.Instances();
  BindStrokePoints(mVAO, pe ? pe->fBuffer : 0);
  mBoundSegments    = pe ? std::max(pe->fNElements / pe->fItemSize - 1, 0) : 0;
  mBoundPoints      = rable.fMesh;
  mBoundPointsStamp = rable.fMeshStamp;
  ++mCounts[RC_PointBinds];
}

void GLRenderQueue::bind_program(GLuint prog)
{
  if (prog == mBoundProgram) return;
  glUseProgram(prog);
  mBoundProgram = prog;
  ++mCounts[RC_ProgramBinds];
}

void GLRenderQueue::bind_draw(GLuint prog, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp, bool stroke)
{
  bind_program(prog);
  if (rs != mBoundRenderState)
  {
    RenderState &L = mRenderStates[rs];
    if (L.fUploaded != fRD.mRnrCount)
    {
      if (L.fUBO[0] == 0)
      {
        glCreateBuffers(2, L.fUBO);
        glNamedBufferData(L.fUBO[0], sizeof(BlockScope),  0, GL_DYNAMIC_DRAW);
        glNamedBufferData(L.fUBO[1], sizeof(BlockLights), 0, GL_DYNAMIC_DRAW);
      }
      const RnrRenderState &st = L.fState;
      BlockScope  bs {};
      BlockLights bli {};
      ULong64_t   frozen = 0;
      ScopeBlock(*static_cast<ZGlBlending*>(st.Lenses(ZGlBlending::GlassInfo())[0]),
                 *static_cast<ZGlLightModel*>(st.Lenses(ZGlLightModel::GlassInfo())[0]),
                 st.Lenses(ZGlMaterial::GlassInfo()), bs, frozen);
      // The scope block takes colour material from st.fTracked, which can hold more colours than GL's mode.
      if (L.fExtraTrackedColorBits)
      {
        bs.fCmFlags[0] = 1;
        bs.fCmFlags[1] = (st.fTracked[0] ? 1 : 0) | (st.fTracked[1] ? 2 : 0);
        bs.fCmFlags[2] = st.fTracked[0] | st.fTracked[1];
      }
      scope_planes(st, fRD.mCameraOrigin, bs.fClipPlanes);
      LightsBlock(st.fLamps, bli);
      glNamedBufferSubData(L.fUBO[0], 0, sizeof(bs),  &bs);
      glNamedBufferSubData(L.fUBO[1], 0, sizeof(bli), &bli);
      mCounts[RC_ScopeUploads]     += 1;
      mCounts[RC_LightsUploads] += 1;
      L.fUploaded = fRD.mRnrCount;
    }
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Scope,  L.fUBO[0]);
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Lights, L.fUBO[1]);
    mBoundRenderState = rs;
    ++mCounts[RC_RenderStateBinds];
  }
  bind_mesh(mesh, stamp, stroke);
}

void GLRenderQueue::bind_mesh(const REveRenderData* mesh, TimeStamp_t stamp, bool stroke)
{
  if (mesh != mBoundMesh || stamp != mBoundMeshStamp)
  {
    const GLMesh  &gm  = mResourceCache->Mesh(mesh, stamp, mCounts[RC_MeshUploads]);
    const GLEntry *idx = gm.Index();
    // Locations 2 to 9 are a stroke's points, from the bindings BindStrokePoints sets.
    UInt_t attribs = stroke ? 0x3fcu : 0;
    bBoundColours = false;
    for (const GLEntry &e : gm.fEntries)
    {
      const GLint loc = AttribLocation(e.fTag);
      if (e.fRole != REveRenderData::ERole::kVertex || loc < 0) continue;
      glBindBuffer(GL_ARRAY_BUFFER, e.fBuffer);
      // Integers, as colours, are fractions of their range.
      glVertexAttribPointer(loc, e.fItemSize, e.fType, e.fType != GL_FLOAT, 0, 0);
      attribs |= 1u << loc;
      bBoundColours = bBoundColours || e.fTag == "col";
    }
    // Only the locations whose state in the vertex array differs.
    for (int loc = 0; loc <= MaxAttribLocation; ++loc)
    {
      const UInt_t bit = 1u << loc;
      if ( ! ((attribs ^ mVAOAttribs) & bit)) continue;
      if (attribs & bit)
        glEnableVertexAttribArray(loc);
      else
        glDisableVertexAttribArray(loc);
    }
    mVAOAttribs       = attribs;
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx ? idx->fBuffer : 0);
    const GLEntry *pos = idx ? 0 : gm.Find("pos");
    mBoundIndexCount  = idx ? idx->fNElements : 0;
    mBoundIndexType   = idx ? idx->fType : GL_NONE;
    mBoundPrim        = idx ? idx->fPrim : pos ? pos->fPrim : GL_TRIANGLES;
    mBoundVertexCount = pos ? pos->fNElements / pos->fItemSize : 0;
    mBoundMesh        = mesh;
    mBoundMeshStamp   = stamp;
    mBoundPoints      = 0;
    ++mCounts[RC_MeshBinds];
  }
}

void GLRenderQueue::draw_single(int variant, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp,
                              const BlockPerDraw& bd, Float_t line_width, Float_t point_size, const UInt_t* ranges,
                              Int_t n_ranges, const GLDrawTextures* tex)
{
  GLResourceCache &store = *mResourceCache;
  // A mesh without colours keeps a bound program that reads them; the draw's colour is then the attribute's value.
  const bool constant_colour = ! (variant & 2) && mBoundProgram != 0 &&
                               mBoundProgram == store.FindProgram(false, variant | 2);
  bind_draw(store.FindProgram(false, constant_colour ? variant | 2 : variant), rs, mesh, stamp, false);
  if (tex) bind_tex(*tex);
  glNamedBufferSubData(mUBO[1], 0, sizeof(bd), &bd);
  ++mCounts[RC_PerDrawUploads];
  // The line width and the point size are the mods' state: given back at once, as the old draws pop them.
  if (line_width > 0 || point_size > 0) base_widths();
  const bool lw = line_width > 0 && line_width != mBaseLineWidth;
  const bool ps = point_size > 0 && point_size != mBasePointSize;
  if (lw) glLineWidth(line_width);
  if (ps) glPointSize(point_size);
  if (constant_colour)
  {
    glVertexAttrib4fv(AttribLocation("col"), bd.fColor);
    bColNegative = false;
  }
  draw_bound(ranges, n_ranges);
  if (lw) glLineWidth(mBaseLineWidth);
  if (ps) glPointSize(mBasePointSize);
  ++mCounts[RC_DrawCalls];
}

void GLRenderQueue::draw_bound(const UInt_t* ranges, Int_t n_ranges)
{
  if (ranges)
  {
    const UInt_t isize = mBoundIndexType == GL_UNSIGNED_SHORT ? 2 : mBoundIndexType == GL_UNSIGNED_BYTE ? 1 : 4;
    const UInt_t total = std::max(mBoundIndexCount, 0);
    mRangeCounts.clear();
    mRangeOffsets.clear();
    for (Int_t i = 0; i < n_ranges; ++i)
    {
      const UInt_t first = ranges[2*i], n = first < total ? std::min(ranges[2*i + 1], total - first) : 0;
      if (n == 0) continue;
      mRangeCounts.push_back(n);
      mRangeOffsets.push_back((const void*) (size_t(first) * isize));
    }
    if ( ! mRangeCounts.empty())
      glMultiDrawElements(mBoundPrim, mRangeCounts.data(), mBoundIndexType, mRangeOffsets.data(), mRangeCounts.size());
  }
  else if (mBoundIndexCount > 0)
  {
    glDrawElements(mBoundPrim, mBoundIndexCount, mBoundIndexType, 0);
  }
  else if (mBoundVertexCount > 0)
  {
    glDrawArrays(mBoundPrim, 0, mBoundVertexCount);
  }
}

void GLRenderQueue::add_instance(const Renderable& rable, Int_t rs, int variant, const BlockPerDraw& bd, bool opaque,
                             const GLDrawTextures* tex)
{
  GLInstancedDraws &R = *mInstanced;
  auto equal = [&](const GLInstancedDraw& r)
  {
    return r.fMesh == rable.fMesh && r.fMeshStamp == rable.fMeshStamp && r.fRenderState == rs &&
           r.fVariant == variant && r.fLineWidth == rable.fLineWidth && r.fPointSize == rable.fPointSize &&
           ( ! tex || std::memcmp(&r.fTex, tex, sizeof(GLDrawTextures)) == 0);
  };
  // An opaque draw joins any equal opaque instanced draw; one that is not opaque only the in-order instanced draw,
  // which is open alone and holds the draws just before it.
  const bool may_join = opaque ? ! R.bInOrder : R.bInOrder;
  for (Int_t i = R.fN - 1; i >= 0 && may_join; --i)
  {
    if (equal(R.fDraws[i]))
    {
      R.fDraws[i].fInstances.push_back(bd);
      return;
    }
  }
  // The open instanced draws came before this draw: an in-order one is drawn before any draw that does not join it.
  if (R.bInOrder || ! opaque) flush_instanced();
  R.bInOrder = ! opaque;
  if (R.fN == (Int_t) R.fDraws.size()) R.fDraws.emplace_back();
  GLInstancedDraw &r = R.fDraws[R.fN++];
  r.fMesh        = rable.fMesh;
  r.fMeshStamp   = rable.fMeshStamp;
  r.fRenderState = rs;
  r.fVariant     = variant;
  r.fLineWidth   = rable.fLineWidth;
  r.fPointSize   = rable.fPointSize;
  if (tex) r.fTex = *tex;
  else     std::memset(&r.fTex, 0, sizeof(GLDrawTextures));
  r.fInstances.clear();
  r.fInstances.push_back(bd);
}

void GLRenderQueue::flush_instanced()
{
  GLInstancedDraws &R = *mInstanced;
  const Int_t n_instanced = R.fN;
  const bool  in_order = R.bInOrder;
  if (n_instanced == 0) return;
  R.fN       = 0;
  R.bInOrder = false;
  // A traversal that throws ends with its instanced draws undrawn.
  if (std::uncaught_exceptions() > 0) return;
  RNR_INSTRUMENT(const Int_t now = fRD.mValidation && ! bInTransparentPass ?
                                   fRD.mStateTracker.CurrentRenderState() : -1);

  // The per-draw blocks of all instanced draws to the uniform ring, each draw's after those of the draw before.
  Int_t n_all = 0;
  for (Int_t i = 0; i < n_instanced; ++i) n_all += R.fDraws[i].fInstances.size();
  Int_t first = uniform_ring_alloc(n_all);
  if (first < 0)
  {
    for (Int_t i = 0; i < n_instanced; ++i)
    {
      const GLInstancedDraw &r = R.fDraws[i];
      RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckInstancedDraw(r.fRenderState, now));
      for (const BlockPerDraw &bd : r.fInstances)
        draw_single(r.fVariant, r.fRenderState, r.fMesh, r.fMeshStamp, bd, r.fLineWidth, r.fPointSize, 0, 0,
                    r.fVariant & 16 ? &r.fTex : 0);
    }
    return;
  }
  BlockPerDraw *dst = mUniformRingPtr + first;
  for (Int_t i = 0; i < n_instanced; ++i)
    dst = std::copy(R.fDraws[i].fInstances.begin(), R.fDraws[i].fInstances.end(), dst);
  mCounts[RC_UniformRingWrites] += n_all;

  for (Int_t i = 0; i < n_instanced; ++i)
  {
    const GLInstancedDraw &r = R.fDraws[i];
    RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckInstancedDraw(r.fRenderState, now));
    const Int_t n = r.fInstances.size();
    draw_instanced(r.fVariant, r.fRenderState, r.fMesh, r.fMeshStamp, r.fLineWidth, r.fPointSize, n, first,
                   r.fInstances.data(), r.fVariant & 16 ? &r.fTex : 0);
    first += n;
    // An in-order instanced draw of one instance counts as a draw, not as an instanced draw.
    if (in_order && n == 1) continue;
    ++mCounts[RC_InstancedDraws];
    if (n > 1) ++mCounts[RC_MultiInstanceDraws];
  }
}

void GLRenderQueue::draw_instanced(int variant, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp,
                                 Float_t line_width, Float_t point_size, Int_t n, Int_t first,
                                 const BlockPerDraw* per_draw, const GLDrawTextures* tex)
{
  // Meshes with colours and without, so that the draws of a render state keep one program.
  const GLuint prog = mResourceCache->Program(false, (variant & ~2) | 8);
  if ( ! prog)
  {
    for (Int_t i = 0; i < n; ++i)
      draw_single(variant, rs, mesh, stamp, per_draw[i], line_width, point_size, 0, 0, tex);
    return;
  }
  bind_draw(prog, rs, mesh, stamp, false);
  if (tex) bind_tex(*tex);
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->CheckUniformRing());
  if ( ! bBoundColours && ! bColNegative)
  {
    glVertexAttrib4f(AttribLocation("col"), -1, -1, -1, -1);
    bColNegative = true;
  }
  if (line_width > 0 || point_size > 0) base_widths();
  const bool lw = line_width > 0 && line_width != mBaseLineWidth;
  const bool ps = point_size > 0 && point_size != mBasePointSize;
  if (lw) glLineWidth(line_width);
  if (ps) glPointSize(point_size);
  if (mBoundIndexCount > 0)
    glDrawElementsInstancedBaseInstance(mBoundPrim, mBoundIndexCount, mBoundIndexType, 0, n, first);
  else if (mBoundVertexCount > 0)
    glDrawArraysInstancedBaseInstance(mBoundPrim, 0, mBoundVertexCount, n, first);
  if (lw) glLineWidth(mBaseLineWidth);
  if (ps) glPointSize(mBasePointSize);
  ++mCounts[RC_DrawCalls];
}

Int_t GLRenderQueue::uniform_ring_alloc(Int_t n)
{
  if (mInstancingGL <= 0 || bUniformRingFailed || n <= 0) return -1;
  // A render's first per-draw block takes the next part, once the GPU is done with the render that wrote it before.
  if (mUniformRingRender != fRD.mRnrCount || mUniformRingPart < 0)
  {
    mUniformRingRender = fRD.mRnrCount;
    mUniformRingPart   = (mUniformRingPart + 1) % UniformRingParts;
    mUniformRingUsed   = 0;
    GLsync &f = mUniformRingFence[mUniformRingPart];
    if (f)
    {
      if (glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 0) == GL_TIMEOUT_EXPIRED)
      {
        ++mCounts[RC_UniformRingWaits];
        const auto t0 = std::chrono::steady_clock::now();
        glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 10000000000ull);
        mUniformRingWaitTime += std::chrono::duration<Double_t>(std::chrono::steady_clock::now() - t0).count();
      }
      glDeleteSync(f);
      f = 0;
    }
  }
  if ( ! mUniformRing || mUniformRingUsed + n > mUniformRingPartSize)
  {
    // A larger uniform ring, from a small one, so that the proofs grow it. The draws issued from the old one have it
    // still, as GL deletes a buffer once they are done.
    const Int_t size = std::max(std::max(2 * mUniformRingPartSize, 2 * (mUniformRingUsed + n)), 64);
    free_uniform_ring();
    const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    const GLsizeiptr bytes = UniformRingParts * (GLsizeiptr) size * sizeof(BlockPerDraw);
    glCreateBuffers(1, &mUniformRing);
    glNamedBufferStorage(mUniformRing, bytes, 0, flags);
    mUniformRingPtr = static_cast<BlockPerDraw*>(glMapNamedBufferRange(mUniformRing, 0, bytes, flags));
    if ( ! mUniformRingPtr)
    {
      printf("GLRnrDriver could not map a buffer for good; lit renderables take a per-draw block each.\n");
      free_uniform_ring();
      bUniformRingFailed = true;
      return -1;
    }
    mUniformRingPartSize = size;
    mUniformRingPart     = 0;
    mUniformRingUsed     = 0;
    mUniformRingRender   = fRD.mRnrCount;
    if (bBatchBound) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, InstanceBinding, mUniformRing);
  }
  const Int_t first = mUniformRingPart * mUniformRingPartSize + mUniformRingUsed;
  mUniformRingUsed += n;
  return first;
}

void GLRenderQueue::free_uniform_ring()
{
  for (GLsync &f : mUniformRingFence)
  {
    if (f) glDeleteSync(f);
    f = 0;
  }
  if (mUniformRing)
  {
    glUnmapNamedBuffer(mUniformRing);
    glDeleteBuffers(1, &mUniformRing);
  }
  mUniformRing         = 0;
  mUniformRingPtr      = 0;
  mUniformRingPartSize = mUniformRingUsed = 0;
  mUniformRingPart     = -1;
}

void GLRenderQueue::DrawTransparent()
{
  // The items of the render's camera first, then those of each pushed camera as a group, in the order the cameras were
  // pushed. In a group, the in-order items in tree order, then the rest back to front in the group's camera's view.
  const UInt_t n = fRD.mRenderQueue.size();
  auto camera = [this](UInt_t i) { return fRD.mRenderQueue[i].fRenderable.fCameraIndex; };
  mTransparentByCamera.clear();
  for (UInt_t i = 0; i < n; ++i)
    if (fRD.mRenderQueue[i].fPass != RnrDriver::TP_None) mTransparentByCamera.push_back(i);
  if (fRD.mRenderCameras.size() > 1)
    std::stable_sort(mTransparentByCamera.begin(), mTransparentByCamera.end(),
                     [&](UInt_t a, UInt_t b) { return camera(a) < camera(b); });
  mTransparentOrder.clear();
  const UInt_t nt = mTransparentByCamera.size();
  for (UInt_t g = 0, e = 0; g < nt; g = e)
  {
    const Int_t   c = camera(mTransparentByCamera[g]);
    const HTransD &v = fRD.mRenderCameras[c].fCamera.fView;
    mTransparentKeys.clear();
    mTransparentIdx.clear();
    for (e = g; e < nt && camera(mTransparentByCamera[e]) == c; ++e)
    {
      const UInt_t         i  = mTransparentByCamera[e];
      const RnrRenderItem &it = fRD.mRenderQueue[i];
      if (it.fPass == RnrDriver::TP_Ordered)
      {
        mTransparentOrder.push_back(i);
        continue;
      }
      const Float_t z = v.CM(2,0)*it.fPoint[0] + v.CM(2,1)*it.fPoint[1] + v.CM(2,2)*it.fPoint[2] + v.CM(2,3);
      // Distance along the view is -z; map the float to a monotone key, inverted for descending.
      const UInt_t u   = std::bit_cast<UInt_t>(-z);
      const UInt_t key = (u & 0x80000000u) ? ~u : (u | 0x80000000u);
      mTransparentKeys.push_back(~key);
      mTransparentIdx.push_back(i);
    }
    // Both sorts are stable, so the parts of an op, which share its point, stay in their order. The radix sort's fixed
    // cost of its histograms made std::stable_sort faster below about 256 keys (measured, g++ -O2).
    const UInt_t ns = mTransparentKeys.size();
    if (ns >= 256)
    {
      mTransparentRadix.Sort(mTransparentKeys, mTransparentRanks);
    }
    else
    {
      mTransparentRanks.resize(ns);
      for (UInt_t i = 0; i < ns; ++i) mTransparentRanks[i] = i;
      std::stable_sort(mTransparentRanks.begin(), mTransparentRanks.end(),
                       [this](UInt_t a, UInt_t b) { return mTransparentKeys[a] < mTransparentKeys[b]; });
    }
    for (UInt_t r : mTransparentRanks) mTransparentOrder.push_back(mTransparentIdx[r]);
  }

  // The items draw from their render states and pipeline states; one push keeps GL as the scene left it for the
  // overlay. The census does not count them as draws of the old way.
  struct PassGuard
  {
    GLRenderQueue *fQ;
    PassGuard(GLRenderQueue* q) : fQ(q)
    {
      RNR_INSTRUMENT(if (fQ->fRD.bCensus) fQ->fRD.mCensus->Suspend());
      glPushAttrib(GL_ALL_ATTRIB_BITS);
      fQ->bInTransparentPass = true;
    }
    ~PassGuard()
    {
      fQ->bInTransparentPass = fQ->fRD.bBatchOpen = false;
      glPopAttrib();
      RNR_INSTRUMENT(if (fQ->fRD.bCensus) fQ->fRD.mCensus->Resume());
    }
  } _flush { this };
  // Each item clips by the planes of its render state, whatever GL has on after the scene; a render state without
  // planes has zeros, which clip nothing.
  for (int i = 0; i < 6; ++i) glEnable(GL_CLIP_DISTANCE0 + i);
  BeginBatch();
  if ( ! mTransparentOrder.empty()) mBatchCamera = camera(mTransparentOrder.front());
  bind_batch();
  RNR_INSTRUMENT(if (fRD.mValidation) fRD.mValidation->BeginBatch());
  RNR_INSTRUMENT(if (fRD.bCensus) fRD.mCensus->CountBatch());
  TransparentCache cache;
  RNR_INSTRUMENT(Int_t measured = -1);
  for (UInt_t o : mTransparentOrder)
  {
    const RnrRenderItem &it = fRD.mRenderQueue[o];
    const GLDrawCommand &r = (*mDrawCommands)[o];
    if (fRD.mTraceFile) fRD.trace_op(it.fRenderable.fRnr, "transparent");
    if (it.fRenderable.fCameraIndex != mBatchCamera)
    {
      // The open instanced draws were made with the camera before.
      flush_instanced();
      mBatchCamera = it.fRenderable.fCameraIndex;
      render_block();
    }
    transparent_state(it, r, cache);
    RNR_INSTRUMENT(if (fRD.bMeasureDraws) fRD.mStateStats->TransparentItem(r.fMeasured, measured));
    draw_item(it, r);
  }
  flush_instanced();
  RNR_INSTRUMENT(if (fRD.bMeasureDraws) fRD.mStateStats->CloseQueries());
  unbind_batch();
}

void GLRenderQueue::transparent_state(const RnrRenderItem& it, const GLDrawCommand& r, TransparentCache& c)
{
  // What differs from the item before: its pipeline state, its render state's blend colour and smoothing, GL's
  // widths. The open instanced draws were drawn under the state before.
  const bool ps = it.fPipelineState != c.fPipelineState, rs = it.fRenderable.fRenderState != c.fRenderState;
  const bool widths = r.fLineWidth != c.fLineWidth || r.fPointSize != c.fPointSize;
  if ( ! ps && ! rs && ! widths) return;
  flush_instanced();
  auto cap = [](GLenum e, bool on) { if (on) glEnable(e); else glDisable(e); };
  if (ps)
  {
    const GLShaderNS::PipelineState &k = mPipelineStates[it.fPipelineState];
    const GLShaderNS::PipelineState *w = c.fPipelineState >= 0 ? &mPipelineStates[c.fPipelineState] : 0;
    if ( ! w || k.fBlend != w->fBlend) cap(GL_BLEND, k.fBlend);
    if ( ! w || k.fBlendSrc != w->fBlendSrc || k.fBlendDst != w->fBlendDst) fRD.BlendFunc(k.fBlendSrc, k.fBlendDst);
    if ( ! w || k.fBlendEq != w->fBlendEq) glBlendEquation(k.fBlendEq);
    if ( ! w || k.fDepthTest != w->fDepthTest) cap(GL_DEPTH_TEST, k.fDepthTest);
    if ( ! w || k.fDepthFunc != w->fDepthFunc) glDepthFunc(k.fDepthFunc);
    if ( ! w || k.fDepthWrite != w->fDepthWrite) glDepthMask(k.fDepthWrite);
    if ( ! w || k.fCull != w->fCull) cap(GL_CULL_FACE, k.fCull);
    if ( ! w || k.fCullMode != w->fCullMode) glCullFace(k.fCullMode);
    if ( ! w || k.fFrontFace != w->fFrontFace) glFrontFace(k.fFrontFace);
    if ( ! w || k.fFrontMode != w->fFrontMode) glPolygonMode(GL_FRONT, k.fFrontMode);
    if ( ! w || k.fBackMode != w->fBackMode) glPolygonMode(GL_BACK, k.fBackMode);
    if ( ! w || k.fDepthClamp != w->fDepthClamp) cap(GL_DEPTH_CLAMP, k.fDepthClamp);
    if ( ! w || k.fPolygonOffset != w->fPolygonOffset)
    {
      cap(GL_POLYGON_OFFSET_FILL, k.fPolygonOffset != 0);
      if (k.fPolygonOffset != 0) glPolygonOffset(k.fPolygonOffset, k.fPolygonOffset);
    }
    if ( ! w || k.fStippleFactor != w->fStippleFactor || k.fStipplePattern != w->fStipplePattern)
    {
      cap(GL_LINE_STIPPLE, k.fStippleFactor > 0);
      if (k.fStippleFactor > 0) glLineStipple(k.fStippleFactor, k.fStipplePattern);
    }
    c.fPipelineState = it.fPipelineState;
  }
  if (rs)
  {
    const RnrRenderState &st    = mRenderStates[it.fRenderable.fRenderState].fState;
    const ZGlBlending   &b      = *static_cast<ZGlBlending*>(st.Lenses(ZGlBlending::GlassInfo())[0]);
    const ZColor         k      = b.GetBConstCol();
    const Float_t        col[4] = { k.r(), k.g(), k.b(), k.a() };
    const bool           was    = c.bRenderStateSet;
    if ( ! was || ! std::equal(col, col + 4, c.fBlendColor)) glBlendColor(col[0], col[1], col[2], col[3]);
    if ( ! was || b.GetPointHint() != c.fPointHint)        glHint(GL_POINT_SMOOTH_HINT, b.GetPointHint());
    if ( ! was || b.GetLineHint() != c.fLineHint)          glHint(GL_LINE_SMOOTH_HINT, b.GetLineHint());
    if ( ! was || b.GetPointSmooth() != c.bPointSmooth)    cap(GL_POINT_SMOOTH, b.GetPointSmooth());
    if ( ! was || b.GetLineSmooth() != c.bLineSmooth)      cap(GL_LINE_SMOOTH, b.GetLineSmooth());
    std::copy(col, col + 4, c.fBlendColor);
    c.fPointHint      = b.GetPointHint();
    c.fLineHint       = b.GetLineHint();
    c.bPointSmooth    = b.GetPointSmooth();
    c.bLineSmooth     = b.GetLineSmooth();
    c.bRenderStateSet = true;
    c.fRenderState    = it.fRenderable.fRenderState;
  }
  if (widths)
  {
    // GL refuses a width or a size of 0 or less, which a fader's factor can give; GL's is then kept.
    if (r.fLineWidth > 0) glLineWidth(r.fLineWidth);
    if (r.fPointSize > 0) glPointSize(r.fPointSize);
    glGetFloatv(GL_LINE_WIDTH, &mBaseLineWidth);
    glGetFloatv(GL_POINT_SIZE, &mBasePointSize);
    bBaseWidths  = true;
    c.fLineWidth = r.fLineWidth;
    c.fPointSize = r.fPointSize;
  }
}

void GLRenderQueue::FreeGLResources()
{
  if (mUBO[0]) glDeleteBuffers(5, mUBO);
  std::fill(mUBO, mUBO + 5, 0);
  mTexBlockRender = 0;
  bTexBlockLast   = false;
  free_uniform_ring();
  bUniformRingFailed = false;
  for (RenderState &L : mRenderStates)
  {
    if (L.fUBO[0]) glDeleteBuffers(2, L.fUBO);
    L.fUBO[0] = L.fUBO[1] = 0;
  }
  mVAO = 0;
  mBoundMesh  = mBoundPoints = 0;
  mVAOAttribs = 0;
  // The framebuffer, as the vertex array, goes with the pupil's context.
  if (mPickRB[0])
  {
    glDeleteRenderbuffers(3, mPickRB);
    glDeleteBuffers(1, &mPickRecords);
    glDeleteBuffers(1, &mPickDepths);
    glDeleteBuffers(2, mPickUBO);
  }
  mPickFBO = mPickRecords = mPickDepths = 0;
  std::fill(mPickRB, mPickRB + 3, 0);
  std::fill(mPickUBO, mPickUBO + 2, 0);
  mPickW = mPickH = 0;
  if (mResourceCache) mResourceCache->Release(true);
  mResourceCache = 0;
}

//==============================================================================
// Picking by ID
//==============================================================================

GLRenderQueue::PickKey GLRenderQueue::pick_key(UInt_t i)
{
  const RnrRenderItem &it    = fRD.mRenderQueue[i];
  const Renderable    &rable = it.fRenderable;
  const bool           stroke = rable.fKind == Renderable::K_Stroke;
  PickKey k {};
  k.fMesh   = rable.fMesh;
  k.fStamp  = rable.fMeshStamp;
  k.fCamera = rable.fCameraIndex;
  k.bAlone  = stroke || it.fRangesAt >= 0;
  const Int_t rs = rable.fRenderState;
  if ((Int_t) mPickPlaneIds.size() <= rs) mPickPlaneIds.resize(rs + 1, -1);
  if (mPickPlaneIds[rs] < 0)
  {
    std::array<Float_t, 24> p {};
    scope_planes(mRenderStates[rs].fState, fRD.mCameraOrigin, reinterpret_cast<Float_t (*)[4]>(p.data()));
    auto at = std::find(mPickPlanes.begin(), mPickPlanes.end(), p);
    mPickPlaneIds[rs] = at - mPickPlanes.begin();
    if (at == mPickPlanes.end()) mPickPlanes.push_back(p);
  }
  k.fPlanes = mPickPlaneIds[rs];
  const PipelineState &ps = mPipelineStates[it.fPipelineState];
  k.fCull      = ps.fCull ? ps.fCullMode : GL_NONE;
  k.fFrontFace = ps.fCull ? ps.fFrontFace : GL_CCW;
  pick_widths(i, k.fLineWidth, k.fPointSize);
  return k;
}

void GLRenderQueue::pick_widths(UInt_t i, Float_t& line, Float_t& point) const
{
  // Lines and points cover by their widths, GL's when they have none of their own; faces are filled.
  const Renderable &rable = fRD.mRenderQueue[i].fRenderable;
  const GLDrawCommand &r = (*mDrawCommands)[i];
  typedef REveRenderData::EPrim P;
  const P prim = rable.fKind == Renderable::K_Stroke ? P::kTriangles : mesh_prim(*rable.fMesh);
  line = point = 0;
  if (prim == P::kLines || prim == P::kLineStrip || prim == P::kLineLoop)
    line = rable.fLineWidth > 0 ? rable.fLineWidth : r.fLineWidth;
  if (prim == P::kPoints)
    point = rable.fPointSize > 0 ? rable.fPointSize : r.fPointSize;
}

bool GLRenderQueue::pick_in(const RnrFrustum& volume, UInt_t i) const
{
  const Renderable &r = fRD.mRenderQueue[i].fRenderable;
  Float_t ce[6];
  if (r.fKind == Renderable::K_Stroke || ! r.fMesh || ! r.fMesh->CtrExtBox(r.fMeshStamp, ce)) return true;
  Float_t line, point;
  pick_widths(i, line, point);
  return volume.Intersects(r.fGlobal, ce, 0.5f * std::max(line, point) + 1);
}

bool GLRenderQueue::begin_pick(Int_t w, Int_t h, UInt_t what)
{
  if (mPickRB[0] == 0)
  {
    glCreateRenderbuffers(3, mPickRB);
    glCreateBuffers(1, &mPickRecords);
    glCreateBuffers(1, &mPickDepths);
    glCreateBuffers(2, mPickUBO);
    glNamedBufferData(mPickUBO[0], sizeof(BlockScope), 0, GL_DYNAMIC_DRAW);
    glNamedBufferData(mPickUBO[1], sizeof(BlockPick), 0, GL_DYNAMIC_DRAW);
    // Bound in every mode, as the program declares them.
    glNamedBufferData(mPickRecords, sizeof(BlockPerDraw), 0, GL_STREAM_DRAW);
    glNamedBufferData(mPickDepths, 2 * sizeof(UInt_t), 0, GL_STREAM_READ);
  }
  // A framebuffer belongs to one context, and a pupil's context can be made anew.
  if (mPickFBO == 0 || ! glIsFramebuffer(mPickFBO))
  {
    glCreateFramebuffers(1, &mPickFBO);
    mPickW = mPickH = 0;
  }
  if (w != mPickW || h != mPickH)
  {
    glNamedRenderbufferStorage(mPickRB[0], GL_R32UI, w, h);
    glNamedRenderbufferStorage(mPickRB[1], GL_DEPTH_COMPONENT32F, w, h);
    glNamedRenderbufferStorage(mPickRB[2], GL_R32UI, w, h);
    glNamedFramebufferRenderbuffer(mPickFBO, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, mPickRB[0]);
    glNamedFramebufferRenderbuffer(mPickFBO, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, mPickRB[1]);
    glNamedFramebufferRenderbuffer(mPickFBO, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, mPickRB[2]);
    mPickW = w;
    mPickH = h;
  }
  if (glCheckNamedFramebufferStatus(mPickFBO, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
  {
    static bool s_warned = false;
    if ( ! s_warned) printf("GLRnrDriver picking by ID: the pick target of %d by %d is not complete.\n", w, h);
    s_warned = true;
    return false;
  }
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &mPickPrevFB[0]);
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &mPickPrevFB[1]);
  glPushAttrib(GL_ALL_ATTRIB_BITS);
  glBindFramebuffer(GL_FRAMEBUFFER, mPickFBO);
  // The triangles only in pass 2.
  const GLenum bufs[2] = { GL_COLOR_ATTACHMENT0, what == PW_SubIds ? (GLenum) GL_COLOR_ATTACHMENT1 : (GLenum) GL_NONE };
  glNamedFramebufferDrawBuffers(mPickFBO, 2, bufs);
  glNamedFramebufferReadBuffer(mPickFBO, GL_COLOR_ATTACHMENT0);
  glViewport(0, 0, w, h);
  // The draws are filled and plain; pick_state sets their culling and widths.
  for (GLenum c : { GL_SCISSOR_TEST, GL_BLEND, GL_DITHER, GL_STENCIL_TEST, GL_ALPHA_TEST, GL_CULL_FACE, GL_DEPTH_CLAMP,
                    GL_POLYGON_OFFSET_FILL, GL_POLYGON_OFFSET_LINE, GL_POLYGON_OFFSET_POINT, GL_POLYGON_STIPPLE,
                    GL_LINE_STIPPLE, GL_LINE_SMOOTH, GL_POINT_SMOOTH, GL_POLYGON_SMOOTH })
    glDisable(c);
  for (int i = 0; i < 6; ++i) glEnable(GL_CLIP_DISTANCE0 + i);
  glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glDepthMask(GL_TRUE);
  const GLuint  none = 0xffffffff;
  const GLfloat far  = 1;
  glClearBufferuiv(GL_COLOR, 0, &none);
  if (what == PW_SubIds) glClearBufferuiv(GL_COLOR, 1, &none);
  glClearBufferfv(GL_DEPTH, 0, &far);
  if (what == PW_DepthRange)
  {
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
  }
  else
  {
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
  }
  glBindVertexArray(mVAO);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Render,    mUBO[0]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_PerDraw,   mUBO[1]);
  glBindBufferBase(GL_UNIFORM_BUFFER, B_Scope,     mPickUBO[0]);
  glBindBufferBase(GL_UNIFORM_BUFFER, PickBinding, mPickUBO[1]);
  glBindBufferBase(GL_SHADER_STORAGE_BUFFER, InstanceBinding,  mPickRecords);
  glBindBufferBase(GL_SHADER_STORAGE_BUFFER, PickDepthBinding, mPickDepths);
  const BlockPick bp { { what, 0, 0, 0 } };
  glNamedBufferSubData(mPickUBO[1], 0, sizeof(bp), &bp);
  mBoundProgram = 0;
  mBlockCamera  = -1;
  mPickLast     = { 0, 0, -1, -1, ~0u, ~0u, -1, -1, false };
  return true;
}

void GLRenderQueue::end_pick()
{
  // The framebuffers first, so that the pop gives their draw buffers back.
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mPickPrevFB[0]);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, mPickPrevFB[1]);
  glPopAttrib();
  glUseProgram(0);
  glBindVertexArray(0);
  mBoundProgram     = 0;
  mBoundRenderState = -1;
  mBlockCamera      = -1;
}

void GLRenderQueue::pick_state(const PickKey& k)
{
  PickKey &c = mPickLast;
  if (k.fCamera != c.fCamera)
  {
    mBatchCamera = k.fCamera;
    render_block();
    c.fCamera = k.fCamera;
  }
  if (k.fPlanes != c.fPlanes)
  {
    BlockScope bs {};
    std::memcpy(bs.fClipPlanes, mPickPlanes[k.fPlanes].data(), sizeof(bs.fClipPlanes));
    glNamedBufferSubData(mPickUBO[0], 0, sizeof(bs), &bs);
    c.fPlanes = k.fPlanes;
  }
  if (k.fCull != c.fCull)
  {
    if (k.fCull == GL_NONE)
    {
      glDisable(GL_CULL_FACE);
    }
    else
    {
      glEnable(GL_CULL_FACE);
      glCullFace(k.fCull);
    }
    c.fCull = k.fCull;
  }
  if (k.fFrontFace != c.fFrontFace) glFrontFace(c.fFrontFace = k.fFrontFace);
  if (k.fLineWidth > 0 && k.fLineWidth != c.fLineWidth) glLineWidth(c.fLineWidth = k.fLineWidth);
  if (k.fPointSize > 0 && k.fPointSize != c.fPointSize) glPointSize(c.fPointSize = k.fPointSize);
}

void GLRenderQueue::pick_alone(UInt_t slot, UInt_t what)
{
  const RnrRenderItem &it     = fRD.mRenderQueue[slot];
  const Renderable    &rable  = it.fRenderable;
  const bool           stroke = rable.fKind == Renderable::K_Stroke;
  const BlockPick      bp { { what, slot, 0, 0 } };
  glNamedBufferSubData(mPickUBO[1], 0, sizeof(bp), &bp);
  glNamedBufferSubData(mUBO[1], 0, sizeof(BlockPerDraw), &(*mDrawCommands)[slot].fPart.fPerDraw);
  bind_program(mResourceCache->Program(stroke, 32));
  if (stroke)
  {
    bind_mesh(mResourceCache->StrokePatch(rable.fAlong, rable.fAround), 0, true);
    bind_points(rable);
    if (mBoundIndexCount > 0 && mBoundSegments > 0)
      glDrawElementsInstanced(GL_TRIANGLES, mBoundIndexCount, mBoundIndexType, 0, mBoundSegments);
    return;
  }
  bind_mesh(rable.fMesh, rable.fMeshStamp, false);
  const UInt_t *ranges = it.fRangesAt >= 0 ? &fRD.mQueueRanges[it.fRangesAt] : 0;
  if (what != PW_SubIds || ! ranges)
  {
    draw_bound(ranges, rable.fNRanges);
    return;
  }
  // gl_PrimitiveID counts from each draw's first primitive: pass 2 draws the ranges one by one, each with its first
  // triangle in the Pick block.
  const UInt_t per_prim = mBoundPrim == GL_TRIANGLES ? 3 : mBoundPrim == GL_LINES ? 2 : 1;
  for (Int_t r = 0; r < rable.fNRanges; ++r)
  {
    const BlockPick br { { what, slot, ranges[2*r] / per_prim, 0 } };
    glNamedBufferSubData(mPickUBO[1], 0, sizeof(br), &br);
    draw_bound(ranges + 2*r, 1);
  }
}

void GLRenderQueue::read_pick(Int_t w, Int_t h, bool triangles)
{
  const auto t0 = std::chrono::steady_clock::now();
  mPickIds.resize((size_t) w * h);
  mPickZ.resize((size_t) w * h);
  mPickTriangles.resize(triangles ? (size_t) w * h : 0);
  GLint pack = 0;
  glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glPixelStorei(GL_PACK_ROW_LENGTH, 0);
  glPixelStorei(GL_PACK_SKIP_ROWS, 0);
  glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
  glPixelStorei(GL_PACK_SWAP_BYTES, GL_FALSE);
  glReadPixels(0, 0, w, h, GL_RED_INTEGER, GL_UNSIGNED_INT, mPickIds.data());
  glReadPixels(0, 0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, mPickZ.data());
  if (triangles)
  {
    glNamedFramebufferReadBuffer(mPickFBO, GL_COLOR_ATTACHMENT1);
    glReadPixels(0, 0, w, h, GL_RED_INTEGER, GL_UNSIGNED_INT, mPickTriangles.data());
    glNamedFramebufferReadBuffer(mPickFBO, GL_COLOR_ATTACHMENT0);
  }
  glPopClientAttrib();
  glBindBuffer(GL_PIXEL_PACK_BUFFER, pack);
  mPickReadBytes += (ULong64_t) w * h * (triangles ? 3 : 2) * 4;
  mPickReadTime  += std::chrono::duration<Double_t>(std::chrono::steady_clock::now() - t0).count();
}

Int_t GLRenderQueue::pick_draws(Int_t w, Int_t h, bool list, GLuint depths, const RnrFrustum* volume)
{
  const bool   queue = depths != 0;
  const UInt_t n     = fRD.mRenderQueue.size();
  mPickOrder.clear();
  mPickQueued = mPickCulled = 0;
  for (UInt_t i = 0; i < n; ++i)
  {
    const RnrRenderItem &it = fRD.mRenderQueue[i];
    const Renderable &r = it.fRenderable;
    if (it.bFallback || r.fPlace == Renderable::P_Sky || r.bNoPick) continue;
    // The queue's pick replaces only the render's own camera. It has no transparent pass of its own, so it takes the
    // items listed for that pass too.
    if (queue ? r.fCameraIndex != 0 || r.InPixels() : it.fPass != RnrDriver::TP_None) continue;
    ++mPickQueued;
    if (volume && ! pick_in(*volume, i))
    {
      ++mPickCulled;
      continue;
    }
    mPickOrder.push_back(i);
  }
  if (mPickOrder.empty()) return 0;
  if ( ! mResourceCache || mVAO == 0) return -1;
  const bool   instanced = mInstancingGL > 0;
  const GLuint prog      = instanced ? mResourceCache->Program(false, 32 | 8) : 0;
  if ( ! mResourceCache->Program(false, 32) || ! mResourceCache->Program(true, 32) || (instanced && ! prog))
  {
    static bool s_warned = false;
    if ( ! s_warned) printf("GLRnrDriver picking by ID: the pick programs do not build; renderables are not picked.\n");
    s_warned = true;
    return -1;
  }

  // The items in the order of their keys; the draws of one key, but for those drawn alone, make one instanced draw.
  mPickKeys.resize(n);
  mPickPlanes.clear();
  mPickPlaneIds.clear();
  for (UInt_t i : mPickOrder) mPickKeys[i] = pick_key(i);
  auto key = [this](UInt_t i)
  {
    const PickKey &k = mPickKeys[i];
    return std::make_tuple(k.fCamera, k.fPlanes, k.fCull, k.fFrontFace, k.fLineWidth, k.fPointSize, k.bAlone,
                           reinterpret_cast<uintptr_t>(k.fMesh), k.fStamp);
  };
  std::stable_sort(mPickOrder.begin(), mPickOrder.end(), [&](UInt_t a, UInt_t b) { return key(a) < key(b); });
  // The records of the instanced draws, in that order: each item's per-draw block, its slot where the colour is.
  mPickRecordData.clear();
  for (UInt_t i : mPickOrder)
  {
    if ( ! instanced || mPickKeys[i].bAlone) continue;
    BlockPerDraw b = (*mDrawCommands)[i].fPart.fPerDraw;
    const UInt_t slot[4] = { i, 0, 0, 0 };
    std::memcpy(b.fColor, slot, sizeof(slot));
    mPickRecordData.push_back(b);
  }

  const UInt_t what = list ? PW_DepthRange : PW_Slot;
  if ( ! begin_pick(w, h, what)) return -1;
  if ( ! mPickRecordData.empty())
    glNamedBufferData(mPickRecords, mPickRecordData.size() * sizeof(BlockPerDraw), mPickRecordData.data(),
                      GL_STREAM_DRAW);
  if (list)
  {
    // Per slot the least depth from the greatest unsigned integer, the greatest from 0.
    mPickIds.assign(2 * n, 0);
    for (UInt_t i = 0; i < n; ++i) mPickIds[2*i] = 0xffffffff;
    if (depths)
    {
      glNamedBufferSubData(depths, 0, mPickIds.size() * sizeof(UInt_t), mPickIds.data());
      glBindBufferBase(GL_SHADER_STORAGE_BUFFER, PickDepthBinding, depths);
    }
    else
    {
      glNamedBufferData(mPickDepths, mPickIds.size() * sizeof(UInt_t), mPickIds.data(), GL_STREAM_READ);
    }
  }
  Int_t first = 0;
  for (size_t g = 0, e = 0; g < mPickOrder.size(); g = e)
  {
    const UInt_t   i0 = mPickOrder[g];
    const PickKey &k  = mPickKeys[i0];
    pick_state(k);
    e = g + 1;
    if (k.bAlone || ! instanced)
    {
      pick_alone(i0, what);
      continue;
    }
    while (e < mPickOrder.size() && key(mPickOrder[e]) == key(i0)) ++e;
    bind_program(prog);
    bind_mesh(k.fMesh, k.fStamp, false);
    const Int_t m = e - g;
    if (mBoundIndexCount > 0)
      glDrawElementsInstancedBaseInstance(mBoundPrim, mBoundIndexCount, mBoundIndexType, 0, m, first);
    else if (mBoundVertexCount > 0)
      glDrawArraysInstancedBaseInstance(mBoundPrim, 0, mBoundVertexCount, m, first);
    first += m;
  }
  return 1;
}

bool GLRenderQueue::PickItems(Int_t w, Int_t h, bool list, std::vector<PickFound>& found)
{
  found.clear();
  if (pick_draws(w, h, list) <= 0) return false;
  const UInt_t n = fRD.mRenderQueue.size();
  // One readback: the depth ranges of the list, or the visible item and its depth per pixel.
  if (list)
  {
    const auto t0 = std::chrono::steady_clock::now();
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    glGetNamedBufferSubData(mPickDepths, 0, mPickIds.size() * sizeof(UInt_t), mPickIds.data());
    mPickReadBytes += mPickIds.size() * sizeof(UInt_t);
    mPickReadTime  += std::chrono::duration<Double_t>(std::chrono::steady_clock::now() - t0).count();
    for (UInt_t i : mPickOrder)
      if (mPickIds[2*i] != 0xffffffff)
        found.push_back({ i, std::bit_cast<Float_t>(mPickIds[2*i]), std::bit_cast<Float_t>(mPickIds[2*i + 1]) });
  }
  else
  {
    read_pick(w, h);
    const size_t nf0 = found.size();
    mPickZRange.assign(2 * n, -1);
    for (size_t p = 0; p < mPickIds.size(); ++p)
    {
      const UInt_t i = mPickIds[p];
      if (i >= n) continue;
      const Float_t z = mPickZ[p];
      Float_t *r = &mPickZRange[2*i];
      if (r[1] < 0)
      {
        r[0] = r[1] = z;
        found.push_back({ i, 0, 0 });
      }
      r[0] = std::min(r[0], z);
      r[1] = std::max(r[1], z);
    }
    for (size_t f = nf0; f < found.size(); ++f)
    {
      found[f].fZMin = mPickZRange[2 * found[f].fSlot];
      found[f].fZMax = mPickZRange[2 * found[f].fSlot + 1];
    }
  }
  end_pick();
  return true;
}

Int_t GLRenderQueue::PickQueue(Int_t w, Int_t h, const RnrFrustum* volume, GLuint& buffer, GLsizeiptr& cap)
{
  const GLsizeiptr size = 2 * fRD.mRenderQueue.size() * sizeof(UInt_t);
  if (size == 0)
  {
    mPickOrder.clear();
    mPickQueued = mPickCulled = 0;
    return 0;
  }
  if (buffer == 0 || cap < size)
  {
    if (buffer) glDeleteBuffers(1, &buffer);
    glCreateBuffers(1, &buffer);
    glNamedBufferData(buffer, size, 0, GL_STREAM_READ);
    cap = size;
  }
  const Int_t drawn = pick_draws(w, h, true, buffer, volume);
  if (drawn <= 0) return drawn;
  // So that the collect's read sees the pass's writes.
  glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
  end_pick();
  return mPickOrder.size();
}

UInt_t GLRenderQueue::PickedAt(Int_t x, Int_t y, Float_t& z) const
{
  const size_t p = (size_t) y * mPickW + x;
  if (x < 0 || y < 0 || x >= mPickW || y >= mPickH || p >= mPickIds.size()) return 0xffffffff;
  z = mPickZ[p];
  return mPickIds[p];
}

bool GLRenderQueue::PickSubIds(UInt_t slot, Int_t w, Int_t h, Int_t& instance, Int_t& triangle)
{
  if (slot >= mPickKeys.size() || ! begin_pick(w, h, PW_SubIds)) return false;
  pick_state(mPickKeys[slot]);
  pick_alone(slot, PW_SubIds);
  read_pick(w, h, true);
  end_pick();
  // The instance and the triangle of its nearest fragment.
  Float_t zmin = 2;
  for (size_t p = 0; p < mPickIds.size(); ++p)
  {
    if (mPickIds[p] == 0xffffffff || mPickZ[p] >= zmin) continue;
    zmin     = mPickZ[p];
    instance = mPickIds[p];
    triangle = mPickTriangles[p];
  }
  return zmin < 2;
}
