// Lines as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in still scenes: Rect, SolarSystem's
// rings and velocity lines, CosmicBall's history, Amphitheatre, thin WSSeeds; compares the pictures and counts the
// renderables and instanced draws. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver and how many they drew; the
// instancing switch and how many instanced draws they made; the POV-Ray file the next render writes.
namespace gled
{
  void      UseRenderables(Bool_t on);
  ULong64_t RenderablesDrawn();
  void      UseInstancing(Bool_t on);
  ULong64_t InstancedDrawn();
  ULong64_t SetRnrPov(const char* file);
}

namespace
{
  struct LnShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    Int_t                 fExpect, fInstanced; // Renderables and instanced draws of a render.
    ULong64_t             fDrawn = 0, fInstancedDrawn = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    ln_tol       = 2;
  const double ln_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C; levels apart in the mean colour of
  // pixels covered in both, which shows blending that coverage does not.
  const double ln_pov_max_share = 0.0002;
  const double ln_pov_max_mean  = 3;
  const double ln_pov_max_dash  = 0.25;

  std::vector<LnShot> ln_shots;
  TString        ln_stem, ln_only, ln_pov_dir;
  bool           ln_keep = false;
  Scene         *ln_scene = 0;
  ZNode         *ln_cam   = 0;
  std::vector<ZNode*> ln_groups;            // Shown one at a time.

  template<class T> T* ln_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* ln_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = ln_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  Rect* ln_rect(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Short_t us, Short_t vs, Float_t ul,
                Float_t vl, Float_t w, Float_t r, Float_t g, Float_t b)
  {
    Rect *x_ = ln_lens<Rect>(name);
    x_->SetPos(x, y, z);
    x_->SetUStrips(us);
    x_->SetVStrips(vs);
    x_->SetULen(ul);
    x_->SetVLen(vl);
    x_->SetWidth(w);
    x_->SetColor(r, g, b);
    l->Add(x_);
    return x_;
  }

  // A SolarSystem with rings of radius 20 to max_r, scaled down 50 times.
  SolarSystem* ln_solar(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Double_t max_r, Float_t r,
                        Float_t g, Float_t b)
  {
    SolarSystem *s = ln_lens<SolarSystem>(name);
    s->SetPos(x, y, z);
    s->SetScales(0.02, 0.02, 0.02);
    s->SetUseScale(true);
    s->SetOrbitMaxR(max_r);
    s->SetColor(r, g, b);
    l->Add(s);
    return s;
  }

  // Adds a ball to the system the way SolarSystem::MakePlanetoid does.
  CosmicBall* ln_ball(SolarSystem* s, const char* name, Float_t x, Float_t y, Float_t z, Float_t vx, Float_t vy,
                      Float_t vz)
  {
    CosmicBall *b = ln_lens<CosmicBall>(name);
    b->SetPos(x, y, z);
    b->SetV(vx, vy, vz);
    b->SetRadius(5);
    b->SetLOD(12);
    b->SetColor(0.9, 0.8, 0.4);
    s->GetBalls()->Add(b);
    b->SetParent(s);
    return b;
  }

  // Adds to the seed a point at (x, y, z), with its x axis along (dx, dy, 0) and its z axis up.
  WSPoint* ln_point(WSSeed* s, Double_t x, Double_t y, Double_t z, Double_t dx, Double_t dy, Float_t stretch,
                    Float_t twist)
  {
    HVectorD dir(dx, dy, 0), up(0, 0, 1);
    dir.Normalize();
    HTransD t;
    t.SetBaseVec(1, dir);
    t.SetBaseVec(2, up.Cross(dir));
    t.SetBaseVec(3, up);
    t.SetPos(x, y, z);
    WSPoint *p = new WSPoint(GForm("%s P%d", s->GetName(), s->GetSize()));
    p->SetTrans(t);
    p->SetStretch(stretch);
    p->SetTwist(twist);
    g_queen->CheckIn(p);
    s->Add(p);
    return p;
  }

  ZNode* ln_group(const char* name, Float_t x)
  {
    ZNode *n = ln_node(ln_scene, name);
    n->SetPos(x, 0, 0);
    ln_groups.push_back(n);
    return n;
  }

  // Only the group named is drawn.
  void ln_show(ZNode* shown)
  {
    for (ZNode *g : ln_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == shown);
    }
  }

  void ln_look(Float_t x, Float_t y, Float_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(ln_cam);
    ln_cam->SetPos(x, y, z);
    ln_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // ln_only is empty or names it among its words.
  void ln_both(const TString& name, std::function<void()> setup, Int_t expect, Int_t instanced)
  {
    if ( ! ln_only.IsNull() && ! (" " + ln_only + " ").Contains(" " + name + " ")) return;
    LnShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    s.fInstanced   = instanced;
    ln_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    ln_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString ln_file(const TString& name) { return ln_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool ln_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(ln_file(name) + ".tga", "rb");
    if ( ! fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp) - 18;
    fseek(fp, 18, SEEK_SET);
    pix.resize(n > 0 ? n : 0);
    bool ok = n > 0 && (long) fread(&pix[0], 1, n, fp) == n;
    fclose(fp);
    return ok;
  }

  // Pixels with a channel more than tol apart.
  bool ln_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! ln_read(a, pa) || ! ln_read(b, pb) || pa.size() != pb.size()) return false;
    npx  = pa.size() / 3;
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

  const LnShot* ln_find(const TString& name)
  {
    for (const LnShot &s : ln_shots) if (s.fName == name) return &s;
    return 0;
  }

  int ln_analyse()
  {
    int failed = 0;
    for (const LnShot &s : ln_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const LnShot *off  = ln_find(base + "_off");
      // A render draws fExpect renderables in fInstanced instanced draws; the scene can take more than one render.
      const ULong64_t renders = s.fExpect > 0 ? s.fDrawn / s.fExpect : 0;
      bool   pass = s.fExpect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      pass = pass && s.fInstancedDrawn == renders * s.fInstanced;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! ln_diff(off->fName, s.fName, over, dmax, npx, ln_tol)) pass = false;
      const double share = (double) over / npx;
      if (share > ln_max_share) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_lines: %-11s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables drawn "
             "%llu, %d a render; instanced draws %llu, %d a render  %s\n",
             base.Data(), dmax, ln_tol, over, npx, 100 * share,
             100 * ln_max_share, (unsigned long long) s.fDrawn, s.fExpect, (unsigned long long) s.fInstancedDrawn,
             s.fInstanced, pass ? "ok" : "FAILED");
    }

    printf("rnr_lines: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool ln_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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

  // PovWriter places dashes by GL's count of fragments, and llvmpipe's dashes fall slightly apart from it. So the
  // pixels of the dashed rings' colour are compared by number, the others by position.
  const UChar_t ln_dash_rgb[3] = { 230, 230, 179 };

  bool ln_dashed(const std::vector<UChar_t>& x, size_t i)
  {
    int d = 0;
    for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) x[3*i + c] - (int) ln_dash_rgb[c]));
    return d <= 12;
  }

  // Compares the coverage of the black background, counting a pixel lit in one picture only when the other has no
  // lit pixel within one pixel; then the dashed rings' pixel counts and the mean colour where both are lit.
  int ln_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", ln_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! ln_read_tga(ln_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! ln_read_tga(ln_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_lines: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n",
             ln_pov_dir.Data());
      return 1;
    }
    auto lit = [](const std::vector<UChar_t>& x, size_t i) { return x[3*i] > 8 || x[3*i + 1] > 8 || x[3*i + 2] > 8; };
    size_t n_g = 0, n_p = 0, one = 0, both = 0, dash_g = 0, dash_p = 0;
    Double_t sum_g[3] = { 0, 0, 0 }, sum_p[3] = { 0, 0, 0 };
    for (size_t i = 0; i < (size_t) w * h; ++i)
    {
      const bool cg = lit(g, i), cp = lit(p, i);
      n_g += cg;
      n_p += cp;
      const bool dg = cg && ln_dashed(g, i), dp = cp && ln_dashed(p, i);
      dash_g += dg;
      dash_p += dp;
      if (cg != cp && ! dg && ! dp)
      {
        const std::vector<UChar_t> &o = cg ? p : g;
        const int x = i % w, y = i / w;
        bool near = false;
        for (int dy = -1; dy <= 1 && ! near; ++dy)
          for (int dx = -1; dx <= 1 && ! near; ++dx)
          {
            const int xx = x + dx, yy = y + dy;
            if (xx >= 0 && yy >= 0 && xx < w && yy < h) near = lit(o, (size_t) yy * w + xx);
          }
        one += ! near;
      }
      if ( ! cg || ! cp) continue;
      ++both;
      for (int c = 0; c < 3; ++c) { sum_g[c] += g[3*i + c]; sum_p[c] += p[3*i + c]; }
    }
    const double share = (double) one / (w * h);
    const bool   pass  = share <= ln_pov_max_share;
    printf("rnr_lines: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only, not within a pixel, %zu of %d (%.4f%%, "
           "max %.2f%%)  %s\n", n_g, n_p, one, w * h, 100 * share, 100 * ln_pov_max_share, pass ? "ok" : "FAILED");
    const double dash_d    = dash_g ? std::abs((double) dash_p - (double) dash_g) / dash_g : 1;
    const bool   pass_dash = dash_g > 0 && dash_d <= ln_pov_max_dash;
    printf("rnr_lines: POV-Ray dashed rings: GL %zu pixels, POV-Ray %zu (%.1f%% apart, max %.0f%%)  %s\n", dash_g,
           dash_p, 100 * dash_d, 100 * ln_pov_max_dash, pass_dash ? "ok" : "FAILED");
    double mean_d = both ? 0 : 255;
    for (int c = 0; c < 3 && both; ++c) mean_d = std::max(mean_d, std::abs(sum_g[c] - sum_p[c]) / both);
    const bool pass_mean = mean_d <= ln_pov_max_mean;
    printf("rnr_lines: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f (max %.0f levels "
           "apart)  %s\n", both, sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both,
           sum_p[2] / both, ln_pov_max_mean, pass_mean ? "ok" : "FAILED");
    return (pass ? 0 : 1) + (pass_dash ? 0 : 1) + (pass_mean ? 0 : 1);
  }

  void ln_clean()
  {
    if (ln_keep) return;
    for (const LnShot &s : ln_shots) gSystem->Unlink(ln_file(s.fName) + ".tga");
  }
}

void rnr_lines_tick()
{
  // As rnr_box.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, instanced_before = 0;
  static int       ln_failed = 0;
  static ULong64_t ln_pov_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(ln_cam);
    g_pupil->EmitCameraHomeRay();
    UseRenderables(false);
    UseInstancing(true);
    k = 1;
    return;
  }
  if (k == 1)
  {
    long n = 0;
    if (n_warm > 0)
    {
      FileStat_t st;
      if (gSystem->GetPathInfo(ln_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(ln_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(ln_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_lines: the pupil's size has settled; taking %zu pictures.\n", ln_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(ln_file(ln_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseInstancing(true);
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn(), instanced = InstancedDrawn();
    if (shot >= 0)
    {
      ln_shots[shot].fDrawn     = drawn - drawn_before;
      ln_shots[shot].fInstancedDrawn = instanced - instanced_before;
    }
    if (++shot >= (int) ln_shots.size())
    {
      ln_failed = ln_analyse();
      ln_clean();
      if (ln_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_lines.C", ln_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      ln_pov_before = SetRnrPov(ln_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(ln_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    LnShot &s = ln_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    UseRenderables(ln_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(true);
    instanced_before  = InstancedDrawn();
    g_pupil->EmitDumpImageRay(ln_file(ln_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == ln_pov_before && ++n_pov_wait < 30) return;
    ln_failed += SetRnrPov(0) == ln_pov_before ? 1 : ln_pov_compare();
    printf("rnr_lines: %s\n", ln_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_lines.C", ln_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_lines(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::theOne->AssertLibSet("Var1");
  Gled::AddCoreTask("rnr_lines.C");
  ln_only    = only ? only : "";
  ln_pov_dir = pov_dir ? pov_dir : "";

  ln_scene = new Scene("RnrLines");
  g_queen->CheckIn(ln_scene);
  g_queen->Add(ln_scene);
  g_scene = ln_scene;
  // The scene culls back faces, as the other proofs do; lines have no faces to cull.
  ZGlLightModel *cull = ln_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  ln_scene->SetRnrMod(cull);

  Lamp *sun = ln_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  ln_scene->Add(sun);
  ln_scene->GetGlobLamps()->Add(sun);

  // A grid lit with the plane's normal by the sun from the side.
  ZNode *grid = ln_group("Grid", 0);
  ln_rect(grid, "Grid rect", 0, 0, 0, 10, 6, 4, 3, 1, 0.8, 0.8, 0.5);

  ZNode *wide = ln_group("Wide", 100);
  ln_rect(wide, "Wide rect", 0, 0, 0, 8, 5, 4, 3, 3, 0.5, 0.8, 0.9);

  // Smoothed lines, in the transparent pass.
  ZGlBlending *aa = ln_lens<ZGlBlending>("Smooth");
  aa->SetBlendOp(ZRnrModBase::O_On);
  aa->SetAntiAliasOp(ZRnrModBase::O_On);
  aa->SetLineSmooth(true);
  ZNode *smooth_g = ln_group("Smooth", 200);
  ln_rect(ln_node(smooth_g, "Smooth scope", aa), "Smooth rect", 0, 0, 0, 8, 5, 4, 3, 2, 0.9, 0.6, 0.6);

  // A fader of the colour only. Its line width factor stays 1, because the state stack expects GL's width to be scaled
  // in a fader's scope and nothing scales it.
  ZGlColorFader *fader = ln_lens<ZGlColorFader>("Fader");
  fader->SetColorFac(1.3, 0.7, 0.8, 1);
  ZNode *faded_g = ln_group("Faded", 300);
  ln_rect(ln_node(faded_g, "Faded scope", fader), "Faded rect", 0, 0, 0, 8, 5, 4, 3, 1.5, 0.7, 0.7, 0.7);

  ZGlLightModel *unlit = ln_lens<ZGlLightModel>("Unlit");
  unlit->SetLightModelOp(ZRnrModBase::O_Off);
  ZNode *unlit_g = ln_group("Unlit", 400);
  ln_rect(ln_node(unlit_g, "Unlit scope", unlit), "Unlit rect", 0, 0, 0, 8, 5, 4, 3, 1, 0.6, 0.9, 0.5);

  // Two rects of one shape share their mesh and make an instanced draw; the third has a mesh of its own.
  ZNode *shared = ln_group("Shared", 500);
  ln_rect(shared, "Shared 1", -2.5, 0, 0, 6, 6, 2, 2, 1, 0.9, 0.7, 0.3);
  ln_rect(shared, "Shared 2", 0, 0, 0, 6, 6, 2, 2, 1, 0.3, 0.7, 0.9);
  ln_rect(shared, "Shared 3", 2.5, 0, 0, 6, 8, 2, 2, 1, 0.7, 0.9, 0.3);

  // Solid and stippled rings, each a loop of its own, never in an instanced draw; the smaller system has no solid ring.
  ZNode *orbits = ln_group("Orbits", 600);
  ln_solar(orbits, "Orbits 1", -1.2, 0, 0, 100, 0.8, 0.8, 0.8);
  ln_solar(orbits, "Orbits 2", 1.2, 0, 0, 80, 0.6, 0.8, 1);

  // Balls with their velocity lines; the next scene moves one ball, so its line must be rebuilt.
  ZNode *velocity = ln_group("Velocity", 700);
  SolarSystem *vss = ln_solar(velocity, "Velocity system", 0, 0, 0, 100, 0.8, 0.8, 0.8);
  CosmicBall *moving = ln_ball(vss, "Ball 1", 30, 10, 0, 0.6, 0.3, 0);
  ln_ball(vss, "Ball 2", -40, 30, 5, -0.2, -0.5, 0.1);
  ln_ball(vss, "Ball 3", 10, -60, -5, 0.4, -0.1, 0.2);

  // Balls with histories, drawn in the frame around them; one history has wrapped around its ring buffer.
  ZNode *history = ln_group("History", 800);
  for (int i = 0; i < 3; ++i)
  {
    CosmicBall *b = ln_lens<CosmicBall>(GForm("Comet %d", i));
    b->SetRadius(0.1);
    b->SetLOD(12);
    b->SetColor(0.9, 0.7 - 0.2 * i, 0.3 + 0.2 * i);
    b->ResizeHistory(24);
    const int n = i == 2 ? 40 : 12 + 6 * i;
    for (int j = 0; j < n; ++j)
    {
      const Double_t t = 0.15 * j;
      b->SetPos(-1.5 + 1.5 * i + 0.6 * std::cos(t), 0.6 * std::sin(t), 0.1 * j);
      b->StorePos();
    }
    history->Add(b);
  }

  // The stage and its chairs, lit with the normal GLU sets.
  ZNode *amphi_g = ln_group("Amphi", 900);
  Amphitheatre *amphi = ln_lens<Amphitheatre>("Amphitheatre");
  amphi->SetStageSides(9);
  amphi->SetStageRot(0.2);
  amphi->SetStageSize(1.2);
  amphi->SetChairSize(0.3);
  amphi->CreateChairs(2.5, 0, 0, 120, 7);
  amphi_g->Add(amphi);

  // The first thin seed has stretch and twist at its points, an offset and a scale of U and V, and a renormalised
  // length, which Render ignores for a thin seed. The second has two points and a DECAL image, as WS_demo.C's tubes.
  ZNode *seed_g = ln_group("Seed", 1100);
  ZImage *checker = ln_lens<ZImage>("Seed image");
  checker->SetFile(GForm("%s/demos/Geom1/checker_8.png", gSystem->Getenv("GLEDSYS")));
  checker->SetEnvMode(GL_MODULATE);
  checker->SetMagFilter(GL_LINEAR);
  checker->SetMinFilter(GL_LINEAR);
  checker->Load();
  WSSeed *wave = ln_lens<WSSeed>("Textured seed");
  wave->SetFat(false);
  wave->SetTLevel(12);
  wave->SetLineW(4);
  wave->SetColor(0.9, 0.9, 0.8);
  wave->SetTexture(checker);
  wave->SetTexUScale(1.7);
  wave->SetTexVScale(0.6);
  wave->SetTexUOffset(0.3);
  wave->SetTexVOffset(0.25);
  wave->SetRenormLen(true);
  wave->SetLength(7);
  seed_g->Add(wave);
  std::vector<WSPoint*> wave_pts;
  for (int i = 0; i < 6; ++i)
  {
    const Double_t x = -2.2 + 0.88 * i;
    wave_pts.push_back(ln_point(wave, x, 0.8 * std::sin(1.3 * x), 0.1 * i, 1, 1.04 * std::cos(1.3 * x), 0.5 + 0.3 * i,
                                0.15 * i - 0.3));
  }
  WSSeed *tube = ln_lens<WSSeed>("Two-point seed");
  tube->SetFat(false);
  tube->SetTLevel(30);
  tube->SetLineW(2);
  tube->SetColor(0.4, 0.8, 1);
  ZImage *decal = ln_lens<ZImage>("Tube image");
  decal->SetFile(GForm("%s/demos/Geom1/checker_4.png", gSystem->Getenv("GLEDSYS")));
  decal->Load();
  tube->SetTexture(decal);
  seed_g->Add(tube);
  ln_point(tube, -2, -1.3, 0, 1, 1, 1, 0);
  ln_point(tube, 2, -1.2, 0.5, 1, -1, 1, 0);

  // The scene for POV-Ray is unlit: a grid, rings and a history whose ball is not drawn.
  ZNode *pov_g = ln_group("Pov", 1000);
  ZNode *pov = ln_node(pov_g, "Pov scope", unlit);
  ln_rect(pov, "Pov rect", 0, 0, 0, 6, 4, 5, 3, 1, 0.6, 0.9, 0.5);
  ln_solar(pov, "Pov system", 0, 0.2, 0.3, 100, 0.9, 0.9, 0.7);
  CosmicBall *comet = ln_lens<CosmicBall>("Pov comet");
  comet->SetRnrSelf(false);
  comet->ResizeHistory(30);
  for (int j = 0; j < 30; ++j)
  {
    comet->SetPos(-1 + 0.07 * j, -0.8 + 0.3 * std::sin(0.4 * j), 0.5);
    comet->StorePos();
  }
  pov->Add(comet);

  ln_cam = ln_lens<ZNode>("Cam");
  ln_scene->Add(ln_cam);

  auto look = [](Float_t x) { ln_look(x, -4.5, 3.5, 90, -35); };
  ln_both("grid",     [=]() { ln_show(grid); look(0); }, 1, 1);
  ln_both("wide",     [=]() { ln_show(wide); look(100); }, 1, 1);
  ln_both("smooth",   [=]() { ln_show(smooth_g); look(200); }, 1, 0);
  ln_both("faded",    [=]() { ln_show(faded_g); look(300); }, 1, 1);
  ln_both("unlit",    [=]() { ln_show(unlit_g); look(400); }, 1, 1);
  ln_both("shared",   [=]() { ln_show(shared); look(500); }, 3, 2);
  ln_both("orbits",   [=]() { ln_show(orbits); look(600); }, 3, 0);
  ln_both("velocity", [=]() { ln_show(velocity); look(700); }, 6, 2);
  ln_both("moved",    [=]() { ln_show(velocity); look(700); GLensWriteHolder wlck(moving); moving->SetPos(-20, -40, 0); },
          6, 2);
  ln_both("history",  [=]() { ln_show(history); ln_look(800, -4, 2.5, 90, -25); }, 6, 6);
  ln_both("amphi",    [=]() { ln_show(amphi_g); ln_look(900, -4.5, 4, 90, -45); }, 8, 2);
  ln_both("seed",     [=]() { ln_show(seed_g); look(1100); }, 2, 2);
  // Moving a point moves the seed's request stamp, so the strip is filled again.
  WSPoint *moved_pt = wave_pts[2];
  auto move = [=]() { GLensWriteHolder wlck(moved_pt); moved_pt->SetPos(-0.4, 1, 0.6); };
  ln_both("seedmoved", [=]() { ln_show(seed_g); look(1100); move(); }, 2, 2);
  // The last scene goes to POV-Ray.
  ln_both("pov",      [=]() { ln_show(pov_g); look(1000); }, 4, 2);

  ln_keep = keep_dir != 0;
  ln_stem = GForm("%s/rnr_lines_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_lines_tick()", 1000, kTRUE);
  t->TurnOn();
}
