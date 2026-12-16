// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrDriver_H
#define GledCore_RnrDriver_H

#include "A_Rnr.h"
#include "PMSEntry.h"
#include "ResExtensa.h"
#include <Gled/GledNS.h>
#include <Stones/ZTrans.h>
#include <Stones/ZColor.h>

#include <deque>
#include <list>
#include <map>
#include <set>
#include <stack>
#include <string>
#include <unordered_set>

namespace gled {

/**************************************************************************/
// Rnr driver
/**************************************************************************/

class GLRnrDriver;
class ZGlBlending;
struct ResExtensa;
class RnrRexReceiver;

// A node of the chain a headset rides, and its transform as read at the start of a frame.
struct RnrRiddenNode { const ZNode* fNode; ZTrans fTrans; };

class RnrDriver : public OptoStructs::ImageConsumer
{
private:
  void _init();

protected:
  Eye*          mEye;           // X{g}

  TString       mRnrName;       // X{RGs}
  Bool_t        bUseOwnRnrs;    // X{gs} True for all but GL

  UInt_t        mRnrCount;      // X{g}
  Bool_t        bDryRun;        // X{gs} Don't render, create Rnrs

  Int_t         mMaxDepth;      // X{gs} Max render level

  //----------------------------------------------------------------
  // PositionMatrix stack & viewing transforms

  std::list<PMSEntry*> mPMStack;        // X{r}
  PMSEntry        mBotPMSE;

  ZTrans*         mCamFixTrans;  // X{gs} Transformation from camera to camera-base.
  ZTrans*         mCamBaseTrans; // X{gs} CameraBase transformation in abs ref-frame.
  ZTrans*         mCamAbsTrans;  // X{gs} Camera transformation in abs ref-frame.
  ZTrans*         mProjBase;     // X{gs} Projection matrix before cam applied.
  ZTrans*         mProjMatrix;   // X{gs} Projection matrix after cam.

  Int_t           mWidth;        // X{g}
  Int_t           mHeight;       // X{g}
  Float_t         mAspect;       // X{g}
  Float_t         mZFov;         // X{g}
  Float_t         mNearClip;     // X{gs}
  Float_t         mFarClip;      // X{gs}

  //----------------------------------------------------------------
  // RnrMod stack: gives a renderer the innermost mod of a class, as pushed (GetRnrMod).
  // The GL driver's FoldStack, beside it, gives the backend what the mods in scope amount to.

  struct RMStack
  {
    RnrMod*             m_def;
    RnrMod*             m_def_autogen;
    std::stack<RnrMod*> m_stack;
    // Check mode: the render that set m_def, and the glass whose op set it.
    UInt_t              m_def_render;
    GledNS::ClassInfo*  m_def_setter;
    RMStack() : m_def(0), m_def_autogen(0), m_def_render(0), m_def_setter(0) {}

    RnrMod* get_active()
    {
      if (m_stack.empty())
        return m_def ? m_def : m_def_autogen;
      else
        return m_stack.top();
    }
  };

  typedef std::unordered_map<FID_t, RMStack>           hRMStack_t;
  typedef std::unordered_map<FID_t, RMStack>::iterator hRMStack_i;

  hRMStack_t  mRMStacks;
  hRMStack_i  mRMI;
  FID_t       mRMFid;
  bool       find_rnrmod(FID_t fid);

  A_Rnr      *mOpRnr; // The renderer whose op runs, 0 outside the ops.

  // Check mode: each mod read is checked against the uses rules of the reader's
  // glass and counted by reader, mod, source and the glass that set the default.
  enum ModSource_e { MS_Scoped, MS_RenderDefault, MS_LeakedDefault, MS_Autogen };
  struct ModRead
  {
    GledNS::ClassInfo *fReader, *fMod;
    ModSource_e        fSource;
    GledNS::ClassInfo *fSetter;
    auto operator<=>(const ModRead&) const = default;
  };

  std::map<ModRead, ULong64_t>                                mModReads;
  std::set<std::pair<GledNS::ClassInfo*, GledNS::ClassInfo*>> mUndeclared;

  void         check_rnrmod_read(FID_t fid, const RMStack& s);
  virtual void print_rnrmod_reads();
  static void  print_rnrmod_reads_at_exit();

  //----------------------------------------------------------------
  // Local renderer stash

  typedef std::unordered_map<OptoStructs::ZGlassImg*, A_Rnr*>           hImg2Rnr_t;
  typedef std::unordered_map<OptoStructs::ZGlassImg*, A_Rnr*>::iterator hImg2Rnr_i;

  hImg2Rnr_t    mOwnRnrs;

  // Views dropped by programs while a ray may be delivered; deleted later.
  std::vector<OptoStructs::A_View*> mRetiredViews;
  void flush_retired_views();

  bool          bCheckPrograms;

  void assert_program(A_Rnr* rnr);
  bool subtree_clean(A_Rnr* rnr);

  //----------------------------------------------------------------
  // Frustum culling

  Bool_t        bCulling;       // X{gs}
  UInt_t        mCullCount;     // X{g} Lenses culled in the last render.
  UInt_t        mCullPartCount; // X{g} Parts of lenses culled by their renderers.
  Bool_t        bFrustumOK;
  Double_t      mFrustum[6][4]; // Planes in the global frame, normals inwards.
  Double_t      mEyePos[4];     // Global; a point, or with w = 0 the direction to the viewer.
  // The frame's head and time, set by the pupil for all its renders; when unset, each render's eye and start time.
  Double_t      mHeadPos[3];    // Global.
  bool          bHeadSet;
  Double_t      mFrameTime;     // GTime's seconds.
  bool          bFrameTimeSet;
  Double_t      mRenderTime;

  std::vector<RnrRiddenNode> mRidden; // From the camera base up to its scene; empty outside a headset frame.

  static UInt_t sFrameCount;

  virtual void check_entry_frame(A_Rnr* rnr) {}
  virtual void check_deferred_frame(A_Rnr* rnr) {}
  // Check mode: the backend's state against the mods in scope, before and after a draw.
  virtual void check_fold(A_Rnr* rnr, bool after) {}

  // Set by a backend for a render whose draws it measures: measure_draw is called before and after
  // each draw of a renderer without outside effects, in place or in the blended pass.
  bool          bMeasureDraws;
  virtual void  measure_draw(A_Rnr* rnr, bool after) {}

  //----------------------------------------------------------------
  // ResExtensa: a backend may keep its bindings from one ResExtensa to the next, until it lets go.

  bool            bRexOn;       // Set by the backend; GLED_RNR_REX=1 for GL.
  bool            bFabricate;   // bRexOn, or a receiver set: the walk asks the renderers to Fabricate.
  RnrRexReceiver *mRexReceiver; // Set by the backend for a render; gets its ResExtensas.
  bool            bRexHeld;     // ResExtensas wait in the frame list for the backend's let-go, which draws them.
  Int_t           mUnsafeOps;   // Ops running that the backend let go for.

  // The frame list: the placed ResExtensas of a render, in the order they were handed over. Those before
  // mFrameSubmitted were drawn. The list is kept until the next render begins, for passes after the walk.
  std::vector<RnrFrameItem> mFrame;
  Int_t                     mFrameSubmitted;
  std::vector<UInt_t>       mFrameRanges; // The items' copies of their ranges, as RnrFrameItem::fRangesAt places them.

  virtual void  release_rex() {}
  // Check mode: before a Draw, that the backend let go; around a safe renderer's PostDraw, that it lets go before it
  // draws.
  virtual void  check_let_go(A_Rnr* rnr) {}
  virtual void  check_post_op(A_Rnr* rnr, bool after) {}

  // Around an op: unless it is safe, the backend lets go before it.
  struct OpGuard
  {
    RnrDriver *fRD;
    bool       bUnsafe;
    OpGuard(RnrDriver* rd, bool unsafe) : fRD(rd), bUnsafe(unsafe)
    {
      if ( ! bUnsafe) return;
      if (rd->bRexHeld) rd->release_rex();
      ++rd->mUnsafeOps;
    }
    ~OpGuard() { if (bUnsafe) --fRD->mUnsafeOps; }
  };

  // The draw of a renderer without outside effects: its ResExtensa, or else its Draw.
  void draw_op(A_Rnr* rnr);

  //----------------------------------------------------------------
  // Census of a render (GLED_RNR_CENSUS for GL): the walk tells the backend each op and what became of each Fabricate.

public:
  enum CensusKind_e    { CK_Draw, CK_Pre, CK_Post, CK_Mod };
  // Fabricated: Fabricate returned false; the backend knows whether it refused.
  enum CensusOutcome_e { CO_Taken, CO_Fabricated, CO_Without, CO_Off };

protected:
  bool          bCensus;      // Set by the backend for a render it counts.
  bool          bNoFabricate; // Set by A_Rnr::Fabricate, which a renderer without its own runs.

  virtual void  census_push(A_Rnr* rnr, CensusKind_e kind) {}
  virtual void  census_pop() {}
  // Of the draw op on top; for an old draw, after the let-go and before Draw.
  virtual void  census_outcome(CensusOutcome_e o) {}

  struct CensusOp
  {
    RnrDriver *fRD;
    bool       bOn;
    CensusOp(RnrDriver* rd, A_Rnr* rnr, CensusKind_e k) : fRD(rd), bOn(rd->bCensus) { if (bOn) rd->census_push(rnr, k); }
    ~CensusOp() { if (bOn) fRD->census_pop(); }
  };

  // draw_op, telling the census.
  void census_draw_op(A_Rnr* rnr);

  //----------------------------------------------------------------
  // Frame trace, written when GLED_RNR_TRACE gives a file prefix.

  FILE                      *mTraceFile;
  std::string                mTrace;
  std::unordered_set<size_t> mTraceHashes;
  Int_t                      mRnrDepth;

  void trace_op(A_Rnr* rnr, const char* op);

  //----------------------------------------------------------------
  // Blended pass: the backend lists the parts of a blended draw with its op's sort point, and draws them after the rest
  // of the scene.

public:
  // Where the parts of a blended draw go: not to the blended pass, sorted back to front, or in tree order before the
  // sorted ones.
  enum BlendedPass_e { BP_None, BP_Sorted, BP_Ordered };

  // A mod to replay around a deferred draw: PreDraw and PostDraw, or Draw for an unscoped one.
  struct BlendedMod
  {
    A_Rnr   *fRnr;
    ZNode   *fNode;  // Top of the position stack at the mod's op.
    ZTrans   fGCS;
    UChar_t  fKind;
  };
  struct BlendedItem
  {
    A_Rnr   *fRnr;
    ZNode   *fNode;
    ZTrans   fGCS;
    Double_t fPos[3];          // Global sort point: the cull-box centre or the origin.
    Int_t    fModBeg, fModEnd; // Range in mBlendedMods; consecutive draws under the same mods share it.
    Bool_t   bSorted;          // Back to front; otherwise in tree order, before the sorted ones.
  };

protected:
  // Mods active at the current op, in the order they were applied.
  struct ModEntry
  {
    A_Rnr       *fRnr;
    PMSEntry    *fPM;
    ZGlBlending *fBlend;              // Set through NoteBlending while the mod's op runs.
    UChar_t      fKind;               // K_PreDraw, or K_Draw for an unscoped mod.
    Bool_t       bInPlace;            // Not replayable: blended draws under it are drawn in place.
    Int_t        fDepth;              // Index in mCalls of the op's program.
    Int_t        fEndDepth, fEndOp;   // Unscoped: the post op that ends its synthesised scope.
  };
  struct CallFrame
  {
    const vRnrOp_t *fOps;
    Int_t           fOp;
    PMSEntry       *fEntryPM; // Position entry at the lens's entry, the frame of its cull box.
  };

  std::vector<ModEntry>    mMods;
  std::vector<CallFrame>   mCalls;
  Int_t                    mNoteTarget;
  UInt_t                   mModGen, mDeferGen; // Changes of mMods; mModGen at the last deferral.
  std::vector<BlendedItem> mBlended;
  std::vector<BlendedMod>  mBlendedMods;
  std::deque<PMSEntry>     mBlendedPMS; // Position entries for the replay; PMSEntry must not be copied.
  Bool_t                   bBlendedPass;   // X{gs} The blended pass; GLED_RNR_BLENDED=0 turns it off.
  Bool_t                   bDeferBlended;  // From BeginRender until FlushBlended.
  UInt_t                   mBlendedCount;  // X{g} Parts listed for the blended pass in the last render.
  UInt_t                   mReplayCount;   // X{g} Mod replays in the last render.

  // The blended pass of the draw op running, set before its Fabricate: its parts are listed for it with the op's sort
  // point, global, and drawn by FlushBlended; BP_None draws them at the let-go.
  UChar_t                  mOpPass;
  Double_t                 mOpPoint[3];

  // The pass of a blended draw by the backend's state; BP_None draws it in place.
  virtual UChar_t blended_pass() { return BP_None; }
  // The cull-box centre through the frame at the lens's entry, else the origin of the op's frame; entry is 0 for a
  // draw through a link, whose box is another lens's.
  void            op_sort_point(A_Rnr* rnr, PMSEntry* entry);

  void push_mod(A_Rnr* rnr, UChar_t kind, Int_t depth);
  void push_unscoped(A_Rnr* rnr, Int_t depth);
  void pop_mod(A_Rnr* rnr, Int_t depth);
  void end_unscoped(Int_t depth, Int_t op);
  void end_program(Int_t depth);
  bool may_defer();
  void defer_blended(A_Rnr* rnr, A_Rnr* owner, Int_t depth);
  void clear_blended();

  virtual bool can_defer() { return false; }

public:
  RnrDriver(Eye* e, const TString& r);
  virtual ~RnrDriver();

  void SetWidthHeight(Int_t w, Int_t h);
  void SetZFov(Float_t zfov);

  // ImageConsumer
  virtual void ImageDeath(OptoStructs::ZGlassImg* img);

  void RetireView(OptoStructs::A_View* v) { mRetiredViews.push_back(v); }

  virtual A_Rnr* GetLensRnr(ZGlass* lens);
  virtual A_Rnr* AssertDefRnr(OptoStructs::ZGlassImg* img);
  virtual A_Rnr* GetRnr(OptoStructs::ZGlassImg* img)
  { return img->fDefRnr ? img->fDefRnr : AssertDefRnr(img); }

  virtual void Render(A_Rnr* img);

  // For a renderer that calls PreDraw, Draw or PostDraw of another itself, outside the program:
  // the mod reads and folds of that call are then attributed to the called renderer.
  class OpRnrHolder
  {
    RnrDriver *fRD;
    A_Rnr     *fOld;
  public:
    OpRnrHolder(RnrDriver* rd, A_Rnr* rnr) : fRD(rd), fOld(rd->mOpRnr) { rd->mOpRnr = rnr; }
    ~OpRnrHolder() { fRD->mOpRnr = fOld; }
  };

  void SetFrustum(const ZTrans& clip_from_global);
  bool IsVisible(const Float_t* ctr_ext);

  bool CullingActive() const { return bCulling && bFrustumOK; }
  bool CheckMode()     const { return bCheckPrograms; }
  void AddCulledParts(Int_t n) { mCullPartCount += n; }
  virtual void CheckCulled(const TString& what, const Float_t* ctr_ext) {}

  void SetEyePos(const Double_t* eye) { for (int i = 0; i < 4; ++i) mEyePos[i] = eye[i]; }
  void GetLocalEyePos(Double_t* eye);
  // Set by the pupil before a frame's renders, so that both eyes use one head and one time.
  void     SetFrameHead(const Double_t* head) { for (int i = 0; i < 3; ++i) mHeadPos[i] = head[i]; bHeadSet = true; }
  void     SetFrameTime(Double_t t) { mFrameTime = t; bFrameTimeSet = true; }
  void     ReleaseFrame() { bHeadSet = bFrameTimeSet = false; }
  // Set by the headset pupil for a frame and cleared after it. ZNode's renderer draws a ridden node with
  // the transform kept here, so the drawn node agrees with the camera even when a mover moves it in between.
  void     SetRidden(std::vector<RnrRiddenNode> r) { mRidden = std::move(r); }
  const std::vector<RnrRiddenNode>& Ridden() const { return mRidden; }
  // The transform of n kept for the frame, or 0 when the frame does not ride n.
  const ZTrans* RiddenTrans(const ZNode* n) const
  { for (const RnrRiddenNode &r : mRidden) if (r.fNode == n) return &r.fTrans; return 0; }
  // The head in the current lens's frame, and the frame time; SetRnrHead and SetRnrFrameTime override both.
  void     GetLocalHeadPos(Double_t* head);
  Double_t FrameTime() const;
  // True when faces that turn clockwise on the screen are not drawn: back faces culled, front faces
  // counter-clockwise. False when the backend cannot say.
  virtual bool BackFacesCulled() { return false; }
  // True when every face is drawn as its edges, and lines along the edges draw the same: both faces in line mode,
  // none culled, and lighting off, or one-sided and smooth. False when the backend cannot say.
  virtual bool FacesAsLines() { return false; }
  // True when faces are shaded flat, by the colour of their last vertex. False when the backend cannot say.
  virtual bool ShadesFlat() { return false; }
  // True when the label lights faces. False when the backend cannot say.
  virtual bool LightingOn() { return false; }

  virtual void BeginRender();
  virtual void EndRender();

  // Called by ZGlBlending renderers; attaches the blending to the mod being applied.
  void         NoteBlending(ZGlBlending* b) { if (mNoteTarget >= 0) mMods[mNoteTarget].fBlend = b; }
  ZGlBlending* ActiveBlending();
  // True when a mod in scope turned blending on, as the backend's state says; A_Rnr::IsBlended by default.
  virtual bool BlendingOn() { return false; }
  // Draws the parts listed for the blended pass; later draws in the render are drawn in place.
  virtual void FlushBlended() { clear_blended(); }

  // Called by Fabricate. True when the backend draws it; false refuses it, and the walk calls Draw.
  virtual bool DrawResExtensa(ResExtensa& rex) { return false; }
  // The parts of one draw, all or none: false refuses every part.
  virtual bool DrawResExtensas(ResExtensa* const* parts, Int_t n) { return false; }
  // True when the backend draws ResExtensas in this render; false when it only hands them to a receiver.
  bool         RexOn() const { return bRexOn; }
  // True while the walk in progress asks renderers for ResExtensas, for the backend or a receiver; a PostDraw may
  // then hand some.
  bool         IsFabricating() const { return bFabricate; }
  // A renderer lets go before it frees or refills a mesh an open row may name. A RexSafe op changes no GL state outside
  // the label in a run; widths, the projection, lamps and clip planes change only through the driver.
  void         ReleaseRex() { if (bRexHeld) release_rex(); }
  // Called by A_Rnr::Fabricate, the default: the renderer has no Fabricate of its own.
  void         NoteNoFabricate() { bNoFabricate = true; }

  // Position Matrix Stack
  void PushPM(PMSEntry& pmse) { pmse.fPrev = mPMStack.back(); mPMStack.push_back(&pmse); }
  void PopPM()                { mPMStack.pop_back(); }

  PMSEntry& TopPM()     { return *mPMStack.back(); }
  ZNode*    TopPMNode() { return  mPMStack.back()->fNode; }

  int  SizePM()  { return mPMStack.size(); }
  void ClearPM() { mPMStack.clear(); }

  ZTrans& ToGCS()   { return mPMStack.back()->ToGCS(); }
  ZTrans& FromGCS() { return mPMStack.back()->FromGCS(); }

  //----------------------------------------------------------------

  void    SetDefRnrMod(FID_t fid, RnrMod* ud);
  RnrMod* GetDefRnrMod(FID_t fid);
  void    PushRnrMod(FID_t fid, RnrMod* ud);
  RnrMod* PopRnrMod(FID_t fid);
  RnrMod* TopRnrMod(FID_t fid);
  RnrMod* GetRnrMod(FID_t fid);

  void RemoveRnrModEntry(FID_t fid);
  void CleanUpRnrModDefaults();

  //----------------------------------------------------------------

  GLRnrDriver* GL() { return (GLRnrDriver*)this; }

#include "RnrDriver.h7"
}; // endclass RnrDriver


/**************************************************************************/
// Inlines
/**************************************************************************/

inline bool RnrDriver::find_rnrmod(FID_t fid)
{
  if (fid == mRMFid) return true;
  mRMI = mRMStacks.find(fid);
  if (mRMI == mRMStacks.end())
  {
    mRMFid.clear();
    return false;
  }
  else
  {
    mRMFid = fid;
    return true;
  }
}

/**************************************************************************/
// Preprocessor shortcuts for render-mod access.
/**************************************************************************/

#define RNRDRIVER_GET_RNRMOD_BOTH(_var_, _rd_, _typ_) \
  RnrMod* _var_ = _rd_->GetRnrMod(_typ_::FID()); \
  _typ_* _var_ ## _lens = (_typ_*) _var_->fLens; \
  _typ_ ## _GL_Rnr* _var_ ## _rnr = (_typ_ ## _GL_Rnr*) _var_->fRnr

#define RNRDRIVER_GET_RNRMOD_LENS(_var_, _rd_, _typ_) \
  RnrMod* _var_ = _rd_->GetRnrMod(_typ_::FID()); \
  _typ_* _var_ ## _lens = (_typ_*) _var_->fLens

#define RNRDRIVER_GET_RNRMOD_RNR(_var_, _rd_, _typ_) \
  RnrMod* _var_ = _rd_->GetRnrMod(_typ_::FID()); \
  _typ_ ## _GL_Rnr* _var_ ## _rnr = (_typ_ ## _GL_Rnr*) _var_->fRnr

#define RNRDRIVER_GET_RNRMOD(_var_, _rd_, _typ_) \
  RnrMod* _var_ = _rd_->GetRnrMod(_typ_::FID())


#define RNRDRIVER_CAST_RNRMOD_BOTH(_var_, _rnrmod_, _typ_) \
  _typ_* _var_ ## _lens = (_typ_*) _rnrmod_->fLens; \
  _typ_ ## _GL_Rnr* _var_ ## _rnr = (_typ_ ## _GL_Rnr*) _rnrmod_->fRnr

#define RNRDRIVER_CAST_RNRMOD_LENS(_var_, _rnrmod_, _typ_) \
  _typ_* _var_ ## _lens = (_typ_*) _rnrmod_->fLens

#define RNRDRIVER_CAST_RNRMOD_RNR(_var_, _rnrmod_, _typ_) \
  _typ_ ## _GL_Rnr* _var_ ## _rnr = (_typ_ ## _GL_Rnr*) _rnrmod_->fRnr


// Reads an on-off switch from the environment. Unset gives dflt; empty or "0" means off, any other value on.
bool RnrEnvFlag(const char* name, bool dflt);

// For tests: hold every driver's frame time at t, released by t < 0, and its head at (x, y, z), released by on false.
void SetRnrFrameTime(Double_t t);
void SetRnrHead(Bool_t on, Double_t x = 0, Double_t y = 0, Double_t z = 0);

} // endnamespace gled

#endif
