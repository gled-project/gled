// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLTextNS.h"

#include <Rnr/GL/GLRnrDriver.h>
#include <Rnr/GL/ZRlFont_GL_Rnr.h>
#include <Rnr/GL/ZRlNodeMarkup_GL_Rnr.h>

#include <Glasses/ZRlFont.h>

#include <TMath.h>
#include <TSystem.h>

#include <algorithm>
#include <cmath>
#include <numeric>

#include "FTGL.h"

using namespace gled;


//==============================================================================

GLTextNS::TextLineData::TextLineData(FTFont *ftf, const TString& line) :
  text(line)
{
  width = MeasureWidth(ftf, line, ascent, descent);
  hfull = ftf->LineHeight();
}

//==============================================================================

Float_t gled::GLTextNS::MeasureWidth(FTFont *ftf, const TString& txt)
{
  return ftf->Advance(txt);
}

Float_t gled::GLTextNS::MeasureWidth(FTFont *ftf, const TString& txt,
                               Float_t& ascent, Float_t& descent)
{
  ascent  =   ftf->Ascender();
  descent = - ftf->Descender();
  return ftf->Advance(txt);
}

//==============================================================================

void GLTextNS::RnrTextBar(RnrDriver* rd, const TString& text)
{
  RNRDRIVER_GET_RNRMOD_LENS(nrc, rd, ZRlNodeMarkup);
  BoxSpecs boxs;
  boxs.pos = nrc_lens->RefTilePos();
  RnrTextBar(rd, text, boxs, nrc_lens->GetNameOffset());
}

void GLTextNS::RnrTextBar(RnrDriver* rd, const TString& text,
                          BoxSpecs& bs, float zoffset)
{
  // RasterPos screws-up picking ... but so does gluProject.
  /*
    GLdouble pm[16], mm[16], wx, wy, wz;
    GLint    vp[4];
    glGetDoublev(GL_PROJECTION_MATRIX, pm);
    glGetDoublev(GL_MODELVIEW_MATRIX,  mm);
    glGetIntegerv(GL_VIEWPORT, vp);

    glColor3f(0,1,0); glBegin(GL_POINTS); glVertex3f(-.3, 0, 0); glEnd();

    int ret = gluProject(0, 0, 0, mm, pm, vp, &wx, &wy, &wz);
    if(wx < vp[0] || wx > vp[0]+vp[2]) return;
    if(wy < vp[1] || wy > vp[1]+vp[3]) return;
    if(wz < 0     || wz > 1)           return;
  */

  GLboolean rv;
  glRasterPos4f(0, 0, 0, 1);
  glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &rv);
  if (rv == false) return;

  typedef std::list<TextLineData>           lTLD_t;
  typedef std::list<TextLineData>::iterator lTLD_i;

  RNRDRIVER_GET_RNRMOD_LENS(nrc, rd, ZRlNodeMarkup);
  RNRDRIVER_GET_RNRMOD_BOTH(font, rd, ZRlFont);
  FTFont *ftfont = font_rnr->GetFont();

  lStr_t lines;
  lTLD_t tlds;
  float
    max_width = 0,
    width     = 0,
    ascent    =   ftfont->Ascender(),
    descent   = - ftfont->Descender(),
    height    = 0,
    interline = ascent + descent + bs.lineskip;

  GledNS::split_string(text, lines, '\n');
  for (lStr_i l=lines.begin(); l!=lines.end(); ++l)
  {
    tlds.push_back( TextLineData(ftfont, *l) );
    TextLineData& tld = tlds.back();
    max_width = TMath::Max(max_width, tld.width);
    height += interline;
  }
  height += bs.tm + descent + bs.bm;
  width   = max_width + bs.lm + bs.rm;
  float halfw = float(width)/2, halfh = float(height)/2;

  float tsize = float(font_lens->GetSize());
  float scale = tsize / ascent;

  // printf("%d = %d + %d; %f %f\n", descent+ascent, ascent, descent, tsize, scale);

  glPushAttrib(GL_TEXTURE_BIT   |
               GL_LINE_BIT      | GL_COLOR_BUFFER_BIT |
               GL_POLYGON_BIT);

  GLfloat rp[4];
  glGetFloatv(GL_CURRENT_RASTER_POSITION, rp);
  // printf("RasterPos[%s]: %f %f %f %f\n", text.Data(), rp[0], rp[1], rp[2], rp[3]);

  glPushMatrix();
  glLoadIdentity();
  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadMatrixd(rd->GetProjBase().Array());
  glOrtho(0, rd->GetWidth(), 0, rd->GetHeight(), 0, -1);
  glMatrixMode(GL_MODELVIEW);

  // Translate to required position.
  float xo = rp[0] - halfw;
  float yo = rp[1] + halfh;
  float zo = rp[2] * zoffset;

  for (Ssiz_t i=0; i<bs.pos.Length(); ++i)
  {
    switch(bs.pos(i)) {
      case 'l': case 'L': xo += halfw; break;
      case 'r': case 'R': xo -= halfw; break;
      case 't': case 'T': yo -= halfh; break;
      case 'b': case 'B': yo += halfh; break;
    }
  }
  glTranslatef(TMath::Nint(xo), TMath::Nint(yo), zo);

  glScalef(scale, scale, 1);

  if (nrc_lens->GetRnrTiles())
  {
    glColor4fv(nrc_lens->RefTileCol()());
    glBegin(GL_QUADS);
    glVertex2i(0, -height); glVertex2i(width, -height);
    glVertex2i(width, 0);   glVertex2i(0, 0);
    glEnd();
  }

  glColor4fv(nrc_lens->RefTextCol()());
  glTranslatef(0, 0, -1e-6);

  if (nrc_lens->GetRnrFrames())
  {
    glLineWidth(1);
    glBegin(GL_LINE_LOOP);
    glVertex2i(0, -height); glVertex2i(width, -height);
    glVertex2i(width, 0);   glVertex2i(0, 0);
    glEnd();
  }

  glEnable(GL_BLEND);
  // glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_TEXTURE_2D);

  glTranslatef(bs.lm, -(bs.tm + descent + ascent), 0);
  for (lTLD_i l=tlds.begin(); l!=tlds.end(); ++l)
  {
    glPushMatrix();
    if (l->width != max_width)
    {
      switch (bs.align)
      {
        case 'c': case 'C': glTranslatef((max_width - l->width)/2, 0, 0); break;
        case 'r': case 'R': glTranslatef((max_width - l->width),   0, 0); break;
      }
    }
    ftfont->Render(l->text);
    glPopMatrix();
    glTranslatef(0, -interline, 0);
  }

  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();

  glPopAttrib();
}

/**************************************************************************/

void GLTextNS::RnrTextPoly(RnrDriver* rd, const TString& text)
{
  RNRDRIVER_GET_RNRMOD_RNR(font, rd, ZRlFont);
  FTFont *ftfont = font_rnr->GetFont();
  RNRDRIVER_GET_RNRMOD_LENS(nrc, rd, ZRlNodeMarkup);

  glPushAttrib(GL_COLOR_BUFFER_BIT | GL_ENABLE_BIT | GL_POLYGON_BIT);

  glNormal3f(0, 0, 1);

  glPolygonMode(GL_FRONT, GL_FILL);
  glDisable(GL_ALPHA_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

  float width, ascent, descent;
  width = MeasureWidth(ftfont, text, ascent, descent);
  float   h_box = ascent + descent;
  float scale = 1.0/h_box;


  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(-1, -1);

  float x0 = -0.1;
  float x1 = (float)width/h_box + 0.1;
  float y0 = -0.1 - float(descent)/(h_box);
  float y1 =  0.1 + float(ascent)/(h_box);
  glColor4fv(nrc_lens->RefTileCol()());

  if(nrc_lens->GetRnrTiles()) {
    glBegin(GL_QUADS);
    glVertex2f(x0, y0); glVertex2f(x1, y0);
    glVertex2f(x1, y1); glVertex2f(x0, y1);
    glEnd();
  }

  glPolygonOffset(-2, -2);

  if(nrc_lens->GetRnrFrames()) {
    glBegin(GL_LINE_LOOP);
    glVertex2f(x0, y0); glVertex2f(x1, y0);
    glVertex2f(x1, y1); glVertex2f(x0, y1);
    glEnd();
  }

  glColor4fv(nrc_lens->RefTextCol()());
  glPushMatrix();
  glScalef(scale, scale, 1);
  glEnable(GL_TEXTURE_2D);
  ftfont->Render(text);
  glPopMatrix();

  glPopAttrib();
}

/**************************************************************************/

void GLTextNS::RnrText(RnrDriver* rd, const TString& text,
                       int x, int y, float z,
                       const ZColor* front_col, const ZColor* back_col)
{
  // Renders string text on position specified by:
  // x - num pixels from the left border (right if x < 0)
  // y - pixels from bottom border
  // z - z coordinate in depth-buffer coordinates (0 -> 1)
  // If front_col == 0 renders uses white pen.
  // If back_col  != 0 renders a square of that color behind the text.

  RNRDRIVER_GET_RNRMOD_BOTH(font, rd, ZRlFont);
  FTFont *ftfont = font_rnr->GetFont();

  glPushAttrib(GL_TEXTURE_BIT      |
               GL_LIGHTING_BIT     |
               GL_COLOR_BUFFER_BIT |
               GL_POLYGON_BIT);


  glPolygonMode(GL_FRONT, GL_FILL);
  glDisable(GL_LIGHTING);
  glDisable(GL_ALPHA_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

  float width, ascent, descent;
  width = MeasureWidth(ftfont, text, ascent, descent);
  // int h_box = ascent + descent;
  float scale = float(font_lens->GetSize()) / ascent;

  glPushMatrix();
  glLoadIdentity();
  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadMatrixd(rd->GetProjBase().Array());
  glOrtho(0, rd->GetWidth(), 0, rd->GetHeight(), 0, -1);

  if(x < 0)
    x = rd->GetWidth() - TMath::Nint(width*scale) + x;
  glTranslatef(x, (y - descent)*scale, z);
  glScalef(scale, scale, 1);

  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(-1, -1);

  if(back_col != 0) {
    float x0 = -1;
    float x1 = width + 1;
    float y0 = -descent;
    float y1 = ascent;
    glColor4fv((*back_col)());
    glBegin(GL_QUADS);
    glVertex2f(x0, y0);
    glVertex2f(x1, y0);
    glVertex2f(x1, y1);
    glVertex2f(x0, y1);
    glEnd();
  }

  glPolygonOffset(-2, -2);
  if(front_col == 0) glColor3f(1, 1, 1); else glColor4fv((*front_col)());
  glEnable(GL_TEXTURE_2D);

  ftfont->Render(text);

  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();

  glPopAttrib();
}

/**************************************************************************/

void GLTextNS::RnrTextAt(RnrDriver* rd, const TString& text,
                         int x, int yrow, float z,
                         const ZColor* front_col, const ZColor* back_col)
{
  // Renders TString text on position specified by:
  // x    - num pixels from the left border (right if x < 0)
  // yrow - line number in up-down order; 0 is the first/top line
  //        and from bottom-up for yrow < 0.
  // z    - z coordinate in depth-buffer coordinates (0 -> 1)
  // If front_col == 0 text is drawn in white.
  // If back_col  != 0 renders a rectangle of that color behind the text.

  RNRDRIVER_GET_RNRMOD_BOTH(font, rd, ZRlFont);
  FTFont *ftfont = font_rnr->GetFont();

  glPushAttrib(GL_TEXTURE_BIT      |
               GL_LIGHTING_BIT     |
               GL_COLOR_BUFFER_BIT |
               GL_POLYGON_BIT);

  glPolygonMode(GL_FRONT, GL_FILL);
  glDisable(GL_LIGHTING);
  glDisable(GL_ALPHA_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

  float width, ascent, descent;
  width = MeasureWidth(ftfont, text, ascent, descent);
  float h_box = ascent + descent;
  float scale = float(font_lens->GetSize()) / ascent;

  glPushMatrix();
  glLoadIdentity();
  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadMatrixd(rd->GetProjBase().Array());
  glOrtho(0, rd->GetWidth(), 0, rd->GetHeight(), 0, -1);
  glMatrixMode(GL_MODELVIEW);

  int y;
  if(x < 0)
    x = rd->GetWidth() - TMath::Nint(width*scale) + x;
  if (yrow < 0)
    y = TMath::Nint((-(1 + yrow)*h_box + descent) * scale);
  else
    y = TMath::Nint(rd->GetHeight() - (yrow*h_box + ascent) * scale);
  glTranslatef(x, y, z);
  glScalef(scale, scale, 1);

  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(-1, -1);

  if(back_col != 0) {
    float x0 = -1;
    float x1 = width + 1;
    float y0 = -descent;
    float y1 = ascent;
    glColor4fv((*back_col)());
    glBegin(GL_QUADS);
    glVertex2f(x0, y0);
    glVertex2f(x1, y0);
    glVertex2f(x1, y1);
    glVertex2f(x0, y1);
    glEnd();
  }

  glPolygonOffset(-2, -2);
  if(front_col == 0) glColor3f(1, 1, 1); else glColor4fv((*front_col)());
  glEnable(GL_TEXTURE_2D);

  ftfont->Render(text);

  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();

  glPopAttrib();
}

//==============================================================================

FTFont* GLTextNS::LoadTextureFont(const TString& file, int size)
{
  FTFont *f = new FTGLTextureFont(file);
  if (f->Error()) { delete f; return 0; }
  f->FaceSize(size);
  return f;
}

void GLTextNS::Render(FTFont* font, const char* text)
{
  font->Render(text);
}

void GLTextNS::DeleteFont(FTFont* font)
{
  delete font;
}

//==============================================================================
// Text as distance fields, for renderables
//==============================================================================

namespace
{
  typedef REveRenderData RD;

  void push_colour(RD::Entry& col, const ZColor& c)
  {
    auto byte = [](Float_t x) { return (UChar_t) TMath::Nint(255 * std::min(std::max(x, 0.0f), 1.0f)); };
    col.PushRGBA(byte(c.r()), byte(c.g()), byte(c.b()), byte(c.a()));
  }

  // Writes the code point c as UTF-8 with a terminating zero to s, which has room for 5 bytes.
  void encode_utf8(UInt_t c, char* s)
  {
    static const UChar_t lead[4] = { 0, 0xC0, 0xE0, 0xF0 };
    const int n = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    s[0] = lead[n] | (c >> 6 * n);
    for (int k = 1; k <= n; ++k) s[k] = 0x80 | ((c >> 6 * (n - k)) & 0x3F);
    s[n + 1] = 0;
  }
}

void GLTextNS::SdfGlyphs::Begin(bool normals, bool colours)
{
  fPages.clear();
  bNormals  = normals;
  bColours  = colours;
  bComplete = true;
  fStamp    = NewMeshStamp();
}

Float_t GLTextNS::SdfGlyphs::Add(FTGLSdfFont* font, const char* text, Float_t x, Float_t y, Float_t z,
                                   Float_t scale, const ZColor& col, Float_t w_max, Float_t w_fade)
{
  std::vector<FTGLSdfFont::Quad> quads;
  Float_t adv;
  if ( ! font->Layout(text, quads, adv)) bComplete = false;
  for (const FTGLSdfFont::Quad &q : quads)
  {
    // FTFont::Render(text, w_max, w_fade) fades a glyph by the pen where it starts.
    ZColor qcol = col;
    if (w_max > 0 && q.fPenX > w_max) break;
    if (w_max > 0 && q.fPenX > w_fade) qcol.a(col.a() * (w_max - q.fPenX) / (w_max - w_fade));
    auto pi = std::find_if(fPages.begin(), fPages.end(), [&](const Page& p) { return p.fPage == q.fPage; });
    if (pi == fPages.end())
    {
      Page &p = fPages.emplace_back();
      p.fPage    = q.fPage;
      p.fMesh    = std::make_unique<RD>("Text glyphs");
      p.fTexture = 0;
      p.fMesh->NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
      if (bNormals) p.fMesh->NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
      p.fMesh->NewEntry("uv", RD::EType::kF32, 2).Role(RD::ERole::kVertex);
      if (bColours) p.fMesh->NewEntry("col", RD::EType::kU8, 4).Role(RD::ERole::kVertex);
      p.fMesh->NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
      p.fText.fFontFile = font->Atlas()->File();
      pi = fPages.end() - 1;
    }
    RD &m = *pi->fMesh;
    RD::Entry &pos = *m.Find("pos"), &uv = *m.Find("uv"), &idx = *m.Find("idx");
    const UInt_t v = pos.Count();
    // Counter-clockwise from the bottom left; v runs down the glyph.
    const Float_t px[4] = { q.fX0, q.fX1, q.fX1, q.fX0 }, py[4] = { q.fY0, q.fY0, q.fY1, q.fY1 };
    const Float_t tu[4] = { q.fU0, q.fU1, q.fU1, q.fU0 }, tv[4] = { q.fV1, q.fV1, q.fV0, q.fV0 };
    for (int k = 0; k < 4; ++k)
    {
      pos.Push(x + scale * px[k], y + scale * py[k], z);
      uv.Push(tu[k], tv[k]);
      if (bNormals) m.Find("nrm")->Push(0.0f, 0.0f, 1.0f);
      if (bColours) push_colour(*m.Find("col"), qcol);
    }
    idx.Push(v, v + 1, v + 2);
    idx.Push(v, v + 2, v + 3);
    // The outline's left, from FTGL's box of the glyph alone.
    char one[5];
    encode_utf8(q.fChar, one);
    Float_t l, d;
    font->BBox(one, l, d, d, d, d, d);
    pi->fText.fEm = scale * font->FaceSize();
    pi->fText.fGlyphs.push_back({ q.fChar, x + scale * q.fPenX, y + scale * q.fPenY, z, scale * l });
  }
  return adv;
}

bool GLTextNS::SdfGlyphs::Prepare(FTGLSdfFont* font, const ZRlFont& lens, const ZColor& col)
{
  FTSdfAtlas &a = *font->Atlas();
  // Light text is brighter than mid grey in linear light, on a display of gamma 2.2.
  auto linear = [](Float_t c) { return std::pow(std::max(c, 0.0f), 2.2f); };
  const bool light = 0.2126f * linear(col.r()) + 0.7152f * linear(col.g()) + 0.0722f * linear(col.b()) > 0.18f;
  for (Page &p : fPages)
  {
    p.fTexture = a.Texture(p.fPage);
    if ( ! p.fTexture) return false;
    gled::RnrText &t = p.fText;
    t.fEdge         = lens.GetEdgeMode() == ZRlFont::EM_ZText ? gled::RnrText::E_ZText :
                                                                    gled::RnrText::E_OnePixel;
    t.fSpread       = a.Spread();
    t.fTexelsPerEm  = a.TexelsPerEm();
    t.fWeight       = lens.GetWeight();
    t.fSoftness     = lens.GetSoftness();
    t.fGamma        = light ? lens.GetGamma() : 1;
    t.fSamplesBelow = lens.GetSamplesBelow();
  }
  return true;
}

void GLTextNS::SdfGlyphs::Fill(Int_t i, Renderable& r) const
{
  const Page &p = fPages[i];
  r.fMesh      = p.fMesh.get();
  r.fMeshStamp = fStamp;
  r.fTex[Renderable::TR_Color] = p.fTexture;
  r.fText      = &p.fText;
}

void GLTextNS::BoxMesh(REveRenderData& rd, Float_t x0, Float_t y0, Float_t x1, Float_t y1, Float_t z, bool lines,
                       bool normals, const ZColor* col)
{
  RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
  pos.Push(x0, y0, z, x1, y0, z, x1, y1, z, x0, y1, z);
  if (normals)
  {
    RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    for (int k = 0; k < 4; ++k) nrm.Push(0.0f, 0.0f, 1.0f);
  }
  if (col)
  {
    RD::Entry &c = rd.NewEntry("col", RD::EType::kU8, 4).Role(RD::ERole::kVertex);
    for (int k = 0; k < 4; ++k) push_colour(c, *col);
  }
  if (lines)
  {
    rd.NewEntry("idx", RD::EType::kU32, 1).Role(RD::ERole::kIndex).Prim(RD::EPrim::kLineLoop).Push(0u, 1u, 2u, 3u);
  }
  else
  {
    RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    idx.Push(0u, 1u, 2u);
    idx.Push(0u, 2u, 3u);
  }
}

ULong64_t GLTextNS::SdfHash(ULong64_t h, const void* p, size_t n)
{
  const UChar_t *b = (const UChar_t*) p;
  for (size_t i = 0; i < n; ++i)
  {
    h ^= b[i];
    h *= 1099511628211ull;
  }
  return h;
}

ULong64_t GLTextNS::SdfHash(ULong64_t h, const TString& s)
{
  const Ssiz_t n = s.Length();
  return SdfHash(SdfHash(h, &n, sizeof(n)), s.Data(), n);
}

ULong64_t GLTextNS::SdfHash(ULong64_t h, const ZColor& c)
{
  return SdfHash(h, c(), 4 * sizeof(Float_t));
}

GLTextNS::SdfText::Visit_e GLTextNS::SdfText::Visit(RnrDriver* rd, ULong64_t key)
{
  const bool first = fMark.First(rd);
  if (key == fKey && fGlyphs.bComplete) return V_Keep;
  // Nothing submitted may change within a render: a text drawn with two fonts in a render draws the second the old way.
  if ( ! first) return V_Refuse;
  fKey = key;
  return V_Remake;
}

//==============================================================================
// RnrTextProbe, for the proof rnr_text.C
//==============================================================================

namespace
{
  // FTFont with FTGLTextureFont's glyph loads and no textures, so that its layout is FTGL's without GL.
  class ProbeGlyph : public FTGlyph
  {
  public:
    ProbeGlyph(FT_GlyphSlot g) : FTGlyph(g, false) {}
    virtual const FTPoint& Render(const FTPoint&) override { return advance; }
  };

  class ProbeFont : public FTFont
  {
  public:
    ProbeFont(const char* file) : FTFont(file) {}
    // The pens and advances of the glyphs that load, with their code points, as FTFont lays the string out.
    void Pens(const char* text, std::vector<UInt_t>& chars, std::vector<Float_t>& pens, std::vector<Float_t>& advances)
    {
      Float_t pen = 0;
      UInt_t next = FTUtf8Next(text);
      while (next)
      {
        const UInt_t c = next;
        next = FTUtf8Next(text);
        if ( ! CheckGlyph(c)) continue;
        const Float_t a = glyphList->Advance(c, next);
        chars.push_back(c);
        pens.push_back(pen);
        advances.push_back(a);
        pen += a;
      }
    }
  protected:
    virtual FTGlyph* MakeGlyph(unsigned int g) override
    {
      FT_GlyphSlot s = face.Glyph(g, FT_LOAD_NO_HINTING);
      return s ? new ProbeGlyph(s) : 0;
    }
  };
}

TString gled::RnrTextProbe(const char* file, Int_t size, const char* text, Double_t scale, Int_t texels_per_em,
                           Int_t spread)
{
  TString out;
  FTSdfAtlas *atlas = FTSdfAtlas::Get(file, texels_per_em, spread);
  ProbeFont        ref(file);
  FTGLSdfFont df(file, atlas);
  if (ref.Error() || df.Error()) return "error: the font does not load";
  ref.FaceSize(size);
  df.FaceSize(size);
  // Writes the code points that FTUtf8Next makes of the string.
  std::vector<UInt_t> codes;
  for (const char *p = text; *p; ) codes.push_back(FTUtf8Next(p));
  out += TString::Format("codes %zu", codes.size());
  for (UInt_t c : codes) out += TString::Format(" %X", c);
  out += "\n";
  out += TString::Format("metrics %.6f %.6f %.6f\n", df.Ascender(), df.Descender(), df.Advance(text));

  // The layout: the largest differences, in em, of FTGLSdfFont's pens and advances of the glyphs with ink from
  // FTFont's, and the number of those glyphs.
  std::vector<UInt_t>  chars;
  std::vector<Float_t> pens, advances;
  ref.Pens(text, chars, pens, advances);
  // Layout asks the producer for the glyphs not made yet; the probe lays the string out again until all are made.
  std::vector<FTGLSdfFont::Quad> quads;
  Float_t width;
  for (int i = 0; ! df.Layout(text, quads, width); ++i)
  {
    if (i == 12000) return out + "error: the fields are not made in 120 s\n";
    quads.clear();
    gSystem->Sleep(10);
  }
  Double_t dpen = std::abs(width - std::accumulate(advances.begin(), advances.end(), 0.0)), dadv = 0;
  size_t   k = 0;
  std::vector<Float_t> matched; // FTFont's pens of the glyphs with ink.
  for (size_t i = 0; i < pens.size(); ++i)
  {
    if (k < quads.size() && quads[k].fChar == chars[i])
    {
      dpen = std::max(dpen, (Double_t) std::abs(quads[k].fPenX - pens[i]));
      matched.push_back(pens[i]);
      ++k;
    }
  }
  for (size_t j = 0; j + 1 < matched.size(); ++j)
    dadv = std::max(dadv, (Double_t) std::abs(quads[j + 1].fPenX - quads[j].fPenX - (matched[j + 1] - matched[j])));
  out += TString::Format("layout %.3g %.3g %zu\n", dpen / size, dadv / size, k);

  // The boxes: the largest difference, in texels, of a field's box less the spread from FreeType's coverage box at the
  // atlas's size, and the number of glyphs.
  FT_Face face;
  if (FT_New_Face(*FTLibrary::Instance().GetLibrary(), file, 0, &face)) return out + "error: no face\n";
  FT_Set_Char_Size(face, 0, (FT_F26Dot6) texels_per_em * 64, 72, 72);
  Int_t dbox = 0, nbox = 0;
  for (UInt_t c : codes)
  {
    const unsigned int gi = FT_Get_Char_Index(face, c);
    FTSdfAtlas::Glyph f;
    const FTSdfAtlas::Glyph *g = atlas->Find(gi, f) && f.fWidth > 0 ? &f : 0;
    if ( ! g || FT_Load_Glyph(face, gi, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) ||
         FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) || face->glyph->bitmap.width == 0)
      continue;
    const FT_GlyphSlot s = face->glyph;
    dbox = std::max({ dbox, std::abs(g->fLeft + spread - s->bitmap_left), std::abs(g->fTop - spread - s->bitmap_top),
                      std::abs(g->fWidth - 2 * spread - (Int_t) s->bitmap.width),
                      std::abs(g->fHeight - 2 * spread - (Int_t) s->bitmap.rows) });
    ++nbox;
  }
  out += TString::Format("boxes %d %d\n", dbox, nbox);

  // The ink: each glyph's outline at its pen times scale, its coverage composited as SRC_ALPHA, ONE_MINUS_SRC_ALPHA.
  FT_Set_Char_Size(face, 0, (FT_F26Dot6) size * 64, 72, 72);
  struct Bitmap { Int_t fLeft, fTop, fW, fH; std::vector<UChar_t> fCov; };
  std::vector<Bitmap> bitmaps;
  Int_t x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
  k = 0;
  for (size_t i = 0; i < pens.size(); ++i)
  {
    FT_Matrix m = { (FT_Fixed) std::lround(scale * 65536), 0, 0, (FT_Fixed) std::lround(scale * 65536) };
    FT_Vector d = { (FT_Pos) std::lround(scale * pens[i] * 64), 0 };
    FT_Set_Transform(face, &m, &d);
    if (FT_Load_Glyph(face, FT_Get_Char_Index(face, codes[i]), FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) ||
        FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) || face->glyph->bitmap.width == 0)
      continue;
    const FT_GlyphSlot s = face->glyph;
    Bitmap b { s->bitmap_left, s->bitmap_top, (Int_t) s->bitmap.width, (Int_t) s->bitmap.rows, {} };
    for (Int_t r = 0; r < b.fH; ++r)
    {
      const UChar_t *row = s->bitmap.buffer + r * s->bitmap.pitch;
      b.fCov.insert(b.fCov.end(), row, row + b.fW);
    }
    x0 = std::min(x0, b.fLeft);
    x1 = std::max(x1, b.fLeft + b.fW);
    y0 = std::min(y0, b.fTop - b.fH);
    y1 = std::max(y1, b.fTop);
    bitmaps.push_back(std::move(b));
  }
  FT_Set_Transform(face, 0, 0);
  FT_Done_Face(face);
  if (bitmaps.empty()) return out + "ink 0 0 0 0 0\n";
  // Rows from y1 down; pixel (x, y) of the canvas covers [x0 + x, x0 + x + 1] by [y1 - y - 1, y1 - y].
  const Int_t W = x1 - x0, H = y1 - y0;
  std::vector<Double_t> canvas((size_t) W * H, 0);
  for (const Bitmap &b : bitmaps)
  {
    for (Int_t r = 0; r < b.fH; ++r)
    {
      for (Int_t c = 0; c < b.fW; ++c)
      {
        Double_t &p = canvas[(size_t) (y1 - b.fTop + r) * W + (b.fLeft - x0 + c)];
        const Double_t a = b.fCov[(size_t) r * b.fW + c] / 255.0;
        p = a + p * (1 - a);
      }
    }
  }
  Double_t ink = 0;
  Int_t bx0 = W, by0 = H, bx1 = -1, by1 = -1;
  for (Int_t y = 0; y < H; ++y)
  {
    for (Int_t x = 0; x < W; ++x)
    {
      const Double_t a = canvas[(size_t) y * W + x];
      ink += a;
      if (a < 1.0 / 16) continue;
      bx0 = std::min(bx0, x);
      bx1 = std::max(bx1, x);
      by0 = std::min(by0, y);
      by1 = std::max(by1, y);
    }
  }
  // The ink summed, and the box of the pixels of 1/16 and more as pixel indices from the origin, y up: the lowest
  // column and row, then the highest.
  out += TString::Format("ink %.4f %d %d %d %d\n", ink, x0 + bx0, y1 - 1 - by1, x0 + bx1, y1 - 1 - by0);
  return out;
}

TString gled::RnrTextAtlases()
{
  return FTSdfAtlas::Status().c_str();
}
