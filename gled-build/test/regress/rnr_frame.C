// The render queue of the GL driver (GLED_RNR_RENDERABLES): the renderables of a render collected and drawn at each
// flush, with per-draw blocks in the global frame less the camera-relative origin. Compares the two ways in still
// scenes, counts the items listed and the batches drawn per render through the census, compares a scene 2^14 m from the
// origin, and one 2^20 m from it seen from a turned camera, with the same scene near it, and counts the objects a
// POV-Ray receiver wrote. See test/README.md.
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

// In GledCore's GL renderer library: the renderables and instancing switches and their counts, the census and its
// counts, and the POV-Ray file the next render writes.
namespace gled
{
  void      UseRenderables(Bool_t on);
  ULong64_t RenderablesDrawn();
  void      UseInstancing(Bool_t on);
  ULong64_t InstancedDrawn();
  ULong64_t SetRnrPov(const char* file);
  void      SetRnrCensus(Bool_t on);
  ULong64_t RnrCensus(const char* glass, const char* what);
}

namespace
{
  struct RfShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    // Renderables, instanced draws and batches of a render; batches -1 for any.
    Int_t                 fExpect, fInstanced, fBatches;
    bool                  bOffChecked = true; // The old way's picture must match.
    ULong64_t             fDrawn = 0, fInstancedDrawn = 0, fBatchesDrawn = 0, fItems = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    rf_tol       = 2;
  const double rf_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C.
  const double rf_pov_max_share = 0.0002;
  // Places far from the origin. At 2^14 m GL's float model-view still draws the old way as near the origin. At 2^20 m
  // a float rounds by up to 6 cm and the old way is off; the renderables, placed relative to the camera, are not.
  const double rf_far = 16384, rf_farther = 1048576;

  std::vector<RfShot> rf_shots;
  TString        rf_stem, rf_only, rf_pov_dir;
  bool           rf_keep = false;
  Scene         *rf_scene = 0;
  ZNode         *rf_cam   = 0;
  Lamp          *rf_near  = 0;
  std::vector<ZNode*> rf_groups;
  Int_t          rf_pov_expect = 0;

  template<class T> T* rf_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* rf_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = rf_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  ZNode* rf_group(const char* name)
  {
    ZNode *n = rf_node(rf_scene, name);
    rf_groups.push_back(n);
    return n;
  }

  Sphere* rf_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t r, Float_t red, Float_t g,
                    Float_t b, Int_t lod = 16)
  {
    Sphere *s = rf_lens<Sphere>(name);
    s->SetPos(x, y, z);
    s->SetRadius(r);
    s->SetLOD(lod);
    s->SetColor(red, g, b, 1);
    l->Add(s);
    return s;
  }

  Box* rf_box(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t a, Float_t red, Float_t g,
              Float_t b)
  {
    Box *x_ = rf_lens<Box>(name);
    x_->SetPos(x, y, z);
    x_->SetABC(a, a, a);
    x_->SetColor(red, g, b, 1);
    l->Add(x_);
    return x_;
  }

  // Text drawn the old way: its font draws FTGL's glyphs, not distance fields.
  Text* rf_text(ZList* l, const char* name, const char* text, Float_t x, Float_t y, Float_t z, Float_t scale)
  {
    static ZRlFont *ftgl = 0;
    if ( ! ftgl)
    {
      ftgl = rf_lens<ZRlFont>("FTGL font");
      ftgl->SetMode(ZRlFont::FM_Texture);
    }
    Text *t = rf_lens<Text>(name);
    t->SetText(text);
    t->SetFont(ftgl);
    t->SetPos(x, y, z);
    t->SetScales(scale, scale, scale);
    t->SetUseScale(true);
    t->SetFGCol(1, 1, 0.3);
    l->Add(t);
    return t;
  }

  // Only the groups named are drawn.
  void rf_show(std::initializer_list<ZNode*> shown)
  {
    for (ZNode *g : rf_groups)
    {
      const bool on = std::find(shown.begin(), shown.end(), g) != shown.end();
      GLensWriteHolder wlck(g);
      g->SetRnrElements(on);
    }
  }

  void rf_look(Double_t x, Double_t y, Double_t z, Float_t yaw, Float_t pitch, Float_t roll = 0)
  {
    GLensWriteHolder wlck(rf_cam);
    rf_cam->SetPos(x, y, z);
    rf_cam->SetRotByDegrees(yaw, pitch, roll);
  }

  void rf_near_lamp(bool on, Double_t x = 0, Double_t y = 0, Double_t z = 0)
  {
    {
      GLensWriteHolder wlck(rf_near);
      rf_near->SetPos(x, y, z);
    }
    rf_scene->GetGlobLamps()->RemoveAll(rf_near);
    if (on) rf_scene->GetGlobLamps()->Add(rf_near);
  }

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when rf_only is
  // empty or names it among its words. Without off_checked the old way's picture is not compared.
  void rf_both(const TString& name, std::function<void()> setup, Int_t expect, Int_t instanced, Int_t batches,
               bool off_checked = true)
  {
    if ( ! rf_only.IsNull() && ! (" " + rf_only + " ").Contains(" " + name + " ")) return;
    RfShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    s.fInstanced   = instanced;
    s.fBatches     = batches;
    s.bOffChecked  = off_checked;
    rf_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    rf_shots.push_back(s);
  }

  TString rf_file(const TString& name) { return rf_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool rf_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(rf_file(name) + ".tga", "rb");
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
  bool rf_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! rf_read(a, pa) || ! rf_read(b, pb) || pa.size() != pb.size()) return false;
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

  const RfShot* rf_find(const TString& name)
  {
    for (const RfShot &s : rf_shots) if (s.fName == name) return &s;
    return 0;
  }

  int rf_analyse()
  {
    int failed = 0;
    // Without the instruments the census counts nothing; that fails once, and its counts are not checked.
    const bool census = RnrCensus("", "renders") > 0;
    if ( ! census)
    {
      printf("rnr_frame: the census counted nothing; built without the instruments?\n");
      ++failed;
    }
    for (const RfShot &s : rf_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const RfShot *off  = rf_find(base + "_off");
      // A render draws fExpect renderables, all listed, in fInstanced instanced draws and fBatches batches.
      const ULong64_t renders = s.fExpect > 0 ? s.fDrawn / s.fExpect : 0;
      bool pass = s.fExpect > 0 && s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      pass = pass && s.fInstancedDrawn == renders * s.fInstanced && ( ! census || s.fItems == s.fDrawn);
      if (census && s.fBatches >= 0) pass = pass && s.fBatchesDrawn == renders * s.fBatches;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      const bool   read  = off && rf_diff(off->fName, s.fName, over, dmax, npx, rf_tol);
      const double share = (double) over / npx;
      if (s.bOffChecked && ( ! read || share > rf_max_share)) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_frame: %-11s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); drawn %llu, %d a "
             "render; listed %llu; instanced draws %llu, %d a render; batches %llu, %d a render%s  %s\n",
             base.Data(), dmax, rf_tol, over,
             npx, 100 * share, 100 * rf_max_share, (unsigned long long) s.fDrawn, s.fExpect,
             (unsigned long long) s.fItems, (unsigned long long) s.fInstancedDrawn, s.fInstanced,
             (unsigned long long) s.fBatchesDrawn, s.fBatches,
             s.bOffChecked ? "" : "; the old way is expected to differ, not compared", pass ? "ok" : "FAILED");
    }

    // Pictures that must agree: the same scene near the origin and far from it. The old way 2^20 m out is expected to
    // differ, and is only printed.
    struct Pair { const char *fA, *fB, *fWhy; bool bChecked; };
    const Pair same[] = {
      { "near_renderables", "far_renderables", "the scene far from the origin, as renderables", true },
      { "near_off", "far_off", "the scene far from the origin, the old way", true },
      { "near_turned_renderables", "farther_renderables", "the scene 2^20 m out, turned, as renderables", true },
      { "near_turned_off", "farther_off", "the scene 2^20 m out, turned, the old way", false },
    };
    for (const Pair &p : same)
    {
      if ( ! rf_find(p.fA) || ! rf_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      const bool   read  = rf_diff(p.fA, p.fB, over, dmax, npx, rf_tol);
      const double share = (double) over / npx;
      const bool   pass  = read && share <= rf_max_share;
      if (p.bChecked && ! pass) ++failed;
      printf("rnr_frame: %-9s == %-9s max %3d, over %d %5zu (%.4f%%): %s  %s\n", p.fA, p.fB, dmax, rf_tol, over,
             100 * share, p.fWhy, ! p.bChecked ? "expected to differ, not checked" : pass ? "ok" : "FAILED");
    }
    printf("rnr_frame: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool rf_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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

  // The objects the receiver wrote, from the scene file's first line, and the coverage of the two pictures.
  int rf_pov_compare()
  {
    int failed = 0, objects = -1;
    if (FILE *fp = fopen(rf_pov_dir + "/scene.pov", "r"))
    {
      char line[512];
      if (fgets(line, sizeof(line), fp))
      {
        const char *p = strstr(line, "PovWriter: ");
        if (p) objects = atoi(p + 11);
      }
      fclose(fp);
    }
    const bool count_ok = objects == rf_pov_expect;
    if ( ! count_ok) ++failed;
    printf("rnr_frame: POV-Ray scene holds %d objects, expected %d  %s\n", objects, rf_pov_expect,
           count_ok ? "ok" : "FAILED");

    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", rf_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! rf_read_tga(rf_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! rf_read_tga(rf_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_frame: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n",
             rf_pov_dir.Data());
      return failed + 1;
    }
    size_t n_g = 0, n_p = 0, one = 0;
    for (size_t i = 0; i < (size_t) w * h; ++i)
    {
      const bool cg = g[3*i] > 8 || g[3*i + 1] > 8 || g[3*i + 2] > 8, cp = p[3*i] > 8 || p[3*i + 1] > 8 || p[3*i + 2] > 8;
      n_g += cg;
      n_p += cp;
      one += cg != cp;
    }
    const double share = (double) one / (w * h);
    const bool   pass  = share <= rf_pov_max_share;
    if ( ! pass) ++failed;
    printf("rnr_frame: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * rf_pov_max_share, pass ? "ok" : "FAILED");
    return failed;
  }

  void rf_clean()
  {
    if (rf_keep) return;
    for (const RfShot &s : rf_shots) gSystem->Unlink(rf_file(s.fName) + ".tga");
  }
}

void rnr_frame_tick()
{
  // As rnr_box.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, instanced_before = 0, batches_before = 0, items_before = 0;
  static int       rf_failed = 0;
  static ULong64_t rf_pov_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(rf_cam);
    g_pupil->EmitCameraHomeRay();
    UseRenderables(false);
    UseInstancing(true);
    SetRnrCensus(true);
    k = 1;
    return;
  }
  if (k == 1)
  {
    long n = 0;
    if (n_warm > 0)
    {
      FileStat_t st;
      if (gSystem->GetPathInfo(rf_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rf_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rf_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_frame: the pupil's size has settled; taking %zu pictures.\n", rf_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(rf_file(rf_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseInstancing(true);
    UseRenderables(false);
    const ULong64_t drawn   = RenderablesDrawn(), instanced = InstancedDrawn();
    const ULong64_t batches = RnrCensus("", "batches"), items = RnrCensus("", "items");
    if (shot >= 0)
    {
      RfShot &s = rf_shots[shot];
      s.fDrawn     = drawn - drawn_before;
      s.fInstancedDrawn = instanced - instanced_before;
      s.fBatchesDrawn = batches - batches_before;
      s.fItems     = items - items_before;
    }
    if (++shot >= (int) rf_shots.size())
    {
      rf_failed = rf_analyse();
      rf_clean();
      if (rf_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_frame.C", rf_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture, as renderables, so that the
      // receiver takes the parts the driver draws.
      UseRenderables(true);
      rf_pov_before = SetRnrPov(rf_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(rf_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    RfShot &s = rf_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    UseRenderables(rf_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(true);
    instanced_before  = InstancedDrawn();
    batches_before  = RnrCensus("", "batches");
    items_before = RnrCensus("", "items");
    g_pupil->EmitDumpImageRay(rf_file(rf_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == rf_pov_before && ++n_pov_wait < 30) return;
    rf_failed += SetRnrPov(0) == rf_pov_before ? 1 : rf_pov_compare();
    printf("rnr_frame: %s\n", rf_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_frame.C", rf_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when given,
// gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_frame(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::AddCoreTask("rnr_frame.C");
  rf_only    = only ? only : "";
  rf_pov_dir = pov_dir ? pov_dir : "";

  rf_scene = new Scene("RnrFrame");
  g_queen->CheckIn(rf_scene);
  g_queen->Add(rf_scene);
  g_scene = rf_scene;
  // Back faces culled: the pupil draws them as lines, which POV-Ray does not.
  ZGlLightModel *cull = rf_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  rf_scene->SetRnrMod(cull);

  // A lamp at infinity, so that a scene far from the origin is lit as near it, and a lamp close by for some scenes.
  Lamp *sun = rf_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  rf_scene->Add(sun);
  rf_scene->GetGlobLamps()->Add(sun);
  rf_near = rf_lens<Lamp>("Near lamp");
  rf_near->SetDrawLamp(false);
  rf_near->SetLampScale(1);
  rf_near->SetDiffuse(0.8, 0.7, 0.5);
  rf_near->SetAmbient(0, 0, 0);
  rf_near->SetLinAtt(0.15);
  rf_near->SetQuadAtt(0.05);
  rf_scene->Add(rf_near);

  // Under depth GL_ALWAYS the later draw wins: spheres and boxes, the renderables, between texts drawn the old way,
  // each over the one before on the screen. A batch ends at each text and the flush draws it before the text.
  ZGlBlending *always = rf_lens<ZGlBlending>("Always");
  always->SetDepthOp(ZRnrModBase::O_On);
  always->SetDepthFunc(GL_ALWAYS);
  ZNode *between = rf_group("Between");
  ZNode *bscope  = rf_node(between, "AlwaysScope", always);
  rf_sphere(bscope, "B sphere 1", -3, 0, 0, 1.2, 0.9, 0.3, 0.2);
  rf_text(bscope, "B text 1", "one", -3.6, -0.5, -0.4, 1.4);
  rf_box(bscope, "B box 1", -1.4, 0, 0, 1.6, 0.3, 0.8, 0.4);
  rf_sphere(bscope, "B sphere 2", -0.6, 0, 0.3, 1, 0.3, 0.4, 0.9);
  rf_text(bscope, "B text 2", "two", -1.2, -0.6, -0.3, 1.4);
  rf_sphere(bscope, "B sphere 3", 1.5, 0, 0, 1.1, 0.8, 0.8, 0.3);
  rf_box(bscope, "B box 2", 2.4, 0, -0.6, 1.4, 0.7, 0.3, 0.8);

  // The same small scene near the origin and far from it, lit only by the lamp at infinity, which takes the slot of
  // the pupil's own light.
  auto small_scene = [](ZNode* n)
  {
    for (int i = 0; i < 4; ++i)
    {
      Sphere *s = rf_sphere(n, GForm("%s sphere %d", n->GetName(), i), -3 + 2 * i, 1, 0.5 * (i % 2), 0.8,
                            0.9 - 0.15 * i, 0.5, 0.3 + 0.15 * i, 24);
      s->SetRotByDegrees(17 * i, 23, 0);
      Box *b = rf_box(n, GForm("%s box %d", n->GetName(), i), -3 + 2 * i, -1, 0, 1.1, 0.4, 0.6 + 0.1 * i, 0.8);
      b->SetRotByDegrees(31 * i + 10, 19, 7 * i);
    }
  };
  ZNode *near = rf_group("Near");
  small_scene(near);
  ZNode *far = rf_group("Far");
  far->SetPos(rf_far, rf_far, 0);
  small_scene(far);
  ZNode *farther = rf_group("Farther");
  farther->SetPos(rf_farther, rf_farther, 0);
  small_scene(farther);

  // Lit spheres and boxes seen from a camera that is turned, pitched and rolled, under a lamp close by.
  ZNode *turned = rf_group("Turned");
  turned->SetPos(100, 0, 0);
  for (int i = 0; i < 5; ++i)
  {
    rf_sphere(turned, GForm("T sphere %d", i), -4 + 2 * i, 1.5, 0, 0.8, 0.6, 0.7, 0.3 + 0.1 * i, 24);
    Box *b = rf_box(turned, GForm("T box %d", i), -4 + 2 * i, -1.5, 0, 1.1, 0.8, 0.5, 0.3 + 0.1 * i);
    b->SetRotByDegrees(30 * i, 20, 10);
  }

  // Spheres under thirty plain nodes. The op of each node flushes, so each node makes a batch of its own.
  const int n_nodes = 30, per_node = 4;
  ZNode *batches = rf_group("Batches");
  batches->SetPos(200, 0, 0);
  for (int i = 0; i < n_nodes; ++i)
  {
    ZNode *n = rf_node(batches, GForm("Batch %d", i));
    n->SetPos(-7.5 + 0.5 * i, 0.3 * (i % 5), 0);
    for (int j = 0; j < per_node; ++j)
      rf_sphere(n, GForm("Batch %d sphere %d", i, j), 0, 0, -1.5 + j, 0.2, 0.3 + 0.02 * i, 0.5, 0.9 - 0.2 * j, 8);
  }

  rf_cam = rf_lens<ZNode>("Cam");
  rf_scene->Add(rf_cam);

  auto reset = [=]() { rf_near_lamp(false); };
  // The far view's rotation is not exactly axis-aligned, with entries of about 4.4e-8, so its translation in GL's
  // floats is off by 0.7 mm; that moves no pixel of the old way.
  rf_both("between", [=]() { reset(); rf_show({ between }); rf_look(0, -9, 0, 90, 0); }, 5, 0, 3);
  rf_both("near", [=]() { reset(); rf_show({ near }); rf_look(0, -9, 0, 90, 0); }, 8, 2, 1);
  rf_both("far", [=]() { reset(); rf_show({ far }); rf_look(rf_far, rf_far - 9, 0, 90, 0); }, 8, 2, 1);
  // The scene near and 2^20 m out, seen from a camera turned, pitched and rolled.
  rf_both("near_turned", [=]() { reset(); rf_show({ near }); rf_look(1.5, -8, 3.5, 100, -23, 12); }, 8, 2, 1);
  rf_both("farther", [=]()
  {
    reset();
    rf_show({ farther });
    rf_look(rf_farther + 1.5, rf_farther - 8, 3.5, 100, -23, 12);
  }, 8, 2, 1, false);
  rf_both("turned", [=]()
  {
    reset();
    rf_show({ turned });
    rf_near_lamp(true, 100, -3, 3);
    rf_look(99, -11, 6, 80, -28, 23);
  }, 10, 2, 1);
  rf_both("batches", [=]() { reset(); rf_show({ batches }); rf_look(200, -12, 4, 90, -15); }, n_nodes * per_node,
          n_nodes, n_nodes);
  // The last scene goes to POV-Ray, which must hold its objects once each.
  rf_both("pov", [=]() { reset(); rf_show({ turned }); rf_look(100, -12, 5, 90, -22); }, 10, 2, 1);
  rf_pov_expect = 10;

  rf_keep = keep_dir != 0;
  rf_stem = GForm("%s/rnr_frame_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_frame_tick()", 1000, kTRUE);
  t->TurnOn();
}
