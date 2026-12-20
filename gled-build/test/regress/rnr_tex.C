// RectTerrains and textured lenses as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in still
// scenes; compares the pictures and counts the renderables and instanced draws. See test/README.md.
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
  struct TxShot
  {
    TString               fName;   // Of the picture: <scene>_<renderables|noinstancing|off>.
    bool                  bRenderables, bInstancing;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    Int_t                 fExpect, fInstanced; // Renderables and instanced draws of a render.
    Int_t                 fPovObjects;    // Objects in the POV-Ray file the render writes; -1 for no file.
    ULong64_t             fDrawn = 0, fInstancedDrawn = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    tx_tol       = 2;
  const double tx_max_share = 0.0005;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C.
  const double tx_pov_max_share = 0.0002;

  std::vector<TxShot> tx_shots;
  TString        tx_stem, tx_only, tx_pov_dir;
  bool           tx_keep = false;
  Scene         *tx_scene = 0;
  ZNode         *tx_cam   = 0;
  Lamp          *tx_near  = 0;
  std::vector<ZNode*> tx_groups;            // Shown one at a time.

  template<class T> T* tx_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* tx_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = tx_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  ZNode* tx_group(const char* name, Float_t x)
  {
    ZNode *n = tx_node(tx_scene, name);
    n->SetPos(x, 0, 0);
    tx_groups.push_back(n);
    return n;
  }

  void tx_show(ZNode* shown)
  {
    for (ZNode *g : tx_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == shown);
    }
  }

  void tx_look(Float_t x, Float_t y, Float_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(tx_cam);
    tx_cam->SetPos(x, y, z);
    tx_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  void tx_near_lamp(bool on, Float_t x = 0, Float_t y = 0, Float_t z = 0)
  {
    {
      GLensWriteHolder wlck(tx_near);
      tx_near->SetPos(x, y, z);
    }
    tx_scene->GetGlobLamps()->RemoveAll(tx_near);
    if (on) tx_scene->GetGlobLamps()->Add(tx_near);
  }

  // Hills of nx by ny heights; variant moves them.
  std::vector<Float_t> tx_heights(Int_t nx, Int_t ny, Float_t amp, int variant = 0)
  {
    std::vector<Float_t> h(nx * ny);
    for (Int_t j = 0; j < ny; ++j)
      for (Int_t i = 0; i < nx; ++i)
        h[j * nx + i] = amp * (0.6 * std::sin(0.31 * i + 0.9 * variant) * std::cos(0.23 * j) +
                               0.3 * std::sin(0.11 * (i + 2 * j)) + 0.004 * i * j / (1 + variant));
    return h;
  }

  // A terrain of nx by ny cells of side d, centred on its parent's origin.
  RectTerrain* tx_terrain(ZList* l, const char* name, Int_t nx, Int_t ny, Float_t d, UChar_t mode, Float_t amp = 1,
                          int variant = 0)
  {
    RectTerrain *t = tx_lens<RectTerrain>(name);
    const std::vector<Float_t> h = tx_heights(nx, ny, amp, variant);
    t->SetFromArray(nx, ny, &h[0]);
    t->SetDx(d);
    t->SetDy(d);
    t->SetRnrMode(mode);
    t->SetPos(-0.5 * (nx - 1) * d, -0.5 * (ny - 1) * d, 0);
    if (l) l->Add(t);
    return t;
  }

  // An RGBA picture of w by h texels as a TGA file, rows from the bottom. Patterns: 0 and 1 not symmetric, with
  // alpha; 2 a checker of single texels; 3 a grey light map of blobs; 4 a dark checker.
  void tx_write_tga(const TString& file, int w, int h, int pattern)
  {
    FILE *fp = fopen(file, "wb");
    UChar_t hd[18] = { 0 };
    hd[2] = 2;
    hd[12] = w & 0xff; hd[13] = w >> 8; hd[14] = h & 0xff; hd[15] = h >> 8;
    hd[16] = 32; hd[17] = 8;
    fwrite(hd, 1, 18, fp);
    std::vector<UChar_t> px(4 * w * h);
    for (int y = 0; y < h; ++y)
    {
      for (int x = 0; x < w; ++x)
      {
        int r, g, b, a;
        if (pattern == 0)
        {
          r = 40 + 200 * x / w; g = 40 + 200 * y / h; b = ((x / 8 + y / 8) % 2) ? 230 : 30;
          a = 60 + 190 * (x + 2 * y) / (3 * w);
        }
        else if (pattern == 1)
        {
          r = (y / 4) % 2 ? 220 : 60; g = 150; b = 255 * x / w; a = 255 - 150 * y / h;
        }
        else if (pattern == 4)
        {
          r = 30 + 50 * ((x / 8 + y / 8) % 2); g = 25 + 30 * x / w; b = 40; a = 255;
        }
        else if (pattern == 2)
        {
          r = g = b = (x + y) % 2 ? 235 : 20; a = 255;
        }
        else
        {
          const double d1 = std::hypot(x - 0.3 * w, y - 0.6 * h), d2 = std::hypot(x - 0.75 * w, y - 0.25 * h);
          r = g = b = (int) (255 * (0.35 + 0.65 * std::min(1.0, 0.4 * std::exp(-d1 * d1 / (0.03 * w * w)) +
                                                          0.5 * std::exp(-d2 * d2 / (0.01 * w * w)) +
                                                          0.4 * std::sin(0.2 * x) * std::sin(0.15 * y) + 0.4)));
          a = 255;
        }
        UChar_t *q = &px[4 * (y * w + x)];
        q[0] = b; q[1] = g; q[2] = r; q[3] = a;
      }
    }
    fwrite(px.data(), 1, px.size(), fp);
    fclose(fp);
  }

  TString tx_img_dir;

  // The refill stress: a terrain in the lists of three spheres with many spheres between, its colour changed every
  // millisecond while the pupil renders. A refill while an instanced draw names the mesh shows in validation.
  ZNode       *tx_refill  = 0;
  RectTerrain *tx_refill_t = 0;
  TTimer      *tx_refill_timer = 0;
  int          tx_refill_writes = 0;
  Board  *tx_pov_moved = 0;   // Moved for a second POV-Ray frame, which must write no image.

  long tx_count_images(const TString& dir)
  {
    void *d = gSystem->OpenDirectory(dir + "/meshes");
    if ( ! d) return 0;
    long n = 0;
    while (const char *e = gSystem->GetDirEntry(d)) if (TString(e).EndsWith(".tga")) ++n;
    gSystem->FreeDirectory(d);
    return n;
  }
  // Holds the images, which a lens with no other reference would leave when a link lets go of it.
  ZList  *tx_images = 0;

  // An image of a pattern, its texels in int_fmt, combined by env. The file stays to the end, as Mirror and Load
  // read it again.
  ZImage* tx_image(const char* name, int pattern, Int_t int_fmt = GL_RGBA8, Int_t env = GL_MODULATE, int size = 64)
  {
    const TString file = GForm("%s/%s.tga", tx_img_dir.Data(), name);
    tx_write_tga(file, size, size, pattern);
    ZImage *im = tx_lens<ZImage>(name);
    tx_images->Add(im);
    im->SetFile(file);
    im->SetIntFmt(int_fmt);
    im->SetEnvMode(env);
    im->Load();
    return im;
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  enum { TX_NoInstancing = 1 };

  // A scene drawn the renderables way first, with TX_NoInstancing also without instancing, then the old way; setup runs
  // before the first. Taken only when tx_only is empty or names it among its words. pov_objects >= 0 makes the first
  // render write a POV-Ray file, which must hold that many objects.
  void tx_both(const TString& name, std::function<void()> setup, Int_t expect, Int_t instanced, int flags = 0,
               Int_t pov_objects = -1)
  {
    if ( ! tx_only.IsNull() && ! (" " + tx_only + " ").Contains(" " + name + " ")) return;
    TxShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = s.bInstancing = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    s.fInstanced   = instanced;
    s.fPovObjects  = pov_objects;
    tx_shots.push_back(s);
    s.fSetup       = {};
    s.fPovObjects  = -1;
    if (flags & TX_NoInstancing)
    {
      s.fName = name + "_noinstancing";
      s.bInstancing = false;
      s.fInstanced = 0;
      tx_shots.push_back(s);
    }
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.bInstancing = true;
    tx_shots.push_back(s);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString tx_file(const TString& name) { return tx_stem + "_" + name; }
  TString tx_pov_file(const TString& name) { return tx_file(name) + "_pov/scene.pov"; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool tx_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(tx_file(name) + ".tga", "rb");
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
  bool tx_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! tx_read(a, pa) || ! tx_read(b, pb) || pa.size() != pb.size()) return false;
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

  const TxShot* tx_find(const TString& name)
  {
    for (const TxShot &s : tx_shots) if (s.fName == name) return &s;
    return 0;
  }

  // The objects PovWriter wrote, from the first line of its scene file; -1 when there is none.
  long tx_pov_objects(const TString& file)
  {
    FILE *fp = fopen(file, "r");
    if ( ! fp) return -1;
    long n = -1;
    if (fscanf(fp, "// A render of a Gled pupil, written by PovWriter: %ld objects", &n) != 1) n = -1;
    fclose(fp);
    return n;
  }

  int tx_analyse()
  {
    int failed = 0;
    for (const TxShot &s : tx_shots)
    {
      if ( ! s.bRenderables) continue;
      const bool    instancing = s.bInstancing;
      const TString base       = s.fName(0, s.fName.Last('_'));
      // A scene with instancing against the old way; without instancing against the scene with instancing, which draws
      // by the same program and must equal it.
      const TxShot *ref        = tx_find(base + (instancing ? "_off" : "_renderables"));
      // A render draws fExpect renderables in fInstanced instanced draws; the scene can take more than one render.
      const ULong64_t renders = s.fExpect > 0 ? s.fDrawn / s.fExpect : 0;
      bool   pass = s.fExpect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      pass = pass && s.fInstancedDrawn == renders * s.fInstanced;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! ref || ! tx_diff(ref->fName, s.fName, over, dmax, npx, instancing ? tx_tol : 0)) pass = false;
      const double share = (double) over / npx;
      if (instancing ? share > tx_max_share : over > 0) pass = false;
      TString pov;
      if (s.fPovObjects >= 0)
      {
        const long n = tx_pov_objects(tx_pov_file(base));
        if (n != s.fPovObjects) pass = false;
        pov.Form("; POV-Ray objects %ld, %d expected", n, s.fPovObjects);
      }
      if ( ! pass) ++failed;
      if (instancing)
        printf("rnr_tex: %-10s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables drawn "
               "%llu, %d a render; instanced draws %llu, %d a render%s  %s\n",
               base.Data(), dmax, tx_tol, over, npx, 100 * share,
               100 * tx_max_share, (unsigned long long) s.fDrawn, s.fExpect, (unsigned long long) s.fInstancedDrawn,
               s.fInstanced, pov.Data(), pass ? "ok" : "FAILED");
      else
        printf("rnr_tex: %-10s renderables - noinstancing max %3d, %zu pixels differ (none may); renderables drawn "
               "%llu, %d a render; instanced draws %llu  %s\n",
               base.Data(), dmax, over, (unsigned long long) s.fDrawn, s.fExpect,
               (unsigned long long) s.fInstancedDrawn, pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "heights_renderables", "reheights_renderables", "the heights changed" },
      { "heights_renderables", "colsep_renderables",    "the colours turned off" },
      { "stale_renderables",   "mirrored_renderables",  "the texels mirrored" },
      { "stale_renderables",   "envchanged_renderables", "the env mode changed" },
      { "stale_renderables",   "relinked_renderables",  "the link moved to another image" },
      { "stale_renderables",   "unloaded_renderables",  "the image made unbindable" },
      { "stale_renderables",   "untextured_renderables", "the texture taken away" },
      { "unloaded_renderables", "reloaded_renderables", "the image loaded again" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! tx_find(p.fA) || ! tx_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = tx_diff(p.fA, p.fB, over, dmax, npx, tx_tol) && over > 100;
      if ( ! pass) ++failed;
      printf("rnr_tex: %-13s != %-13s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, tx_tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_tex: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool tx_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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
  int tx_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", tx_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! tx_read_tga(tx_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! tx_read_tga(tx_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_tex: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n",
             tx_pov_dir.Data());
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
    bool         close = both > 0;
    for (int c = 0; c < 3 && both > 0; ++c) close = close && std::abs(sum_g[c] - sum_p[c]) / both <= 24;
    // The mean colour in each of 8 by 6 cells that both cover with 200 pixels or more, so that a texture shows by
    // its place: at most 24 levels apart.
    const int nx = 8, ny = 6;
    std::vector<Double_t> cg(nx * ny * 3, 0), cp(nx * ny * 3, 0);
    std::vector<size_t>   cn(nx * ny, 0);
    for (int y = 0; y < h; ++y)
    {
      for (int x = 0; x < w; ++x)
      {
        const size_t i = (size_t) y * w + x;
        const bool a = g[3*i] > 8 || g[3*i + 1] > 8 || g[3*i + 2] > 8, b = p[3*i] > 8 || p[3*i + 1] > 8 || p[3*i + 2] > 8;
        if ( ! a || ! b) continue;
        const int k = (y * ny / h) * nx + x * nx / w;
        ++cn[k];
        for (int c = 0; c < 3; ++c) { cg[3*k + c] += g[3*i + c]; cp[3*k + c] += p[3*i + c]; }
      }
    }
    double worst = 0;
    for (int k = 0; k < nx * ny; ++k)
      for (int c = 0; c < 3 && cn[k] >= 200; ++c) worst = std::max(worst, std::abs(cg[3*k + c] - cp[3*k + c]) / cn[k]);
    printf("rnr_tex: POV-Ray mean colours by cell: at most %.1f levels apart (24 at most)  %s\n", worst,
           worst <= 24 ? "ok" : "FAILED");
    close = close && worst <= 24;
    const bool   pass  = share <= tx_pov_max_share && close;
    printf("rnr_tex: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * tx_pov_max_share, share <= tx_pov_max_share ? "ok" : "FAILED");
    printf("rnr_tex: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f (24 levels apart at "
           "most)  %s\n", both, sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both,
           sum_p[2] / both, close ? "ok" : "FAILED");
    return pass ? 0 : 1;
  }

  void tx_clean()
  {
    if ( ! tx_img_dir.IsNull()) gSystem->Exec(GForm("rm -rf '%s'", tx_img_dir.Data()));
    if (tx_keep) return;
    for (const TxShot &s : tx_shots)
    {
      gSystem->Unlink(tx_file(s.fName) + ".tga");
      if (s.fPovObjects >= 0)
        gSystem->Exec(GForm("rm -rf '%s'", (tx_file(s.fName(0, s.fName.Last('_'))) + "_pov").Data()));
    }
  }
}

void rnr_tex_refill()
{
  GLensWriteHolder wlck(tx_refill_t);
  const Float_t c = (++tx_refill_writes % 2) ? 0.2 : 0.8;
  tx_refill_t->SetMinCol(c, 0.5, 1 - c);
}

void rnr_tex_tick()
{
  // As rnr_box.C: per shot, run its setup and set the switches in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, instanced_before = 0, pov_before = 0;
  static int       tx_failed = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(tx_cam);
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
      if (gSystem->GetPathInfo(tx_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(tx_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(tx_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_tex: the pupil's size has settled; taking %zu pictures.\n", tx_shots.size());
    k = 2;
    if (tx_refill)
    {
      tx_show(tx_refill);
      tx_look(2700, -9, 6, 90, -30);
      UseRenderables(true);
      UseInstancing(true);
      tx_refill_timer = new TTimer("rnr_tex_refill()", 1, kTRUE);
      tx_refill_timer->TurnOn();
      k = 7;
      return;
    }
  }
  if (k == 7)
  {
    static int n = 0;
    if (++n < 5) return;
    tx_refill_timer->TurnOff();
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn();
    printf("rnr_tex: refill stress: %d writes, %llu renderables drawn; validation reports a mesh changed under an "
           "instanced draw\n",
           tx_refill_writes, (unsigned long long) drawn);
    k = 2;
    return;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it, and its POV-Ray file by the first render
    // after the request: wait for them, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && n_wait++ < 30)
    {
      if (gSystem->AccessPathName(tx_file(tx_shots[shot].fName) + ".tga")) return;
      if (tx_shots[shot].fPovObjects >= 0 && SetRnrPov(0) == pov_before) return;
    }
    n_wait = 0;
    UseInstancing(true);
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn(), instanced = InstancedDrawn();
    if (shot >= 0)
    {
      tx_shots[shot].fDrawn     = drawn - drawn_before;
      tx_shots[shot].fInstancedDrawn = instanced - instanced_before;
    }
    if (++shot >= (int) tx_shots.size())
    {
      tx_failed = tx_analyse();
      tx_clean();
      if (tx_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_tex.C", tx_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      pov_before = SetRnrPov(tx_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(tx_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    TxShot &s = tx_shots[shot];
    // A setup that throws fails its shot, which then takes no picture.
    try
    {
      if (s.fSetup) s.fSetup();
    }
    catch (Exc_t& e)
    {
      printf("rnr_tex: the setup of %s threw: %s\n", s.fName.Data(), e.Data());
    }
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(s.bInstancing);
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    const TxShot &s = tx_shots[shot];
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    UseInstancing(s.bInstancing);
    instanced_before  = InstancedDrawn();
    if (s.fPovObjects >= 0)
    {
      gSystem->mkdir(tx_file(s.fName(0, s.fName.Last('_'))) + "_pov", true);
      pov_before = SetRnrPov(tx_pov_file(s.fName(0, s.fName.Last('_'))));
    }
    g_pupil->EmitDumpImageRay(tx_file(s.fName), 1, false, false);
    k = 2;
    return;
  }
  static long n_images = 0;
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == pov_before && ++n_pov_wait < 30) return;
    tx_failed += SetRnrPov(0) == pov_before ? 1 : tx_pov_compare();
    // A second frame, a board moved: its image files exist already.
    n_images = tx_count_images(tx_pov_dir);
    {
      GLensWriteHolder wlck(tx_pov_moved);
      tx_pov_moved->SetPos(1.2, -1.4, 0.2);
    }
    pov_before = SetRnrPov(tx_pov_dir + "/scene2.pov");
    k = 5;
    return;
  }
  if (k == 5)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == pov_before && ++n_pov_wait < 30) return;
    const long n = tx_count_images(tx_pov_dir);
    const bool pass = SetRnrPov(0) != pov_before && n == n_images && n > 0;
    printf("rnr_tex: POV-Ray second frame, a board moved: image files %ld, before %ld  %s\n", n, n_images,
           pass ? "ok" : "FAILED");
    if ( ! pass) ++tx_failed;
    printf("rnr_tex: %s\n", tx_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_tex.C", tx_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_tex(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_tex.C");
  tx_only    = only ? only : "";
  tx_pov_dir = pov_dir ? pov_dir : "";
  const TString demos = GForm("%s/demos/Geom1", gSystem->Getenv("GLEDSYS"));

  tx_scene = new Scene("RnrTex");
  g_queen->CheckIn(tx_scene);
  g_queen->Add(tx_scene);
  g_scene = tx_scene;
  // Back faces culled: the pupil draws them as lines, which POV-Ray does not.
  ZGlLightModel *cull = tx_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  tx_scene->SetRnrMod(cull);

  // coaster.C's sun: positional, far enough to light like a directional lamp.
  Lamp *sun = tx_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  tx_scene->Add(sun);
  tx_scene->GetGlobLamps()->Add(sun);
  tx_near = tx_lens<Lamp>("Near lamp");
  tx_near->SetDrawLamp(false);
  tx_near->SetLampScale(1);
  tx_near->SetDiffuse(0.8, 0.7, 0.5);
  tx_near->SetAmbient(0, 0, 0);
  tx_near->SetLinAtt(0.15);
  tx_near->SetQuadAtt(0.05);
  tx_scene->Add(tx_near);

  RGBAPalette *ribbon = tx_lens<RGBAPalette>("Ribbon");
  ribbon->SetMarksFromPOVFile(demos + "/ribbon1.pov");

  //----------------------------------------------------------------------------
  // RectTerrain without a texture
  //----------------------------------------------------------------------------

  // Flat shading, colours from a ribbon, as images.C's terrain.
  ZNode *flat = tx_group("Flat", 0);
  RectTerrain *flat_t = tx_terrain(flat, "Flat terrain", 48, 36, 0.25, RectTerrain::RM_FlatTring);
  flat_t->SetRibbon(ribbon);
  flat_t->SetColSep(2);

  // Smooth shading, colours from the terrain's two.
  ZNode *smooth = tx_group("Smooth", 100);
  RectTerrain *smooth_t = tx_terrain(smooth, "Smooth terrain", 48, 36, 0.25, RectTerrain::RM_SmoothTring);
  smooth_t->SetMinCol(0.2, 0.5, 0.1);
  smooth_t->SetMaxCol(0.9, 0.8, 0.6);
  smooth_t->SetColSep(1.5);

  // Under a lamp close by: smooth with colours, smooth and flat without.
  ZNode *near = tx_group("Near", 200);
  for (int i = 0; i < 3; ++i)
  {
    RectTerrain *t = tx_terrain(near, GForm("Near terrain %d", i), 24, 30, 0.2,
                                i == 2 ? RectTerrain::RM_FlatTring : RectTerrain::RM_SmoothTring, 0.6, i);
    t->SetPos(-8 + 5.5 * i, -3, 0);
    t->SetMinCol(0.6, 0.6, 0.7);
    if (i > 0) t->SetColSep(0);
  }

  // Under a colour fader: without colours, faded; with colours, which neither way fades.
  ZGlColorFader *fader = tx_lens<ZGlColorFader>("Fader");
  fader->SetColorFac(1.3, 0.7, 0.8, 1);
  ZNode *faded = tx_group("Faded", 300);
  faded->SetRnrMod(fader);
  for (int i = 0; i < 2; ++i)
  {
    RectTerrain *t = tx_terrain(faded, GForm("Faded terrain %d", i), 30, 30, 0.2, RectTerrain::RM_SmoothTring, 0.7, i);
    t->SetPos(-6.5 + 7 * i, -3, 0);
    t->SetMinCol(0.4, 0.5, 0.8);
    if (i == 0) t->SetColSep(0);
  }

  // The origin modes, each terrain with a box as its child, which the origin's shift must not move.
  ZNode *origin = tx_group("Origin", 400);
  const UChar_t modes[3] = { RectTerrain::OM_Edge, RectTerrain::OM_Border, RectTerrain::OM_Center };
  for (int i = 0; i < 3; ++i)
  {
    RectTerrain *t = tx_terrain(origin, GForm("Origin terrain %d", i), 16, 16, 0.25, RectTerrain::RM_SmoothTring,
                                0.5, i);
    t->SetPos(-7 + 5.5 * i, -1, 0);
    t->SetOriginMode(modes[i]);
    if (i == 1) t->SetBorder(true);
    Box *b = tx_lens<Box>(GForm("Origin box %d", i));
    b->SetABC(0.6, 0.6, 1.6);
    b->SetPos(0, 0, 1);
    b->SetColor(0.9, 0.3, 0.2);
    t->Add(b);
  }

  // The modes the old way keeps: quads per cell, quad strips, triangle strips.
  ZNode *fallback = tx_group("Fallback", 500);
  const UChar_t fb_modes[3] = { RectTerrain::RM_Histo, RectTerrain::RM_SmoothSquare, RectTerrain::RM_FlatTring };
  for (int i = 0; i < 3; ++i)
  {
    RectTerrain *t = tx_terrain(fallback, GForm("Fallback terrain %d", i), 20, 20, 0.25, fb_modes[i], 0.5, i);
    t->SetPos(-8 + 5.5 * i, -2.5, 0);
    if (i == 2) t->SetUseTringStrips(true);
  }

  // Heights and colours changed between renders.
  ZNode *heights = tx_group("Heights", 600);
  RectTerrain *heights_t = tx_terrain(heights, "Heights terrain", 40, 30, 0.25, RectTerrain::RM_SmoothTring);
  heights_t->SetRibbon(ribbon);
  heights_t->SetColSep(1);

  // One terrain in the lists of three spheres: three draws of one mesh in one batch.
  ZNode *linked = tx_group("Linked", 700);
  RectTerrain *linked_t = tx_terrain(0, "Linked terrain", 14, 12, 0.2, RectTerrain::RM_SmoothTring, 0.4);
  linked_t->SetPos(-1.3, 0.4, -0.5);
  for (int i = 0; i < 3; ++i)
  {
    Sphere *s = tx_lens<Sphere>(GForm("Linked sphere %d", i));
    s->SetRadius(0.3);
    s->SetLOD(12);
    s->SetColor(0.8, 0.7 - 0.2 * i, 0.3);
    s->SetPos(-4 + 4 * i, 0, 0.5 * i);
    s->SetRotByDegrees(25 * i, 0, 0);
    s->Add(linked_t);
    linked->Add(s);
  }

  //----------------------------------------------------------------------------
  // Textures
  //----------------------------------------------------------------------------

  tx_images = tx_lens<ZList>("Images");
  g_queen->Add(tx_images);
  tx_img_dir = gSystem->TempDirectory();
  tx_img_dir += GForm("/rnr_tex_img_%d", gSystem->GetPid());
  gSystem->mkdir(tx_img_dir, true);
  sun->SetSpecular(0.8, 0.8, 0.8);
  tx_near->SetSpecular(0.9, 0.9, 0.9);

  // Four env modes by six kinds of texels from one RGBA picture, base colours at alpha 0.5, blended in place over
  // the black background, so that colour and alpha both show. DECAL is undefined but for RGB and RGBA: it falls back.
  ZGlBlending *in_place = tx_lens<ZGlBlending>("InPlace");
  in_place->SetBlendOp(ZRnrModBase::O_On);
  in_place->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *envmodes = tx_group("Envmodes", 1000);
  ZNode *env_scope = tx_node(envmodes, "EnvScope", in_place);
  {
    const Int_t envs[4]  = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE };
    const Int_t fmts[6]  = { GL_RGB8, GL_RGBA8, GL_LUMINANCE8, GL_LUMINANCE8_ALPHA8, GL_INTENSITY8, GL_ALPHA8 };
    const Float_t cols[4][3] = { { 0.9, 0.7, 0.3 }, { 0.3, 0.8, 0.9 }, { 0.6, 0.9, 0.4 }, { 0.9, 0.4, 0.8 } };
    for (int e = 0; e < 4; ++e)
    {
      for (int f = 0; f < 6; ++f)
      {
        ZImage *im = tx_image(GForm("Env %d %d", e, f), 0, fmts[f], envs[e]);
        if (envs[e] == GL_BLEND) im->SetEnvColor(1, 0.2, 0.1, 0.8);
        RectTerrain *t = tx_terrain(env_scope, GForm("Env terrain %d %d", e, f), 8, 8, 0.18,
                                    RectTerrain::RM_SmoothTring, 0.15, e + f);
        t->SetPos(-5.4 + 1.8 * f, -3.6 + 1.9 * e, 0);
        t->SetColSep(0);
        t->SetMinCol(cols[e][0], cols[e][1], cols[e][2], 0.5);
        t->SetTexture(im);
      }
    }
  }

  // A shiny material, MODULATE by a dark texture: with the specular colour separate, and without.
  ZImage *dark = tx_image("Dark", 4, GL_RGB8, GL_MODULATE);
  ZGlMaterial *shiny = tx_lens<ZGlMaterial>("Shiny");
  shiny->SetSpecular(0.9, 0.9, 0.9, 1);
  shiny->SetShininess(5);
  ZGlLightModel *separate = tx_lens<ZGlLightModel>("Separate");
  separate->SetLightModelOp(ZRnrModBase::O_On);
  separate->SetLiMoColorCtrl(GL_SEPARATE_SPECULAR_COLOR);
  ZNode *specular = tx_group("Specular", 1100);
  for (int i = 0; i < 2; ++i)
  {
    ZNode *n = tx_node(specular, GForm("Specular scope %d", i), shiny);
    n->SetPos(-3.2 + 6.4 * i, 0, 0);
    if (i == 0) n->MakeRnrModList(separate);
    RectTerrain *t = tx_terrain(n, GForm("Specular terrain %d", i), 24, 24, 0.22, RectTerrain::RM_SmoothTring, 0.6, i);
    t->SetColSep(0);
    t->SetMinCol(0.8, 0.8, 0.8);
    t->SetTexture(dark);
  }

  // Flat shading with a checker of single texels: the coordinate must not be flat.
  ZImage *fine = tx_image("Fine", 2, GL_RGB8, GL_MODULATE, 32);
  ZNode *flattex = tx_group("Flattex", 1200);
  RectTerrain *flattex_t = tx_terrain(flattex, "Flattex terrain", 12, 12, 0.6, RectTerrain::RM_FlatTring, 0.8);
  flattex_t->SetColSep(0);
  flattex_t->SetMinCol(0.9, 0.9, 0.9);
  flattex_t->SetTexture(fine);

  // One terrain whose image changes between renders: texels, env mode, link, bindable or not, no texture.
  ZImage *stale_a = tx_image("Stale A", 0, GL_RGBA8, GL_MODULATE);
  // Kept in memory, which Mirror needs.
  stale_a->SetUseShadowing(false);
  ZImage *stale_b = tx_image("Stale B", 1, GL_RGB8, GL_MODULATE);
  ZNode *stale = tx_group("Stale", 1300);
  RectTerrain *stale_t = tx_terrain(stale, "Stale terrain", 20, 16, 0.4, RectTerrain::RM_SmoothTring, 0.5);
  stale_t->SetRibbon(ribbon);
  stale_t->SetTexture(stale_a);

  // An image over a subtree as a node's mod: the lenses without a texture of their own stay the old way's, the one
  // with its own image is drawn.
  ZImage *scope_img = tx_image("Scope image", 1, GL_RGB8, GL_MODULATE);
  ZImage *own_img   = tx_image("Own image", 0, GL_RGBA8, GL_MODULATE);
  ZNode *scope_group = tx_group("Scope", 1400);
  ZNode *scope = tx_node(scope_group, "ImageScope", scope_img);
  {
    Box *b = tx_lens<Box>("Scope box");
    b->SetABC(1.2, 1.2, 1.2);
    b->SetPos(-4.5, 0, 0.6);
    b->SetColor(0.9, 0.8, 0.6);
    scope->Add(b);
    Sphere *sp = tx_lens<Sphere>("Scope sphere");
    sp->SetRadius(0.7);
    sp->SetLOD(16);
    sp->SetPos(-2, 0, 0.7);
    sp->SetColor(0.7, 0.9, 0.7);
    scope->Add(sp);
    RectTerrain *bare = tx_terrain(scope, "Scope bare terrain", 10, 10, 0.2, RectTerrain::RM_SmoothTring, 0.3);
    bare->SetPos(0, -1, 0);
    bare->SetColSep(0);
    RectTerrain *own = tx_terrain(scope, "Scope own terrain", 10, 10, 0.2, RectTerrain::RM_SmoothTring, 0.3, 1);
    own->SetPos(2.6, -1, 0);
    own->SetColSep(0);
    own->SetTexture(own_img);
  }

  // Magnification NEAREST and LINEAR close up; minification by mipmaps at a grazing angle.
  ZNode *filters = tx_group("Filters", 1500);
  for (int i = 0; i < 3; ++i)
  {
    ZImage *im = tx_image(GForm("Filter %d", i), 0, GL_RGBA8, GL_MODULATE, i == 2 ? 128 : 16);
    im->SetMagFilter(i == 0 ? GL_NEAREST : GL_LINEAR);
    im->SetMinFilter(i == 2 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    RectTerrain *t = tx_terrain(filters, GForm("Filter terrain %d", i), 10, i == 2 ? 60 : 10, i == 2 ? 0.25 : 0.3,
                                RectTerrain::RM_SmoothTring, 0.2, i);
    t->SetPos(i == 2 ? 2.5 : -4 + 3.2 * i, i == 2 ? 2 : -2, 0);
    t->SetColSep(0);
    t->SetMinCol(1, 1, 1);
    t->SetTexture(im);
  }

  // coaster.C's ground: colours from a ribbon, MODULATE by a grey light map with LINEAR filters.
  ZImage *light_map = tx_image("Light map", 3, GL_RGB8, GL_MODULATE, 128);
  light_map->SetMagFilter(GL_LINEAR);
  light_map->SetMinFilter(GL_LINEAR);
  ZNode *lightmap = tx_group("Lightmap", 1600);
  RectTerrain *lightmap_t = tx_terrain(lightmap, "Lightmap terrain", 60, 48, 0.2, RectTerrain::RM_SmoothTring, 1);
  lightmap_t->SetRibbon(ribbon);
  lightmap_t->SetColSep(1.5);
  lightmap_t->SetTexture(light_map);

  // Images A, B, B, A on four terrains, each in a batch of its own: a texture bound in one batch is not in the next.
  ZImage *img_a = tx_image("Image A", 0, GL_RGBA8, GL_MODULATE);
  ZImage *img_b = tx_image("Image B", 1, GL_RGB8, GL_REPLACE);
  ZNode *twice = tx_group("Twice", 1700);
  const char *order = "ABBA";
  for (int i = 0; i < 4; ++i)
  {
    RectTerrain *t = tx_terrain(twice, GForm("Twice terrain %d", i), 10, 10, 0.25, RectTerrain::RM_SmoothTring, 0.4, i);
    t->SetPos(-6 + 3.2 * i, -1.2, 0);
    t->SetColSep(0);
    t->SetMinCol(0.9, 0.85, 0.7);
    t->SetTexture(order[i] == 'A' ? img_a : img_b);
  }

  // Images A, B, A on three terrains in the transparent pass, sorted from far to near, each a draw of its own.
  ZGlBlending *sorted = tx_lens<ZGlBlending>("Sorted");
  sorted->SetBlendOp(ZRnrModBase::O_On);
  sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
  sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *blendtex = tx_group("Blendtex", 1800);
  ZNode *blend_scope = tx_node(blendtex, "BlendScope", sorted);
  blend_scope->SetPos(0, 20, 0);
  for (int i = 0; i < 3; ++i)
  {
    RectTerrain *t = tx_terrain(blend_scope, GForm("Blended terrain %d", i), 10, 10, 0.3, RectTerrain::RM_SmoothTring,
                                0.3, i);
    t->SetPos(-2.5 + 1.2 * i, -15 - 3 * i, 0.4 * i);
    t->SetColSep(0);
    t->SetMinCol(0.9, 0.8, 0.7, 0.6);
    t->SetTexture(i == 1 ? img_b : img_a);
  }

  //----------------------------------------------------------------------------
  // Boards
  //----------------------------------------------------------------------------

  auto board = [](ZList* l, const char* name, Float_t u, Float_t v, ZImage* im, Int_t udivs = 0, Int_t vdivs = 0)
  {
    Board *b = tx_lens<Board>(name);
    b->SetULen(u);
    b->SetVLen(v);
    b->SetUDivs(udivs);
    b->SetVDivs(vdivs);
    if (im) b->SetTexture(im);
    l->Add(b);
    return b;
  };

  // images.C's two boards, a logo by MODULATE under a colour and a picture by DECAL; a board of divisions.
  ZImage *logo   = tx_image("Logo", 0, GL_RGBA8, GL_MODULATE);
  ZImage *orchid = tx_image("Orchid", 1, GL_RGB8, GL_DECAL);
  ZNode *boards = tx_group("Boards", 2000);
  {
    Board *b1 = board(boards, "Logo board", 2.5 * 1.75, 2.5, logo);
    b1->SetColor(1, 0.7, 0.7);
    b1->SetPos(-3.5, 1.5, 0);
    Board *b2 = board(boards, "Orchid board", 2.5, 2.5, orchid);
    b2->SetPos(2.2, 1.5, 0);
    Board *b3 = board(boards, "Divided board", 3.5, 2, logo, 3, 2);
    b3->SetColor(0.7, 0.9, 1);
    b3->SetPos(0, -1.6, 0);
    b3->SetRotByDegrees(0, 0, 20);
  }

  // Coordinates from -0.5 to 1.5 by three wraps, as a quad and divided.
  ZNode *wraps = tx_group("Wraps", 2100);
  const Int_t wrap_modes[3] = { GL_REPEAT, GL_CLAMP, GL_CLAMP_TO_EDGE };
  for (int i = 0; i < 3; ++i)
  {
    ZImage *im = tx_image(GForm("Wrap %d", i), 0, GL_RGBA8, GL_REPLACE, 16);
    im->SetSWrap(wrap_modes[i]);
    im->SetTWrap(wrap_modes[i]);
    im->SetMagFilter(GL_LINEAR);
    for (int d = 0; d < 2; ++d)
    {
      Board *b = board(wraps, GForm("Wrap board %d %d", i, d), 2.2, 2.2, im, 2 * d, d);
      b->SetTexX0(-0.5); b->SetTexX1(1.5);
      b->SetTexY0(-0.5); b->SetTexY1(1.5);
      b->SetPos(-3.6 + 3.6 * i, d ? -1.4 : 1.4, 0);
    }
  }

  // A lamp close by over boards, smooth and flat, a quad and divided, untextured and textured: the split decides
  // the lighting.
  ZGlLightModel *flat_lm = tx_lens<ZGlLightModel>("FlatModel");
  flat_lm->SetShadeModelOp(ZRnrModBase::O_On);
  flat_lm->SetShadeModel(GL_FLAT);
  ZNode *nearboards = tx_group("Nearboards", 2200);
  for (int k = 0; k < 2; ++k)
  {
    ZNode *n = tx_node(nearboards, GForm("Shading %d", k), k ? flat_lm : 0);
    n->SetPos(k ? 3.3 : -3.3, 0, 0);
    for (int i = 0; i < 4; ++i)
    {
      Board *b = board(n, GForm("Near board %d %d", k, i), 2.6, 2.6, i % 2 ? dark : 0, i / 2 ? 4 : 0, i / 2 ? 3 : 0);
      b->SetColor(0.45, 0.4, 0.35);
      b->SetPos(i % 2 ? 1.4 : -1.4, i / 2 ? -1.4 : 1.4, 0);
    }
  }

  // Text, its strings drawn every render without display lists, between textured boards: FTGL's cache of the
  // texture bound is reset by each string, and the new path binds no texture on unit 0. Its font draws FTGL's glyphs,
  // the old way, not distance fields.
  ZNode *textcache = tx_group("Textcache", 2300);
  ZRlFont *ftgl = tx_lens<ZRlFont>("FTGL font");
  ftgl->SetMode(ZRlFont::FM_Texture);
  for (int i = 0; i < 3; ++i)
  {
    Board *b = board(textcache, GForm("Text board %d", i), 2.2, 1.6, i == 1 ? img_b : img_a);
    b->SetPos(-3.6 + 3.6 * i, 1.3, 0);
    Text *t = tx_lens<Text>(GForm("Text %d", i));
    t->SetText(GForm("Gled %d", i));
    t->SetFont(ftgl);
    t->SetUseDispList(false);
    t->SetFGCol(0.1, 0.1, 0.1);
    t->SetBGCol(1, 0.95, 0.6);
    t->SetFillBack(true);
    t->SetPos(-4.2 + 3.6 * i, -1.2, 0);
    t->SetScales(1.2, 1.2, 1);
    textcache->Add(t);
  }

  // Six boards of one shape in the images A, B, A, B, A, A, in one batch as the images' ops are safe: an instanced draw
  // of each image. Without instancing the last two draws are of one image, after B's pop restored the unit.
  ZNode *rowstex = tx_group("Rowstex", 2400);
  const char *row_order = "ABABAA";
  for (int i = 0; i < 6; ++i)
  {
    Board *b = board(rowstex, GForm("Row board %d", i), 2, 1.6, row_order[i] == 'A' ? img_a : img_b, 1, 1);
    b->SetColor(0.9, 0.9, 0.8);
    b->SetPos(-3.6 + 3.6 * (i % 3), i / 3 ? -1.2 : 1.2, 0);
  }

  // A textured board, then an untextured one of its shape, in one batch: two instanced draws, the second untextured.
  ZNode *leak = tx_group("Leak", 2500);
  {
    Board *b1 = board(leak, "Leak textured", 3, 2.4, img_a, 1, 1);
    b1->SetPos(-2, 0, 0);
    Board *b2 = board(leak, "Leak bare", 3, 2.4, 0, 1, 1);
    b2->SetPos(2, 0, 0);
    b2->SetColor(0.6, 0.8, 0.9);
  }

  // For POV-Ray: boards by REPLACE, MODULATE lit, DECAL of RGB and of RGBA, an untextured board, and a terrain by
  // MODULATE; lit on one side, nothing culled, as PovWriter makes culled faces an invisible interior. Both faces are
  // filled: a board falls back whose back faces are drawn as lines.
  ZGlLightModel *uncull = tx_lens<ZGlLightModel>("Uncull");
  uncull->SetFaceCullOp(ZRnrModBase::O_Off);
  uncull->SetShadeModelOp(ZRnrModBase::O_On);
  ZNode *pov = tx_group("Pov", 2600);
  pov->SetRnrMod(uncull);
  ZImage *pov_rgba  = tx_image("Pov RGBA", 0, GL_RGBA8, GL_DECAL, 32);
  ZImage *pov_rep   = tx_image("Pov replace", 1, GL_RGB8, GL_REPLACE, 32);
  ZImage *pov_mod   = tx_image("Pov modulate", 0, GL_RGB8, GL_MODULATE, 32);
  ZImage *pov_decal = tx_image("Pov decal", 1, GL_RGB8, GL_DECAL, 32);
  ZImage *pov_imgs[5] = { pov_rep, pov_mod, pov_decal, pov_rgba, 0 };
  Board *pov_moved = 0;
  for (int i = 0; i < 5; ++i)
  {
    Board *b = board(pov, GForm("Pov board %d", i), 2.4, 1.8, pov_imgs[i]);
    b->SetColor(0.9, 0.6 + 0.08 * i, 0.4);
    b->SetPos(-5 + 2.6 * (i % 4), i < 4 ? 1.6 : -1.6, 0);
    if (i == 4) pov_moved = b;
    // The lower half of the picture: written flipped, the board would show the upper.
    if (i == 1) b->SetTexY1(0.5);
  }
  RectTerrain *pov_t = tx_terrain(pov, "Pov terrain", 16, 12, 0.3, RectTerrain::RM_SmoothTring, 0.4, 1);
  pov_t->SetPos(-0.6, -3.2, 0);
  pov_t->SetColSep(0);
  pov_t->SetMinCol(0.8, 0.9, 0.7);
  pov_t->SetTexture(pov_mod);
  tx_pov_moved = pov_moved;

  if (tx_only.IsNull() || (" " + tx_only + " ").Contains(" refill "))
  {
    tx_refill = tx_group("Refill", 2700);
    tx_refill_t = tx_terrain(0, "Refill terrain", 14, 12, 0.2, RectTerrain::RM_SmoothTring, 0.4);
    tx_refill_t->SetPos(-1.3, 0.4, -0.5);
    for (int i = 0; i < 3; ++i)
    {
      Sphere *s = tx_lens<Sphere>(GForm("Refill holder %d", i));
      s->SetRadius(0.3);
      s->SetPos(-4 + 4 * i, 0, 0);
      s->Add(tx_refill_t);
      tx_refill->Add(s);
      for (int j = 0; i < 2 && j < 400; ++j)
      {
        Sphere *f = tx_lens<Sphere>(GForm("Refill filler %d %d", i, j));
        f->SetRadius(0.05);
        f->SetLOD(6);
        f->SetPos(-4 + 4 * i + 0.01 * j, 3, 0.005 * j);
        tx_refill->Add(f);
      }
    }
  }

  tx_cam = tx_lens<ZNode>("Cam");
  tx_scene->Add(tx_cam);

  // Back to the base: the near lamp off, the heights terrain as built. Only what a scene changed is written, as a
  // write during a render can show a stale program in validation.
  static bool s_near = false, s_heights = false, s_mirrored = false, s_stale = false;
  auto reset = [=]()
  {
    if (s_near) tx_near_lamp(false);
    s_near = false;
    if (s_mirrored)
    {
      GLensWriteHolder wlck(stale_a);
      stale_a->Mirror();
      s_mirrored = false;
    }
    if (s_stale)
    {
      {
        GLensWriteHolder wlck(stale_a);
        stale_a->SetEnvMode(GL_MODULATE);
        if ( ! stale_a->IsBindable())
        {
          stale_a->SetLoadAdBind(true);
          stale_a->Load();
        }
      }
      GLensWriteHolder wlck(stale_t);
      stale_t->SetTexture(stale_a);
      s_stale = false;
    }
    if ( ! s_heights) return;
    s_heights = false;
    GLensWriteHolder wlck(heights_t);
    const std::vector<Float_t> h = tx_heights(40, 30, 1, 0);
    heights_t->SetFromArray(40, 30, &h[0]);
    heights_t->SetColSep(1);
  };

  tx_both("flat", [=]() { reset(); tx_show(flat); tx_look(0, -13, 10, 90, -40); }, 1, 1);
  tx_both("smooth", [=]() { reset(); tx_show(smooth); tx_look(100, -13, 10, 90, -40); }, 1, 1);
  tx_both("nearlamp", [=]()
  {
    reset();
    tx_show(near);
    tx_near_lamp(true, 200, -2, 1.5);
    s_near = true;
    tx_look(200, -10, 6, 90, -30);
  }, 3, 3);
  tx_both("faded", [=]() { reset(); tx_show(faded); tx_look(300, -10, 7, 90, -35); }, 2, 2);
  // Three terrains and an instanced draw of their three boxes.
  tx_both("origin", [=]() { reset(); tx_show(origin); tx_look(400, -11, 6, 90, -25); }, 6, 4);
  tx_both("fallback", [=]() { reset(); tx_show(fallback); tx_look(500, -10, 7, 90, -35); }, 0, 0);
  tx_both("heights", [=]() { reset(); tx_show(heights); tx_look(600, -13, 10, 90, -40); }, 1, 1);
  tx_both("reheights", [=]()
  {
    reset();
    tx_show(heights);
    tx_look(600, -13, 10, 90, -40);
    s_heights = true;
    GLensWriteHolder wlck(heights_t);
    const std::vector<Float_t> h = tx_heights(40, 30, 1.3, 2);
    heights_t->SetFromArray(40, 30, &h[0]);
  }, 1, 1);
  // The colours turn off: the mesh is made again without them.
  tx_both("colsep", [=]()
  {
    reset();
    tx_show(heights);
    tx_look(600, -13, 10, 90, -40);
    s_heights = true;
    GLensWriteHolder wlck(heights_t);
    heights_t->SetColSep(0);
  }, 1, 1);
  // An instanced draw of the three spheres and one of the terrain's three draws.
  tx_both("linked", [=]() { reset(); tx_show(linked); tx_look(700, -7, 4, 90, -25); }, 6, 2, TX_NoInstancing);

  // Blended in place, each terrain alone in its batch: instanced draws of one, in order, are draws.
  tx_both("envmodes", [=]() { reset(); tx_show(envmodes); tx_look(1000, -8.5, 9, 90, -48); }, 20, 0, TX_NoInstancing);
  // A lamp close by, for highlights on both terrains.
  tx_both("specular", [=]()
  {
    reset();
    tx_show(specular);
    tx_near_lamp(true, 1100, -2, 1.2);
    s_near = true;
    tx_look(1100, -9, 6, 90, -32);
  }, 2, 2);
  tx_both("flattex", [=]() { reset(); tx_show(flattex); tx_look(1200, -6, 6, 90, -45); }, 1, 1);
  auto stale_look = [=]() { tx_show(stale); tx_look(1300, -10, 7, 90, -35); };
  tx_both("stale", [=]() { reset(); stale_look(); }, 1, 1);
  tx_both("mirrored", [=]()
  {
    reset();
    stale_look();
    s_mirrored = true;
    GLensWriteHolder wlck(stale_a);
    stale_a->Mirror();
  }, 1, 1);
  tx_both("envchanged", [=]()
  {
    reset();
    stale_look();
    s_stale = true;
    GLensWriteHolder wlck(stale_a);
    stale_a->SetEnvMode(GL_REPLACE);
  }, 1, 1);
  tx_both("relinked", [=]()
  {
    reset();
    stale_look();
    s_stale = true;
    GLensWriteHolder wlck(stale_t);
    stale_t->SetTexture(stale_b);
  }, 1, 1);
  // Not bindable: the image's PreDraw turns texturing off, and the terrain is drawn untextured both ways.
  tx_both("unloaded", [=]()
  {
    reset();
    stale_look();
    s_stale = true;
    GLensWriteHolder wlck(stale_a);
    // Not loaded again from its file at the bind.
    stale_a->SetLoadAdBind(false);
    stale_a->Unload();
  }, 1, 1);
  tx_both("reloaded", [=]() { reset(); stale_look(); }, 1, 1);
  tx_both("untextured", [=]()
  {
    reset();
    stale_look();
    s_stale = true;
    GLensWriteHolder wlck(stale_t);
    stale_t->SetTexture(0);
  }, 1, 1);
  tx_both("scope", [=]() { reset(); tx_show(scope_group); tx_look(1400, -8, 5, 90, -28); }, 1, 1);
  tx_both("filters", [=]() { reset(); tx_show(filters); tx_look(1500, -4.5, 1.6, 90, -15); }, 3, 3);
  tx_both("lightmap", [=]() { reset(); tx_show(lightmap); tx_look(1600, -11, 8, 90, -38); }, 1, 1);
  tx_both("twice", [=]() { reset(); tx_show(twice); tx_look(1700, -8, 5, 90, -30); }, 4, 4, TX_NoInstancing);
  tx_both("blendtex", [=]() { reset(); tx_show(blendtex); tx_look(1800, -10, 5, 90, -25); }, 3, 0, TX_NoInstancing);
  tx_both("boards", [=]() { reset(); tx_show(boards); tx_look(2000, -0.2, 8, 90, -88); }, 3, 3);
  tx_both("wraps", [=]() { reset(); tx_show(wraps); tx_look(2100, -0.2, 8, 90, -88); }, 6, 6);
  // Each board in a batch of its own, as the textured ones flush around their draws.
  tx_both("nearboards", [=]()
  {
    reset();
    tx_show(nearboards);
    tx_near_lamp(true, 2200, 0, 0.5);
    s_near = true;
    tx_look(2200, -0.2, 9, 90, -88);
  }, 8, 8);
  tx_both("textcache", [=]() { reset(); tx_show(textcache); tx_look(2300, -0.2, 8, 90, -88); }, 3, 3);
  tx_both("rowstex", [=]() { reset(); tx_show(rowstex); tx_look(2400, -0.2, 8, 90, -88); }, 6, 2, TX_NoInstancing);
  tx_both("leak", [=]() { reset(); tx_show(leak); tx_look(2500, -0.2, 7, 90, -88); }, 2, 2, TX_NoInstancing);

  // The last scene goes to POV-Ray.
  tx_both("pov", [=]() { reset(); tx_show(pov); tx_look(2600, -0.2, 9, 90, -88); }, 6, 6, 0, 6);

  tx_keep = keep_dir != 0;
  tx_stem = GForm("%s/rnr_tex_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_tex_tick()", 1000, kTRUE);
  t->TurnOn();
}
