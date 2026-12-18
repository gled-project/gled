// GTSurfs drawn as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in still scenes; compares the
// pictures. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver and how many they drew; the
// POV-Ray file the next render writes.
namespace gled { void UseRenderables(Bool_t on); ULong64_t RenderablesDrawn(); ULong64_t SetRnrPov(const char* file); }

namespace
{
  struct GtShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    std::function<int()>  fCount;  // After the setup: the renderables a render draws.
    Int_t                 fExpect = 0;
    ULong64_t             fDrawn  = 0;
    bool                  bCoverage = false; // Only pixels covered in one picture count.
    Int_t                 fTol;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    gt_tol       = 2;
  const double gt_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, for the surfaces alone and with their points, which
  // GL draws as squares and POV-Ray as round spheres.
  const double gt_pov_max_share = 0.0002, gt_pov_points_max_share = 0.002;

  std::vector<GtShot> gt_shots;
  TString        gt_stem, gt_only, gt_pov_dir;
  bool           gt_keep   = false;
  ZNode         *gt_top    = 0; // Holds the surfaces, under gt_lm and gt_bl.
  ZRnrModList   *gt_mods   = 0; // The holder's mods: gt_lm, gt_bl, and the fader in holderfader.
  ZGlLightModel *gt_lm     = 0;
  ZGlBlending   *gt_bl     = 0;
  ZGlColorFader *gt_fader  = 0;
  ZGlBlending   *gt_sorted = 0;
  Lamp          *gt_near   = 0;
  GTSurf        *gt_sphere = 0, *gt_xwing = 0, *gt_tie = 0, *gt_station = 0;

  template<class T> T* gt_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  std::vector<GTSurf*> gt_surfs() { return { gt_sphere, gt_xwing, gt_tie, gt_station }; }

  // Renderables a render draws: a surface's faces, and its points when it draws them.
  int gt_count()
  {
    int c = 0;
    for (GTSurf *s : gt_surfs())
      if (s->GetRnrSelf()) c += s->GetRnrPoints() ? 2 : 1;
    return c;
  }

  // Lit or not, the polygon modes, which faces are culled, flat, two-sided.
  void gt_mode(bool lit, Int_t front, Int_t back, Int_t cull, bool flat = false, bool two_side = false)
  {
    GLensWriteHolder wlck(gt_lm);
    gt_lm->SetLightModelOp(lit ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
    gt_lm->SetLiMoTwoSide(two_side);
    gt_lm->SetShadeModelOp(ZRnrModBase::O_On);
    gt_lm->SetShadeModel(flat ? GL_FLAT : GL_SMOOTH);
    gt_lm->SetFrontMode(front);
    gt_lm->SetBackMode(back);
    gt_lm->SetFaceCullOp(cull ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
    gt_lm->SetFaceCullMode(cull ? cull : GL_BACK);
  }

  void gt_filled() { gt_mode(true, GL_FILL, GL_FILL, 0); }

  void gt_points(bool on)
  {
    for (GTSurf *s : gt_surfs())
    {
      GLensWriteHolder wlck(s);
      s->SetRnrPoints(on);
    }
  }

  // Points of the given size in pixels, smoothed and blended or not.
  void gt_point_size(Float_t size, bool smooth = false)
  {
    GLensWriteHolder wlck(gt_bl);
    gt_bl->SetAntiAliasOp(ZRnrModBase::O_On);
    gt_bl->SetPointSize(size);
    gt_bl->SetPointSmooth(smooth);
    gt_bl->SetLineSmooth(false);
    gt_bl->SetBlendOp(smooth ? ZRnrModBase::O_On : ZRnrModBase::O_Nop);
  }

  void gt_near_lamp()
  {
    {
      GLensWriteHolder wlck(g_scene);
      g_scene->Add(gt_near);
    }
    GLensWriteHolder wlck(g_scene->GetGlobLamps());
    g_scene->GetGlobLamps()->Add(gt_near);
  }

  void gt_set_mod(ZNode* n, ZGlass* mod)
  {
    GLensWriteHolder wlck(n);
    n->SetRnrMod(mod);
  }

  // What the scenes before may have changed, back to the base: points, antialiasing, scale, mods, lamps, alpha.
  // Only the sphere shows, or all.
  void gt_alone(bool on)
  {
    for (GTSurf *s : { gt_xwing, gt_tie, gt_station })
    {
      GLensWriteHolder wlck(s);
      s->SetRnrSelf( ! on);
    }
  }

  void gt_reset()
  {
    gt_points(false);
    gt_alone(false);
    {
      GLensWriteHolder wlck(gt_bl);
      gt_bl->SetAntiAliasOp(ZRnrModBase::O_Nop);
      gt_bl->SetBlendOp(ZRnrModBase::O_Nop);
    }
    {
      GLensWriteHolder wlck(gt_top);
      gt_top->SetUseScale(false);
    }
    {
      GLensWriteHolder wlck(gt_mods);
      gt_mods->RemoveAll(gt_fader);
    }
    gt_set_mod(gt_sphere, 0);
    gt_set_mod(gt_tie, 0);
    gt_set_mod(gt_station, 0);
    {
      GLensWriteHolder wlck(gt_station);
      gt_station->SetColor(0.6, 1, 0.9, 1);
    }
    {
      GLensWriteHolder wlck(g_scene->GetGlobLamps());
      g_scene->GetGlobLamps()->RemoveAll(gt_near);
    }
    GLensWriteHolder wlck(g_scene);
    g_scene->RemoveAll(gt_near);
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // gt_only is empty or names it among its words.
  void gt_both(const TString& name, std::function<void()> setup, std::function<int()> expect = gt_count,
               bool coverage = false, Int_t tol = gt_tol)
  {
    if ( ! gt_only.IsNull() && ! (" " + gt_only + " ").Contains(" " + name + " ")) return;
    GtShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fCount       = expect;
    s.bCoverage    = coverage;
    s.fTol         = tol;
    gt_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    gt_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString gt_file(const TString& name) { return gt_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool gt_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(gt_file(name) + ".tga", "rb");
    if ( ! fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp) - 18;
    fseek(fp, 18, SEEK_SET);
    pix.resize(n > 0 ? n : 0);
    bool ok = n > 0 && (long) fread(&pix[0], 1, n, fp) == n;
    fclose(fp);
    return ok;
  }

  // Pixels with a channel more than tol apart; with cover, those also covered in one picture only, of the black
  // background.
  bool gt_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol, size_t* cover = 0)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! gt_read(a, pa) || ! gt_read(b, pb) || pa.size() != pb.size()) return false;
    npx  = pa.size() / 3;
    over = 0;
    dmax = 0;
    if (cover) *cover = 0;
    for (size_t i = 0; i < npx; ++i)
    {
      int  d  = 0;
      bool ca = false, cb = false;
      for (int c = 0; c < 3; ++c)
      {
        d  = std::max(d, std::abs((int) pa[3*i + c] - (int) pb[3*i + c]));
        ca = ca || pa[3*i + c] > 8;
        cb = cb || pb[3*i + c] > 8;
      }
      dmax = std::max(dmax, d);
      if (d > tol) ++over;
      if (cover && ca != cb) ++*cover;
    }
    return true;
  }

  const GtShot* gt_find(const TString& name)
  {
    for (const GtShot &s : gt_shots) if (s.fName == name) return &s;
    return 0;
  }

  int gt_analyse()
  {
    const int tol = gt_tol;
    int failed = 0;
    for (const GtShot &s : gt_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base   = s.fName(0, s.fName.Length() - 12);
      const GtShot *off    = gt_find(base + "_off");
      const int     expect = s.fExpect;
      // A render draws expect renderables; the scene can take more than one render.
      bool   pass = expect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % expect == 0;
      size_t over = 0, cover = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! gt_diff(off->fName, s.fName, over, dmax, npx, s.fTol, &cover)) pass = false;
      const double share = (double) (s.bCoverage ? cover : over) / npx;
      if (share > gt_max_share) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_gts: %-14s off - renderables max %3d, over %d %5zu, covered in one %4zu of %zu (%s %.4f%%, max "
             "%.2f%%); renderables drawn %llu, %d a render  %s\n", base.Data(), dmax, s.fTol, over, cover, npx,
             s.bCoverage ? "covered" : "over", 100 * share, 100 * gt_max_share, (unsigned long long) s.fDrawn, expect,
             pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "smooth_renderables",   "nearlamp_renderables", "a lamp close by" },
      { "nearlamp_renderables", "flatnear_renderables", "flat shading under a lamp close by" },
      { "smooth_renderables", "fader_renderables",    "a colour fader" },
      { "smooth_renderables", "holderfader_renderables", "a colour fader on the holder" },
      { "smooth_renderables", "surfpts_renderables",  "the points on the surfaces" },
      { "smooth_renderables", "regen_renderables",    "surfaces made again and a colour changed" },
      { "alone_renderables",  "alonegen_renderables", "the sphere alone made again" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! gt_find(p.fA) || ! gt_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = gt_diff(p.fA, p.fB, over, dmax, npx, tol) && over > 100;
      if ( ! pass) ++failed;
      printf("rnr_gts: %-12s != %-12s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_gts: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: a scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool gt_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
  {
    FILE *fp = fopen(f, "rb");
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
        const UChar_t *row = &raw[(size_t) (top_down ? y : h - 1 - y) * w * bpp];
        for (int x = 0; x < w; ++x)
          for (int c = 0; c < 3; ++c) rgb[3 * ((size_t) y * w + x) + c] = row[bpp * x + 2 - c];
      }
    }
    fclose(fp);
    return ok;
  }

  // Coverage, pixels lit in one picture only of the black background, and the mean colour where both are.
  int gt_pov_compare(const char* name, double max_share)
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +I%s.pov +O%s_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray_%s.log 2>&1", gt_pov_dir.Data(), name, name, g_pupil->GetWidth(),
                              g_pupil->GetHeight(), name);
    if (gSystem->Exec(cmd) != 0 || ! gt_read_tga(gt_pov_dir + "/" + name + "_gl.tga", w, h, g) ||
        ! gt_read_tga(gt_pov_dir + "/" + name + "_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_gts: POV-Ray picture %s not made or not of GL's size; see %s/povray_%s.log  FAILED\n", name,
             gt_pov_dir.Data(), name);
      return 1;
    }
    size_t n_g = 0, n_p = 0, one = 0, both = 0;
    Double_t sum_g[3] = { 0, 0, 0 }, sum_p[3] = { 0, 0, 0 };
    for (size_t i = 0; i < (size_t) w * h; ++i)
    {
      const bool cg = g[3*i] > 8 || g[3*i + 1] > 8 || g[3*i + 2] > 8, cp = p[3*i] > 8 || p[3*i + 1] > 8 || p[3*i + 2] > 8;
      n_g += cg;
      n_p += cp;
      one += cg != cp;
      if ( ! cg || ! cp) continue;
      ++both;
      for (int c = 0; c < 3; ++c) { sum_g[c] += g[3*i + c]; sum_p[c] += p[3*i + c]; }
    }
    const double share = (double) one / (w * h);
    const bool   pass  = share <= max_share;
    printf("rnr_gts: POV-Ray coverage of %s: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           name, n_g, n_p, one, w * h, 100 * share, 100 * max_share, pass ? "ok" : "FAILED");
    printf("rnr_gts: POV-Ray mean colour of %s over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f\n", name,
           both, sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both,
           sum_p[2] / both);
    return pass ? 0 : 1;
  }

  void gt_clean()
  {
    if (gt_keep) return;
    for (const GtShot &s : gt_shots) gSystem->Unlink(gt_file(s.fName) + ".tga");
  }
}

void rnr_gts_tick()
{
  // As rnr_geo.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0;
  static int       gt_failed = 0;
  static ULong64_t gt_pov_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase((ZNode*) g_scene->FindLensByPath("Cam"));
    g_pupil->EmitCameraHomeRay();
    UseRenderables(false);
    k = 1;
    return;
  }
  if (k == 1)
  {
    long n = 0;
    if (n_warm > 0)
    {
      FileStat_t st;
      if (gSystem->GetPathInfo(gt_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(gt_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(gt_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_gts: the pupil's size has settled; taking %zu pictures.\n", gt_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(gt_file(gt_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn();
    if (shot >= 0) gt_shots[shot].fDrawn = drawn - drawn_before;
    if (++shot >= (int) gt_shots.size())
    {
      gt_failed = gt_analyse();
      gt_clean();
      if (gt_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_gts.C", gt_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture, the switch off.
      gt_pov_before = SetRnrPov(gt_pov_dir + "/points.pov");
      g_pupil->EmitDumpImageRay(gt_pov_dir + "/points_gl", 1, false, false);
      k = 4;
      return;
    }
    GtShot &s = gt_shots[shot];
    if (s.fSetup) s.fSetup();
    if (s.bRenderables) s.fExpect = s.fCount();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    UseRenderables(gt_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    g_pupil->EmitDumpImageRay(gt_file(gt_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4 || k == 5)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == gt_pov_before && ++n_pov_wait < 30) return;
    n_pov_wait = 0;
    const bool written = SetRnrPov(0) != gt_pov_before;
    if (k == 4)
    {
      gt_failed += written ? gt_pov_compare("points", gt_pov_points_max_share) : 1;
      // Then the surfaces alone, set up in this tick and written in the next.
      gt_reset();
      gt_filled();
      k = 7;
      return;
    }
    gt_failed += written ? gt_pov_compare("faces", gt_pov_max_share) : 1;
    printf("rnr_gts: %s\n", gt_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_gts.C", gt_failed > 0 ? 1 : 0);
    k = 6;
    return;
  }
  if (k == 7)
  {
    gt_pov_before = SetRnrPov(gt_pov_dir + "/faces.pov");
    g_pupil->EmitDumpImageRay(gt_pov_dir + "/faces_gl", 1, false, false);
    k = 5;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene and then the surfaces alone written for POV-Ray, which renders them there to be
// compared with GL.
void rnr_gts(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("GledGTS");
  Gled::AddCoreTask("rnr_gts.C");
  gt_only    = only ? only : "";
  gt_pov_dir = pov_dir ? pov_dir : "";
  const TString dir = GForm("%s/demos/GledGTS", gSystem->Getenv("GLEDSYS"));

  Scene *sc = new Scene("RnrGts");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  // Two lamps far away, and one close by for the scene nearlamp.
  Lamp *l1 = gt_lens<Lamp>("Lamp1");
  l1->SetDrawLamp(false);
  l1->SetDiffuse(1, 1, 1);
  l1->SetAmbient(0.3, 0.3, 0.3);
  l1->SetLampScale(0);
  l1->SetPos(0, -12, 12);
  Lamp *l2 = gt_lens<Lamp>("Lamp2");
  l2->SetDrawLamp(false);
  l2->SetDiffuse(0.65, 0.35, 0.5);
  l2->SetAmbient(0, 0, 0);
  l2->SetLampScale(0);
  l2->SetPos(12, 0, 2);
  sc->Add(l1);
  sc->Add(l2);
  sc->GetGlobLamps()->Add(l1);
  sc->GetGlobLamps()->Add(l2);
  gt_near = gt_lens<Lamp>("Near lamp");
  gt_near->SetDrawLamp(false);
  gt_near->SetLampScale(1);
  gt_near->SetPos(0.5, -1.5, 1.5);
  gt_near->SetDiffuse(0.7, 0.6, 0.4);
  gt_near->SetLinAtt(0.3);
  gt_near->SetQuadAtt(0.1);

  gt_top = gt_lens<ZNode>("Surfaces");
  gt_top->SetScales(1.3, 0.8, 1.1);
  sc->Add(gt_top);
  ZRnrModList *mods = gt_mods = gt_lens<ZRnrModList>("Surface mods");
  gt_lm = gt_lens<ZGlLightModel>("Light model");
  gt_bl = gt_lens<ZGlBlending>("Points");
  mods->Add(gt_lm);
  mods->Add(gt_bl);
  gt_top->SetRnrMod(mods);
  gt_top->SetModSelf(false);
  gt_top->SetModElements(true);

  gt_sphere = gt_lens<GTSurf>("Sphere");
  gt_sphere->SetPos(-2.4, 0, 0);
  gt_sphere->SetColor(0.9, 0.6, 0.2);
  gt_sphere->SetPointColor(1, 0.1, 0.1);
  gt_sphere->GenerateSphere(4);
  gt_top->Add(gt_sphere);

  gt_xwing = gt_lens<GTSurf>("X Wing");
  gt_xwing->SetPos(2.3, -0.5, 0);
  gt_xwing->SetRotByDegrees(110, 180, 170);
  gt_xwing->SetColor(0.6, 1, 0.7);
  gt_xwing->SetPointColor(0.2, 0.3, 1);
  gt_xwing->Load(dir + "/x_wing.gts");
  gt_xwing->Rescale(0.12);
  gt_top->Add(gt_xwing);

  gt_tie = gt_lens<GTSurf>("Tie");
  gt_tie->SetPos(0.3, 2.3, 0.6);
  gt_tie->SetRotByDegrees(20, 10, -10);
  gt_tie->SetColor(1, 0.3, 0.5);
  gt_tie->SetPointColor(1, 1, 0.3);
  gt_tie->Load(dir + "/tie.gts");
  gt_tie->Rescale(0.06);
  gt_top->Add(gt_tie);

  gt_station = gt_lens<GTSurf>("Station");
  gt_station->SetPos(0.2, -2.4, -0.3);
  gt_station->SetColor(0.6, 1, 0.9);
  gt_station->SetPointColor(0.1, 0.8, 0.1);
  gt_station->Load(dir + "/space_station.gts");
  gt_station->Invert();
  gt_station->Rescale(0.25);
  gt_top->Add(gt_station);

  gt_fader = gt_lens<ZGlColorFader>("Fader");
  gt_fader->SetColorFac(1.3, 0.6, 0.8, 1);
  gt_sorted = gt_lens<ZGlBlending>("Sorted");
  gt_sorted->SetBlendOp(ZRnrModBase::O_On);
  gt_sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
  gt_sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZList *hold = g_queen->AssertPath("var/rnr_gts", "ZList");
  hold->Add(gt_fader);
  hold->Add(gt_sorted);
  hold->Add(gt_near);

  // Lit and filled, one-sided and two-sided; back faces filled, as the cut models show some.
  gt_both("smooth", []() { gt_reset(); gt_filled(); });
  // The fader among the holder's mods: the surfaces keep their display lists of smooth, which must follow it.
  gt_both("holderfader", []()
  {
    GLensWriteHolder wlck(gt_mods);
    gt_mods->Add(gt_fader);
  });
  gt_both("twoside", []() { gt_reset(); gt_mode(true, GL_FILL, GL_FILL, 0, false, true); });
  // Points alone, the faces culled front and back; then smooth, blended and bigger.
  gt_both("points", []() { gt_reset(); gt_mode(true, GL_FILL, GL_FILL, GL_FRONT_AND_BACK); gt_points(true);
                           gt_point_size(3); });
  gt_both("smoothpts", []() { gt_reset(); gt_mode(true, GL_FILL, GL_FILL, GL_FRONT_AND_BACK); gt_points(true);
                              gt_point_size(7, true); });
  // Points on the surfaces, lit and unlit.
  gt_both("surfpts", []() { gt_reset(); gt_filled(); gt_points(true); gt_point_size(4); });
  gt_both("unlitpts", []() { gt_reset(); gt_mode(false, GL_FILL, GL_FILL, GL_BACK); gt_points(true);
                             gt_point_size(2); });
  // A lamp close by, smooth and flat: the lamps far away light the corners of a face alike.
  gt_both("nearlamp", []() { gt_reset(); gt_filled(); gt_near_lamp(); });
  gt_both("flatnear", []() { gt_reset(); gt_mode(true, GL_FILL, GL_FILL, 0, true); gt_near_lamp(); });
  // The sphere and the tie faded, with their points.
  gt_both("fader", []()
  {
    gt_reset();
    gt_filled();
    gt_points(true);
    gt_point_size(3);
    gt_set_mod(gt_sphere, gt_fader);
    gt_set_mod(gt_tie, gt_fader);
  });
  // A scale that is not uniform on the holder.
  gt_both("scaled", []()
  {
    gt_reset();
    gt_filled();
    GLensWriteHolder wlck(gt_top);
    gt_top->SetUseScale(true);
  });
  // The station at alpha 0.5 in the transparent pass.
  gt_both("blended", []()
  {
    gt_reset();
    gt_filled();
    {
      GLensWriteHolder wlck(gt_station);
      gt_station->SetColor(0.6, 1, 0.9, 0.5);
    }
    gt_set_mod(gt_station, gt_sorted);
  });
  // Faces as lines: drawn the old way, the points with them.
  gt_both("unfilled", []() { gt_reset(); gt_mode(false, GL_LINE, GL_LINE, 0); gt_points(true); gt_point_size(3); },
          []() { return 0; });
  // Between renders: the sphere made again at another order, the tie tessellated, the x-wing scaled, a colour.
  gt_both("regen", []()
  {
    gt_reset();
    gt_filled();
    {
      GLensWriteHolder wlck(gt_sphere);
      gt_sphere->GenerateSphere(2);
    }
    {
      GLensWriteHolder wlck(gt_tie);
      gt_tie->Tessellate(1);
    }
    {
      GLensWriteHolder wlck(gt_xwing);
      gt_xwing->Rescale(1.25);
      gt_xwing->SetColor(0.3, 0.5, 1);
    }
  });
  // The sphere alone, then made again: its faces are the only mesh a render binds, so that the driver's vertex array
  // still holds them, and must take the new arrays by their stamp.
  gt_both("alone", []() { gt_reset(); gt_filled(); gt_alone(true); });
  gt_both("alonegen", []()
  {
    gt_reset();
    gt_filled();
    gt_alone(true);
    GLensWriteHolder wlck(gt_sphere);
    gt_sphere->GenerateSphere(3);
  });
  // For POV-Ray, the last: lit surfaces and their points, the sphere as regen left it.
  gt_both("last", []()
  {
    gt_reset();
    gt_filled();
    gt_points(true);
    gt_point_size(3);
    GLensWriteHolder wlck(gt_sphere);
    gt_sphere->GenerateSphere(2);
  });

  ZNode *cam = gt_lens<ZNode>("Cam");
  sc->Add(cam);
  cam->SetPos(0, -8, 5);
  cam->SetRotByDegrees(90, -32, 0);

  gt_keep = keep_dir != 0;
  gt_stem = GForm("%s/rnr_gts_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  TTimer *t = new TTimer("rnr_gts_tick()", 1000, kTRUE);
  t->TurnOn();
}
