// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrDriver_H
#define GledCore_RnrDriver_H

#include "A_Rnr.h"
#include "PMSEntry.h"
#include "Renderable.h"
#include <Gled/GledNS.h>
#include <Stones/HTrans.h>
#include <Stones/ZColor.h>

#include <functional>
#include <list>
#include <map>
#include <set>
#include <stack>
#include <string>
#include <unordered_set>

// The render instruments' code at a call site; a build configured without them (configure --no-rnrinstruments)
// drops it. Includes stay outside #ifdef GLED_RNR_INSTRUMENTS: rmkdepend does not see the define, and would not list
// headers included inside as dependencies.
#ifdef GLED_RNR_INSTRUMENTS
#define RNR_INSTRUMENT(...) __VA_ARGS__
#else
#define RNR_INSTRUMENT(...)
#endif

namespace gled {

/**************************************************************************/
// Rnr driver
/**************************************************************************/

class GLRnrDriver;
struct Renderable;
class RnrRenderableReceiver;

// A node of the chain a headset rides, and its transform as read at the start of a frame.
struct RnrRiddenNode { const ZNode* fNode; HTransD fTrans; };

// Renders a pupil's scene through the renderers of one backend: walks their programs of ops, culls, and keeps the
// position-matrix stack and the render mods in scope. GLRnrDriver, the only subclass, adds the GL side.
class RnrDriver : public OptoStructs::ImageConsumer
{
private:
  void _init();

protected:
  //----------------------------------------------------------------
  // The driver and its render's size
  // The Eye whose renderers this driver uses, their backend's name, and the size and field of view of the render.

  Eye*          mEye;           // X{g}

  TString       mRnrName;       // X{RGs}
  Bool_t        bUseOwnRnrs;    // X{gs} Not read anywhere.

  UInt_t        mRnrCount;      // X{g}
  Bool_t        bDryRun;        // X{gs} Not read anywhere.

  // How many levels of Render calls are left; Pupil::Render sets it before each render. Until set again.
  Int_t         mMaxDepth;      // X{gs}

  Int_t           mWidth;        // X{g}
  Int_t           mHeight;       // X{g}
  Float_t         mAspect;       // X{g}
  Float_t         mZFov;         // X{g}
  Float_t         mNearClip;     // X{gs} The pupil's near clip, for the mouse ray. Until set again.
  Float_t         mFarClip;      // X{gs} The pupil's far clip. Until set again.

  //----------------------------------------------------------------
  // PositionMatrix stack & viewing transforms

  std::list<PMSEntry*> mPMStack;        // X{r}
  PMSEntry        mBotPMSE;

  // The pupil's camera transforms, by pointer. The mouse ray and a few renderers read them.
  HTransD*         mCamFixTrans;  // X{gs} Transformation from camera to camera-base.
  HTransD*         mCamBaseTrans; // X{gs} CameraBase transformation in abs ref-frame.
  HTransD*         mCamAbsTrans;  // X{gs} Camera transformation in abs ref-frame.

  // The projection that the frustum is multiplied on: the pick matrix in a pick, else the identity. Until set again.
  HTransD         mProjBase;     // X{GsQ}

  //----------------------------------------------------------------
  // The walk
  // Render walks a renderer's program and the programs it calls.

  A_Rnr      *mOpRnr; // The renderer whose op runs, 0 outside the ops.
  Int_t    mCallDepth;    // Of the Render calls of the traversal; 0 outside them.

  // The restores that RegisterRestoreDriverAtListEnd took, with the call depth of their list's ops.
  struct ListEndRestore { Int_t fDepth; std::function<void()> fRestore; };
  std::vector<ListEndRestore> mListEndRestores;
  // Runs the restores of depth or deeper, the last registered first.
  void run_list_end_restores(Int_t depth);

  //----------------------------------------------------------------
  // RnrMod stack: gives a renderer the innermost mod of a class, as pushed (GetRnrMod).
  // The GL driver's StateStack, beside it, gives the backend what the mods in scope amount to.

  struct RMStack
  {
    RnrMod*             m_def;
    RnrMod*             m_def_autogen;
    std::stack<RnrMod*> m_stack;
#ifdef GLED_RNR_INSTRUMENTS
    // Validation: the render that set m_def, and the glass whose op set it.
    UInt_t              m_def_render = 0;
    GledNS::ClassInfo*  m_def_setter = 0;
#endif
    RMStack() : m_def(0), m_def_autogen(0) {}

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

#ifdef GLED_RNR_INSTRUMENTS
  // Validation: each mod read is checked against the uses rules of the reader's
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
#endif

  //----------------------------------------------------------------
  // Local renderer stash

  typedef std::unordered_map<OptoStructs::ZGlassImg*, A_Rnr*>           hImg2Rnr_t;
  typedef std::unordered_map<OptoStructs::ZGlassImg*, A_Rnr*>::iterator hImg2Rnr_i;

  hImg2Rnr_t    mOwnRnrs;

  // Views dropped by programs while a ray may be delivered; deleted later.
  std::vector<OptoStructs::A_View*> mRetiredViews;
  void flush_retired_views();

#ifdef GLED_RNR_INSTRUMENTS
  bool          bValidation;
#endif

  void assert_program(A_Rnr* rnr);
  bool subtree_clean(A_Rnr* rnr);

  //----------------------------------------------------------------
  // Frustum culling

  Bool_t        bCulling;       // X{gs}
  UInt_t        mWalkCount;     // X{g} Lenses the last render reached, culled ones included.
  UInt_t        mCullCount;     // X{g} Lenses culled in the last render.
  UInt_t        mCullPartCount; // X{g} Parts of lenses culled by their renderers.
  Bool_t        bFrustumOK;
  Double_t      mFrustum[6][4]; // Planes in the global frame, normals inwards.

  static UInt_t sFrameCount;

#ifdef GLED_RNR_INSTRUMENTS
  virtual void check_entry_frame(A_Rnr* rnr) {}
  // Validation: the backend's state against the mods in scope, before and after a draw.
  virtual void check_stacks(A_Rnr* rnr, bool after) {}
#endif

  // Set by a backend for a render whose draws it measures, never without the instruments: measure_draw is called
  // before and after each draw of a renderer without outside effects, in place or in the transparent pass.
  bool          bMeasureDraws;
#ifdef GLED_RNR_INSTRUMENTS
  virtual void  measure_draw(A_Rnr* rnr, bool after) {}
#endif

  //----------------------------------------------------------------
  // The viewer: eye, head and frame time

  Double_t      mEyePos[4];     // Global; a point, or with w = 0 the direction to the viewer.
  // The frame's head and time, set by the pupil for all its renders; when unset, each render's eye and start time.
  Double_t      mHeadPos[3];    // Global.
  bool          bHeadSet;
  Double_t      mFrameTime;     // GTime's seconds.
  bool          bFrameTimeSet;
  Double_t      mRenderTime;

  std::vector<RnrRiddenNode> mRidden; // From the camera base up to its scene; empty outside a headset frame.

  //----------------------------------------------------------------
  // Renderables and the batch
  // Renderables wait in the backend's open batch. A pre or post op that is not BatchSafe, a draw with outside effects
  // and a draw the old way flush it before they run; so do the end of the walk and of a Render called inside them.

  bool                   bRenderablesOn; // Set by the backend; the GL driver turns it on unless GLED_RNR_RENDERABLES=0.

  // bRenderablesOn, or a receiver set: the traversal asks the renderers to Fabricate.
  bool                   bFabricate;
  RnrRenderableReceiver *mReceiver;      // Set by the backend for a render; gets its renderables.
  bool                   bBatchOpen;     // Renderables wait in the render queue for the flush, which draws them.
  Int_t                  mUnsafeOps;     // Ops running that the backend flushed for.

  // The render queue: the placed renderables of a render, in the order they were submitted; those before mQueueFlushed
  // were drawn. They stay until the next render. The items depend on no backend; GLRenderQueue fills and draws them.
  std::vector<RnrRenderItem> mRenderQueue;
  Int_t                      mQueueFlushed;
  // The items' copies of their ranges, as RnrRenderItem::fRangesAt places them.
  std::vector<UInt_t>        mQueueRanges;

  virtual void  flush_batch() {}
#ifdef GLED_RNR_INSTRUMENTS
  // Validation: before a Draw, that the backend flushed; around a safe renderer's PostDraw, that it flushes before it
  // draws.
  virtual void  check_flushed(A_Rnr* rnr) {}
  virtual void  check_post_op(A_Rnr* rnr, bool after) {}
  struct PostCheck
  {
    RnrDriver *fRD;
    A_Rnr     *fRnr;
    bool       bOn;
    PostCheck(RnrDriver* rd, A_Rnr* r, bool on) : fRD(rd), fRnr(r), bOn(on)
    { if (bOn) fRD->check_post_op(fRnr, false); }
    ~PostCheck() { if (bOn) fRD->check_post_op(fRnr, true); }
  };
#endif

  // Around an op: unless it is safe, the backend flushes before it.
  struct OpGuard
  {
    RnrDriver *fRD;
    bool       bUnsafe;
    OpGuard(RnrDriver* rd, bool unsafe) : fRD(rd), bUnsafe(unsafe)
    {
      if ( ! bUnsafe) return;
      if (rd->bBatchOpen) rd->flush_batch();
      ++rd->mUnsafeOps;
    }
    ~OpGuard() { if (bUnsafe) --fRD->mUnsafeOps; }
  };

  // The draw of a renderer without outside effects: its renderable, or else its Draw.
  void draw_op(A_Rnr* rnr);
  // The number of Draws that draw_op called in this render, plus the old-way draws that renderers noted.
  UInt_t        mOldDraws;

  //----------------------------------------------------------------
  // Census of a render (GLED_RNR_CENSUS for GL): the traversal tells the backend each op and what became of each
  // Fabricate.

#ifdef GLED_RNR_INSTRUMENTS
public:
  enum CensusKind_e    { CK_Draw, CK_Pre, CK_Post, CK_Mod };
  // Fabricated: Fabricate returned false; the backend knows whether it fell back.
  enum CensusOutcome_e { CO_Taken, CO_Fabricated, CO_Without, CO_Off };

protected:
  bool          bCensus;      // Set by the backend for a render it counts.
  bool          bNoFabricate; // Set by A_Rnr::Fabricate, which a renderer without its own runs.

  virtual void  census_push(A_Rnr* rnr, CensusKind_e kind) {}
  virtual void  census_pop() {}
  // Of the draw op on top; for an old draw, after the flush and before Draw.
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
#endif

  //----------------------------------------------------------------
  // Frame trace, written when GLED_RNR_TRACE gives a file prefix.

  FILE                      *mTraceFile;
  std::string                mTrace;
  std::unordered_set<size_t> mTraceHashes;
  Int_t                      mRnrDepth;

  void trace_op(A_Rnr* rnr, const char* op);

  //----------------------------------------------------------------
  // Transparent pass: the backend lists the parts of a blended draw with its op's sort point, and draws them after the
  // rest of the scene.

public:
  // Where the parts of a blended draw go: not to the transparent pass, sorted back to front, or in tree order before
  // the sorted ones.
  enum TransparentPass_e { TP_None, TP_Sorted, TP_Ordered };

protected:
  Bool_t   bTransparentPass;  // X{gs} The transparent pass; GLED_RNR_TRANSPARENT=0 turns it off.
  Bool_t   bDeferTransparent; // From BeginRender until FlushTransparent.
  UInt_t   mTransparentCount; // X{g} Parts listed for the transparent pass in the last render.

  // The transparent pass of the draw op running, set before its Fabricate: its parts are listed for it with the op's
  // sort point, global, and drawn by FlushTransparent; TP_None draws them at the flush.
  UChar_t  mOpPass;
  Double_t mOpPoint[3];

  // The pass of a blended draw by the backend's state; TP_None draws it in place.
  virtual UChar_t transparent_pass() { return TP_None; }
  // The cull-box centre through the frame at the lens's entry, else the origin of the op's frame; entry is 0 for a
  // draw through a link, whose box is another lens's.
  void            op_sort_point(A_Rnr* rnr, PMSEntry* entry);

public:
  RnrDriver(Eye* e, const TString& r);
  virtual ~RnrDriver();

  // The size of the render in pixels, and its vertical field of view. Until set again.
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

  // Takes restore from the Draw of a list element that pushed driver state the state tracker does not cover, an
  // escape outside the lens contract. Runs it before the list's next op that is not an element, or when the ops end.
  void RegisterRestoreDriverAtListEnd(std::function<void()> restore)
  { mListEndRestores.push_back({ mCallDepth - 1, std::move(restore) }); }

  // For a renderer that calls PreDraw, Draw or PostDraw of another itself, outside the program:
  // the mod reads and mod applications of that call are then attributed to the called renderer.
  class OpRnrHolder
  {
    RnrDriver *fRD;
    A_Rnr     *fOld;
  public:
    OpRnrHolder(RnrDriver* rd, A_Rnr* rnr) : fRD(rd), fOld(rd->mOpRnr) { rd->mOpRnr = rnr; }
    ~OpRnrHolder() { fRD->mOpRnr = fOld; }
  };

  void SetFrustum(const HTransD& clip_from_global);
  // The planes of clip_from_global's view volume in the global frame, normals inwards: left, right, bottom, top, near
  // and far.
  static void FrustumPlanes(const HTransD& clip_from_global, Double_t planes[6][4]);
  bool IsVisible(const Float_t* ctr_ext);

  bool CullingActive() const { return bCulling && bFrustumOK; }
#ifdef GLED_RNR_INSTRUMENTS
  bool ValidationOn()  const { return bValidation; }
#else
  bool ValidationOn()  const { return false; }
#endif
  void AddCulledParts(Int_t n) { mCullPartCount += n; }
#ifdef GLED_RNR_INSTRUMENTS
  virtual void CheckCulled(const TString& what, const Float_t* ctr_ext) {}
#endif

  void SetEyePos(const Double_t* eye) { for (int i = 0; i < 4; ++i) mEyePos[i] = eye[i]; }
  void GetLocalEyePos(Double_t* eye);
  // Set by the pupil before a frame's renders, so that both eyes use one head and one time. Until ReleaseFrame.
  void     SetFrameHead(const Double_t* head) { for (int i = 0; i < 3; ++i) mHeadPos[i] = head[i]; bHeadSet = true; }
  void     SetFrameTime(Double_t t) { mFrameTime = t; bFrameTimeSet = true; }
  void     ReleaseFrame() { bHeadSet = bFrameTimeSet = false; }
  // Set by the headset pupil for a frame and cleared after it. ZNode's renderer draws a ridden node with the transform
  // kept here, so the drawn node agrees with the camera even when a mover moves it in between. Until set again.
  void     SetRidden(std::vector<RnrRiddenNode> r) { mRidden = std::move(r); }
  const std::vector<RnrRiddenNode>& Ridden() const { return mRidden; }
  // The transform of n kept for the frame, or 0 when the frame does not ride n.
  const HTransD* RiddenTrans(const ZNode* n) const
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
  // True when the render state lights faces. False when the backend cannot say.
  virtual bool LightingOn() { return false; }

  virtual void BeginRender();
  virtual void EndRender();

  // True when a mod in scope turned blending on, as the backend's state says; A_Rnr::IsBlended by default.
  virtual bool BlendingOn() { return false; }
  // Draws the parts listed for the transparent pass; later draws in the render are drawn in place.
  virtual void FlushTransparent() { bDeferTransparent = false; }

  // Called by Fabricate. True when the backend draws it; false when it falls back, and the traversal calls Draw.
  virtual bool SubmitRenderable(Renderable& rable) { return false; }
  // The parts of one draw, all or none: false when every part falls back.
  virtual bool SubmitRenderables(Renderable* const* parts, Int_t n) { return false; }
  // True when the backend draws renderables in this render; false when it only hands them to a receiver.
  bool         RenderablesOn() const { return bRenderablesOn; }
  // True while the traversal in progress asks renderers for renderables, for the backend or a receiver; a PostDraw may
  // then hand some.
  bool         IsFabricating() const { return bFabricate; }
  // A renderer flushes before it frees or refills a mesh an open instanced draw may name. A BatchSafe op changes no GL
  // state outside the render state in a batch; widths, the projection, lamps and clip planes change only through the
  // driver.
  void         FlushBatch() { if (bBatchOpen) flush_batch(); }
#ifdef GLED_RNR_INSTRUMENTS
  // Called by A_Rnr::Fabricate, the default: the renderer has no Fabricate of its own.
  void         NoteNoFabricate() { bNoFabricate = true; }
#endif
  // Called by a renderer that draws the old way outside its Draw, such as ZNode's GL renderer in PostDraw.
  void         NoteOldDraw() { ++mOldDraws; }
  UInt_t       OldDraws() const { return mOldDraws; }

  // Position Matrix Stack
  void PushPM(PMSEntry& pmse) { pmse.fPrev = mPMStack.back(); mPMStack.push_back(&pmse); }
  void PopPM()                { mPMStack.pop_back(); }

  PMSEntry& TopPM()     { return *mPMStack.back(); }
  ZNode*    TopPMNode() { return  mPMStack.back()->fNode; }

  int  SizePM()  { return mPMStack.size(); }
  void ClearPM() { mPMStack.clear(); }

  HTransD& ToGCS()   { return mPMStack.back()->ToGCS(); }
  HTransD& FromGCS() { return mPMStack.back()->FromGCS(); }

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
