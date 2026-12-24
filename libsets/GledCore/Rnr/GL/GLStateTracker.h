// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLStateTracker_H
#define GledCore_GLStateTracker_H

#include <RnrBase/Renderable.h>
#include <RnrBase/RnrDriver.h>
#include "GLStateDiffs.h"

#include <GL/glew.h>

#include <array>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace gled {

class GLRnrDriver;
class GLStateDiffs;
class ZGlBlending;

// The functions by which GLStateTracker keeps the state stack of a mod class
// of backend.uses; the class's renderer registers them (GLStateRegistration).
struct GLStateFuncs
{
  Int_t   fNLenses; // Per stack entry: 1, or 2 for a class with a front and a back face.
  void (*fApply)    (ZGlass* const* into, const ZGlass* mod);
  void (*fCopy)     (ZGlass* const* into, ZGlass* const* from);
  void (*fFromGL)   (ZGlass* const* x, GLRnrDriver* rd);
  void (*fCompareGL)(ZGlass* const* x, GLRnrDriver* rd, GLStateDiffs& c); // Validation; 0 without the instruments.
  void (*fToGL)     (ZGlass* const* x, GLRnrDriver* rd);
  void (*fContent)  (ZGlass* const* x, std::string& bytes); // Appends what Copy copies, for the render state.
  UInt_t (*fGroups) (const ZGlass* mod); // The groups the mod sets, by the class's bits; 0 for a class without Groups.
};

// Appends the bytes of each value; equal bytes, not equal values, so a NaN equals itself.
template<class... T> void AppendBytes(std::string& b, const T&... v)
{ (b.append(reinterpret_cast<const char*>(&v), sizeof(T)), ...); }

// The state of the mods of backend.uses as data, per driver, so per pupil: a stack per mod class, kept beside GL, and
// the render state of the stack tops with the lights; the texture GL 1 applies on unit 0 as the renderers told it.
class GLStateTracker
{
  friend class GLRnrDriver;
  friend class GLValidation;
  friend class GLStateStats;

public:
  GLStateTracker(GLRnrDriver& rd);
  ~GLStateTracker();

  // The functions of a mod class, by its renderer's GLStateRegistration.
  static void RegisterState(FID_t fid, const GLStateFuncs& f);

  // Called by the mods of backend.uses after they set GL in PreDraw and Draw, under the running op's lock;
  // PopState, in PostDraw, sets GL from the entry below. All do nothing outside BeginRender..EndRender.
  void PushState(A_Rnr* rnr, ZGlass* mod);
  void ApplyUnscoped(A_Rnr* rnr, ZGlass* mod);
  void PopState(A_Rnr* rnr, ZGlass* mod);
  // The lenses on top of the state stack of the class, fNLenses of them; 0 outside a render.
  ZGlass* const* StateTop(GledNS::ClassInfo* ci);
  // Equal within a render exactly when the stack tops have equal content and equal lamps and clip planes
  // are on; -1 outside a render. Not the colour fader. Non-zero extra_bits (Renderable::fExtraTrackedColorBits) give
  // the state with those colours a number of its own.
  Int_t CurrentRenderState(UChar_t extra_bits = 0);
  // The values of the current render state: copies of the stack tops, and the lamps and clip planes as read for its
  // number.
  void  RenderStateValues(RnrRenderState& st);
  // What GL 1 applies on unit 0 as the renderers told it; 0 for nothing or not known.
  const RnrTexture* Unit0Texture() const { return bUnit0Known ? mUnit0 : 0; }

  // The traversal's questions, as RnrDriver asks them.
  bool    BlendingOn();
  UChar_t TransparentPass();
  bool    BackFacesCulled();
  bool    FacesAsLines();
  bool    ShadesFlat();
  bool    LightingOn();
  // The ZGlBlending on top of its stack, and the groups the blendings in scope set on it; only while its stack exists.
  const ZGlBlending& BlendTop();
  UInt_t             BlendGroups();

private:
  // One stack per mod class of backend.uses; docs/render-rules.md, "The mods a glass reads". Entry 0
  // is GL at BeginRender, each above it the one below with a mod applied to it; none has a group at Nop.
  struct StateStack
  {
    GledNS::ClassInfo   *fCI;
    GLStateFuncs         fFuncs;
    // The entries' lenses, fFuncs.fNLenses per entry. Made by ConstructLens, in no queen: no ID, no ray, no lock;
    // ~GLStateTracker deletes them. Kept over renders as storage only; every render applies the mods to them again.
    std::vector<ZGlass*> fEntries;
    // The mod that pushed each entry; 0 for the bottom.
    std::vector<ZGlass*> fPushers;
    // The bottom at BeginRender; top-level unscoped mods change entry 0, pop_to_base resets it from this.
    std::vector<ZGlass*> fBase;
    // Per entry the groups that mods in scope set, by the class's bits (GLStateFuncs::fGroups); 0 at the bottom.
    std::vector<UInt_t>  fSet;
    Int_t                fTop;
    // Per entry the number of its content in fContentIds, -1 once the entry changed; CurrentRenderState fills it.
    std::vector<Int_t>                     fContent;
    std::unordered_map<std::string, Int_t> fContentIds; // Per render.
#ifdef GLED_RNR_INSTRUMENTS
    std::vector<ZGlass*> fFirstBottom; // Validation: the bottom of the first render, to see what leaks across renders.
#endif

    ZGlass** entry(Int_t k) { return &fEntries[k * fFuncs.fNLenses]; }
  };

  GLRnrDriver                   &fRD;
  // Down a stack is scope; across the stacks, the tops together are the state a draw is made under.
  std::vector<StateStack>        mStateStacks;
  Int_t                          mBlendStack;     // The index of ZGlBlending's stack; -1 for none.
  bool                           bStacksActive;   // BeginRender to EndRender.
#ifdef GLED_RNR_INSTRUMENTS
  bool                           bValidateStacks; // Validation, not picking.
#endif
  bool                           bStacksSetUp;
  Int_t                          mStacksNUses;     // The classes of backend.uses at the last set-up.
  std::set<TString>              mStateWarned;    // Warnings printed once, in every mode.

  void       stacks_setup();
  void       stacks_begin();
  StateStack* find_state_stack(GledNS::ClassInfo* ci);
  void       stack_warn(const TString& msg);
  void       reset_stacks_to_base();

  // The render state: per render, numbers for the content of the stack tops, for the lamps and clip planes on, and
  // for the tuple of these. The lamps and clip planes are taken from the driver's tables when the serial moves.
  UInt_t                                 mLightsSerial;  // Counts the Get and Return calls of both.
  UInt_t                                 mRenderStateLightsAt; // mLightsSerial when the lights' number was made.
  std::vector<Int_t>                     mRenderStateKey; // The number of each stack's top, then the lights'.
  Int_t                                  mRenderState;
  bool                                   bRenderStateUsed; // Since BeginRender; its tables are then cleared.
  std::unordered_map<std::string, Int_t> mLightsIds, mRenderStateIds;
  std::string                            mRenderStateBytes;
  std::vector<RnrLamp>                   mRenderStateLamps; // As read for the lights' number.
  std::vector<std::array<Double_t, 4>>   mRenderStateClipPlanes; // So too, as RnrRenderState::fClipPlanes has them.

  // GL 1's texture on unit 0 as the images tell it, each entry with what was applied before, known only in a batch;
  // and the driver's units of the roles at the push, given back at the pop.
  struct TexEntry { const RnrTexture *fTex, *fPrev; bool bPrevKnown; GLuint fUnits[Renderable::TR_N]; };
  std::vector<TexEntry> mTexStack;
  const RnrTexture     *mUnit0;         // What GL 1 applies; 0 for nothing.
  bool                  bUnit0Known;    // False when GL_TEXTURE_2D is on with no texture told.

  // Called by the driver, which is a friend.
  void LightsChanged() { ++mLightsSerial; }
  // No texture told, and the render-state tables cleared when the render before used them.
  void BeginRender();
  // The bottoms from GL, after the pupil's set-up.
  void BeginStacks();
  void EndRender();
  // After an exception in a render: each stack back to its bottom, in GL too; no texture told.
  void Unwind();
  void PushTexture(const RnrTexture* tex, bool batch_open, const GLuint* units);
  // False, with a warning, when another texture is on top; units gets the units at the push.
  bool PopTexture(const RnrTexture* tex, GLuint* units);
  // What GL 1 applies on unit 0 when a batch begins, from GL_TEXTURE_2D and the top of the stack.
  void SetUnit0(bool tex_2d);
};

// A static object of this in a mod renderer's source registers its class at library load, before the rules,
// apart from the glue. The class must also be in backend.uses: without both, PostDraw restores nothing.
template<class G, class R, int N = 1>
struct GLStateRegistration
{
  GLStateRegistration()
  {
    GLStateFuncs f { N, apply, copy, from_gl, 0, to_gl, content, groups };
    RNR_INSTRUMENT(f.fCompareGL = compare_gl);
    GLStateTracker::RegisterState(G::FID(), f);
  }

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
#ifdef GLED_RNR_INSTRUMENTS
  static void compare_gl(ZGlass* const* x, GLRnrDriver* rd, GLStateDiffs& c)
  {
    if constexpr (N == 1) R::CompareGL(static_cast<const G&>(*x[0]), rd, c);
    else                  R::CompareGL(lenses<const G>(x).data(), rd, c);
  }
#endif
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

} // endnamespace gled

#endif
