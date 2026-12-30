// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLRenderQueue_H
#define GledCore_GLRenderQueue_H

#include <RnrBase/RnrDriver.h>
#include <RnrBase/Renderable.h>
#include <Stones/RadixSort.h>
#include "GLShaderNS.h"

#include <GL/glew.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <unordered_map>
#include <vector>

namespace gled {

class GLRnrDriver;
class GLResourceCache;
struct GLInstancedDraws;
struct GLDrawTextures;
struct GLDrawCommand;

// A part of a draw as SubmitRenderables checked it: its program, colour texture and per-draw block, coloured at
// the draw.
struct GLDrawPart
{
  int                      fVariant;
  bool                     bStroke, bColours;
  const RnrTexture        *fOwn;
  GLShaderNS::BlockPerDraw fPerDraw;
};

// The GL side of the render queue, per driver, so per context: how GL draws each item, the batches from their first
// item to the flush, the instanced draws and the uniform ring, the transparent pass, and what is bound between draws;
// the render states' GL data and blocks; the receiver's feed. The meshes and programs are the Eye's (mResourceCache).
class GLRenderQueue
{
  friend class GLValidation;

public:
  GLRenderQueue(GLRnrDriver& rd);
  ~GLRenderQueue();

  // The values of a render state of this render that a renderable had; 0 for none.
  const RnrRenderState* RenderStateOf(Int_t rs);

  enum Count_e { RC_Renders, RC_Drawn, RC_ProgramBinds, RC_MeshBinds, RC_PointBinds, RC_RenderStateBinds,
                 RC_Flushes, RC_RenderUploads, RC_PerDrawUploads, RC_ScopeUploads, RC_LightsUploads,
                 RC_MeshUploads, RC_InstancedDraws, RC_MultiInstanceDraws, RC_UniformRingWrites,
                 RC_UniformRingWaits, RC_DrawCalls, RC_TexBinds, RC_TexUploads, RC_TexelUploads, RC_N };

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
    // The Renderable::fExtraTrackedColorBits that CurrentRenderState numbered this state with.
    UChar_t        fExtraTrackedColorBits = 0;
  };

  // The switch of instancing asked for, and the render's items and pipeline states cleared.
  void         BeginRender();
  // Fences this render's part of the uniform ring.
  void         EndRender();
  // The GL data of a render state of this render, made at its first renderable; extra_bits holds the
  // Renderable::fExtraTrackedColorBits that CurrentRenderState numbered rs with.
  RenderState& GetRenderState(Int_t rs, UChar_t extra_bits = 0);
  // A part's fallback reason, -1 for none; its program, texture and per-draw block. Before any batch begins, so that
  // the traversal can call Draw. With depth_off, judged with depth writes off, as the transparent pass draws the part.
  int          CheckPart(Renderable& rable, const RenderState& L, GLDrawPart& p, bool depth_off);
  // Places a part that was taken and adds it to the render queue, for the flush or for the transparent pass.
  void         ListPart(Renderable& rable, Int_t rs, bool opaque, GLDrawPart& p, UChar_t pass, bool depth_off);
  // Takes the receiver the driver took for this render and gives it the camera; the renderables follow, but not in a
  // display-list compile, whose content later renders replay without the traversal.
  void         BeginReceiver(RnrRenderableReceiver* r);
  // A draw falls back, -1 for no count; a receiver still gets its parts, which go to the render queue as fallbacks.
  bool         FallBack(Renderable* const* parts, Int_t n, Int_t reason);
  void         FeedReceiver(const Renderable& rable);
  // Opens a batch at its first item: sets up what a render needs once, and takes the camera on top.
  void         BeginBatch();
  // The flush: draws the batch and gives the bindings back.
  void         Flush();
  // Called after the driver bound another target: the next batch writes its render block anew.
  void         NewTarget() { mBlockCamera = mSkyCamera = -1; }
  // Sorts the items listed for the transparent pass and draws them: the render camera's first, then each pushed
  // camera's.
  void         DrawTransparent();
  // With a context of the pupils' share group current: deletes the buffers, and lets the resource cache go.
  void         FreeGLResources();

  // Picking by ID, after the GL_SELECT pass of a pick render: an item of the render queue with a fragment in the pick
  // volume, by its slot, its index in the render queue, and the least and greatest window depth of its fragments.
  struct PickFound { UInt_t fSlot; Float_t fZMin, fZMax; };
  // The ID pass: draws the items of the pick render into a target of w by h pixels, which the cameras' projections map
  // the pick volume onto, in instanced draws by mesh, split only by what changes coverage. With list, every fragment
  // widens its item's depth range, hidden or not; else the depth test leaves the visible item per pixel. False when it
  // drew nothing.
  bool         PickItems(Int_t w, Int_t h, bool list, std::vector<PickFound>& found);
  // The ID pass in list mode over the queue of the last render, for GLQueuePick. Unlike PickItems it takes the
  // items of the transparent pass and leaves out those of pushed cameras and in pixels. With a volume it also leaves
  // out the items whose boxes lie outside it. It writes two depths per slot into buffer, made anew when cap is
  // smaller, and returns the items drawn, 0 for none, -1 when the pass cannot run.
  Int_t        PickQueue(Int_t w, Int_t h, const RnrFrustum* volume, GLuint& buffer, GLsizeiptr& cap);
  // The slots the last ID pass drew.
  const std::vector<UInt_t>& PickedSlots() const { return mPickOrder; }
  // Of the last ID pass: the items it could draw, culled ones included, and those its volume culled.
  UInt_t       PickQueued() const { return mPickQueued; }
  UInt_t       PickCulled() const { return mPickCulled; }
  // Gives the slot of the item visible at pixel (x, y) of the target, or 0xffffffff for none, and its depth in z. Valid
  // after PickItems without list and before pass 2.
  UInt_t       PickedAt(Int_t x, Int_t y, Float_t& z) const;
  // Pass 2: the item of slot alone, under the depth test; the instance and the triangle in the mesh at its nearest
  // pixel. False for none.
  bool         PickSubIds(UInt_t slot, Int_t w, Int_t h, Int_t& instance, Int_t& triangle);

  // The counts of the renderable draws, by Count_e.
  const ULong64_t* Counts() const { return mCounts; }
  // Sets the counts, as the driver restores them after a render that is not counted.
  void             SetCounts(const ULong64_t* c) { std::copy(c, c + RC_N, mCounts); }
  // CPU seconds waited for the GPU to free a part of the uniform ring, over the queue's life.
  Double_t         UniformRingWaitTime() const { return mUniformRingWaitTime; }
  // The bytes and CPU seconds of the ID pass's readbacks, over the queue's life.
  ULong64_t        PickReadBytes() const { return mPickReadBytes; }
  Double_t         PickReadTime() const { return mPickReadTime; }
  // From the next render.
  void             UseInstancing(bool on) { mInstancingAsked = on; }
  GLResourceCache* ResourceCache() const { return mResourceCache; }
  // The units of the roles as a batch bound them; RestoreUnits gives them back what they bound at a texture's push.
  const GLuint*    UnitNames() const { return mUnitName; }
  void             RestoreUnits(const GLuint* units);
  // After an exception in a render: no texture on the units of the roles.
  void             UnbindUnits();

private:
  GLRnrDriver          &fRD;

  RadixSort<UInt_t, UInt_t> mTransparentRadix;
  std::vector<UInt_t>       mTransparentKeys, mTransparentRanks, mTransparentIdx, mTransparentOrder;
  std::vector<UInt_t>       mTransparentByCamera; // The items of the transparent pass, grouped by camera.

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
  // While DrawTransparent draws the items, from their render states and pipeline states and not from the stacks.
  bool         bInTransparentPass;

  GLResourceCache     *mResourceCache;
  GLuint                mVAO, mUBO[5]; // The render, draw, glass and texture blocks, and the sky's render block.
  UInt_t                mBatchRender;   // mRnrCount at the last render's first renderable.
  // Cameras by their index in the driver's render cameras: of the batch, and of the matrices in the render block and
  // in the sky's render block, -1 for none.
  Int_t                 mBatchCamera, mBlockCamera, mSkyCamera;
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
  Float_t               mLastColour[4]; // Of the last renderable since the batch began, for Flush.
  bool                  bLastColour;
  // Units TextureUnit and up hold the draws' textures by role in a batch; the flush binds 0 on them.
  GLuint                mUnitName[Renderable::TR_N];
  UInt_t                mUnitsUsed;     // By role, since the batch began.
  UInt_t                mTexBlockRender; // mRnrCount when the texture block was bound to its binding.
  Int_t                 mTexBlockLast[20]; // The texture block last uploaded, by bytes.
  bool                  bTexBlockLast;
  std::deque<RenderState> mRenderStates; // Indexed by render state; kept over renders as storage.
  // Per item of the render queue, how GL draws it. A batch is the items between two flushes: they share the render
  // state and the camera, and they are drawn at the flush that ends it.
  std::vector<GLDrawCommand> *mDrawCommands;
  // The pipeline states of a render: a render state with a draw's own state, as GL draws it.
  std::vector<GLShaderNS::PipelineState> mPipelineStates;
  // By a key packing a draw's own state and its render state, each pipeline state's index and the render that
  // numbered it. The map is kept across renders, so that a render allocates no entries for keys seen before.
  struct PipelineStateId { UInt_t fRender; Int_t fId; };
  std::unordered_map<ULong64_t, PipelineStateId> mPipelineStateIds;
  bool                  bBatchBound;   // From bind_batch to unbind_batch.
  // Instanced draws: equal renderables of an opaque render state, drawn at the flush as one instanced call each;
  // under any other render state, only adjacent ones, drawn before the next draw.
  GLInstancedDraws     *mInstanced;
  std::atomic<Int_t>    mInstancingAsked; // -1, or the switch from UseInstancing for the next render.
  bool                  bInstancingOn;
  Int_t                 mInstancingGL;  // -1 before the first batch, then whether the vertex stage reads an SSBO.
  // The uniform ring: a buffer mapped for good, which the instanced program reads by base instance. A render writes its
  // per-draw blocks to one of UniformRingParts parts, which a fence at its end guards until the GPU has read them.
  GLuint                mUniformRing;
  GLShaderNS::BlockPerDraw *mUniformRingPtr;
  Int_t                 mUniformRingPartSize, mUniformRingPart, mUniformRingUsed; // In per-draw blocks.
  UInt_t                mUniformRingRender; // mRnrCount of the render the part is written by.
  // A part is reused when the GPU is done with the render that wrote it. A headset frame has several renders (the
  // panel, the two eyes, picks), so with fewer parts an eye can wait for its own frame's GPU work.
  static constexpr Int_t UniformRingParts = 8;
  GLsync                mUniformRingFence[UniformRingParts];
  bool                  bUniformRingFailed; // The buffer could not be mapped; per-draw blocks go to the uniform buffer.

  ULong64_t             mCounts[RC_N];
  Double_t              mUniformRingWaitTime;
  ULong64_t             mPickReadBytes;
  Double_t              mPickReadTime;

  Int_t        pipeline_state(const Renderable& rable, const RenderState& L, bool depth_off);
  // The driver's values of a renderable: its render state, its camera, its global transform, the colour times the
  // fader. The fader is not read for a mesh with a colour per vertex, which it leaves as it is.
  // With global_set, rable already holds the global transform that CheckPart computed.
  void         set_world_transform(Renderable& rable, Int_t rs, bool fade, bool global_set = false);
  // A renderable's global transform, as Renderable::fGlobal says.
  HTransD      global_of(const Renderable& rable);

  void         base_widths();

  // Binds the textures of a textured draw and uploads its block, what differs from the draw before.
  void         bind_tex(const GLDrawTextures& t);

  void         draw_batch();
  // Uploads the matrices of the batch's camera to the render block when it holds another camera's.
  void         render_block();
  void         bind_batch();
  void         unbind_batch();
  void         draw_item(const RnrRenderItem& it, const GLDrawCommand& r);
  // Binds what differs from the draw before: the program, the render state's blocks, the mesh or a stroke's patch.
  void         bind_draw(GLuint prog, Int_t rs, const REveRenderData* mesh, TimeStamp_t stamp, bool stroke);
  void         bind_program(GLuint prog);
  void         bind_mesh(const REveRenderData* mesh, TimeStamp_t stamp, bool stroke);
  // A stroke's points, after its patch.
  void         bind_points(const Renderable& rable);
  // The bound mesh, whole or its index ranges.
  void         draw_bound(const UInt_t* ranges, Int_t n_ranges);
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

  // What an item of the ID pass draws with that changes its coverage, and its mesh: the items of one key join an
  // instanced draw, but for strokes and items with ranges, drawn alone. fPlanes indexes mPickPlanes; fCull is GL_NONE
  // when no faces are culled; the widths are 0 for faces.
  struct PickKey
  {
    const REveRenderData *fMesh;
    TimeStamp_t           fStamp;
    Int_t                 fCamera, fPlanes;
    GLenum                fCull, fFrontFace;
    Float_t               fLineWidth, fPointSize;
    bool                  bAlone;
  };
  // The ID pass's target, an R32UI colour, a depth and pass 2's R32UI colour of triangles, and its size; the buffers of
  // its records, of the list's depth ranges and of its Scope and Pick blocks; the framebuffers bound before it.
  GLuint                mPickFBO, mPickRB[3], mPickRecords, mPickDepths, mPickUBO[2];
  Int_t                 mPickW, mPickH;
  GLint                 mPickPrevFB[2];
  // Per item of the render queue its key; the items drawn, in the order of their keys; the clip planes of the render
  // states, as the Scope block holds them, each set once, and the set of each render state, -1 before it is known; the
  // records of the instanced draws.
  std::vector<PickKey>                  mPickKeys;
  std::vector<UInt_t>                   mPickOrder;
  UInt_t                                mPickQueued = 0, mPickCulled = 0;
  std::vector<std::array<Float_t, 24>>  mPickPlanes;
  std::vector<Int_t>                    mPickPlaneIds;
  std::vector<GLShaderNS::BlockPerDraw> mPickRecordData;
  // The readback: per pixel the item or the instance, the depth, and in pass 2 the triangle; the list's depth ranges,
  // two per slot, in mPickIds.
  std::vector<UInt_t>   mPickIds, mPickTriangles;
  std::vector<Float_t>  mPickZ, mPickZRange;
  // What the draw before set: its key's camera, clip planes, culling and widths.
  PickKey               mPickLast;

  PickKey      pick_key(UInt_t i);
  // The widths in pixels that the ID pass draws item i's lines and points with, 0 for a mesh of other primitives.
  void         pick_widths(UInt_t i, Float_t& line, Float_t& point) const;
  // Whether the box of item i's mesh may reach into volume, its side planes widened by half the item's width plus a
  // pixel. An item without a box, such as a stroke, is always in.
  bool         pick_in(const RnrFrustum& volume, UInt_t i) const;
  // Draws the ID pass of PickItems, or of PickQueue when depths is not 0; then the depth ranges go into depths.
  // With a volume it leaves out the items outside it. It leaves the target bound. Returns 1 when it drew, 0 without
  // items, -1 when it cannot draw.
  Int_t        pick_draws(Int_t w, Int_t h, bool list, GLuint depths = 0, const RnrFrustum* volume = 0);
  // Binds the target, cleared, and sets the GL state of the ID pass; false when there is no target.
  bool         begin_pick(Int_t w, Int_t h, UInt_t what);
  void         end_pick();
  // The camera, clip planes, culling and widths of k, where they differ from the draw before.
  void         pick_state(const PickKey& k);
  // One item without records: its slot in the Pick block, its per-draw block.
  void         pick_alone(UInt_t slot, UInt_t what);
  void         read_pick(Int_t w, Int_t h, bool triangles = false);
};

} // endnamespace gled

#endif
