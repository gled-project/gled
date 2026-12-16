// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLRnrDriver_H
#define GledCore_GLRnrDriver_H

#include <RnrBase/RnrDriver.h>
#include <RnrBase/ResExtensa.h>
#include <Gled/GTime.h>
#include <Stones/RadixSort.h>
#include "GLFoldDiffs.h"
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
struct GLRexStore;
struct GLRexRows;
struct GLRexTex;
struct GLRexPart;
struct GLFrameRec;

// Implemented by the renderer of a mod class that can draw an item in place of the item's own GL
// calls; registered with GLItemDrawerRegistration. False leaves the draw to the item's renderer.
class GLItemDrawer
{
public:
  virtual ~GLItemDrawer() {}
  virtual bool DrawItem(GLRnrDriver* rd, A_Rnr* item) = 0;
};

// The functions by which the GL driver keeps the resolved lenses of a mod class
// of backend.uses; the class's renderer registers them (GLFoldRegistration).
struct GLFoldFuncs
{
  Int_t   fNLenses; // Per stack entry: 1, or 2 for a class with a front and a back face.
  void (*fFold)     (ZGlass* const* into, const ZGlass* mod);
  void (*fCopy)     (ZGlass* const* into, ZGlass* const* from);
  void (*fFromGL)   (ZGlass* const* x, GLRnrDriver* rd);
  void (*fCompareGL)(ZGlass* const* x, GLRnrDriver* rd, GLFoldDiffs& c);
  void (*fToGL)     (ZGlass* const* x, GLRnrDriver* rd);
  void (*fContent)  (ZGlass* const* x, std::string& bytes); // Appends what Copy copies, for the state label.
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

  RadixSort<UInt_t, UInt_t> mBlendedRadix;
  std::vector<UInt_t>       mBlendedKeys, mBlendedRanks, mBlendedIdx, mBlendedOrder;

  // The pass by the resolved ZGlBlending: of the innermost blending that set the blend op, its algorithm; with none,
  // sorted, for a renderer blended by its own state. None in picking and in a display-list compile.
  virtual UChar_t blended_pass();
  // The GL state of the blended pass as set for the item before: its key; its label, and by value the label's blend
  // colour, smoothing and hints, which labels of other content share; GL's widths.
  struct FlushCache
  {
    Int_t   fKey = -1, fLabel = -1;
    bool    bLabelState = false;
    Float_t fBlendColor[4] = {};
    Int_t   fPointHint = 0, fLineHint = 0;
    bool    bPointSmooth = false, bLineSmooth = false;
    Float_t fLineWidth = -1, fPointSize = -1;
  };
  void         flush_state(const RnrFrameItem& it, const GLFrameRec& r, FlushCache& c);
  bool         bInFlush;     // While FlushBlended draws the items, from their labels and keys and not from the folds.

  // Selection has no blending or depth order, so blended draws are picked in place.
  virtual bool can_defer() { return bDeferBlended && ! bInPicking && ! bInDLRebuild; }

  void push_blended_frame(PMSEntry& pmse, ZNode* node, const ZTrans& gcs);
  void draw_blended(UInt_t ob, UInt_t oe);

  // GL state at the start of the scene, restored before the blended draws so
  // that state leaked in the scene does not reach them; lamps are kept. Only
  // once the driver has deferred a draw, so other scenes are left as they were.
  bool  bBaseState, bBasePushed;
  GLint mBaseAttribDepth;
  void  pop_to_base();

  // One stack per mod class of backend.uses; docs/render-rules.md, "The mods a glass reads". Entry 0
  // is GL at BeginRender, each above it the one below with a mod folded over it; none has a group at Nop.
  struct FoldStack
  {
    GledNS::ClassInfo   *fCI;
    GLFoldFuncs          fFuncs;
    // Resolved lenses, fFuncs.fNLenses per entry. Made by ConstructLens, in no queen: no ID, no ray, no lock;
    // ~GLRnrDriver deletes them. Kept over renders as storage only; every render refolds them.
    std::vector<ZGlass*> fEntries;
    // The mod that pushed each entry; 0 for the bottom and for a replay's entry (fold_replay_end).
    std::vector<ZGlass*> fPushers;
    // The bottom at BeginRender; top-level unscoped mods change entry 0, pop_to_base resets it from this.
    std::vector<ZGlass*> fBase;
    // Per entry the groups that mods in scope set, by the class's bits (GLFoldFuncs::fGroups); 0 at the bottom.
    std::vector<UInt_t>  fSet;
    std::vector<ZGlass*> fFirstBottom; // The bottom of the first render, to see what leaks across renders.
    Int_t                fTop;
    // Per entry the number of its content in fContentIds, -1 once the entry changed; StateLabel fills it.
    std::vector<Int_t>                     fContent;
    std::unordered_map<std::string, Int_t> fContentIds; // Per render.

    ZGlass** entry(Int_t k) { return &fEntries[k * fFuncs.fNLenses]; }
  };
  enum FoldWhen_e { FW_AtDraw, FW_AfterPre, FW_AfterDraw, FW_AfterPost };

  // Per driver, so per pupil. Down a stack is scope; across the stacks, the tops together
  // are the state a draw is made under.
  std::vector<FoldStack>         mFold;
  Int_t                          mBlendFold;      // The index of ZGlBlending's stack; -1 for none.
  bool                           bFoldActive;     // BeginRender to EndRender.
  bool                           bFoldCheck;      // Check mode, not picking.
  bool                           bFoldSetUp;
  bool                           bFoldInReplay;
  Int_t                          mFoldNUses;      // The classes of backend.uses at the last set-up.
  ZGlBlending                   *mReplayBlending; // Only DepthMaskOp Off, as draw_blended sets GL.
  std::vector<GLFoldDiffs::Diff> mFoldPrevDiffs;  // The differences at the last check.
  // Check mode: the counts printed at exit.
  std::map<TString, ULong64_t>   mFoldDiffs, mFoldCalls;
  ULong64_t                      mFoldDrawChecks, mFoldCallChecks;
  std::set<TString>              mFoldWarned;     // Warnings printed once, in every mode.

  void       fold_setup();
  void       fold_begin();
  void       fold_check_bottom();
  FoldStack* find_fold_stack(GledNS::ClassInfo* ci);
  bool       is_fold_class(A_Rnr* rnr);
  void       fold_compare(A_Rnr* rnr, FoldWhen_e when);
  void       fold_note_call(FoldStack& s, const char* call, A_Rnr* rnr);
  void       fold_warn(const TString& msg);
  void       fold_reset_to_base();
  void       fold_replay_begin();
  void       fold_replay_end();
  void       print_fold();

  // The state label: per render, numbers for the content of the stack tops, for the lamps and clip planes on, and
  // for the tuple of these; the lamps and clip planes are read back when the serial says one was turned on or off.
  UInt_t                                 mLightsSerial;  // Counts the Get and Return calls of both.
  UInt_t                                 mClipRender;    // mRnrCount at the last GetClipPlane.
  UInt_t                                 mLabelLightsAt; // mLightsSerial when the lights' number was made.
  std::vector<Int_t>                     mLabelKey;      // The number of each stack's top, then the lights'.
  Int_t                                  mLabel;
  bool                                   bLabelUsed;     // Since BeginRender; its tables are then cleared.
  std::unordered_map<std::string, Int_t> mLightsIds, mLabelIds;
  std::string                            mLabelBytes;
  std::vector<RnrLamp>                   mLabelLamps;    // As read for the lights' number.

  // ResExtensa draws: per driver, so per context, what is bound and the labels; the meshes and programs are the Eye's
  // (mRexStore). RR_TexScope: GL 1 applies another texture than the draw's own; RR_Texture: one no renderer told.
  enum RexRefusal_e { RR_Picking, RR_DisplayList, RR_NoShader, RR_NoFold, RR_FrozenColour, RR_TexScope, RR_TexNoUV,
                       RR_TexDecal, RR_Singular, RR_ModelView, RR_NoSteps, RR_PolygonMode, RR_ClipPlane, RR_Texture,
                       RR_Program, RR_Fog, RR_N };
  enum RexCount_e   { RC_Renders, RC_Drawn, RC_ProgramBinds, RC_MeshBinds, RC_PointBinds, RC_LabelBinds, RC_LetGo,
                       RC_RenderUploads, RC_DrawUploads, RC_ScopeUploads, RC_LightsUploads, RC_MeshUploads,
                       RC_Rows, RC_InstancedRows, RC_RingRecords, RC_RingWaits, RC_DrawCalls, RC_TexBinds,
                       RC_TexUploads, RC_N };

  // Per label of a render, from its first ResExtensa: its state, what refuses it, its blocks.
  struct RexLabel
  {
    RnrLabelState fState;
    UInt_t        fRender   = 0; // mRnrCount when taken.
    UInt_t        fUploaded = 0; // mRnrCount when its blocks were uploaded.
    Int_t         fRefusal  = -1;
    bool          bUnfilled = false; // Faces in line or point mode can show: draws of faces are refused.
    bool          bUnfilledOpen = false; // So too, for the faces of an open surface.
    GLShaderNS::PipelineState fPS {};    // For a draw with its own state.
    bool          bFlat     = false;
    // Blending off, the depth test less or less-equal, depth writes on: the order of draws decides only where
    // faces lie on each other, so its ResExtensas join rows.
    bool          bOpaque   = false;
    GLuint        fUBO[2]   = {}; // The scope and lights blocks.
  };

  GLRexStore          *mRexStore;
  std::atomic<Int_t>    mRexAsked;     // -1, or the switch from SetRexOn for the next render.
  bool                  bSceneRender;  // From SetSceneRender.
  Int_t                 mRexGL45;       // -1 before the first ResExtensa.
  GLuint                mRexVAO, mRexUBO[5]; // The render, draw, glass and texture blocks, and the sky's render block.
  UInt_t                mRexRender;     // mRnrCount at the last render's first ResExtensa.
  ZTrans                mRexProj;       // In the render block.
  // Records hold global positions less this point, the frame's head or the render's eye, which keeps floats precise
  // far from the global origin; the render block's view adds it back.
  Double_t              mFrameOrigin[3];
  ZTrans                mRexView;       // The render's view with the origin added.
  ZTrans                mSkyProj;       // The projection in the sky's render block.
  GLuint                mHeldProgram;
  const REveRenderData *mHeldMesh, *mHeldPoints; // The mesh or a stroke's patch; a stroke's points.
  TimeStamp_t           mHeldMeshStamp, mHeldPointsStamp;
  Int_t                 mHeldLabel, mHeldIndexCount, mHeldSegments;
  Int_t                 mHeldVertexCount; // Of a mesh without an index entry, drawn in order.
  GLenum                mHeldIndexType, mHeldPrim;
  bool                  bHeldColours;   // The held mesh has a colour per vertex.
  UInt_t                mVAOAttribs;    // The locations enabled in the vertex array, by bit.
  std::vector<GLsizei>      mRangeCounts;  // A ResExtensa's index ranges, as glMultiDrawElements takes them.
  std::vector<const void*>  mRangeOffsets;
  Float_t               mBaseLineWidth, mBasePointSize; // GL's at the hold, read at the first draw that sets one.
  bool                  bBaseWidths;    // Read since the hold.
  // The colour attribute's value is negative, which an instanced program reads as no colour per vertex. Other
  // attributes can alias it in the old way, so a hold forgets it.
  bool                  bColNegative;
  Float_t               mRexColour[4];  // Of the last ResExtensa since the hold, for release_rex.
  bool                  bRexColour;
  // GL 1's texture on unit 0 as the images tell it, each entry with what was applied before, known only under a hold.
  // Units TextureUnit and up hold the draws' textures by role from the hold to the let-go, which binds 0 on them.
  struct TexEntry { const RnrTexture *fTex, *fPrev; bool bPrevKnown; GLuint fUnits[ResExtensa::TR_N]; };
  std::vector<TexEntry> mTexStack;
  const RnrTexture     *mUnit0;         // What GL 1 applies; 0 for nothing.
  bool                  bUnit0Known;    // False when GL_TEXTURE_2D is on with no texture told.
  GLuint                mUnitName[ResExtensa::TR_N];
  UInt_t                mUnitsUsed;     // By role, since the hold.
  UInt_t                mTexBlockRender; // mRnrCount when the texture block was bound to its binding.
  Int_t                 mTexBlockLast[12]; // The texture block last uploaded, by bytes.
  bool                  bTexBlockLast;
  std::set<std::pair<GLuint, TimeStamp_t>> mTexelsChecked; // Check mode: textures compared with GL, by name and stamp.
  std::deque<RexLabel> mRexLabels;     // Indexed by label; kept over renders as storage.
  std::vector<GLRexPart> *mRexParts;   // The parts of a draw, checked before any is drawn.
  // Per item of the frame list, how GL draws it. A run is the items between two let-gos: they share the label and
  // the projection read at the run's first item, and they are drawn at the let-go that ends it.
  std::vector<GLFrameRec> *mFrameRecs;
  // The pipeline-state keys of a render: a label with a draw's own state, as GL draws it. Check mode compares GL
  // with the key at the first item of each key in a run.
  std::vector<GLShaderNS::PipelineState> mStateKeys;
  // Each key's index and the render that numbered it. The map is kept across renders, so that a render allocates
  // no entries for keys seen before.
  struct StateKeyId { UInt_t fRender; Int_t fId; };
  std::unordered_map<ULong64_t, StateKeyId> mStateKeyIds;
  std::vector<Int_t>                     mStateKeysChecked;
  ZTrans                mRunProj;
  bool                  bRunBound;     // Inside a submit, while the run's bindings are made.
  // Rows: equal ResExtensas of an opaque label, drawn at the let-go as one instanced call each; under any other label,
  // only adjacent ones, drawn before the next draw.
  GLRexRows            *mRows;
  std::atomic<Int_t>    mRowsAsked;     // -1, or the switch from SetRowsOn for the next render.
  bool                  bRowsOn;
  Int_t                 mRowsGL;        // -1 before the first hold, then whether the vertex stage reads an SSBO.
  // The ring: a buffer mapped for good, which the instanced program reads by base instance. A render writes its
  // Draw blocks to one of three parts, which a fence at its end guards until the GPU has read them.
  GLuint                mRing;
  GLShaderNS::BlockDraw *mRingPtr;
  Int_t                 mRingPartSize, mRingPart, mRingUsed; // In Draw blocks.
  UInt_t                mRingRender;    // mRnrCount of the render the part is written by.
  GLsync                mRingFence[3];
  bool                  bRingFailed;    // The buffer could not be mapped; Draw blocks go to the uniform buffer.
  std::atomic<ULong64_t> mRowsDrawn;   // Published at EndRender for SetRnrRows.
  ULong64_t             mRexCounts[RC_N], mRexRefusals[RR_N];
  std::atomic<ULong64_t> mRexDrawn;    // Published at EndRender for SetRnrRex.
  ULong64_t             mStatsRex[RC_N]; // mRexCounts at the last GLED_RNR_STATS line.
  std::set<TString>     mRexWarned;

  RexLabel&   rex_label(Int_t label);
  bool         refuse_rex(Int_t reason);
  // A part's refusal, -1 for none; its program, texture and Draw block. Before any hold, so the walk can call Draw.
  // With depth_off the label's state is judged with depth writes off, as the blended pass draws the part.
  int          check_part(ResExtensa& rex, const RexLabel& L, GLRexPart& p, bool depth_off);
  // Places a part that was taken and adds it to the frame list, for the let-go or for the blended pass.
  void         list_part(ResExtensa& rex, Int_t label, bool opaque, GLRexPart& p, UChar_t pass, bool depth_off);
  Int_t        state_key(const ResExtensa& rex, const RexLabel& L, bool depth_off);
  void         check_state(const ResExtensa& rex, Int_t key);
  // The driver's values of a ResExtensa: its label, its global transform, the colour times the fader. The fader
  // is not read for a mesh with a colour per vertex, which it leaves as it is.
  // With global_set, rex already holds the global transform that check_part computed.
  void         place_rex(ResExtensa& rex, Int_t label, bool fade, bool global_set = false);
  // Takes the receiver asked for and gives it the camera; the ResExtensas follow, but not in a display-list
  // compile, whose content later renders replay without the walk.
  void         begin_receiver();
  // Refuses a draw, -1 for no count; a receiver still gets its parts, which go to the frame list as refused.
  bool         refuse_parts(ResExtensa* const* parts, Int_t n, Int_t reason);
  void         feed_receiver(const ResExtensa& rex);
  // Opens a run at its first item: sets up what a render needs once, and reads the projection.
  void         hold_rex();
  void         base_widths();
  // What GL 1 applies on unit 0 at a hold, from GL_TEXTURE_2D and the top of the stack.
  void         hold_unit0(bool tex_2d);
  // Binds the textures of a textured draw and uploads its block, what differs from the draw before.
  void         bind_tex(const GLRexTex& t);
  // Check mode: GL's unit 0 against what the driver takes it to apply; the units of the roles against what it bound;
  // the kind of texels against GL's, once per making of the texels.
  void         check_unit0(const char* where);
  void         check_units(const char* where, bool held);
  void         check_texels(const RnrTexture& t);
  // Lamps are turned on by GetLamp, and GL_LIGHT0 by the pupil; clip planes by GetClipPlane only. Check mode
  // confirms both against GL.
  UInt_t       lamp_candidates();
  bool         clip_planes_used();
  // The let-go: draws the run and gives the bindings back.
  virtual void release_rex();
  void         submit_frame();
  void         bind_run();
  void         unbind_run();
  void         draw_item(const RnrFrameItem& it, const GLFrameRec& r);
  // Binds what differs from the draw before: the program, the label's blocks, the mesh or a stroke's patch.
  void         bind_rex(GLuint prog, Int_t label, const REveRenderData* mesh, TimeStamp_t stamp, bool stroke);
  // One lit draw, not a stroke, with its Draw block; variant as GLRexStore's programs.
  void         draw_single(int variant, Int_t label, const REveRenderData* mesh, TimeStamp_t stamp,
                           const GLShaderNS::BlockDraw& bd, Float_t line_width, Float_t point_size,
                           const UInt_t* ranges, Int_t n_ranges, const GLRexTex* tex);
  void         add_to_row(const ResExtensa& rex, Int_t label, int variant, const GLShaderNS::BlockDraw& bd,
                          bool opaque, const GLRexTex* tex);
  // The index in the ring of room for n Draw blocks of this render; -1 when there is no ring.
  Int_t        ring_alloc(Int_t n);
  void         free_ring();
  // n instances of the instanced program from Draw block first of the ring on; without the program, draws the n
  // records one by one, as the ring is not read back.
  void         draw_instanced(int variant, Int_t label, const REveRenderData* mesh, TimeStamp_t stamp,
                              Float_t line_width, Float_t point_size, Int_t n, Int_t first,
                              const GLShaderNS::BlockDraw* records, const GLRexTex* tex);
  // Draws the open rows; during an exception drops them.
  void         draw_rows();
  virtual void check_let_go(A_Rnr* rnr);
  virtual void check_post_op(A_Rnr* rnr, bool after);
  GLuint       mPostQuery;     // The query of check_post_op, open from before a post op while a run is open.
  bool         bPostQueryOpen;
  bool         bPostSegOpen;   // True while the query counts: a run is open and the driver draws nothing itself.
  A_Rnr       *mPostRnr;
  void         post_segment(bool open);
  void         print_rex();

  // GLED_RNR_LABEL_STATS: the draws of a render that emit primitives, by GL_PRIMITIVES_GENERATED queries,
  // and how often the label changes between them. Not in picking; nothing inside a display-list compile.
  struct MeasuredDraw
  {
    Int_t              fLabel;
    Int_t              fLabelByRnr; // The label with the lamps and clip planes by renderer, not by serial.
    GledNS::ClassInfo *fCI;
    ULong64_t          fPrims;
    bool               bInPlace;    // Not in the blended pass, whose order is by depth.
  };
  Int_t                                  mLabelStatsEvery, mLabelStatsN, mLabelStatsId;
  Double_t                               mLabelStatsSums[14];
  std::vector<MeasuredDraw>              mDrawsMeasured;
  std::vector<std::pair<Int_t, GLuint>>  mDrawQueries;    // Draw and query; a nested draw splits the outer one's.
  std::vector<Int_t>                     mDrawsOpen;      // Begun and not ended; -1 for one in a display-list compile.
  bool                                   bQueryOpen;
  std::vector<GLuint>                    mQueryPool;      // Per driver: query objects belong to one context.
  UInt_t                                 mQueryPoolUsed;
  std::vector<TString>                   mLabelPushers;   // Per label of the render, the mods on top of the stacks.
  std::unordered_map<std::string, Int_t> mLabelByRnrIds;
  std::vector<TString>                   mLabelStatsTop;  // Of the last render measured.
  std::vector<TString>                   mLabelStatsByClass; // Of the same render: emitting draws and primitives per glass.

  // GLED_RNR_CENSUS: what became of each draw op, by the lens's class, and what the old way emitted, by queries around
  // the old draws, the other ops and the code between them. Not in picking; no query in a display-list compile.
  enum CensusCol_e { CC_Draws, CC_Taken, CC_Rex, CC_Refused, CC_Declined, CC_Without, CC_Off, CC_Listed, CC_Mixed,
                     CC_Old, CC_OldEmitting, CC_OldPrims, CC_Blended, CC_OtherEmitting, CC_OtherPrims,
                     CC_Refusal, CC_N = CC_Refusal + RR_N };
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
    UInt_t  fRex, fRefused, fBlended; // fBlended: of fRex, those listed for the blended pass.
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
  // The items of the frame list and the runs drawn, window and all; a submit that drew items counts a run.
  ULong64_t                                     mCensusItems[2], mCensusRuns[2];
  UInt_t                                        mRunsInRender;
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
  TString      label_pushers();
  void         end_label_stats_render();
  void         print_label_stats_top();
  static void  print_label_stats_at_exit();

  virtual void check_fold(A_Rnr* rnr, bool after);
  virtual void print_rnrmod_reads();

public:
  GLRnrDriver(Eye* e, const TString& r);
  virtual ~GLRnrDriver();

  virtual void BeginRender();
  virtual void EndRender();
  virtual void FlushBlended();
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
  Double_t      mStatsSum, mStatsMax, mStatsCulled, mStatsCulledParts, mStatsBlended;
  Double_t      mStatsPassMs;    // CPU time of the blended pass, without waiting for the GPU.
  GTime         mStatsStart;
  virtual void  check_entry_frame(A_Rnr* rnr);
  virtual void  check_deferred_frame(A_Rnr* rnr);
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
    if (bCheckPrograms) check_fader_read();
    return (ZGlColorFader&) *mFaderStack->get_active()->fLens;
  }
  // Without counting a read: for the driver's own reads, as FromGL at each BeginRender.
  ZGlColorFader& PeekColorFader() { return (ZGlColorFader&) *mFaderStack->get_active()->fLens; }

  // The functions of a mod class, by its renderer's GLFoldRegistration.
  static void RegisterFold(FID_t fid, const GLFoldFuncs& f);

  // By a renderer that sets GL 1's texture on unit 0 and pushes GL_TEXTURE_BIT, as ZImage's PreDraw, after it set them;
  // PopTexture after its glPopAttrib, which also gives the units of the roles back their bindings at the push.
  void PushTexture(const RnrTexture* tex);
  void PopTexture(const RnrTexture* tex);
  // What GL 1 applies on unit 0 as the renderers told it; 0 for nothing or not known.
  const RnrTexture* Unit0Texture() const { return bUnit0Known ? mUnit0 : 0; }

  // Called by the mods of backend.uses after they set GL in PreDraw and Draw, under the running op's lock;
  // PopFold, in PostDraw, sets GL from the entry below. All do nothing outside BeginRender..EndRender.
  void PushFold(A_Rnr* rnr, ZGlass* mod);
  void FoldUnscoped(A_Rnr* rnr, ZGlass* mod);
  void PopFold(A_Rnr* rnr, ZGlass* mod);
  // After an exception in a render: each stack back to its bottom, in GL too; no texture told, none on the units.
  void UnwindFolds();
  // The resolved lenses on top of the stack of the class, fNLenses of them; 0 outside a render.
  ZGlass* const* FoldTop(GledNS::ClassInfo* ci);
  // Equal within a render exactly when the stack tops have equal content and equal lamps and clip planes
  // are on; -1 outside a render. Not the colour fader.
  Int_t StateLabel();
  // Blending that a mod in scope turned on, by the resolved ZGlBlending; the pupil's own does not count.
  virtual bool BlendingOn();
  // From the resolved ZGlLightModel on top of its stack.
  virtual bool BackFacesCulled();
  virtual bool FacesAsLines();
  virtual bool ShadesFlat();
  virtual bool LightingOn();

  // GLED_RNR_REX=1 turns the ResExtensa draws on, SetRexOn from the next render. Refused in picking, in a display-list
  // compile, without GL 4.5 and in the states GLShaderNS does not draw.
  virtual bool DrawResExtensa(ResExtensa& rex);
  virtual bool DrawResExtensas(ResExtensa* const* parts, Int_t n);
  void         SetRexOn(bool on) { mRexAsked = on; }
  // GLED_RNR_ROWS=0 turns the rows off, SetRowsOn from the next render; without rows each ResExtensa is drawn
  // at once.
  void         SetRowsOn(bool on) { mRowsAsked = on; }
  ULong64_t    RowsDrawn() const  { return mRowsDrawn.load(std::memory_order_relaxed); }
  // GLED_RNR_CENSUS=N counts from the start and prints every N renders and at exit; SetCensusOn from the next render.
  void         SetCensusOn(bool on) { mCensusAsked = on; }
  // A count of the census since it started: of a glass, or of all with glass 0; RnrCensus says what. Of all only:
  // renders, pure, picks, frame-items (the frame list's items) and runs.
  ULong64_t    CensusCount(const char* glass, const char* what);
  // The receiver of the next render of a GL driver that is not a pick; it is not owned. From any thread.
  static void  ReceiveNextRender(RnrRexReceiver* r);
  ULong64_t    RexDrawn() const  { return mRexDrawn.load(std::memory_order_relaxed); }
  // The state of a label of this render that a ResExtensa had; 0 for none.
  const RnrLabelState* LabelState(Int_t label);
  // With a context of the pupils' share group current: deletes the driver's buffers, and the Eye's
  // meshes and programs with its last driver. The vertex array goes with the pupil's context.
  void         FreeRexGL();

  // One mod class at most. DrawByShader lets its active mod draw the item, and returns false when
  // none is registered, in picking and inside a display-list compile.
  static void RegisterItemDrawer(FID_t fid, GLItemDrawer* (*cast)(A_Rnr*));
  bool DrawByShader(A_Rnr* item);

#include "GLRnrDriver.h7"
}; // endclass GLRnrDriver

// For a test macro, which cannot see this header: switches the ResExtensa draws of every GL driver from
// its next render, and returns how many they had drawn by their last render.
ULong64_t SetRnrRex(Bool_t on);
// For a test macro: switches the rows of every GL driver from its next render, and returns how many row draws
// they had made by their last render.
ULong64_t SetRnrRows(Bool_t on);
// For a test macro: the next render of a GL driver that is not a pick writes this POV-Ray file, its meshes
// into meshes/ beside it (PovWriter). Returns the files written by then; a null file only asks.
ULong64_t SetRnrPov(const char* file);
// For a test macro: switches the census of every GL driver from its next render.
void      SetRnrCensus(Bool_t on);
// For a test macro: a count of the census of every GL driver, by its last render, of a glass, or of all with "", what
// a census column (draws, taken, ...) or a refusal names; of all, also renders, pure and picks.
ULong64_t RnrCensus(const char* glass, const char* what);

// A static object of this in a mod renderer's source registers its class at library load, before the rules,
// apart from the glue. The class must also be in backend.uses: without both, PostDraw restores nothing.
template<class G, class R, int N = 1>
struct GLFoldRegistration
{
  GLFoldRegistration()
  { GLRnrDriver::RegisterFold(G::FID(), { N, fold, copy, from_gl, compare_gl, to_gl, content, groups }); }

  // The renderer's statics of these names; N is the lenses per entry. Fold, FromGL and CompareGL
  // take one lens, or with N > 1 the array of an entry's lenses.
  template<class T> static std::array<T*, N> lenses(ZGlass* const* x)
  {
    std::array<T*, N> a;
    for (int i = 0; i < N; ++i) a[i] = static_cast<T*>(x[i]);
    return a;
  }

  static void fold(ZGlass* const* into, const ZGlass* mod)
  {
    if constexpr (N == 1) R::Fold(static_cast<G&>(*into[0]), static_cast<const G&>(*mod));
    else                  R::Fold(lenses<G>(into).data(), static_cast<const G&>(*mod));
  }
  static void copy(ZGlass* const* into, ZGlass* const* from)
  { for (int i = 0; i < N; ++i) R::Copy(static_cast<G&>(*into[i]), static_cast<const G&>(*from[i])); }
  static void from_gl(ZGlass* const* x, GLRnrDriver* rd)
  {
    if constexpr (N == 1) R::FromGL(static_cast<G&>(*x[0]), rd);
    else                  R::FromGL(lenses<G>(x).data(), rd);
  }
  static void compare_gl(ZGlass* const* x, GLRnrDriver* rd, GLFoldDiffs& c)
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
