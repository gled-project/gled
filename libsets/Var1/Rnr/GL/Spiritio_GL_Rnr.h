// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_Spiritio_GL_RNR_H
#define Var1_Spiritio_GL_RNR_H

#include <Glasses/Spiritio.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <RnrBase/Renderable.h>

#include <Stones/SVars.h>

#include <deque>
#include <initializer_list>
#include <vector>

namespace gled {

class AlSource;

class Spiritio_GL_Rnr : public ZNode_GL_Rnr
{
private:
  void _init();

protected:
  Spiritio*        mSpiritio;

  typedef std::map<Int_t, KeyHandling::KeyInfoRep> mK2KIRep_t;
  typedef mK2KIRep_t::iterator                     mK2KIRep_i;

  mK2KIRep_t mKeyReps; //!

  void RegisterKey(Int_t k, const TString& tag);

  // ----------------------------------------------------------------

  void draw_vertical_outline_value_quads  (Float_t bar_hw, Float_t yzero, Float_t yval);
  void draw_horizontal_outline_value_quads(Float_t bar_hh, Float_t xzero, Float_t xval);

  void draw_vertical_picking_quad  (RnrDriver* rd, void* user_data, Float_t bar_hw);
  void draw_horizontal_picking_quad(RnrDriver* rd, void* user_data, Float_t bar_hh);

  void draw_vertical_minmaxvar  (const SMinMaxVarF& v, RnrDriver* rd, bool pick);
  void draw_horizontal_minmaxvar(const SMinMaxVarF& v, RnrDriver* rd, bool pick);

  void draw_vertical_desirevar  (const SDesireVarF& v, RnrDriver* rd, bool pick);
  void draw_horizontal_desirevar(const SDesireVarF& v, RnrDriver* rd, bool pick);

  void update_al_src(AlSource* src, const HTransD& t, RnrDriver* rd);

  // ----------------------------------------------------------------
  // The fab_ functions make the quads and lines of the draw_ functions as unlit renderables, in the same order. Each
  // is a mesh in the spiritio's frame, made anew in every render.

  struct Hud
  {
    std::deque<REveRenderData> fMeshes;
    std::vector<Renderable>    fParts;
    TimeStamp_t                fStamp = 0;
    RnrRenderMark              fMark;
  };
  Hud mHud;

  // Begins the parts of a render. Returns false at a later visit in the same render, which then draws the old way.
  bool hud_begin(RnrDriver* rd);
  // Append a quad through its corners xy, in the order given, and lines through the points xy, by pairs or as a loop.
  // Both place the points by t.
  void hud_quad(const HTransD& t, std::initializer_list<Float_t> xy, const ZColor& col, Int_t offset);
  void hud_lines(const HTransD& t, std::initializer_list<Float_t> xy, bool loop, Float_t width, const ZColor& col);
  // Submits the parts from first on.
  bool hud_submit(RnrDriver* rd, size_t first = 0);

  void fab_vertical_outline_value_quads  (const HTransD& t, Float_t bar_hw, Float_t yzero, Float_t yval);
  void fab_horizontal_outline_value_quads(const HTransD& t, Float_t bar_hh, Float_t xzero, Float_t xval);

  void fab_vertical_minmaxvar  (const SMinMaxVarF& v, const HTransD& t);
  void fab_horizontal_minmaxvar(const SMinMaxVarF& v, const HTransD& t);

  void fab_vertical_desirevar  (const SDesireVarF& v, const HTransD& t);
  void fab_horizontal_desirevar(const SDesireVarF& v, const HTransD& t);

  // Appends a bar's flat quad for picking, as the draw_ functions draw it there.
  void fab_vertical_picking_quad  (const HTransD& t);
  void fab_horizontal_picking_quad(const HTransD& t);

public:
  Spiritio_GL_Rnr(Spiritio* idol);
  virtual ~Spiritio_GL_Rnr();

  virtual void AbsorbRay(Ray& ray);

  virtual int  Handle(RnrDriver* rd, Fl_Event& ev);

  // New virtuals.
  virtual int  HandleKey  (RnrDriver* rd, Fl_Event& ev);
  virtual int  HandleMouse(RnrDriver* rd, Fl_Event& ev) { return 0; }

}; // endclass Spiritio_GL_Rnr

} // endnamespace gled

#endif
