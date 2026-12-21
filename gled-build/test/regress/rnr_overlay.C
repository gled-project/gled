// The pupil's overlay in a target of its own, with its widgets, the crawler's HUD and the fake overlay as renderables:
// window reads and dumps, a comparison with a run the other way, picks, and pointer events. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"
#include "xr_tools.C"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the test hooks of window reads and picks, and their results.
namespace gled
{
  ULong64_t RequestWindowRead(const char* file);
  TString   WindowReadResult();
  ULong64_t RequestPick(Int_t x, Int_t y, Int_t n, Bool_t list);
  TString   PickResult();
}

namespace
{
  // A shot: its setup, the settling reads, a read of the window, a dump, and a read of the window after the dump.
  // A recorded shot is compared without a check. fRead is the result of the window read.
  struct OvShot
  {
    TString               fName;
    std::function<void()> fSetup;
    TString               fNoText;  // The shot without text of a text shot.
    bool                  bRecord = false;
    TString               fRead;
  };

  // A pick at a window pixel, y down, that must find the lens innermost, with user data or without, or nothing for a
  // lens of 0. It picks fN times, and for more than one the time of a pick is recorded.
  struct OvPick
  {
    TString  fShot, fWhat;
    Int_t    fX, fY;
    ZGlass  *fLens;
    bool     bUserData;
    Int_t    fN;
    TString  fResult;
  };

  const int ov_w = 640, ov_h = 480;
  // The premultiplied blend's rounding against blending in place, in levels.
  const int ov_tol = 2;

  std::vector<OvShot> ov_shots;
  std::vector<OvPick> ov_picks;
  TString             ov_dir, ov_other, ov_helper;
  bool                ov_keep = false, ov_pointer = true, ov_on = true, ov_renderables = true;
  Scene              *ov_scene = 0;
  ZNode              *ov_cam   = 0;
  int                 ov_failed = 0;

  // The lenses the pointer events act on.
  WGlButton     *ov_start = 0, *ov_next = 0;
  WGlValuator   *ov_gauge = 0;
  WGlDirectory  *ov_dir_w = 0;
  Sphere        *ov_gauged = 0;
  WGlFrameStyle *ov_styles[5] = { 0, 0, 0, 0, 0 };
  Scene         *ov_metagui_ovl = 0;
  ZList         *ov_tringula_ovl = 0;
  Crawler       *ov_crawler = 0;
  PupilInfo     *ov_second = 0;
  // What the pointer's steps found: the hover, the clicks and the drag, then the throttle's desire before the crawler's
  // steps and the desires after a push on the throttle, a push on the wheel and a drag along the throttle.
  Int_t          ov_first[3] = { 0, 0, 0 };
  Double_t       ov_radius[2] = { 0, 0 };
  Double_t       ov_desire[4] = { 0, 0, 0, 0 };

  template<class T> T* ov_lens(const char* name, const char* title = 0)
  {
    T *x = new T(name, title);
    g_queen->CheckIn(x);
    return x;
  }

  void ov_check(bool pass, const TString& what)
  {
    if ( ! pass) ++ov_failed;
    printf("rnr_overlay: %s  %s\n", what.Data(), pass ? "ok" : "FAILED");
  }

  void ov_note(const TString& what) { printf("rnr_overlay: %s\n", what.Data()); }

  TString ov_file(const TString& dir, const TString& name, const char* what)
  {
    return dir + "/ov_" + name + "_" + what;
  }

  // Pupil::dump_image writes an 18-byte header and BGR rows from the bottom.
  struct OvPic
  {
    int w = 0, h = 0;
    std::vector<UChar_t> p;
    bool Read(const TString& f)
    {
      FILE *fp = fopen(f, "rb");
      if ( ! fp) return false;
      UChar_t hd[18];
      bool ok = fread(hd, 1, 18, fp) == 18 && hd[2] == 2 && hd[16] == 24;
      if (ok)
      {
        w = hd[12] | (hd[13] << 8);
        h = hd[14] | (hd[15] << 8);
        p.resize((size_t) w * h * 3);
        ok = fread(p.data(), 1, p.size(), fp) == p.size();
      }
      fclose(fp);
      return ok;
    }
    // Returns the largest channel difference at pixel i.
    int Diff(const OvPic& o, size_t i) const
    {
      int d = 0;
      for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) p[3*i + c] - (int) o.p[3*i + c]));
      return d;
    }
    // Gives the pixel at (x, y), y down, as red, green and blue.
    void At(int x, int y, int* rgb) const
    {
      const size_t i = 3 * ((size_t) (h - 1 - y) * w + x);
      rgb[0] = p[i + 2]; rgb[1] = p[i + 1]; rgb[2] = p[i];
    }
    bool Same(const OvPic& o) const { return w == o.w && h == o.h && ! p.empty(); }
  };

  // Marks the pixels where a differs from a0 or b from b0. a and b are a shot of this run and of the other run, and a0
  // and b0 the shot that they change.
  std::vector<char> ov_mask(const OvPic& a, const OvPic& a0, const OvPic& b, const OvPic& b0)
  {
    std::vector<char> m((size_t) a.w * a.h, 0);
    for (size_t i = 0; i < m.size(); ++i) m[i] = a.Diff(a0, i) > 0 || b.Diff(b0, i) > 0;
    return m;
  }

  const OvShot* ov_find(const TString& name)
  {
    for (const OvShot &s : ov_shots) if (s.fName == name) return &s;
    return 0;
  }

  // Compares a shot's window with the other way's inside the overlay's pixels, and checks it against its kind. The
  // pixels where the scenes alone of the two ways differ are left out: the other way draws the scene the old way.
  void ov_compare(const OvShot& s)
  {
    OvPic a, a0, b, b0;
    if ( ! a.Read(ov_file(ov_dir, s.fName, "win.tga")) || ! a0.Read(ov_file(ov_dir, "scene", "win.tga")) ||
         ! b.Read(ov_file(ov_other, s.fName, "win.tga")) || ! b0.Read(ov_file(ov_other, "scene", "win.tga")) ||
         ! a.Same(a0) || ! a.Same(b) || ! a.Same(b0))
    {
      ov_check(false, GForm("%-16s the windows of both ways and of the scene alone", s.fName.Data()));
      return;
    }
    const std::vector<char> m = ov_mask(a, a0, b, b0);
    long n_mask = 0, n_scene = 0, n_diff = 0, n_over = 0, n_out = 0;
    int  dmax = 0;
    // Marks a text shot's text: the pixels that differ from its shot without text, in this way or the other.
    std::vector<char> text;
    if (s.fNoText.Length())
    {
      OvPic t, u;
      if (t.Read(ov_file(ov_dir, s.fNoText, "win.tga")) && u.Read(ov_file(ov_other, s.fNoText, "win.tga")) &&
          t.Same(a) && u.Same(a))
        text = ov_mask(a, t, b, u);
    }
    for (size_t i = 0; i < m.size(); ++i)
    {
      if ( ! m[i]) continue;
      if (a0.Diff(b0, i) > 0)
      {
        ++n_scene;
        continue;
      }
      ++n_mask;
      const int d = a.Diff(b, i);
      if (d == 0) continue;
      ++n_diff;
      dmax = std::max(dmax, d);
      if (d > ov_tol)
      {
        ++n_over;
        if (text.empty() || ! text[i]) ++n_out;
      }
    }
    const TString what = GForm("%-16s %ld overlay pixels (%ld more over the scenes' differences), %ld differ from the "
                               "other way's, by up to %d levels; %ld by more than %d", s.fName.Data(), n_mask, n_scene,
                               n_diff, dmax, n_over, ov_tol);
    if (s.bRecord)
      ov_note(what + "; recorded");
    else if (s.fNoText.Length())
      ov_check(n_mask > 0 && ! text.empty() && n_out == 0, what + GForm(", %ld of them not on the text", n_out));
    else
      ov_check(n_mask > 0 && n_over == 0, what);
  }

  // Checks that the window reads before and after the dump are equal, and through the targets that the dump equals the
  // window except for a fake overlay it left out. Without the targets it records the difference of the two.
  void ov_compare_window(const OvShot& s, bool fake_left_out)
  {
    OvPic w, d, w2;
    if ( ! w.Read(ov_file(ov_dir, s.fName, "win.tga")) || ! d.Read(ov_file(ov_dir, s.fName, "dump.tga")) ||
         ! w2.Read(ov_file(ov_dir, s.fName, "after.tga")) || ! w.Same(d) || ! w.Same(w2))
    {
      ov_check(false, GForm("%-16s the window reads and the dump", s.fName.Data()));
      return;
    }
    long n_wd = 0, n_ww = 0;
    int  m_wd = 0;
    for (size_t i = 0; i < (size_t) w.w * w.h; ++i)
    {
      const int dd = w.Diff(d, i);
      if (dd > 0) ++n_wd;
      m_wd = std::max(m_wd, dd);
      if (w.Diff(w2, i) > 0) ++n_ww;
    }
    ov_check(n_ww == 0, GForm("%-16s the window after the dump == before it: %ld pixels differ", s.fName.Data(),
                              n_ww));
    const TString what = GForm("%-16s the window - the dump: %ld pixels differ, by up to %d levels", s.fName.Data(),
                               n_wd, m_wd);
    if ( ! ov_on)
      ov_note(what + "; recorded");
    else if ( ! fake_left_out)
      ov_check(n_wd == 0, what);
    else
      ov_check(n_wd > 0, what + ", the fake overlay the dump leaves out");
  }

  // Returns whether a pick result's nearest hit has p.fLens innermost, with user data when p.bUserData asks for it, or
  // whether it found nothing for a lens of 0.
  bool ov_pick_ok(const OvPick& p)
  {
    TObjArray *lines = p.fResult.Tokenize("\n");
    bool ok = false;
    if ( ! p.fLens)
    {
      ok = lines->GetEntriesFast() == 1;
    }
    else if (lines->GetEntriesFast() > 1)
    {
      TObjArray *e = ((TObjString*) lines->At(1))->GetString().Tokenize(" ");
      if (e->GetEntriesFast() > 1)
      {
        unsigned id = 0;
        long     ud = 0;
        if (sscanf(((TObjString*) e->At(1))->GetString().Data(), "%u:%ld", &id, &ud) == 2)
          ok = id == p.fLens->GetSaturnID() && (ud != 0) == p.bUserData;
      }
      delete e;
    }
    delete lines;
    return ok;
  }

  // Reads the n numbers after name in a window read's result; false without them.
  bool ov_read_values(const TString& read, const char* name, int n, long* v)
  {
    const Ssiz_t i = read.Index(TString(" ") + name + " ");
    if (i < 0) return false;
    const char *c = read.Data() + i + strlen(name) + 2;
    for (int k = 0; k < n; ++k)
    {
      char *e;
      v[k] = strtol(c, &e, 10);
      if (e == c) return false;
      c = e;
    }
    return true;
  }

  // Checks a shot of an overlay: no two of its elements' boxes overlap, and through the targets the box of its items,
  // which the headset's panel takes, holds the overlay target's pixels with alpha.
  void ov_check_boxes(const OvShot& s)
  {
    long a[4], x[4], el, ov;
    if ( ! ov_read_values(s.fRead, "alpha", 4, a) || ! ov_read_values(s.fRead, "extents", 4, x) ||
         ! ov_read_values(s.fRead, "elements", 1, &el) || ! ov_read_values(s.fRead, "overlaps", 1, &ov))
    {
      ov_check(false, GForm("%-16s the window read's boxes: %s", s.fName.Data(), s.fRead.Data()));
      return;
    }
    const TString elements = GForm("%-16s %ld elements of the overlay, %ld pairs of them overlap", s.fName.Data(), el,
                                   ov);
    const TString pairs    = ov > 0 ? TString(": ") + s.fRead(s.fRead.Index("overlaps"), 1000) : TString();
    if (ov_renderables)
      ov_check(el > 0 && ov == 0, elements + pairs);
    else
      ov_note(elements + ", without renderables; recorded");
    const TString boxes = GForm("%-16s the overlay's extents (%ld %ld %ld %ld) hold its pixels with alpha (%ld %ld %ld "
                                "%ld)", s.fName.Data(), x[0], x[1], x[2], x[3], a[0], a[1], a[2], a[3]);
    if (ov_on && ov_renderables)
      ov_check(a[2] > a[0] && x[0] <= a[0] && x[1] <= a[1] && x[2] >= a[2] && x[3] >= a[3], boxes);
    else
      ov_note(boxes + "; recorded");
  }

  // Gives the value of a crawler's bar at window pixel (x, y), y down, from the fraction along the bar in the
  // true-aspect camera at the pixel's top left corner, where the pick samples it.
  Double_t ov_bar_value(const SDesireVarF& v, Int_t x, Int_t y, bool vertical)
  {
    const Double_t aspect = (Double_t) ov_w / ov_h;
    const Double_t X = 2.0 * x / ov_w * aspect - aspect, Y = 2.0 * (ov_h - y) / ov_h - 1;
    const Double_t f = vertical ? Y / 0.5 + 0.5 : X / -0.5 + 0.5;
    return v.GetMin() + std::min(std::max(f, 0.0), 1.0) * (v.GetMax() - v.GetMin());
  }

  int ov_analyse()
  {
    ov_note(GForm("the pupil draws its frames %s, %s renderables.", ov_on ? "through its targets" : "into its window",
                  ov_renderables ? "with" : "without"));
    for (const OvShot &s : ov_shots)
    {
      ov_compare_window(s, s.fName == "fake_window");
      if ( ! ov_other.IsNull() && s.fName != "scene") ov_compare(s);
      if (s.fName != "scene" && ! s.fName.BeginsWith("fake")) ov_check_boxes(s);
    }
    for (const OvPick &p : ov_picks)
    {
      TString first = p.fResult;
      first.ReplaceAll("\n", " | ");
      ov_check(ov_pick_ok(p), GForm("%-16s pick at (%d, %d) finds %s: %s", p.fShot.Data(), p.fX, p.fY, p.fWhat.Data(),
                                    first.Data()));
      Double_t secs = 0;
      if (p.fN > 1 && sscanf(p.fResult.Data(), "seconds %lf", &secs) == 1)
        ov_note(GForm("%-16s %d picks at (%d, %d), %s: %.3f ms a pick; recorded", p.fShot.Data(), p.fN, p.fX, p.fY,
                      p.fWhat.Data(), 1000 * secs / p.fN));
    }
    printf("rnr_overlay: %s\n", ov_failed ? "FAILED" : "all passed");
    return ov_failed;
  }

  void ov_clean()
  {
    if (ov_keep) return;
    for (const OvShot &s : ov_shots)
      for (const char *w : { "win.tga", "dump.tga", "after.tga" }) gSystem->Unlink(ov_file(ov_dir, s.fName, w));
    for (const char *w : { "hover0.tga", "hover1.tga", "hover2.tga" }) gSystem->Unlink(ov_file(ov_dir, "pointer", w));
    for (const char *p : { "first", "second" })
      for (const char *w : { "ref", "start", "next" }) gSystem->Unlink(ov_file(ov_dir, p, GForm("%s.tga", w)));
    gSystem->Unlink(ov_dir + "/ov_warm.tga");
    gSystem->Unlink(ov_dir);
  }

  //----------------------------------------------------------------------------
  // The overlays
  //----------------------------------------------------------------------------

  // Shows the overlay ovl alone, with the fake overlay's crosshair when cross and its view text when view. With
  // capture the dumps include the fake overlay.
  void ov_overlay(ZGlass* ovl, bool cross = false, bool view = false, bool capture = true)
  {
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetOverlay(ovl);
    g_pupil->SetCHSize(cross ? 0.03 : 0);
    g_pupil->SetMPSize(0);
    g_pupil->SetShowView(view);
    g_pupil->SetShowRPS(false);
    g_pupil->SetRnrFakeOverlayInCapture(capture);
  }

  // Makes the text of the frame styles white, with alpha 1 when on and 0 otherwise.
  void ov_text(bool on)
  {
    for (WGlFrameStyle *fs : ov_styles)
    {
      if ( ! fs) continue;
      GLensWriteHolder wlck(fs);
      fs->SetTextColor(1, 1, 1, on ? 1 : 0);
    }
  }

  // Builds metagui_test.C's overlay as a list of a lamp, lighting off, a fixed perspective, a directory with page
  // controls, two buttons and a valuator.
  Scene* ov_metagui()
  {
    Scene *ovl = ov_lens<Scene>("MetaguiOverlay");
    Lamp *lamp = ov_lens<Lamp>("Ovl Lamp");
    lamp->SetPos(0, -5, 10);
    lamp->SetScale(1);
    ovl->Add(lamp);
    ovl->GetGlobLamps()->Add(lamp);
    ZGlLightModel *lm = ov_lens<ZGlLightModel>("LightOff");
    lm->SetLightModelOp(ZRnrModBase::O_Off);
    ovl->Add(lm);
    ZGlPerspective *pp = ov_lens<ZGlPerspective>("Perspective");
    pp->StandardFixed();
    ovl->Add(pp);
    WGlFrameStyle *dfs = ov_lens<WGlFrameStyle>("Dir Frame Style");
    ovl->Add(dfs);
    ov_styles[0] = dfs;

    ZList *contents = ov_lens<ZList>("Contents");
    g_queen->Add(contents);
    // Entry 03's name is longer than its box, and fades out towards the box's end.
    for (int i = 0; i < 20; ++i)
      contents->Add(ov_lens<ZNode>(GForm(i == 3 ? "Entry %02d, its name longer than its box" : "Entry %02d", i),
                                   GForm("title of entry %d", i)));
    ov_dir_w = ov_lens<WGlDirectory>("Gl Directory", "Bar");
    ovl->Add(ov_dir_w);
    ov_dir_w->SetContents(contents);
    ov_dir_w->StandardFixed();
    ov_dir_w->SetNx(2);
    ov_dir_w->SetNy(6);
    ov_dir_w->SetPageCtrlWidth(0.3);
    ov_dir_w->SetPageInfoWidth(0.5);

    WGlFrameStyle *bfs = ov_lens<WGlFrameStyle>("Butt Frame Style");
    bfs->SetHAlign(WGlFrameStyle::HA_Center);
    bfs->SetTextFadeW(1);
    bfs->SetTileColor(0.3, 0.5, 0.5, 0.6);
    bfs->SetBelowMColor(0.5, 0.7, 0.7, 0.8);
    ovl->Add(bfs);
    ov_styles[1] = bfs;

    ov_start = ov_lens<WGlButton>("Start");
    ov_start->SetPos(8.6, 1, 0);
    ov_start->SetDx(1.2);
    ovl->Add(ov_start);
    ov_next = ov_lens<WGlButton>("Next");
    ov_next->SetPos(8.6, 0.2, 0);
    ov_next->SetDx(1.2);
    ov_next->SetCbackAlpha(ov_dir_w);
    ov_next->SetCbackMethodName("Next");
    ovl->Add(ov_next);
    ov_gauged = ov_lens<Sphere>("Gauged");
    g_queen->Add(ov_gauged);
    ov_gauged->SetRadius(10);
    ov_gauge = ov_lens<WGlValuator>("Gauge");
    ov_gauge->SetPos(6.2, 0.2, 0);
    ov_gauge->SetDx(2.2);
    ov_gauge->SetMin(0); ov_gauge->SetMax(1000);
    ov_gauge->SetFormat("Radius: %.0f");
    ov_gauge->SetCbackAlpha(ov_gauged);
    ov_gauge->SetCbackMemberName("Radius");
    ovl->Add(ov_gauge);
    return ovl;
  }

  // Builds tringula.C's menu under a pixel camera, and the crawler's HUD under a true-aspect camera with blending.
  ZList* ov_tringula()
  {
    ZList *ovl = ov_lens<ZList>("TringulaOverlay");
    ZGlLightModel *off = ov_lens<ZGlLightModel>("LightsOff");
    off->SetLightModelOp(ZRnrModBase::O_Off);

    Scene *menu = ov_lens<Scene>("MenuScene");
    ovl->Add(menu);
    menu->MakeRnrModList();
    menu->AddRnrMod(off);
    ZGlPerspective *pp = ov_lens<ZGlPerspective>("Perspective - Ortho Pixel");
    pp->StandardPixel();
    menu->AddRnrMod(pp);
    WGlFrameStyle *bfs = ov_lens<WGlFrameStyle>("Menu Frame Style");
    bfs->StandardPixel();
    bfs->SetDefDx(130);
    bfs->SetTileColor(0.5, 0.15, 0.25, 0.7);
    bfs->SetBelowMColor(0.3, 0.08, 0.14, 0.9);
    menu->AddRnrMod(bfs);
    ov_styles[2] = bfs;
    const char *labels[] = { "SimCtrl", "TerrainCtrl", "Suspend", " << ", "Exit" };
    for (int i = 0; i < 5; ++i)
    {
      WGlButton *b = ov_lens<WGlButton>(labels[i]);
      b->SetPos(4 + 140 * (i % 3), 4 + 26 * (i / 3), 0);
      menu->Add(b);
    }
    WGlValuator *v = ov_lens<WGlValuator>("Sleep");
    v->SetPos(4 + 140 * 2, 4 + 26, 0);
    v->SetMin(1); v->SetMax(1000);
    v->SetFormat("Sleep: %.0f");
    v->SetCbackAlpha(ov_gauged);
    v->SetCbackMemberName("Radius");
    menu->Add(v);

    Scene *hud = ov_lens<Scene>("SpiritioScene");
    ovl->Add(hud);
    hud->MakeRnrModList();
    hud->AddRnrMod(off);
    ZGlBlending *bb = ov_lens<ZGlBlending>("Blending");
    bb->SetBlendOp(ZRnrModBase::O_On);
    hud->AddRnrMod(bb);
    ZGlPerspective *ta = ov_lens<ZGlPerspective>("Perspective - Ortho True Aspect");
    ta->StandardTrueAspect();
    ta->SetOrthoW(1); ta->SetOrthoH(1);
    hud->AddRnrMod(ta);
    Crawler *crawler = ov_crawler = ov_lens<Crawler>("Crawler");
    g_queen->Add(crawler);
    // Sets the bars' values directly, past their inertia, and their desires.
    const_cast<SMinMaxVarF&>((const SMinMaxVarF&) crawler->RefThrottle()).Set(1.5);
    crawler->RefThrottle().SetDesire(2.5);
    const_cast<SMinMaxVarF&>((const SMinMaxVarF&) crawler->RefWheel()).Set(-0.4);
    crawler->RefWheel().SetDesire(0.3);
    const_cast<SMinMaxVarF&>(crawler->RefLaserCharge()).Set(40);
    CrawlerSpiritio *cs = ov_lens<CrawlerSpiritio>("CrawlerSpiritio");
    cs->SetExtendio(crawler);
    hud->Add(cs);
    // Activates it so that its renderer takes the pointer's events; CrawlerSpiritio::Activate would need a TSPupilInfo.
    cs->Spiritio::Activate();
    return ovl;
  }

  // Builds two buttons 3 pixels apart and a round marker under a pixel camera, near the window's top, where the scene
  // behind is empty.
  Scene* ov_rule()
  {
    Scene *ovl = ov_lens<Scene>("RuleOverlay");
    ZGlLightModel *off = ov_lens<ZGlLightModel>("Rule LightsOff");
    off->SetLightModelOp(ZRnrModBase::O_Off);
    ovl->Add(off);
    ZGlPerspective *pp = ov_lens<ZGlPerspective>("Rule Ortho Pixel");
    pp->StandardPixel();
    pp->SetNear(-100); pp->SetFar(100);
    ovl->Add(pp);
    WGlFrameStyle *fs = ov_lens<WGlFrameStyle>("Rule Frame Style");
    fs->StandardPixel();
    fs->SetHAlign(WGlFrameStyle::HA_Center);
    ovl->Add(fs);
    ov_styles[4] = fs;
    WGlButton *left = ov_lens<WGlButton>("Left");
    left->SetPos(40, 400, 0);
    left->SetDx(100); left->SetDy(30);
    ovl->Add(left);
    WGlButton *right = ov_lens<WGlButton>("Right");
    right->SetPos(143, 400, 0);
    right->SetDx(100); right->SetDy(30);
    ovl->Add(right);
    WGlMarker *round = ov_lens<WGlMarker>("Round");
    round->SetPos(320, 415, 0);
    round->SetRadius(20);
    round->SetPulse(0);
    round->SetRegionAlpha(0);
    round->SetLOD(24);
    ovl->Add(round);
    return ovl;
  }

  Sphere *ov_nop_sphere = 0;
  // Builds a sphere under a lamp by the camera, drawn with the scene's camera behind a box and a sphere of the scene.
  // In its own target with its own depth it is drawn whole.
  Scene* ov_sphere_nop()
  {
    Scene *ovl = ov_lens<Scene>("NopOverlay");
    Lamp *lamp = ov_lens<Lamp>("Nop Lamp");
    lamp->SetPos(-3, -8, 4);
    lamp->SetDrawLamp(false);
    ovl->Add(lamp);
    ovl->GetGlobLamps()->Add(lamp);
    Sphere *s = ov_nop_sphere = ov_lens<Sphere>("Nop sphere");
    s->SetPos(0.2, 0.5, 0.2);
    s->SetRadius(0.9);
    s->SetLOD(24);
    s->SetColor(0.9, 0.8, 0.2);
    ovl->Add(s);
    return ovl;
  }

  // Builds a sphere under a lamp of its own, seen through a list element's ZGlPerspective in VM_Perspective.
  Scene* ov_sphere_persp()
  {
    Scene *ovl = ov_lens<Scene>("PerspOverlay");
    Lamp *lamp = ov_lens<Lamp>("Persp Lamp");
    lamp->SetPos(-3, 4, 6);
    lamp->SetDrawLamp(false);
    ovl->Add(lamp);
    ovl->GetGlobLamps()->Add(lamp);
    ZGlPerspective *pp = ov_lens<ZGlPerspective>("Perspective");
    pp->StandardPersp();
    pp->SetOz(-8);
    ovl->Add(pp);
    Sphere *s = ov_lens<Sphere>("Persp sphere");
    s->SetPos(-1.6, 0.9, 0);
    s->SetRadius(0.8);
    s->SetLOD(24);
    s->SetColor(0.3, 0.9, 0.5);
    ovl->Add(s);
    return ovl;
  }

  // Give the window pixels, y down, of a point in a fixed perspective's 10 by 10 units.
  Int_t ov_fx(Float_t x) { return TMath::Nint(x / 10 * ov_w); }
  Int_t ov_fy(Float_t y) { return TMath::Nint(ov_h - y / 10 * ov_h); }

  // Writes the helper that moves the pointer by XTEST over the largest pupil window, or with w name over the largest
  // whose title holds "pupil: name ". m x y moves to window pixel (x, y), y down; p and r press and release button 1.
  void ov_write_helper()
  {
    FILE *fp = fopen(ov_helper, "w");
    fprintf(fp,
            "import sys, time\n"
            "from Xlib import display, X\n"
            "from Xlib.ext import xtest\n"
            "d = display.Display()\n"
            "found = []\n"
            "def walk(w):\n"
            "    try:\n"
            "        name = w.get_wm_name()\n"
            "        if name and 'pupil:' in str(name):\n"
            "            g = w.get_geometry(); t = w.translate_coords(d.screen().root, 0, 0)\n"
            "            found.append((g.width * g.height, w, -t.x, -t.y))\n"
            "        for c in w.query_tree().children: walk(c)\n"
            "    except Exception: pass\n"
            "walk(d.screen().root)\n"
            "args = sys.argv[1:]\n"
            "if args[:1] == ['w']:\n"
            "    name = 'pupil: ' + args[1] + ' '; args = args[2:]\n"
            "    found = [f for f in found if name in str(f[1].get_wm_name())]\n"
            "if not found: print('rnr_overlay helper: no pupil window'); sys.exit(1)\n"
            "a, w, x, y = max(found, key=lambda f: f[0])\n"
            "w.configure(stack_mode=X.Above); d.sync(); time.sleep(0.2)\n"
            "while args:\n"
            "    c = args.pop(0)\n"
            "    if c == 'm':\n"
            "        px, py = int(args.pop(0)), int(args.pop(0))\n"
            "        xtest.fake_input(d, X.MotionNotify, x=x + px, y=y + py)\n"
            "    elif c == 'p': xtest.fake_input(d, X.ButtonPress, 1)\n"
            "    elif c == 'r': xtest.fake_input(d, X.ButtonRelease, 1)\n"
            "    d.sync(); time.sleep(0.25)\n"
            "print('rnr_overlay helper: done at', x, y)\n");
    fclose(fp);
  }

  void ov_move(const TString& cmds)
  {
    gSystem->Exec(GForm("python3 -I %s %s >> %s.log 2>&1", ov_helper.Data(), cmds.Data(), ov_helper.Data()));
  }
}

void rnr_overlay_tick()
{
  // The pupil's next draw serves a read or a pick. The ticks settle the window's size, then take each shot's setup,
  // settling reads, kept read, dump, read after the dump and picks, then the pointer's steps.
  enum { K_Init, K_Size, K_Next, K_Setup, K_Settle, K_Read, K_DumpWait, K_After, K_Picks, K_Pointer, K_Done };
  static int       k = K_Init, shot = -1, n_wait = 0, n_settle = 0, n_same = 0, pick = 0, step = 0;
  static bool      pending = false, pick_pending = false;
  static ULong64_t done = 0, picks_done = 0;
  if (k == K_Done) return;
  if (pending)
  {
    if (RequestWindowRead(0) == done)
    {
      if (++n_wait <= 100)
      {
        g_pupil->EmitRedrawRay();
        return;
      }
      printf("rnr_overlay: the pupil served no window read in 100 ticks  FAILED\n");
      Gled::CoreTaskFinished("rnr_overlay.C", 1);
      k = K_Done;
      return;
    }
    pending = false;
    n_wait  = 0;
  }
  if (pick_pending)
  {
    if (RequestPick(-1, 0, 1, false) == picks_done)
    {
      if (++n_wait <= 100)
      {
        g_pupil->EmitRedrawRay();
        return;
      }
      printf("rnr_overlay: the pupil served no pick in 100 ticks  FAILED\n");
      Gled::CoreTaskFinished("rnr_overlay.C", 1);
      k = K_Done;
      return;
    }
    pick_pending = false;
    n_wait       = 0;
    ov_picks[pick++].fResult = PickResult();
  }
  auto read = [&](const TString& file)
  {
    done    = RequestWindowRead(file);
    pending = true;
    g_pupil->EmitRedrawRay();
  };
  const TString warm = ov_dir + "/ov_warm.tga";

  if (k == K_Init)
  {
    {
      // Looks along +y from before the scene.
      GLensWriteHolder wlck(ov_cam);
      ov_cam->SetPos(0.001, -9, 0);
      ov_cam->SetRotByDegrees(90, 0, 0);
    }
    g_pupil->SetCameraBase(ov_cam);
    g_pupil->EmitCameraHomeRay();
    k = K_Size;
    read(warm);
    return;
  }
  if (k == K_Size)
  {
    if (++n_same < 4)
    {
      read(warm);
      return;
    }
    k = K_Next;
  }
  if (k == K_Next)
  {
    if (++shot >= (int) ov_shots.size())
    {
      k = ov_pointer ? K_Pointer : K_Done;
      if (k == K_Done)
      {
        const int failed = ov_analyse();
        ov_clean();
        Gled::CoreTaskFinished("rnr_overlay.C", failed > 0 ? 1 : 0);
        return;
      }
      step = 0;
    }
    else
    {
      k = K_Setup;
    }
  }
  if (k == K_Setup)
  {
    ov_shots[shot].fSetup();
    n_settle = 0;
    k = K_Settle;
    g_pupil->EmitRedrawRay();
    return;
  }
  if (k == K_Settle)
  {
    // Reads six frames first, as the distance fields of the shot's glyphs take a few frames to be made.
    if (n_settle++ < 6)
    {
      read(warm);
      return;
    }
    k = K_Read;
    read(ov_file(ov_dir, ov_shots[shot].fName, "win.tga"));
    return;
  }
  if (k == K_Read)
  {
    ov_shots[shot].fRead = WindowReadResult();
    g_pupil->EmitDumpImageRay(ov_file(ov_dir, ov_shots[shot].fName, "dump"), 1, false, false);
    k = K_DumpWait;
    return;
  }
  if (k == K_DumpWait)
  {
    if (gSystem->AccessPathName(ov_file(ov_dir, ov_shots[shot].fName, "dump.tga")) && n_wait++ < 30) return;
    n_wait = 0;
    k = K_After;
    read(ov_file(ov_dir, ov_shots[shot].fName, "after.tga"));
    return;
  }
  if (k == K_After)
  {
    k = K_Picks;
  }
  if (k == K_Picks)
  {
    if (pick < (int) ov_picks.size() && ov_picks[pick].fShot == ov_shots[shot].fName)
    {
      picks_done   = RequestPick(ov_picks[pick].fX, ov_picks[pick].fY, ov_picks[pick].fN, false);
      pick_pending = true;
      g_pupil->EmitRedrawRay();
      return;
    }
    k = K_Next;
    g_pupil->EmitRedrawRay();
    return;
  }
  if (k == K_Pointer)
  {
    // Hovers, clicks and drags on the metagui overlay's widgets, and pushes and drags on the crawler's bars. Then dumps
    // two pupils of the metagui overlay with the pointer away, over Start in the first and over Next in the second.
    const Int_t bx = ov_fx(8.65), by = ov_fy(1.05);
    const Int_t nx = ov_fx(9.2),  ny = ov_fy(0.5), gx = ov_fx(7.3), gy = ov_fy(0.5);
    const Int_t cx = ov_fx(0.2 + 2.0315 + 0.255), cy = ov_fy(3.8 + 0.3);
    // The second pupil's window is 480 by 360.
    const Int_t s2x = TMath::Nint(8.65 / 10 * 480), s2y = TMath::Nint(360 - 1.05 / 10 * 360);
    const Int_t n2x = TMath::Nint(8.65 / 10 * 480), n2y = TMath::Nint(360 - 0.25 / 10 * 360);
    const Int_t n1y = ov_fy(0.25);
    // Without renderables the crawler's bars get no hit point, and the waits for their values end sooner.
    const int n_max = ov_renderables ? 30 : 6;
    auto wait = [&](bool done_p, int max = 30) -> bool
    {
      if ( ! done_p && n_wait++ < max)
      {
        g_pupil->EmitRedrawRay();
        return true;
      }
      n_wait = 0;
      return false;
    };
    // Lets three ticks pass, asks the pupil of pi for a dump, and returns true until the dump is written whole, as its
    // header and w by h pixels.
    auto dump = [&](PupilInfo* pi, const char* who, const char* what, Long64_t w, Long64_t h) -> bool
    {
      const TString f = ov_file(ov_dir, who, what) + ".tga";
      if (n_settle == 0 && n_wait++ < 3)
      {
        g_pupil->EmitRedrawRay();
        return true;
      }
      if (n_settle == 0)
      {
        gSystem->Unlink(f);
        pi->EmitDumpImageRay(ov_file(ov_dir, who, what), 1, false, false);
      }
      FileStat_t st;
      if ((gSystem->GetPathInfo(f, st) != 0 || st.fSize < 18 + 3 * w * h) && n_settle++ < 30) return true;
      n_settle = n_wait = 0;
      return false;
    };
    switch (step)
    {
      case 0:
        ov_overlay(ov_metagui_ovl);
        ov_text(true);
        n_settle = 0;
        ++step;
        [[fallthrough]];
      case 1:
        if (n_settle++ < 4) { read(warm); return; }
        ++step;
        read(ov_file(ov_dir, "pointer", "hover0.tga"));
        return;
      case 2:
        ov_move(GForm("m %d %d", bx, by));
        n_settle = 0;
        ++step;
        [[fallthrough]];
      case 3:
        if (n_settle++ < 3) { read(warm); return; }
        ++step;
        read(ov_file(ov_dir, "pointer", "hover1.tga"));
        return;
      case 4:
        ov_move("m 5 5");
        n_settle = 0;
        ++step;
        [[fallthrough]];
      case 5:
        if (n_settle++ < 3) { read(warm); return; }
        ++step;
        read(ov_file(ov_dir, "pointer", "hover2.tga"));
        return;
      case 6:
        ov_first[0] = ov_dir_w->GetFirst();
        ov_move(GForm("m %d %d p r m 5 5", nx, ny));
        ++step;
        [[fallthrough]];
      case 7:
        if (wait(ov_dir_w->GetFirst() != ov_first[0])) return;
        ov_first[1] = ov_dir_w->GetFirst();
        ov_move(GForm("m %d %d p r m 5 5", cx, cy));
        ++step;
        return;
      case 8:
        if (wait(ov_dir_w->GetFirst() != ov_first[1])) return;
        ov_first[2] = ov_dir_w->GetFirst();
        ov_radius[0] = ov_gauged->GetRadius();
        ov_move(GForm("m %d %d p m %d %d r m 5 5", gx, gy, gx + 40, gy));
        ++step;
        return;
      case 9:
        if (wait(ov_gauged->GetRadius() != ov_radius[0])) return;
        ov_radius[1] = ov_gauged->GetRadius();
        ov_overlay(ov_tringula_ovl);
        n_settle = 0;
        ++step;
        [[fallthrough]];
      case 10:
        if (n_settle++ < 4) { read(warm); return; }
        ov_desire[0] = ov_crawler->RefThrottle().GetDesire();
        ov_move("m 440 270 p r m 5 5");
        ++step;
        return;
      case 11:
        if (wait(ov_crawler->RefThrottle().GetDesire() != ov_desire[0], n_max)) return;
        ov_desire[1] = ov_crawler->RefThrottle().GetDesire();
        ov_desire[2] = ov_crawler->RefWheel().GetDesire();
        ov_move("m 290 360 p r m 5 5");
        ++step;
        return;
      case 12:
        if (wait(ov_crawler->RefWheel().GetDesire() != ov_desire[2], n_max)) return;
        ov_desire[2] = ov_crawler->RefWheel().GetDesire();
        ov_move("m 440 200 p m 440 230 m 440 250 r m 5 5");
        ++step;
        return;
      case 13:
        if (wait(ov_crawler->RefThrottle().GetDesire() != ov_desire[1], n_max)) return;
        ov_desire[3] = ov_crawler->RefThrottle().GetDesire();
        // Opens a second pupil. No window read or pick is asked for after it, as either pupil could serve one.
        ov_overlay(ov_metagui_ovl);
        {
          PupilInfo *pi = new PupilInfo("Second");
          pi->SetShowRPS(false);
          pi->SetWidth(480);
          pi->SetHeight(360);
          pi->SetClearColor(0.2, 0.25, 0.35, 1);
          pi->SetZFov(60);
          pi->SetFarClip(500);
          pi->SetCHSize(0);
          pi->SetMPSize(0);
          pi->SetShowView(false);
          g_fire_queen->CheckIn(pi);
          pi->Add(ov_scene);
          pi->SetOverlay(ov_metagui_ovl);
          pi->SetCameraBase(ov_cam);
          g_shell->AddSubShell(pi);
          ov_second = pi;
        }
        n_settle = 0;
        ++step;
        return;
      case 14:
        if (n_settle++ < 8)
        {
          g_pupil->EmitRedrawRay();
          ov_second->EmitRedrawRay();
          return;
        }
        ov_move("w Pupil m 5 5");
        n_settle = n_wait = 0;
        ++step;
        return;
      case 15:
        if (dump(g_pupil, "first", "ref", ov_w, ov_h)) return;
        ++step;
        return;
      case 16:
        if (dump(ov_second, "second", "ref", 480, 360)) return;
        ov_move(GForm("w Pupil m %d %d", bx, by));
        ++step;
        return;
      case 17:
        if (dump(g_pupil, "first", "start", ov_w, ov_h)) return;
        ++step;
        return;
      case 18:
        if (dump(ov_second, "second", "start", 480, 360)) return;
        ov_move(GForm("w Second m %d %d", n2x, n2y));
        ++step;
        return;
      case 19:
        if (dump(ov_second, "second", "next", 480, 360)) return;
        ++step;
        return;
      case 20:
        if (dump(g_pupil, "first", "next", ov_w, ov_h)) return;
        ++step;
        break;
      default:
        break;
    }
    // Hover shows the tile in its colour below the mouse, and leaving shows it as before.
    OvPic h[3];
    bool  ok = true;
    for (int i = 0; i < 3; ++i) ok = h[i].Read(ov_file(ov_dir, "pointer", GForm("hover%d.tga", i))) && ok;
    if (ok)
    {
      int c[3][3];
      for (int i = 0; i < 3; ++i) h[i].At(bx, by, c[i]);
      int d01 = 0, d02 = 0;
      for (int j = 0; j < 3; ++j)
      {
        d01 = std::max(d01, std::abs(c[0][j] - c[1][j]));
        d02 = std::max(d02, std::abs(c[0][j] - c[2][j]));
      }
      ov_check(d01 > 10 && d02 == 0, GForm("pointer          Start's tile at (%d, %d): (%d %d %d), below the mouse (%d "
                                           "%d %d), after it left (%d %d %d)", bx, by, c[0][0], c[0][1], c[0][2],
                                           c[1][0], c[1][1], c[1][2], c[2][0], c[2][1], c[2][2]));
    }
    else
    {
      ov_check(false, "pointer          the window reads of hover");
    }
    ov_check(ov_first[1] == ov_first[0] + 1, GForm("pointer          a click on Next steps the directory from %d to %d",
                                                   ov_first[0], ov_first[1]));
    ov_check(ov_first[2] == ov_first[1] + 1,
             GForm("pointer          a click on the directory's > steps it from %d to %d", ov_first[1], ov_first[2]));
    ov_check(std::abs(ov_radius[1] - ov_radius[0] - 10) < 1e-6,
             GForm("pointer          a drag of 40 pixels along the gauge moves the radius from %g to %g", ov_radius[0],
                   ov_radius[1]));
    // Checks that each push and the drag set the crawler's bar to its value at the hit point.
    {
      Crawler &C = *ov_crawler;
      const Double_t want[3] = { ov_bar_value(C.RefThrottle(), 440, 270, true),
                                 ov_bar_value(C.RefWheel(), 290, 360, false),
                                 ov_bar_value(C.RefThrottle(), 440, 250, true) };
      const char    *what[3] = { "a push at (440, 270) sets the throttle", "a push at (290, 360) sets the wheel",
                                 "a drag from (440, 200) to (440, 250) sets the throttle" };
      for (int i = 0; i < 3; ++i)
      {
        const TString m = GForm("pointer          %s to %.5f, at the hit point %.5f", what[i], ov_desire[i + 1],
                                want[i]);
        if (ov_renderables)
          ov_check(std::abs(ov_desire[i + 1] - want[i]) < 1e-4, m);
        else
          ov_note(m + ", without renderables no hit point; recorded");
      }
    }
    // Checks that each pupil keeps its own hover: Start below the mouse in the first leaves Start in the second as it
    // was, and Next below the mouse in the second leaves its Start and the first's Start and Next as they were.
    {
      OvPic f[3], g[3];
      const char *what[3] = { "ref.tga", "start.tga", "next.tga" };
      bool ok2 = true;
      for (int i = 0; i < 3; ++i)
        ok2 = f[i].Read(ov_file(ov_dir, "first", what[i])) && g[i].Read(ov_file(ov_dir, "second", what[i])) && ok2;
      auto diff = [](const OvPic& a, const OvPic& b, int x, int y)
      {
        int ca[3], cb[3], d = 0;
        a.At(x, y, ca); b.At(x, y, cb);
        for (int j = 0; j < 3; ++j) d = std::max(d, std::abs(ca[j] - cb[j]));
        return d;
      };
      if (ok2)
      {
        const int a1 = diff(f[0], f[1], bx, by), a2 = diff(g[0], g[1], s2x, s2y);
        ov_check(a1 > 10 && a2 == 0, GForm("two pupils       below the mouse in the first, Start's tile changes there "
                                           "by %d levels and in the second by %d", a1, a2));
        const int b2 = diff(g[0], g[2], n2x, n2y), b2s = diff(g[0], g[2], s2x, s2y), b1 = diff(f[0], f[2], bx, n1y),
                  b1s = diff(f[0], f[2], bx, by);
        ov_check(b2 > 10 && b2s == 0 && b1 == 0 && b1s == 0,
                 GForm("two pupils       below the mouse in the second, Next's tile changes there by %d levels and "
                       "Start's by %d; in the first, Next's by %d and Start's by %d", b2, b2s, b1, b1s));
      }
      else
      {
        ov_check(false, "two pupils       the dumps of both pupils");
      }
    }
    const int failed = ov_analyse();
    ov_clean();
    gSystem->Unlink(ov_helper);
    Gled::CoreTaskFinished("rnr_overlay.C", failed > 0 ? 1 : 0);
    k = K_Done;
  }
}

// keep_dir keeps the pictures there. other_dir holds those of a run with GLED_PUPIL_FRAMEBUFFER=0 and
// GLED_RNR_RENDERABLES=0, whose windows this run's are compared with. pointer false leaves out the pointer's steps.
void rnr_overlay(const char* keep_dir = 0, const char* other_dir = 0, bool pointer = true)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Var1");
  Gled::AddCoreTask("rnr_overlay.C");
  const char *sw = gSystem->Getenv("GLED_PUPIL_FRAMEBUFFER");
  ov_on      = ! sw || (sw[0] != 0 && strcmp(sw, "0") != 0);
  sw         = gSystem->Getenv("GLED_RNR_RENDERABLES");
  ov_renderables = ! sw || (sw[0] != 0 && strcmp(sw, "0") != 0);
  ov_keep    = keep_dir != 0;
  ov_pointer = pointer;
  ov_dir     = keep_dir ? TString(keep_dir) : TString(GForm("%s/rnr_overlay_%d", gSystem->TempDirectory(),
                                                           gSystem->GetPid()));
  ov_other   = other_dir ? other_dir : "";
  ov_helper  = GForm("%s/rnr_overlay_%d_pointer.py", gSystem->TempDirectory(), gSystem->GetPid());
  gSystem->mkdir(ov_dir, kTRUE);
  ov_write_helper();

  // The scene behind the overlays: lit spheres and boxes on a coloured background.
  ov_scene = new Scene("RnrOverlay");
  g_queen->CheckIn(ov_scene);
  g_queen->Add(ov_scene);
  g_scene = ov_scene;
  Lamp *sun = ov_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  ov_scene->Add(sun);
  ov_scene->GetGlobLamps()->Add(sun);
  for (int i = 0; i < 5; ++i)
  {
    Sphere *s = ov_lens<Sphere>(GForm("Sphere %d", i));
    s->SetPos(-4 + 2 * i, 0.5 * (i % 2), 1.5);
    s->SetRadius(0.9);
    s->SetLOD(24);
    s->SetColor(0.9 - 0.15 * i, 0.4 + 0.1 * i, 0.3 + 0.12 * i);
    ov_scene->Add(s);
    Box *b = ov_lens<Box>(GForm("Box %d", i));
    b->SetPos(-4 + 2 * i, 0, -1.5);
    b->SetABC(1.4, 1.4, 1.4);
    b->SetColor(0.3 + 0.1 * i, 0.7, 0.9 - 0.1 * i);
    b->SetRotByDegrees(25 * i, 20, 0);
    ov_scene->Add(b);
  }
  // Adds a box in front of the 3D overlay's sphere, which the sphere meets when it draws in place.
  Box *front = ov_lens<Box>("Front box");
  front->SetPos(1, -3, 0.2);
  front->SetABC(1.2, 1.2, 1.2);
  front->SetColor(0.8, 0.3, 0.6);
  ov_scene->Add(front);
  ov_cam = ov_lens<ZNode>("Cam");
  ov_scene->Add(ov_cam);

  ov_metagui_ovl = ov_metagui();
  ZList  *tringula = ov_tringula_ovl = ov_tringula();
  Scene  *nop      = ov_sphere_nop();
  Scene  *persp    = ov_sphere_persp();
  Scene  *rule     = ov_rule();
  // Adds the overlays to the queen, so that none is removed when a shot sets another as the pupil's overlay.
  for (ZGlass *ovl : { (ZGlass*) ov_metagui_ovl, (ZGlass*) tringula, (ZGlass*) nop, (ZGlass*) persp, (ZGlass*) rule })
    g_queen->Add(ovl);

  eye(true, false);
  {
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetWidth(ov_w);
    g_pupil->SetHeight(ov_h);
    g_pupil->SetClearColor(0.2, 0.25, 0.35, 1);
    g_pupil->SetZFov(60);
    g_pupil->SetFarClip(500);
  }
  // xr_tools sets the pupil's overlay, which each shot sets again.
  Scene *xr = xr_tools(0, 0, g_pupil);
  ov_styles[3] = dynamic_cast<WGlFrameStyle*>(xr->GetElementByName("Button Style"));

  auto shot = [](const TString& name, std::function<void()> setup, const TString& no_text = "", bool record = false)
  {
    OvShot s;
    s.fName   = name;
    s.fSetup  = setup;
    s.fNoText = no_text;
    s.bRecord = record;
    ov_shots.push_back(s);
  };
  shot("scene",           [=]() { ov_overlay(0); });
  shot("metagui_notext",  [=]() { ov_overlay(ov_metagui_ovl); ov_text(false); });
  shot("metagui",         [=]() { ov_overlay(ov_metagui_ovl); ov_text(true); }, "metagui_notext");
  shot("tringula_notext", [=]() { ov_overlay(tringula); ov_text(false); });
  shot("tringula",        [=]() { ov_overlay(tringula); ov_text(true); }, "tringula_notext");
  shot("xr_tools_notext", [=]() { ov_overlay(xr); ov_text(false); });
  shot("xr_tools",        [=]() { ov_overlay(xr); ov_text(true); }, "xr_tools_notext");
  shot("rule_notext",     [=]() { ov_overlay(rule); ov_text(false); });
  shot("rule",            [=]() { ov_overlay(rule); ov_text(true); }, "rule_notext");
  shot("sphere_nop",      [=]() { ov_overlay(nop); }, "", true);
  shot("sphere_persp",    [=]() { ov_overlay(persp); }, "", true);
  shot("fake_notext",     [=]() { ov_overlay(0, true, false); });
  shot("fake",            [=]() { ov_overlay(0, true, true); }, "fake_notext");
  shot("fake_window",     [=]() { ov_overlay(0, true, true, false); }, "", true);

  // Lists the picks in the order of the shots. Where the scene's front box is nearer than the 3D overlay's sphere, the
  // scene alone gives the box, and the overlay, picked first, gives its sphere.
  auto pick = [](const char* shot, const char* what, Int_t x, Int_t y, ZGlass* lens, bool ud, Int_t n = 1)
  {
    OvPick p { shot, what, x, y, lens, ud, n, "" };
    ov_picks.push_back(p);
  };
  pick("scene", "the scene's front box", 354, 226, front, false);
  // Picks at widgets' pixels find the widget innermost: a button, a directory's entry and its next control. A pick at
  // Start stops at the overlay, and one past the overlay goes on to the scene; both run 50 times for their time.
  pick("metagui", "Start", ov_fx(9.2), ov_fy(1.3), ov_start, false, 50);
  pick("metagui", "the scene's Sphere 3 past the overlay", 404, 150, ov_scene->GetElementByName("Sphere 3"), false, 50);
  pick("metagui", "an entry of the directory", ov_fx(0.2 + 0.85), ov_fy(8 + 0.3), ov_dir_w, true);
  pick("metagui", "the directory's > control", ov_fx(0.2 + 2.0315 + 0.255), ov_fy(3.8 + 0.3), ov_dir_w, true);
  // By the pointer rule a pick finds the element under the pointer, else the only one in the 5 by 5 pixels about it,
  // else nothing. A pick at a pixel samples the window at the pixel's top left corner.
  ZGlass *left = rule->GetElementByName("Left"), *round = rule->GetElementByName("Round");
  pick("rule", "Left under the pointer", 90, 65, left, false);
  pick("rule", "Left one pixel past its edge, alone about the pointer", 39, 65, left, false);
  pick("rule", "nothing in the 3-pixel gap between Left and Right", 141, 65, 0, false);
  pick("rule", "the round marker under the pointer", 320, 65, round, false);
  pick("rule", "nothing at the round marker's box corner", 340, 45, 0, false);
  pick("sphere_nop", "the overlay's sphere before the scene's nearer box", 354, 226, ov_nop_sphere, false);

  TTimer *t = new TTimer("rnr_overlay_tick()", 500, kTRUE);
  t->TurnOn();
}
