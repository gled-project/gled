// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLRnrDriver_H
#define GledCore_GLRnrDriver_H

#include <RnrBase/RnrDriver.h>
#include <RnrBase/Renderable.h>
#include <Gled/GTime.h>
#include <Stones/RadixSort.h>
#include "GLShaderNS.h"
#include "GLStateTracker.h"

#include <GL/glew.h>

#include <array>
#include <atomic>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>

namespace gled {

class ZGlColorFader;
class GLRnrDriver;
class GLResourceCache;
struct GLInstancedDraws;
struct GLDrawTextures;
struct GLDrawPart;
struct GLDrawCommand;
class GLDrawCensus;
class GLStateStats;
class GLValidation;

// Implemented by the renderer of a mod class that can draw an item in place of the item's own GL
// calls; registered with GLItemDrawerRegistration. False leaves the draw to the item's renderer.
class GLItemDrawer
{
public:
  virtual ~GLItemDrawer() {}
  virtual bool DrawItem(GLRnrDriver* rd, A_Rnr* item) = 0;
};

class GLRnrDriver : public RnrDriver
{
protected:
  Bool_t                    bInPicking;  // X{G}
  Bool_t                    bDoPickOps;  // X{gs}

  UInt_t                    mPickCount;  // X{g}
  UInt_t                    mPickSize;
  A_Rnr::vNSE_t             mPickVector; // X{r}
  std::list<UInt_t>              mStackCopy;

  void push_name(A_Rnr* rnr, void* ud);
  void pop_name();

  A_Rnr*                    mBelowMouse; // X{gs}
  A_Rnr*                    mPushed;     // X{gs}
  A_Rnr*                    mFocus;      // X{gs}

  Int_t                     mMouseX;     // X{g}
  Int_t                     mMouseY;     // X{g}
  Int_t                     mMPushX[4];
  Int_t                     mMPushY[4];
  Int_t                     mMDragDX;    // X{g}
  Int_t                     mMDragDY;    // X{g}

  ZPoint                    mMouseRayPos; // X{R}
  ZPoint                    mMouseRayDir; // X{R}
  bool                      bFixedMouseRay; // Set by a headset pupil, not from the mouse.

  //--------------------------------

  Int_t         mMaxLamps;       // X{g}
  A_Rnr**       mLamps;

  Int_t         mMaxClipPlanes;  // X{g}
  A_Rnr**       mClipPlanes;

  Bool_t        bInDLRebuild;    // X{gs}
  Bool_t        bMarkupNodes;    // X{gs}
  Bool_t        bSkyPass;        // X{gs} A pupil draws its sky; a ZBigSky draws nowhere else.

  Bool_t        bRedraw;         // X{gs}

  RMStack*      mFaderStack;
#ifdef GLED_RNR_INSTRUMENTS
  void          check_fader_read();
#endif

  //--------------------------------

  GLUquadricObj *mQuadricStd;          // X{g}
  GLUquadricObj *mQuadricStdNoNormals; // X{g}

  //--------------------------------

  RadixSort<UInt_t, UInt_t> mTransparentRadix;
  std::vector<UInt_t>       mTransparentKeys, mTransparentRanks, mTransparentIdx, mTransparentOrder;

  // The pass by the ZGlBlending on top of its stack: of the innermost blending that set the blend op, its algorithm;
  // with none, sorted, for a renderer blended by its own state. None in picking and in a display-list compile.
  virtual UChar_t transparent_pass();
  // The GL state of the transparent pass as set for the item before: its pipeline state; its render state, and by
  // value the render state's blend colour, smoothing and hints, which render states of other content share; GL's
  // widths.
  struct TransparentCache
  {
    Int_t   fPipelineState = -1, fRenderState = -1;
    bool    bRenderStateSet = false;
    Float_t fBlendColor[4] = {};
    Int_t   fPointHint = 0, fLineHint = 0;
    bool    bPointSmooth = false, bLineSmooth = false;
    Float_t fLineWidth = -1, fPointSize = -1;
  };
  void         transparent_state(const RnrRenderItem& it, const GLDrawCommand& r, TransparentCache& c);
  // While FlushTransparent draws the items, from their render states and pipeline states and not from the stacks.
  bool         bInTransparentPass;

  // GL state at the start of the scene, restored before the blended draws so
  // that state leaked in the scene does not reach them; lamps are kept. Only
  // once the driver has listed a part for the pass, so other scenes are left
  // as they were.
  bool  bBaseState, bBasePushed;
  GLint mBaseAttribDepth;
  void  pop_to_base();


  // The state stacks, the render states and the texture in scope.
  friend class GLStateTracker;
  GLStateTracker mStateTracker;
  UInt_t         mClipRender;    // mRnrCount at the last GetClipPlane.

  // Renderables, per driver, so per context: what is bound and the render states; the meshes and programs are the
  // Eye's (mResourceCache). FR_TexScope: GL 1 applies another texture than the draw's own; FR_Texture: one no
  // renderer told.
  enum FallbackReason_e { FR_Picking, FR_DisplayList, FR_NoShader, FR_NoStack, FR_FrozenColour, FR_TexScope,
                          FR_TexNoUV, FR_TexDecal, FR_Singular, FR_ModelView, FR_NoSteps, FR_PolygonMode, FR_ClipPlane,
                          FR_Texture, FR_Program, FR_Fog, FR_N };
  enum Count_e          { RC_Renders, RC_Drawn, RC_ProgramBinds, RC_MeshBinds, RC_PointBinds, RC_RenderStateBinds,
                          RC_Flushes, RC_RenderUploads, RC_PerDrawUploads, RC_ScopeUploads, RC_LightsUploads,
                          RC_MeshUploads, RC_InstancedDraws, RC_MultiInstanceDraws, RC_UniformRingWrites,
                          RC_UniformRingWaits, RC_DrawCalls, RC_TexBinds, RC_TexUploads, RC_N };

  // Per render state of a render, from its first renderable: its values, why its draws fall back, its blocks.
  struct RenderState
  {
    RnrRenderState fState;
    UInt_t         fRender   = 0; // mRnrCount when taken.
    UInt_t         fUploaded = 0; // mRnrCount when its blocks were uploaded.
    Int_t          fFallback = -1;
    bool           bUnfilled = false; // Faces in line or point mode can show: draws of faces fall back.
    bool           bUnfilledOpen = false; // So too, for the faces of an open surface.
    GLShaderNS::PipelineState fPS {};    // For a draw with its own state.
    bool           bFlat     = false;
    // Blending off, the depth test less or less-equal, depth writes on: the order of draws decides only where
    // faces lie on each other, so its renderables join instanced draws.
    bool           bOpaque   = false;
    GLuint         fUBO[2]   = {}; // The render-state uniform buffers, the scope and lights blocks.
  };

  GLResourceCache     *mResourceCache;
  std::atomic<Int_t>    mRenderablesAsked; // -1, or the switch from UseRenderables for the next render.
  bool                  bSceneRender;      // From SetSceneRender.
  Int_t                 mGL45;          // -1 before the first renderable.
  GLuint                mVAO, mUBO[5]; // The render, draw, glass and texture blocks, and the sky's render block.
  UInt_t                mBatchRender;   // mRnrCount at the last render's first renderable.
  ZTrans                mRenderProj;    // In the render block.
  // Per-draw blocks hold global positions less this point, the frame's head or the render's eye, which keeps floats
  // precise far from the global origin; the render block's view adds it back.
  Double_t              mCameraOrigin[3];
  ZTrans                mRenderView;    // The render's view with the origin added.
  ZTrans                mSkyProj;       // The projection in the sky's render block.
  GLuint                mBoundProgram;
  const REveRenderData *mBoundMesh, *mBoundPoints; // The mesh or a stroke's patch; a stroke's points.
  TimeStamp_t           mBoundMeshStamp, mBoundPointsStamp;
  Int_t                 mBoundRenderState, mBoundIndexCount, mBoundSegments;
  Int_t                 mBoundVertexCount; // Of a mesh without an index entry, drawn in order.
  GLenum                mBoundIndexType, mBoundPrim;
  bool                  bBoundColours;  // The bound mesh has a colour per vertex.
  UInt_t                mVAOAttribs;    // The locations enabled in the vertex array, by bit.
  std::vector<GLsizei>      mRangeCounts;  // A renderable's index ranges, as glMultiDrawElements takes them.
  std::vector<const void*>  mRangeOffsets;
  // GL's when the batch began, read at the first draw that sets one.
  Float_t               mBaseLineWidth, mBasePointSize;
  bool                  bBaseWidths;    // Read since the batch began.
  // The colour attribute's value is negative, which an instanced program reads as no colour per vertex. Other
  // attributes can alias it in the old way, so a batch forgets it when it begins.
  bool                  bColNegative;
  Float_t               mLastColour[4]; // Of the last renderable since the batch began, for flush_batch.
  bool                  bLastColour;
  // Units TextureUnit and up hold the draws' textures by role in a batch; the flush binds 0 on them.
  GLuint                mUnitName[Renderable::TR_N];
  UInt_t                mUnitsUsed;     // By role, since the batch began.
  UInt_t                mTexBlockRender; // mRnrCount when the texture block was bound to its binding.
  Int_t                 mTexBlockLast[12]; // The texture block last uploaded, by bytes.
  bool                  bTexBlockLast;
  std::deque<RenderState> mRenderStates; // Indexed by render state; kept over renders as storage.
  std::vector<GLDrawPart> *mDrawParts;   // The parts of a draw, checked before any is drawn.
  // Per item of the render queue, how GL draws it. A batch is the items between two flushes: they share the render
  // state and the projection read at the batch's first item, and they are drawn at the flush that ends it.
  std::vector<GLDrawCommand> *mDrawCommands;
  // The pipeline states of a render: a render state with a draw's own state, as GL draws it.
  std::vector<GLShaderNS::PipelineState> mPipelineStates;
  // By a key packing a draw's own state and its render state, each pipeline state's index and the render that
  // numbered it. The map is kept across renders, so that a render allocates no entries for keys seen before.
  struct PipelineStateId { UInt_t fRender; Int_t fId; };
  std::unordered_map<ULong64_t, PipelineStateId> mPipelineStateIds;
  ZTrans                mBatchProj;
  bool                  bBatchBound;   // From bind_batch to unbind_batch.
  // Instanced draws: equal renderables of an opaque render state, drawn at the flush as one instanced call each;
  // under any other render state, only adjacent ones, drawn before the next draw.
  GLInstancedDraws     *mInstanced;
  std::atomic<Int_t>    mInstancingAsked; // -1, or the switch from UseInstancing for the next render.
  bool                  bInstancingOn;
  Int_t                 mInstancingGL;  // -1 before the first batch, then whether the vertex stage reads an SSBO.
  // The uniform ring: a buffer mapped for good, which the instanced program reads by base instance. A render writes its
  // per-draw blocks to one of three parts, which a fence at its end guards until the GPU has read them.
  GLuint                mUniformRing;
  GLShaderNS::BlockPerDraw *mUniformRingPtr;
  Int_t                 mUniformRingPartSize, mUniformRingPart, mUniformRingUsed; // In per-draw blocks.
  UInt_t                mUniformRingRender; // mRnrCount of the render the part is written by.
  GLsync                mUniformRingFence[3];
  bool                  bUniformRingFailed; // The buffer could not be mapped; per-draw blocks go to the uniform buffer.
  std::atomic<ULong64_t> mInstancedDrawn; // Published at EndRender for InstancedDrawn.
  ULong64_t             mCounts[RC_N], mFallbacks[FR_N];
  std::atomic<ULong64_t> mRenderablesDrawn; // Published at EndRender for RenderablesDrawn.
  ULong64_t             mStatsCounts[RC_N]; // mCounts at the last GLED_RNR_STATS line.

  RenderState& render_state(Int_t rs);
  bool         count_fallback(Int_t reason);
  // A part's fallback reason, -1 for none; its program, texture and per-draw block. Before any batch begins, so that
  // the traversal can call Draw. With depth_off, judged with depth writes off, as the transparent pass draws the part.
  int          check_part(Renderable& rable, const RenderState& L, GLDrawPart& p, bool depth_off);
  // Places a part that was taken and adds it to the render queue, for the flush or for the transparent pass.
  void         list_part(Renderable& rable, Int_t rs, bool opaque, GLDrawPart& p, UChar_t pass, bool depth_off);
  Int_t        pipeline_state(const Renderable& rable, const RenderState& L, bool depth_off);
  // The driver's values of a renderable: its render state, its global transform, the colour times the fader. The
  // fader is not read for a mesh with a colour per vertex, which it leaves as it is.
  // With global_set, rable already holds the global transform that check_part computed.
  void         set_world_transform(Renderable& rable, Int_t rs, bool fade, bool global_set = false);
  // Takes the receiver asked for and gives it the camera; the renderables follow, but not in a display-list
  // compile, whose content later renders replay without the traversal.
  void         begin_receiver();
  // A draw falls back, -1 for no count; a receiver still gets its parts, which go to the render queue as fallbacks.
  bool         fall_back(Renderable* const* parts, Int_t n, Int_t reason);
  void         feed_receiver(const Renderable& rable);
  // Opens a batch at its first item: sets up what a render needs once, and reads the projection.
  void         begin_batch();
  void         base_widths();
  // What GL 1 applies on unit 0 when a batch begins, from GL_TEXTURE_2D and the top of the stack.
  void         begin_batch_unit0(bool tex_2d);
  // Binds the textures of a textured draw and uploads its block, what differs from the draw before.
  void         bind_tex(const GLDrawTextures& t);
  // Lamps are turned on by GetLamp, and GL_LIGHT0 by the pupil; clip planes by GetClipPlane only. Validation
  // confirms both against GL.
  UInt_t       lamp_candidates();
  bool         clip_planes_used();
  // The flush: draws the batch and gives the bindings back.
  virtual void flush_batch();
  void         draw_batch();
  void         bind_batch();
  void         unbind_batch();
  void         draw_item(const RnrRenderItem& it, const GLDrawCommand& r);
  // Binds what differs from the draw before: the program, the render state's blocks, the mesh or a stroke's patch.
  void         bind_draw(GLuint prog, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp, bool stroke);
  // One lit draw, not a stroke, with its per-draw block; variant as GLResourceCache's programs.
  void         draw_single(int variant, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp,
                           const GLShaderNS::BlockPerDraw& bd, Float_t line_width, Float_t point_size,
                           const UInt_t* ranges, Int_t n_ranges, const GLDrawTextures* tex);
  void         add_instance(const Renderable& rable, Int_t rs, int variant, const GLShaderNS::BlockPerDraw& bd,
                          bool opaque, const GLDrawTextures* tex);
  // The index in the uniform ring of room for n per-draw blocks of this render; -1 when there is no uniform ring.
  Int_t        uniform_ring_alloc(Int_t n);
  void         free_uniform_ring();
  // n instances of the instanced program from per-draw block first of the uniform ring on; without the program,
  // draws the n per-draw blocks one by one, as the uniform ring is not read back.
  void         draw_instanced(int variant, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp,
                              Float_t line_width, Float_t point_size, Int_t n, Int_t first,
                              const GLShaderNS::BlockPerDraw* per_draw, const GLDrawTextures* tex);
  // Draws the open instanced draws; during an exception drops them.
  void         flush_instanced();

#ifdef GLED_RNR_INSTRUMENTS
  friend class GLDrawCensus;
  friend class GLStateStats;
  friend class GLValidation;
  GLDrawCensus *mCensus;
  GLStateStats *mStateStats; // 0 without GLED_RNR_STATE_STATS.
  GLValidation *mValidation; // 0 without GLED_RNR_VALIDATION.
  virtual void census_push(A_Rnr* rnr, CensusKind_e kind);
  virtual void census_pop();
  virtual void census_outcome(CensusOutcome_e o);
  virtual void measure_draw(A_Rnr* rnr, bool after);
  // GL_PRIMITIVES_GENERATED queries of the census and the state-change statistics; per driver, as query objects
  // belong to one context.
  std::vector<GLuint> mQueryPool;
  UInt_t              mQueryPoolUsed;
  GLuint              next_query();
  virtual void check_stacks(A_Rnr* rnr, bool after);
  virtual void check_flushed(A_Rnr* rnr);
  virtual void check_post_op(A_Rnr* rnr, bool after);
  virtual void print_rnrmod_reads();
#endif

public:
  GLRnrDriver(Eye* e, const TString& r);
  virtual ~GLRnrDriver();

  virtual void BeginRender();
  virtual void EndRender();
  virtual void FlushTransparent();
  // False before a render without the scene, as a pupil's overlay alone: it takes no receiver.
  void         SetSceneRender(bool scene) { bSceneRender = scene; }

  // A ray in the camera-base frame that events use in place of the mouse's.
  void SetFixedMouseRay(const ZPoint& pos, const ZPoint& dir)
  { mMouseRayPos = pos; mMouseRayDir = dir; bFixedMouseRay = true; }
  void ReleaseFixedMouseRay() { bFixedMouseRay = false; }

  ZTrans        mViewAtBegin;
  ZTrans        mProjAtBegin;

  // Render times, printed every mStatsEvery renders when GLED_RNR_STATS gives it.
  Int_t         mStatsEvery, mStatsN;
  Double_t      mStatsSum, mStatsMax, mStatsCulled, mStatsCulledParts, mStatsTransparent;
  Double_t      mStatsPassMs;    // CPU time of the transparent pass, without waiting for the GPU.
  GTime         mStatsStart;
  bool          modelview_is_pm_stack();
#ifdef GLED_RNR_INSTRUMENTS
  virtual void  check_entry_frame(A_Rnr* rnr);
  virtual void  CheckCulled(const TString& what, const Float_t* ctr_ext);
#endif

  // NameStack
  virtual void BeginPick();
  virtual void EndPick();

  A_Rnr::NSE_t& NameStack(UInt_t i)
  { if(i>mPickCount) i=0; return mPickVector[i]; }

  Bool_t PickingP()                     { return bInPicking && bDoPickOps; }
  void PushName(A_Rnr* rnr, void* ud=0) { if (PickingP()) push_name(rnr, ud); }
  void PopName()                        { if (PickingP()) pop_name(); }

  void ClearNameStack();
  void RestoreNameStack();

  // Event handling
  void  PreEventHandling(A_Rnr::Fl_Event& e);

  Int_t GetMPushX(Int_t b) const { return mMPushX[b]; }
  Int_t GetMPushY(Int_t b) const { return mMPushY[b]; }

  // Lamps
  A_Rnr** GetLamps() { return mLamps; }
  Int_t   GetLamp(A_Rnr* rnr);
  void    ReturnLamp(Int_t lamp);

  // Clipping planes
  A_Rnr** GetClipPlanes() { return mClipPlanes; }
  Int_t   GetClipPlane(A_Rnr* rnr);
  void    ReturnClipPlane(Int_t lamp);

  // Color, PointSize and LineWidth scaling
  Float_t Color(Float_t r, Float_t g, Float_t b, Float_t a=1);
  Float_t Color(const ZColor& c) { return Color(c.r(), c.g(), c.b(), c.a()); }
  Float_t PointSize(Float_t size);
  Float_t LineWidth(Float_t width);

  ZGlColorFader& ColorFader()
  {
    RNR_INSTRUMENT(if (bValidation) check_fader_read());
    return (ZGlColorFader&) *mFaderStack->get_active()->fLens;
  }
  // Without counting a read: for the driver's own reads, as FromGL at each BeginRender.
  ZGlColorFader& PeekColorFader() { return (ZGlColorFader&) *mFaderStack->get_active()->fLens; }

  // By a renderer that sets GL 1's texture on unit 0 and pushes GL_TEXTURE_BIT, as ZImage's PreDraw, after it set them;
  // PopTexture after its glPopAttrib, which also gives the units of the roles back their bindings at the push.
  void PushTexture(const RnrTexture* tex);
  void PopTexture(const RnrTexture* tex);
  // What GL 1 applies on unit 0 as the renderers told it; 0 for nothing or not known.
  const RnrTexture* Unit0Texture() const { return mStateTracker.Unit0Texture(); }

  // Called by the mods of backend.uses after they set GL in PreDraw and Draw, under the running op's lock;
  // PopState, in PostDraw, sets GL from the entry below. All do nothing outside BeginRender..EndRender.
  void PushState(A_Rnr* rnr, ZGlass* mod)     { mStateTracker.PushState(rnr, mod); }
  void ApplyUnscoped(A_Rnr* rnr, ZGlass* mod) { mStateTracker.ApplyUnscoped(rnr, mod); }
  void PopState(A_Rnr* rnr, ZGlass* mod)      { mStateTracker.PopState(rnr, mod); }
  // After an exception in a render: each stack back to its bottom, in GL too; no texture told, none on the units.
  void UnwindStates();
  // The lenses on top of the state stack of the class, fNLenses of them; 0 outside a render.
  ZGlass* const* StateTop(GledNS::ClassInfo* ci) { return mStateTracker.StateTop(ci); }
  // Blending that a mod in scope turned on, by the ZGlBlending on top of its stack; the pupil's own does not count.
  virtual bool BlendingOn();
  // From the ZGlLightModel on top of its stack.
  virtual bool BackFacesCulled();
  virtual bool FacesAsLines();
  virtual bool ShadesFlat();
  virtual bool LightingOn();

  // GLED_RNR_RENDERABLES=1 turns the renderables on, UseRenderables from the next render. They fall back in picking,
  // in a display-list compile, without GL 4.5 and in the states GLShaderNS does not draw.
  virtual bool SubmitRenderable(Renderable& rable);
  virtual bool SubmitRenderables(Renderable* const* parts, Int_t n);
  void         UseRenderables(bool on) { mRenderablesAsked = on; }
  // GLED_RNR_INSTANCING=0 turns instancing off, UseInstancing from the next render; without it each renderable is drawn
  // at once.
  void         UseInstancing(bool on) { mInstancingAsked = on; }
  ULong64_t    InstancedDrawn() const { return mInstancedDrawn.load(std::memory_order_relaxed); }
#ifdef GLED_RNR_INSTRUMENTS
  // The census (GLDrawCensus) from the next render.
  void         SetCensusOn(bool on);
  // A count of the census since it started: of a glass, or of all with glass 0; RnrCensus says what. Of all only:
  // renders, pure, picks, items (the render queue's items) and batches.
  ULong64_t    CensusCount(const char* glass, const char* what);
  // The name of a fallback reason as the instruments print it.
  static const char* FallbackName(Int_t reason);
#endif
  // The receiver of the next render of a GL driver that is not a pick; it is not owned. From any thread.
  static void  ReceiveNextRender(RnrRenderableReceiver* r);
  ULong64_t    RenderablesDrawn() const { return mRenderablesDrawn.load(std::memory_order_relaxed); }
  // The values of a render state of this render that a renderable had; 0 for none.
  const RnrRenderState* RenderStateOf(Int_t rs);
  // With a context of the pupils' share group current: deletes the driver's buffers, and the Eye's
  // meshes and programs with its last driver. The vertex array goes with the pupil's context.
  void         FreeGLResources();

  // One mod class at most. DrawByShader lets its active mod draw the item, and returns false when
  // none is registered, in picking and inside a display-list compile.
  static void RegisterItemDrawer(FID_t fid, GLItemDrawer* (*cast)(A_Rnr*));
  bool DrawByShader(A_Rnr* item);

#include "GLRnrDriver.h7"
}; // endclass GLRnrDriver

// For a test macro, which cannot see this header: switches the renderables of every GL driver from its next render.
void      UseRenderables(Bool_t on);
// For a test macro: how many renderables the GL drivers had drawn by their last render.
ULong64_t RenderablesDrawn();
// For a test macro: switches instancing of every GL driver from its next render.
void      UseInstancing(Bool_t on);
// For a test macro: how many instanced draws the GL drivers had made by their last render.
ULong64_t InstancedDrawn();
// For a test macro: the next render of a GL driver that is not a pick writes this POV-Ray file, its meshes
// into meshes/ beside it (PovWriter). Returns the files written by then; a null file only asks.
ULong64_t SetRnrPov(const char* file);
// For a test macro: switches the census of every GL driver from its next render. Nothing without the instruments.
void      SetRnrCensus(Bool_t on);
// For a test macro: a count of the census of every GL driver, by its last render, of a glass, or of all with "", what
// a census column (draws, taken, ...) or a fallback reason names; of all, also renders, pure and picks. 0 without the
// instruments.
ULong64_t RnrCensus(const char* glass, const char* what);


// A static object of this in a mod renderer's source registers its class as the item drawer.
template<class G, class R>
struct GLItemDrawerRegistration
{
  GLItemDrawerRegistration()
  { GLRnrDriver::RegisterItemDrawer(G::FID(), [](A_Rnr* r) -> GLItemDrawer* { return static_cast<R*>(r); }); }
};

} // endnamespace gled

#endif
