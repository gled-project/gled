// WGlMarkers as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in still scenes at a held frame
// time; compares the pictures and counts the renderables and instanced draws. See test/README.md.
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
// In GledCore: every driver's frame time held, and the head put where a test wants it.
namespace gled { void SetRnrFrameTime(Double_t t); void SetRnrHead(Bool_t on, Double_t x, Double_t y, Double_t z); }

namespace
{
  struct MkShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    Int_t                 fExpect, fInstanced; // Renderables and instanced draws of a render.
    ULong64_t             fDrawn = 0, fInstancedDrawn = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    mk_tol       = 2;
  const double mk_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C; levels apart in the mean colour of
  // pixels covered in both, which shows blending that coverage does not.
  const double mk_pov_max_share = 0.0002;
  const double mk_pov_max_mean  = 3;

  std::vector<MkShot> mk_shots;
  TString        mk_stem, mk_only, mk_pov_dir;
  bool           mk_keep = false;
  Scene         *mk_scene = 0;
  ZNode         *mk_cam   = 0;
  std::vector<ZNode*> mk_groups;            // Shown one at a time.

  template<class T> T* mk_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* mk_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = mk_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  WGlMarker* mk_mark(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t r, Float_t g, Float_t b,
                     Int_t lod = 16)
  {
    WGlMarker *m = mk_lens<WGlMarker>(name);
    m->SetPos(x, y, z);
    m->SetColor(r, g, b);
    m->SetLOD(lod);
    m->SetRegion(1.2);
    m->SetRegionBelow(1);
    m->SetRegionAbove(1.5);
    l->Add(m);
    return m;
  }

  ZNode* mk_group(const char* name, Float_t x)
  {
    ZNode *n = mk_node(mk_scene, name);
    n->SetPos(x, 0, 0);
    mk_groups.push_back(n);
    return n;
  }

  // Only the group named is drawn.
  void mk_show(ZNode* shown)
  {
    for (ZNode *g : mk_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == shown);
    }
  }

  void mk_look(Float_t x, Float_t y, Float_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(mk_cam);
    mk_cam->SetPos(x, y, z);
    mk_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // mk_only is empty or names it among its words.
  void mk_both(const TString& name, std::function<void()> setup, Int_t expect, Int_t instanced)
  {
    if ( ! mk_only.IsNull() && ! (" " + mk_only + " ").Contains(" " + name + " ")) return;
    MkShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    s.fInstanced   = instanced;
    mk_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    mk_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString mk_file(const TString& name) { return mk_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool mk_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(mk_file(name) + ".tga", "rb");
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
  bool mk_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! mk_read(a, pa) || ! mk_read(b, pb) || pa.size() != pb.size()) return false;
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

  const MkShot* mk_find(const TString& name)
  {
    for (const MkShot &s : mk_shots) if (s.fName == name) return &s;
    return 0;
  }

  int mk_analyse()
  {
    int failed = 0;
    for (const MkShot &s : mk_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const MkShot *off  = mk_find(base + "_off");
      // A render draws fExpect renderables in fInstanced instanced draws; the scene can take more than one render.
      const ULong64_t renders = s.fExpect > 0 ? s.fDrawn / s.fExpect : 0;
      bool   pass = s.fExpect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      pass = pass && s.fInstancedDrawn == renders * s.fInstanced;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! mk_diff(off->fName, s.fName, over, dmax, npx, mk_tol)) pass = false;
      // Only renderables go to the transparent pass: the old way draws the sorted puffs and markers in place.
      const bool   in_place = base == "sorted";
      const double share    = (double) over / npx;
      if (share > mk_max_share && ! in_place) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_marker: %-11s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables drawn "
             "%llu, %d a render; instanced draws %llu, %d a render%s  %s\n",
             base.Data(), dmax, mk_tol, over, npx, 100 * share,
             100 * mk_max_share, (unsigned long long) s.fDrawn, s.fExpect, (unsigned long long) s.fInstancedDrawn,
             s.fInstanced, in_place ? "; the old way draws the blended in place, not compared" : "",
             pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "outside_renderables", "head_renderables",   "the head put in a region, the camera not" },
      { "outside_renderables", "later_renderables",  "a later frame time" },
      { "scaled_renderables",  "scaledout_renderables", "the head out of the region by the frame's scale, the camera "
                                                        "in" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! mk_find(p.fA) || ! mk_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = mk_diff(p.fA, p.fB, over, dmax, npx, mk_tol) && over > 100;
      if ( ! pass) ++failed;
      printf("rnr_marker: %-12s != %-12s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, mk_tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_marker: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool mk_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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
  int mk_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", mk_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! mk_read_tga(mk_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! mk_read_tga(mk_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_marker: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n",
             mk_pov_dir.Data());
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
    const bool   pass  = share <= mk_pov_max_share;
    printf("rnr_marker: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * mk_pov_max_share, pass ? "ok" : "FAILED");
    double mean_d = both ? 0 : 255;
    for (int c = 0; c < 3 && both; ++c) mean_d = std::max(mean_d, std::abs(sum_g[c] - sum_p[c]) / both);
    const bool pass_mean = mean_d <= mk_pov_max_mean;
    printf("rnr_marker: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f (max %.0f levels "
           "apart)  %s\n", both, sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both,
           sum_p[2] / both, mk_pov_max_mean, pass_mean ? "ok" : "FAILED");
    return (pass ? 0 : 1) + (pass_mean ? 0 : 1);
  }

  void mk_clean()
  {
    if (mk_keep) return;
    for (const MkShot &s : mk_shots) gSystem->Unlink(mk_file(s.fName) + ".tga");
  }
}

void rnr_marker_tick()
{
  // As rnr_box.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, instanced_before = 0;
  static int       mk_failed = 0;
  static ULong64_t mk_pov_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(mk_cam);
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
      if (gSystem->GetPathInfo(mk_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(mk_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(mk_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_marker: the pupil's size has settled; taking %zu pictures.\n", mk_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(mk_file(mk_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseInstancing(true);
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn(), instanced = InstancedDrawn();
    if (shot >= 0)
    {
      mk_shots[shot].fDrawn     = drawn - drawn_before;
      mk_shots[shot].fInstancedDrawn = instanced - instanced_before;
    }
    if (++shot >= (int) mk_shots.size())
    {
      mk_failed = mk_analyse();
      mk_clean();
      if (mk_pov_dir.IsNull())
      {
        SetRnrFrameTime(-1);
        SetRnrHead(false, 0, 0, 0);
        Gled::CoreTaskFinished("rnr_marker.C", mk_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      mk_pov_before = SetRnrPov(mk_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(mk_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    MkShot &s = mk_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    UseRenderables(mk_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(true);
    instanced_before  = InstancedDrawn();
    g_pupil->EmitDumpImageRay(mk_file(mk_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == mk_pov_before && ++n_pov_wait < 30) return;
    mk_failed += SetRnrPov(0) == mk_pov_before ? 1 : mk_pov_compare();
    printf("rnr_marker: %s\n", mk_failed ? "FAILED" : "all passed, POV-Ray too");
    SetRnrFrameTime(-1);
    SetRnrHead(false, 0, 0, 0);
    Gled::CoreTaskFinished("rnr_marker.C", mk_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_marker(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_marker.C");
  mk_only    = only ? only : "";
  mk_pov_dir = pov_dir ? pov_dir : "";

  // The pulse at 0.85 outside and 0.88 inside; the same time in both ways.
  const Double_t t0 = 1000.288;
  SetRnrFrameTime(t0);

  mk_scene = new Scene("RnrMarker");
  g_queen->CheckIn(mk_scene);
  g_queen->Add(mk_scene);
  g_scene = mk_scene;
  // Back faces culled, as in the other proofs; the markers' parts cull as they choose.
  ZGlLightModel *cull = mk_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  mk_scene->SetRnrMod(cull);

  Lamp *sun = mk_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  mk_scene->Add(sun);
  mk_scene->GetGlobLamps()->Add(sun);

  // Three markers of several levels of detail, regions shown.
  ZNode *row = mk_group("Row", 0);
  mk_mark(row, "Left", -3, 0, 1.5, 1, 0.75, 0.2, 16);
  mk_mark(row, "Middle", 0, 0, 1.5, 0.3, 0.8, 1, 12);
  mk_mark(row, "Right", 3, 0, 1.5, 0.5, 1, 0.4, 24);

  // Regions not shown: of opacity 0, and narrower than the sphere. Drawn in place.
  ZNode *off = mk_group("Off", 100);
  mk_mark(off, "Clear", -1.5, 0, 1.5, 1, 0.4, 0.6)->SetRegionAlpha(0);
  mk_mark(off, "Narrow", 1.5, 0, 1.5, 0.6, 0.4, 1)->SetRegion(0.2);

  // Without a pulse.
  ZNode *still = mk_group("Still", 200);
  mk_mark(still, "Still 1", -1.5, 0, 1.5, 1, 0.75, 0.2)->SetPulse(0);
  mk_mark(still, "Still 2", 1.5, 0, 1.5, 0.3, 0.8, 1)->SetPulse(0);

  // Under a colour fader, alpha included.
  ZGlColorFader *fader = mk_lens<ZGlColorFader>("Fader");
  fader->SetColorFac(1.3, 0.7, 0.8, 0.6);
  ZNode *faded_g = mk_group("Faded", 300);
  ZNode *faded = mk_node(faded_g, "Faded scope", fader);
  mk_mark(faded, "Faded 1", -1.5, 0, 1.5, 0.8, 0.8, 0.8);
  mk_mark(faded, "Faded 2", 1.5, 0, 1.5, 0.4, 0.9, 0.5);

  // In a frame scaled (1.5, 0.8, 1.2); the camera is in the region by the marker's frame, not by distance.
  ZNode *scaled_g = mk_group("Scaled", 400);
  ZNode *scaled = mk_node(scaled_g, "Scaled frame");
  scaled->SetScales(1.5, 0.8, 1.2);
  scaled->SetUseScale(true);
  mk_mark(scaled, "Scaled marker", 0, 0, 1.25, 1, 0.6, 0.3);

  // Seen from below, the ring's under side.
  ZNode *below = mk_group("Below", 500);
  mk_mark(below, "Above us", 0, 0, 1.5, 0.4, 0.7, 1);

  // A large sphere over its ring, and a marker behind it: the sphere writes depth.
  ZNode *depth = mk_group("Depth", 600);
  WGlMarker *big = mk_mark(depth, "Big", 0, 0, 1.5, 1, 0.6, 0.4, 20);
  big->SetRadius(1);
  big->SetRegion(1.3);
  big->SetRegionBelow(1.3);
  mk_mark(depth, "Behind", 0.8, 3, 1.5, 0.4, 0.8, 0.6);

  // Among puffs of the transparent pass, sorted by depth together.
  ZGlBlending *sorted = mk_lens<ZGlBlending>("Sorted");
  sorted->SetBlendOp(ZRnrModBase::O_On);
  sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
  sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *mixed_g = mk_group("Mixed", 700);
  ZNode *mixed = mk_node(mixed_g, "Sorted scope", sorted);
  for (int i = 0; i < 3; ++i)
  {
    SMorph *p = mk_lens<SMorph>(GForm("Puff %d", i));
    p->SetTLevel(8);
    p->SetPLevel(12);
    p->SetScales(0.9, 0.9, 0.6);
    p->SetUseScale(true);
    p->SetPos(-2.5 + 2.5 * i, 1.5 * (i % 2), 1.6);
    p->SetColor(0.9, 0.9, 1, 0.5);
    mixed->Add(p);
  }
  mk_mark(mixed, "Mixed 1", -1.2, 0.8, 1.5, 1, 0.75, 0.2);
  mk_mark(mixed, "Mixed 2", 1.3, -0.5, 1.5, 0.3, 0.8, 1);

  // The camera inside a large sphere: culled from inside, as is the wall; the ring below.
  ZNode *insph = mk_group("Insphere", 800);
  WGlMarker *huge = mk_mark(insph, "Huge", 0, 0, 1.5, 0.9, 0.5, 0.5);
  huge->SetRadius(2);
  huge->SetRegion(3);

  // In the opaque pass under a scope that culls nothing, fills both faces and writes no depth, a marker without a
  // region, then an open tube and two spheres: the sphere's own state given back, the tube's inside shows and the
  // far sphere is drawn over the near one.
  ZGlLightModel *nocull = mk_lens<ZGlLightModel>("No cull");
  nocull->SetFaceCullOp(ZRnrModBase::O_Off);
  nocull->SetShadeModelOp(ZRnrModBase::O_On);
  nocull->SetFrontMode(GL_FILL);
  nocull->SetBackMode(GL_FILL);
  ZGlBlending *nodepth = mk_lens<ZGlBlending>("No depth writes");
  nodepth->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *leak_g = mk_group("Leak", 1000);
  ZNode *leak = mk_node(mk_node(leak_g, "No cull scope", nocull), "No depth writes scope", nodepth);
  mk_mark(leak, "Opaque", -2, 0, 1.5, 1, 0.6, 0.3)->SetRegionAlpha(0);
  Cylinder *tube = mk_lens<Cylinder>("Tube");
  tube->SetPos(0, 0, 0.4);
  tube->SetHeight(1.2);
  tube->SetROutBase(0.8);
  tube->SetROutTop(0.8);
  tube->SetLodPhi(16);
  tube->SetRnrDisks(false);
  tube->SetColor(0.6, 0.8, 0.5);
  leak->Add(tube);
  for (int i = 0; i < 2; ++i)
  {
    Sphere *s = mk_lens<Sphere>(i ? "Far" : "Near");
    s->SetPos(2 + 0.7 * i, -0.6 + 1.6 * i, 1.4);
    s->SetRadius(0.6);
    s->SetLOD(16);
    s->SetColor(i ? 0.4 : 1, 0.5, i ? 1 : 0.4);
    leak->Add(s);
  }

  // For POV-Ray: three markers with their regions.
  ZNode *pov = mk_group("Pov", 900);
  mk_mark(pov, "Pov 1", -3, 0, 1.5, 1, 0.75, 0.2);
  mk_mark(pov, "Pov 2", 0, 1, 1.5, 0.3, 0.8, 1);
  mk_mark(pov, "Pov 3", 3, 0, 1.5, 0.5, 1, 0.4);

  mk_cam = mk_lens<ZNode>("Cam");
  mk_scene->Add(mk_cam);

  auto reset = [=]()
  {
    SetRnrFrameTime(t0);
    SetRnrHead(false, 0, 0, 0);
  };
  auto look_row = []() { mk_look(0, -8, 3, 90, -12); };

  mk_both("outside", [=]() { reset(); mk_show(row); look_row(); }, 9, 0);
  mk_both("inside", [=]() { reset(); mk_show(row); mk_look(0, -1, 1.9, 90, -30); }, 9, 0);
  // The camera outside, the head in the middle region.
  mk_both("head", [=]() { reset(); mk_show(row); look_row(); SetRnrHead(true, 0.2, -0.3, 1.7); }, 9, 0);
  mk_both("later", [=]() { reset(); mk_show(row); look_row(); SetRnrFrameTime(t0 + 0.4); }, 9, 0);
  mk_both("regionoff", [=]() { reset(); mk_show(off); mk_look(100, -6, 2.5, 90, -10); }, 2, 0);
  mk_both("pulse0", [=]() { reset(); mk_show(still); mk_look(200, -7, 3, 90, -12); }, 6, 0);
  mk_both("faded", [=]() { reset(); mk_show(faded_g); mk_look(300, -7, 3, 90, -12); }, 6, 0);
  mk_both("scaled", [=]() { reset(); mk_show(scaled_g); mk_look(401.4, 0.1, 1.9, 180, -12); }, 3, 0);
  // The head out of the region. The camera of scaled is in it by the frame's scale only: without the scale both
  // are out, and the two pictures alike.
  mk_both("scaledout", [=]() { reset(); mk_show(scaled_g); mk_look(401.4, 0.1, 1.9, 180, -12);
                               SetRnrHead(true, 401.4, 1.1, 1.9); }, 3, 0);
  mk_both("below", [=]() { reset(); mk_show(below); mk_look(500, -3.5, -1.2, 90, 35); }, 3, 0);
  mk_both("depth", [=]() { reset(); mk_show(depth); mk_look(600, -2.2, 6.5, 90, -68); }, 6, 0);
  // Puffs 0 and 2, at one depth, come together in the order: one instanced draw. Mixed 1 lies between them and Puff 1.
  mk_both("sorted", [=]() { reset(); mk_show(mixed_g); mk_look(700, -7, 2.5, 90, -8); }, 9, 1);
  mk_both("insphere", [=]() { reset(); mk_show(insph); mk_look(800, -0.5, 1.6, 90, -40); }, 3, 0);
  mk_both("leak", [=]() { reset(); mk_show(leak_g); mk_look(1000.3, -4.2, 3.4, 90, -25); }, 4, 1);
  // The last scene goes to POV-Ray.
  mk_both("pov", [=]() { reset(); mk_show(pov); mk_look(900, -8, 3, 90, -12); }, 9, 0);

  mk_keep = keep_dir != 0;
  mk_stem = GForm("%s/rnr_marker_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_marker_tick()", 1000, kTRUE);
  t->TurnOn();
}
