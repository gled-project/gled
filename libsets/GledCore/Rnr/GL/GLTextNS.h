// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLTextNS_H
#define GledCore_GLTextNS_H

#include <Gled/GledTypes.h>
#include <RnrBase/A_Rnr.h>
#include <RnrBase/Renderable.h>
#include <GL/glew.h>

#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

namespace gled {

class FTFont;
class FTGLSdfFont;

class RnrDriver;
class ZColor;
class ZRlFont;

namespace GLTextNS
{
  struct BoxSpecs
  {
    int     lm, rm, tm, bm;
    int     lineskip;
    char    align;
    TString pos;

    void _init() { align = 'l'; lineskip = 0; }

    BoxSpecs()
    { lm = rm = 3; tm = 0; bm = 2; _init(); }

    BoxSpecs(int lr, int tb)
    { lm = rm = lr; tm = bm = tb; _init(); }

    BoxSpecs(int l, int r, int t, int b)
    { lm = l; rm = r; tm = t; bm = b; _init(); }
  };

  struct TextLineData
  {
    float   width, ascent, descent, hfull;
    TString text;

    TextLineData(FTFont *ftf, const TString& line);
  };

  // Every text that GLTextNS takes is UTF-8.
  Float_t MeasureWidth(FTFont *ftf, const TString& txt);
  Float_t MeasureWidth(FTFont *ftf, const TString& txt,
                              Float_t& ascent, Float_t& descent);

  void RnrTextBar(RnrDriver* rd, const TString& text);

  void RnrTextBar(RnrDriver* rd, const TString& text,
                         BoxSpecs& bs, float zoffset=0);

  void RnrTextPoly(RnrDriver* rd, const TString& text);

  void RnrText(RnrDriver* rd, const TString& text,
                      int x, int y, float z,
                      const ZColor* front_col, const ZColor* back_col=0);

  void RnrTextAt(RnrDriver* rd, const TString& text,
                        int x, int yrow, float z,
                        const ZColor* front_col, const ZColor* back_col=0);

  // A texture font of a TrueType file, for code outside the renderers; 0
  // when it fails to load. Render() draws at the origin, a unit per pixel
  // of the face size, with the current colour and GL_TEXTURE_2D enabled.
  FTFont* LoadTextureFont(const TString& file, int size);
  void    Render(FTFont* font, const char* text);
  void    DeleteFont(FTFont* font);

  //----------------------------------------------------------------------------
  // Text as distance fields, for renderables
  //----------------------------------------------------------------------------

  // A renderer's glyphs as meshes, one per page of its font's atlas: quads in entries pos, uv and idx, with nrm
  // (0, 0, 1) for lit text and col for a colour per vertex. The uv are in texels of the page. Remake them at most once
  // per render, as the render's renderables point to them.
  struct SdfGlyphs
  {
    struct Page
    {
      Int_t                           fPage;
      std::unique_ptr<REveRenderData> fMesh;
      gled::RnrText                   fText;
      const RnrTexture               *fTexture;
    };
    std::vector<Page> fPages;
    TimeStamp_t       fStamp = 0; // The meshes', from NewMeshStamp() at Begin.
    bool              bNormals = false, bColours = false;
    // False before Begin, and when a string had a glyph whose field is not made yet.
    bool              bComplete = false;

    void    Begin(bool normals, bool colours);
    // Appends a string laid out by font, its pen from (x, y, z) and its glyphs in scale times the units of the face
    // size; returns its advance in the units of the face size, without scale. The glyphs not made yet are left out
    // and asked of the atlas's producer. With w_max above 0 the string fades out between w_fade and w_max, in the
    // units of the face size, as ROOT's FTFont::Render(text, w_max, w_fade) fades it.
    Float_t Add(FTGLSdfFont* font, const char* text, Float_t x, Float_t y, Float_t z, Float_t scale,
                const ZColor& col, Float_t w_max = 0, Float_t w_fade = 0);
    // Takes each page's texture and sets its edge from the font lens, with the lens's gamma only when the colour col is
    // light. Returns false when a page is missing, and makes no GL call.
    bool    Prepare(FTGLSdfFont* font, const ZRlFont& lens, const ZColor& col);
    // Sets page i's mesh, texture and text in r.
    void    Fill(Int_t i, Renderable& r) const;
  };

  // A rectangle from (x0, y0) to (x1, y1) at z, as two triangles or as a line loop, in entries pos and idx, with nrm
  // (0, 0, 1) and col as SdfGlyphs has them.
  void BoxMesh(REveRenderData& rd, Float_t x0, Float_t y0, Float_t x1, Float_t y1, Float_t z, bool lines,
               bool normals, const ZColor* col);

  // FNV-1a: returns the hash h fed with the n bytes at p.
  ULong64_t SdfHash(ULong64_t h, const void* p, size_t n);
  // A string goes in by its length and characters, a colour by its four floats, a number or a pointer by its bytes.
  ULong64_t SdfHash(ULong64_t h, const TString& s);
  ULong64_t SdfHash(ULong64_t h, const ZColor& c);
  template<typename T> requires std::is_scalar_v<T>
  ULong64_t SdfHash(ULong64_t h, T x) { return SdfHash(h, &x, sizeof(T)); }

  // The key of what an SdfText's meshes are made from: the hash of the values a.
  template<typename... A>
  ULong64_t SdfKey(const A&... a)
  {
    ULong64_t h = 14695981039346656037ull;
    ((h = SdfHash(h, a)), ...);
    return h;
  }

  // A text renderer's meshes of distance fields, the glyphs and up to two boxes, with the key of what they were made
  // from and the text's width. Visit allows a remake only at a render's first visit, as the render's renderables
  // point to the meshes.
  struct SdfText
  {
    enum Visit_e { V_Keep, V_Remake, V_Refuse };

    SdfGlyphs                     fGlyphs;
    std::optional<REveRenderData> fBox[2];
    RnrRenderMark                 fMark;
    ULong64_t                     fKey   = 0;
    Float_t                       fWidth = 0;

    // Returns V_Keep when key is fKey and the meshes have every glyph. Otherwise returns V_Remake at the render's
    // first visit and takes key, or V_Refuse at a later visit, where the caller draws the old way.
    Visit_e Visit(RnrDriver* rd, ULong64_t key);
  };
}

// For a test macro, which cannot see FTGL.h: lays out a string of a font file at a face size with FTGLSdfFont
// and compares it with FTFont's layout and FreeType's coverage, in lines of numbers named by their first word. Makes
// no GL call.
TString RnrTextProbe(const char* file, Int_t size, const char* text, Double_t scale, Int_t texels_per_em = 86,
                     Int_t spread = 16);
// For a test macro: a line per atlas of distance fields with its file, the glyphs made and waiting, the writes of its
// cache on the producer's thread and on others, and the rows of each page.
TString RnrTextAtlases();

} // endnamespace gled

#endif
