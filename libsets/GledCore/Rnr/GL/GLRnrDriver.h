// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLRnrDriver_H
#define GledCore_GLRnrDriver_H

#include <RnrBase/RnrDriver.h>
#include <RnrBase/Renderable.h>
#include <Gled/GTime.h>
#include <Stones/RadixSort.h>
#include "GLStateDiffs.h"
#include "GLShaderNS.h"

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
struct GLResourceCache;
struct GLInstancedDraws;
struct GLDrawTextures;
struct GLDrawPart;
struct GLDrawCommand;

// Implemented by the renderer of a mod class that can draw an item in place of the item's own GL
// calls; registered with GLItemDrawerRegistration. False leaves the draw to the item's renderer.
class GLItemDrawer
{
public:
  virtual ~GLItemDrawer() {}
  virtual bool DrawItem(GLRnrDriver* rd, A_Rnr* item) = 0;
};

// The functions by which the GL driver keeps the state stack of a mod class
// of backend.uses; the class's renderer registers them (GLStateRegistration).
struct GLStateFuncs
{
  Int_t   fNLenses; // Per stack entry: 1, or 2 for a class with a front and a back face.
  void (*fApply)    (ZGlass* const* into, const ZGlass* mod);
  void (*fCopy)     (ZGlass* const* into, ZGlass* const* from);
  void (*fFromGL)   (ZGlass* const* x, GLRnrDriver* rd);
  void (*fCompareGL)(ZGlass* const* x, GLRnrDriver* rd, GLStateDiffs& c);
  void (*fToGL)     (ZGlass* const* x, GLRnrDriver* rd);
  void (*fContent)  (ZGlass* const* x, std::string& bytes); // Appends what Copy copies, for the render state.
  UInt_t (*fGroups) (const ZGlass* mod); // The groups the mod sets, by the class's bits; 0 for a class without Groups.
};

// Appends the bytes of each value; equal bytes, not equal values, so a NaN equals itself.
template<class... T> void AppendBytes(std::string& b, const T&... v)
{ (b.append(reinterpret_cast<const char*>(&v), sizeof(T)), ...); }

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
  void          check_fader_read();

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

  // One stack per mod class of backend.uses; docs/render-rules.md, "The mods a glass reads". Entry 0
  // is GL at BeginRender, each above it the one below with a mod applied to it; none has a group at Nop.
  struct StateStack
  {
    GledNS::ClassInfo   *fCI;
    GLStateFuncs         fFuncs;
    // The entries' lenses, fFuncs.fNLenses per entry. Made by ConstructLens, in no queen: no ID, no ray, no lock;
    // ~GLRnrDriver deletes them. Kept over renders as storage only; every render applies the mods to them again.
    std::vector<ZGlass*> fEntries;
    // The mod that pushed each entry; 0 for the bottom.
    std::vector<ZGlass*> fPushers;
    // The bottom at BeginRender; top-level unscoped mods change entry 0, pop_to_base resets it from this.
    std::vector<ZGlass*> fBase;
    // Per entry the groups that mods in scope set, by the class's bits (GLStateFuncs::fGroups); 0 at the bottom.
    std::vector<UInt_t>  fSet;
    std::vector<ZGlass*> fFirstBottom; // The bottom of the first render, to see what leaks across renders.
    Int_t                fTop;
    // Per entry the number of its content in fContentIds, -1 once the entry changed; CurrentRenderState fills it.
    std::vector<Int_t>                     fContent;
    std::unordered_map<std::string, Int_t> fContentIds; // Per render.

    ZGlass** entry(Int_t k) { return &fEntries[k * fFuncs.fNLenses]; }
  };
  enum CompareWhen_e { CW_AtDraw, CW_AfterPre, CW_AfterDraw, CW_AfterPost };

  // Per driver, so per pupil. Down a stack is scope; across the stacks, the tops together
  // are the state a draw is made under.
  std::vector<StateStack>        mStateStacks;
  Int_t                          mBlendStack;     // The index of ZGlBlending's stack; -1 for none.
  bool                           bStacksActive;   // BeginRender to EndRender.
  bool                           bValidateStacks; // Validation, not picking.
  bool                           bStacksSetUp;
  Int_t                          mStacksNUses;     // The classes of backend.uses at the last set-up.
  std::vector<GLStateDiffs::Diff> mStatePrevDiffs; // The differences at the last check.
  // Validation: the counts printed at exit.
  std::map<TString, ULong64_t>   mStateDiffs, mStateCalls;
  ULong64_t                      mStateDrawChecks, mStateCallChecks;
  std::set<TString>              mStateWarned;    // Warnings printed once, in every mode.

  void       stacks_setup();
  void       stacks_begin();
  void       check_stack_bottoms();
  StateStack* find_state_stack(GledNS::ClassInfo* ci);
  bool       has_state_stack(A_Rnr* rnr);
  void       compare_stacks(A_Rnr* rnr, CompareWhen_e when);
  void       note_stack_call(StateStack& s, const char* call, A_Rnr* rnr);
  void       stack_warn(const TString& msg);
  void       reset_stacks_to_base();
  void       print_stack_checks();

  // The render state: per render, numbers for the content of the stack tops, for the lamps and clip planes on, and
  // for the tuple of these; the lamps and clip planes are read back when the serial says one was turned on or off.
  UInt_t                                 mLightsSerial;  // Counts the Get and Return calls of both.
  UInt_t                                 mClipRender;    // mRnrCount at the last GetClipPlane.
  UInt_t                                 mRenderStateLightsAt; // mLightsSerial when the lights' number was made.
  std::vector<Int_t>                     mRenderStateKey; // The number of each stack's top, then the lights'.
  Int_t                                  mRenderState;
  bool                                   bRenderStateUsed; // Since BeginRender; its tables are then cleared.
  std::unordered_map<std::string, Int_t> mLightsIds, mRenderStateIds;
  std::string                            mRenderStateBytes;
  std::vector<RnrLamp>                   mRenderStateLamps; // As read for the lights' number.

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
  // GL 1's texture on unit 0 as the images tell it, each entry with what was applied before, known only in a batch.
  // Units TextureUnit and up hold the draws' textures by role in a batch; the flush binds 0 on them.
  struct TexEntry { const RnrTexture *fTex, *fPrev; bool bPrevKnown; GLuint fUnits[Renderable::TR_N]; };
  std::vector<TexEntry> mTexStack;
  const RnrTexture     *mUnit0;         // What GL 1 applies; 0 for nothing.
  bool                  bUnit0Known;    // False when GL_TEXTURE_2D is on with no texture told.
  GLuint                mUnitName[Renderable::TR_N];
  UInt_t                mUnitsUsed;     // By role, since the batch began.
  UInt_t                mTexBlockRender; // mRnrCount when the texture block was bound to its binding.
  Int_t                 mTexBlockLast[12]; // The texture block last uploaded, by bytes.
  bool                  bTexBlockLast;
  std::set<std::pair<GLuint, TimeStamp_t>> mTexelsChecked; // Validation: textures compared with GL, by name and stamp.
  std::deque<RenderState> mRenderStates; // Indexed by render state; kept over renders as storage.
  std::vector<GLDrawPart> *mDrawParts;   // The parts of a draw, checked before any is drawn.
  // Per item of the render queue, how GL draws it. A batch is the items between two flushes: they share the render
  // state and the projection read at the batch's first item, and they are drawn at the flush that ends it.
  std::vector<GLDrawCommand> *mDrawCommands;
  // The pipeline states of a render: a render state with a draw's own state, as GL draws it. Validation compares GL
  // with each pipeline state at its first item in a batch.
  std::vector<GLShaderNS::PipelineState> mPipelineStates;
  // By a key packing a draw's own state and its render state, each pipeline state's index and the render that
  // numbered it. The map is kept across renders, so that a render allocates no entries for keys seen before.
  struct PipelineStateId { UInt_t fRender; Int_t fId; };
  std::unordered_map<ULong64_t, PipelineStateId> mPipelineStateIds;
  std::vector<Int_t>                     mPipelineStatesChecked;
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
  std::set<TString>     mWarned;

  RenderState& render_state(Int_t rs);
  bool         count_fallback(Int_t reason);
  // A part's fallback reason, -1 for none; its program, texture and per-draw block. Before any batch begins, so that
  // the traversal can call Draw. With depth_off, judged with depth writes off, as the transparent pass draws the part.
  int          check_part(Renderable& rable, const RenderState& L, GLDrawPart& p, bool depth_off);
  // Places a part that was taken and adds it to the render queue, for the flush or for the transparent pass.
  void         list_part(Renderable& rable, Int_t rs, bool opaque, GLDrawPart& p, UChar_t pass, bool depth_off);
  Int_t        pipeline_state(const Renderable& rable, const RenderState& L, bool depth_off);
  void         check_pipeline_state(const Renderable& rable, Int_t key);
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
  // Validation: GL's unit 0 against what the driver takes it to apply; the units of the roles against what it bound;
  // the kind of texels against GL's, once per making of the texels.
  void         check_unit0(const char* where);
  void         check_units(const char* where, bool batch_open);
  void         check_texels(const RnrTexture& t);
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
  virtual void check_flushed(A_Rnr* rnr);
  virtual void check_post_op(A_Rnr* rnr, bool after);
  GLuint       mPostQuery;     // The query of check_post_op, open from before a post op while a batch is open.
  bool         bPostQueryOpen;
  bool         bPostSegOpen;   // True while the query counts: a batch is open and the driver draws nothing itself.
  A_Rnr       *mPostRnr;
  void         post_segment(bool open);
  void         print_counts();

  // GLED_RNR_STATE_STATS: the draws of a render that emit primitives, by GL_PRIMITIVES_GENERATED queries,
  // and how often the render state changes between them. Not in picking; nothing inside a display-list compile.
  struct MeasuredDraw
  {
    Int_t              fRenderState;
    Int_t              fRenderStateByRnr; // The render state with the lamps and clip planes by renderer, not by serial.
    GledNS::ClassInfo *fCI;
    ULong64_t          fPrims;
    bool               bInPlace;    // Not in the transparent pass, whose order is by depth.
  };
  Int_t                                  mStateStatsEvery, mStateStatsN, mStateStatsId;
  Double_t                               mStateStatsSums[14];
  std::vector<MeasuredDraw>              mDrawsMeasured;
  std::vector<std::pair<Int_t, GLuint>>  mDrawQueries;    // Draw and query; a nested draw splits the outer one's.
  std::vector<Int_t>                     mDrawsOpen;      // Begun and not ended; -1 for one in a display-list compile.
  bool                                   bQueryOpen;
  std::vector<GLuint>                    mQueryPool;      // Per driver: query objects belong to one context.
  UInt_t                                 mQueryPoolUsed;
  // Per render state of the render, the mods on top of the stacks.
  std::vector<TString>                   mRenderStatePushers;
  std::unordered_map<std::string, Int_t> mRenderStateByRnrIds;
  std::vector<TString>                   mStateStatsTop;      // Of the last render measured.
  // Of the same render: emitting draws and primitives per glass.
  std::vector<TString>                   mStateStatsByClass;

  // GLED_RNR_CENSUS: what became of each draw op, by the lens's class, and what the old way emitted, by queries around
  // the old draws, the other ops and the code between them. Not in picking; no query in a display-list compile.
  enum CensusCol_e { CC_Draws, CC_Taken, CC_Renderables, CC_Fallback, CC_Declined, CC_Without, CC_Off, CC_Listed,
                     CC_Mixed, CC_Old, CC_OldEmitting, CC_OldPrims, CC_Transparent, CC_OtherEmitting, CC_OtherPrims,
                     CC_FallbackReason, CC_N = CC_FallbackReason + FR_N };
  typedef std::array<ULong64_t, CC_N> CensusCounts;
  struct CensusClass
  {
    GledNS::ClassInfo *fCI;      // 0 for the code outside the ops.
    TString            fRnrName; // Of its renderer, when not <glass>_GL_Rnr.
    CensusCounts       fRender = {}, fWindow = {}, fAll = {};
  };
  struct CensusFrame
  {
    Int_t   fClass, fRec;  // fRec: the record of its queries, -1 before the first.
    UChar_t fKind, fOutcome;
    bool    bOld, bListed;
    // fTransparent: of fRenderables, those listed for the transparent pass.
    UInt_t  fRenderables, fFallbacks, fTransparent;
  };
  struct CensusRec { Int_t fClass; bool bOld; ULong64_t fPrims; };

  std::atomic<Int_t>                            mCensusAsked;   // -1, or the switch from SetCensusOn.
  Int_t                                         mCensusEvery;   // Renders a census line is printed after; 0 for none.
  bool                                          bCensusOn;
  Int_t                                         mCensusId;
  Int_t                                         mCensusQuery;   // The frame whose query is open; -1 for none.
  std::vector<CensusClass>                      mCensusClasses;
  std::unordered_map<GledNS::ClassInfo*, Int_t> mCensusIdx;
  std::vector<CensusFrame>                      mCensusFrames;
  std::vector<CensusRec>                        mCensusRecs;
  std::vector<std::pair<Int_t, GLuint>>         mCensusQueries; // Record and query.
  ULong64_t                                     mCensusRenders[2], mCensusPure[2], mCensusPicks[2]; // Window, all.
  // The items of the render queue and the batches drawn, window and all; a batch that drew items counts.
  ULong64_t                                     mCensusItems[2], mCensusBatches[2];
  UInt_t                                        mBatchesInRender;
  std::map<TString, CensusCounts>               mCensusPub;     // fAll by glass, for RnrCensus; under its mutex.
  ULong64_t                                     mCensusPubTot[5];

  Int_t        census_class(A_Rnr* rnr);
  virtual void census_push(A_Rnr* rnr, CensusKind_e kind);
  virtual void census_pop();
  virtual void census_outcome(CensusOutcome_e o);
  void         census_suspend();
  void         census_resume();
  void         census_begin_render();
  void         census_end_render();
  void         census_print(bool all);
  static void  census_print_at_exit();

  GLuint       next_query();
  virtual void measure_draw(A_Rnr* rnr, bool after);
  void         begin_draw_query(Int_t draw);
  void         close_draw_queries();
  TString      render_state_pushers();
  void         end_state_stats_render();
  void         print_state_stats_top();
  static void  print_state_stats_at_exit();

  virtual void check_stacks(A_Rnr* rnr, bool after);
  virtual void print_rnrmod_reads();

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
  virtual void  check_entry_frame(A_Rnr* rnr);
  bool          modelview_is_pm_stack();
  virtual void  CheckCulled(const TString& what, const Float_t* ctr_ext);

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
    if (bValidation) check_fader_read();
    return (ZGlColorFader&) *mFaderStack->get_active()->fLens;
  }
  // Without counting a read: for the driver's own reads, as FromGL at each BeginRender.
  ZGlColorFader& PeekColorFader() { return (ZGlColorFader&) *mFaderStack->get_active()->fLens; }

  // The functions of a mod class, by its renderer's GLStateRegistration.
  static void RegisterState(FID_t fid, const GLStateFuncs& f);

  // By a renderer that sets GL 1's texture on unit 0 and pushes GL_TEXTURE_BIT, as ZImage's PreDraw, after it set them;
  // PopTexture after its glPopAttrib, which also gives the units of the roles back their bindings at the push.
  void PushTexture(const RnrTexture* tex);
  void PopTexture(const RnrTexture* tex);
  // What GL 1 applies on unit 0 as the renderers told it; 0 for nothing or not known.
  const RnrTexture* Unit0Texture() const { return bUnit0Known ? mUnit0 : 0; }

  // Called by the mods of backend.uses after they set GL in PreDraw and Draw, under the running op's lock;
  // PopState, in PostDraw, sets GL from the entry below. All do nothing outside BeginRender..EndRender.
  void PushState(A_Rnr* rnr, ZGlass* mod);
  void ApplyUnscoped(A_Rnr* rnr, ZGlass* mod);
  void PopState(A_Rnr* rnr, ZGlass* mod);
  // After an exception in a render: each stack back to its bottom, in GL too; no texture told, none on the units.
  void UnwindStates();
  // The lenses on top of the state stack of the class, fNLenses of them; 0 outside a render.
  ZGlass* const* StateTop(GledNS::ClassInfo* ci);
  // Equal within a render exactly when the stack tops have equal content and equal lamps and clip planes
  // are on; -1 outside a render. Not the colour fader.
  Int_t CurrentRenderState();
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
  // GLED_RNR_CENSUS=N counts from the start and prints every N renders and at exit; SetCensusOn from the next render.
  void         SetCensusOn(bool on) { mCensusAsked = on; }
  // A count of the census since it started: of a glass, or of all with glass 0; RnrCensus says what. Of all only:
  // renders, pure, picks, items (the render queue's items) and batches.
  ULong64_t    CensusCount(const char* glass, const char* what);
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
// For a test macro: switches the census of every GL driver from its next render.
void      SetRnrCensus(Bool_t on);
// For a test macro: a count of the census of every GL driver, by its last render, of a glass, or of all with "", what
// a census column (draws, taken, ...) or a fallback reason names; of all, also renders, pure and picks.
ULong64_t RnrCensus(const char* glass, const char* what);

// A static object of this in a mod renderer's source registers its class at library load, before the rules,
// apart from the glue. The class must also be in backend.uses: without both, PostDraw restores nothing.
template<class G, class R, int N = 1>
struct GLStateRegistration
{
  GLStateRegistration()
  { GLRnrDriver::RegisterState(G::FID(), { N, apply, copy, from_gl, compare_gl, to_gl, content, groups }); }

  // The renderer's statics of these names; N is the lenses per entry. Apply, FromGL and CompareGL
  // take one lens, or with N > 1 the array of an entry's lenses.
  template<class T> static std::array<T*, N> lenses(ZGlass* const* x)
  {
    std::array<T*, N> a;
    for (int i = 0; i < N; ++i) a[i] = static_cast<T*>(x[i]);
    return a;
  }

  static void apply(ZGlass* const* into, const ZGlass* mod)
  {
    if constexpr (N == 1) R::Apply(static_cast<G&>(*into[0]), static_cast<const G&>(*mod));
    else                  R::Apply(lenses<G>(into).data(), static_cast<const G&>(*mod));
  }
  static void copy(ZGlass* const* into, ZGlass* const* from)
  { for (int i = 0; i < N; ++i) R::Copy(static_cast<G&>(*into[i]), static_cast<const G&>(*from[i])); }
  static void from_gl(ZGlass* const* x, GLRnrDriver* rd)
  {
    if constexpr (N == 1) R::FromGL(static_cast<G&>(*x[0]), rd);
    else                  R::FromGL(lenses<G>(x).data(), rd);
  }
  static void compare_gl(ZGlass* const* x, GLRnrDriver* rd, GLStateDiffs& c)
  {
    if constexpr (N == 1) R::CompareGL(static_cast<const G&>(*x[0]), rd, c);
    else                  R::CompareGL(lenses<const G>(x).data(), rd, c);
  }
  static void to_gl(ZGlass* const* x, GLRnrDriver* rd)
  { for (int i = 0; i < N; ++i) R::ToGL(static_cast<const G&>(*x[i]), rd); }
  static void content(ZGlass* const* x, std::string& bytes)
  { for (int i = 0; i < N; ++i) R::Content(static_cast<const G&>(*x[i]), bytes); }
  static UInt_t groups(const ZGlass* mod)
  {
    if constexpr (requires (const G& g) { R::Groups(g); }) return R::Groups(static_cast<const G&>(*mod));
    else                                                    return 0;
  }
};

// A static object of this in a mod renderer's source registers its class as the item drawer.
template<class G, class R>
struct GLItemDrawerRegistration
{
  GLItemDrawerRegistration()
  { GLRnrDriver::RegisterItemDrawer(G::FID(), [](A_Rnr* r) -> GLItemDrawer* { return static_cast<R*>(r); }); }
};

} // endnamespace gled

#endif
