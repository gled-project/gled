// The pupil's frame target (GLED_PUPIL_FRAMEBUFFER): reads the window through RequestWindowRead before the swap and
// compares it with the dump of the same scene, and with a run the other way given its pictures. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver, and the test hook's window reads and
// the result of the last.
namespace gled
{
  void      UseRenderables(Bool_t on);
  ULong64_t RequestWindowRead(const char* file);
  TString   WindowReadResult();
}

namespace
{
  // A line of WindowReadResult.
  struct PfRead
  {
    Int_t     fW = 0, fH = 0, fTarget = 0, fTW = 0, fTH = 0, fSamples = 0, fFloat = 0, fContexts = 0, fErrors = 0;
    ULong64_t fMade = 0;
    Double_t  fMax = 0;
    Long64_t  fOver = 0;
    bool      bOk = false;

    void Parse(const TString& s)
    {
      unsigned long long made = 0;
      long long          over = 0;
      bOk = sscanf(s.Data(), "size %d %d target %d %d %d samples %d float %d made %llu contexts %d errors %d max %lf "
                   "over %lld", &fW, &fH, &fTarget, &fTW, &fTH, &fSamples, &fFloat, &made, &fContexts, &fErrors, &fMax,
                   &over) == 12;
      fMade = made;
      fOver = over;
    }
  };

  // A shot: its setup, then a read of the window and a dump, each written as a TGA.
  struct PfShot
  {
    TString               fName;
    std::function<void()> fSetup;            // Runs before the settling reads, the window read and the dump.
    Int_t                 fTiles   = 1;      // A dump of n by n tiles.
    Int_t                 fSettle  = 0;      // Window reads thrown away before the one kept, as after a resize.
    bool                  bReshow  = false;  // Hides and shows the pupil's window before the setup.
    bool                  bIsDump  = true;   // The window must equal the dump.
    bool                  bBoth    = true;   // The window must equal the other run's within a level; tiles always must.
    PfRead                fRead;
  };

  const int pf_w = 640, pf_h = 480, pf_small_w = 512, pf_small_h = 384, pf_large_w = 800, pf_large_h = 600;
  // On llvmpipe a frame drawn into the window differs from the same frame drawn into RGBA8 by 1 level in a few pixels.
  const int pf_old_tol = 1;
  // The camera's x, off 0, which the view text could show as 0 or -0.
  const double pf_x0 = 0.001;

  std::vector<PfShot> pf_shots;
  TString             pf_dir, pf_other;
  bool                pf_keep = false, pf_on = true;
  Scene              *pf_scene = 0;
  ZNode              *pf_cam   = 0;
  Lamp               *pf_sun = 0, *pf_near = 0, *pf_float_lamps[2] = { 0, 0 };
  std::vector<ZNode*> pf_groups;
  // The last read before the current shot, against which a reshow waits for a new context.
  PfRead              pf_last;

  template<class T> T* pf_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* pf_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = pf_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  ZNode* pf_group(const char* name)
  {
    ZNode *n = pf_node(pf_scene, name);
    pf_groups.push_back(n);
    return n;
  }

  Sphere* pf_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t r, Float_t red, Float_t g,
                    Float_t b, Int_t lod = 16, Float_t a = 1)
  {
    Sphere *s = pf_lens<Sphere>(name);
    s->SetPos(x, y, z);
    s->SetRadius(r);
    s->SetLOD(lod);
    s->SetColor(red, g, b, a);
    l->Add(s);
    return s;
  }

  Box* pf_box(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t a, Float_t red, Float_t g,
              Float_t b)
  {
    Box *x_ = pf_lens<Box>(name);
    x_->SetPos(x, y, z);
    x_->SetABC(a, a, a);
    x_->SetColor(red, g, b, 1);
    l->Add(x_);
    return x_;
  }

  // Text drawn the old way: its font draws FTGL's glyphs, not distance fields.
  Text* pf_text(ZList* l, const char* name, const char* text, Float_t x, Float_t y, Float_t z, Float_t scale)
  {
    static ZRlFont *ftgl = 0;
    if ( ! ftgl)
    {
      ftgl = pf_lens<ZRlFont>("FTGL font");
      ftgl->SetMode(ZRlFont::FM_Texture);
    }
    Text *t = pf_lens<Text>(name);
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
  void pf_show(std::initializer_list<ZNode*> shown)
  {
    for (ZNode *g : pf_groups)
    {
      const bool on = std::find(shown.begin(), shown.end(), g) != shown.end();
      GLensWriteHolder wlck(g);
      g->SetRnrElements(on);
    }
  }

  void pf_look(Double_t x, Double_t y, Double_t z, Float_t yaw, Float_t pitch, Float_t roll = 0)
  {
    GLensWriteHolder wlck(pf_cam);
    pf_cam->SetPos(x, y, z);
    pf_cam->SetRotByDegrees(yaw, pitch, roll);
  }

  // Only the lamps named light the scene.
  void pf_lamps(std::initializer_list<Lamp*> on)
  {
    for (Lamp *l : { pf_sun, pf_near, pf_float_lamps[0], pf_float_lamps[1] })
      pf_scene->GetGlobLamps()->RemoveAll(l);
    for (Lamp *l : on) pf_scene->GetGlobLamps()->Add(l);
  }

  // Resets the pupil for a shot: the size, one sample, clamped colours, the renderables on, opaque black, the sun.
  void pf_reset(Int_t w = pf_w, Int_t h = pf_h)
  {
    UseRenderables(true);
    {
      GLensWriteHolder wlck(g_pupil);
      if (g_pupil->GetWidth() != w)  g_pupil->SetWidth(w);
      if (g_pupil->GetHeight() != h) g_pupil->SetHeight(h);
      g_pupil->SetSamples(1);
      g_pupil->SetColorRange(PupilInfo::CR_Clamped);
      g_pupil->SetClearColor(0, 0, 0, 1);
    }
    pf_lamps({ pf_sun });
  }

  void pf_shot(const TString& name, std::function<void()> setup)
  {
    PfShot s;
    s.fName  = name;
    s.fSetup = setup;
    pf_shots.push_back(s);
  }

  // Runs in FLTK's thread: hides and shows the pupil's window, which gives it a new GL context.
  void pf_reshow(void*)
  {
    for (Fl_Window *w = Fl::first_window(); w; w = Fl::next_window(w))
    {
      if (w->label() && strncmp(w->label(), "pupil: ", 7) == 0)
      {
        w->hide();
        w->show();
        return;
      }
    }
  }

  TString pf_file(const TString& dir, const TString& name, const char* what) { return dir + "/pf_" + name + "_" + what; }

  // Pupil::dump_image writes an 18-byte header and BGR rows from the bottom.
  bool pf_read(const TString& f, int& w, int& h, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(f, "rb");
    if ( ! fp) return false;
    UChar_t hd[18];
    bool ok = fread(hd, 1, 18, fp) == 18 && hd[2] == 2 && hd[16] == 24;
    if (ok)
    {
      w = hd[12] | (hd[13] << 8);
      h = hd[14] | (hd[15] << 8);
      pix.resize((size_t) w * h * 3);
      ok = fread(pix.data(), 1, pix.size(), fp) == pix.size();
    }
    fclose(fp);
    return ok;
  }

  // Counts the pixels with a channel more than tol apart. Returns -1 when a picture is missing or the sizes differ.
  long pf_diff(const TString& a, const TString& b, int tol = 0, int* dmax = 0)
  {
    int wa, ha, wb, hb;
    std::vector<UChar_t> pa, pb;
    if ( ! pf_read(a, wa, ha, pa) || ! pf_read(b, wb, hb, pb) || wa != wb || ha != hb) return -1;
    long n = 0;
    int  m = 0;
    for (size_t i = 0; i < pa.size() / 3; ++i)
    {
      int d = 0;
      for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) pa[3*i + c] - (int) pb[3*i + c]));
      m = std::max(m, d);
      if (d > tol) ++n;
    }
    if (dmax) *dmax = m;
    return n;
  }

  // Counts the pixels of b more than 2 levels from a that are not next to an edge of a, where an edge pixel differs
  // from one of its four neighbours by more than 8 levels. Sets n_diff to all pixels more than 2 levels apart, and
  // returns -1 for a missing picture.
  long pf_off_edges(const TString& a, const TString& b, long& n_diff)
  {
    int wa, ha, wb, hb;
    std::vector<UChar_t> pa, pb;
    n_diff = -1;
    if ( ! pf_read(a, wa, ha, pa) || ! pf_read(b, wb, hb, pb) || wa != wb || ha != hb) return -1;
    auto at = [&](const std::vector<UChar_t>& p, int x, int y, int c) { return (int) p[3 * ((size_t) y * wa + x) + c]; };
    std::vector<char> edge((size_t) wa * ha, 0);
    for (int y = 0; y < ha; ++y)
      for (int x = 0; x < wa; ++x)
        for (int k = 0; k < 4 && ! edge[(size_t) y * wa + x]; ++k)
        {
          const int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3);
          if (nx < 0 || ny < 0 || nx >= wa || ny >= ha) continue;
          for (int c = 0; c < 3; ++c)
            if (std::abs(at(pa, x, y, c) - at(pa, nx, ny, c)) > 8) edge[(size_t) y * wa + x] = 1;
        }
    long off = 0;
    n_diff = 0;
    for (int y = 0; y < ha; ++y)
      for (int x = 0; x < wa; ++x)
      {
        int d = 0;
        for (int c = 0; c < 3; ++c) d = std::max(d, std::abs(at(pa, x, y, c) - at(pb, x, y, c)));
        if (d <= 2) continue;
        ++n_diff;
        bool near = false;
        for (int dy = -1; dy <= 1 && ! near; ++dy)
          for (int dx = -1; dx <= 1 && ! near; ++dx)
          {
            const int nx = x + dx, ny = y + dy;
            near = nx >= 0 && ny >= 0 && nx < wa && ny < ha && edge[(size_t) ny * wa + nx];
          }
        if ( ! near) ++off;
      }
    return off;
  }

  const PfShot* pf_find(const char* name)
  {
    for (const PfShot &s : pf_shots) if (s.fName == name) return &s;
    return 0;
  }

  int pf_failed = 0;

  void pf_check(bool pass, const TString& what)
  {
    if ( ! pass) ++pf_failed;
    printf("rnr_pupil_fb: %s  %s\n", what.Data(), pass ? "ok" : "FAILED");
  }

  void pf_note(const TString& what) { printf("rnr_pupil_fb: %s\n", what.Data()); }

  int pf_analyse()
  {
    pf_note(GForm("the pupil draws its frames %s.", pf_on ? "into its frame target" : "into its window"));
    const PfRead *prev = 0;
    for (const PfShot &s : pf_shots)
    {
      const PfRead &r  = s.fRead;
      const TString win = pf_file(pf_dir, s.fName, "win.tga");
      const TString dmp = pf_file(pf_dir, s.fName, "dump.tga");
      pf_check(r.bOk && r.fErrors == 0 && r.fTarget == (pf_on ? 1 : 0),
               GForm("%-14s read: %s; errors at the start of draws: %d; frames %s the frame target", s.fName.Data(),
                     r.bOk ? GForm("%d by %d", r.fW, r.fH) : "none", r.fErrors, r.fTarget ? "in" : "not in"));
      if (r.fTarget)
        pf_check(r.fTW == r.fW && r.fTH == r.fH, GForm("%-14s the frame target is %d by %d", s.fName.Data(), r.fTW,
                                                       r.fTH));
      // Without the frame target the window may differ from the dump by a level.
      if (s.fTiles == 1)
      {
        int dmax = 0;
        const long n = pf_diff(win, dmp, 0, &dmax);
        if (s.bIsDump)
          pf_check(pf_on ? n == 0 : n >= 0 && dmax <= pf_old_tol,
                   GForm("%-14s window == dump%s: %ld pixels differ, by up to %d levels", s.fName.Data(),
                         pf_on ? "" : GForm(" within %d level", pf_old_tol), n, dmax));
        else
          pf_note(GForm("%-14s window - dump: %ld pixels differ, by up to %d levels; recorded", s.fName.Data(), n,
                        dmax));
      }
      if ( ! pf_other.IsNull())
      {
        if (s.fTiles > 1)
        {
          long n = 0;
          for (int y = 0; y < s.fTiles; ++y)
            for (int x = 0; x < s.fTiles; ++x)
            {
              const TString t = GForm("dump-%d-%d.tga", y, x);
              const long    d = pf_diff(pf_file(pf_dir, s.fName, t), pf_file(pf_other, s.fName, t));
              n = d < 0 || n < 0 ? -1 : n + d;
            }
          pf_check(n == 0, GForm("%-14s %d tiles == the other way's: %ld pixels differ", s.fName.Data(),
                                 s.fTiles * s.fTiles, n));
        }
        int dmax = 0;
        const long n = pf_diff(win, pf_file(pf_other, s.fName, "win.tga"), 0, &dmax);
        if (s.bBoth)
          pf_check(n >= 0 && dmax <= pf_old_tol, GForm("%-14s window == the other way's within %d level: %ld pixels "
                                                       "differ, by up to %d levels", s.fName.Data(), pf_old_tol, n,
                                                       dmax));
        else
          pf_note(GForm("%-14s window - the other way's: %ld pixels differ, by up to %d levels; recorded",
                        s.fName.Data(), n, dmax));
      }
      if (s.fName == "smaller" || s.fName == "larger")
      {
        const bool small = s.fName == "smaller";
        pf_check(r.fW == (small ? pf_small_w : pf_large_w) && r.fH == (small ? pf_small_h : pf_large_h),
                 GForm("%-14s the window is %d by %d", s.fName.Data(), r.fW, r.fH));
      }
      // Without the frame target the frames make no framebuffer object; the dump after the read does.
      if (s.fName == "reshown" && prev)
        pf_check(r.fContexts > prev->fContexts && (r.fMade > prev->fMade || ! pf_on),
                 GForm("%-14s contexts %d after %d, framebuffer objects made %llu after %llu", s.fName.Data(),
                       r.fContexts, prev->fContexts, (unsigned long long) r.fMade, (unsigned long long) prev->fMade));
      prev = &r;
    }

    // With the frame target, four samples change only pixels next to an edge of the one-sample picture; without it
    // the samples are not used.
    if (const PfShot *one = pf_find("turned"))
    {
      const PfShot *four = pf_find("samples4");
      long n_diff = 0;
      const long off = pf_off_edges(pf_file(pf_dir, one->fName, "dump.tga"), pf_file(pf_dir, four->fName, "dump.tga"),
                                    n_diff);
      if (pf_on)
        pf_check(four->fRead.fSamples >= 4 && off == 0 && n_diff > 0,
                 GForm("samples4       %d samples: %ld pixels differ from one sample, %ld not next to an edge",
                       four->fRead.fSamples, n_diff, off));
      else
        pf_check(n_diff == 0, GForm("samples4       the samples unused: %ld pixels differ from one sample", n_diff));
    }

    // With the float option the lit colours in the target go above 1 before the copy clamps them, and the old way's
    // stay at 1, as GL 1 clamps per vertex.
    const PfShot *fc = pf_find("float_clamped"), *ff = pf_find("float"), *fo = pf_find("float_old");
    if (fc && ff && fo)
    {
      pf_check( ! fc->fRead.fFloat && fc->fRead.fMax <= 1 && fc->fRead.fOver == 0,
               GForm("float_clamped  RGBA8, the largest channel %.4f", fc->fRead.fMax));
      const long nd = pf_diff(pf_file(pf_dir, fc->fName, "win.tga"), pf_file(pf_dir, ff->fName, "win.tga"));
      if (pf_on)
      {
        pf_check(ff->fRead.fFloat && ff->fRead.fMax > 1.05 && ff->fRead.fOver > 0,
                 GForm("float          RGBA16F, the largest channel %.4f, %lld pixels above 1; the window differs "
                       "from the clamped one in %ld pixels", ff->fRead.fMax, (long long) ff->fRead.fOver, nd));
        pf_check(fo->fRead.fFloat && fo->fRead.fMax <= 1.0005 && fo->fRead.fOver == 0,
                 GForm("float_old      RGBA16F, drawn the old way: the largest channel %.4f", fo->fRead.fMax));
      }
      else
      {
        pf_check( ! ff->fRead.fFloat && nd == 0, GForm("float          the colour range unused: %ld pixels differ from "
                                                        "the clamped picture", nd));
      }
    }
    printf("rnr_pupil_fb: %s\n", pf_failed ? "FAILED" : "all passed");
    return pf_failed;
  }

  void pf_clean()
  {
    if (pf_keep) return;
    for (const PfShot &s : pf_shots)
    {
      gSystem->Unlink(pf_file(pf_dir, s.fName, "win.tga"));
      gSystem->Unlink(pf_file(pf_dir, s.fName, "dump.tga"));
      for (int y = 0; y < s.fTiles && s.fTiles > 1; ++y)
        for (int x = 0; x < s.fTiles; ++x) gSystem->Unlink(pf_file(pf_dir, s.fName, GForm("dump-%d-%d.tga", y, x)));
    }
    gSystem->Unlink(pf_dir + "/pf_warm.tga");
    gSystem->Unlink(pf_dir);
  }
}

void rnr_pupil_fb_tick()
{
  // A window read is served by the pupil's next draw. First the window's size, from reads until it is the same twice;
  // then per shot: the reshow and the setup, the settling reads, the read kept, and the dump. The read comes first,
  // as a dump frame copies the target into the window too.
  enum { K_Init, K_Size, K_Next, K_Reshow, K_Setup, K_Settle, K_Read, K_Dump, K_DumpWait, K_Done };
  static int       k = K_Init, shot = -1, n_wait = 0, n_settle = 0, n_same = 0;
  static bool      pending = false;
  static ULong64_t done = 0;
  static PfRead    last;
  if (k == K_Done) return;
  if (pending)
  {
    if (RequestWindowRead(0) == done)
    {
      if (++n_wait <= 100)
      {
        g_pupil->EmitRedrawRay();
        return;
      }
      printf("rnr_pupil_fb: the pupil served no window read in 100 ticks  FAILED\n");
      Gled::CoreTaskFinished("rnr_pupil_fb.C", 1);
      k = K_Done;
      return;
    }
    pending = false;
    n_wait  = 0;
    last.Parse(WindowReadResult());
  }
  auto read = [&](const TString& file)
  {
    done    = RequestWindowRead(file);
    pending = true;
    g_pupil->EmitRedrawRay();
  };
  const TString warm = pf_dir + "/pf_warm.tga";

  if (k == K_Init)
  {
    g_pupil->SetCameraBase(pf_cam);
    g_pupil->EmitCameraHomeRay();
    k = K_Size;
    read(warm);
    return;
  }
  if (k == K_Size)
  {
    static Int_t w = -1, h = -1;
    n_same = last.fW == w && last.fH == h ? n_same + 1 : 0;
    w = last.fW;
    h = last.fH;
    if (n_same < 2)
    {
      read(warm);
      return;
    }
    printf("rnr_pupil_fb: the pupil is %d by %d; %zu shots.\n", w, h, pf_shots.size());
    k = K_Next;
  }
  if (k == K_Next)
  {
    if (++shot >= (int) pf_shots.size())
    {
      const int failed = pf_analyse();
      pf_clean();
      Gled::CoreTaskFinished("rnr_pupil_fb.C", failed > 0 ? 1 : 0);
      k = K_Done;
      return;
    }
    pf_last = last;
    if (pf_shots[shot].bReshow)
    {
      Fl::awake(pf_reshow, 0);
      k = K_Reshow;
      read(warm);
      return;
    }
    k = K_Setup;
  }
  if (k == K_Reshow)
  {
    // Reads until a draw met the new context.
    if (last.fContexts <= pf_last.fContexts && n_settle++ < 30)
    {
      read(warm);
      return;
    }
    n_settle = 0;
    k = K_Setup;
  }
  if (k == K_Setup)
  {
    PfShot &s = pf_shots[shot];
    if (s.fSetup) s.fSetup();
    n_settle = 0;
    k = K_Settle;
    g_pupil->EmitRedrawRay();
    return;
  }
  if (k == K_Settle)
  {
    if (n_settle++ < pf_shots[shot].fSettle)
    {
      read(warm);
      return;
    }
    k = K_Read;
    read(pf_file(pf_dir, pf_shots[shot].fName, "win.tga"));
    return;
  }
  if (k == K_Read)
  {
    pf_shots[shot].fRead = last;
    k = K_Dump;
  }
  if (k == K_Dump)
  {
    PfShot &s = pf_shots[shot];
    g_pupil->EmitDumpImageRay(pf_file(pf_dir, s.fName, "dump"), s.fTiles, false, false);
    k = K_DumpWait;
    return;
  }
  if (k == K_DumpWait)
  {
    // The dump is written by the draw that renders it: wait for its last file, at most 30 ticks.
    PfShot &s = pf_shots[shot];
    const TString f = s.fTiles > 1 ? pf_file(pf_dir, s.fName, GForm("dump-%d-%d.tga", s.fTiles - 1, s.fTiles - 1))
                                   : pf_file(pf_dir, s.fName, "dump.tga");
    if (gSystem->AccessPathName(f) && n_wait++ < 30) return;
    n_wait = 0;
    k = K_Next;
  }
}

// keep_dir keeps the pictures there; other_dir holds those of a run with GLED_PUPIL_FRAMEBUFFER switched, to compare
// the windows and tiles with.
void rnr_pupil_fb(const char* keep_dir = 0, const char* other_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::AddCoreTask("rnr_pupil_fb.C");
  const char *sw = gSystem->Getenv("GLED_PUPIL_FRAMEBUFFER");
  pf_on    = ! sw || (sw[0] != 0 && strcmp(sw, "0") != 0);
  pf_keep  = keep_dir != 0;
  pf_dir   = keep_dir ? TString(keep_dir) : TString(GForm("%s/rnr_pupil_fb_%d", gSystem->TempDirectory(),
                                                           gSystem->GetPid()));
  pf_other = other_dir ? other_dir : "";
  gSystem->mkdir(pf_dir, kTRUE);

  pf_scene = new Scene("RnrPupilFb");
  g_queen->CheckIn(pf_scene);
  g_queen->Add(pf_scene);
  g_scene = pf_scene;
  ZGlLightModel *cull = pf_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  pf_scene->SetRnrMod(cull);

  // rnr_frame.C's lamps: one at infinity and one close by.
  pf_sun = pf_lens<Lamp>("Sun");
  pf_sun->SetDrawLamp(false);
  pf_sun->SetLampScale(0);
  pf_sun->SetPos(-900, -1200, 1000);
  pf_sun->SetDiffuse(1, 0.95, 0.85);
  pf_sun->SetAmbient(0.35, 0.35, 0.4);
  pf_scene->Add(pf_sun);
  pf_near = pf_lens<Lamp>("Near lamp");
  pf_near->SetDrawLamp(false);
  pf_near->SetLampScale(1);
  pf_near->SetDiffuse(0.8, 0.7, 0.5);
  pf_near->SetAmbient(0, 0, 0);
  pf_near->SetLinAtt(0.15);
  pf_near->SetQuadAtt(0.05);
  pf_scene->Add(pf_near);
  // Two lamps at infinity whose diffuse colours sum to 1.6, without ambient or specular, for the float scene.
  for (int i = 0; i < 2; ++i)
  {
    Lamp *l = pf_float_lamps[i] = pf_lens<Lamp>(GForm("Float lamp %d", i));
    l->SetDrawLamp(false);
    l->SetLampScale(0);
    l->SetPos(300 + (i ? 2 : -2), -6, 3);
    l->SetDiffuse(0.8, 0.8, 0.8);
    l->SetAmbient(0, 0, 0);
    l->SetSpecular(0, 0, 0);
    pf_scene->Add(l);
  }
  pf_scene->GetGlobLamps()->Add(pf_sun);

  // rnr_frame.C's scenes: spheres and boxes between texts drawn the old way under depth GL_ALWAYS, a small scene, lit
  // spheres and boxes seen by a turned camera under a lamp close by, and spheres under thirty nodes.
  ZGlBlending *always = pf_lens<ZGlBlending>("Always");
  always->SetDepthOp(ZRnrModBase::O_On);
  always->SetDepthFunc(GL_ALWAYS);
  ZNode *between = pf_group("Between");
  ZNode *bscope  = pf_node(between, "AlwaysScope", always);
  pf_sphere(bscope, "B sphere 1", -3, 0, 0, 1.2, 0.9, 0.3, 0.2);
  pf_text(bscope, "B text 1", "one", -3.6, -0.5, -0.4, 1.4);
  pf_box(bscope, "B box 1", -1.4, 0, 0, 1.6, 0.3, 0.8, 0.4);
  pf_sphere(bscope, "B sphere 2", -0.6, 0, 0.3, 1, 0.3, 0.4, 0.9);
  pf_text(bscope, "B text 2", "two", -1.2, -0.6, -0.3, 1.4);
  pf_sphere(bscope, "B sphere 3", 1.5, 0, 0, 1.1, 0.8, 0.8, 0.3);
  pf_box(bscope, "B box 2", 2.4, 0, -0.6, 1.4, 0.7, 0.3, 0.8);

  ZNode *near = pf_group("Near");
  for (int i = 0; i < 4; ++i)
  {
    Sphere *s = pf_sphere(near, GForm("Near sphere %d", i), -3 + 2 * i, 1, 0.5 * (i % 2), 0.8, 0.9 - 0.15 * i, 0.5,
                          0.3 + 0.15 * i, 24);
    s->SetRotByDegrees(17 * i, 23, 0);
    Box *b = pf_box(near, GForm("Near box %d", i), -3 + 2 * i, -1, 0, 1.1, 0.4, 0.6 + 0.1 * i, 0.8);
    b->SetRotByDegrees(31 * i + 10, 19, 7 * i);
  }

  ZNode *turned = pf_group("Turned");
  turned->SetPos(100, 0, 0);
  for (int i = 0; i < 5; ++i)
  {
    pf_sphere(turned, GForm("T sphere %d", i), -4 + 2 * i, 1.5, 0, 0.8, 0.6, 0.7, 0.3 + 0.1 * i, 24);
    Box *b = pf_box(turned, GForm("T box %d", i), -4 + 2 * i, -1.5, 0, 1.1, 0.8, 0.5, 0.3 + 0.1 * i);
    b->SetRotByDegrees(30 * i, 20, 10);
  }

  ZNode *batches = pf_group("Batches");
  batches->SetPos(200, 0, 0);
  for (int i = 0; i < 30; ++i)
  {
    ZNode *n = pf_node(batches, GForm("Batch %d", i));
    n->SetPos(-7.5 + 0.5 * i, 0.3 * (i % 5), 0);
    for (int j = 0; j < 4; ++j)
      pf_sphere(n, GForm("Batch %d sphere %d", i, j), 0, 0, -1.5 + j, 0.2, 0.3 + 0.02 * i, 0.5, 0.9 - 0.2 * j, 8);
  }

  // A white sphere for the two lamps of the float scene.
  ZNode *flt = pf_group("Float");
  pf_sphere(flt, "Float sphere", 300, 0, 0, 1.5, 1, 1, 1, 40);

  // A sphere of alpha 0.5 blended by the destination's alpha over an opaque sphere and the background. The window has
  // no alpha, which reads as 1; the frame target has the clear colour's alpha 0 where nothing was drawn.
  ZGlBlending *dst_alpha = pf_lens<ZGlBlending>("DstAlpha");
  dst_alpha->SetBlendOp(ZRnrModBase::O_On);
  dst_alpha->SetBSrcFac(GL_ONE_MINUS_DST_ALPHA);
  dst_alpha->SetBDstFac(GL_DST_ALPHA);
  ZNode *dst = pf_group("Dst");
  pf_sphere(dst, "Dst opaque", 400, 0, 0, 1.2, 0.2, 0.6, 0.9, 24);
  ZNode *dscope = pf_node(dst, "DstScope", dst_alpha);
  pf_sphere(dscope, "Dst blended", 400.9, -1.4, 0.4, 0.9, 0.9, 0.4, 0.2, 24, 0.5);

  pf_cam = pf_lens<ZNode>("Cam");
  pf_scene->Add(pf_cam);

  pf_shot("between", [=]() { pf_reset(); pf_show({ between }); pf_look(pf_x0, -9, 0, 90, 0); });
  pf_shot("near",    [=]() { pf_reset(); pf_show({ near }); pf_look(pf_x0, -9, 0, 90, 0); });
  pf_shot("turned",  [=]()
  {
    pf_reset();
    pf_show({ turned });
    pf_lamps({ pf_sun, pf_near });
    {
      GLensWriteHolder wlck(pf_near);
      pf_near->SetPos(100, -3, 3);
    }
    pf_look(99, -11, 6, 80, -28, 23);
  });
  pf_shot("batches", [=]() { pf_reset(); pf_show({ batches }); pf_look(200, -12, 4, 90, -15); });
  // Resizes between shots, smaller and larger than at the start, and back.
  pf_shot("smaller", [=]() { pf_reset(pf_small_w, pf_small_h); pf_show({ near }); pf_look(pf_x0, -9, 0, 90, 0); });
  pf_shots.back().fSettle = 3;
  pf_shot("larger", [=]() { pf_reset(pf_large_w, pf_large_h); pf_show({ near }); pf_look(pf_x0, -9, 0, 90, 0); });
  pf_shots.back().fSettle = 3;
  pf_shot("resized_back", [=]() { pf_reset(); pf_show({ near }); pf_look(pf_x0, -9, 0, 90, 0); });
  pf_shots.back().fSettle = 3;
  // Two by two tiles of the near scene; the window, read before them, shows the whole view.
  pf_shot("tiles", [=]() { pf_reset(); pf_show({ near }); pf_look(pf_x0, -9, 0, 90, 0); });
  pf_shots.back().fTiles = 2;
  // The turned scene with four samples.
  pf_shot("samples4", [=]()
  {
    pf_reset();
    pf_show({ turned });
    pf_lamps({ pf_sun, pf_near });
    pf_look(99, -11, 6, 80, -28, 23);
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetSamples(4);
  });
  pf_shots.back().bBoth = false;
  // The white sphere under the two lamps, clamped, in a float target, and in a float target drawn the old way.
  auto float_scene = [=](PupilInfo::ColorRange_e range, bool renderables)
  {
    pf_reset();
    pf_show({ flt });
    pf_lamps({ pf_float_lamps[0], pf_float_lamps[1] });
    pf_look(300, -6, 0, 90, 0);
    UseRenderables(renderables);
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetColorRange(range);
  };
  pf_shot("float_clamped", [=]() { float_scene(PupilInfo::CR_Clamped, true); });
  pf_shot("float",         [=]() { float_scene(PupilInfo::CR_Float, true); });
  pf_shots.back().bBoth = false;
  pf_shot("float_old",     [=]() { float_scene(PupilInfo::CR_Float, false); });
  pf_shots.back().bBoth = false;
  // Blending by the destination's alpha over a clear colour of alpha 0: the window differs between the two ways, and
  // without the frame target the dump differs from the window.
  pf_shot("dst_alpha", [=]()
  {
    pf_reset();
    pf_show({ dst });
    pf_look(400, -9, 0, 90, 0);
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetClearColor(0, 0, 0, 0);
  });
  pf_shots.back().bBoth   = false;
  pf_shots.back().bIsDump = pf_on;
  // Hides and shows the pupil's window, which makes its context anew, then shows a scene that its last frame did not.
  pf_shot("reshown", [=]()
  {
    pf_reset();
    pf_show({ near });
    pf_look(pf_x0, -9, 0, 90, 0);
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetClearColor(0.1, 0.15, 0.3, 1);
  });
  pf_shots.back().bReshow = true;
  pf_shots.back().fSettle = 2;

  eye(true, false); // Without the renders per second, which change from frame to frame.
  g_pupil->SetZFov(60);
  g_pupil->SetFarClip(500);
  // The window shows the fake overlay; the dumps show it too, to be compared. It shows only its crosshair, as its view
  // text draws in distance fields in the overlay's target and in FTGL's glyphs in the window.
  g_pupil->SetRnrFakeOverlayInCapture(true);
  g_pupil->SetShowView(false);
  TTimer *t = new TTimer("rnr_pupil_fb_tick()", 500, kTRUE);
  t->TurnOn();
}
