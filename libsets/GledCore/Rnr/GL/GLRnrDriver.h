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
#include "GLRenderQueue.h"
#include "GLStateTracker.h"

#include <GL/glew.h>

#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>

namespace gled {

class ZGlColorFader;
class GLRnrDriver;
class GLFrameTarget;
class GLDrawCensus;
class GLStateStats;
class GLValidation;
class GLQueuePick;
namespace RnrRecord { struct Frame; class Scribe; }

class GLRnrDriver : public RnrDriver
{
public:
  // What a pick gives: PM_Top the nearest hit in the pick region; PM_List every hit, the renderables with each a
  // depth range of its fragments in the pick volume, hidden or not, as GL_SELECT's hits.
  enum PickMode_e { PM_Top, PM_List };

  // Keys a name-stack entry by its lens's ID and its user data. A key stays valid when the renderer is gone.
  struct NSEKey
  {
    ID_t  fLensID   = 0;
    void *fUserData = 0;
    bool operator==(const NSEKey& k) const { return fLensID == k.fLensID && fUserData == k.fUserData; }
  };
  static NSEKey KeyOf(const A_Rnr::NSE_t& e) { return { e.fRnr->fImg->fLens->GetSaturnID(), e.fUserData }; }

protected:
  // Classes that do parts of this driver's work and read its protected state. The classes of the render instruments
  // are friends in the group of the statistics and instruments.
  friend class GLStateTracker;
  friend class GLRenderQueue;
  friend class RnrRecord::Scribe;
  friend class GLQueuePick;

  //----------------------------------------------------------------
  // Cameras
  // The render's camera, the cameras that mods push over a subtree, and the pixel camera. A renderable records its
  // camera by its index in mRenderCameras.

  // Per-draw blocks hold global positions less this point, the frame's head or the render's eye, which keeps floats
  // precise far from the global origin; the render block's view adds it back.
  Double_t              mCameraOrigin[3];
  // A camera of the render with its matrices as the render block takes them: the projection base, the base times its
  // projection, and its view with the camera origin added.
  struct RenderCamera
  {
    RnrCamera fCamera;
    HTransD   fProjBase, fProj, fOriginView;
  };
  // The render's camera first, then each pushed one in the order pushed, and the pixel camera where a draw asked for
  // it. A renderable records its camera by its index.
  std::vector<RenderCamera> mRenderCameras;
  std::vector<Int_t>        mCameraStack; // The pushed cameras, as indices into mRenderCameras.
  Int_t                     mPixelCamera; // -1 before a draw of this render asked for it.

  // With bCullPlanes, the next render culls the draws of its own camera by these planes.
  RnrFrustum                mCullPlanes;
  bool                      bCullPlanes;
  Int_t        top_camera() const { return mCameraStack.empty() ? 0 : mCameraStack.back(); }
  // A camera as the render block takes it, on the projection base proj_base and relative to the camera origin.
  RenderCamera render_camera(const RnrCamera& c, const HTransD& proj_base) const;
  void         add_render_camera(const RnrCamera& c);
  // The camera of draws placed in pixels: orthographic over the window, z the window depth, without the camera origin.
  Int_t        pixel_camera();
  // Sets the culling planes from the camera on top.
  void         cull_by_top_camera();

  //----------------------------------------------------------------
  // A render
  // The switches of a render, set by the pupil, the renderers or the driver itself. bInDLRebuild is true while a
  // renderer compiles a display list, and renderables fall back then.

  Bool_t        bInDLRebuild;    // X{gs}
  Bool_t        bMarkupNodes;    // X{gs}
  Bool_t        bSkyPass;        // X{gs} A pupil draws its sky; a ZBigSky draws nowhere else. Until set again.
  Bool_t        bFloatRange;     // X{gs} The render's target is of floats: lit colours are not clamped to [0, 1].

  Bool_t        bRedraw;         // X{gs}

  bool                  bSceneRender;      // From SetSceneRender.
  bool                  bCountedRender;    // From SetCountedRender; true again after EndRender.
  ULong64_t             mUncountedFrom[GLRenderQueue::RC_N]; // The queue's counts when an uncounted render began.

  GLUquadricObj *mQuadricStd;          // X{g}
  GLUquadricObj *mQuadricStdNoNormals; // X{g}

  //----------------------------------------------------------------
  // Render targets and full-window passes
  // A pupil's frame can draw into targets of its own: the frame's target, then targets composited over it as colour
  // premultiplied by alpha.

  GLuint                mFullWindowProgram; // 0 before the first full-window pass, and when it does not build.
  bool                  bFullWindowTried;
  // The targets of a pupil's frame (SetRenderTargets), and the index of the one bound, -1 for none.
  std::vector<GLFrameTarget*> mRenderTargets;
  Int_t                       mRenderTarget;
  // Whether each target was bound since the frame's target was; a target over the frame's holds draws only then.
  std::vector<bool>           mTargetBound;

  //----------------------------------------------------------------
  // GL state in scope
  // The state tracker keeps, as data, what the mods in scope set in GL. Renderers take lamp and clip-plane slots and
  // return them; the fader scales colours, point sizes and line widths.

  Int_t         mMaxLamps;       // X{g}
  A_Rnr**       mLamps;          // The renderer that holds each slot; 0 for a free one.
  // The lamps on by slot, as GL has them, with a bit per slot that is on: a renderer's lamp, or the pupil's default
  // light in a free slot. pop_to_base gives the free slots back their values at BeginRender's push.
  std::vector<RnrLamp> mLampTable, mBaseLampTable;
  UInt_t               mLampsOn, mBaseLampsOn;

  Int_t         mMaxClipPlanes;  // X{g}
  A_Rnr**       mClipPlanes;
  // The clip planes on by slot, global and as GL holds them in the eye's frame, with a bit per slot that is on.
  // pop_to_base gives every slot back its values at BeginRender's push, as the pop does GL's.
  struct ClipTable { Double_t fGlobal[6][4] = {}, fEye[6][4] = {}; UInt_t fOn = 0; };
  ClipTable     mClipTable, mBaseClipTable;

  // Points into mRMStacks, so that ColorFader reads it without a lookup.
  RMStack*      mFaderStack;
#ifdef GLED_RNR_INSTRUMENTS
  void          check_fader_read();
#endif

  // The state stacks, the render states and the texture in scope.
  GLStateTracker mStateTracker;
  // What GL 1 applies on unit 0 when a batch begins, from GL_TEXTURE_2D and the top of the stack.
  void         begin_batch_unit0(bool tex_2d);

  //----------------------------------------------------------------
  // Renderables and the render queue
  // SubmitRenderables checks every part of a draw, then lists all parts in the render queue or none. With none, the
  // renderer's Draw draws the old way; FallbackReason_e says why, and mFallbacks counts it.

  // The GL side of the render queue, and the parts of a draw, checked before any is drawn.
  GLRenderQueue           mGLRenderQueue;
  std::vector<GLDrawPart> mDrawParts;

  // Why a renderable falls back. FR_TexScope: GL 1 applies another texture than the draw's own, or any to a draw whose
  // texture is the shaders' alone; FR_Texture: one no renderer told.
  enum FallbackReason_e { FR_DisplayList, FR_NoShader, FR_NoStack, FR_FrozenColour, FR_TexScope, FR_TexNoUV,
                          FR_TexDecal, FR_Singular, FR_NoSteps, FR_PolygonMode, FR_Texture, FR_Program, FR_N };

  std::atomic<Int_t>    mRenderablesAsked; // -1, or the switch from UseRenderables for the next render.
  Int_t                 mGL45;          // -1 before the first renderable.
  ULong64_t             mFallbacks[FR_N];
  std::atomic<ULong64_t> mInstancedDrawn;   // Published at EndRender for InstancedDrawn.
  std::atomic<ULong64_t> mRenderablesDrawn; // Published at EndRender for RenderablesDrawn.

  bool         count_fallback(Int_t reason);
  // The flush of the render queue's batch.
  virtual void flush_batch();

  //----------------------------------------------------------------
  // Transparent pass
  // The walk picks each draw's pass and sort point, GLStateTracker says which pass the blending in scope asks for,
  // and GLRenderQueue lists and draws the parts.

  // The pass by the ZGlBlending on top of its stack: of the innermost blending that set the blend op, its algorithm;
  // with none, sorted, for a renderer blended by its own state. None in picking and in a display-list compile.
  virtual UChar_t transparent_pass();

  // GL's state at the start of the scene, restored before the blended draws, so that state leaked in the scene does
  // not reach them; lamps are kept. bBaseState is set once a render listed a part for the pass, and later renders push
  // the state at BeginRender. bBasePushed holds from that push until pop_to_base; picks and renders without the pass
  // push nothing.
  bool  bBaseState, bBasePushed;
  GLint mBaseAttribDepth;
  void  pop_to_base();

  //----------------------------------------------------------------
  // Picking: the name stack
  // Renderers push a name for each pickable thing, and GL_SELECT records the name stack with each hit. The picking
  // section of GLRnrDriver.cxx maps the ways of picking.

  Bool_t                    bInPicking;  // X{G} True from BeginPick to EndPick.
  Bool_t                    bDoPickOps;  // X{gs} Set by BeginPick and ZRlNameStack; names are pushed while it is on.

  UInt_t                    mPickCount;  // X{g} The names given in this pick.
  UInt_t                    mPickSize;   // The size of mPickVector.

  // The renderer and user data of each name given in this pick, indexed by the name; entry 0 is unused.
  A_Rnr::vNSE_t             mPickVector; // X{r}

  // The names that PushName pushed. ClearNameStack pops them from GL, and RestoreNameStack pushes them again.
  std::list<UInt_t>         mStackCopy;

  UInt_t new_name(A_Rnr* rnr, void* ud);
  void   push_name(A_Rnr* rnr, void* ud);
  void   pop_name();

  //----------------------------------------------------------------
  // Picking by ID
  // After a pick render's GL_SELECT pass, PickById draws the listed renderables into a small ID target and adds their
  // hits after GL_SELECT's.

  PickMode_e                mPickMode;   // Set by SetPickMode.

  // The name stack as GL holds it, which ClearNameStack and RestoreNameStack change too.
  std::vector<UInt_t>       mGLNames;
  bool                      bNamesRecorded; // True while mGLNames is as record_pick_stack last copied it.

  // The render queue holds the items of a pick render, and each its name stack when it was listed, an index into
  // mPickStacks; a stack is a run of names in mPickNames, outermost first.
  struct PickStack { UInt_t fFirst, fCount; };
  bool                      bQueueFromPick; // Set from bInPicking at BeginRender; PickById reads it after EndPick.
  std::vector<Int_t>        mItemStacks;
  std::vector<PickStack>    mPickStacks;
  std::vector<UInt_t>       mPickNames;
  std::vector<GLRenderQueue::PickFound> mPickFound; // The items the ID pass found.

  // The point that the last pick by the pointer rule found, valid when bHitPoint.
  HVectorD                  mHitPoint;
  bool                      bHitPoint;
  // Sets mHitPoint from pixel (x, y) of the w by h pick target at window depth z on the item of slot, unprojected
  // through its camera into its lens's frame, or into window pixels for P_Pixels. False for other places.
  bool   hit_point(UInt_t slot, Int_t x, Int_t y, Float_t z, Int_t w, Int_t h);
  void   record_pick_stack();

  //----------------------------------------------------------------
  // Queue pick
  // A render that is not a pick, made with SetQueuePickable, leaves a queue that GLQueuePick can pick from along a
  // headset's laser after the render.

  // When set, a render that is not a pick lists the parts that only picks take and records its items' line widths, so
  // that its queue can be picked from after it.
  bool                      bQueuePickable;
  // Picks from the render queue that a render left with SetQueuePickable.
  GLQueuePick          *mQueuePick;

  //----------------------------------------------------------------
  // Events and the overlay
  // PreEventHandling keeps the mouse's position, drag and ray for the renderers' event handlers. The overlay's
  // elements below the mouse and pushed are kept by lens ID and user data, so a key outlives its renderer.

  // The keys of this pupil's overlay element below the mouse and of the one pushed.
  NSEKey                    mBelowMouse;
  NSEKey                    mPushed;
  A_Rnr*                    mFocus;      // X{gs}

  // Returns the renderer of the key's lens, or 0 when the lens is gone.
  A_Rnr*                    rnr_of(const NSEKey& k);

  Int_t                     mMouseX;     // X{g}
  Int_t                     mMouseY;     // X{g}
  Int_t                     mMPushX[4];
  Int_t                     mMPushY[4];
  Int_t                     mMDragDX;    // X{g}
  Int_t                     mMDragDY;    // X{g}

  HVectorD                  mMouseRayPos; // X{R}
  HVectorD                  mMouseRayDir; // X{R}
  bool                      bFixedMouseRay; // Set by a headset pupil, not from the mouse.

  //----------------------------------------------------------------
  // The render record

  // The render record's scribe, 0 while the record is off. It reads the counts of each render.
  RnrRecord::Scribe    *mScribe;

  //----------------------------------------------------------------
  // Statistics and instruments
  // GLED_RNR_STATS prints render times and counts every mStatsEvery renders, in every build. The census, validation
  // and the state statistics exist only with the render instruments, each in a class of its own.

  ULong64_t             mStatsCounts[GLRenderQueue::RC_N]; // The queue's counts at the last GLED_RNR_STATS line.
  // For validation: whether GL's projection is that of the camera on top.
  bool         projection_is_camera();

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

  //----------------------------------------------------------------
  // Cameras

  // Loads GL's projection, the projection base times the camera's projection, and GL's model-view, the camera's view,
  // and leaves the model-view current. The next BeginRender and the render's receiver take the camera. Until set again.
  void SetCamera(const RnrCamera& c);
  // For what is below a mod that sets GL's view and projection itself, as ZGlPerspective does: renderables are drawn
  // and culled by the camera on top. GL is left to the mod.
  void PushCamera(const RnrCamera& c);
  void PopCamera();
  // The next render culls by these planes in the global frame, in place of its camera's frustum; pushed cameras cull by
  // their own. The next render only.
  void SetCullPlanes(const RnrFrustum& planes);

  RnrCamera     mCamera; // The last camera given to SetCamera.

  //----------------------------------------------------------------
  // A render

  virtual void BeginRender();
  virtual void EndRender();
  // False before a render without the scene, as a pupil's overlay alone: it takes no receiver. Until set again.
  void         SetSceneRender(bool scene) { bSceneRender = scene; }
  // False before a render that the census, the render times and the counts of renderables leave out, such as the
  // pupil's fake overlay. The next render only.
  void         SetCountedRender(bool counted) { bCountedRender = counted; }
  // After an exception in a render: each stack back to its bottom, in GL too; no texture told, none on the units.
  void UnwindStates();

  //----------------------------------------------------------------
  // Render targets and full-window passes

  // With a context of the pupils' share group current: deletes the driver's buffers and full-window program, and the
  // Eye's meshes and programs with its last driver. The vertex array goes with the pupil's context.
  void         FreeGLResources();
  // Draws texture into the bound framebuffer, one texel to each pixel of w by h, with its channels clamped to [0, 1].
  // With over, blends it as colour premultiplied by alpha. Leaves the GL state as it found it, and needs GL 4.5.
  void         FullWindowPass(GLuint texture, Int_t w, Int_t h, bool over = false);

  // The indices of a pupil's targets in SetRenderTargets: the frame's own, and the overlay's over it.
  enum RenderTarget_e { RT_World = 0, RT_Overlay = 1 };
  // Sets the targets of a pupil's frame: the frame's first, then those composited over it in their order, as colour
  // premultiplied by alpha. A null entry is a target not in use, and an empty list clears them. Until set again.
  void         SetRenderTargets(std::vector<GLFrameTarget*> targets);
  // Flushes the listed draws and binds target i with a viewport of its size. A target over the frame's is cleared,
  // with its depth, at its first bind since the frame's. Returns false in picking or without target i.
  bool         BindRenderTarget(Int_t i);
  // True while a target over the frame's is bound.
  bool         InTargetOver() const { return mRenderTarget > RT_World; }
  // Draws the frame's target, and the targets over it that the frame bound, into the bound framebuffer, w by h.
  void         CompositeRenderTargets(Int_t w, Int_t h);
  // Calls glBlendFunc, or in a target over the frame's glBlendFuncSeparate with the alpha factors of OverAlphaFactors.
  void         BlendFunc(GLenum src, GLenum dst);
  // Gives the alpha factors that BlendFunc sets in a target over the frame's for the colour factors src and dst.
  static void  OverAlphaFactors(GLenum src, GLenum dst, GLenum& alpha_src, GLenum& alpha_dst);

  //----------------------------------------------------------------
  // GL state in scope

  // Lamps. GetLamp gives the first free slot, or -1, to a lamp that is on with these values, its position and spot
  // direction global. A null renderer, as for the pupil's default light, leaves the slot free for the next GetLamp.
  A_Rnr** GetLamps() { return mLamps; }
  Int_t   GetLamp(A_Rnr* rnr, const RnrLamp& lamp);
  void    ReturnLamp(Int_t lamp);

  // Clipping planes. GetClipPlane gives the first free slot, or -1, to a plane that is on, in the global frame.
  A_Rnr** GetClipPlanes() { return mClipPlanes; }
  Int_t   GetClipPlane(A_Rnr* rnr, const Double_t plane[4]);
  void    ReturnClipPlane(Int_t clip);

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
  // The mods of backend.uses push and pop their state here; renderers read the stack tops and unit 0 from it.
  GLStateTracker& StateTracker() { return mStateTracker; }
  // Blending that a mod in scope turned on, by the ZGlBlending on top of its stack; the pupil's own does not count.
  virtual bool BlendingOn();
  // From the ZGlLightModel on top of its stack.
  virtual bool BackFacesCulled();
  virtual bool FacesAsLines();
  virtual bool ShadesFlat();
  virtual bool LightingOn();

  //----------------------------------------------------------------
  // Renderables and the render queue

  // GLED_RNR_RENDERABLES=0 turns the renderables off; UseRenderables switches them from the next render. They fall
  // back in a display-list compile, without GL 4.5 and in the states GLShaderNS does not draw. A pick render lists
  // them for PickById.
  virtual bool SubmitRenderable(Renderable& rable);
  virtual bool SubmitRenderables(Renderable* const* parts, Int_t n);
  void         UseRenderables(bool on) { mRenderablesAsked = on; }
  // GLED_RNR_INSTANCING=0 turns instancing off, UseInstancing from the next render; without it each renderable is drawn
  // at once.
  void         UseInstancing(bool on) { mGLRenderQueue.UseInstancing(on); }
  ULong64_t    InstancedDrawn() const { return mInstancedDrawn.load(std::memory_order_relaxed); }
  ULong64_t    RenderablesDrawn() const { return mRenderablesDrawn.load(std::memory_order_relaxed); }
  // The receiver of the next render of a GL driver that is not a pick; it is not owned. From any thread.
  static void  ReceiveNextRender(RnrRenderableReceiver* r);
  // The values of a render state of this render that a renderable had; 0 for none.
  const RnrRenderState* RenderStateOf(Int_t rs) { return mGLRenderQueue.RenderStateOf(rs); }

  // Give the render queue's length, the index of the next item submitted, and its item i.
  Int_t                RenderQueueSize() const { return mRenderQueue.size(); }
  const RnrRenderItem& RenderQueueItem(Int_t i) const { return mRenderQueue[i]; }
  // Gives the window box x0, y0, x1, y1 that item i covers by its mesh's bounds, clipped to the window. With widths,
  // pads it by half the line width or point size. False without bounds, as for a stroke, or behind the eye.
  bool         ItemWindowBox(Int_t i, bool widths, Double_t box[4]);
  // Gives the union of ItemWindowBox with widths over the items from first on, rounded out to whole pixels, or all 0
  // for none. False when ItemWindowBox is false for one.
  bool         ItemsWindowBox(Int_t first, Int_t box[4]);

  //----------------------------------------------------------------
  // Transparent pass

  virtual void FlushTransparent();

  //----------------------------------------------------------------
  // Picking: the name stack

  virtual void BeginPick();
  virtual void EndPick();

  A_Rnr::NSE_t& NameStack(UInt_t i)
  { if(i>mPickCount) i=0; return mPickVector[i]; }

  Bool_t PickingP()                     { return bInPicking && bDoPickOps; }
  void PushName(A_Rnr* rnr, void* ud=0) { if (PickingP()) push_name(rnr, ud); }
  void PopName()                        { if (PickingP()) pop_name(); }

  void ClearNameStack();
  void RestoreNameStack();

  //----------------------------------------------------------------
  // Picking by ID

  // From the next pick; PM_Top by default. Until set again.
  void       SetPickMode(PickMode_e m) { mPickMode = m; }
  PickMode_e GetPickMode() const       { return mPickMode; }
  // After the GL_SELECT pass of a pick render, in GL_RENDER again: the ID pass draws the renderables listed in the
  // render into a target of w by h pixels, onto which the cameras' projections map the pick volume, in the pick mode.
  // Their hits go to buf after the n records GL_SELECT wrote there, in its layout, and the number of records in buf is
  // returned. When the nearest hit of all is a renderable's with bPickSubIds, pass 2 replaces its innermost name, the
  // renderable's own, by a copy that holds the instance and the triangle under the pick as its SubIds. With pointer,
  // buf holds only the record that the pointer rule of Pupil::Pick chooses, or none.
  Int_t      PickById(UInt_t* buf, UInt_t size, Int_t n, Int_t w, Int_t h, bool pointer = false);
  // Gives the point on a renderable that the last pick by the pointer rule found, as Fl_Event::fPickHitPoint has it:
  // under the pointer, or at the element's pixel nearest it. False when the last pick gave no point.
  bool       HitPoint(HVectorD& p) const { p = mHitPoint; return bHitPoint; }
  // A window depth in [0, 1] as GL_SELECT writes it, scaled to the unsigned integers.
  static UInt_t SelectDepth(Float_t z);

  //----------------------------------------------------------------
  // Queue pick

  GLQueuePick&       QueuePick() { return *mQueuePick; }
  // With on, every render that is not a pick leaves a queue that can be picked from after it. Until set again.
  void SetQueuePickable(bool on)        { bQueuePickable = on; }
  // True while picking or making a queue to pick from: renderers then submit the parts that only picks take.
  Bool_t PickPartsP() const             { return bInPicking || bQueuePickable; }

  //----------------------------------------------------------------
  // Events and the overlay

  // A ray in the camera-base frame that events use in place of the mouse's. Until ReleaseFixedMouseRay.
  void SetFixedMouseRay(const HVectorD& pos, const HVectorD& dir)
  { mMouseRayPos = pos; mMouseRayDir = dir; bFixedMouseRay = true; }
  void ReleaseFixedMouseRay() { bFixedMouseRay = false; }

  void  PreEventHandling(A_Rnr::Fl_Event& e);

  // Set and test the overlay's element below the mouse and the one pushed, for Pupil::handle_overlay. The Rnr functions
  // look the renderer up and give 0 when there is none or its lens is gone.
  void   SetBelowMouse(const A_Rnr::NSE_t& e) { mBelowMouse = KeyOf(e); }
  void   ClearBelowMouse()                    { mBelowMouse = NSEKey(); }
  A_Rnr* BelowMouseRnr()                      { return rnr_of(mBelowMouse); }
  bool   IsBelowMouse(const A_Rnr::NSE_t& e) const { return mBelowMouse.fLensID != 0 && mBelowMouse == KeyOf(e); }
  void   SetPushed(const A_Rnr::NSE_t& e)     { mPushed = KeyOf(e); }
  void   ClearPushed()                        { mPushed = NSEKey(); }
  bool   HasPushed() const                    { return mPushed.fLensID != 0; }
  A_Rnr* PushedRnr()                          { return rnr_of(mPushed); }
  bool   IsPushed(const A_Rnr::NSE_t& e) const { return mPushed.fLensID != 0 && mPushed == KeyOf(e); }
  // Tell a widget's Fabricate and Draw whether its lens, with user data ud, is below the mouse or pushed in this pupil.
  bool   IsBelowMouse(const ZGlass* lens, void* ud = 0) const
  { return lens && mBelowMouse == NSEKey { lens->GetSaturnID(), ud }; }
  bool   IsPushed(const ZGlass* lens, void* ud = 0) const
  { return lens && mPushed == NSEKey { lens->GetSaturnID(), ud }; }

  Int_t GetMPushX(Int_t b) const { return mMPushX[b]; }
  Int_t GetMPushY(Int_t b) const { return mMPushY[b]; }

  //----------------------------------------------------------------
  // The render record

  // The render record: StartScribe makes a scribe that takes down this driver's renders and gives the pupil's frames
  // to sink. StopScribe has it hand over the frames it holds, with their GPU times when gl says the pupil's context is
  // current, and deletes it.
  void               StartScribe(std::function<void(RnrRecord::Frame&&)> sink);
  void               StopScribe(bool gl);
  RnrRecord::Scribe* GetScribe() const { return mScribe; }

  //----------------------------------------------------------------
  // Statistics and instruments

  // Render times, printed every mStatsEvery renders when GLED_RNR_STATS gives it.
  Int_t         mStatsEvery, mStatsN;
  Double_t      mStatsSum, mStatsMax, mStatsCulled, mStatsCulledParts, mStatsTransparent;
  Double_t      mStatsPassMs;    // CPU time of the transparent pass, without waiting for the GPU.
  GTime         mStatsStart;
  bool          modelview_is_pm_stack();
#ifdef GLED_RNR_INSTRUMENTS
  virtual void  check_entry_frame(A_Rnr* rnr);
  virtual void  CheckCulled(const TString& what, const Float_t* ctr_ext);
  // The census (GLDrawCensus) from the next render.
  void         SetCensusOn(bool on);
  // A count of the census since it started: of a glass, or of all with glass 0; RnrCensus says what. Of all only:
  // renders, pure, picks, items (the render queue's items) and batches.
  ULong64_t    CensusCount(const char* glass, const char* what);
  // The name of a fallback reason as the instruments print it.
  static const char* FallbackName(Int_t reason);
#endif

  //----------------------------------------------------------------
  // Test hooks for macros
  // A test macro runs in its own thread and cannot see this header. The free functions after the class post a request,
  // and the first pupil that draws takes it here and puts back the result.

  // The request of RequestPick, false for none: n picks at window pixel (x, y), y down, in the list mode with list.
  // Taken by the first pupil that draws, which hands back the result as PickResult gives it.
  static bool  TakePickRequest(Int_t& x, Int_t& y, Int_t& n, bool& list);
  static void  PutPickResult(const TString& result);
  // The request of RequestQueuePicks, false for none: seven numbers a ray, and the node taken as ridden. Taken by the
  // first pupil that draws, which hands back the result as QueuePickResult gives it.
  static bool  TakeQueuePicks(std::vector<Double_t>& rays, ID_t& ridden);
  static void  PutQueuePickResult(const TString& result);
  // The request of RequestWindowRead, false for none: the file to write the window's pixels to. Taken by the first
  // pupil that draws a frame other than a dump, which hands back the result as WindowReadResult gives it.
  static bool  TakeWindowRead(TString& file);
  static void  PutWindowReadResult(const TString& result);
  // Tells whether a read asked for by RequestWindowRead waits to be taken.
  static bool  WindowReadAsked();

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
// For a test macro: the next draw of a pupil picks n times at window pixel (x, y), y down as the pointer has it, as the
// pick menu does, in the list mode with list. Returns the requests done by then; x < 0 only asks.
ULong64_t RequestPick(Int_t x, Int_t y, Int_t n = 1, Bool_t list = false);
// For a test macro: the result of the last request done. The first line holds the seconds its picks took and the
// window's width and height; then a line per lens the last pick returned, nearest first: its depth in [0, 2] and its
// name stack, innermost first, each entry as the lens's Saturn ID, the user data, and the part's instance and
// triangle, -1 for none, separated by colons.
TString   PickResult();
// For a test macro: after its next draw, a pupil picks along n rays, seven numbers each in rays, a point and a
// direction in the global frame and 1 for a box about the point, else 0, as a headset's laser or grip picks: first from
// the queue of a render of its view made for such picks, waiting for the readback, then the old way. The node of Saturn
// ID ridden, when not 0, is taken as ridden. Returns the requests done by then; n < 0 only asks.
ULong64_t RequestQueuePicks(Int_t n, const Double_t* rays, UInt_t ridden = 0);
// For a test macro: the result of the last request done, a line per ray, its fields separated by semicolons: the
// queue's refusal (GLQueuePick::RefusalName), or served; 0 when the render culled and the pick's volume is not wholly
// in its view, else 1; the queue's node, refused node and distance in metres; the old pick's; the items the ID pass
// could draw, culled and drew; the exact check's culled items with a fragment and drawn items with other depths.
TString   QueuePickResult();
// For a test macro: the next frame a pupil draws that is not a dump writes the window's pixels to file as a dump writes
// them, after the copy from the frame target and before the swap. Returns the reads done by then; a null file only
// asks.
ULong64_t RequestWindowRead(const char* file);
// For a test macro: the result of the last read done, one line of names, each followed by its values. size: the
// window's width and height. target: 1 when the frame went through the frame target, and the target's width and
// height. samples and float: the target's samples and 1 for a target of floats. made: the framebuffer objects the
// target made. contexts: the new GL contexts the pupil's draws met. errors: the GL errors found at the start of its
// draws. max and over: the target's largest colour channel and the pixels with a channel above 1, before the copy
// clamped them. alpha: the box of the overlay target's pixels with alpha, x0, y0, x1, y1 from the bottom left, after a
// frame through the targets that drew an overlay, else zeros. extents: the box of the overlay's items that the frame's
// render found, which the headset's panel takes. elements: the overlay's elements, by lens and user data, that have
// renderables other than text. overlaps: the pairs of them whose window boxes overlap, then each pair as the two
// lenses' Saturn IDs and user data.
TString   WindowReadResult();
// For a test macro: switches the census of every GL driver from its next render. Nothing without the instruments.
void      SetRnrCensus(Bool_t on);
// For a test macro: a count of the census of every GL driver, by its last render, of a glass, or of all with "", what
// a census column (draws, taken, ...) or a fallback reason names; of all, also renders, pure and picks. 0 without the
// instruments.
ULong64_t RnrCensus(const char* glass, const char* what);

} // endnamespace gled

#endif
