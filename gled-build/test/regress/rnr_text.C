// Text as distance fields: sheets for the eye, and checks of the layout, the fields' boxes, the ink and light against
// FreeType's coverage, a repeat, a page that grows, instancing, picks, the census and POV-Ray. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the switches of the GL drivers, the POV-Ray file of the next render, picks by
// request, the census, and the probe of a string's layout, fields and ink (GLTextNS.h).
namespace gled
{
  void      UseRenderables(Bool_t on);
  void      UseInstancing(Bool_t on);
  ULong64_t SetRnrPov(const char* file);
  ULong64_t RequestPick(Int_t x, Int_t y, Int_t n, Bool_t list);
  TString   PickResult();
  void      SetRnrCensus(Bool_t on);
  ULong64_t RnrCensus(const char* glass, const char* what);
  TString   RnrTextProbe(const char* file, Int_t size, const char* text, Double_t scale, Int_t texels_per_em,
                         Int_t spread);
  TString   RnrTextAtlases();
}

namespace
{
  // The rows' edges: FTGL's texture glyphs, the one-pixel edge with one sample and with 2 by 2, ZText's.
  enum Mode_e { M_FTGL, M_OnePixel, M_TwoByTwo, M_ZText, M_N };
  const char* const tt_modes[M_N] = { "FTGL", "1px", "2x2", "ZText" };

  // A Text of a sheet: its pen's start in window pixels, its em and face size, and FreeType's ink and ink box.
  struct TtRow
  {
    TString  fSheet, fText, fFile;
    Int_t    fEm, fFace, fMode, fX, fY;
    Float_t  fAngle;
    Double_t fScale;    // Window pixels per unit of the face size.
    Double_t fInk = 0;
    Int_t    fBox[4] = {}; // The lowest column and row from the pen, y up, then the highest.
    // fXWhite is the pen's column of the row's copy in white on black, or 0 when there is none. fBack is the copy's
    // black back in pixels from that pen, in the order of fBox.
    Int_t    fXWhite = 0;
    Double_t fBack[4] = {};
  };

  struct TtShot
  {
    TString               fName;
    std::function<void()> fSetup;
    bool                  bRenderables = true, bInstancing = true, bCensus = false, bSheet = false, bPov = false;
    // Set for the shot of a new string, whose Text is counted from before it is shown until it draws as fields. fWhat
    // names the string in the check.
    bool                  bFresh = false;
    TString               fWhat;
    ULong64_t             fFresh[2] = {}; // Its renders the old way and as fields.
    std::vector<ULong64_t> fCensusBefore;
    ULong64_t             fCensusRenders = 0;
  };

  // A pick at a lens: the window pixel, y down, the lens expected on top as renderables, and the results the old way
  // and as renderables.
  struct TtPick
  {
    TString  fName;
    ZGlass  *fLens;
    Int_t    fX, fY;
    TString  fResult[2];
  };

  const Int_t  tt_w = 1500, tt_h = 1100;
  const Int_t  tt_tpe = 86, tt_spread = 16;
  // Instancing off against on, as rnr_tex: the largest share of pixels with a channel more than 2 levels apart.
  const double tt_max_share = 0.0005;

  TString tt_out, tt_pov_dir, tt_font;
  // Slovene and Greek letters in UTF-8, for a sheet of their own and the check of the decoding.
  const char* const tt_utf8 = "Matevž čšž αβγ ΔΩ";
  // Ł, ź and € are not in the atlases' starter set.
  const char* const tt_fresh_text = "Łódź €";
  // Latin Extended-A in UTF-8, shown after the other strings so that its glyphs grow Heros's page. The vectors hold the
  // rows of Heros's pages after the starter set and before Latin Extended-A.
  TString              tt_grown_text;
  std::vector<Int_t>   tt_starter_pages, tt_pages_before;
  bool    tt_keep = false;
  Scene  *tt_scene = 0;
  ZNode  *tt_pixels = 0, *tt_cam = 0, *tt_labels = 0, *tt_pov = 0, *tt_label_node = 0, *tt_fresh = 0, *tt_grown = 0;
  Text   *tt_world_text = 0;
  ScreenText *tt_screen_text = 0;
  std::vector<ZNode*>  tt_groups;  // Shown one at a time: the sheets, the labels' scene, POV-Ray's.
  std::vector<TtRow>   tt_rows;
  std::vector<TtShot>  tt_shots;
  std::vector<TtPick>  tt_picks;
  std::map<TString, ZRlFont*> tt_fonts;
  std::map<TString, Double_t> tt_asc_map, tt_desc_map; // By font file and face size, from the probe.
  std::vector<TString> tt_lines; // The checks' lines, printed at the end.
  int                  tt_failed = 0;

  template<class T> T* tt_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* tt_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = tt_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  void tt_show(ZNode* shown)
  {
    for (ZNode *g : tt_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == shown);
    }
  }

  void tt_check(bool ok, const TString& line)
  {
    if ( ! ok) ++tt_failed;
    tt_lines.push_back(line + (ok ? "  ok" : "  FAILED"));
  }

  // The rest of the probe's line that begins with key.
  TString tt_probe_text(const TString& res, const char* key)
  {
    TString out;
    TObjArray *lines = res.Tokenize("\n");
    for (Int_t i = 0; i < lines->GetEntriesFast(); ++i)
    {
      const TString l = ((TObjString*) lines->At(i))->GetString();
      if (l.BeginsWith(TString(key) + " ")) out = l(strlen(key) + 1, l.Length());
    }
    delete lines;
    return out;
  }

  // The probe's numbers of a line, by its first word.
  std::vector<Double_t> tt_probe_line(const TString& res, const char* key)
  {
    std::vector<Double_t> v;
    TObjArray *lines = res.Tokenize("\n");
    for (Int_t i = 0; i < lines->GetEntriesFast(); ++i)
    {
      TObjArray *tok = ((TObjString*) lines->At(i))->GetString().Tokenize(" ");
      if (tok->GetEntriesFast() > 0 && ((TObjString*) tok->At(0))->GetString() == key)
        for (Int_t j = 1; j < tok->GetEntriesFast(); ++j) v.push_back(((TObjString*) tok->At(j))->GetString().Atof());
      delete tok;
    }
    delete lines;
    return v;
  }

  // The atlases' lines of RnrTextAtlases: "atlas <file> made <n> waiting <n> writes <producer's> <others'> pages", then
  // the rows of each page.
  std::vector<std::vector<TString>> tt_atlases()
  {
    std::vector<std::vector<TString>> out;
    TObjArray *lines = RnrTextAtlases().Tokenize("\n");
    for (Int_t i = 0; i < lines->GetEntriesFast(); ++i)
    {
      TObjArray *tok = ((TObjString*) lines->At(i))->GetString().Tokenize(" ");
      std::vector<TString> &v = out.emplace_back();
      for (Int_t j = 0; j < tok->GetEntriesFast(); ++j) v.push_back(((TObjString*) tok->At(j))->GetString());
      delete tok;
    }
    delete lines;
    return out;
  }

  // The glyphs that the producer has still to make, in all atlases.
  Long64_t tt_waiting()
  {
    Long64_t n = 0;
    for (const auto &v : tt_atlases()) if (v.size() >= 10) n += v[5].Atoll();
    return n;
  }

  // Returns the rows of each page of a font file's atlas.
  std::vector<Int_t> tt_pages(const TString& file)
  {
    std::vector<Int_t> rows;
    for (const auto &v : tt_atlases())
      if (v.size() >= 10 && v[1] == file)
        for (size_t i = 10; i < v.size(); ++i) rows.push_back(v[i].Atoi());
    return rows;
  }

  TString tt_rows_text(const std::vector<Int_t>& rows)
  {
    TString out;
    for (Int_t r : rows) out += TString::Format("%s%d", out.IsNull() ? "" : " ", r);
    return out.IsNull() ? TString("none") : out;
  }

  void tt_metrics(Int_t face, const TString& file)
  {
    const TString key = TString::Format("%s %d", file.Data(), face);
    if (tt_asc_map.count(key)) return;
    const std::vector<Double_t> m = tt_probe_line(RnrTextProbe(file, face, "x", 1, tt_tpe, tt_spread), "metrics");
    tt_asc_map[key]  = m.size() > 0 ? m[0] : face;
    tt_desc_map[key] = m.size() > 1 ? -m[1] : 0;
  }

  Double_t tt_ascent(Int_t face, const TString& file)
  {
    tt_metrics(face, file);
    return tt_asc_map[TString::Format("%s %d", file.Data(), face)];
  }

  Double_t tt_descent(Int_t face, const TString& file)
  {
    tt_metrics(face, file);
    return tt_desc_map[TString::Format("%s %d", file.Data(), face)];
  }

  // A font of a file, a face size and a row's mode, one for every Text of those. FTGL's rows take FM_Texture, the
  // other rows FM_Sdf with their edge.
  ZRlFont* tt_font_of(Int_t face, Int_t mode, const TString& file)
  {
    const TString key = TString::Format("%s %d %s", gSystem->BaseName(file), face, tt_modes[mode]);
    ZRlFont *&f = tt_fonts[key];
    if (f) return f;
    f = tt_lens<ZRlFont>("Font " + key);
    f->SetFontFile(file);
    f->SetSize(face);
    if (mode == M_FTGL) f->SetMode(ZRlFont::FM_Texture);
    else f->SetEdgeMode(mode == M_ZText ? ZRlFont::EM_ZText : ZRlFont::EM_OnePixel);
    // One sample a pixel, or 2 by 2 at any size.
    f->SetSamplesBelow(mode == M_TwoByTwo ? 100000 : 0);
    return f;
  }

  // A Text with its pen from (x, y) of the pixel camera, an em of em pixels, at a face size of face.
  Text* tt_text(ZList* l, const char* name, const char* text, Int_t em, Int_t face, Int_t mode, Int_t x, Int_t y,
                Float_t angle, Double_t& scale, const TString& file = tt_font)
  {
    Text *t = tt_lens<Text>(name);
    t->SetText(text);
    t->SetFont(tt_font_of(face, mode, file));
    t->SetBackPoly(false);
    t->SetFramePoly(false);
    t->SetCenter(false);
    t->SetFGCol(0, 0, 0);
    t->SetUseScale(true);
    // Text_GL_Rnr draws a unit per line height, cut to whole units of the face size.
    const Int_t h_box = (Int_t) (tt_ascent(face, file) + tt_descent(face, file));
    const Double_t s = (Double_t) em * h_box / face;
    t->SetScales(s, s, s);
    t->SetPos(x, y, 0);
    if (angle != 0) t->SetRotByDegrees(angle, 0, 0);
    l->Add(t);
    scale = s / h_box;
    return t;
  }

  // A sheet: per em size, a row per mode, top down. A row that starts 100 pixels or more from the left has a label
  // there in the one-pixel edge at 13 pixels. With white, each row of the one-pixel edge up to 48 pixels has a copy in
  // white on black beside it. Returns the sheet's group.
  ZNode* tt_sheet(const TString& name, std::vector<Int_t> ems, std::vector<Int_t> modes, const char* text, Float_t angle,
                  Int_t x0, Double_t gap, const TString& file = tt_font, bool white = false)
  {
    ZNode *g = tt_node(tt_pixels, name);
    tt_groups.push_back(g);
    const Double_t rise = angle != 0 ? 0.29 : 0;
    // Turned rows lean left above the pen by up to a quarter of the largest em.
    if (angle != 0) x0 += (Int_t) (0.25 * *std::max_element(ems.begin(), ems.end()));
    // The white rows start 60 pixels right of the widest black row they stand beside.
    Double_t x_white = 0;
    std::map<Int_t, Double_t> advance;
    for (Int_t em : ems)
    {
      if ( ! white || em > 48) continue;
      const std::vector<Double_t> m = tt_probe_line(RnrTextProbe(file, em, text, 1, tt_tpe, tt_spread), "metrics");
      if (m.size() < 3) continue;
      x_white     = std::max(x_white, x0 + m[2] + 60);
      advance[em] = m[2];
    }
    Double_t y = tt_h - 12;
    for (Int_t em : ems)
    {
      // Above the first row at 17 degrees, room for the rise of the text's end.
      y -= rise * em * strlen(text) * 0.55;
      for (Int_t m : modes)
      {
        y -= gap * em;
        const Int_t face = std::min(em, 48), yi = (Int_t) std::lround(y);
        TtRow r;
        r.fSheet = name;
        r.fText  = text;
        r.fFile  = file;
        r.fEm    = em;
        r.fFace  = face;
        r.fMode  = m;
        r.fX     = x0;
        r.fY     = yi;
        r.fAngle = angle;
        tt_text(g, GForm("%s %d %s", name.Data(), em, tt_modes[m]), text, em, face, m, x0, yi, angle, r.fScale, file);
        if (x_white > 0 && em <= 48 && (m == M_OnePixel || m == M_TwoByTwo))
        {
          Double_t s;
          Text *t = tt_text(g, GForm("%s white %d %s", name.Data(), em, tt_modes[m]), text, em, face, m,
                            (Int_t) x_white, yi, angle, s, file);
          t->SetFGCol(1, 1, 1);
          t->SetBGCol(0, 0, 0);
          t->SetBackPoly(true);
          // Text_GL_Rnr makes the back from the advance, the ascent and the descent, with borders in line heights.
          const Double_t line = s * (Int_t) (tt_ascent(face, file) + tt_descent(face, file));
          r.fXWhite  = (Int_t) x_white;
          r.fBack[0] = -t->GetXBorder() * line;
          r.fBack[1] = -t->GetYBorder() * line - s * tt_descent(face, file);
          r.fBack[2] = t->GetXBorder() * line + s * advance[em];
          r.fBack[3] = t->GetYBorder() * line + s * tt_ascent(face, file);
        }
        if (r.fX >= 100)
        {
          Double_t s;
          tt_text(g, GForm("%s label %d %s", name.Data(), em, tt_modes[m]), GForm("%s %d", tt_modes[m], em), 13, 13,
                  M_OnePixel, 8, yi, 0, s);
        }
        tt_rows.push_back(r);
      }
      y -= 0.3 * em;
    }
    return g;
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString tt_file(const TString& name) { return tt_out + "/" + name; }

  // Rows bottom up, as RGB, from a dump of Pupil::dump_image, or from povray's TGA.
  bool tt_read(const TString& file, Int_t& w, Int_t& h, std::vector<UChar_t>& rgb)
  {
    FILE *fp = fopen(file, "rb");
    if ( ! fp) return false;
    UChar_t hd[18];
    bool ok = fread(hd, 1, 18, fp) == 18 && hd[2] == 2 && (hd[16] == 24 || hd[16] == 32);
    if (ok)
    {
      w = hd[12] | (hd[13] << 8);
      h = hd[14] | (hd[15] << 8);
      const int bpp = hd[16] / 8;
      fseek(fp, 18 + hd[0], SEEK_SET);
      std::vector<UChar_t> raw((size_t) w * h * bpp);
      ok = fread(raw.data(), 1, raw.size(), fp) == raw.size();
      rgb.resize((size_t) w * h * 3);
      const bool top_down = hd[17] & 0x20;
      for (int y = 0; ok && y < h; ++y)
      {
        const UChar_t *row = &raw[(size_t) (top_down ? h - 1 - y : y) * w * bpp];
        for (int x = 0; x < w; ++x)
          for (int c = 0; c < 3; ++c) rgb[3 * ((size_t) y * w + x) + c] = row[bpp * x + 2 - c];
      }
    }
    fclose(fp);
    return ok;
  }

  // Pixels with a channel more than tol apart; false when the pictures do not read or differ in size.
  bool tt_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    Int_t wa, ha, wb, hb;
    std::vector<UChar_t> pa, pb;
    if ( ! tt_read(tt_file(a) + ".tga", wa, ha, pa) || ! tt_read(tt_file(b) + ".tga", wb, hb, pb) || wa != wb ||
         ha != hb)
      return false;
    npx  = (size_t) wa * ha;
    over = 0;
    dmax = 0;
    for (size_t i = 0; i < npx; ++i)
    {
      int d = 0;
      for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) pa[3*i + c] - (int) pb[3*i + c]));
      dmax = std::max(dmax, d);
      if (d > tol) ++over;
    }
    return true;
  }

  void tt_png(const TString& name)
  {
    gSystem->Exec(GForm("magick '%s.tga' '%s.png' > /dev/null 2>&1", tt_file(name).Data(), tt_file(name).Data()));
  }

  // Returns the ink of a row of black text on white within box, grown by 3 pixels and turned with the row, and sets got
  // to the box of its pixels of 1/16 and more, as fBox. With white, it sums the light of the row's white copy instead.
  Double_t tt_ink(const std::vector<UChar_t>& rgb, Int_t w, Int_t h, const TtRow& r, const Int_t* box, Int_t* got,
                  bool white = false)
  {
    const Int_t x0 = white ? r.fXWhite : r.fX;
    const Double_t c = std::cos(r.fAngle * TMath::DegToRad()), s = std::sin(r.fAngle * TMath::DegToRad());
    const Int_t m = 3;
    Double_t ink = 0;
    got[0] = got[1] = 1 << 20;
    got[2] = got[3] = -(1 << 20);
    for (Int_t y = 0; y < h; ++y)
    {
      for (Int_t x = 0; x < w; ++x)
      {
        // The pixel's centre in the row's frame.
        const Double_t dx = x + 0.5 - x0, dy = y + 0.5 - r.fY;
        const Double_t u = c * dx + s * dy, v = -s * dx + c * dy;
        if (u < box[0] - m || u > box[2] + 1 + m || v < box[1] - m || v > box[3] + 1 + m) continue;
        // Only pixels at least half a pixel inside the copy's black back count, so that the white sheet around the back
        // adds no light.
        const Double_t *b = r.fBack;
        if (white && (u < b[0] + 0.5 || u > b[2] - 0.5 || v < b[1] + 0.5 || v > b[3] - 0.5)) continue;
        const UChar_t *p = &rgb[3 * ((size_t) y * w + x)];
        const Double_t grey = (p[0] + p[1] + p[2]) / (3 * 255.0);
        const Double_t a = white ? std::pow(grey, 2.2) : 1 - grey;
        ink += a;
        if (a < 1.0 / 16) continue;
        got[0] = std::min(got[0], x - x0);
        got[2] = std::max(got[2], x - x0);
        got[1] = std::min(got[1], y - r.fY);
        got[3] = std::max(got[3], y - r.fY);
      }
    }
    return ink;
  }

  //----------------------------------------------------------------------------
  // The checks
  //----------------------------------------------------------------------------

  void tt_check_probes()
  {
    // Checks that FTGL decodes UTF-8, and a byte that begins no valid sequence as its Latin-1 code point.
    struct Codes { const char *fText, *fCodes; };
    const Codes codes[] = { { tt_utf8, "17 4D 61 74 65 76 17E 20 10D 161 17E 20 3B1 3B2 3B3 20 394 3A9" },
                            { "\xE9t\xE9", "3 E9 74 E9" } };
    for (const Codes &c : codes)
    {
      const TString line = tt_probe_text(RnrTextProbe(tt_font, 16, c.fText, 1, tt_tpe, tt_spread), "codes");
      tt_check(line == c.fCodes, TString::Format("rnr_text: \"%s\" decoded as %s, expected %s", c.fText, line.Data(),
                                                 c.fCodes));
    }
    // FTGLSdfFont's layout against FTFont's, and the fields' boxes, for each string and face size of the sheets.
    std::map<TString, bool> done;
    for (TtRow &r : tt_rows)
    {
      const TString key = TString::Format("%s %d %s", r.fFile.Data(), r.fFace, r.fText.Data());
      const TString res = RnrTextProbe(r.fFile, r.fFace, r.fText, r.fScale, tt_tpe, tt_spread);
      const std::vector<Double_t> ink = tt_probe_line(res, "ink");
      if (ink.size() == 5)
      {
        r.fInk = ink[0];
        for (int i = 0; i < 4; ++i) r.fBox[i] = (Int_t) ink[1 + i];
      }
      if (done[key]) continue;
      done[key] = true;
      const std::vector<Double_t> lay = tt_probe_line(res, "layout"), box = tt_probe_line(res, "boxes");
      tt_check(lay.size() == 3 && lay[0] <= 1e-4 && lay[1] <= 1e-4 && lay[2] > 0,
               TString::Format("rnr_text: layout at face size %3d of \"%s\": pens %.2g em, advances %.2g em from "
                               "FTGL's, %g glyphs (1e-4 em at most)", r.fFace, r.fText.Data(), lay.size() ? lay[0] : -1,
                               lay.size() > 1 ? lay[1] : -1, lay.size() > 2 ? lay[2] : 0));
      tt_check(box.size() == 2 && box[0] <= 1 && box[1] > 0,
               TString::Format("rnr_text: fields' boxes less the spread against the coverage boxes of \"%s\": %g "
                               "texels at most over %g glyphs (1 at most)", r.fText.Data(), box.size() ? box[0] : -1,
                               box.size() > 1 ? box[1] : 0));
    }
  }

  void tt_check_ink()
  {
    // Checks the ink of each row of the one-pixel edge and the light of any white copy within 5% of FreeType's exact
    // coverage, and at 0 degrees the row's box within a pixel. FTGL's and ZText's rows are shown, not checked.
    std::map<TString, std::vector<UChar_t>> pics;
    std::map<TString, std::pair<Int_t, Int_t>> sizes;
    for (const TtRow &r : tt_rows)
    {
      if ( ! pics.count(r.fSheet))
      {
        Int_t w = 0, h = 0;
        if ( ! tt_read(tt_file(r.fSheet) + ".tga", w, h, pics[r.fSheet]))
        {
          tt_check(false, "rnr_text: no picture " + r.fSheet);
          continue;
        }
        sizes[r.fSheet] = { w, h };
      }
      const std::vector<UChar_t> &rgb = pics[r.fSheet];
      if (rgb.empty()) continue;
      Int_t got[4];
      const Double_t ink   = tt_ink(rgb, sizes[r.fSheet].first, sizes[r.fSheet].second, r, r.fBox, got);
      const Double_t ratio = r.fInk > 0 ? ink / r.fInk : 0;
      const bool     field = r.fMode == M_OnePixel || r.fMode == M_TwoByTwo;
      Int_t dbox = 0;
      for (int i = 0; i < 4; ++i) dbox = std::max(dbox, std::abs(got[i] - r.fBox[i]));
      const TString line = TString::Format("rnr_text: ink %-10s %3d px %-5s at %2.0f deg: %.3f of FreeType's %.1f, box "
                                           "%d px from it", r.fSheet.Data(), r.fEm, tt_modes[r.fMode], r.fAngle, ratio,
                                           r.fInk, r.fAngle == 0 ? dbox : -1);
      if ( ! field)
      {
        tt_lines.push_back(line + "  (shown)");
        continue;
      }
      tt_check(std::abs(ratio - 1) <= 0.05 && (r.fAngle != 0 || dbox <= 1), line + " (5%, 1 px at most)");
      if (r.fXWhite == 0) continue;
      const Double_t light = tt_ink(rgb, sizes[r.fSheet].first, sizes[r.fSheet].second, r, r.fBox, got, true);
      const Double_t lratio = r.fInk > 0 ? light / r.fInk : 0;
      tt_check(std::abs(lratio - 1) <= 0.05,
               TString::Format("rnr_text: light %-10s %3d px %-5s at %2.0f deg: %.3f of FreeType's %.1f (5%% at most)",
                               r.fSheet.Data(), r.fEm, tt_modes[r.fMode], r.fAngle, lratio, r.fInk));
    }
  }

  void tt_check_pairs()
  {
    // Pictures that must agree: a sheet taken again, to the pixel; and within rnr_tex's tolerance, the labels' scene
    // without instancing and the sheet taken after its page grew, whose uv the shader divides by another height.
    struct Pair { const char *fA, *fB, *fWhy; int fTol; double fShare; };
    const Pair pairs[] = {
      { "small_00", "small_00_again", "the same sheet taken again", 0, 0 },
      { "labels_on", "labels_noinstancing", "instancing off", 2, tt_max_share },
      { "small_00", "small_00_grown", "the same sheet after its page grew", 2, tt_max_share },
    };
    for (const Pair &p : pairs)
    {
      size_t over = 0, npx = 1;
      int    dmax = 0;
      const bool read = tt_diff(p.fA, p.fB, over, dmax, npx, p.fTol);
      const double share = (double) over / npx;
      tt_check(read && share <= p.fShare,
               TString::Format("rnr_text: %s against %s, %s: %zu pixels more than %d levels apart (%.4f%%, max %.2f%%)",
                               p.fA, p.fB, p.fWhy, over, p.fTol, 100 * share, 100 * p.fShare));
    }
    // The labels' tiles at the old way's places: the box of the pixels of the tiles' colour, which glyphs cover in
    // part.
    Int_t w, h, w2, h2;
    std::vector<UChar_t> a, b;
    if (tt_read(tt_file("labels_off") + ".tga", w, h, a) && tt_read(tt_file("labels_on") + ".tga", w2, h2, b) &&
        w == w2 && h == h2)
    {
      auto tile = [](const UChar_t* p) { return p[0] < 4 && p[1] < 4 && std::abs(p[2] - 77) < 5; };
      size_t na = 0, nb = 0, one = 0;
      Int_t box[2][4] = { { w, h, -1, -1 }, { w, h, -1, -1 } };
      for (Int_t y = 0; y < h; ++y)
      {
        for (Int_t x = 0; x < w; ++x)
        {
          const size_t i = 3 * ((size_t) y * w + x);
          const bool ta = tile(&a[i]), tb = tile(&b[i]);
          na += ta;
          nb += tb;
          one += ta != tb;
          for (int k = 0; k < 2; ++k)
          {
            if ( ! (k ? tb : ta)) continue;
            box[k][0] = std::min(box[k][0], x);
            box[k][1] = std::min(box[k][1], y);
            box[k][2] = std::max(box[k][2], x);
            box[k][3] = std::max(box[k][3], y);
          }
        }
      }
      bool same = na > 0 && nb > 0;
      for (int i = 0; i < 4; ++i) same = same && box[0][i] == box[1][i];
      tt_check(same, TString::Format("rnr_text: labels' tiles, the old way %zu pixels, as renderables %zu, in one only "
                                     "%zu (glyphs cover them); their box the same in both", na, nb, one));
    }
    else
    {
      tt_check(false, "rnr_text: no pictures of the labels' scene");
    }
  }

  // The result of a pick: the Saturn ID of the lens on top, or 0.
  UInt_t tt_top(const TString& res)
  {
    TObjArray *lines = res.Tokenize("\n");
    UInt_t id = 0;
    if (lines->GetEntriesFast() > 1)
    {
      TObjArray *tok = ((TObjString*) lines->At(1))->GetString().Tokenize(" ");
      if (tok->GetEntriesFast() > 1) sscanf(((TObjString*) tok->At(1))->GetString().Data(), "%u", &id);
      delete tok;
    }
    delete lines;
    return id;
  }

  void tt_check_picks()
  {
    for (const TtPick &p : tt_picks)
    {
      const UInt_t on = tt_top(p.fResult[1]), off = tt_top(p.fResult[0]);
      tt_check(on == p.fLens->GetSaturnID(),
               TString::Format("rnr_text: pick at %-12s (%d, %d): as renderables lens %u, the old way %u, expected %u",
                               p.fName.Data(), p.fX, p.fY, on, off, p.fLens->GetSaturnID()));
    }
  }

  // The bounding box of the pixels darker than half, from a picture's rows bottom up.
  bool tt_dark_box(const TString& file, Int_t* box, Int_t& w, Int_t& h)
  {
    std::vector<UChar_t> rgb;
    if ( ! tt_read(file, w, h, rgb)) return false;
    box[0] = box[1] = 1 << 20;
    box[2] = box[3] = -1;
    for (Int_t y = 0; y < h; ++y)
    {
      for (Int_t x = 0; x < w; ++x)
      {
        const UChar_t *p = &rgb[3 * ((size_t) y * w + x)];
        if (p[0] + p[1] + p[2] >= 3 * 128) continue;
        box[0] = std::min(box[0], x);
        box[1] = std::min(box[1], y);
        box[2] = std::max(box[2], x);
        box[3] = std::max(box[3], y);
      }
    }
    return box[2] >= 0;
  }

  void tt_check_pov()
  {
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", tt_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    Int_t g[4], p[4], w, h, wp, hp;
    if (gSystem->Exec(cmd) != 0 || ! tt_dark_box(tt_pov_dir + "/scene_gl.tga", g, w, h) ||
        ! tt_dark_box(tt_pov_dir + "/scene_pov.tga", p, wp, hp) || w != wp || h != hp)
    {
      tt_check(false, "rnr_text: POV-Ray's picture not made, or no text in it; see " + tt_pov_dir + "/povray.log");
      return;
    }
    Int_t d = 0;
    for (int i = 0; i < 4; ++i) d = std::max(d, std::abs(g[i] - p[i]));
    tt_check(d <= 2, TString::Format("rnr_text: POV-Ray's text box (%d, %d)-(%d, %d) against GL's (%d, %d)-(%d, %d): "
                                     "%d px apart (2 at most)", p[0], p[1], p[2], p[3], g[0], g[1], g[2], g[3], d));
  }

  // Census counts per render, in the labels' scene with the renderables on: the text taken, the widget old, no
  // primitive of the labels' old way.
  struct TtCount { const char *fGlass, *fWhat; Int_t fPerRender; };
  const std::vector<TtCount> tt_census = {
    { "Text", "draws", 1 }, { "Text", "taken", 1 }, { "Text", "old", 0 },
    { "ScreenText", "draws", 1 }, { "ScreenText", "taken", 1 },
    { "TimeScreenText", "draws", 1 }, { "TimeScreenText", "taken", 1 },
    { "WGlButton", "draws", 1 }, { "WGlButton", "without", 1 },
    { "Sphere", "other-prims", 0 }, { "ZNode", "other-prims", 0 }, { "", "fallback", 0 }
  };

  void tt_check_census(const TtShot& s)
  {
    const ULong64_t n = s.fCensusRenders;
    for (size_t i = 0; i < tt_census.size(); ++i)
    {
      const TtCount &c = tt_census[i];
      const ULong64_t got = RnrCensus(c.fGlass, c.fWhat) - s.fCensusBefore[i];
      tt_check(n > 0 && got == n * c.fPerRender,
               TString::Format("rnr_text: census %-14s %-12s %5llu in %llu renders, expected %d a render",
                               c.fGlass[0] ? c.fGlass : "(all)", c.fWhat, (unsigned long long) got,
                               (unsigned long long) n, c.fPerRender));
    }
  }

  // Checks that only the producer's thread wrote the caches, and that the run's directory holds a table per atlas.
  void tt_check_cache()
  {
    Long64_t producer = 0, other = 0;
    const auto atlases = tt_atlases();
    for (const auto &v : atlases)
    {
      if (v.size() < 10) continue;
      producer += v[7].Atoll();
      other    += v[8].Atoll();
    }
    Int_t tables = 0;
    if (void *dir = gSystem->OpenDirectory(tt_out + "/sdf"))
    {
      while (const char *f = gSystem->GetDirEntry(dir)) tables += TString(f).EndsWith(".txt");
      gSystem->FreeDirectory(dir);
    }
    tt_check(atlases.size() > 0 && producer > 0 && other == 0 && tables == (Int_t) atlases.size(),
             TString::Format("rnr_text: %zu atlases' caches written %lld times on the producer's thread, %lld on "
                             "others, %d tables", atlases.size(), producer, other, tables));
  }

  void tt_finish()
  {
    tt_check_probes();
    tt_check_cache();
    tt_check_ink();
    tt_check_pairs();
    tt_check_picks();
    for (const TString &l : tt_lines) printf("%s\n", l.Data());
    if ( ! tt_pov_dir.IsNull()) tt_check_pov();
    if ( ! tt_pov_dir.IsNull()) printf("%s\n", tt_lines.back().Data());
    printf("rnr_text: %s\n", tt_failed ? "FAILED" : "all passed");
    if ( ! tt_keep) gSystem->Exec(GForm("rm -rf '%s'", tt_out.Data()));
    Gled::CoreTaskFinished("rnr_text.C", tt_failed > 0 ? 1 : 0);
  }

  // The window pixel of a point, y down, as the pupil's perspective camera of tt_cam shows it.
  void tt_pixel(const ZPoint& at, Int_t& x, Int_t& y, Double_t fov)
  {
    ZTrans t = tt_cam->RefTrans();
    t.Invert();
    ZPoint c = at;
    t.MultiplyIP(c);
    const Double_t ty = std::tan(0.5 * fov * TMath::DegToRad()), tx = ty * tt_w / tt_h;
    x = std::lround(tt_w / 2 * (1 - c.y / c.x / tx));
    y = std::lround(tt_h / 2 * (1 - c.z / c.x / ty));
  }
}

void rnr_text_tick()
{
  // Per shot: its setup and switches in one tick, the dump in the next, then waiting for the picture. Then the picks,
  // two runs each, and the analysis.
  static int       k = 0, shot = -1, pick = 0, run = 0, n_wait = 0, n_warm = 0, n_same = 0, n_idle = 0;
  static long      warm_size = 0;
  static ULong64_t done = 0, pov_before = 0, census_at = 0, fresh_at[2] = {};
  if (k == 9) return;
  if (k == 0)
  {
    g_pupil->SetCameraBase(tt_cam);
    g_pupil->EmitCameraHomeRay();
    UseRenderables(true);
    k = 1;
    return;
  }
  if (k == 1)
  {
    // The window's size settles in a few dumps.
    long n = 0;
    if (n_warm > 0)
    {
      FileStat_t st;
      if (gSystem->GetPathInfo(tt_file("warm.tga"), st) == 0) n = st.fSize;
      gSystem->Unlink(tt_file("warm.tga"));
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(tt_file("warm"), 1, false, false);
      return;
    }
    printf("rnr_text: the pupil's size has settled; taking %zu pictures.\n", tt_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    if (shot >= 0)
    {
      TtShot &s = tt_shots[shot];
      // Waits at most 30 ticks for the picture, and for the POV-Ray file of a POV-Ray shot.
      if ((gSystem->AccessPathName(tt_file(s.fName) + ".tga") || (s.bPov && SetRnrPov(0) == pov_before)) &&
          n_wait++ < 30)
        return;
      n_wait = 0;
      if (s.bCensus)
      {
        s.fCensusRenders = RnrCensus("", "renders") - census_at;
        tt_check_census(s);
        SetRnrCensus(false);
      }
      if (s.bFresh)
        tt_check(s.fFresh[0] > 0 && s.fFresh[1] > 0,
                 TString::Format("rnr_text: %s drawn the old way in %llu renders while its glyphs were made, "
                                 "then as fields in %llu, with no render asked for by the macro", s.fWhat.Data(),
                                 (unsigned long long) s.fFresh[0], (unsigned long long) s.fFresh[1]));
      if (s.bSheet && tt_keep) tt_png(s.fName);
    }
    if (++shot >= (int) tt_shots.size())
    {
      k = 5;
      return;
    }
    TtShot &s = tt_shots[shot];
    if (s.bFresh)
    {
      SetRnrCensus(true);
      fresh_at[0] = RnrCensus("Text", "declined");
      fresh_at[1] = RnrCensus("Text", "taken");
    }
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    UseInstancing(s.bInstancing);
    k = s.bFresh ? 6 : 3;
    return;
  }
  if (k == 6)
  {
    // Waits until the producer has no glyph left to make and a render drew the new string as fields. The macro asks
    // for no render here: the producer's notice brings it.
    TtShot &s = tt_shots[shot];
    const ULong64_t taken = RnrCensus("Text", "taken") - fresh_at[1];
    if ((taken == 0 || tt_waiting() > 0) && n_wait++ < 120) return;
    n_wait = 0;
    s.fFresh[0] = RnrCensus("Text", "declined") - fresh_at[0];
    s.fFresh[1] = taken;
    SetRnrCensus(false);
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over. Waits until the producer had no glyph left to make at two ticks running;
    // the producer's notice redraws the pupil.
    TtShot &s = tt_shots[shot];
    n_idle = tt_waiting() == 0 ? n_idle + 1 : 0;
    if (n_idle < 2 && n_wait++ < 240) return;
    if (n_idle < 2) tt_check(false, "rnr_text: glyphs still waiting for the producer before " + s.fName);
    n_wait = 0;
    n_idle = 0;
    if (s.bCensus)
    {
      SetRnrCensus(true);
      k = 4;
      return;
    }
    if (s.bPov)
    {
      gSystem->mkdir(tt_pov_dir, true);
      pov_before = SetRnrPov(tt_pov_dir + "/scene.pov");
    }
    g_pupil->EmitDumpImageRay(tt_file(s.fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    // The census from a render on: the counts before, then the dump's render among those counted.
    TtShot &s = tt_shots[shot];
    if (RnrCensus("", "renders") == 0 && n_wait++ < 30)
    {
      g_pupil->EmitRedrawRay();
      return;
    }
    n_wait = 0;
    s.fCensusBefore.clear();
    for (const TtCount &c : tt_census) s.fCensusBefore.push_back(RnrCensus(c.fGlass, c.fWhat));
    census_at = RnrCensus("", "renders");
    g_pupil->EmitDumpImageRay(tt_file(s.fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 5)
  {
    // The picks in the labels' scene: the old way, then as renderables.
    static bool pending = false;
    if (pending)
    {
      if (RequestPick(-1, 0, 1, false) == done && n_wait++ < 100)
      {
        g_pupil->EmitRedrawRay();
        return;
      }
      n_wait  = 0;
      pending = false;
      tt_picks[pick].fResult[run] = PickResult();
      if (++run == 2)
      {
        run = 0;
        ++pick;
      }
    }
    if (pick == 0 && run == 0 && ! pending)
    {
      tt_show(tt_labels);
      UseInstancing(true);
    }
    if (pick >= (int) tt_picks.size())
    {
      UseRenderables(true);
      if ( ! tt_pov_dir.IsNull()) gSystem->Exec(GForm("cp '%s.tga' '%s/scene_gl.tga'", tt_file("pov").Data(),
                                                       tt_pov_dir.Data()));
      tt_finish();
      k = 9;
      return;
    }
    const TtPick &p = tt_picks[pick];
    UseRenderables(run == 1);
    done    = RequestPick(p.fX, p.fY, 1, false);
    pending = true;
    g_pupil->EmitRedrawRay();
  }
}

// keep_dir keeps the pictures there, the sheets also as PNG; only is unused, there to keep rnr_box.C's arguments;
// pov_dir, when given, gets the world text's scene for POV-Ray, which renders it there to be compared with GL.
void rnr_text(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_text.C");
  tt_keep    = keep_dir && keep_dir[0];
  tt_out     = tt_keep ? TString(keep_dir) : TString(GForm("%s/rnr_text_%d", gSystem->TempDirectory(),
                                                           gSystem->GetPid()));
  tt_pov_dir = pov_dir ? pov_dir : "";
  tt_font    = GForm("%s/fonts/texgyreheros-regular.otf", gSystem->Getenv("ROOTSYS"));
  gSystem->mkdir(tt_out, true);
  // Gives the run an empty cache before the first atlas reads it, so that this run's producer makes every glyph.
  gSystem->Exec(GForm("rm -rf '%s/sdf'", tt_out.Data()));
  gSystem->Setenv("GLED_SDF_CACHE", tt_out + "/sdf");

  tt_scene = new Scene("RnrText");
  g_queen->CheckIn(tt_scene);
  g_queen->Add(tt_scene);
  g_scene = tt_scene;
  Lamp *sun = tt_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetPos(-50, -60, 80);
  tt_scene->Add(sun);
  tt_scene->GetGlobLamps()->Add(sun);
  tt_cam = tt_lens<ZNode>("Cam");
  tt_scene->Add(tt_cam);
  tt_cam->SetPos(0, -12, 2);
  tt_cam->SetRotByDegrees(90, -8, 0);

  //----------------------------------------------------------------------------
  // The sheets: Text under the pixel camera of a ZGlPerspective, unlit, black on white
  //----------------------------------------------------------------------------

  ZGlPerspective *ortho = tt_lens<ZGlPerspective>("PixelCamera");
  ortho->SetViewMode(ZGlPerspective::VM_OrthoPixel);
  ortho->SetOrthoNear(-10);
  ortho->SetOrthoFar(10);
  tt_pixels = tt_node(tt_scene, "Pixels", ortho);
  ZGlLightModel *unlit = tt_lens<ZGlLightModel>("Unlit");
  unlit->SetLightModelOp(ZRnrModBase::O_Off);
  ZNode *sheets = tt_node(tt_pixels, "Sheets", unlit);
  tt_pixels = sheets;
  const std::vector<Int_t> all = { M_FTGL, M_OnePixel, M_TwoByTwo, M_ZText };
  for (Float_t a : { 0.0f, 17.0f })
  {
    const char *deg = a == 0 ? "00" : "17";
    tt_sheet(GForm("small_%s", deg), { 10, 12, 14, 18, 24 }, all, "Hamburgefonstiv AVToWa 0.5rps", a, 110, 1.6,
             tt_font, true);
    tt_sheet(GForm("medium_%s", deg), { 48, 96 }, all, "AVToWa 0.5rps", a, 110, 1.2, tt_font, true);
    tt_sheet(GForm("large_%s", deg), { 192 }, all, a == 0 ? "Wg%k AVTo" : "Wg%k", a, 110, 1.12);
    tt_sheet(GForm("huge_a_%s", deg), { 384 }, { M_FTGL, M_OnePixel }, a == 0 ? "Wg%k" : "Wg", a, 30, 1.12);
    tt_sheet(GForm("huge_b_%s", deg), { 384 }, { M_ZText, M_TwoByTwo }, a == 0 ? "Wg%k" : "Wg", a, 30, 1.12);
  }
  tt_sheet("utf8_00", { 14, 24, 48 }, all, tt_utf8, 0, 110, 1.4);
  // A string of glyphs not made yet, shown after the sheets. It is hidden from the start, so that no render before its
  // shot asks for its glyphs.
  tt_fresh = tt_node(tt_pixels, "fresh");
  tt_fresh->SetRnrElements(false);
  tt_groups.push_back(tt_fresh);
  {
    Double_t s;
    tt_text(tt_fresh, "Fresh text", tt_fresh_text, 48, 48, M_OnePixel, 110, tt_h - 200, 0, s);
  }
  // Latin Extended-A, hidden from the start as the fresh string is. It leaves out Č, č, Š, š, Ž and ž, which are in the
  // starter set, and ĸ, ŉ, Ŧ and ŧ, which Heros lacks.
  for (UInt_t c = 0x100; c <= 0x17F; ++c)
  {
    if (c == 0x10C || c == 0x10D || c == 0x160 || c == 0x161 || c == 0x17D || c == 0x17E || c == 0x138 || c == 0x149 ||
        c == 0x166 || c == 0x167)
      continue;
    tt_grown_text += (char) (0xC0 | (c >> 6));
    tt_grown_text += (char) (0x80 | (c & 0x3F));
  }
  tt_grown = tt_sheet("grown_00", { 18 }, { M_OnePixel }, tt_grown_text, 0, 30, 1.6);
  tt_grown->SetRnrElements(false);

  //----------------------------------------------------------------------------
  // Billboards: world text in perspective, facing the camera, oblique and grazing, a column per mode
  //----------------------------------------------------------------------------

  ZNode *boards = tt_node(tt_scene, "Billboards", unlit);
  tt_groups.push_back(boards);
  const Double_t fov = 60, focal = 0.5 * tt_h / std::tan(0.5 * fov * TMath::DegToRad());
  struct Board { const char *fName, *fText; Float_t fTurn; Int_t fEm; Double_t fZ; };
  const Board bb[] = { { "facing", "facing Hamburg", 0, 24, 3.2 }, { "oblique", "Wg%k", 60, 96, 0.6 },
                       { "grazing", "grazing Wg", 75, 40, -2.4 } };
  for (const Board &b : bb)
  {
    for (Int_t m = 0; m < M_N; ++m)
    {
      // 12 units before the camera, an em of fEm pixels, turned about the vertical by fTurn from its line of sight: a
      // node turned and in it the Text stood up, its front to the camera.
      const Double_t x = -6.6 + 3.9 * m;
      ZNode *turn = tt_node(boards, GForm("Board %s %s", b.fName, tt_modes[m]));
      turn->SetPos(x, 0, b.fZ);
      turn->SetRotByDegrees(b.fTurn - std::atan2(x, 12) * TMath::RadToDeg(), 0, 0);
      Double_t s;
      Text *t = tt_text(turn, GForm("Board text %s %s", b.fName, tt_modes[m]), GForm("%s %s", tt_modes[m], b.fText), 1,
                        24, m, 0, 0, 0, s);
      const Int_t h_box = (Int_t) (tt_ascent(24, tt_font) + tt_descent(24, tt_font));
      const Double_t world = b.fEm * 12 / focal * h_box / 24;
      t->SetScales(world, world, world);
      t->SetRotByDegrees(0, 0, 90);
    }
  }

  //----------------------------------------------------------------------------
  // The labels' scene: name labels, a world Text, a ScreenText, a TimeScreenText, a button left to the old way
  //----------------------------------------------------------------------------

  tt_labels = tt_node(tt_scene, "LabelScene");
  tt_groups.push_back(tt_labels);
  ZRlNodeMarkup *markup = tt_lens<ZRlNodeMarkup>("Markup");
  markup->SetNodeMarkupOp(ZRnrModBase::O_On);
  markup->SetRnrNames(true);
  markup->SetRnrTiles(true);
  markup->SetRnrFrames(true);
  // Without a name, so without a label of its own.
  ZNode *marked = tt_node(tt_labels, "", markup);
  for (int i = 0; i < 3; ++i)
  {
    Sphere *s = tt_lens<Sphere>(GForm("Sphere %d", i));
    s->SetRadius(0.6);
    s->SetLOD(16);
    s->SetColor(0.6, 0.8, 0.4);
    s->SetPos(-4 + 3 * i, 2, -1 + 0.8 * i);
    marked->Add(s);
  }
  tt_label_node = tt_node(marked, "Label alone\nin two lines");
  tt_label_node->SetPos(3.5, 0, 1.2);
  tt_world_text = tt_lens<Text>("World text");
  tt_world_text->SetText("World text");
  tt_world_text->SetFGCol(0.1, 0.1, 0.1);
  tt_world_text->SetBGCol(1, 0.9, 0.5);
  tt_world_text->SetPos(-2, -1, -2.2);
  tt_world_text->SetRotByDegrees(0, 0, 90);
  tt_world_text->SetUseScale(true);
  tt_world_text->SetScales(0.8, 0.8, 0.8);
  tt_labels->Add(tt_world_text);
  tt_screen_text = tt_lens<ScreenText>("Screen text");
  tt_screen_text->SetText("ScreenText from the left, row 1, ž");
  tt_screen_text->SetX(20);
  tt_screen_text->SetY(1);
  tt_labels->Add(tt_screen_text);
  TimeScreenText *tst = tt_lens<TimeScreenText>("Time text");
  tst->SetText("TimeScreenText from the right, row -1");
  tst->SetX(-20);
  tst->SetY(-1);
  tt_labels->Add(tst);
  WGlButton *button = tt_lens<WGlButton>("Button");
  button->SetPos(4, 0, -2.2);
  tt_labels->Add(button);

  //----------------------------------------------------------------------------
  // POV-Ray's scene: a world Text alone
  //----------------------------------------------------------------------------

  tt_pov = tt_node(tt_scene, "PovScene", unlit);
  tt_groups.push_back(tt_pov);
  // The POV-Ray text is in arial, as POV-Ray 3.7 reads TrueType outlines only and TeX Gyre Heros has CFF outlines.
  ZRlFont *pov_font = tt_lens<ZRlFont>("Pov font");
  pov_font->SetFontFile(GForm("%s/fonts/arial.ttf", gSystem->Getenv("ROOTSYS")));
  Text *pt = tt_lens<Text>("Pov text");
  pt->SetFont(pov_font);
  pt->SetText("POV-Ray AVToWa");
  pt->SetFGCol(0, 0, 0);
  pt->SetBackPoly(false);
  pt->SetFramePoly(false);
  pt->SetPos(0, 0, 0);
  pt->SetRotByDegrees(0, 0, 90);
  pt->SetUseScale(true);
  pt->SetScales(2, 2, 2);
  tt_pov->Add(pt);

  //----------------------------------------------------------------------------
  // The shots
  //----------------------------------------------------------------------------

  for (ZNode *g : tt_groups)
  {
    if (g == tt_labels || g == tt_pov || g == tt_fresh || g == tt_grown) continue;
    TtShot s;
    s.fName  = g->GetName();
    s.fSetup = [g]() { tt_show(g); };
    s.bSheet = true;
    tt_shots.push_back(s);
  }
  // Billboards' group is named Billboards; its picture is a sheet too.
  auto shot = [](const char* name, ZNode* g, bool rnr, bool inst, bool census = false, bool pov = false)
  {
    TtShot s;
    s.fName        = name;
    s.fSetup       = [g]() { tt_show(g); };
    s.bRenderables = rnr;
    s.bInstancing  = inst;
    s.bCensus      = census;
    s.bPov         = pov;
    s.bSheet       = true;
    tt_shots.push_back(s);
  };
  shot("fresh", tt_fresh, true, true);
  tt_shots.back().bFresh = true;
  tt_shots.back().fWhat  = TString::Format("\"%s\"", tt_fresh_text);
  // The sheets shown before this shot drew only glyphs of the starter set.
  tt_shots.back().fSetup = []()
  {
    tt_starter_pages = tt_pages(tt_font);
    tt_check(tt_starter_pages == std::vector<Int_t>{ 1024 },
             TString::Format("rnr_text: Heros's pages after the starter set: %s rows (one page of 1024 expected)",
                             tt_rows_text(tt_starter_pages).Data()));
    tt_show(tt_fresh);
  };
  shot("labels_off", tt_labels, false, true);
  shot("labels_on", tt_labels, true, true, true);
  shot("labels_noinstancing", tt_labels, true, false);
  if ( ! tt_pov_dir.IsNull()) shot("pov", tt_pov, true, true, false, true);
  ZNode *small = 0;
  for (ZNode *g : tt_groups) if (TString(g->GetName()) == "small_00") small = g;
  shot("small_00_again", small, true, true);
  // Latin Extended-A grows Heros's page. Then small_00, whose glyphs were placed before the page grew, is taken again
  // and its rows are checked in that picture too.
  shot("grown_00", tt_grown, true, true);
  tt_shots.back().bFresh = true;
  tt_shots.back().fWhat  = "Latin Extended-A";
  tt_shots.back().fSetup = []()
  {
    tt_pages_before = tt_pages(tt_font);
    tt_show(tt_grown);
  };
  shot("small_00_grown", small, true, true);
  tt_shots.back().fSetup = [small]()
  {
    const std::vector<Int_t> after = tt_pages(tt_font);
    tt_check(after.size() == 1 && tt_pages_before.size() == 1 && after[0] > tt_pages_before[0],
             TString::Format("rnr_text: Heros's pages after Latin Extended-A: %s rows, before it %s (one page, grown)",
                             tt_rows_text(after).Data(), tt_rows_text(tt_pages_before).Data()));
    tt_show(small);
  };
  for (size_t i = 0, n = tt_rows.size(); i < n; ++i)
  {
    if (tt_rows[i].fSheet != "small_00") continue;
    TtRow r = tt_rows[i];
    r.fSheet = "small_00_grown";
    tt_rows.push_back(r);
  }

  // The picks: the label alone at its node's origin, the ScreenText at its first glyphs, the world Text above its pen.
  {
    TtPick p;
    p.fName = "label";
    p.fLens = tt_label_node;
    tt_pixel(ZPoint(3.5, 0, 1.2), p.fX, p.fY, fov);
    tt_picks.push_back(p);
    const Double_t asc = tt_ascent(16, tt_font), scale = 16 / asc, h_box = asc + tt_descent(16, tt_font);
    p.fName = "ScreenText";
    p.fLens = tt_screen_text;
    p.fX    = 26;
    p.fY    = tt_h - std::lround(tt_h - (h_box + asc) * scale) - std::lround(0.3 * asc * scale);
    tt_picks.push_back(p);
    p.fName = "world Text";
    p.fLens = tt_world_text;
    tt_pixel(ZPoint(-2, -1, -2.2 + 0.25), p.fX, p.fY, fov);
    tt_picks.push_back(p);
  }

  eye(true, false);
  g_pupil->SetWidth(tt_w);
  g_pupil->SetHeight(tt_h);
  g_pupil->SetClearColor(1, 1, 1, 1);
  g_pupil->SetZFov(fov);
  // POV-Ray draws no lines: back faces filled, as rnr_pov.C has them.
  g_pupil->SetBackMode(GL_FILL);
  TTimer *t = new TTimer("rnr_text_tick()", 500, kTRUE);
  t->TurnOn();
}
