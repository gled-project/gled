// ZGeoNodes of simple_geo.root drawn as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in still
// scenes; compares the pictures. See test/README.md.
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
  struct RgShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    std::function<int()>  fCount;  // After the setup: the ZGeoNodes a render draws as renderables.
    Int_t                 fExpect = 0;
    ULong64_t             fDrawn  = 0;
    bool                  bCoverage = false; // Only pixels covered in one picture count.
    Int_t                 fTol;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    rg_tol       = 2;
  const double rg_max_share = 0.0005;
  // Smooth lines: llvmpipe smooths the edges of faces in line mode and GL_LINES apart by up to 5 levels.
  const int    rg_tol_aa    = 5;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C.
  const double rg_pov_max_share = 0.0002;

  std::vector<RgShot> rg_shots;
  TString        rg_stem, rg_only, rg_pov_dir;
  bool           rg_keep  = false;
  ZGeoNode      *rg_geo   = 0;
  ZGeoNode      *rg_copy  = 0; // A second import among the first's elements, shown by the scenes of copies.
  ZGlLightModel *rg_lm    = 0; // The geometry's, set by each scene.
  ZGlLightModel *rg_lines = 0; // Of a subtree drawn as lines among filled ones.
  ZGlBlending   *rg_aa    = 0;
  ZGlColorFader *rg_fader = 0;
  ZGlBlending   *rg_sorted = 0;     // Blending on, sorted in the transparent pass, no depth writes.
  ZRnrModList   *rg_fade_sorted = 0; // The fader and the sorted blending.
  Lamp          *rg_near  = 0;
  ZList         *rg_hold  = 0; // Keeps the mods that are linked and unlinked by the scenes.

  template<class T> T* rg_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZGeoNode* rg_node(const char* name, ZGeoNode* root = 0)
  {
    ZGeoNode *n = dynamic_cast<ZGeoNode*>((root ? root : rg_geo)->FindLensByPath(name));
    if ( ! n) printf("rnr_geo: no node %s.\n", name);
    return n;
  }

  // ZGeoNodes drawn under n: those with a mesh whose RnrSelf is on.
  int rg_count(ZNode* n)
  {
    int c = 0;
    ZGeoNode *g = dynamic_cast<ZGeoNode*>(n);
    if (g && g->GetRnrSelf())
    {
      GeoUserData *ud = dynamic_cast<GeoUserData*>(g->GetVolumeField());
      if (ud && ud->fMesh && ud->fMesh->fNPolys > 0) ++c;
    }
    if ( ! n->GetRnrElements()) return c;
    lpZGlass_t l;
    n->CopyList(l);
    for (ZGlass *x : l)
      if (ZNode *ch = dynamic_cast<ZNode*>(x)) c += rg_count(ch);
    return c;
  }

  // The geometry's light model: lit or not, the polygon modes, back faces culled or not, flat, two-sided.
  void rg_mode(bool lit, Int_t front, Int_t back, bool cull, bool flat = false, bool two_side = false)
  {
    GLensWriteHolder wlck(rg_lm);
    rg_lm->SetLightModelOp(lit ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
    rg_lm->SetLiMoTwoSide(two_side);
    rg_lm->SetShadeModelOp(ZRnrModBase::O_On);
    rg_lm->SetShadeModel(flat ? GL_FLAT : GL_SMOOTH);
    rg_lm->SetFrontMode(front);
    rg_lm->SetBackMode(back);
    rg_lm->SetFaceCullOp(cull ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
    rg_lm->SetFaceCullMode(GL_BACK);
  }

  // The magnet and its doors, which hide the rest when filled.
  void rg_shell(bool show, ZGeoNode* root = 0)
  {
    const char *names[] = { "L3MO_1", "L3DO_1", "L3DX_1", "L3O1_1", "L3O2_1", "L3O3_1", "L3O4_1" };
    for (const char *n : names)
    {
      ZGeoNode *g = rg_node(n, root);
      GLensWriteHolder wlck(g);
      g->SetRnrSelf(show);
    }
  }

  void rg_filled()
  {
    rg_mode(true, GL_FILL, GL_FILL, true);
    rg_shell(false);
  }

  // The depth test passes always: lines are drawn over each other in tree order.
  void rg_nodepth()
  {
    GLensWriteHolder wlck(rg_aa);
    rg_aa->SetDepthOp(ZRnrModBase::O_On);
    rg_aa->SetDepthFunc(GL_ALWAYS);
  }

  void rg_set_mod(ZNode* n, ZGlass* mod)
  {
    GLensWriteHolder wlck(n);
    n->SetRnrMod(mod);
  }

  // A node's alpha and its mod.
  void rg_alpha(const char* name, Float_t alpha, ZGlass* mod)
  {
    ZGeoNode *n = rg_node(name);
    rg_set_mod(n, mod);
    GLensWriteHolder wlck(n);
    ZColor c = n->GetColor();
    n->SetColor(c.r(), c.g(), c.b(), alpha);
  }

  // The space frame faded to alpha, blended in the transparent pass or not blended.
  void rg_fade_frame(Float_t alpha, bool sorted)
  {
    {
      GLensWriteHolder wlck(rg_fader);
      rg_fader->SetColorFac(1, 1, 1, alpha);
    }
    rg_set_mod(rg_node("B077_1"), sorted ? (ZGlass*) rg_fade_sorted : (ZGlass*) rg_fader);
  }

  // What the scenes before may have changed, back to the base: antialiasing, scale, mods on subtrees, alpha.
  void rg_reset()
  {
    {
      GLensWriteHolder wlck(rg_aa);
      rg_aa->SetAntiAliasOp(ZRnrModBase::O_Nop);
      rg_aa->SetBlendOp(ZRnrModBase::O_Nop);
      rg_aa->SetDepthOp(ZRnrModBase::O_Nop);
    }
    {
      GLensWriteHolder wlck(rg_geo);
      rg_geo->SetUseScale(false);
    }
    rg_set_mod(rg_node("B077_1"), 0);
    rg_shell(true);
    for (int i = 1; i <= 7; ++i) rg_alpha(GForm("RICH_%d", i), 1, 0);
    rg_alpha("TPC_1", 1, 0);
    GLensWriteHolder wlck2(rg_copy);
    rg_copy->SetRnrElements(false);
    rg_copy->SetPos(0, 0, 0);
  }

  // The copy shown, filled, at a place in the first's frame, in centimetres.
  void rg_show_copy(Float_t x, Float_t y, Float_t z)
  {
    rg_shell(false, rg_copy);
    GLensWriteHolder wlck(rg_copy);
    rg_copy->SetPos(x, y, z);
    rg_copy->SetRnrElements(true);
  }

  // Every node under n in one colour.
  void rg_colour_all(ZNode* n, Float_t r, Float_t g, Float_t b)
  {
    lpZGlass_t l;
    n->CopyList(l);
    for (ZGlass *x : l)
    {
      ZGeoNode *gn = dynamic_cast<ZGeoNode*>(x);
      if ( ! gn) continue;
      gn->SetColor(r, g, b, 1);
      rg_colour_all(gn, r, g, b);
    }
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  int rg_all() { return rg_count(rg_geo); }

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // rg_only is empty or names it among its words.
  void rg_both(const TString& name, std::function<void()> setup, std::function<int()> expect = rg_all,
               bool coverage = false, Int_t tol = rg_tol)
  {
    if ( ! rg_only.IsNull() && ! (" " + rg_only + " ").Contains(" " + name + " ")) return;
    RgShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fCount       = expect;
    s.bCoverage    = coverage;
    s.fTol         = tol;
    rg_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    rg_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString rg_file(const TString& name) { return rg_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool rg_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(rg_file(name) + ".tga", "rb");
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
  bool rg_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol, size_t* cover = 0)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! rg_read(a, pa) || ! rg_read(b, pb) || pa.size() != pb.size()) return false;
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

  const RgShot* rg_find(const TString& name)
  {
    for (const RgShot &s : rg_shots) if (s.fName == name) return &s;
    return 0;
  }

  int rg_analyse()
  {
    const int tol = rg_tol;
    int failed = 0;
    for (const RgShot &s : rg_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base   = s.fName(0, s.fName.Length() - 12);
      const RgShot *off    = rg_find(base + "_off");
      const int     expect = s.fExpect;
      // A render draws expect renderables; the scene can take more than one render.
      bool   pass = expect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % expect == 0;
      size_t over = 0, cover = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! rg_diff(off->fName, s.fName, over, dmax, npx, s.fTol, &cover)) pass = false;
      // Only renderables go to the transparent pass: the old way draws the sorted volumes in place.
      const bool   in_place = base == "alpha" || base == "seethrough" || base == "seethrough_pair";
      const double share    = (double) (s.bCoverage ? cover : over) / npx;
      if (share > rg_max_share && ! in_place) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_geo: %-16s off - renderables max %3d, over %d %5zu, covered in one %4zu of %zu (%s %.4f%%, max "
             "%.2f%%); renderables drawn %llu, %d a render%s  %s\n", base.Data(), dmax, s.fTol, over, cover, npx,
             s.bCoverage ? "covered" : "over", 100 * share, 100 * rg_max_share, (unsigned long long) s.fDrawn, expect,
             in_place ? "; the old way draws the blended in place, not compared" : "", pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "lines_renderables",  "litlines_renderables", "lighting on the lines" },
      { "nearlamp_renderables", "flatnear_renderables", "flat shading under a lamp close by" },
      { "filled_renderables", "both_renderables",     "a subtree as lines" },
      { "filled_renderables", "changed_renderables",  "a colour, a node hidden and a node's volume changed" },
      { "alpha_renderables",  "alpha_nomod_renderables", "blending of the volumes below alpha 1" },
      { "filled_renderables", "seethrough_renderables", "see-through volumes in front of opaque ones" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! rg_find(p.fA) || ! rg_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = rg_diff(p.fA, p.fB, over, dmax, npx, tol) && over > 100;
      if ( ! pass) ++failed;
      printf("rnr_geo: %-12s != %-12s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    // Pictures that must agree: alpha without a blending in the render state draws opaque, as any glass does.
    const Pair same[] = {
      { "filled_off", "alpha_nomod_off", "alpha below 1 without blending, the old way" },
      { "filled_renderables", "alpha_nomod_renderables", "alpha below 1 without blending, as renderables" },
    };
    for (const Pair &p : same)
    {
      if ( ! rg_find(p.fA) || ! rg_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = rg_diff(p.fA, p.fB, over, dmax, npx, tol) && (double) over / npx <= rg_max_share;
      if ( ! pass) ++failed;
      printf("rnr_geo: %-12s == %-12s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_geo: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool rg_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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
  int rg_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", rg_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! rg_read_tga(rg_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! rg_read_tga(rg_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_geo: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n", rg_pov_dir.Data());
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
    const bool   pass  = share <= rg_pov_max_share;
    printf("rnr_geo: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * rg_pov_max_share, pass ? "ok" : "FAILED");
    printf("rnr_geo: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f\n", both,
           sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both, sum_p[2] / both);
    return pass ? 0 : 1;
  }

  void rg_clean()
  {
    if (rg_keep) return;
    for (const RgShot &s : rg_shots) gSystem->Unlink(rg_file(s.fName) + ".tga");
  }
}

void rnr_geo_tick()
{
  // As rnr_tringula.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0;
  static int       rg_failed = 0;
  static ULong64_t rg_pov_before = 0;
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
      if (gSystem->GetPathInfo(rg_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rg_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rg_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_geo: the pupil's size has settled; %d ZGeoNodes drawn; taking %zu pictures.\n", rg_all(),
           rg_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(rg_file(rg_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn();
    if (shot >= 0) rg_shots[shot].fDrawn = drawn - drawn_before;
    if (++shot >= (int) rg_shots.size())
    {
      rg_failed = rg_analyse();
      rg_clean();
      if (rg_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_geo.C", rg_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      rg_pov_before = SetRnrPov(rg_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(rg_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    RgShot &s = rg_shots[shot];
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
    UseRenderables(rg_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    g_pupil->EmitDumpImageRay(rg_file(rg_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == rg_pov_before && ++n_pov_wait < 30) return;
    rg_failed += SetRnrPov(0) == rg_pov_before ? 1 : rg_pov_compare();
    printf("rnr_geo: %s\n", rg_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_geo.C", rg_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_geo(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("RootGeo");
  Gled::AddCoreTask("rnr_geo.C");
  rg_only    = only ? only : "";
  rg_pov_dir = pov_dir ? pov_dir : "";

  TGeoManager::Import(GForm("%s/demos/RootGeo/simple_geo.root", gSystem->Getenv("GLEDSYS")));

  Scene *sc = new Scene("RnrGeo");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  sc->SetUseOM(true);
  g_scene = sc;

  // The lamps of alice_simple.C, and one close by for the scene nearlamp.
  Lamp *l1 = rg_lens<Lamp>("Lamp1");
  l1->SetDrawLamp(false);
  l1->SetDiffuse(1, 1, 1);
  l1->SetAmbient(0.3, 0.3, 0.3);
  l1->SetLampScale(0);
  l1->SetPos(0, 12, 12);
  Lamp *l2 = rg_lens<Lamp>("Lamp2");
  l2->SetDrawLamp(false);
  l2->SetDiffuse(0.65, 0.35, 0.5);
  l2->SetAmbient(0, 0, 0);
  l2->SetLampScale(0);
  l2->SetPos(12, 12, 0);
  sc->Add(l1);
  sc->Add(l2);
  sc->GetGlobLamps()->Add(l1);
  sc->GetGlobLamps()->Add(l2);
  rg_near = rg_lens<Lamp>("Near lamp");
  rg_near->SetDrawLamp(false);
  rg_near->SetLampScale(1);
  rg_near->SetPos(2, 1.5, 2.5);
  rg_near->SetDiffuse(0.7, 0.6, 0.4);
  rg_near->SetLinAtt(0.3);
  rg_near->SetQuadAtt(0.1);

  // As alice_simple.C: the geometry scaled by OM -2 in a scene that uses OM.
  rg_geo = rg_lens<ZGeoNode>("Geometry");
  rg_geo->SetTNode(gGeoManager->GetTopNode());
  rg_geo->SetOM(-2);
  rg_geo->SetUseOM(true);
  rg_geo->SetScales(1.15, 0.85, 1.1);
  sc->Add(rg_geo);
  rg_geo->SetRnrSelf(false);
  rg_geo->ImportNodesRec(3);

  // The copy is an element of the geometry, so its nodes are drawn in the same batch as the first's: each mesh is an
  // instanced draw of two. It is in another colour, so that the one drawn first shows where they lie on each other.
  rg_copy = rg_lens<ZGeoNode>("Copy");
  rg_copy->SetTNode(gGeoManager->GetTopNode());
  rg_copy->SetOM(-2);
  rg_copy->SetUseOM(true);
  rg_geo->Add(rg_copy);
  rg_copy->SetRnrSelf(false);
  rg_copy->ImportNodesRec(3);
  rg_colour_all(rg_copy, 0.3, 0.85, 0.85);
  rg_copy->SetRnrElements(false);

  ZRnrModList *mods = rg_lens<ZRnrModList>("Geometry mods");
  rg_lm = rg_lens<ZGlLightModel>("Light model");
  rg_aa = rg_lens<ZGlBlending>("Antialias");
  mods->Add(rg_lm);
  mods->Add(rg_aa);
  rg_geo->SetRnrMod(mods);
  rg_geo->SetModSelf(false);
  rg_geo->SetModElements(true);

  rg_hold  = g_queen->AssertPath("var/rnr_geo", "ZList");
  rg_lines = rg_lens<ZGlLightModel>("Lines");
  rg_hold->Add(rg_lines);
  rg_lines->SetLightModelOp(ZRnrModBase::O_Off);
  rg_lines->SetShadeModelOp(ZRnrModBase::O_On);
  rg_lines->SetFrontMode(GL_LINE);
  rg_lines->SetBackMode(GL_LINE);
  rg_lines->SetFaceCullOp(ZRnrModBase::O_Off);
  rg_fader = rg_lens<ZGlColorFader>("Fader");
  rg_hold->Add(rg_fader);
  rg_sorted = rg_lens<ZGlBlending>("Sorted");
  rg_sorted->SetBlendOp(ZRnrModBase::O_On);
  rg_sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
  rg_sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
  rg_hold->Add(rg_sorted);
  rg_fade_sorted = rg_lens<ZRnrModList>("Fader and sorted");
  rg_fade_sorted->Add(rg_fader);
  rg_fade_sorted->Add(rg_sorted);
  rg_hold->Add(rg_fade_sorted);

  // As alice_simple.C: unlit, both faces as lines, none culled. Which of two lines on each other shows turns on the
  // last bit of depth: under the depth test only coverage counts, colours where the test always passes.
  rg_both("lines", []() { rg_reset(); rg_mode(false, GL_LINE, GL_LINE, false); }, rg_all, true);
  rg_both("lines_nodepth", []() { rg_reset(); rg_mode(false, GL_LINE, GL_LINE, false); rg_nodepth(); });
  rg_both("litlines", []() { rg_reset(); rg_mode(true, GL_LINE, GL_LINE, false); }, rg_all, true);
  rg_both("litlines_nodepth", []() { rg_reset(); rg_mode(true, GL_LINE, GL_LINE, false); rg_nodepth(); });
  // And with alice_simple.C's smooth lines, blended.
  rg_both("lines_aa", []()
  {
    rg_reset();
    rg_mode(false, GL_LINE, GL_LINE, false);
    rg_nodepth();
    GLensWriteHolder wlck(rg_aa);
    rg_aa->SetAntiAliasOp(ZRnrModBase::O_On);
    rg_aa->SetPointSize(4);
    rg_aa->SetBlendOp(ZRnrModBase::O_On);
  }, rg_all, false, rg_tol_aa);
  // Lines that light by face, or by a face's last corner, and faces in line mode partly culled or partly
  // filled: drawn the old way.
  rg_both("twoside",     []() { rg_reset(); rg_mode(true, GL_LINE, GL_LINE, false, false, true); }, []() { return 0; });
  rg_both("flatlines",   []() { rg_reset(); rg_mode(true, GL_LINE, GL_LINE, false, true); },        []() { return 0; });
  rg_both("culledlines", []() { rg_reset(); rg_mode(false, GL_LINE, GL_LINE, true); },              []() { return 0; });
  rg_both("mixed",       []() { rg_reset(); rg_mode(true, GL_LINE, GL_FILL, false); },              []() { return 0; });
  rg_both("filled", []() { rg_reset(); rg_filled(); });
  rg_both("flat",   []() { rg_reset(); rg_mode(true, GL_FILL, GL_FILL, true, true); rg_shell(false); });
  // The space frame as unlit lines among filled volumes.
  rg_both("both", []() { rg_reset(); rg_filled(); rg_set_mod(rg_node("B077_1"), rg_lines); });
  rg_both("fader", []()
  {
    rg_reset();
    rg_filled();
    {
      GLensWriteHolder wlck(rg_fader);
      rg_fader->SetColorFac(1.3, 0.7, 0.8, 1);
    }
    rg_set_mod(rg_node("B077_1"), rg_fader);
  });
  // A volume at alpha 0.5 and the space frame faded to alpha 0.6, under a sorted blending: in the transparent pass.
  rg_both("alpha", []()
  {
    rg_reset();
    rg_filled();
    rg_fade_frame(0.6, true);
    rg_alpha("RICH_3", 0.5, rg_sorted);
  });
  // The same without a blending in their render states: drawn opaque.
  rg_both("alpha_nomod", []() { rg_reset(); rg_filled(); rg_fade_frame(0.6, false); rg_alpha("RICH_3", 0.5, 0); });
  // See-through volumes earlier in tree order than the opaque space frame behind them.
  rg_both("seethrough", []()
  {
    rg_reset();
    rg_filled();
    for (int i = 1; i <= 7; ++i) rg_alpha(GForm("RICH_%d", i), 0.4, rg_sorted);
  });
  // Two see-through volumes over each other, the space frame and the TPC: the order by depth decides.
  rg_both("seethrough_pair", []()
  {
    rg_reset();
    rg_filled();
    rg_fade_frame(0.5, true);
    rg_alpha("TPC_1", 0.5, rg_sorted);
  });
  // A scale that is not uniform, on top of the OM.
  rg_both("scaled", []()
  {
    rg_reset();
    rg_filled();
    GLensWriteHolder wlck(rg_geo);
    rg_geo->SetUseScale(true);
  });
  rg_both("nearlamp", [sc]()
  {
    rg_reset();
    rg_filled();
    sc->Add(rg_near);
    sc->GetGlobLamps()->Add(rg_near);
  });
  rg_both("flatnear", []() { rg_reset(); rg_mode(true, GL_FILL, GL_FILL, true, true); rg_shell(false); });
  // Instanced draws of two: the copy beside the first, and on it, where the first drawn wins the depth test in both
  // ways.
  rg_both("copies", []() { rg_reset(); rg_filled(); rg_show_copy(700, -900, -300); });
  rg_both("copies_coincident", []() { rg_reset(); rg_filled(); rg_show_copy(0, 0, 0); });

  // Between renders: a colour changed, a node hidden, and a node given another volume, so another mesh.
  rg_both("changed", []()
  {
    rg_reset();
    rg_filled();
    ZGeoNode *phos = rg_node("PHOS_2");
    {
      GLensWriteHolder wlck(phos);
      phos->SetColor(0.9, 0.3, 0.1, 1);
    }
    ZGeoNode *rich = rg_node("RICH_5");
    {
      GLensWriteHolder wlck(rich);
      rich->SetRnrSelf(false);
    }
    // A sector of the space frame becomes a cylinder of the TPC.
    ZGeoNode *frame = rg_node("B077_1/B076_1"), *tpc = rg_node("TPC_1/TICC_1");
    GLensWriteHolder wlck(frame);
    frame->SetTNode(tpc->GetTNode());
    frame->AssertUserData();
  });

  ZNode *cam = rg_lens<ZNode>("Cam");
  sc->Add(cam);
  // The default camera of alice_simple.C.
  cam->SetPos(7, 4, 7);
  cam->SetRotByDegrees(180, -45, 90);
  cam->RotateLF(3, 1, 22 * TMath::DegToRad());

  rg_keep = keep_dir != 0;
  rg_stem = GForm("%s/rnr_geo_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(80);
  TTimer *t = new TTimer("rnr_geo_tick()", 1000, kTRUE);
  t->TurnOn();
}
