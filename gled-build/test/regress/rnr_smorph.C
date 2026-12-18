// SMorphs as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in still scenes, and adjacent draws
// instanced under render states that are not opaque, in place and in the transparent pass; compares the pictures and
// counts the instanced draws. See test/README.md.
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
  struct RmShot
  {
    TString               fName;   // Of the picture: <scene>_<renderables|noinstancing|off>.
    bool                  bRenderables, bInstancing;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    Int_t                 fExpect, fInstanced; // Renderables and instanced draws of a render.
    Int_t                 fPovObjects;    // Objects in the POV-Ray file the render writes; -1 for no file.
    ULong64_t             fDrawn = 0, fInstancedDrawn = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    rm_tol       = 2;
  const double rm_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C.
  const double rm_pov_max_share = 0.0002;

  std::vector<RmShot> rm_shots;
  TString        rm_stem, rm_only, rm_pov_dir;
  bool           rm_keep = false;
  Scene         *rm_scene = 0;
  ZNode         *rm_cam   = 0;
  Lamp          *rm_near  = 0;
  std::vector<ZNode*> rm_groups;            // Shown one at a time.
  ZGlLightModel *rm_near_lm = 0;

  template<class T> T* rm_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* rm_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = rm_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  SMorph* rm_morph(ZList* l, const char* name, Int_t tl, Int_t pl, Float_t r, Float_t g, Float_t b, Float_t a = 1)
  {
    SMorph *m = rm_lens<SMorph>(name);
    m->SetTLevel(tl);
    m->SetPLevel(pl);
    m->SetColor(r, g, b, a);
    if (l) l->Add(m);
    return m;
  }

  ZNode* rm_group(const char* name, Float_t x)
  {
    ZNode *n = rm_node(rm_scene, name);
    n->SetPos(x, 0, 0);
    rm_groups.push_back(n);
    return n;
  }

  void rm_show(ZNode* shown)
  {
    for (ZNode *g : rm_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == shown);
    }
  }

  void rm_look(Float_t x, Float_t y, Float_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(rm_cam);
    rm_cam->SetPos(x, y, z);
    rm_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  void rm_near_lamp(bool on, Float_t x = 0, Float_t y = 0, Float_t z = 0)
  {
    {
      GLensWriteHolder wlck(rm_near);
      rm_near->SetPos(x, y, z);
    }
    rm_scene->GetGlobLamps()->RemoveAll(rm_near);
    if (on) rm_scene->GetGlobLamps()->Add(rm_near);
  }

  void rm_set_shade(bool flat)
  {
    GLensWriteHolder wlck(rm_near_lm);
    rm_near_lm->SetShadeModel(flat ? GL_FLAT : GL_SMOOTH);
  }

  ZGlBlending* rm_blending(const char* name, ZGlBlending::RnrAlgo_e algo, bool depth_writes,
                           Int_t dst = GL_ONE_MINUS_SRC_ALPHA)
  {
    ZGlBlending *b = rm_lens<ZGlBlending>(name);
    b->SetBlendOp(ZRnrModBase::O_On);
    b->SetRnrAlgo(algo);
    b->SetDepthMaskOp(depth_writes ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
    if (dst != GL_ONE_MINUS_SRC_ALPHA) b->SetBDstFac(dst);
    return b;
  }

  // As coaster.C's light models: lit or not, both faces filled and none culled.
  ZGlLightModel* rm_two_sided(const char* name, bool lit)
  {
    ZGlLightModel *lm = rm_lens<ZGlLightModel>(name);
    lm->SetLightModelOp(lit ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
    if (lit) lm->SetLiMoTwoSide(true);
    lm->SetShadeModelOp(ZRnrModBase::O_On);
    lm->SetFaceCullOp(ZRnrModBase::O_Off);
    return lm;
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  enum { RM_NoInstancing = 1 };

  // A scene drawn the renderables way first, with RM_NoInstancing also without instancing, then the old way; setup runs
  // before the first. Taken only when rm_only is empty or names it among its words. pov_objects >= 0 makes the first
  // render write a POV-Ray file, which must hold that many objects.
  void rm_both(const TString& name, std::function<void()> setup, Int_t expect, Int_t instanced, int flags = 0,
               Int_t pov_objects = -1)
  {
    if ( ! rm_only.IsNull() && ! (" " + rm_only + " ").Contains(" " + name + " ")) return;
    RmShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = s.bInstancing = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    s.fInstanced   = instanced;
    s.fPovObjects  = pov_objects;
    rm_shots.push_back(s);
    s.fSetup       = {};
    s.fPovObjects  = -1;
    if (flags & RM_NoInstancing)
    {
      s.fName = name + "_noinstancing";
      s.bInstancing = false;
      s.fInstanced = 0;
      rm_shots.push_back(s);
    }
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.bInstancing = true;
    rm_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString rm_file(const TString& name) { return rm_stem + "_" + name; }
  TString rm_pov_file(const TString& name) { return rm_file(name) + "_pov/scene.pov"; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool rm_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(rm_file(name) + ".tga", "rb");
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
  bool rm_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! rm_read(a, pa) || ! rm_read(b, pb) || pa.size() != pb.size()) return false;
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

  const RmShot* rm_find(const TString& name)
  {
    for (const RmShot &s : rm_shots) if (s.fName == name) return &s;
    return 0;
  }

  // The objects PovWriter wrote, from the first line of its scene file; -1 when there is none.
  long rm_pov_objects(const TString& file)
  {
    FILE *fp = fopen(file, "r");
    if ( ! fp) return -1;
    long n = -1;
    if (fscanf(fp, "// A render of a Gled pupil, written by PovWriter: %ld objects", &n) != 1) n = -1;
    fclose(fp);
    return n;
  }

  int rm_analyse()
  {
    int failed = 0;
    for (const RmShot &s : rm_shots)
    {
      if ( ! s.bRenderables) continue;
      const bool    instancing = s.bInstancing;
      const TString base       = s.fName(0, s.fName.Last('_'));
      // A scene with instancing against the old way; without instancing against the scene with instancing, which draws
      // by the same program and must equal it.
      const RmShot *ref        = rm_find(base + (instancing ? "_off" : "_renderables"));
      // A render draws fExpect renderables in fInstanced instanced draws; the scene can take more than one render.
      const ULong64_t renders = s.fExpect > 0 ? s.fDrawn / s.fExpect : 0;
      bool   pass = s.fExpect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      pass = pass && s.fInstancedDrawn == renders * s.fInstanced;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! ref || ! rm_diff(ref->fName, s.fName, over, dmax, npx, instancing ? rm_tol : 0)) pass = false;
      // Only renderables go to the transparent pass: the old way draws the sorted puffs in place.
      const bool   in_place = instancing && base == "kinds";
      const double share    = (double) over / npx;
      if (instancing ? share > rm_max_share && ! in_place : over > 0) pass = false;
      TString pov;
      if (s.fPovObjects >= 0)
      {
        const long n = rm_pov_objects(rm_pov_file(base));
        if (n != s.fPovObjects) pass = false;
        pov.Form("; POV-Ray objects %ld, %d expected", n, s.fPovObjects);
      }
      if ( ! pass) ++failed;
      if (instancing)
        printf("rnr_smorph: %-10s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables "
               "drawn %llu, %d a render; instanced draws %llu, %d a render%s%s  %s\n",
               base.Data(), dmax, rm_tol, over, npx,
               100 * share, 100 * rm_max_share, (unsigned long long) s.fDrawn, s.fExpect,
               (unsigned long long) s.fInstancedDrawn, s.fInstanced, pov.Data(),
               in_place ? "; the old way draws the blended in place, not compared" : "", pass ? "ok" : "FAILED");
      else
        printf("rnr_smorph: %-10s renderables - noinstancing max %3d, %zu pixels differ (none may); renderables drawn "
               "%llu, %d a render; instanced draws %llu  %s\n",
               base.Data(), dmax, over, (unsigned long long) s.fDrawn, s.fExpect,
               (unsigned long long) s.fInstancedDrawn, pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "nearlamp_renderables",  "flatnear_renderables", "flat shading under a lamp close by" },
      { "unchanged_renderables", "changed_renderables",  "a twist, a level and a colour changed" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! rm_find(p.fA) || ! rm_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = rm_diff(p.fA, p.fB, over, dmax, npx, rm_tol) && over > 100;
      if ( ! pass) ++failed;
      printf("rnr_smorph: %-13s != %-13s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, rm_tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_smorph: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool rm_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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
  int rm_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", rm_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! rm_read_tga(rm_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! rm_read_tga(rm_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_smorph: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n",
             rm_pov_dir.Data());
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
    const bool   pass  = share <= rm_pov_max_share;
    printf("rnr_smorph: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * rm_pov_max_share, pass ? "ok" : "FAILED");
    printf("rnr_smorph: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f\n", both,
           sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both, sum_p[2] / both);
    return pass ? 0 : 1;
  }

  void rm_clean()
  {
    if (rm_keep) return;
    for (const RmShot &s : rm_shots)
    {
      gSystem->Unlink(rm_file(s.fName) + ".tga");
      if (s.fPovObjects >= 0)
        gSystem->Exec(GForm("rm -rf '%s'", (rm_file(s.fName(0, s.fName.Last('_'))) + "_pov").Data()));
    }
  }
}

void rnr_smorph_tick()
{
  // As rnr_box.C: per shot, run its setup and set the switches in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, instanced_before = 0, pov_before = 0;
  static int       rm_failed = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(rm_cam);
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
      if (gSystem->GetPathInfo(rm_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rm_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rm_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_smorph: the pupil's size has settled; taking %zu pictures.\n", rm_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it, and its POV-Ray file by the first render
    // after the request: wait for them, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && n_wait++ < 30)
    {
      if (gSystem->AccessPathName(rm_file(rm_shots[shot].fName) + ".tga")) return;
      if (rm_shots[shot].fPovObjects >= 0 && SetRnrPov(0) == pov_before) return;
    }
    n_wait = 0;
    UseInstancing(true);
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn(), instanced = InstancedDrawn();
    if (shot >= 0)
    {
      rm_shots[shot].fDrawn     = drawn - drawn_before;
      rm_shots[shot].fInstancedDrawn = instanced - instanced_before;
    }
    if (++shot >= (int) rm_shots.size())
    {
      rm_failed = rm_analyse();
      rm_clean();
      if (rm_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_smorph.C", rm_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      pov_before = SetRnrPov(rm_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(rm_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    RmShot &s = rm_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(s.bInstancing);
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    const RmShot &s = rm_shots[shot];
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(s.bInstancing);
    instanced_before  = InstancedDrawn();
    if (s.fPovObjects >= 0)
    {
      gSystem->mkdir(rm_file(s.fName(0, s.fName.Last('_'))) + "_pov", true);
      pov_before = SetRnrPov(rm_pov_file(s.fName(0, s.fName.Last('_'))));
    }
    g_pupil->EmitDumpImageRay(rm_file(s.fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == pov_before && ++n_pov_wait < 30) return;
    rm_failed += SetRnrPov(0) == pov_before ? 1 : rm_pov_compare();
    printf("rnr_smorph: %s\n", rm_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_smorph.C", rm_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_smorph(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_smorph.C");
  rm_only    = only ? only : "";
  rm_pov_dir = pov_dir ? pov_dir : "";

  rm_scene = new Scene("RnrSMorph");
  g_queen->CheckIn(rm_scene);
  g_queen->Add(rm_scene);
  g_scene = rm_scene;
  // Back faces culled where the shapes are closed: the pupil draws them as lines, which POV-Ray does not.
  ZGlLightModel *cull = rm_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  rm_scene->SetRnrMod(cull);

  // coaster.C's sun: positional, far enough to light like a directional lamp.
  Lamp *sun = rm_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  rm_scene->Add(sun);
  rm_scene->GetGlobLamps()->Add(sun);
  rm_near = rm_lens<Lamp>("Near lamp");
  rm_near->SetDrawLamp(false);
  rm_near->SetLampScale(1);
  rm_near->SetDiffuse(0.8, 0.7, 0.5);
  rm_near->SetAmbient(0, 0, 0);
  rm_near->SetLinAtt(0.15);
  rm_near->SetQuadAtt(0.05);
  rm_scene->Add(rm_near);

  // coaster.C's mods of the sky and the clouds.
  ZGlLightModel *sky_mod    = rm_two_sided("SkyLightModel", false);
  ZGlLightModel *cloud_mod  = rm_two_sided("CloudLightModel", true);
  ZGlLightModel *cumulus_mod = rm_two_sided("CumulusLightModel", true);
  cumulus_mod->SetLiMoAmbient(0.55, 0.55, 0.6);
  ZGlBlending *sky_blend     = rm_blending("SkyBlending", ZGlBlending::RA_Sorted, false);
  ZGlBlending *cumulus_blend = rm_blending("CumulusBlend", ZGlBlending::RA_Sorted, true);
  ZGlBlending *sun_blend     = rm_blending("SunBlend", ZGlBlending::RA_Ordered, false);
  ZGlBlending *glow          = rm_blending("SunGlow", ZGlBlending::RA_Ordered, false, GL_ONE);

  // Four crater lakes, squashed spheres of one shape: one instanced draw.
  ZNode *lakes = rm_group("Lakes", 0);
  std::vector<SMorph*> lake_v;
  for (int i = 0; i < 4; ++i)
  {
    SMorph *m = rm_morph(lakes, GForm("Lake %d", i), 6, 48, 0.1, 0.62, 0.75);
    m->SetPos(i % 2 ? 3.5 : -3.5, i / 2 ? 3.5 : -3.5, 0);
    m->SetScales(3 - 0.3 * i, 2.6, 0.3);
    lake_v.push_back(m);
  }

  // One morph linked three times: one renderer drawn three times in a render.
  SMorph *lmorph = rm_morph(0, "Linked morph", 10, 14, 0.9, 0.55, 0.2);
  lmorph->SetTx(0.6);
  lmorph->SetScales(1.2, 1, 0.8);
  ZNode *links = rm_group("Links", 100);
  for (int i = 0; i < 3; ++i)
  {
    ZNodeLink *l = rm_lens<ZNodeLink>(GForm("Link %d", i));
    l->SetPos(-3 + 3 * i, 0, 0);
    l->SetRotByDegrees(30 * i, 20 * i, 0);
    l->SetLens(lmorph);
    links->Add(l);
  }

  // coaster.C's cart without its texture: half shells lit on both sides, one seen inside and one outside.
  ZNode *shells = rm_group("Shells", 200);
  shells->SetRnrMod(cloud_mod);
  for (int i = 0; i < 2; ++i)
  {
    SMorph *m = rm_morph(shells, GForm("Shell %d", i), 16, 16, 1, 0.3, 0.2);
    m->SetPhiMean(0.75);
    m->SetPhiRange(0.5);
    m->SetScales(2.4, 1.5, 0.9);
    m->SetPos(-2.7 + 5.4 * i, 0, 0);
    if (i == 1) m->SetRotByDegrees(20, 0, 180);
  }

  // Each a shape of its own: twist, convergence, rotation, theta range, equal-area rings, phi range, three
  // vertices a ring, two levels; under scales that are not uniform. The open ones show their culled insides.
  struct Deform { Int_t tl, pl; Float_t tx, cx, rz, tmin, tmax, pmean, prange; bool equi, closed; };
  const Deform deforms[] = {
    { 12, 16, 1.5, 0,   0,   0,    1,    0.5, 1,   false, true  },
    { 12, 16, 0,   0.6, 0,   0,    1,    0.5, 1,   false, true  },
    { 12, 16, 0,   0,   0.5, 0,    1,    0.5, 1,   false, true  },
    { 10, 14, 0,   0,   0,   0.15, 0.85, 0.5, 1,   false, false },
    {  8, 12, 0,   0,   0,   0,    1,    0.5, 1,   true,  true  },
    { 10, 14, 0,   0,   0,   0,    1,    0.3, 0.7, false, false },
    { 12,  3, 0.4, 0,   0,   0,    1,    0.5, 1,   false, true  },
    {  2,  6, 0,   0,   0,   0,    1,    0.5, 1,   false, true  },
  };
  auto deform = [](ZList* l, const char* name, const Deform& d, Int_t i)
  {
    SMorph *m = rm_morph(l, name, d.tl, d.pl, 0.35 + 0.08 * i, 0.8 - 0.07 * i, 0.4 + 0.05 * (i % 3));
    m->SetTx(d.tx);
    m->SetCx(d.cx);
    m->SetRz(d.rz);
    m->SetThetaMin(d.tmin);
    m->SetThetaMax(d.tmax);
    m->SetPhiMean(d.pmean);
    m->SetPhiRange(d.prange);
    m->SetEquiSurf(d.equi);
    m->SetScales(1.4 - 0.05 * i, 1.1, 0.9 + 0.04 * i);
    m->SetPos(-5.25 + 3.5 * (i % 4), 3.5 * (i / 4), 0);
    m->SetRotByDegrees(25 * i, 15, 10 * i);
    return m;
  };
  ZNode *deformed = rm_group("Deformed", 300);
  for (int i = 0; i < 8; ++i) deform(deformed, GForm("Deform %d", i), deforms[i], i);

  // Three large morphs under a lamp close by, smooth or flat.
  rm_near_lm = rm_lens<ZGlLightModel>("Near shading");
  rm_near_lm->SetShadeModelOp(ZRnrModBase::O_On);
  ZNode *bigs = rm_group("Big", 400);
  bigs->SetRnrMod(rm_near_lm);
  {
    SMorph *a = rm_morph(bigs, "Big 1", 16, 20, 0.8, 0.6, 0.4);
    a->SetTx(0.8);
    a->SetCx(0.3);
    a->SetScales(3, 2.2, 1.8);
    a->SetPos(-3.5, 0, 0);
    SMorph *b = rm_morph(bigs, "Big 2", 12, 18, 0.5, 0.7, 0.9);
    b->SetRz(0.6);
    b->SetScales(2.5, 2, 2.6);
    b->SetPos(2.5, 0.5, 0.5);
    b->SetRotByDegrees(30, 0, 15);
    SMorph *c = rm_morph(bigs, "Big 3", 14, 24, 0.7, 0.8, 0.5);
    c->SetEquiSurf(true);
    c->SetScales(4, 1.4, 1);
    c->SetPos(0, -3, -1.5);
    c->SetRotByDegrees(-20, 10, 0);
  }

  // Two shapes in turn under a colour fader: an instanced draw of each.
  ZGlColorFader *fader = rm_lens<ZGlColorFader>("Fader");
  fader->SetColorFac(1.3, 0.7, 0.8, 1);
  ZNode *faded = rm_group("Faded", 500);
  faded->SetRnrMod(fader);
  for (int i = 0; i < 6; ++i)
  {
    SMorph *m = rm_morph(faded, GForm("Faded %d", i), i % 2 ? 6 : 8, i % 2 ? 8 : 12, 0.3 + 0.1 * i, 0.6, 0.8 - 0.1 * i);
    m->SetScales(1.2, 1, 1.3);
    m->SetPos(-6.25 + 2.5 * i, 0, 0);
  }

  // Ten equal shapes, and ten that each differ from them in one member: eleven meshes.
  ZNode *pairs = rm_group("Pairs", 600);
  std::vector<SMorph*> bases, variants;
  for (int k = 0; k < 2; ++k)
  {
    for (int i = 0; i < 10; ++i)
    {
      SMorph *m = rm_morph(pairs, GForm("%s %d", k ? "Variant" : "Base", i), 8, 10, 0.4 + 0.05 * i, 0.7, 0.5);
      m->SetTx(0.3);
      m->SetCx(0.2);
      m->SetRz(0.1);
      m->SetScales(1.3, 1.1, 1);
      m->SetPos(-6 + 3 * (i % 5), (i / 5) * 6 + 3 * k, 0);
      m->SetRotByDegrees(0, 0, 70);
      (k ? variants : bases).push_back(m);
    }
  }
  variants[0]->SetTLevel(12);
  variants[1]->SetPLevel(16);
  variants[2]->SetTx(1.2);
  variants[3]->SetCx(0.7);
  variants[4]->SetRz(0.6);
  variants[5]->SetThetaMin(0.2);
  variants[6]->SetThetaMax(0.75);
  variants[7]->SetPhiMean(0.62);
  variants[8]->SetPhiRange(0.7);
  variants[9]->SetEquiSurf(true);

  // Six equal morphs; between renders a twist, a level and a colour change.
  ZNode *changes = rm_group("Changes", 700);
  std::vector<SMorph*> changing;
  for (int i = 0; i < 6; ++i)
  {
    SMorph *m = rm_morph(changes, GForm("Changing %d", i), 10, 14, 0.6, 0.6, 0.9);
    m->SetTx(0.4);
    m->SetScales(1.3, 1, 1);
    m->SetPos(-6.25 + 2.5 * i, 0, 0);
    changing.push_back(m);
  }

  // A textured morph between morphs of its shape: a mesh of its own, with the tube's texture coordinates.
  ZImage *checker = rm_lens<ZImage>("Checker");
  checker->SetFile(GForm("%s/demos/Geom1/checker_4.png", gSystem->Getenv("GLEDSYS")));
  checker->Load();
  ZNode *texts = rm_group("Textured", 800);
  for (int i = 0; i < 4; ++i)
  {
    SMorph *m = rm_morph(texts, GForm("Textured %d", i), 10, 14, 0.9, 0.8 - 0.15 * i, 0.4);
    m->SetScales(1.3, 1.3, 1.1);
    m->SetPos(-4.5 + 3 * i, 0, 0);
    if (i == 1) m->SetTexture(checker);
  }

  // coaster.C's sun disc and halos, the halos under one additive scope: in order, an instanced draw of three.
  ZNode *sun_group = rm_group("Sun", 900);
  SMorph *disc = rm_morph(sun_group, "SunDisc", 16, 24, 1, 0.97, 0.88);
  disc->SetScale(1.8);
  disc->MakeRnrModList(sky_mod);
  disc->MakeRnrModList(sun_blend);
  ZNode *halos = rm_node(sun_group, "Halos");
  halos->MakeRnrModList(sky_mod);
  halos->MakeRnrModList(glow);
  for (int i = 0; i < 3; ++i)
  {
    SMorph *h = rm_morph(halos, GForm("SunHalo %d", i), 16, 24, 1, 0.9 - 0.1 * i, 0.7, 0.15);
    h->SetScale(3 + 2.5 * i);
  }

  // coaster.C's clouds, seen from below, a kind a layer: cumuli lowest, then altocumuli, cirri highest. Each kind's
  // holder lies beyond its layer, so that its own draw sorts before its puffs; each layer is an instanced draw.
  ZNode *kinds = rm_group("Kinds", 1000);
  const char *kind_names[3]  = { "Cumuli", "Altocumuli", "Cirri" };
  const Float_t kind_z[3]    = { 24, 48, 74 };
  ZGlLightModel *kind_lm[3]  = { cumulus_mod, cloud_mod, sky_mod };
  ZGlBlending   *kind_bl[3]  = { cumulus_blend, sky_blend, sky_blend };
  const Float_t  kind_a[3]   = { 1, 0.85, 0.3 };
  int n_puffs = 0;
  for (int k = 0; k < 3; ++k)
  {
    ZNode *dir = rm_node(kinds, kind_names[k]);
    dir->SetPos(0, 0, kind_z[k] + 8);
    dir->MakeRnrModList(kind_lm[k]);
    dir->MakeRnrModList(kind_bl[k]);
    const int np = 6 + k;
    for (int j = 0; j < np; ++j, ++n_puffs)
    {
      const Float_t t = 0.37 * j + k;
      SMorph *p = rm_morph(dir, GForm("Puff %d %d", k, j), k == 2 ? 6 : 8, k == 2 ? 8 : 12,
                           0.85 + 0.15 * std::sin(3 * t), 0.85 + 0.15 * std::cos(2 * t), 1, kind_a[k]);
      p->SetPos(7 * std::sin(2.1 * t), 7 * std::cos(1.7 * t), -8 + 0.9 * j - 3);
      p->SetRotByDegrees(40 * j, 0, 0);
      if (k == 2)
        p->SetScales(6, 1.5, 0.4);
      else if (k == 1)
        p->SetScales(3, 2.4, 0.8);
      else
        p->SetScales(3.5 - 0.2 * j, 3.2, 2.6);
    }
  }

  // Two shapes in one sorted scope, along the view, in runs that the pattern gives from far to near: four instanced
  // draws of two or more, two draws alone. The scope's origin lies beyond them, so that its own draw sorts first.
  ZNode *sorted_group = rm_group("Sorted", 1100);
  ZNode *sorted = rm_node(sorted_group, "SortedScope", sky_blend);
  sorted->SetPos(0, 20, 0);
  const char *pattern = "AABAAABBABBB";
  for (int k = 0; k < 12; ++k)
  {
    const bool a = pattern[k] == 'A';
    const Float_t h = k / 12.0;
    SMorph *m = rm_morph(sorted, GForm("Sorted %d %c", k, pattern[k]), a ? 8 : 6, a ? 12 : 8,
                         0.5 + 0.5 * std::cos(6.28 * h), 0.5 + 0.5 * std::cos(6.28 * (h - 0.33)),
                         0.5 + 0.5 * std::cos(6.28 * (h - 0.67)), 0.5);
    m->SetPos(0.7 * std::sin(1.3 * k), -4 - 2 * k, 0.6 * std::cos(1.7 * k));
    m->SetScales(1.6, 1.4, 1.2);
  }

  // Adjacent equal morphs blended in place, a morph of another shape between them: two instanced draws in order.
  ZGlBlending *in_place = rm_lens<ZGlBlending>("InPlace");
  in_place->SetBlendOp(ZRnrModBase::O_On);
  in_place->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *inplace_group = rm_group("InPlaceGroup", 1200);
  ZNode *inplace = rm_node(inplace_group, "InPlaceScope", in_place);
  for (int k = 0; k < 5; ++k)
  {
    SMorph *m = rm_morph(inplace, GForm("In place %d", k), k == 2 ? 6 : 8, k == 2 ? 8 : 12, 0.9 - 0.15 * k, 0.4,
                         0.3 + 0.15 * k, 0.5);
    m->SetPos(-2.4 + 1.2 * k, 0.5 * k, 0.3 * (k % 2));
    m->SetScales(1.6, 1.4, 1.5);
  }

  // Textured morphs: images.C's Earth by MODULATE, its checker morphs twisted, converging and rotated, coaster.C's
  // cart shell by DECAL lit on both sides, and a piece of its sky by REPLACE, unlit, blended in order.
  const TString demos = GForm("%s/demos/Geom1", gSystem->Getenv("GLEDSYS"));
  auto image = [&](const char* name, const char* file, Int_t env, bool linear)
  {
    ZImage *im = rm_lens<ZImage>(name);
    im->SetFile(demos + "/" + file);
    im->SetEnvMode(env);
    if (linear)
    {
      im->SetMagFilter(GL_LINEAR);
      im->SetMinFilter(GL_LINEAR);
    }
    im->Load();
    return im;
  };
  ZImage *earth_img   = image("Earth map", "earth.png", GL_MODULATE, false);
  ZImage *checker_mod = image("Checker modulate", "checker_4.png", GL_MODULATE, false);
  ZImage *cart_img    = image("Cart texture", "checker_4.png", GL_DECAL, false);
  ZImage *sky_img     = image("Sky gradient", "sky_gradient.png", GL_REPLACE, true);
  ZGlBlending *sky_dome = rm_blending("SkyDomeBlend", ZGlBlending::RA_Ordered, true);
  ZNode *texmorphs = rm_group("Texmorphs", 1500);
  {
    SMorph *e = rm_morph(texmorphs, "Earth", 20, 20, 1, 1, 1);
    e->SetScale(1.4);
    e->SetPos(-7, 0, 0);
    e->SetRotByAngles(0, TMath::Pi() / 2, 0);
    e->SetTexture(earth_img);
    const Float_t tx[3] = { 1, 0, -1 }, cx[3] = { 0.5, -0.5, 0.25 }, rz[3] = { -0.25, 0.25, 0.25 };
    for (int i = 0; i < 3; ++i)
    {
      SMorph *m = rm_morph(texmorphs, GForm("Checker morph %d", i), 20, 20, 1, 1, 1);
      m->SetScale(1.2);
      m->SetPos(-3.8 + 2.9 * i, 0, 1.6);
      m->SetTx(tx[i]); m->SetCx(cx[i]); m->SetRz(rz[i]);
      m->SetTexture(checker_mod);
    }
    ZNode *shell = rm_node(texmorphs, "Cart shell scope", cloud_mod);
    shell->SetPos(5, 0, 0);
    SMorph *c = rm_morph(shell, "Cart shell", 16, 16, 1, 0.3, 0.2);
    c->SetScales(2.4, 1.5, 0.9);
    c->SetPhiMean(0.75); c->SetPhiRange(0.5);
    c->SetRotByDegrees(20, 0, 0);
    c->SetTexXC(2);
    c->SetTexture(cart_img);
    ZNode *sky = rm_node(texmorphs, "Sky scope");
    sky->MakeRnrModList(sky_mod);
    sky->MakeRnrModList(sky_dome);
    sky->SetPos(0, 3, -2.4);
    SMorph *d = rm_morph(sky, "Sky piece", 24, 48, 1, 1, 1);
    d->RotateLF(1, 3, TMath::PiOver2());
    d->SetScales(9, 2, 1.6);
    d->SetTexture(sky_img);
  }

  // Morphs of one shape under a clip plane, cut in both pictures. The blended one is drawn in the transparent pass,
  // after the plane's scope has ended.
  ZGlClipPlane *clip = rm_lens<ZGlClipPlane>("Clip");
  clip->SetX(0.4);
  clip->SetRnrSelf(false);
  ZNode *clipped_group = rm_group("Clipped", 1400);
  ZNode *clipped = rm_node(clipped_group, "ClipScope", clip);
  for (int i = 0; i < 3; ++i)
  {
    SMorph *m = rm_morph(clipped, GForm("Clipped %d", i), 10, 14, 0.8, 0.5 + 0.15 * i, 0.3);
    m->SetScales(1.3, 1.1, 1.1);
    m->SetPos(-3 + 3 * i, 0, 0);
  }
  ZNode  *clipped_blend = rm_node(clipped, "ClipBlendScope", rm_blending("ClipBlend", ZGlBlending::RA_Sorted, false));
  SMorph *cb = rm_morph(clipped_blend, "Clipped blended", 10, 14, 0.3, 0.6, 0.9, 0.6);
  cb->SetScales(1.3, 1.1, 1.1);
  cb->SetPos(0, -3, -1);

  // For POV-Ray: lakes and the closed deformed shapes, nothing culled. PovWriter makes culled faces an invisible
  // interior texture, which POV-Ray applies at silhouettes of coarse morphs, whose normals lean off their faces.
  ZNode *pov = rm_group("Pov", 1300);
  pov->SetRnrMod(cloud_mod);
  int n_pov = 0;
  for (int i = 0; i < 8; ++i)
  {
    if ( ! deforms[i].closed) continue;
    deform(pov, GForm("Pov deform %d", i), deforms[i], i);
    ++n_pov;
  }
  for (int i = 0; i < 2; ++i)
  {
    SMorph *m = rm_morph(pov, GForm("Pov lake %d", i), 6, 48, 0.1, 0.62, 0.75);
    m->SetPos(-3 + 6 * i, -4, -1.5);
    m->SetScales(2.4, 1.6, 0.3);
  }

  rm_cam = rm_lens<ZNode>("Cam");
  rm_scene->Add(rm_cam);

  // Back to the base: the near lamp off, smooth shading, the changing morphs as built.
  auto reset = [=]()
  {
    rm_near_lamp(false);
    rm_set_shade(false);
    for (int i = 0; i < 6; ++i)
    {
      SMorph *m = changing[i];
      GLensWriteHolder wlck(m);
      m->SetTx(0.4);
      m->SetTLevel(10);
      m->SetColor(0.6, 0.6, 0.9);
    }
  };

  rm_both("lakes", [=]() { reset(); rm_show(lakes); rm_look(0, -14, 9, 90, -35); }, 4, 1);
  // Each link's own ops flush, so each draw is an instanced draw of its own.
  rm_both("linked", [=]() { reset(); rm_show(links); rm_look(100, -9, 4, 90, -20); }, 3, 3);
  rm_both("shells", [=]() { reset(); rm_show(shells); rm_look(200, -8, 5, 90, -32); }, 2, 1);
  rm_both("deform", [=]() { reset(); rm_show(deformed); rm_look(300, -8, 6, 90, -30); }, 8, 8);
  rm_both("nearlamp", [=]()
  {
    reset();
    rm_show(bigs);
    rm_near_lamp(true, 400, -4, 3);
    rm_look(400, -15, 6, 90, -18);
  }, 3, 3);
  rm_both("flatnear", [=]()
  {
    reset();
    rm_show(bigs);
    rm_near_lamp(true, 400, -4, 3);
    rm_set_shade(true);
    rm_look(400, -15, 6, 90, -18);
  }, 3, 3);
  rm_both("faded", [=]() { reset(); rm_show(faded); rm_look(500, -11, 5, 90, -22); }, 6, 2);
  rm_both("pairs", [=]() { reset(); rm_show(pairs); rm_look(600, -4, 13, 90, -58); }, 20, 11);
  rm_both("unchanged", [=]() { reset(); rm_show(changes); rm_look(700, -11, 5, 90, -22); }, 6, 1);
  rm_both("changed", [=]()
  {
    reset();
    rm_show(changes);
    rm_look(700, -11, 5, 90, -22);
    SMorph *a = changing[1], *b = changing[3], *c = changing[4];
    {
      GLensWriteHolder wlck(a);
      a->SetTx(1.4);
    }
    {
      GLensWriteHolder wlck(b);
      b->SetTLevel(5);
    }
    {
      GLensWriteHolder wlck(c);
      c->SetColor(0.9, 0.2, 0.2);
    }
  }, 6, 3);
  // The image's ops are safe: one instanced draw of the three untextured morphs, one of the textured.
  rm_both("textured", [=]() { reset(); rm_show(texts); rm_look(800, -11, 4, 90, -18); }, 4, 2, 0, 4);
  rm_both("halos", [=]() { reset(); rm_show(sun_group); rm_look(900, -26, 0, 90, 0); }, 4, 1, RM_NoInstancing);
  rm_both("kinds", [=]() { reset(); rm_show(kinds); rm_look(1000, -2, 0, 90, 88); }, n_puffs, 3, RM_NoInstancing);
  rm_both("sorted", [=]() { reset(); rm_show(sorted_group); rm_look(1100, -16, 1, 90, -2); }, 12, 4, RM_NoInstancing);
  rm_both("inplace", [=]() { reset(); rm_show(inplace_group); rm_look(1200, -9, 3, 90, -15); }, 5, 2, RM_NoInstancing);
  rm_both("clipped", [=]() { reset(); rm_show(clipped_group); rm_look(1400, -9, 3, 90, -15); }, 4, 1, RM_NoInstancing,
          4);
  // Each textured morph in a batch of its own; the sky's in the transparent pass is a draw, not an instanced draw.
  rm_both("texmorphs", [=]() { reset(); rm_show(texmorphs); rm_look(1500, -12, 4, 90, -15); }, 6, 5);
  // The last scene goes to POV-Ray.
  rm_both("pov", [=]() { reset(); rm_show(pov); rm_look(1300, -13, 8, 90, -30); }, n_pov + 2, n_pov + 1);

  rm_keep = keep_dir != 0;
  rm_stem = GForm("%s/rnr_smorph_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_smorph_tick()", 1000, kTRUE);
  t->TurnOn();
}
