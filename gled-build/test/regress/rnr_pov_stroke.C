// WSSeeds drawn by GL as strokes and written by PovWriter, which evaluates them on the CPU; povray renders the
// file and the coverage of the two pictures is compared, in two frames. In the second one point is moved: its
// seed writes a new mesh file, the others none. With scales, the points' y and z scales make the sheaths
// elliptical. See test/README.md.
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
  const int  ps_n_frames = 2;
  TString    ps_dir;
  bool       ps_keep  = false;
  bool       ps_break = false;  // Scales an object in the written file.
  bool       ps_scales = false; // The points get y and z scales, which make the sheaths elliptical.
  ZNode     *ps_cam   = 0;
  WSPoint   *ps_moved = 0;
  ULong64_t  ps_written_before = 0;
  int        ps_failed = 0;
  std::map<std::string, std::filesystem::file_time_type> ps_meshes[ps_n_frames];

  template<class T> T* ps_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* ps_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = ps_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  WSSeed* ps_seed(ZList* l, const char* name, Float_t r, Float_t g, Float_t b, Int_t tl = 24, Int_t pl = 48)
  {
    WSSeed *s = ps_lens<WSSeed>(name);
    s->SetFat(true);
    s->SetTLevel(tl);
    s->SetPLevel(pl);
    s->SetColor(r, g, b);
    l->Add(s);
    return s;
  }

  // spread is the sheath's opening angle, in degrees.
  WSPoint* ps_point(WSSeed* s, const HVectorD& pos, HVectorD dir, Float_t w, Float_t spread = 0, Double_t roll = 0)
  {
    dir.Normalize();
    HVectorD z(0, 0, 1);
    z -= dir * z.Dot(dir);
    z.Normalize();
    HTransD t;
    t.SetBaseVec(1, dir);
    t.SetBaseVec(2, z.Cross(dir));
    t.SetBaseVec(3, z);
    t.SetPos(pos);
    t.RotateLF(2, 3, roll);
    WSPoint *p = new WSPoint(GForm("%s P%d", s->GetName(), s->GetSize()));
    p->SetTrans(t);
    p->SetW(w);
    p->SetS(spread * TMath::DegToRad());
    if (ps_scales)
    {
      const Int_t i = s->GetSize();
      p->SetUseScale(true);
      p->SetScales(1, 1 + 0.6 * std::sin(1.3 * i), 1 - 0.45 * std::cos(0.9 * i));
    }
    g_queen->CheckIn(p);
    s->Add(p);
    return p;
  }

  void ps_scene(ZNode* sc)
  {
    // A wave with varying widths and opening angles; with scales its points are rolled and give the up vectors.
    WSSeed *a = ps_seed(sc, "Wave", 0.85, 0.45, 0.3);
    a->SetUpFromPoints(ps_scales);
    for (int i = 0; i < 7; ++i)
    {
      const Double_t x = -6 + 2 * i;
      WSPoint *p = ps_point(a, HVectorD(x, 3.5 + 0.8 * std::sin(x), 0), HVectorD(1, 0.8 * std::cos(x), 0),
                            0.3 + 0.08 * (i % 3), (i % 2) ? 12 : -12, ps_scales ? 0.5 * i : 0);
      if (i == 3) ps_moved = p;
    }
    // A Lissajou curve under a shiny material.
    ZGlMaterial *shiny = ps_lens<ZGlMaterial>("Shiny");
    shiny->SetSpecular(0.8, 0.8, 0.8, 1);
    shiny->SetShininess(30);
    WSSeed *b = ps_seed(ps_node(sc, "ShinyScope", shiny), "Lissajou", 0.3, 0.6, 0.9, 12, 32);
    b->MakeLissajou(0, 0.9 * TMath::TwoPi(), 12, 4, 1, 0, 1.8, 2, 0, 0.8, 3, 0.5, 0.3);
    Int_t k = 0;
    for (ZList::iterator i = b->begin(); ps_scales && i != b->end(); ++i, ++k)
    {
      WSPoint *p = dynamic_cast<WSPoint*>(i->fLens);
      p->SetUseScale(true);
      p->SetScales(1, 0.6 + 0.4 * (k % 3), 1.5 - 0.3 * (k % 4));
    }
    // A straight one, closed at both ends.
    WSSeed *c = ps_seed(sc, "Straight", 0.5, 0.8, 0.4);
    const Float_t w[] = { 0, 0.6, 0.3, 0.7, 0 }, sp[] = { 44, 0, 15, -11, -44 };
    for (int i = 0; i < 5; ++i) ps_point(c, HVectorD(-6 + 3 * i, -3.5, 0), HVectorD(1, 0, 0), w[i], sp[i]);
    // A point given twice: a segment of length zero, which draws nothing.
    WSSeed *d = ps_seed(sc, "Double", 0.8, 0.8, 0.3);
    for (int i = 0; i < 5; ++i)
    {
      const Double_t x = 1 + 1.2 * i;
      ps_point(d, HVectorD(x, -0.5 + 0.5 * std::cos(x), 0.5), HVectorD(1, -0.5 * std::sin(x), 0), 0.3);
      if (i == 2) ps_point(d, HVectorD(x, -0.5 + 0.5 * std::cos(x), 0.5), HVectorD(1, -0.5 * std::sin(x), 0), 0.3);
    }
    // Under a parent scaled unevenly and turned.
    ZNode *p = ps_node(sc, "ScaledTurned");
    p->SetPos(-3.5, -0.3, 0);
    p->SetUseScale(true);
    p->SetScales(1.3, 0.8, 1.5);
    p->SetRotByDegrees(20, 10, -15);
    WSSeed *e = ps_seed(p, "UnderParent", 0.8, 0.4, 0.8);
    for (int i = 0; i < 5; ++i)
    {
      const Double_t x = -2 + i;
      ps_point(e, HVectorD(x, 0.6 * std::sin(1.5 * x), 0.3 * std::cos(x)), HVectorD(1, 0.9 * std::cos(1.5 * x), 0), 0.25);
    }
  }

  TString ps_file(int frame, const char* what) { return GForm("%s/frame%d%s", ps_dir.Data(), frame + 1, what); }

  // Pupil::dump_image writes rows bottom up, povray top down; both are read top down, as RGB.
  bool ps_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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

  void ps_snapshot_meshes(int frame)
  {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (auto &e : fs::directory_iterator((ps_dir + "/meshes").Data(), ec))
      ps_meshes[frame][e.path().filename().string()] = fs::last_write_time(e.path(), ec);
  }

  void ps_break_file(const TString& pov)
  {
    FILE *fp = fopen(pov, "r");
    if ( ! fp) return;
    TString text;
    char    buf[4096];
    size_t  n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) text.Append(buf, n);
    fclose(fp);
    const Ssiz_t i = text.Index("    matrix <");
    if (i != kNPOS) text.Insert(i, "    scale 1.05\n");
    fp = fopen(pov, "w");
    fwrite(text.Data(), 1, text.Length(), fp);
    fclose(fp);
    printf("rnr_pov_stroke: broke %s on purpose (an object scaled by 1.05).\n", pov.Data());
  }

  bool ps_povray(int frame, int w, int h)
  {
    if (ps_break) ps_break_file(ps_file(frame, ".pov"));
    const TString cmd = GForm("cd '%s' && povray +Iframe%d.pov +Oframe%d_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > frame%d_pov.log 2>&1", ps_dir.Data(), frame + 1, frame + 1, w, h, frame + 1);
    const int st = gSystem->Exec(cmd);
    if (st != 0) printf("rnr_pov_stroke: povray exited with %d; see %s.\n", st, ps_file(frame, "_pov.log").Data());
    return st == 0;
  }

  // Coverage must agree; the mean colour is reported with a loose bound. Returns the failures.
  int ps_compare(int frame)
  {
    const int    tol_bg       = 3;      // Levels from the background that make a pixel covered.
    const double max_cov      = 0.0005; // Share of the pixels covered in one picture only.
    const double max_col_diff = 24;     // Levels, the mean of a channel over the pixels covered in both.

    int gw, gh, pw, ph;
    std::vector<UChar_t> g, p;
    if ( ! ps_read_tga(ps_file(frame, "_gl.tga"), gw, gh, g) || ! ps_read_tga(ps_file(frame, "_pov.tga"), pw, ph, p) ||
         gw != pw || gh != ph)
    {
      printf("rnr_pov_stroke: frame %d pictures missing or of another size  FAILED\n", frame + 1);
      return 1;
    }
    const size_t npx = (size_t) gw * gh;
    auto covered = [&](const std::vector<UChar_t>& im, size_t i)
    {
      for (int c = 0; c < 3; ++c) if (std::abs((int) im[3*i + c] - (int) im[c]) > tol_bg) return true;
      return false;
    };
    size_t c_gl = 0, c_pov = 0, c_xor = 0, c_both = 0;
    Double_t sum_gl[3] = { 0, 0, 0 }, sum_pov[3] = { 0, 0, 0 };
    for (size_t i = 0; i < npx; ++i)
    {
      const bool a = covered(g, i), b = covered(p, i);
      c_gl += a; c_pov += b; c_xor += a != b;
      if (a && b)
      {
        ++c_both;
        for (int c = 0; c < 3; ++c) { sum_gl[c] += g[3*i + c]; sum_pov[c] += p[3*i + c]; }
      }
    }
    const double share = (double) c_xor / npx;
    int failed = share > max_cov || c_both == 0;
    printf("rnr_pov_stroke: frame %d coverage: GL %zu, POV-Ray %zu, in one only %zu of %zu (%.4f%%), max %.4f%%  %s\n",
           frame + 1, c_gl, c_pov, c_xor, npx, 100 * share, 100 * max_cov, failed ? "FAILED" : "ok");
    Double_t dmax = 0;
    for (int c = 0; c < 3; ++c) dmax = std::max(dmax, std::abs(sum_pov[c] - sum_gl[c]) / std::max<size_t>(c_both, 1));
    const bool bad = dmax > max_col_diff;
    failed += bad;
    printf("rnr_pov_stroke: frame %d mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f  %s\n",
           frame + 1, c_both, sum_gl[0] / c_both, sum_gl[1] / c_both, sum_gl[2] / c_both, sum_pov[0] / c_both,
           sum_pov[1] / c_both, sum_pov[2] / c_both, bad ? "FAILED" : "ok");
    return failed;
  }

  void ps_clean()
  {
    if (ps_keep) return;
    for (int f = 0; f < ps_n_frames; ++f)
      for (const char *w : { ".pov", "_gl.tga", "_pov.tga", "_pov.log" }) gSystem->Unlink(ps_file(f, w));
    for (auto &[name, t] : ps_meshes[ps_n_frames - 1]) gSystem->Unlink(ps_dir + "/meshes/" + name.c_str());
    gSystem->Unlink(ps_dir + "/meshes");
    gSystem->Unlink(ps_dir + "/warm.tga");
    gSystem->Unlink(ps_dir);
  }

  void ps_finish(int status)
  {
    printf("rnr_pov_stroke: %s\n", status == 0 ? "all passed" : status == 77 ? "skipped" : "FAILED");
    ps_clean();
    Gled::CoreTaskFinished("rnr_pov_stroke.C", status);
  }
}

void rnr_pov_stroke_tick()
{
  // A frame: ask for the POV-Ray file and dump the GL picture in one tick, so that both come from the next
  // render; then wait for the file and render it.
  static int  k = 0, frame = 0, n_warm = 0, n_same = 0, n_wait = 0;
  static long warm_size = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(ps_cam);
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
      if (gSystem->GetPathInfo(ps_dir + "/warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(ps_dir + "/warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(ps_dir + "/warm", 1, false, false);
      return;
    }
    k = 2;
  }
  if (k == 2)
  {
    ps_written_before = SetRnrPov(ps_file(frame, ".pov"));
    g_pupil->EmitDumpImageRay(ps_file(frame, "_gl"), 1, false, false);
    n_wait = 0;
    k = 3;
    return;
  }
  if (k == 3)
  {
    if (SetRnrPov(0) == ps_written_before)
    {
      if (++n_wait < 20) return;
      printf("rnr_pov_stroke: frame %d, no POV-Ray file written  FAILED\n", frame + 1);
      ps_finish(1);
      k = -1;
      return;
    }
    ps_snapshot_meshes(frame);
    int w, h;
    std::vector<UChar_t> g;
    if ( ! ps_read_tga(ps_file(frame, "_gl.tga"), w, h, g) || ! ps_povray(frame, w, h))
      ++ps_failed;
    else
      ps_failed += ps_compare(frame);
    if (frame > 0)
    {
      // The moved seed's mesh is a new file; no file of the first frame was written again.
      const auto &a = ps_meshes[frame - 1], &b = ps_meshes[frame];
      size_t kept = 0;
      for (auto &[name, t] : a)
      {
        auto i = b.find(name);
        if (i != b.end() && i->second == t) ++kept;
      }
      const bool ok = kept == a.size() && b.size() == a.size() + 1;
      printf("rnr_pov_stroke: mesh files after frame %d: %zu, after frame %d: %zu, of the first kept %zu: one new "
             "for the moved seed  %s\n", frame, a.size(), frame + 1, b.size(), kept, ok ? "ok" : "FAILED");
      if ( ! ok) ++ps_failed;
    }
    if (++frame < ps_n_frames)
    {
      // Moves one point of a seed; the next frame renders after this tick.
      GLensWriteHolder wlck(ps_moved);
      ps_moved->SetPos(0, 4.2, 0.6);
      k = 2;
      return;
    }
    ps_finish(ps_failed > 0 ? 1 : 0);
    k = -1;
  }
}

// keep_dir keeps the files there; breakage scales an object in the written files, and the test must fail;
// scales makes the sheaths elliptical.
void rnr_pov_stroke(const char* keep_dir = 0, bool breakage = false, bool scales = false)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_pov_stroke.C");

  ps_keep   = keep_dir != 0;
  ps_break  = breakage;
  ps_scales = scales;
  ps_dir   = keep_dir ? TString(keep_dir) : TString(GForm("%s/rnr_pov_stroke_%d", gSystem->TempDirectory(),
                                                           gSystem->GetPid()));
  gSystem->mkdir(ps_dir, true);

  char *povray = gSystem->Which(gSystem->Getenv("PATH"), "povray", kExecutePermission);
  if ( ! povray)
  {
    printf("rnr_pov_stroke: povray is not in PATH.\n");
    ps_finish(77);
    return;
  }
  delete [] povray;

  Scene *sc = new Scene("RnrPovStroke");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *sun = ps_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetPos(-3, -6, 8);
  sun->SetDiffuse(0.7, 0.7, 0.7);
  sun->SetSpecular(0.8, 0.8, 0.8);
  sc->Add(sun);
  sc->GetGlobLamps()->Add(sun);

  ps_scene(ps_node(sc, "Top"));

  ps_cam = ps_lens<ZNode>("Cam");
  sc->Add(ps_cam);
  // Looking at the scene's middle from in front and above; x forward, z up.
  const HVectorD pos(0, -12, 12), at(0, 0, 0);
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
  ps_cam->SetTrans(t);

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(50);
  g_pupil->SetClearColor(0.12, 0.16, 0.22);
  // Filled, as POV-Ray has no lines: the pupil draws back faces as lines, which show through open ends.
  g_pupil->SetBackMode(GL_FILL);
  TTimer *timer = new TTimer("rnr_pov_stroke_tick()", 1000, kTRUE);
  timer->TurnOn();
}
