// ZBigSky, the pupil's sky, drawn the old way and as a renderable of the GL driver (GLED_RNR_RENDERABLES), in still
// scenes: the two ways compared, the sky composed behind the lenses, fixed under the camera's translation and turned by
// its rotation, its colours against the gradient's and the image's, the fader, POV-Ray's sky_sphere. See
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

// In GledCore's GL renderer library: the renderables switch of every GL driver and how many they drew; the POV-Ray
// file the next render writes.
namespace gled { void UseRenderables(Bool_t on); ULong64_t RenderablesDrawn(); ULong64_t SetRnrPov(const char* file); }

namespace
{
  struct RsShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    Int_t                 fExpect; // Renderables of a render.
    ULong64_t             fDrawn = 0;
  };

  struct RsPov
  {
    TString               fName;
    std::function<void()> fSetup;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    rs_tol       = 2;
  const double rs_max_share = 0.0005;
  const Float_t rs_zfov     = 60;
  // The camera of most scenes.
  const Float_t rs_yaw = 20, rs_pitch = 10;
  // The equirectangular test image: sectors of 16 by 16 texels.
  const int rs_img_w = 256, rs_img_h = 128, rs_sec = 16;

  std::vector<RsShot> rs_shots;
  std::vector<RsPov>  rs_povs;
  TString        rs_stem, rs_only, rs_pov_dir, rs_img_file;
  bool           rs_keep = false;
  Scene         *rs_scene = 0;
  ZNode         *rs_cam = 0, *rs_lenses = 0, *rs_blended = 0;
  ZBigSky       *rs_grad = 0, *rs_img = 0;
  ZGlColorFader *rs_fader = 0;
  const ZColor   rs_magenta(1, 0, 1), rs_clear(0.3, 0.3, 0.3);

  template<class T> T* rs_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  //----------------------------------------------------------------------------
  // Scenes
  //----------------------------------------------------------------------------

  void rs_look(Float_t x, Float_t y, Float_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(rs_cam);
    rs_cam->SetPos(x, y, z);
    rs_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  void rs_show(ZNode* n, bool on)
  {
    GLensWriteHolder wlck(n);
    n->SetRnrElements(on);
  }

  // The state every scene starts from: the gradient sky, no lens, the usual camera and projection.
  void rs_reset()
  {
    rs_show(rs_lenses, false);
    rs_show(rs_blended, false);
    {
      GLensWriteHolder wlck(rs_grad);
      rs_grad->SetFader(0);
      rs_grad->SetColor(1, 1, 1);
      rs_grad->UnitRot();
    }
    {
      GLensWriteHolder wlck(rs_img);
      rs_img->SetRotByDegrees(0, 0, 0);
    }
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetBigSky(rs_grad);
    g_pupil->SetClearColor(rs_clear.r(), rs_clear.g(), rs_clear.b());
    g_pupil->SetNearClip(0.1);
    g_pupil->SetFarClip(200);
    g_pupil->SetProjMode(PupilInfo::P_Perspective);
    rs_look(0, 0, 0, rs_yaw, rs_pitch);
  }

  void rs_sky(ZBigSky* s)
  {
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetBigSky(s);
  }

  void rs_clear_colour(const ZColor& c)
  {
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetClearColor(c.r(), c.g(), c.b());
  }

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // rs_only is empty or names it among its words.
  void rs_both(const TString& name, std::function<void()> setup, Int_t expect)
  {
    if ( ! rs_only.IsNull() && ! (" " + rs_only + " ").Contains(" " + name + " ")) return;
    RsShot s;
    s.fName        = name + "_renderables";
    s.bRenderables = true;
    s.fSetup       = setup;
    s.fExpect      = expect;
    rs_shots.push_back(s);
    s.fName        = name + "_off";
    s.bRenderables = false;
    s.fSetup       = {};
    rs_shots.push_back(s);
  }

  // The test image: 16 by 8 sectors, each its own colour; rows from the bottom, the nadir.
  void rs_sector_colour(int iu, int iv, UChar_t* rgb)
  {
    rgb[0] = 8 + 15 * iu;
    rgb[1] = 16 + 30 * iv;
    rgb[2] = (iu + iv) % 2 ? 220 : 60;
  }

  bool rs_write_image(const TString& file)
  {
    std::vector<UChar_t> px(3 * rs_img_w * rs_img_h);
    for (int y = 0; y < rs_img_h; ++y)
      for (int x = 0; x < rs_img_w; ++x)
      {
        UChar_t c[3];
        rs_sector_colour(x / rs_sec, y / rs_sec, c);
        UChar_t *p = &px[3 * (y * rs_img_w + x)];
        p[0] = c[2]; p[1] = c[1]; p[2] = c[0];
      }
    UChar_t hd[18] = { 0 };
    hd[2] = 2;
    hd[12] = rs_img_w & 0xff; hd[13] = rs_img_w >> 8; hd[14] = rs_img_h & 0xff; hd[15] = rs_img_h >> 8;
    hd[16] = 24;
    FILE *f = fopen(file, "wb");
    if ( ! f) return false;
    const bool ok = fwrite(hd, 1, 18, f) == 18 && fwrite(px.data(), 1, px.size(), f) == px.size();
    return fclose(f) == 0 && ok;
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString rs_file(const TString& name) { return rs_stem + "_" + name; }

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool rs_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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

  struct RsPic
  {
    int w = 0, h = 0;
    std::vector<UChar_t> p;
    bool Read(const TString& shot) { return rs_read_tga(rs_file(shot) + ".tga", w, h, p); }
    const UChar_t* At(int x, int y) const { return &p[3 * ((size_t) y * w + x)]; }
    bool Is(int x, int y, const ZColor& c) const
    {
      const UChar_t *q = At(x, y);
      for (int k = 0; k < 3; ++k) if (std::abs(q[k] - (int) TMath::Nint(255 * c[k])) > 1) return false;
      return true;
    }
  };

  int rs_maxdiff(const UChar_t* a, const UChar_t* b)
  {
    int d = 0;
    for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) a[c] - (int) b[c]));
    return d;
  }

  // Pixels with a channel more than tol apart; false when a picture is missing or the sizes differ.
  bool rs_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    RsPic pa, pb;
    if ( ! pa.Read(a) || ! pb.Read(b) || pa.p.size() != pb.p.size()) return false;
    npx  = pa.p.size() / 3;
    over = 0;
    dmax = 0;
    for (size_t i = 0; i < npx; ++i)
    {
      const int d = rs_maxdiff(&pa.p[3*i], &pb.p[3*i]);
      dmax = std::max(dmax, d);
      if (d > tol) ++over;
    }
    return true;
  }

  const RsShot* rs_find(const TString& name)
  {
    for (const RsShot &s : rs_shots) if (s.fName == name) return &s;
    return 0;
  }

  // The direction of a pixel's centre, x right and y down in the picture, for the camera at yaw and pitch.
  HVectorD rs_dir(int x, int y, int w, int h, Float_t yaw, Float_t pitch)
  {
    const Double_t t  = std::tan(0.5 * rs_zfov * TMath::DegToRad());
    const Double_t ex = (2 * (x + 0.5) / w - 1) * t * w / h, ey = (1 - 2 * (y + 0.5) / h) * t;
    HTransD c;
    c.SetRotByAngles(yaw * TMath::DegToRad(), pitch * TMath::DegToRad(), 0);
    // The camera looks along its x, z up; the picture's right is its -y.
    HVectorD d = c.GetBaseVec(1) + c.GetBaseVec(2) * (-ex) + c.GetBaseVec(3) * ey;
    d.Normalize();
    return d;
  }

  // From the global frame to the sky's: the inverse of a rotation.
  HVectorD rs_to_sky(const ZBigSky* s, const HVectorD& d)
  {
    const HTransD &r = s->RefRot();
    return HVectorD(r.CM(0,0) * d.x + r.CM(1,0) * d.y + r.CM(2,0) * d.z,
                  r.CM(0,1) * d.x + r.CM(1,1) * d.y + r.CM(2,1) * d.z,
                  r.CM(0,2) * d.x + r.CM(1,2) * d.y + r.CM(2,2) * d.z);
  }

  // The gradient's colour at sampled pixels, times fac; samples within a degree of the horizon are skipped.
  bool rs_check_gradient(const TString& shot, Float_t yaw, Float_t pitch, const ZColor& fac, int& n, int& worst)
  {
    RsPic p;
    if ( ! p.Read(shot)) return false;
    n = worst = 0;
    for (int y = 10; y < p.h; y += p.h / 8)
      for (int x = 10; x < p.w; x += p.w / 8)
      {
        const HVectorD s  = rs_to_sky(rs_grad, rs_dir(x, y, p.w, p.h, yaw, pitch));
        const Double_t el = std::asin(std::max(-1.0, std::min(1.0, (Double_t) s.z)));
        if (std::abs(el) < TMath::DegToRad()) continue;
        const ZColor   c  = rs_grad->GradientAt(el);
        const UChar_t *q  = p.At(x, y);
        for (int k = 0; k < 3; ++k)
          worst = std::max(worst, std::abs(q[k] - (int) TMath::Nint(255 * c[k] * fac[k])));
        ++n;
      }
    return true;
  }

  // The image's sector at sampled pixels; samples within 2 degrees of a sector's edge are skipped.
  bool rs_check_image(const TString& shot, Float_t yaw, Float_t pitch, int& n, int& wrong)
  {
    RsPic p;
    if ( ! p.Read(shot)) return false;
    n = wrong = 0;
    const Double_t edge = 2.0 / 360;
    for (int y = 6; y < p.h; y += p.h / 12)
      for (int x = 6; x < p.w; x += p.w / 16)
      {
        const HVectorD s = rs_to_sky(rs_img, rs_dir(x, y, p.w, p.h, yaw, pitch));
        // The middle column along +x, u rising from +x towards -y; v 0 at the nadir.
        Double_t u = 0.5 + std::atan2(-s.y, s.x) / TMath::TwoPi();
        u -= std::floor(u);
        const Double_t v  = 0.5 + std::asin(std::max(-1.0, std::min(1.0, (Double_t) s.z))) / TMath::Pi();
        const Double_t fu = u * rs_img_w / rs_sec, fv = v * rs_img_h / rs_sec;
        // Distances to the nearest edges, as fractions of a turn.
        const Double_t du = std::abs(fu - std::round(fu)) * rs_sec / rs_img_w;
        const Double_t dv = std::abs(fv - std::round(fv)) * rs_sec / rs_img_h * 0.5;
        if (du < edge || dv < edge) continue;
        UChar_t c[3];
        rs_sector_colour((int) fu, (int) fv, c);
        if (rs_maxdiff(p.At(x, y), c) > 3) ++wrong;
        ++n;
      }
    return true;
  }

  int rs_analyse()
  {
    int failed = 0;
    // The two ways, and the renderables a render.
    for (const RsShot &s : rs_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const RsShot *off  = rs_find(base + "_off");
      bool   pass = s.fExpect == 0 ? s.fDrawn == 0 : s.fDrawn > 0 && s.fDrawn % s.fExpect == 0;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! rs_diff(off->fName, s.fName, over, dmax, npx, rs_tol)) pass = false;
      const double share = (double) over / npx;
      if (share > rs_max_share) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_sky: %-11s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables drawn "
             "%llu, %d a render  %s\n", base.Data(), dmax, rs_tol, over, npx, 100 * share, 100 * rs_max_share,
             (unsigned long long) s.fDrawn, s.fExpect, pass ? "ok" : "FAILED");
    }

    for (const char *way : { "off", "renderables" })
    {
      auto shot = [&](const char* n) { return TString::Format("%s_%s", n, way); };
      // Pictures that must agree, within a tolerance in levels.
      struct Same { const char *fA, *fB; int fTol; const char *fWhy; };
      const Same same[] = {
        { "skyonly",   "moved",    0, "the camera moved: the sky stays" },
        { "skyonly",   "near",     1, "the near plane beyond the sphere: the sky is drawn" },
        { "imgturned", "imgrot",   1, "the camera turned is the sky turned back" },
        { "ortho",     "orthonone", 0, "no sky in an orthographic view" },
      };
      for (const Same &q : same)
      {
        if ( ! rs_find(shot(q.fA)) || ! rs_find(shot(q.fB))) continue;
        size_t over = 0, npx = 1;
        int    dmax = 0;
        const bool pass = rs_diff(shot(q.fA), shot(q.fB), over, dmax, npx, q.fTol) && over == 0;
        if ( ! pass) ++failed;
        printf("rnr_sky: %-13s == %-13s max %3d, over %d %6zu: %s  %s\n", shot(q.fA).Data(), shot(q.fB).Data(), dmax,
               q.fTol, over, q.fWhy, pass ? "ok" : "FAILED");
      }
      // Pictures that must differ in most pixels.
      struct Diff { const char *fA, *fB; const char *fWhy; };
      const Diff diff[] = {
        { "image", "imgturned", "the camera turned: the sky turns" },
        { "skyonly", "zenith", "the camera pitched up: the sky turns" },
      };
      for (const Diff &q : diff)
      {
        if ( ! rs_find(shot(q.fA)) || ! rs_find(shot(q.fB))) continue;
        size_t over = 0, npx = 1;
        int    dmax = 0;
        const bool pass = rs_diff(shot(q.fA), shot(q.fB), over, dmax, npx, rs_tol) && over > npx / 3;
        if ( ! pass) ++failed;
        printf("rnr_sky: %-13s != %-13s max %3d, over %d %6zu of %zu: %s  %s\n", shot(q.fA).Data(), shot(q.fB).Data(),
               dmax, rs_tol, over, npx, q.fWhy, pass ? "ok" : "FAILED");
      }

      // The sky behind the lenses: the lenses as on the magenta background, the sky where it shows.
      if (rs_find(shot("gradient")) && rs_find(shot("lensesonly")) && rs_find(shot("skyonly")))
      {
        RsPic g, l, k;
        bool   pass = g.Read(shot("gradient")) && l.Read(shot("lensesonly")) && k.Read(shot("skyonly")) &&
                      g.p.size() == l.p.size() && g.p.size() == k.p.size();
        size_t lens = 0, bad_lens = 0, bad_sky = 0;
        for (int y = 0; pass && y < g.h; ++y)
          for (int x = 0; x < g.w; ++x)
          {
            const bool bg = l.Is(x, y, rs_magenta);
            lens += ! bg;
            if (rs_maxdiff(g.At(x, y), bg ? k.At(x, y) : l.At(x, y)) > 1) ++(bg ? bad_sky : bad_lens);
          }
        pass = pass && lens > 1000 && bad_lens == 0 && bad_sky == 0;
        if ( ! pass) ++failed;
        printf("rnr_sky: composed %s: %zu lens pixels, %zu differ from the lenses alone, %zu sky pixels differ from "
               "the sky alone  %s\n", way, lens, bad_lens, bad_sky, pass ? "ok" : "FAILED");
      }

      // Colours against the gradient's formula and the image's sectors.
      struct Grad { const char *fShot; Float_t fYaw, fPitch; ZColor fFac; };
      const Grad grads[] = {
        { "skyonly", rs_yaw, rs_pitch, ZColor(1, 1, 1) }, { "zenith", rs_yaw, 80, ZColor(1, 1, 1) },
        { "nadir",   rs_yaw, -80,      ZColor(1, 1, 1) }, { "fader",  rs_yaw, rs_pitch, ZColor(0.5, 0.75, 1) },
        { "dim",     rs_yaw, rs_pitch, ZColor(0.5, 0.6, 0.7) },
      };
      for (const Grad &q : grads)
      {
        if ( ! rs_find(shot(q.fShot))) continue;
        int  n = 0, worst = 0;
        const bool pass = rs_check_gradient(shot(q.fShot), q.fYaw, q.fPitch, q.fFac, n, worst) && n > 20 && worst <= 3;
        if ( ! pass) ++failed;
        printf("rnr_sky: %-13s %d pixels against the gradient, worst by %d levels (max 3)  %s\n", shot(q.fShot).Data(),
               n, worst, pass ? "ok" : "FAILED");
      }
      if (rs_find(shot("image")))
      {
        int  n = 0, wrong = 0;
        const bool pass = rs_check_image(shot("image"), rs_yaw, rs_pitch, n, wrong) && n > 50 && wrong == 0;
        if ( ! pass) ++failed;
        printf("rnr_sky: %-13s %d pixels against the image's sectors, %d wrong  %s\n", shot("image").Data(), n, wrong,
               pass ? "ok" : "FAILED");
      }
      if (rs_find(shot("nosky")))
      {
        RsPic p;
        size_t bad = 0;
        bool   pass = p.Read(shot("nosky"));
        for (int y = 0; pass && y < p.h; ++y)
          for (int x = 0; x < p.w; ++x) bad += ! p.Is(x, y, rs_clear);
        pass = pass && bad == 0;
        if ( ! pass) ++failed;
        printf("rnr_sky: %-13s %zu pixels not the clear colour  %s\n", shot("nosky").Data(), bad,
               pass ? "ok" : "FAILED");
      }
    }
    printf("rnr_sky: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: scenes written by PovWriter, rendered by povray, against GL's pictures
  //----------------------------------------------------------------------------

  // The sky's pixels, where GL's picture without the sky shows the magenta background: their share more than 12
  // levels apart, and the worst mean of 16 by 16 cells.
  int rs_pov_compare(const RsPov& pv, const TString& mask)
  {
    int w = 0, h = 0, wp = 0, hp = 0, wm = 0, hm = 0;
    std::vector<UChar_t> g, p, m;
    const TString cmd = GForm("cd '%s' && povray +I%s.pov +O%s_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > %s_povray.log 2>&1", rs_pov_dir.Data(), pv.fName.Data(), pv.fName.Data(),
                              g_pupil->GetWidth(), g_pupil->GetHeight(), pv.fName.Data());
    const TString d = rs_pov_dir + "/" + pv.fName;
    const bool has_mask = ! mask.IsNull();
    if (gSystem->Exec(cmd) != 0 || ! rs_read_tga(d + "_gl.tga", w, h, g) || ! rs_read_tga(d + "_pov.tga", wp, hp, p) ||
        w != wp || h != hp || (has_mask && ( ! rs_read_tga(rs_file(mask) + ".tga", wm, hm, m) || wm != w || hm != h)))
    {
      printf("rnr_sky: POV-Ray %s: picture not made or not of GL's size; see %s_povray.log  FAILED\n", pv.fName.Data(),
             d.Data());
      return 1;
    }
    size_t n = 0, over = 0;
    const int cs = 16;
    double worst_cell = 0;
    for (int cy = 0; cy + cs <= h; cy += cs)
      for (int cx = 0; cx + cs <= w; cx += cs)
      {
        double sg[3] = { 0, 0, 0 }, sp[3] = { 0, 0, 0 };
        int    nc = 0;
        for (int y = cy; y < cy + cs; ++y)
          for (int x = cx; x < cx + cs; ++x)
          {
            const size_t i = (size_t) y * w + x;
            if (has_mask && ! (m[3*i] == 255 && m[3*i + 1] == 0 && m[3*i + 2] == 255)) continue;
            ++n;
            ++nc;
            if (rs_maxdiff(&g[3*i], &p[3*i]) > 12) ++over;
            for (int c = 0; c < 3; ++c) { sg[c] += g[3*i + c]; sp[c] += p[3*i + c]; }
          }
        if (nc < cs * cs) continue;
        for (int c = 0; c < 3; ++c) worst_cell = std::max(worst_cell, std::abs(sg[c] - sp[c]) / nc);
      }
    const double share = n ? (double) over / n : 1;
    const bool   pass  = n > 1000 && share <= 0.01 && worst_cell <= 6;
    printf("rnr_sky: POV-Ray %-8s %zu sky pixels, over 12 levels %zu (%.3f%%, max 1%%), worst cell mean %.2f levels "
           "(max 6)  %s\n", pv.fName.Data(), n, over, 100 * share, worst_cell, pass ? "ok" : "FAILED");
    return pass ? 0 : 1;
  }

  void rs_clean()
  {
    if (rs_keep) return;
    for (const RsShot &s : rs_shots) gSystem->Unlink(rs_file(s.fName) + ".tga");
    gSystem->Unlink(rs_img_file);
  }
}

void rnr_sky_tick()
{
  // As rnr_box.C: per shot, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1, pov = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, pov_before = 0;
  static int       rs_failed = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(rs_cam);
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
      if (gSystem->GetPathInfo(rs_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rs_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rs_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_sky: the pupil's size has settled; taking %zu pictures.\n", rs_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(rs_file(rs_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn();
    if (shot >= 0) rs_shots[shot].fDrawn = drawn - drawn_before;
    if (++shot >= (int) rs_shots.size())
    {
      rs_failed = rs_analyse();
      if (rs_pov_dir.IsNull() || rs_povs.empty())
      {
        rs_clean();
        Gled::CoreTaskFinished("rnr_sky.C", rs_failed > 0 ? 1 : 0);
        k = 9;
        return;
      }
      k = 4;
      return;
    }
    RsShot &s = rs_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    UseRenderables(rs_shots[shot].bRenderables);
    drawn_before = RenderablesDrawn();
    g_pupil->EmitDumpImageRay(rs_file(rs_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    // A POV-Ray scene: its setup in one tick, the file and GL's picture by one render in the next.
    if (++pov >= (int) rs_povs.size())
    {
      printf("rnr_sky: %s\n", rs_failed ? "FAILED" : "all passed, POV-Ray too");
      rs_clean();
      Gled::CoreTaskFinished("rnr_sky.C", rs_failed > 0 ? 1 : 0);
      k = 9;
      return;
    }
    rs_povs[pov].fSetup();
    k = 5;
    return;
  }
  if (k == 5)
  {
    pov_before = SetRnrPov(rs_pov_dir + "/" + rs_povs[pov].fName + ".pov");
    g_pupil->EmitDumpImageRay(rs_pov_dir + "/" + rs_povs[pov].fName + "_gl", 1, false, false);
    k = 6;
    return;
  }
  if (k == 6)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == pov_before && ++n_pov_wait < 30) return;
    n_pov_wait = 0;
    rs_failed += SetRnrPov(0) == pov_before ? 1 : rs_pov_compare(rs_povs[pov], pov == 0 ? "lensesonly_off" : "");
    k = 4;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the POV-Ray scenes of the gradient behind the lenses and of the image turned, rendered there.
void rnr_sky(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_sky.C");
  rs_only    = only ? only : "";
  rs_pov_dir = pov_dir ? pov_dir : "";
  if ( ! rs_pov_dir.IsNull())
  {
    char *povray = gSystem->Which(gSystem->Getenv("PATH"), "povray", kExecutePermission);
    if ( ! povray)
    {
      printf("rnr_sky: povray is not in PATH.\n");
      Gled::CoreTaskFinished("rnr_sky.C", 77);
      return;
    }
    delete [] povray;
  }

  rs_keep = keep_dir != 0;
  rs_stem = GForm("%s/rnr_sky_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  rs_scene = new Scene("RnrSky");
  g_queen->CheckIn(rs_scene);
  g_queen->Add(rs_scene);
  g_scene = rs_scene;
  // Back faces culled: the pupil draws them as lines, which POV-Ray does not.
  ZGlLightModel *cull = rs_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  rs_scene->SetRnrMod(cull);

  Lamp *sun = rs_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetLampScale(0);
  sun->SetPos(-900, -1200, 1000);
  sun->SetDiffuse(1, 0.95, 0.85);
  sun->SetAmbient(0.35, 0.35, 0.4);
  rs_scene->Add(sun);
  rs_scene->GetGlobLamps()->Add(sun);

  rs_cam = rs_lens<ZNode>("Camera");
  rs_scene->Add(rs_cam);

  // Opaque lenses in front of the camera, and a blended sphere before them.
  rs_lenses = rs_lens<ZNode>("Lenses");
  rs_scene->Add(rs_lenses);
  Box *box = rs_lens<Box>("Box");
  box->SetPos(10, 3, 1.5);
  box->SetABC(2, 2, 2);
  box->SetColor(0.9, 0.2, 0.15);
  rs_lenses->Add(box);
  Sphere *s1 = rs_lens<Sphere>("Sphere 1");
  s1->SetPos(12, 6, 3);
  s1->SetRadius(1.5);
  s1->SetLOD(16);
  s1->SetColor(0.2, 0.85, 0.3);
  rs_lenses->Add(s1);
  Sphere *s2 = rs_lens<Sphere>("Sphere 2");
  s2->SetPos(9, 1, -0.5);
  s2->SetRadius(1);
  s2->SetLOD(16);
  s2->SetColor(0.25, 0.3, 0.95);
  rs_lenses->Add(s2);

  ZGlBlending *blend = rs_lens<ZGlBlending>("Blending");
  blend->SetBlendOp(ZRnrModBase::O_On);
  blend->SetRnrAlgo(ZGlBlending::RA_Sorted);
  blend->SetDepthMaskOp(ZRnrModBase::O_Off);
  rs_blended = rs_lens<ZNode>("Blended");
  rs_blended->SetRnrMod(blend);
  rs_scene->Add(rs_blended);
  Sphere *glass = rs_lens<Sphere>("Glass");
  glass->SetPos(7, 2.5, 1.5);
  glass->SetRadius(0.8);
  glass->SetLOD(16);
  glass->SetColor(1, 1, 0.6, 0.5);
  rs_blended->Add(glass);

  // The skies, the fader and the image, held by a node that does not draw them: the pupil draws its sky.
  ZNode *held = rs_lens<ZNode>("Held");
  held->SetRnrElements(false);
  rs_scene->Add(held);
  // The skies: a gradient of distinct colours, and the test image.
  rs_grad = rs_lens<ZBigSky>("Gradient");
  rs_grad->SetZenith (0.10, 0.25, 0.85);
  rs_grad->SetHorizon(0.85, 0.90, 0.98);
  rs_grad->SetGround (0.55, 0.45, 0.25);
  rs_grad->SetNadir  (0.15, 0.10, 0.05);
  held->Add(rs_grad);
  rs_fader = rs_lens<ZGlColorFader>("Fader");
  rs_fader->SetColorFac(0.5, 0.75, 1);
  held->Add(rs_fader);

  rs_img_file = GForm("%s/rnr_sky_%d_image.tga", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());
  if ( ! rs_write_image(rs_img_file)) printf("rnr_sky: can not write %s.\n", rs_img_file.Data());
  ZImage *img = rs_lens<ZImage>("Test image");
  img->SetFile(rs_img_file);
  img->Load();
  img->SetEnvMode(GL_MODULATE);
  img->SetMagFilter(GL_LINEAR);
  img->SetMinFilter(GL_LINEAR);
  held->Add(img);
  rs_img = rs_lens<ZBigSky>("Image");
  rs_img->SetImage(img);
  held->Add(rs_img);
  // A sky among the scene's elements draws nothing: no renderable, no pixel.
  ZBigSky *stray = rs_lens<ZBigSky>("Stray");
  stray->SetZenith(1, 0, 0);
  stray->SetHorizon(1, 0, 0);
  rs_scene->Add(stray);

  auto image_sky = [=]() { rs_sky(rs_img); };
  rs_both("gradient",   [=]() { rs_reset(); rs_show(rs_lenses, true); }, 4);
  rs_both("lensesonly", [=]() { rs_reset(); rs_show(rs_lenses, true); rs_sky(0); rs_clear_colour(rs_magenta); }, 3);
  rs_both("skyonly",    [=]() { rs_reset(); }, 1);
  rs_both("moved",      [=]() { rs_reset(); rs_look(40, -25, 30, rs_yaw, rs_pitch); }, 1);
  rs_both("near",       [=]() { rs_reset(); GLensWriteHolder wlck(g_pupil); g_pupil->SetNearClip(5); }, 1);
  rs_both("zenith",     [=]() { rs_reset(); rs_look(0, 0, 0, rs_yaw, 80); }, 1);
  rs_both("nadir",      [=]() { rs_reset(); rs_look(0, 0, 0, rs_yaw, -80); }, 1);
  rs_both("fader",      [=]() { rs_reset(); GLensWriteHolder wlck(rs_grad); rs_grad->SetFader(rs_fader); }, 1);
  // Not white: lighting left on would show, as it would not clamp.
  rs_both("dim",        [=]() { rs_reset(); GLensWriteHolder wlck(rs_grad); rs_grad->SetColor(0.5, 0.6, 0.7); }, 1);
  rs_both("image",      [=]() { rs_reset(); image_sky(); }, 1);
  rs_both("imgturned",  [=]() { rs_reset(); image_sky(); rs_look(0, 0, 0, rs_yaw + 90, rs_pitch); }, 1);
  rs_both("imgrot",     [=]() { rs_reset(); image_sky(); GLensWriteHolder wlck(rs_img);
                                rs_img->SetRotByDegrees(-90, 0, 0); }, 1);
  rs_both("blended",    [=]() { rs_reset(); rs_show(rs_lenses, true); rs_show(rs_blended, true); }, 5);
  rs_both("ortho",      [=]() { rs_reset(); rs_show(rs_lenses, true); GLensWriteHolder wlck(g_pupil);
                                g_pupil->SetProjMode(PupilInfo::P_Orthographic); }, 3);
  rs_both("orthonone",  [=]() { rs_reset(); rs_show(rs_lenses, true); rs_sky(0); GLensWriteHolder wlck(g_pupil);
                                g_pupil->SetProjMode(PupilInfo::P_Orthographic); }, 3);
  rs_both("nosky",      [=]() { rs_reset(); rs_sky(0); }, 0);
  // POV-Ray: the gradient behind the lenses, as "gradient"; the image turned and tilted, alone.
  rs_povs.push_back({ "gradient", [=]() { rs_reset(); rs_show(rs_lenses, true); UseRenderables(false); } });
  rs_povs.push_back({ "image", [=]() { rs_reset(); image_sky(); UseRenderables(false);
                                       GLensWriteHolder wlck(rs_img); rs_img->SetRotByDegrees(30, 15, 0); } });

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(rs_zfov);
  g_pupil->SetFarClip(200);
  TTimer *t = new TTimer("rnr_sky_tick()", 1000, kTRUE);
  t->TurnOn();
}
