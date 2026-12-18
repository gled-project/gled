// Cylinders, Lamp's marker and CosmicBalls as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in
// still scenes; compares the pictures and counts the renderables and instanced draws. See test/README.md.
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
  struct SdShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    Int_t                 fExpect, fInstanced; // Renderables and instanced draws of a render.
    ULong64_t             fDrawn = 0, fInstancedDrawn = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    sd_tol       = 2;
  const double sd_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C.
  const double sd_pov_max_share = 0.0002;

  std::vector<SdShot> sd_shots;
  TString        sd_stem, sd_only, sd_pov_dir;
  bool           sd_keep = false;
  Scene         *sd_scene = 0;
  ZNode         *sd_cam   = 0;
  Lamp          *sd_near  = 0, *sd_fill = 0;
  std::vector<ZNode*> sd_groups;            // Shown one at a time.
  std::vector<Lamp*>  sd_markers;           // Turned on only where their group is shown.
  ZGlLightModel *sd_big_lm = 0, *sd_open_lm = 0;

  template<class T> T* sd_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* sd_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = sd_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  Cylinder* sd_cyl(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t h, Float_t rob, Float_t rot,
                   Float_t rib = 0, Float_t rit = 0, Int_t phi = 8, Int_t lod_h = 1)
  {
    Cylinder *c = sd_lens<Cylinder>(name);
    c->SetPos(x, y, z);
    c->SetHeight(h);
    c->SetROutBase(rob);
    c->SetROutTop(rot);
    c->SetRInBase(rib);
    c->SetRInTop(rit);
    c->SetLodPhi(phi);
    c->SetLodH(lod_h);
    l->Add(c);
    return c;
  }

  Sphere* sd_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t r, Int_t lod = 16)
  {
    Sphere *s = sd_lens<Sphere>(name);
    s->SetPos(x, y, z);
    s->SetRadius(r);
    s->SetLOD(lod);
    s->SetColor(0.7, 0.7, 0.75);
    l->Add(s);
    return s;
  }

  // A lamp drawn with its marker, turned on by the scene only while its group is shown.
  Lamp* sd_marker(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t scale, Float_t r, Float_t g,
                  Float_t b)
  {
    Lamp *m = sd_lens<Lamp>(name);
    m->SetPos(x, y, z);
    m->SetLampScale(scale);
    m->SetDiffuse(r, g, b);
    m->SetLinAtt(0.05);
    l->Add(m);
    sd_markers.push_back(m);
    return m;
  }

  ZNode* sd_group(const char* name, Float_t x)
  {
    ZNode *n = sd_node(sd_scene, name);
    n->SetPos(x, 0, 0);
    sd_groups.push_back(n);
    return n;
  }

  // Only the group named is drawn; its marker lamps are on.
  void sd_show(ZNode* shown)
  {
    for (ZNode *g : sd_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == shown);
    }
    for (Lamp *m : sd_markers)
    {
      sd_scene->GetGlobLamps()->RemoveAll(m);
      if (m->GetParent() == shown || (m->GetParent() && m->GetParent()->GetParent() == shown))
        sd_scene->GetGlobLamps()->Add(m);
    }
  }

  void sd_look(Float_t x, Float_t y, Float_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(sd_cam);
    sd_cam->SetPos(x, y, z);
    sd_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  void sd_lamp(Lamp* l, bool on, Float_t x = 0, Float_t y = 0, Float_t z = 0)
  {
    {
      GLensWriteHolder wlck(l);
      l->SetPos(x, y, z);
    }
    sd_scene->GetGlobLamps()->RemoveAll(l);
    if (on) sd_scene->GetGlobLamps()->Add(l);
  }

  void sd_set_shade(bool flat)
  {
    GLensWriteHolder wlck(sd_big_lm);
    sd_big_lm->SetShadeModel(flat ? GL_FLAT : GL_SMOOTH);
  }

  void sd_set_cull(bool on)
  {
    GLensWriteHolder wlck(sd_open_lm);
    sd_open_lm->SetFaceCullOp(on ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // sd_only is empty or names it among its words.
  void sd_both(const TString& name, std::function<void()> setup, Int_t expect, Int_t instanced)
  {
    if ( ! sd_only.IsNull() && ! (" " + sd_only + " ").Contains(" " + name + " ")) return;
    SdShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    s.fInstanced   = instanced;
    sd_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    sd_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString sd_file(const TString& name) { return sd_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool sd_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(sd_file(name) + ".tga", "rb");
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
  bool sd_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! sd_read(a, pa) || ! sd_read(b, pb) || pa.size() != pb.size()) return false;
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

  const SdShot* sd_find(const TString& name)
  {
    for (const SdShot &s : sd_shots) if (s.fName == name) return &s;
    return 0;
  }

  int sd_analyse()
  {
    int failed = 0;
    for (const SdShot &s : sd_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const SdShot *off  = sd_find(base + "_off");
      // A render draws fExpect renderables in fInstanced instanced draws; the scene can take more than one render.
      const ULong64_t renders = s.fExpect > 0 ? s.fDrawn / s.fExpect : 0;
      bool   pass = s.fExpect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      pass = pass && s.fInstancedDrawn == renders * s.fInstanced;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! sd_diff(off->fName, s.fName, over, dmax, npx, sd_tol)) pass = false;
      const double share = (double) over / npx;
      if (share > sd_max_share) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_solids: %-11s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables drawn "
             "%llu, %d a render; instanced draws %llu, %d a render  %s\n",
             base.Data(), dmax, sd_tol, over, npx, 100 * share,
             100 * sd_max_share, (unsigned long long) s.fDrawn, s.fExpect, (unsigned long long) s.fInstancedDrawn,
             s.fInstanced, pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "nearlamp_renderables", "flatnear_renderables", "flat shading under a lamp close by" },
      { "shapes_renderables",   "changed_renderables",  "radii, slices, caps and a colour changed" },
      { "open_renderables",     "opencull_renderables", "back faces as lines, then culled" },
      { "markers_renderables",  "fillmark_renderables", "a fill lamp at the camera" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! sd_find(p.fA) || ! sd_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = sd_diff(p.fA, p.fB, over, dmax, npx, sd_tol) && over > 100;
      if ( ! pass) ++failed;
      printf("rnr_solids: %-12s != %-12s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, sd_tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_solids: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool sd_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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
  int sd_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", sd_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! sd_read_tga(sd_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! sd_read_tga(sd_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_solids: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n",
             sd_pov_dir.Data());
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
    const bool   pass  = share <= sd_pov_max_share;
    printf("rnr_solids: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * sd_pov_max_share, pass ? "ok" : "FAILED");
    printf("rnr_solids: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f\n", both,
           sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both, sum_p[2] / both);
    return pass ? 0 : 1;
  }

  void sd_clean()
  {
    if (sd_keep) return;
    for (const SdShot &s : sd_shots) gSystem->Unlink(sd_file(s.fName) + ".tga");
  }
}

void rnr_solids_tick()
{
  // As rnr_box.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, instanced_before = 0;
  static int       sd_failed = 0;
  static ULong64_t sd_pov_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(sd_cam);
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
      if (gSystem->GetPathInfo(sd_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(sd_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(sd_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_solids: the pupil's size has settled; taking %zu pictures.\n", sd_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(sd_file(sd_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseInstancing(true);
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn(), instanced = InstancedDrawn();
    if (shot >= 0)
    {
      sd_shots[shot].fDrawn     = drawn - drawn_before;
      sd_shots[shot].fInstancedDrawn = instanced - instanced_before;
    }
    if (++shot >= (int) sd_shots.size())
    {
      sd_failed = sd_analyse();
      sd_clean();
      if (sd_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_solids.C", sd_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      sd_pov_before = SetRnrPov(sd_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(sd_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    SdShot &s = sd_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    UseRenderables(sd_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(true);
    instanced_before  = InstancedDrawn();
    g_pupil->EmitDumpImageRay(sd_file(sd_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == sd_pov_before && ++n_pov_wait < 30) return;
    sd_failed += SetRnrPov(0) == sd_pov_before ? 1 : sd_pov_compare();
    printf("rnr_solids: %s\n", sd_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_solids.C", sd_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_solids(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::theOne->AssertLibSet("Var1");
  Gled::AddCoreTask("rnr_solids.C");
  sd_only    = only ? only : "";
  sd_pov_dir = pov_dir ? pov_dir : "";

  sd_scene = new Scene("RnrSolids");
  g_queen->CheckIn(sd_scene);
  g_queen->Add(sd_scene);
  g_scene = sd_scene;
  // Back faces culled: the pupil draws them as lines, which POV-Ray does not, and faces of an open
  // surface whose back faces would show so. The group Open draws them as lines.
  ZGlLightModel *cull = sd_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  sd_scene->SetRnrMod(cull);

  // coaster.C's sun: positional, far enough to light like a directional lamp.
  Lamp *sun = sd_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  sd_scene->Add(sun);
  sd_scene->GetGlobLamps()->Add(sun);
  sd_near = sd_lens<Lamp>("Near lamp");
  sd_near->SetDrawLamp(false);
  sd_near->SetLampScale(1);
  sd_near->SetDiffuse(0.8, 0.7, 0.5);
  sd_near->SetAmbient(0, 0, 0);
  sd_near->SetLinAtt(0.15);
  sd_near->SetQuadAtt(0.05);
  sd_scene->Add(sd_near);
  sd_fill = sd_lens<Lamp>("Fill lamp");
  sd_fill->SetDrawLamp(false);
  sd_fill->SetLampScale(1);
  sd_fill->SetDiffuse(0.6, 0.6, 0.6);
  sd_fill->SetAmbient(0, 0, 0);
  sd_scene->Add(sd_fill);

  // The cylinders of arc.C and al_test.C and the corners of Render: an inner wall, cones with an apex, an orientation
  // and a phi offset, stacks, 2 and 100 slices. Seen from above and from below.
  ZNode *shapes = sd_group("Shapes", 0);
  Cylinder *arc_base = sd_cyl(shapes, "Arc base", -6, 0, 0, 0.5, 1.2, 1.0, 0, 0, 12);
  arc_base->SetColor(0.9, 0.8, 1);
  sd_cyl(shapes, "Top stone", -3.3, 0, 0, 1.2, 1, 1.2, 0.1, 0.3)->SetColor(0.45, 0.45, 1);
  Cylinder *lcone = sd_cyl(shapes, "Listener cone", -0.5, 0, 0, 2, 1, 0);
  lcone->SetOrientation(Cylinder::O_X);
  lcone->SetColor(1, 0.1, 0.3);
  Cylinder *horn = sd_cyl(shapes, "Horn", 2.5, 0, 0, 2, 0, 1, 0, 0.95);
  horn->SetOrientation(Cylinder::O_X);
  horn->SetRotByDegrees(0, 0, 30);
  horn->SetColor(0.3, 0.1, 1);
  Cylinder *dflt = sd_cyl(shapes, "Default", 6, 0, 0, 2, 1, 1);
  dflt->SetColor(0.8, 0.7, 0.3);
  Cylinder *phi = sd_cyl(shapes, "Phi", -5, 4, 0, 1, 0.8, 0.8, 0, 0, 5);
  phi->SetOrientation(Cylinder::O_Y);
  phi->SetPhiOffset(0.5);
  phi->SetColor(0.3, 0.8, 0.5);
  Cylinder *stacks = sd_cyl(shapes, "Stacks", -1.5, 4, 0, 1.5, 0.9, 0.5, 0, 0, 24, 3);
  stacks->SetColor(0.7, 0.5, 0.2);
  sd_cyl(shapes, "Two slices", 1.5, 4, 0, 1.4, 0.8, 0.8, 0, 0, 2)->SetColor(0.6, 0.6, 0.9);
  Cylinder *hundred = sd_cyl(shapes, "Hundred", 4.5, 4, 0, 0.8, 0.7, 0.7, 0.3, 0.3, 100);
  hundred->SetColor(0.9, 0.5, 0.6);
  const int n_shapes = 9;

  // Three large ones under a lamp close by, smooth or flat.
  sd_big_lm = sd_lens<ZGlLightModel>("Big shading");
  sd_big_lm->SetShadeModelOp(ZRnrModBase::O_On);
  ZNode *big = sd_group("Big", 100);
  big->SetRnrMod(sd_big_lm);
  sd_cyl(big, "Big cone", -3.5, 0, 0, 3, 2, 1, 0, 0, 16, 2)->SetColor(0.8, 0.6, 0.4);
  Cylinder *bh = sd_cyl(big, "Big hollow", 1, 0, 0.5, 2.5, 2, 2, 0.8, 0.8, 20);
  bh->SetRotByDegrees(0, 0, 35);
  bh->SetColor(0.5, 0.7, 0.9);
  Cylinder *bx = sd_cyl(big, "Big x", 0, -3, -1.5, 4, 1.5, 1.5, 0, 0, 12);
  bx->SetOrientation(Cylinder::O_X);
  bx->SetColor(0.7, 0.8, 0.5);
  // A funnel tipped towards the camera, its inner wall a cone, whose normals GLU tilts as the outer wall's.
  Cylinder *bf = sd_cyl(big, "Big funnel", 4.5, -1, 1, 1.5, 0.7, 2, 0.5, 1.8, 20, 2);
  bf->SetRotByDegrees(0, 0, -60);
  bf->SetColor(0.9, 0.7, 0.5);

  // Under a scale that is not uniform.
  ZNode *scaled = sd_group("Scaled", 200);
  scaled->SetScales(1.6, 0.7, 1.2);
  scaled->SetUseScale(true);
  for (int i = 0; i < 4; ++i)
  {
    Cylinder *c = sd_cyl(scaled, GForm("Scaled %d", i), -4.5 + 3 * i, 0, 0, 1.5, 1, 0.4 + 0.3 * i, 0, 0, 10 + 2 * i);
    c->SetRotByDegrees(25 * i, 15 * i, 0);
    c->SetColor(0.8, 0.5, 0.3 + 0.15 * i);
  }

  // Pairs: a base shape and a variant differing in one member of the mesh's key.
  ZNode *pairs = sd_group("Pairs", 300);
  const int n_variants = 9;
  for (int i = 0; i < n_variants; ++i)
  {
    const Float_t x = -8 + 2 * i;
    sd_cyl(pairs, GForm("Base %d", i), x, -1.5, 0, 1, 0.8, 0.8, 0.3, 0.3, 10)->SetColor(0.6, 0.7, 0.8);
    Cylinder *v = sd_cyl(pairs, GForm("Variant %d", i), x, 1.5, 0, 1, 0.8, 0.8, 0.3, 0.3, 10);
    v->SetColor(0.8, 0.6, 0.5);
    switch (i)
    {
      case 0: v->SetROutTop(0.5); break;
      case 1: v->SetROutBase(0.5); break;
      case 2: v->SetRInTop(0.55); break;
      case 3: v->SetRInBase(0.55); break;
      case 4: v->SetLodPhi(13); break;
      case 5: v->SetLodH(3); break;
      case 6: v->SetRnrDisks(false); break;
      case 7: v->SetRInBase(0); v->SetRInTop(0); break;
      case 8: v->SetRInTop(0); break;
    }
  }

  // One cylinder linked three times: one renderer drawn three times in a render.
  Cylinder *lcyl = sd_lens<Cylinder>("Linked cylinder");
  lcyl->SetHeight(1.5);
  lcyl->SetROutBase(0.9);
  lcyl->SetROutTop(0.6);
  lcyl->SetRInBase(0.3);
  lcyl->SetRInTop(0.3);
  lcyl->SetLodPhi(14);
  lcyl->SetColor(0.7, 0.4, 0.8);
  ZNode *links = sd_group("Links", 400);
  for (int i = 0; i < 3; ++i)
  {
    ZNodeLink *l = sd_lens<ZNodeLink>(GForm("Link %d", i));
    l->SetPos(-3 + 3 * i, 0, 0);
    l->SetRotByDegrees(30 * i, 20 * i, 0);
    l->SetLens(lcyl);
    links->Add(l);
  }

  // Cylinders and a marker under a colour fader.
  ZNode *faded_g = sd_group("Faded", 500);
  ZGlColorFader *fader = sd_lens<ZGlColorFader>("Fader");
  fader->SetColorFac(1.3, 0.7, 0.8, 1);
  ZNode *faded = sd_node(faded_g, "Faded scope", fader);
  sd_cyl(faded, "Faded 1", -2.5, 0, 0, 1.5, 1, 1, 0, 0, 12)->SetColor(0.6, 0.6, 0.6);
  sd_cyl(faded, "Faded 2", 2.5, 0, 0, 1.5, 1, 1, 0, 0, 12)->SetColor(0.4, 0.7, 0.5);
  sd_marker(faded, "Faded marker", 0, 0, 2, 1, 0.9, 0.9, 0.8);

  // Parts GLU refuses: one slice, declined and drawn by GLU not at all; a disk of inner radius above its outer, left
  // out, at the top and at the base; an apex at the base, its disk left out and the end closed. The setters keep the
  // height and radii at 0 or above.
  ZNode *dropped = sd_group("Dropped", 600);
  sd_cyl(dropped, "One slice", -4.5, 0, 0, 1.5, 1, 1, 0, 0, 1)->SetColor(0.8, 0.3, 0.3);
  sd_cyl(dropped, "Wide top hole", -1.5, 0, 0, 1.5, 0.8, 0.8, 0.4, 1.4, 12)->SetColor(0.3, 0.8, 0.3);
  Cylinder *wbh = sd_cyl(dropped, "Wide base hole", 1.5, 0, 0, 1.5, 0.8, 0.8, 1.4, 0.3, 12);
  wbh->SetRotByDegrees(0, 0, 150);
  wbh->SetColor(0.3, 0.3, 0.8);
  sd_cyl(dropped, "Apex", 4.5, 0, 0, 1.5, 0, 1, 0, 0, 12)->SetColor(0.8, 0.8, 0.3);

  // Open surfaces, which show their insides, and a closed cylinder, with back faces as the pupil draws them, as lines,
  // and culled.
  sd_open_lm = sd_lens<ZGlLightModel>("Open faces");
  ZNode *open_g = sd_group("Open", 700);
  ZNode *open = sd_node(open_g, "Open scope", sd_open_lm);
  Cylinder *o1 = sd_cyl(open, "Uncapped", -4, 0, 0, 2, 1, 1, 0, 0, 10, 2);
  o1->SetRnrDisks(false);
  o1->SetRotByDegrees(0, 25, 0);
  o1->SetColor(0.8, 0.6, 0.3);
  Cylinder *o2 = sd_cyl(open, "Hollow uncapped", -1, 0, 0, 1.5, 1.2, 0.9, 0.7, 0.5, 14);
  o2->SetRnrDisks(false);
  o2->SetColor(0.4, 0.7, 0.9);
  Board *board = sd_lens<Board>("Board");
  board->SetULen(2.5);
  board->SetVLen(2);
  board->SetUDivs(2);
  board->SetVDivs(1);
  board->SetPos(2.2, 0, 0);
  board->SetRotByDegrees(0, 0, -50);
  board->SetColor(0.8, 0.8, 0.5);
  open->Add(board);
  sd_cyl(open, "Closed", 5, 0, 0, 1.5, 0.9, 0.9, 0, 0, 10)->SetColor(0.6, 0.8, 0.6);

  // Cylinders of height 0: a disk, an annulus, one turned up on its y axis, and one without disks, which draws nothing.
  ZNode *discs_g = sd_group("Discs", 1300);
  ZNode *discs = sd_node(discs_g, "Discs scope", sd_open_lm);
  sd_cyl(discs, "Disc", -4.5, 0, 0, 0, 1.4, 1.4, 0, 0, 24)->SetColor(0.1, 0.62, 0.75);
  sd_cyl(discs, "Annulus", -1, 0, 0, 0, 1.4, 1.2, 0.3, 0.6, 18)->SetColor(0.8, 0.5, 0.3);
  Cylinder *upright = sd_cyl(discs, "Upright", 2.5, 1, 0.5, 0, 1, 1.2, 0, 0, 9);
  upright->SetOrientation(Cylinder::O_Y);
  upright->SetRotByDegrees(180, 0, 0);
  upright->SetPhiOffset(0.3);
  upright->SetColor(0.6, 0.8, 0.4);
  Cylinder *bare = sd_cyl(discs, "Without disks", 5.5, 0, 0, 0, 1, 1, 0, 0, 12);
  bare->SetRnrDisks(false);
  bare->SetColor(0.9, 0.2, 0.2);

  // Markers: at their own positional lamps, a spot, a lamp at infinity; a flat scope with one more.
  ZNode *markers = sd_group("Markers", 800);
  sd_sphere(markers, "Marker floor", 0, 3, -7, 6, 24);
  sd_marker(markers, "Positional", -4, 0, 0, 1, 1, 0.3, 0.4);
  Lamp *spot = sd_marker(markers, "Spot", 0, 0, 1, 1, 0.2, 0.5, 1);
  spot->SetRotByDegrees(-60, -30, 0);
  spot->SetSpotCutOff(60);
  spot->SetSpotExp(3);
  sd_marker(markers, "At infinity", 3.5, 1, 0.5, 0, 0.9, 0.9, 0.6);
  ZGlLightModel *flat = sd_lens<ZGlLightModel>("Flat markers");
  flat->SetShadeModelOp(ZRnrModBase::O_On);
  flat->SetShadeModel(GL_FLAT);
  ZNode *flats = sd_node(markers, "Flat scope", flat);
  flats->SetPos(0, -2, -1.5);
  sd_marker(flats, "Flat marker", 0, 0, 0, 1, 0.9, 0.7, 0.3)->SetRotByDegrees(40, 20, 0);
  // Their parts: a bulb each, and the spot's tube.
  const int n_markers = 5;

  // A lamp that turns itself on, as in al_test.C, lighting the spheres after it; a lamp that is off draws nothing.
  ZNode *onoff = sd_group("OnIfOff", 900);
  Lamp *oio = sd_lens<Lamp>("On if off");
  oio->SetOnIfOff(true);
  oio->SetLampScale(1);
  oio->SetDiffuse(1, 0.6, 0.3);
  oio->SetPos(-1, -1.5, 1.5);
  onoff->Add(oio);
  Lamp *off_lamp = sd_lens<Lamp>("Off lamp");
  off_lamp->SetPos(1, -1.5, 1.5);
  onoff->Add(off_lamp);
  for (int i = 0; i < 3; ++i) sd_sphere(onoff, GForm("Lit %d", i), -3 + 3 * i, 1, 0, 1);

  // CosmicBalls with histories among Spheres of their level of detail, and a star under an emissive material.
  ZNode *cosmic = sd_group("Cosmic", 1000);
  const int n_balls = 6;
  for (int i = 0; i < n_balls; ++i)
  {
    const Float_t x = -6 + 2.2 * i;
    CosmicBall *b = sd_lens<CosmicBall>(GForm("Ball %d", i));
    b->SetRadius(0.6);
    b->SetLOD(16);
    b->SetColor(0.3 + 0.1 * i, 0.6, 0.9 - 0.1 * i);
    cosmic->Add(b);
    b->ResizeHistory(24);
    for (int j = 0; j < 12; ++j)
    {
      b->SetPos(x - 0.15 * (12 - j), -2 + 0.12 * j * j / 6, 0.2 * std::sin(0.5 * j + i));
      b->StorePos();
    }
    b->SetPos(x, 0, 0);
    sd_sphere(cosmic, GForm("Between %d", i), x + 1.1, 1.5, 0, 0.45);
  }
  CosmicBall *star = sd_lens<CosmicBall>("Star");
  star->SetRadius(1.2);
  star->SetLOD(20);
  star->SetColor(1, 0.9, 0.5);
  star->SetPos(0, 4.5, 0);
  ZGlMaterial *emission = sd_lens<ZGlMaterial>("Emission");
  emission->SetEmission(0.6, 0.6, 0.2);
  star->SetRnrMod(emission);
  cosmic->Add(star);

  // Node markup: its axes are drawn by ZNode's PostDraw, which flushes first.
  ZRlNodeMarkup *markup = sd_lens<ZRlNodeMarkup>("Markup");
  markup->SetRnrNames(false);
  markup->SetRnrAxes(true);
  markup->SetAxeWidth(2);
  ZNode *mark_g = sd_group("Markup group", 1100);
  ZNode *marked = sd_node(mark_g, "Marked", markup);
  sd_sphere(marked, "Marked sphere", -2.5, 0, 0, 0.8);
  sd_cyl(marked, "Marked cylinder", 0, 0, 0, 1.5, 0.8, 0.8, 0, 0, 12)->SetColor(0.8, 0.5, 0.4);
  Box *mbox = sd_lens<Box>("Marked box");
  mbox->SetABC(1.2, 1.2, 1.2);
  mbox->SetPos(2.5, 0, 0);
  mbox->SetColor(0.4, 0.8, 0.5);
  marked->Add(mbox);

  // For POV-Ray: closed cylinders, a marker and balls without histories, back faces culled as in the other scenes.
  ZNode *pov = sd_group("Pov", 1200);
  sd_cyl(pov, "Pov cone", -4, 0, 0, 2, 1.2, 0.4, 0, 0, 16, 2)->SetColor(0.8, 0.6, 0.4);
  sd_cyl(pov, "Pov hollow", -1, 0, 0, 1.2, 1, 1.2, 0.4, 0.6, 18)->SetColor(0.5, 0.7, 0.9);
  Cylinder *papex = sd_cyl(pov, "Pov apex", 2, 0, 0, 2, 1, 0, 0, 0, 12);
  papex->SetOrientation(Cylinder::O_Y);
  papex->SetColor(0.9, 0.4, 0.4);
  sd_marker(pov, "Pov marker", 4.5, 0, 1, 1, 0.9, 0.9, 0.9);
  for (int i = 0; i < 2; ++i)
  {
    CosmicBall *b = sd_lens<CosmicBall>(GForm("Pov ball %d", i));
    b->SetRadius(0.7);
    b->SetLOD(16);
    b->SetColor(0.6, 0.8 - 0.3 * i, 0.4 + 0.3 * i);
    b->SetPos(-2 + 4 * i, 3, 0);
    pov->Add(b);
  }

  sd_cam = sd_lens<ZNode>("Cam");
  sd_scene->Add(sd_cam);

  // Back to the base: the shapes as built, lamps off, smooth shading, back faces culled.
  auto reset = [=]()
  {
    sd_lamp(sd_near, false);
    sd_lamp(sd_fill, false);
    sd_set_shade(false);
    sd_set_cull(true);
    {
      GLensWriteHolder wlck(dflt);
      dflt->SetROutTop(1);
      dflt->SetRnrDisks(true);
    }
    {
      GLensWriteHolder wlck(phi);
      phi->SetLodPhi(5);
    }
    {
      GLensWriteHolder wlck(stacks);
      stacks->SetColor(0.7, 0.5, 0.2);
    }
    {
      GLensWriteHolder wlck(hundred);
      hundred->SetRInBase(0.3);
    }
  };
  auto look_shapes = []() { sd_look(0, -13, 9, 90, -32); };

  sd_both("shapes", [=]() { reset(); sd_show(shapes); look_shapes(); }, n_shapes, n_shapes);
  sd_both("below", [=]() { reset(); sd_show(shapes); sd_look(0, -12, -7, 90, 28); }, n_shapes, n_shapes);
  sd_both("nearlamp", [=]()
  {
    reset();
    sd_show(big);
    sd_lamp(sd_near, true, 100, -4, 3);
    sd_look(100, -15, 6, 90, -18);
  }, 4, 4);
  sd_both("flatnear", [=]()
  {
    reset();
    sd_show(big);
    sd_lamp(sd_near, true, 100, -4, 3);
    sd_set_shade(true);
    sd_look(100, -15, 6, 90, -18);
  }, 4, 4);
  sd_both("scaled", [=]()
  {
    reset();
    sd_show(scaled);
    sd_lamp(sd_near, true, 200, -4, 3);
    sd_look(200, -13, 6, 90, -22);
  }, 4, 4);
  sd_both("pairs", [=]() { reset(); sd_show(pairs); sd_look(300, -10, 11, 90, -45); }, 2 * n_variants,
          n_variants + 1);
  // Each link flushes, as in rnr_box.C.
  sd_both("linked", [=]() { reset(); sd_show(links); sd_look(400, -9, 5, 90, -25); }, 3, 3);
  sd_both("faded", [=]() { reset(); sd_show(faded_g); sd_look(500, -10, 5, 90, -22); }, 3, 2);
  sd_both("dropped", [=]() { reset(); sd_show(dropped); sd_look(600, -8, 5, 90, -30); }, 3, 3);
  sd_both("open", [=]()
  {
    reset();
    sd_show(open_g);
    sd_set_cull(false);
    sd_look(700, -9, 7, 90, -38);
  }, 1, 1);
  sd_both("opencull", [=]() { reset(); sd_show(open_g); sd_look(700, -9, 7, 90, -38); }, 4, 4);
  sd_both("disc", [=]() { reset(); sd_show(discs_g); sd_look(1300, -8, 7, 90, -45); }, 3, 3);
  // From below, where a disk facing down would show.
  sd_both("discbelow", [=]() { reset(); sd_show(discs_g); sd_look(1300, -8, -7, 90, 45); }, 3, 3);
  sd_both("discopen", [=]()
  {
    reset();
    sd_show(discs_g);
    sd_set_cull(false);
    sd_look(1300, -8, 7, 90, -45);
  }, 0, 0);
  sd_both("markers", [=]() { reset(); sd_show(markers); sd_look(800, -10, 3, 90, -12); }, n_markers + 1,
          n_markers + 1);
  sd_both("fillmark", [=]()
  {
    reset();
    sd_show(markers);
    sd_lamp(sd_fill, true, 800, -10, 3);
    sd_look(800, -10, 3, 90, -12);
  }, n_markers + 1, n_markers + 1);
  sd_both("onifoff", [=]() { reset(); sd_show(onoff); sd_look(900, -9, 4, 90, -20); }, 3, 1);
  // Each ball makes three renderables: the ball, the sphere beside it and its history; the star makes one. A history
  // flushes before it is rebuilt, which ends the open instanced draw.
  sd_both("cosmic", [=]() { reset(); sd_show(cosmic); sd_look(1000, -11, 8, 90, -35); }, 3 * n_balls + 1,
          2 * n_balls + 2);
  sd_both("markup", [=]() { reset(); sd_show(mark_g); sd_look(1100, -8, 4, 90, -22); }, 3, 3);
  // Between renders: radii, slices, caps and a colour changed.
  sd_both("changed", [=]()
  {
    reset();
    sd_show(shapes);
    look_shapes();
    {
      GLensWriteHolder wlck(dflt);
      dflt->SetROutTop(0.4);
      dflt->SetRnrDisks(false);
    }
    {
      GLensWriteHolder wlck(phi);
      phi->SetLodPhi(7);
    }
    {
      GLensWriteHolder wlck(stacks);
      stacks->SetColor(0.2, 0.5, 0.9);
    }
    {
      GLensWriteHolder wlck(hundred);
      hundred->SetRInBase(0.6);
    }
  }, n_shapes, n_shapes);
  // The last scene goes to POV-Ray.
  sd_both("pov", [=]() { reset(); sd_show(pov); sd_look(1200, -12, 6, 90, -22); }, 6, 5);

  sd_keep = keep_dir != 0;
  sd_stem = GForm("%s/rnr_solids_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_solids_tick()", 1000, kTRUE);
  t->TurnOn();
}
