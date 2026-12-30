// Spheres written as POV-Ray scenes by PovWriter, rendered by povray and compared with GL's pictures, in three
// frames; the later ones must write no mesh file, and the third is the first tile of a tiled dump. Transforms
// without an inverse are left out. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver, and the POV-Ray file the next
// render of a GL driver writes, which returns the files written.
namespace gled { void UseRenderables(Bool_t on); ULong64_t SetRnrPov(const char* file); }

namespace
{
  const int  rp_n_frames = 3;
  // The third frame is a dump of 2 by 2 tiles. Its POV-Ray file comes from the first tile, the top left quarter,
  // whose frustum is off the view's axis.
  const int  rp_tiled = 2, rp_n_tiles = 2;
  TString    rp_dir;
  bool       rp_keep  = false;
  int        rp_break = 0;  // 1 mirrors the camera, 2 scales an object, in the written file.
  ZNode     *rp_cam   = 0;
  Sphere    *rp_moved = 0;
  const int  rp_n_singular = 3; // Spheres whose transforms have no inverse, which POV-Ray would refuse.
  ULong64_t  rp_written_before = 0;
  int        rp_failed = 0;
  std::vector<Sphere*> rp_spheres;
  std::map<std::string, std::filesystem::file_time_type> rp_meshes[rp_n_frames];

  template<class T> T* rp_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  Sphere* rp_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t r, Int_t lod,
                    Float_t cr, Float_t cg, Float_t cb, Float_t a = 1)
  {
    Sphere *s = rp_lens<Sphere>(name);
    s->SetRadius(r);
    s->SetLOD(lod);
    s->SetColor(cr, cg, cb, a);
    s->SetPos(x, y, 0);
    l->Add(s);
    rp_spheres.push_back(s);
    return s;
  }

  ZNode* rp_node(ZList* l, const char* name, ZGlass* mod)
  {
    ZNode *n = rp_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  // A lamp is turned on in a scope that holds it.
  Lamp* rp_lamp(ZList* sc, const char* name, Float_t x, Float_t y, Float_t z, Float_t r, Float_t g, Float_t b)
  {
    Lamp *l = rp_lens<Lamp>(name);
    l->SetDrawLamp(false);
    l->SetPos(x, y, z);
    l->SetDiffuse(r, g, b);
    sc->Add(l);
    return l;
  }

  void rp_scene(ZNode* sc)
  {
    // The first row: materials under the scene's lamp.
    rp_sphere(sc, "Plain", -7.5, 5, 1, 20, 0.8, 0.35, 0.3);
    ZGlMaterial *shiny = rp_lens<ZGlMaterial>("ShinyMat");
    shiny->SetSpecular(0.9, 0.9, 0.9, 1);
    shiny->SetShininess(30);
    rp_sphere(rp_node(sc, "ShinyScope", shiny), "Shiny", -4.5, 5, 1, 20, 0.3, 0.5, 0.85);
    ZGlMaterial *red = rp_lens<ZGlMaterial>("RedMat");
    red->SetModeOp(ZRnrModBase::O_Off);
    red->SetAmbient(0.25, 0.05, 0.05, 1);
    red->SetDiffuse(0.85, 0.15, 0.1, 1);
    red->SetSpecular(0.5, 0.5, 0.5, 1);
    red->SetShininess(20);
    rp_sphere(rp_node(sc, "RedScope", red), "Red", -1.5, 5, 1, 20, 0.2, 0.9, 0.2);
    ZGlMaterial *glow = rp_lens<ZGlMaterial>("GlowMat");
    glow->SetEmission(0.35, 0.3, 0, 1);
    rp_sphere(rp_node(sc, "GlowScope", glow), "Glow", 1.5, 5, 1, 20, 0.3, 0.3, 0.6);
    ZGlLightModel *unlit = rp_lens<ZGlLightModel>("UnlitModel");
    unlit->SetLightModelOp(ZRnrModBase::O_Off);
    rp_sphere(rp_node(sc, "UnlitScope", unlit), "Unlit", 4.5, 5, 1, 20, 0.9, 0.75, 0.2);
    ZGlLightModel *flat = rp_lens<ZGlLightModel>("FlatModel");
    flat->SetShadeModelOp(ZRnrModBase::O_On);
    flat->SetShadeModel(GL_FLAT);
    rp_sphere(rp_node(sc, "FlatScope", flat), "Flat", 7.5, 5, 1, 12, 0.6, 0.8, 0.4);

    // The second row: blended, under a scaled and a rotated parent, under a spot in a scope.
    ZGlLightModel *cull = rp_lens<ZGlLightModel>("CullBack");
    cull->SetFaceCullOp(ZRnrModBase::O_On);
    ZGlBlending *sorted = rp_lens<ZGlBlending>("Sorted");
    sorted->SetBlendOp(ZRnrModBase::O_On);
    sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
    sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
    rp_sphere(rp_node(rp_node(sc, "CullScope", cull), "SortedScope", sorted), "Blended", -7.5, 0.5, 1, 24,
              0.95, 0.6, 0.2, 0.5);

    ZNode *squashed = rp_node(sc, "Squashed", 0);
    squashed->SetPos(-2.4, 0.5, 0);
    squashed->SetUseScale(true);
    squashed->SetScales(1.6, 1, 0.6);
    rp_sphere(squashed, "Egg1", -1.3, 0, 0.7, 20, 0.7, 0.7, 0.3);
    rp_sphere(squashed, "Egg2", 1.3, 0, 0.7, 20, 0.4, 0.7, 0.7);

    ZNode *turned = rp_node(sc, "Turned", 0);
    turned->SetPos(3.3, 0.5, 0);
    turned->SetRotByDegrees(35, 20, 15);
    rp_sphere(turned, "Turn1", -1.2, 0, 0.8, 20, 0.8, 0.5, 0.8);
    Sphere *t2 = rp_sphere(turned, "Turn2", 1.2, 0, 0.8, 20, 0.5, 0.8, 0.5);
    t2->SetUseScale(true);
    t2->SetScales(0.7, 1, 1.4);

    GlobalLamps *with_spot = rp_lens<GlobalLamps>("WithSpot");
    ZNode *spots = rp_node(sc, "SpotLit", with_spot);
    spots->SetModSelf(false);
    Lamp *spot = rp_lamp(spots, "SpotLamp", 7.3, 0.2, 4, 0.4, 0.7, 1);
    spot->SetLampScale(1);
    spot->RotateLF(1, 3, -TMath::PiOver2());
    spot->SetSpotCutOff(10);
    spot->SetSpotExp(3);
    with_spot->Add(spot);
    rp_sphere(spots, "Spot1", 7.3, 0.5, 1, 24, 0.85, 0.85, 0.85);

    // The third row: a lamp with attenuation in a scope, two other meshes, a colour fader.
    GlobalLamps *with_warm = rp_lens<GlobalLamps>("WithWarm");
    ZNode *warms = rp_node(sc, "WarmLit", with_warm);
    warms->SetModSelf(false);
    Lamp *warm = rp_lamp(warms, "WarmLamp", -3, -6.5, 3, 0.8, 0.45, 0.2);
    warm->SetLampScale(1);
    warm->SetQuadAtt(0.03);
    with_warm->Add(warm);
    rp_sphere(warms, "Warm1", -4.5, -4, 1, 20, 0.8, 0.8, 0.8);
    rp_sphere(warms, "Warm2", -1.5, -4, 1, 20, 0.5, 0.7, 0.9);
    rp_moved = rp_sphere(sc, "Low", 1.5, -4, 1, 8, 0.75, 0.6, 0.45);
    ZGlColorFader *fader = rp_lens<ZGlColorFader>("Fader");
    fader->SetColorFac(1.3, 0.7, 0.7, 1);
    Sphere *big = rp_sphere(sc, "Big", 5, -4, 1.2, 30, 0.6, 0.7, 0.8);
    big->SetRnrMod(fader);

    // Last, as they threw out of the traversal before they fell back: a sphere of radius 0, one under a node of
    // scale 0, and out of view one flattened under a turned node, a matrix of a zero row that POV-Ray calls singular.
    auto hidden = [](ZList* l, const char* name, Float_t r)
    {
      Sphere *s = rp_lens<Sphere>(name);
      s->SetRadius(r);
      s->SetColor(0.9, 0.2, 0.9);
      l->Add(s);
      return s;
    };
    hidden(sc, "Radius0", 0)->SetPos(0, 3, 0);
    ZNode *none = rp_node(sc, "Scale0", 0);
    none->SetUseScale(true);
    none->SetScales(0, 0, 0);
    hidden(none, "InScale0", 1);
    ZNode *away = rp_node(sc, "Away", 0);
    away->SetPos(60, 60, 0);
    away->SetRotByDegrees(30, 20, 10);
    ZNode *flattened = rp_node(away, "Flattened", 0);
    flattened->SetUseScale(true);
    flattened->SetScales(1, 0, 1);
    hidden(flattened, "Disc", 1);
  }

  // Occurrences of what in a text file.
  int rp_count(const TString& file, const char* what)
  {
    FILE *fp = fopen(file, "r");
    if ( ! fp) return -1;
    TString text;
    char    buf[4096];
    size_t  n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) text.Append(buf, n);
    fclose(fp);
    int c = 0;
    for (Ssiz_t i = text.Index(what); i != kNPOS; i = text.Index(what, i + 1)) ++c;
    return c;
  }

  TString rp_file(int frame, const char* what) { return GForm("%s/frame%d%s", rp_dir.Data(), frame + 1, what); }
  TString rp_gl_file(int frame) { return rp_file(frame, frame == rp_tiled ? "_gl-0-0.tga" : "_gl.tga"); }

  // Pupil::dump_image writes rows bottom up, povray top down; both are read top down, as RGB.
  bool rp_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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

  void rp_snapshot_meshes(int frame)
  {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (auto &e : fs::directory_iterator((rp_dir + "/meshes").Data(), ec))
      rp_meshes[frame][e.path().filename().string()] = fs::last_write_time(e.path(), ec);
  }

  // The written file broken on purpose, to show that the comparison fails.
  void rp_break_file(const TString& pov)
  {
    FILE *fp = fopen(pov, "r");
    if ( ! fp) return;
    TString text;
    char    buf[4096];
    size_t  n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) text.Append(buf, n);
    fclose(fp);
    if (rp_break == 1) text.ReplaceAll("right     <", "right     -<");
    if (rp_break == 2)
    {
      const Ssiz_t i = text.Index("    matrix <");
      if (i != kNPOS) text.Insert(i, "    scale 1.15\n");
    }
    fp = fopen(pov, "w");
    fwrite(text.Data(), 1, text.Length(), fp);
    fclose(fp);
    printf("rnr_pov: broke %s on purpose (%s).\n", pov.Data(), rp_break == 1 ? "camera mirrored" : "an object scaled");
  }

  bool rp_povray(int frame, int w, int h)
  {
    if (rp_break) rp_break_file(rp_file(frame, ".pov"));
    const TString cmd = GForm("cd '%s' && povray +Iframe%d.pov +Oframe%d_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > frame%d_pov.log 2>&1", rp_dir.Data(), frame + 1, frame + 1, w, h, frame + 1);
    const int st = gSystem->Exec(cmd);
    if (st != 0) printf("rnr_pov: povray exited with %d; see %s.\n", st, rp_file(frame, "_pov.log").Data());
    return st == 0;
  }

  // Pixel position and radius of each sphere's centre, by the camera of the pupil at the camera base.
  // The spheres' centres and radii in pixels; n tiles a side magnify the picture's top left tile n times.
  void rp_project(int w, int h, int n, std::vector<Double_t>& px)
  {
    HTransD *ct = rp_cam->ToMFR();
    const HVectorD pos = ct->GetPos(), up0 = ct->GetBaseVec(3);
    HVectorD fwd = ct->GetBaseVec(1);
    delete ct;
    fwd.Normalize();
    HVectorD s = fwd.Cross(up0);
    s.Normalize();
    const HVectorD u = s.Cross(fwd);
    const Double_t th = std::tan(0.5 * TMath::DegToRad() * g_pupil->GetZFov()), asp = (Double_t) w / h;
    px.clear();
    for (Sphere *sp : rp_spheres)
    {
      HTransD *t = sp->ToMFR();
      HVectorD  d = t->GetPos() - pos;
      Double_t scale = 0;
      for (int i = 1; i <= 3; ++i) scale = std::max(scale, (Double_t) t->GetBaseVec(i).Mag());
      delete t;
      const Double_t xe = d.Dot(s), ye = d.Dot(u), ze = d.Dot(fwd);
      px.push_back((xe / (ze * th * asp) + 1) / 2 * w * n);
      px.push_back((1 - ye / (ze * th)) / 2 * h * n);
      px.push_back(sp->GetRadius() * scale / (ze * th) * h / 2 * n);
    }
  }

  // Coverage must agree; colours per sphere are reported with a loose bound. Returns the failures.
  int rp_compare(int frame)
  {
    const int    tol_bg       = 3;      // Levels from the background that make a pixel covered.
    const double max_cov      = 0.0002; // Share of the pixels covered in one picture only; 5 of 307200 measured.
    const double max_col_diff = 24;     // Levels, the mean of a channel over a sphere; 9 measured.

    int gw, gh, pw, ph;
    std::vector<UChar_t> g, p;
    if ( ! rp_read_tga(rp_gl_file(frame), gw, gh, g) || ! rp_read_tga(rp_file(frame, "_pov.tga"), pw, ph, p) ||
         gw != pw || gh != ph)
    {
      printf("rnr_pov: frame %d pictures missing or of another size  FAILED\n", frame + 1);
      return 1;
    }
    const size_t npx = (size_t) gw * gh;
    auto covered = [&](const std::vector<UChar_t>& im, size_t i)
    {
      for (int c = 0; c < 3; ++c) if (std::abs((int) im[3*i + c] - (int) im[c]) > tol_bg) return true;
      return false;
    };
    std::vector<Double_t> pj;
    rp_project(gw, gh, frame == rp_tiled ? rp_n_tiles : 1, pj);
    const size_t ns = rp_spheres.size();
    std::vector<size_t>   n_gl(ns), n_pov(ns), n_both(ns);
    std::vector<Double_t> sum_gl(3 * ns), sum_pov(3 * ns);
    size_t c_gl = 0, c_pov = 0, c_xor = 0, c_lost = 0;
    for (size_t i = 0; i < npx; ++i)
    {
      const bool a = covered(g, i), b = covered(p, i);
      c_gl += a; c_pov += b; c_xor += a != b;
      if ( ! a && ! b) continue;
      const Double_t x = i % gw + 0.5, y = i / gw + 0.5;
      int best = -1; Double_t bd = 1e30;
      for (size_t k = 0; k < ns; ++k)
      {
        const Double_t d = std::hypot(x - pj[3*k], y - pj[3*k + 1]) / pj[3*k + 2];
        if (d < bd) { bd = d; best = k; }
      }
      if (best < 0 || bd > 2) { ++c_lost; continue; }
      n_gl[best] += a; n_pov[best] += b;
      if (a && b)
      {
        ++n_both[best];
        for (int c = 0; c < 3; ++c) { sum_gl[3*best + c] += g[3*i + c]; sum_pov[3*best + c] += p[3*i + c]; }
      }
    }
    const double share = (double) c_xor / npx;
    int failed = share > max_cov;
    printf("rnr_pov: frame %d coverage: GL %zu, POV-Ray %zu, in one only %zu of %zu (%.4f%%), max %.4f%%"
           "; not near a sphere %zu  %s\n", frame + 1, c_gl, c_pov, c_xor, npx, 100 * share, 100 * max_cov, c_lost,
           failed ? "FAILED" : "ok");
    printf("rnr_pov: frame %d colours, mean over each sphere's pixels covered in both, 0-255:\n", frame + 1);
    printf("rnr_pov:   %-8s %6s %6s %6s   %-15s %-15s %-15s %s\n", "sphere", "GL", "POV", "both", "GL rgb",
           "POV-Ray rgb", "POV - GL", "");
    for (size_t k = 0; k < ns; ++k)
    {
      Double_t mg[3], mp[3], dmax = 0;
      for (int c = 0; c < 3; ++c)
      {
        mg[c] = n_both[k] ? sum_gl[3*k + c] / n_both[k] : 0;
        mp[c] = n_both[k] ? sum_pov[3*k + c] / n_both[k] : 0;
        dmax  = std::max(dmax, std::abs(mp[c] - mg[c]));
      }
      // A tile shows part of the picture: a sphere in neither picture of it lies outside.
      const bool outside = frame == rp_tiled && n_gl[k] == 0 && n_pov[k] == 0;
      const bool bad     = ! outside && (n_both[k] == 0 || dmax > max_col_diff);
      failed += bad;
      printf("rnr_pov:   %-8s %6zu %6zu %6zu   %4.0f %4.0f %4.0f  %4.0f %4.0f %4.0f  %+4.0f %+4.0f %+4.0f  %s\n",
             rp_spheres[k]->GetName(), n_gl[k], n_pov[k], n_both[k], mg[0], mg[1], mg[2], mp[0], mp[1], mp[2],
             mp[0] - mg[0], mp[1] - mg[1], mp[2] - mg[2], outside ? "outside the tile" : bad ? "FAILED" : "ok");
    }
    return failed;
  }

  void rp_clean()
  {
    if (rp_keep) return;
    for (int f = 0; f < rp_n_frames; ++f)
      for (const char *w : { ".pov", "_gl.tga", "_pov.tga", "_pov.log" }) gSystem->Unlink(rp_file(f, w));
    for (int y = 0; y < rp_n_tiles; ++y)
      for (int x = 0; x < rp_n_tiles; ++x) gSystem->Unlink(rp_file(rp_tiled, GForm("_gl-%d-%d.tga", y, x)));
    for (auto &[name, t] : rp_meshes[rp_n_frames - 1]) gSystem->Unlink(rp_dir + "/meshes/" + name.c_str());
    gSystem->Unlink(rp_dir + "/meshes");
    gSystem->Unlink(rp_dir + "/warm.tga");
    gSystem->Unlink(rp_dir);
  }

  void rp_finish(int status)
  {
    printf("rnr_pov: %s\n", status == 0 ? "all passed" : status == 77 ? "skipped" : "FAILED");
    rp_clean();
    Gled::CoreTaskFinished("rnr_pov.C", status);
  }
}

void rnr_pov_tick()
{
  // A frame: ask for the POV-Ray file and dump the GL picture in one tick, so that both come from the next
  // render; then wait for the file and render it.
  static int  k = 0, frame = 0, n_warm = 0, n_same = 0, n_wait = 0;
  static long warm_size = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(rp_cam);
    g_pupil->EmitCameraHomeRay();
    UseRenderables(true);
    k = 1;
    return;
  }
  if (k == 1)
  {
    // The pupil may be resized after it is shown: wait until three dumps in a row have one size.
    long n = 0;
    if (n_warm > 0)
    {
      FileStat_t st;
      if (gSystem->GetPathInfo(rp_dir + "/warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rp_dir + "/warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rp_dir + "/warm", 1, false, false);
      return;
    }
    k = 2;
  }
  if (k == 2)
  {
    rp_written_before = SetRnrPov(rp_file(frame, ".pov"));
    g_pupil->EmitDumpImageRay(rp_file(frame, "_gl"), frame == rp_tiled ? rp_n_tiles : 1, false, false);
    n_wait = 0;
    k = 3;
    return;
  }
  if (k == 3)
  {
    if (SetRnrPov(0) == rp_written_before)
    {
      if (++n_wait < 20) return;
      printf("rnr_pov: frame %d, no POV-Ray file written  FAILED\n", frame + 1);
      rp_finish(1);
      k = -1;
      return;
    }
    rp_snapshot_meshes(frame);
    const int n_singular = rp_count(rp_file(frame, ".pov"), "cannot invert");
    printf("rnr_pov: frame %d objects left out for a transform without an inverse: %d of %d  %s\n", frame + 1,
           n_singular, rp_n_singular, n_singular == rp_n_singular ? "ok" : "FAILED");
    if (n_singular != rp_n_singular) ++rp_failed;
    int w, h;
    std::vector<UChar_t> g;
    if ( ! rp_read_tga(rp_gl_file(frame), w, h, g) || ! rp_povray(frame, w, h))
    {
      ++rp_failed;
    }
    else
    {
      rp_failed += rp_compare(frame);
    }
    if (frame > 0)
    {
      // The second frame must have written no mesh file: the same names and times.
      const bool same = rp_meshes[frame] == rp_meshes[frame - 1];
      printf("rnr_pov: mesh files after frame %d: %zu, after frame %d: %zu, %s  %s\n", frame, rp_meshes[frame - 1].size(),
             frame + 1, rp_meshes[frame].size(), same ? "none written again" : "CHANGED", same ? "ok" : "FAILED");
      if ( ! same) ++rp_failed;
    }
    if (++frame < rp_n_frames)
    {
      // Moves one sphere; the next frame renders after this tick.
      rp_moved->SetPos(1.5, -3.2, 0.8);
      k = 2;
      return;
    }
    rp_finish(rp_failed > 0 ? 1 : 0);
    k = -1;
  }
}

void rnr_pov(const char* keep_dir = 0, int breakage = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::AddCoreTask("rnr_pov.C");

  rp_keep  = keep_dir != 0;
  rp_break = breakage;
  rp_dir   = keep_dir ? TString(keep_dir) : TString(GForm("%s/rnr_pov_%d", gSystem->TempDirectory(), gSystem->GetPid()));
  gSystem->mkdir(rp_dir, true);

  char *povray = gSystem->Which(gSystem->Getenv("PATH"), "povray", kExecutePermission);
  if ( ! povray)
  {
    printf("rnr_pov: povray is not in PATH.\n");
    rp_finish(77);
    return;
  }
  delete [] povray;

  Scene *sc = new Scene("RnrPov");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *sun = rp_lamp(sc, "Sun", -3, -6, 8, 0.65, 0.65, 0.65);
  sun->SetSpecular(0.8, 0.8, 0.8);
  sc->GetGlobLamps()->Add(sun);

  rp_scene(rp_node(sc, "Top", 0));

  rp_cam = rp_lens<ZNode>("Cam");
  sc->Add(rp_cam);
  // Looking at the scene's middle from in front and above; x forward, z up.
  const HVectorD pos(0, -12, 12), at(0, 0.5, 0);
  HVectorD fwd = at - pos;
  fwd.Normalize();
  HVectorD side = HVectorD(0, 0, 1).Cross(fwd);
  side.Normalize();
  const HVectorD up = fwd.Cross(side);
  HTransD t;
  t.SetBaseVec(1, fwd);
  t.SetBaseVec(2, side);
  t.SetBaseVec(3, up);
  t.SetPos(pos);
  rp_cam->SetTrans(t);

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(50);
  g_pupil->SetClearColor(0.12, 0.16, 0.22);
  // Filled, as POV-Ray has no lines: the pupil draws back faces as lines, which show at the outlines.
  g_pupil->SetBackMode(GL_FILL);
  TTimer *timer = new TTimer("rnr_pov_tick()", 1000, kTRUE);
  timer->TurnOn();
}
