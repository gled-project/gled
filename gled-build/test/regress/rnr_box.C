// Boxes, and renderables of one mesh drawn as one instanced call, as renderables of the GL driver
// (GLED_RNR_RENDERABLES) and the old way, in still scenes; compares the pictures and counts the instanced draws. See
// test/README.md.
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
  struct RbShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    Int_t                 fExpect, fInstanced; // Renderables and instanced draws of a render.
    ULong64_t             fDrawn = 0, fInstancedDrawn = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    rb_tol       = 2;
  const double rb_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C.
  const double rb_pov_max_share = 0.0002;

  std::vector<RbShot> rb_shots;
  TString        rb_stem, rb_only, rb_pov_dir;
  bool           rb_keep = false;
  Scene         *rb_scene = 0;
  ZNode         *rb_cam   = 0;
  Lamp          *rb_near  = 0;
  std::vector<ZNode*> rb_groups;            // Shown one or a few at a time.
  std::vector<Box*>   rb_ties, rb_pillars;
  std::vector<Float_t> rb_heights;          // Of the pillars.
  Box           *rb_flat = 0;               // A side of 0: drawn the old way.
  ZGlLightModel *rb_big_lm = 0;

  template<class T> T* rb_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* rb_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = rb_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  Box* rb_box(ZList* l, const char* name, Float_t a, Float_t b, Float_t c, Float_t r, Float_t g, Float_t bl,
              Float_t alpha = 1)
  {
    Box *x = rb_lens<Box>(name);
    x->SetABC(a, b, c);
    x->SetColor(r, g, bl, alpha);
    l->Add(x);
    return x;
  }

  Sphere* rb_sphere(ZList* l, const char* name, Float_t r, Float_t red, Float_t g, Float_t b, Int_t lod = 12)
  {
    Sphere *s = rb_lens<Sphere>(name);
    s->SetRadius(r);
    s->SetLOD(lod);
    s->SetColor(red, g, b, 1);
    l->Add(s);
    return s;
  }

  ZNode* rb_group(const char* name)
  {
    ZNode *n = rb_node(rb_scene, name);
    rb_groups.push_back(n);
    return n;
  }

  // Only the groups named are drawn.
  void rb_show(std::initializer_list<ZNode*> shown)
  {
    for (ZNode *g : rb_groups)
    {
      const bool on = std::find(shown.begin(), shown.end(), g) != shown.end();
      GLensWriteHolder wlck(g);
      g->SetRnrElements(on);
    }
  }

  void rb_look(Float_t x, Float_t y, Float_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(rb_cam);
    rb_cam->SetPos(x, y, z);
    rb_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  void rb_near_lamp(bool on, Float_t x = 0, Float_t y = 0, Float_t z = 0)
  {
    {
      GLensWriteHolder wlck(rb_near);
      rb_near->SetPos(x, y, z);
    }
    rb_scene->GetGlobLamps()->RemoveAll(rb_near);
    if (on) rb_scene->GetGlobLamps()->Add(rb_near);
  }

  void rb_set_shade(bool flat)
  {
    GLensWriteHolder wlck(rb_big_lm);
    rb_big_lm->SetShadeModel(flat ? GL_FLAT : GL_SMOOTH);
  }

  // The track of coaster.C in small: a closed curve, banked, a tie every second point, a pillar every fifth.
  struct RbPoint { HVectorD pos, x, z; };
  std::vector<RbPoint> rb_track(int n)
  {
    std::vector<RbPoint> tp(n);
    for (int k = 0; k < n; ++k)
    {
      const Double_t t = TMath::TwoPi() * k / n, dt = 1e-3;
      auto at = [](Double_t u) { return HVectorD(12 * std::cos(u), 7 * std::sin(u), 4 + 1.5 * std::sin(2 * u)); };
      HVectorD x = at(t + dt) - at(t - dt);
      x.Normalize();
      // Banked about the tangent.
      const Double_t bank = 0.35 * std::sin(t);
      HVectorD up(0, 0, 1);
      up = up - x * up.Dot(x);
      up.Normalize();
      HVectorD side = up.Cross(x);
      HVectorD z = up * std::cos(bank) + side * std::sin(bank);
      tp[k] = { at(t), x, z };
    }
    return tp;
  }

  HTransD rb_frame(const HVectorD& pos, const HVectorD& x, const HVectorD& z)
  {
    HTransD t;
    t.SetBaseVec(1, x);
    t.SetBaseVec(2, z.Cross(x));
    t.SetBaseVec(3, z);
    t.SetBaseVec(4, pos);
    return t;
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // rb_only is empty or names it among its words.
  void rb_both(const TString& name, std::function<void()> setup, Int_t expect, Int_t instanced)
  {
    if ( ! rb_only.IsNull() && ! (" " + rb_only + " ").Contains(" " + name + " ")) return;
    RbShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    s.fInstanced   = instanced;
    rb_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    rb_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString rb_file(const TString& name) { return rb_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool rb_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(rb_file(name) + ".tga", "rb");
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
  bool rb_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! rb_read(a, pa) || ! rb_read(b, pb) || pa.size() != pb.size()) return false;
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

  const RbShot* rb_find(const TString& name)
  {
    for (const RbShot &s : rb_shots) if (s.fName == name) return &s;
    return 0;
  }

  int rb_analyse()
  {
    int failed = 0;
    for (const RbShot &s : rb_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const RbShot *off  = rb_find(base + "_off");
      // A render draws fExpect renderables in fInstanced instanced draws; the scene can take more than one render.
      const ULong64_t renders = s.fExpect > 0 ? s.fDrawn / s.fExpect : 0;
      bool   pass = s.fExpect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      pass = pass && s.fInstancedDrawn == renders * s.fInstanced;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! rb_diff(off->fName, s.fName, over, dmax, npx, rb_tol)) pass = false;
      // Only renderables go to the transparent pass: the old way draws the blended boxes in place.
      const bool   in_place = base == "blended";
      const double share    = (double) over / npx;
      if (share > rb_max_share && ! in_place) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_box: %-12s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables drawn "
             "%llu, %d a render; instanced draws %llu, %d a render%s  %s\n",
             base.Data(), dmax, rb_tol, over, npx, 100 * share,
             100 * rb_max_share, (unsigned long long) s.fDrawn, s.fExpect, (unsigned long long) s.fInstancedDrawn,
             s.fInstanced, in_place ? "; the old way draws the blended in place, not compared" : "",
             pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "nearlamp_renderables", "flatnear_renderables", "flat shading under a lamp close by" },
      { "ties_renderables",     "changed_renderables",
        "a tie moved, a pillar taller, a colour changed, a tie hidden" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! rb_find(p.fA) || ! rb_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = rb_diff(p.fA, p.fB, over, dmax, npx, rb_tol) && over > 100;
      if ( ! pass) ++failed;
      printf("rnr_box: %-12s != %-12s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, rb_tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_box: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool rb_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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
  int rb_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", rb_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! rb_read_tga(rb_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! rb_read_tga(rb_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_box: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n", rb_pov_dir.Data());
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
    const bool   pass  = share <= rb_pov_max_share;
    printf("rnr_box: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * rb_pov_max_share, pass ? "ok" : "FAILED");
    printf("rnr_box: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f\n", both,
           sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both, sum_p[2] / both);
    return pass ? 0 : 1;
  }

  void rb_clean()
  {
    if (rb_keep) return;
    for (const RbShot &s : rb_shots) gSystem->Unlink(rb_file(s.fName) + ".tga");
  }
}

void rnr_box_tick()
{
  // As rnr_geo.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, instanced_before = 0;
  static int       rb_failed = 0;
  static ULong64_t rb_pov_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(rb_cam);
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
      if (gSystem->GetPathInfo(rb_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rb_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rb_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_box: the pupil's size has settled; taking %zu pictures.\n", rb_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(rb_file(rb_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseInstancing(true);
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn(), instanced = InstancedDrawn();
    if (shot >= 0)
    {
      rb_shots[shot].fDrawn     = drawn - drawn_before;
      rb_shots[shot].fInstancedDrawn = instanced - instanced_before;
    }
    if (++shot >= (int) rb_shots.size())
    {
      rb_failed = rb_analyse();
      rb_clean();
      if (rb_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_box.C", rb_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      rb_pov_before = SetRnrPov(rb_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(rb_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    RbShot &s = rb_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    UseRenderables(rb_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(true);
    instanced_before  = InstancedDrawn();
    g_pupil->EmitDumpImageRay(rb_file(rb_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == rb_pov_before && ++n_pov_wait < 30) return;
    rb_failed += SetRnrPov(0) == rb_pov_before ? 1 : rb_pov_compare();
    printf("rnr_box: %s\n", rb_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_box.C", rb_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_box(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::AddCoreTask("rnr_box.C");
  rb_only    = only ? only : "";
  rb_pov_dir = pov_dir ? pov_dir : "";

  rb_scene = new Scene("RnrBox");
  g_queen->CheckIn(rb_scene);
  g_queen->Add(rb_scene);
  g_scene = rb_scene;
  // Back faces culled: the pupil draws them as lines, which POV-Ray does not, and under depth GL_ALWAYS or without
  // depth writes faces whose back faces would show fall back.
  ZGlLightModel *cull = rb_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  rb_scene->SetRnrMod(cull);

  // coaster.C's sun: positional, far enough to light like a directional lamp.
  Lamp *sun = rb_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  rb_scene->Add(sun);
  rb_scene->GetGlobLamps()->Add(sun);
  rb_near = rb_lens<Lamp>("Near lamp");
  rb_near->SetDrawLamp(false);
  rb_near->SetLampScale(1);
  rb_near->SetDiffuse(0.8, 0.7, 0.5);
  rb_near->SetAmbient(0, 0, 0);
  rb_near->SetLinAtt(0.15);
  rb_near->SetQuadAtt(0.05);
  rb_scene->Add(rb_near);

  // The track: ties under Ties, pillars under Pillars, as in coaster.C.
  ZNode *track   = rb_group("Track");
  ZNode *ties    = rb_node(track, "Ties");
  ZNode *pillars = rb_node(track, "Pillars");
  const std::vector<RbPoint> tp = rb_track(80);
  for (int k = 0; k < (int) tp.size(); ++k)
  {
    const RbPoint &p = tp[k];
    // A box with a side of 0, a rectangle, which Fabricate leaves to Draw; shown by the scene fallback.
    if (k == (int) tp.size() / 2)
    {
      rb_flat = rb_box(ties, "Flat tie", 1.5, 1.5, 0, 0.9, 0.4, 0.2);
      rb_flat->SetPos(0, 0, 2);
      rb_flat->SetRnrSelf(false);
    }
    if (k % 2 == 0)
    {
      Box *t = rb_box(ties, GForm("Tie %d", k), 0.25, 1.4, 0.12, 0.3, 0.3, 0.35);
      t->SetTrans(rb_frame(p.pos - p.z * 0.2, p.x, p.z));
      rb_ties.push_back(t);
    }
    if (k % 5 == 0 && p.pos.z > 3)
    {
      const Double_t h = p.pos.z - 0.5;
      Box *b = rb_box(pillars, GForm("Pillar %d", k), 0.4, 0.4, h, 0.85, 0.85, 0.8);
      b->SetPos(p.pos.x, p.pos.y, 0.5 * h);
      rb_pillars.push_back(b);
      rb_heights.push_back(h);
    }
  }
  const int n_ties = rb_ties.size(), n_pillars = rb_pillars.size();

  // Three large boxes under a lamp close by, smooth or flat.
  rb_big_lm = rb_lens<ZGlLightModel>("Big shading");
  rb_big_lm->SetShadeModelOp(ZRnrModBase::O_On);
  ZNode *big = rb_group("Big");
  big->SetRnrMod(rb_big_lm);
  big->SetPos(100, 0, 0);
  rb_box(big, "Big 1", 4, 3, 2.5, 0.8, 0.6, 0.4)->SetPos(-3, 0, 0);
  Box *b2 = rb_box(big, "Big 2", 3, 2, 3.5, 0.5, 0.7, 0.9);
  b2->SetPos(2.5, 0.5, 0.5);
  b2->SetRotByDegrees(30, 0, 15);
  Box *b3 = rb_box(big, "Big 3", 6, 1.5, 0.8, 0.7, 0.8, 0.5);
  b3->SetPos(0, -3, -1.5);
  b3->SetRotByDegrees(-20, 10, 0);

  // Pairs of boxes on each other, red then blue: the first drawn wins the depth test, in both ways.
  ZNode *pairs = rb_group("Pairs");
  pairs->SetPos(200, 0, 0);
  for (int i = 0; i < 6; ++i)
  {
    const Float_t x = -5 + 2 * i, rot = 15 * i;
    for (int c = 0; c < 2; ++c)
    {
      Box *b = rb_box(pairs, GForm("Pair %d %c", i, c ? 'b' : 'a'), 1.2, 1.6, 1, c ? 0.2 : 0.9, 0.3, c ? 0.9 : 0.2);
      b->SetPos(x, 0, 0);
      b->SetRotByDegrees(rot, 0.5 * rot, 0);
    }
  }

  // Boxes of many colours and spheres in turn, and some of them under a colour fader.
  ZNode *mixed = rb_group("Mixed");
  mixed->SetPos(300, 0, 0);
  ZGlColorFader *fader = rb_lens<ZGlColorFader>("Fader");
  fader->SetColorFac(1.3, 0.7, 0.8, 1);
  int n_mixed_boxes = 0, n_mixed_spheres = 0;
  for (int i = 0; i < 8; ++i)
  {
    const Float_t x = -7 + 2 * i;
    Box *b = rb_box(mixed, GForm("Mixed box %d", i), 1, 1, 1, 0.2 + 0.1 * i, 0.9 - 0.1 * i, 0.3 + 0.08 * (i % 3));
    b->SetPos(x, 1.5, 0);
    b->SetRotByDegrees(20 * i, 10, 0);
    Sphere *s = rb_sphere(mixed, GForm("Mixed sphere %d", i), 0.6, 0.9 - 0.1 * i, 0.4, 0.2 + 0.1 * i);
    s->SetPos(x, -1.5, 0);
    ++n_mixed_boxes;
    ++n_mixed_spheres;
    if (i == 3)
    {
      ZNode *faded = rb_node(mixed, "Faded", fader);
      for (int j = 0; j < 2; ++j)
      {
        Box *fb = rb_box(faded, GForm("Faded box %d", j), 0.8, 0.8, 0.8, 0.5, 0.5 + 0.2 * j, 0.6);
        fb->SetPos(-3 + 6 * j, 0, 1.5);
        Sphere *fs = rb_sphere(faded, GForm("Faded sphere %d", j), 0.4, 0.6, 0.6, 0.3 + 0.3 * j);
        fs->SetPos(-2 + 6 * j, 0, 1.5);
      }
    }
  }

  // One box with a child box, linked three times: one renderer drawn three times in a render.
  Box *lbox = rb_lens<Box>("Linked box");
  lbox->SetABC(1, 1, 1);
  lbox->SetColor(0.7, 0.4, 0.8);
  Box *lchild = rb_box(lbox, "Linked child", 0.5, 0.5, 0.5, 0.4, 0.8, 0.7);
  lchild->SetPos(0, 0, 1.2);
  lchild->SetRotByDegrees(45, 0, 0);
  ZNode *links = rb_group("Links");
  links->SetPos(400, 0, 0);
  for (int i = 0; i < 3; ++i)
  {
    ZNodeLink *l = rb_lens<ZNodeLink>(GForm("Link %d", i));
    l->SetPos(-3 + 3 * i, 0, 0);
    l->SetRotByDegrees(30 * i, 20 * i, 0);
    l->SetLens(lbox);
    links->Add(l);
  }

  // Boxes and spheres over each other on the screen under depth GL_ALWAYS: the order of the tree decides.
  ZGlBlending *always = rb_lens<ZGlBlending>("Always");
  always->SetDepthOp(ZRnrModBase::O_On);
  always->SetDepthFunc(GL_ALWAYS);
  ZNode *nodepth = rb_group("NoDepth");
  nodepth->SetPos(500, 0, 0);
  ZNode *ndscope = rb_node(nodepth, "AlwaysScope", always);
  for (int i = 0; i < 6; ++i)
  {
    Box *b = rb_box(ndscope, GForm("Always box %d", i), 1.5, 1.5, 1.5, 0.2 + 0.12 * i, 0.5, 0.9 - 0.12 * i);
    b->SetPos(-3 + 1.1 * i, 0.4 * (i % 2), 0.3 * i - 1);
    b->SetRotByDegrees(25 * i, 0, 0);
    Sphere *s = rb_sphere(ndscope, GForm("Always sphere %d", i), 0.8, 0.9, 0.8 - 0.1 * i, 0.3);
    s->SetPos(-2.5 + 1.1 * i, -0.4, 1 - 0.3 * i);
  }

  // Boxes at alpha 0.5 over each other, sorted in the transparent pass.
  ZGlBlending *sorted = rb_lens<ZGlBlending>("Sorted");
  sorted->SetBlendOp(ZRnrModBase::O_On);
  sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
  sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *glass = rb_group("Glass");
  glass->SetPos(600, 0, 0);
  ZNode *gscope = rb_node(glass, "SortedScope", sorted);
  for (int i = 0; i < 6; ++i)
  {
    Box *b = rb_box(gscope, GForm("Glass box %d", i), 2, 2, 2, 0.9 - 0.12 * i, 0.4 + 0.1 * i, 0.3, 0.5);
    b->SetPos(-3 + 1.2 * i, 2 - 0.8 * i, 0);
    b->SetRotByDegrees(15 * i, 10 * i, 0);
  }
  // An opaque box behind them.
  rb_box(glass, "Glass back", 9, 1, 4, 0.8, 0.8, 0.8)->SetPos(0, 6, 0);

  // A box, a scope with depth GL_ALWAYS holding a cylinder and a box, both behind the first, and a box: an instanced
  // draw must not span the scope, nor wait for the next renderable drawn at once.
  ZNode *fence = rb_group("Fence");
  fence->SetPos(700, 0, 0);
  rb_box(fence, "Fence front", 3, 1, 3, 0.9, 0.6, 0.2)->SetPos(-1, -2, 0);
  ZNode *fscope = rb_node(fence, "FenceScope", always);
  Cylinder *fcyl = rb_lens<Cylinder>("Fence cylinder");
  fcyl->SetPos(-1.5, 2, -3.5);
  fcyl->SetHeight(3);
  fcyl->SetROutBase(1.2);
  fcyl->SetROutTop(1.2);
  fcyl->SetColor(0.8, 0.3, 0.8);
  fscope->Add(fcyl);
  rb_box(fscope, "Fence behind", 4, 1, 4, 0.2, 0.6, 0.9)->SetPos(1.5, 2, -1.8);
  rb_box(fence, "Fence last", 2, 1, 2, 0.5, 0.9, 0.4)->SetPos(3, -1, -1);

  // Spheres and boxes under a scale that is not uniform, and a lamp close by.
  ZNode *scaled = rb_group("Scaled");
  scaled->SetPos(800, 0, 0);
  scaled->SetScales(1.6, 0.7, 1.2);
  scaled->SetUseScale(true);
  for (int i = 0; i < 5; ++i)
  {
    Sphere *s = rb_sphere(scaled, GForm("Scaled sphere %d", i), 1, 0.6, 0.7, 0.3 + 0.1 * i, 24);
    s->SetPos(-4 + 2 * i, 1.5, 0);
    Box *b = rb_box(scaled, GForm("Scaled box %d", i), 1.2, 1.2, 1.2, 0.8, 0.5, 0.3 + 0.1 * i);
    b->SetPos(-4 + 2 * i, -1.5, 0);
    b->SetRotByDegrees(30 * i, 20, 10);
  }

  // A box under a ZGlPerspective, which pushes a camera of its own: the box is a renderable drawn with that camera.
  // The box and the boxes before and after the scope are each their own instanced draw.
  ZNode *persp = rb_group("Perspective");
  persp->SetPos(900, 0, 0);
  rb_box(persp, "Persp before", 1.5, 1.5, 1.5, 0.9, 0.5, 0.2)->SetPos(-2.5, 0, 0);
  // A blended box of the scene, and one under the pushed camera that covers it on the screen and lies behind it in
  // the world. The transparent pass draws the scene's first, as the old way does in the tree's order; one sort by
  // depth in the scene's view would draw them the other way round.
  ZNode *pglass = rb_node(persp, "PerspGlassScope", sorted);
  rb_box(pglass, "Persp glass", 1, 1, 1, 0.9, 0.2, 0.2, 0.5)->SetPos(-1.73, -2.89, 3.25);
  ZGlPerspective *ortho = rb_lens<ZGlPerspective>("Ortho");
  ortho->StandardTrueAspect();
  ortho->SetNear(-10);
  ortho->SetFar(10);
  ZNode *pscope = rb_node(persp, "PerspScope", ortho);
  Box *hud = rb_box(pscope, "Persp box", 0.4, 0.4, 0.4, 0.3, 0.8, 0.5);
  hud->SetPos(0.4, 0.3, 0);
  hud->SetRotByDegrees(30, 20, 10);
  ZNode *hglass = rb_node(pscope, "PerspHudGlassScope", sorted);
  rb_box(hglass, "Persp hud glass", 0.5, 0.5, 0.5, 0.2, 0.3, 0.9, 0.5)->SetPos(-0.5, 0.4, 0);
  rb_box(persp, "Persp after", 1.5, 1.5, 1.5, 0.2, 0.5, 0.9)->SetPos(2.5, 0, 0);

  rb_cam = rb_lens<ZNode>("Cam");
  rb_scene->Add(rb_cam);

  // Back to the base: the track as built, the near lamp off, smooth shading.
  auto reset = [=]()
  {
    rb_near_lamp(false);
    rb_set_shade(false);
    {
      GLensWriteHolder wlck(rb_flat);
      rb_flat->SetRnrSelf(false);
    }
    Box *t3 = rb_ties[3], *t5 = rb_ties[5], *t7 = rb_ties[7], *p2 = rb_pillars[2];
    {
      GLensWriteHolder wlck(t3);
      t3->SetTrans(rb_frame(tp[6].pos - tp[6].z * 0.2, tp[6].x, tp[6].z));
    }
    {
      GLensWriteHolder wlck(t5);
      t5->SetColor(0.3, 0.3, 0.35);
    }
    {
      GLensWriteHolder wlck(t7);
      t7->SetRnrSelf(true);
    }
    {
      GLensWriteHolder wlck(p2);
      p2->SetABC(0.4, 0.4, rb_heights[2]);
    }
  };
  auto look_track = []() { rb_look(0, -17, 12, 90, -36); };

  rb_both("ties", [=]() { reset(); rb_show({ track }); look_track(); }, n_ties + n_pillars, 2);
  rb_both("nearlamp", [=]()
  {
    reset();
    rb_show({ big });
    rb_near_lamp(true, 100, -3.5, 3);
    rb_look(100, -16, 6, 90, -18);
  }, 3, 1);
  rb_both("flatnear", [=]()
  {
    reset();
    rb_show({ big });
    rb_near_lamp(true, 100, -3.5, 3);
    rb_set_shade(true);
    rb_look(100, -16, 6, 90, -18);
  }, 3, 1);
  rb_both("coincident", [=]() { reset(); rb_show({ pairs }); rb_look(200, -9, 5, 90, -28); }, 12, 1);
  // Mixed: boxes and spheres before the faded scope, in it, and after it; each batch an instanced draw of each.
  rb_both("colours", [=]() { reset(); rb_show({ mixed }); rb_look(300, -13, 8, 90, -30); },
          n_mixed_boxes + n_mixed_spheres + 4, 6);
  rb_both("linked", [=]() { reset(); rb_show({ links }); rb_look(400, -8, 4, 90, -20); }, 6, 3);
  rb_both("nodepth", [=]() { reset(); rb_show({ nodepth }); rb_look(500, -9, 3, 90, -15); }, 12, 0);
  // Adjacent in the transparent pass, the glass boxes make an instanced draw. The box behind them is one of its own.
  rb_both("blended", [=]() { reset(); rb_show({ glass }); rb_look(600, -12, 6, 90, -25); }, 7, 2);
  rb_both("fence", [=]() { reset(); rb_show({ fence }); rb_look(700, -10, 4, 90, -20); }, 4, 2);
  rb_both("scaled", [=]()
  {
    reset();
    rb_show({ scaled });
    rb_near_lamp(true, 800, -4, 3);
    rb_look(800, -14, 6, 90, -22);
  }, 10, 2);
  // Between renders: a tie moved, a pillar taller, a colour changed, a tie hidden.
  rb_both("changed", [=]()
  {
    reset();
    rb_show({ track });
    look_track();
    Box *t3 = rb_ties[3], *t5 = rb_ties[5], *t7 = rb_ties[7], *p2 = rb_pillars[2];
    {
      GLensWriteHolder wlck(t3);
      t3->SetPos(0, 0, 1);
    }
    {
      GLensWriteHolder wlck(t5);
      t5->SetColor(0.9, 0.2, 0.2);
    }
    {
      GLensWriteHolder wlck(t7);
      t7->SetRnrSelf(false);
    }
    {
      GLensWriteHolder wlck(p2);
      p2->SetABC(0.4, 0.4, 1.5 * rb_heights[2]);
    }
  }, n_ties + n_pillars - 1, 2);
  // A box with a side of 0 in the middle of the ties: drawn the old way, so the ties make two instanced draws.
  rb_both("fallback", [=]()
  {
    reset();
    rb_show({ track });
    look_track();
    GLensWriteHolder wlck(rb_flat);
    rb_flat->SetRnrSelf(true);
  }, n_ties + n_pillars, 3);
  rb_both("perspective", [=]() { reset(); rb_show({ persp }); rb_look(900, -9, 4, 90, -20); }, 5, 3);
  // The last scene goes to POV-Ray.
  rb_both("povties", [=]() { reset(); rb_show({ track }); look_track(); }, n_ties + n_pillars, 2);

  rb_keep = keep_dir != 0;
  rb_stem = GForm("%s/rnr_box_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_box_tick()", 1000, kTRUE);
  t->TurnOn();
}
