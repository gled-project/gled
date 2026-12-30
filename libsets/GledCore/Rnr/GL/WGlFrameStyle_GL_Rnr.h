// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_WGlFrameStyle_GL_RNR_H
#define GledCore_WGlFrameStyle_GL_RNR_H

#include <Glasses/WGlFrameStyle.h>
#include <Rnr/GL/ZRnrModBase_GL_Rnr.h>
#include <Rnr/GL/GLTextNS.h>

#include <optional>
#include <vector>

namespace gled {

class FTFont;
class FTGLSdfFont;
class ZRlFont;

class WGlFrameStyle_GL_Rnr : public ZRnrModBase_GL_Rnr
{
 private:
  void _init();
  void render_triangle(int id, float dx, float dy, const ZColor* col);

 protected:
  WGlFrameStyle*        mWGlFrameStyle;

 public:
  WGlFrameStyle_GL_Rnr(WGlFrameStyle* idol) :
    ZRnrModBase_GL_Rnr(idol), mWGlFrameStyle(idol)
  { _init(); }

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  void BoxLimits(float& dx, float& dy,
                 float& x, float& y, float& w, float& h);
  void StudyText(FTFont *txf, const TString& label,
                 float& scale,
                 float& x, float& y, float& w, float& h);


  void RenderTile (float dx, float dy, bool belowmouse=false,
                   const ZColor* col=0);
  void RenderFrame(float dx, float dy);
  void RenderText (FTFont *txf, const TString& label,
                   float x, float y, float w, float h);

  void FullRender(FTFont *txf, const TString& label,
                  float dx, float dy, bool belowmouse=false);

  void FullSymbolRender(FTFont *txf, const TString& label,
                        float dx, float dy, bool belowmouse=false,
                        const ZColor* col1=0, const ZColor* col2=0);

  // Places a text of the given width, ascent and descent as StudyText does.
  void StudyText(float width, float ascent, float descent, float& scale,
                 float& x, float& y, float& w, float& h);

  //----------------------------------------------------------------------------
  // A framed label as renderables
  //----------------------------------------------------------------------------

  // The meshes of a label as FullRender or FullSymbolRender draws it, which the pupils of an Eye share. fSdf holds the
  // glyphs, the tile in fBox[0] and the frame in fBox[1], fTileBelow the tile below the mouse, and fArrows the arrows.
  struct Label
  {
    GLTextNS::SdfText             fSdf;
    std::optional<REveRenderData> fTileBelow;
    std::optional<REveRenderData> fArrows;
    bool                          bSymbol = false;
  };

  // Makes the meshes of a label anew when the label, the style or the font changed; font_key is the font mod's stamp.
  // Returns false when the label draws the old way, as when a glyph's field is not made yet.
  bool FabricateLabel(Label& l, RnrDriver* rd, FTGLSdfFont* font, const ZRlFont& font_lens, ULong64_t font_key,
                      const TString& label, float dx, float dy, bool symbol=false,
                      const ZColor* col1=0, const ZColor* col2=0);
  // Appends the renderables of a label made by FabricateLabel, placed by local in the widget's frame, with the tile
  // below the mouse when belowmouse.
  void AddLabel(const Label& l, A_Rnr* rnr, void* ud, const HTransD& local, bool belowmouse,
                std::vector<Renderable>& parts);
  // Submits all parts or none of them. Returns true when parts is empty.
  static bool SubmitParts(RnrDriver* rd, std::vector<Renderable>& parts);

}; // endclass WGlFrameStyle_GL_Rnr

} // endnamespace gled

#endif
