// Tringula's terrain and Extendios drawn as renderables of the GL driver (GLED_RNR_RENDERABLES) and the old way, in
// still scenes; compares the pictures. See test/README.md.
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
// POV-Ray file the next render writes.
namespace gled { void UseRenderables(Bool_t on); ULong64_t RenderablesDrawn(); ULong64_t SetRnrPov(const char* file); }

namespace
{
  struct RtShot
  {
    TString               fName;   // Of the picture: <scene>_<off|renderables>.
    Int_t                 fWorld;  // The world shown.
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture.
    double                fMaxShare = 0;
    ULong64_t             fDrawn = 0;
  };

  // The share of pixels with a channel more than 2 levels apart (test/README.md).
  const int    rt_tol       = 2;
  const double rt_max_share = 0.0005;
  const Float_t rt_R        = 32;
  // POV-Ray against GL: pixels covered in one picture only, as in rnr_pov.C; 0 in the last scene.
  const double rt_pov_max_share = 0.0002;

  // A planet: the terrain, its Tringula and the view of it.
  struct RtWorld
  {
    ZNode             *fTop;
    PSSphere          *fSurf;
    TriMesh           *fMesh;
    Tringula          *fTringula;
    TringuRep         *fRep;
    TriMeshLightField *fLight;
  };

  std::vector<RtWorld> rt_worlds;
  std::vector<RtShot>  rt_shots;
  TString              rt_stem, rt_only, rt_pov_dir;
  bool                 rt_keep = false;
  ZList               *rt_hold = 0;   // Keeps lenses no other lens links to.
  RGBAPalette         *rt_pal  = 0;
  TSPupilInfo         *rt_tsp  = 0;
  TriMesh             *rt_row_mesh = 0;
  std::vector<Extendio*> rt_row;
  Extendio            *rt_selected = 0;
  Lamp                *rt_near     = 0;
  Crawler             *rt_laserless = 0; // Given rt_behind in nolaser, which makes its laser of length 0.
  TriMesh             *rt_laserless_mesh = 0, *rt_behind = 0;

  template<class T> T* rt_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  template<class T> T* rt_held(const char* name)
  {
    T *x = rt_lens<T>(name);
    rt_hold->Add(x);
    return x;
  }

  RGBAPalette* rt_palette(const char* name)
  {
    RGBAPalette *p = rt_held<RGBAPalette>(name);
    p->SetUnderflowAction(RGBAPalette::LA_Wrap);
    p->SetOverflowAction (RGBAPalette::LA_Wrap);
    gStyle->SetPalette(1, 0);
    p->SetMarksFromgStyle();
    return p;
  }

  // A sphere of GTS with hills from a fixed function, so that every run draws the same terrain.
  TriMesh* rt_terrain(const char* name, PSSphere* ps, Int_t order, Int_t faces_per_patch)
  {
    GTSurf *gts = rt_held<GTSurf>(GForm("%s GTS", name));
    gts->GenerateSphereThetaConst(order);
    gts->Rescale(rt_R);
    TriMesh *m = rt_held<TriMesh>(name);
    m->SetParaSurf(ps);
    m->ImportGTSurf(gts);
    TringTvor &tt = *m->GetTTvor();
    for (Int_t i = 0; i < tt.mNVerts; ++i)
    {
      Float_t *v = tt.Vertex(i);
      const Double_t r = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
      const Double_t x = v[0] / r, y = v[1] / r, z = v[2] / r;
      const Double_t h = 1 + 0.05 * std::sin(5 * x + 1) * std::cos(4 * y - 0.5) + 0.03 * std::sin(9 * z + 2 * x) +
                         0.015 * std::cos(17 * y + 11 * z);
      for (int k = 0; k < 3; ++k) v[k] *= h;
    }
    if (faces_per_patch > 0) m->BuildPatches(faces_per_patch);
    m->StdSurfacePostImport();
    m->GenerateVertexNormals();
    m->GenerateTriangleNormals();
    return m;
  }

  TriMesh* rt_box_mesh(const char* name, Float_t a, Float_t b, Float_t c)
  {
    TriMesh *m = rt_held<TriMesh>(name);
    m->MakeBox(a, b, c);
    m->StdDynamicoPostImport();
    return m;
  }

  RtWorld rt_world(ZNode* top, const char* name, Int_t faces_per_patch)
  {
    RtWorld w;
    w.fTop  = top;
    w.fSurf = rt_held<PSSphere>(GForm("%s ParaSurf", name));
    w.fSurf->SetR(rt_R);
    w.fMesh = rt_terrain(GForm("%s Terrain", name), w.fSurf, 7, faces_per_patch);

    TriMesh *sta = rt_box_mesh(GForm("%s Statico", name), 2, 1.5, 2.5);
    TriMesh *dyn = rt_held<TriMesh>(GForm("%s Dynamico", name));
    dyn->MakeTetrahedron();
    dyn->StdDynamicoPostImport();
    TriMesh *fly = rt_held<TriMesh>(GForm("%s Flyer", name));
    fly->MakeTetraFlyer();
    fly->StdDynamicoPostImport();
    TriMesh *chop = rt_held<TriMesh>(GForm("%s Chopper", name));
    chop->MakeTetraChopper();
    chop->StdDynamicoPostImport();

    w.fTringula = rt_held<Tringula>(name);
    w.fTringula->SetDefStaMesh(sta);
    w.fTringula->SetDefDynMesh(dyn);
    w.fTringula->SetDefFlyMesh(fly);
    w.fTringula->SetDefChopMesh(chop);
    w.fTringula->SetParaSurf(w.fSurf);
    w.fTringula->SetMesh(w.fMesh);
    w.fTringula->SetMaxFlyerH(0.5 * w.fSurf->CharacteristicLength());
    w.fTringula->SetMaxCameraH(2 * w.fSurf->CharacteristicLength());

    w.fRep = rt_lens<TringuRep>(GForm("%s Rep", name));
    top->Add(w.fRep);
    w.fRep->SetTringula(w.fTringula);
    w.fRep->SetPalette(rt_pal);
    w.fRep->SetPupilInfo(rt_tsp);
    w.fRep->ColorByTerrainProps(0);

    w.fLight = rt_held<TriMeshLightField>(GForm("%s LightField", name));
    w.fLight->SetMesh(w.fMesh);
    w.fLight->ResizeToMesh();
    w.fLight->SetPalette(rt_pal);
    w.fLight->SetLampPos(40, -120, 90);
    w.fLight->SetDirectional(true);
    w.fLight->CalculateLightField();
    w.fLight->Diffuse();
    w.fLight->Diffuse();
    return w;
  }

  // An Extendio's frame at longitude phi and latitude lat, in degrees, turned by rot about its up axis and
  // h above the terrain.
  HTransF rt_place(const RtWorld& w, Float_t phi, Float_t lat, Float_t rot, Float_t h)
  {
    Float_t f[3] = { (Float_t) (phi * TMath::DegToRad()), (Float_t) (lat * TMath::DegToRad()), 0 };
    HTransD z;
    w.fSurf->fgh2trans(f, z);
    z.RotateLF(1, 2, rot * TMath::DegToRad());
    w.fTringula->PlaceAboveTerrain(z, h);
    HTransF t;
    t.SetFromArray(z.Array());
    return t;
  }

  Statico* rt_statico(const RtWorld& w, TriMesh* m, Float_t phi, Float_t lat, Float_t rot,
                      Float_t r, Float_t g, Float_t b)
  {
    Statico *s = w.fTringula->NewStatico();
    s->SetMesh(m);
    s->ref_trans() = rt_place(w, phi, lat, rot, 0);
    s->update_aabb();
    s->SetColor(r, g, b);
    return s;
  }

  Crawler* rt_crawler(const RtWorld& w, TriMesh* m, Float_t phi, Float_t lat, Float_t rot,
                      Float_t r, Float_t g, Float_t b)
  {
    Crawler *c = w.fTringula->NewDynamico();
    c->SetMesh(m);
    c->ref_trans() = rt_place(w, phi, lat, rot, c->GetLevH());
    c->update_aabb();
    c->update_last_data();
    c->SetColor(r, g, b);
    return c;
  }

  // As Tringula::RandomAirplane and RandomChopper make them, at a place given.
  template<class F> F* rt_flyer(const RtWorld& w, TriMesh* m, Float_t phi, Float_t lat, Float_t rot, Float_t h)
  {
    F *d = rt_lens<F>(GForm("%s %d", F::Class()->GetName(), w.fTringula->GetFlyers()->GetSize() + 1));
    d->ref_trans() = rt_place(w, phi, lat, rot, h);
    d->SetHeight(h);
    d->SetMesh(m);
    w.fTringula->GetFlyers()->Add(d);
    d->SetTringula(w.fTringula);
    d->update_aabb();
    d->update_last_data();
    return d;
  }

  // On the planet seen whole: an instanced draw of Staticos sharing one mesh.
  void rt_fill_row(const RtWorld& w)
  {
    rt_row_mesh = rt_box_mesh("Row box", 1.6, 1.6, 3);
    for (int i = 0; i < 12; ++i)
      rt_row.push_back(rt_statico(w, rt_row_mesh, -132 + 7 * i, 18 + 2 * (i % 3), 15 * i,
                                  0.6 + 0.03 * i, 0.8, 0.95 - 0.03 * i));
  }

  // On the planet seen close: Staticos, Crawlers with their cannons, Airplanes, Choppers and a smooth Statico
  // with a colour per vertex.
  void rt_fill_close(const RtWorld& w)
  {
    TriMesh *boxes[3] = { rt_box_mesh("Box A", 1.2, 0.8, 2.2), rt_box_mesh("Box B", 2.5, 1.5, 1),
                          rt_box_mesh("Box C", 0.7, 0.7, 3.5) };
    for (int i = 0; i < 9; ++i)
      rt_statico(w, boxes[i % 3], -105 + 7 * (i % 5), 57 + 13 * (i / 5) + (i % 2), 23 * i,
                 0.6 + 0.04 * i, 0.9 - 0.05 * i, 0.7);

    TriMesh *tetras[3] = { w.fTringula->GetDefDynMesh(), rt_held<TriMesh>("Tetra A"), rt_held<TriMesh>("Tetra B") };
    tetras[1]->MakeTetrahedron(1.2, 0.3, 0.9, 0.7);
    tetras[1]->StdDynamicoPostImport();
    tetras[2]->MakeTetrahedron(0.6, 0.2, 0.5, 0.6);
    tetras[2]->StdDynamicoPostImport();
    for (int i = 0; i < 10; ++i)
    {
      Crawler *c = rt_crawler(w, tetras[i % 3], -105 + 7 * (i % 5), 61.5 + 4 * (i / 5) + 0.5 * (i % 3), 37 * i,
                              0.9 - 0.05 * i, 0.5, 0.4 + 0.05 * i);
      if (i == 2) rt_laserless = c, rt_laserless_mesh = tetras[i % 3];
    }
    // Nothing of it ahead of its origin: Crawler::SetTringula gives a Crawler of this mesh a laser of length 0.
    rt_behind = rt_held<TriMesh>("Tetra behind");
    rt_behind->MakeTetrahedron(1.2, 0.3, 0.9, 0.7);
    {
      TringTvor &tt = *rt_behind->GetTTvor();
      Float_t max_x = tt.Vertex(0)[0];
      for (Int_t i = 1; i < tt.mNVerts; ++i) max_x = std::max(max_x, tt.Vertex(i)[0]);
      for (Int_t i = 0; i < tt.mNVerts; ++i) tt.Vertex(i)[0] -= max_x;
    }
    rt_behind->StdDynamicoPostImport();

    for (int i = 0; i < 3; ++i)
      rt_flyer<Airplane>(w, w.fTringula->GetDefFlyMesh(), -101 + 9 * i, 63 + 3 * i, 50 * i, 2.5 + i);
    for (int i = 0; i < 2; ++i)
      rt_flyer<Chopper>(w, w.fTringula->GetDefChopMesh(), -96 + 10 * i, 66 - 2 * i, 70 * i + 20, 2.5 + i);

    TriMesh *ico = rt_held<TriMesh>("Icosahedron");
    ico->MakeIcosahedron();
    ico->GenerateVertexNormals();
    ico->ColorByCoord(rt_palette("Icosahedron palette"), 0, 2);
    ico->GetTTvor()->SetNormalMode(TringTvor::M_PerVertex);
    ico->GetTTvor()->SetColorMode(TringTvor::M_PerVertex);
    ico->StdDynamicoPostImport();
    Statico *s = rt_statico(w, ico, -86, 59, 0, 1, 1, 1);
    s->ref_trans() = rt_place(w, -86, 59, 0, 1);
    s->update_aabb();
    rt_selected = s;
  }

  //----------------------------------------------------------------------------
  // Shots
  //----------------------------------------------------------------------------

  void rt_shot(const TString& name, Int_t world, bool renderables, std::function<void()> setup = {},
               double max_share = rt_max_share)
  {
    RtShot s;
    s.fName        = name + (renderables ? "_renderables" : "_off");
    s.fWorld       = world;
    s.bRenderables = renderables;
    s.fSetup       = setup;
    s.fMaxShare    = max_share;
    rt_shots.push_back(s);
  }

  // A scene drawn the renderables way first, then the old way; setup runs before the first. Taken only when
  // rt_only is empty or names it.
  void rt_both(const TString& name, Int_t world, std::function<void()> setup = {}, double max_share = rt_max_share)
  {
    if ( ! rt_only.IsNull() && ! rt_only.Contains(name)) return;
    rt_shot(name, world, true, setup, max_share);
    rt_shot(name, world, false, {}, max_share);
  }

  // The second world close to the camera, or seen whole like the first.
  void rt_close(bool close)
  {
    TringuRep *r = rt_worlds[1].fRep;
    GLensWriteHolder wlck(r);
    HTransD t;
    if (close) t.SetPos(0, -45.7, -33.6);
    r->SetTrans(t);
  }

  void rt_smooth(Int_t world, bool smooth)
  {
    TringuRep *r = rt_worlds[world].fRep;
    GLensWriteHolder wlck(r);
    r->SetSmoothShading(smooth);
  }

  void rt_light(Int_t world, bool on)
  {
    rt_worlds[world].fRep->ActivateLightField(on ? rt_worlds[world].fLight : 0);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  TString rt_file(const TString& name) { return rt_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool rt_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(rt_file(name) + ".tga", "rb");
    if ( ! fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp) - 18;
    fseek(fp, 18, SEEK_SET);
    pix.resize(n > 0 ? n : 0);
    bool ok = n > 0 && (long) fread(&pix[0], 1, n, fp) == n;
    fclose(fp);
    return ok;
  }

  bool rt_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! rt_read(a, pa) || ! rt_read(b, pb) || pa.size() != pb.size()) return false;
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

  const RtShot* rt_find(const TString& name)
  {
    for (const RtShot &s : rt_shots) if (s.fName == name) return &s;
    return 0;
  }

  int rt_analyse()
  {
    const int tol = rt_tol;
    int failed = 0;
    for (const RtShot &s : rt_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const RtShot *off  = rt_find(base + "_off");
      bool   pass = s.fDrawn > 0;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if ( ! off || ! rt_diff(off->fName, s.fName, over, dmax, npx, tol)) pass = false;
      const double share = (double) over / npx;
      if (share > s.fMaxShare) pass = false;
      if ( ! pass) ++failed;
      printf("rnr_tringula: %-12s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables "
             "drawn %llu  %s\n", base.Data(), dmax, tol, over, npx, 100 * share, 100 * s.fMaxShare,
             (unsigned long long) s.fDrawn, pass ? "ok" : "FAILED");
    }

    // Pictures that must differ: what the scene changed reaches the renderables way.
    struct Pair { const char *fA, *fB, *fWhy; };
    const Pair pairs[] = {
      { "flat_renderables",  "smooth_renderables",     "smooth shading" },
      { "flat_renderables",  "light_renderables",      "the light field" },
      { "flat_renderables",  "rebuilt_renderables",    "the rebuilt meshes" },
      { "close_renderables", "closelight_renderables", "the light field, close" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! rt_find(p.fA) || ! rt_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = rt_diff(p.fA, p.fB, over, dmax, npx, tol) && over > 1000;
      if ( ! pass) ++failed;
      printf("rnr_tringula: %-14s != %-14s max %3d, over %d %6zu: %s  %s\n", p.fA, p.fB, dmax, tol, over, p.fWhy,
             pass ? "ok" : "FAILED");
    }
    printf("rnr_tringula: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  //----------------------------------------------------------------------------
  // POV-Ray: the last scene written by PovWriter, rendered by povray, against GL's picture
  //----------------------------------------------------------------------------

  // Rows top down as RGB, from a dump (bottom up) or from povray.
  bool rt_read_tga(const TString& f, int& w, int& h, std::vector<UChar_t>& rgb)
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
  int rt_pov_compare()
  {
    int w = 0, h = 0, wp = 0, hp = 0;
    std::vector<UChar_t> g, p;
    const TString cmd = GForm("cd '%s' && povray +Iscene.pov +Oscene_pov.tga +FT +W%d +H%d -A File_Gamma=1.0 -D -V"
                              " > povray.log 2>&1", rt_pov_dir.Data(), g_pupil->GetWidth(), g_pupil->GetHeight());
    if (gSystem->Exec(cmd) != 0 || ! rt_read_tga(rt_pov_dir + "/scene_gl.tga", w, h, g) ||
        ! rt_read_tga(rt_pov_dir + "/scene_pov.tga", wp, hp, p) || w != wp || h != hp)
    {
      printf("rnr_tringula: POV-Ray picture not made or not of GL's size; see %s/povray.log  FAILED\n", rt_pov_dir.Data());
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
    const bool   pass  = share <= rt_pov_max_share;
    printf("rnr_tringula: POV-Ray coverage: GL %zu, POV-Ray %zu, in one only %zu of %d (%.4f%%, max %.2f%%)  %s\n",
           n_g, n_p, one, w * h, 100 * share, 100 * rt_pov_max_share, pass ? "ok" : "FAILED");
    printf("rnr_tringula: POV-Ray mean colour over %zu pixels, GL %.0f %.0f %.0f, POV-Ray %.0f %.0f %.0f\n", both,
           sum_g[0] / both, sum_g[1] / both, sum_g[2] / both, sum_p[0] / both, sum_p[1] / both, sum_p[2] / both);
    return pass ? 0 : 1;
  }

  void rt_clean()
  {
    if (rt_keep) return;
    for (const RtShot &s : rt_shots) gSystem->Unlink(rt_file(s.fName) + ".tga");
  }
}

void rnr_tringula_tick()
{
  // As rnr_stroke.C: per shot, show its world, run its setup and set the switch in one tick; dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0;
  static int       rt_failed = 0;
  static ULong64_t rt_pov_before = 0;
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
      if (gSystem->GetPathInfo(rt_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rt_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rt_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_tringula: the pupil's size has settled; taking %zu pictures.\n", rt_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(rt_file(rt_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn();
    if (shot >= 0) rt_shots[shot].fDrawn = drawn - drawn_before;
    if (++shot >= (int) rt_shots.size())
    {
      rt_failed = rt_analyse();
      rt_clean();
      if (rt_pov_dir.IsNull())
      {
        Gled::CoreTaskFinished("rnr_tringula.C", rt_failed > 0 ? 1 : 0);
        k = 6;
        return;
      }
      // The scene of the last shot, written by the render that dumps GL's picture.
      rt_pov_before = SetRnrPov(rt_pov_dir + "/scene.pov");
      g_pupil->EmitDumpImageRay(rt_pov_dir + "/scene_gl", 1, false, false);
      k = 4;
      return;
    }
    RtShot &s = rt_shots[shot];
    for (size_t j = 0; j < rt_worlds.size(); ++j) rt_worlds[j].fTop->SetRnrElements((int) j == s.fWorld);
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    k = 3;
    return;
  }
  if (k == 3)
  {
    g_pupil->EmitDumpImageRay(rt_file(rt_shots[shot].fName), 1, false, false);
    k = 2;
    return;
  }
  if (k == 4)
  {
    static int n_pov_wait = 0;
    if (SetRnrPov(0) == rt_pov_before && ++n_pov_wait < 30) return;
    rt_failed += SetRnrPov(0) == rt_pov_before ? 1 : rt_pov_compare();
    printf("rnr_tringula: %s\n", rt_failed ? "FAILED" : "all passed, POV-Ray too");
    Gled::CoreTaskFinished("rnr_tringula.C", rt_failed > 0 ? 1 : 0);
    k = 6;
  }
}

// keep_dir keeps the pictures there; only, when given and not empty, names the scenes to take; pov_dir, when
// given, gets the last scene written for POV-Ray, which renders it there to be compared with GL.
void rnr_tringula(const char* keep_dir = 0, const char* only = 0, const char* pov_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Var1");
  Gled::AddCoreTask("rnr_tringula.C");
  rt_only    = only ? only : "";
  rt_pov_dir = pov_dir ? pov_dir : "";

  rt_hold = g_queen->AssertPath("var/rnr_tringula", "ZList");
  rt_pal  = rt_palette("Spectrum Palette");
  rt_tsp  = rt_held<TSPupilInfo>("Tringula's pupil info");

  Scene *sc = new Scene("RnrTringula");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *lamp = rt_lens<Lamp>("Lamp");
  lamp->SetDrawLamp(false);
  lamp->SetPos(40, -120, 90);
  lamp->SetDiffuse(0.8, 0.8, 0.8);
  sc->Add(lamp);
  sc->GetGlobLamps()->Add(lamp);

  // As in tringula.C: back faces culled.
  ZGlLightModel *cull = rt_lens<ZGlLightModel>("Light Mod");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  sc->Add(cull);

  ZNode *top_a = rt_lens<ZNode>("Planet");
  ZNode *top_b = rt_lens<ZNode>("Patched planet");
  sc->Add(top_a);
  sc->Add(top_b);
  top_b->SetRnrElements(false);
  rt_worlds.push_back(rt_world(top_a, "Planet", 0));
  rt_worlds.push_back(rt_world(top_b, "Patched", 300));
  rt_fill_row(rt_worlds[0]);
  rt_fill_close(rt_worlds[1]);

  rt_both("flat",        0);
  rt_both("smooth",      0, []() { rt_smooth(0, true); });
  rt_both("smoothlight", 0, []() { rt_light(0, true); });
  rt_both("light",       0, []() { rt_smooth(0, false); });
  rt_both("rebuilt",     0, []()
  {
    rt_light(0, false);
    // The instanced draw's mesh changed in place: its arrays follow the mesh's stamp, the old way's lists the
    // Staticos'.
    {
      GLensWriteHolder wlck(rt_row_mesh);
      TringTvor &tt = *rt_row_mesh->GetTTvor();
      for (Int_t i = 0; i < tt.mNVerts; ++i)
      {
        Float_t *v = tt.Vertex(i);
        v[0] *= 1.6f;
        v[2] *= 1.3f;
        v[1] += 0.3f * v[2];
      }
      tt.GenerateTriangleNormals();
      rt_row_mesh->CalculateBoundingBox();
      rt_row_mesh->StampReqTring();
    }
    for (Extendio *e : rt_row)
    {
      GLensWriteHolder wlck(e);
      e->update_aabb();
      e->StampReqTring();
    }
    rt_worlds[0].fRep->ColorByTerrainProps(1);
  });
  // Without a light field the old way lights the terrain under a render state that lights nothing: it falls back.
  ZGlLightModel *unlit = rt_held<ZGlLightModel>("Unlit state");
  unlit->SetLightModelOp(ZRnrModBase::O_Off);
  rt_both("unlitstate",  0, [top_a, unlit]()
  {
    GLensWriteHolder wlck(top_a);
    top_a->SetRnrMod(unlit);
  });
  rt_both("far",         1);
  rt_both("close",       1, []() { rt_close(true); });
  rt_both("closesmooth", 1, []() { rt_smooth(1, true); });
  rt_both("closelight",  1, []() { rt_smooth(1, false); rt_light(1, true); });
  rt_both("bboxes",      1, []()
  {
    rt_light(1, false);
    GLensWriteHolder wlck(rt_worlds[1].fTringula);
    rt_worlds[1].fTringula->SetRnrBBoxes(true);
  });
  rt_both("selection",   1, []()
  {
    {
      GLensWriteHolder wlck(rt_worlds[1].fTringula);
      rt_worlds[1].fTringula->SetRnrBBoxes(false);
    }
    GLensWriteHolder wlck(rt_tsp->GetSelection());
    rt_tsp->GetSelection()->Add(rt_selected);
  });

  // A Crawler whose barrel has no inverse: the body falls back with it, and the old way draws both.
  rt_both("nolaser",     1, []()
  {
    rt_close(true);
    {
      GLensWriteHolder wlck(rt_tsp->GetSelection());
      rt_tsp->GetSelection()->ClearList();
    }
    GLensWriteHolder wlck(rt_laserless);
    rt_laserless->SetMesh(rt_behind);
    rt_laserless->SetTringula(rt_worlds[1].fTringula);
    rt_laserless->update_aabb();
    rt_laserless->update_last_data();
    printf("rnr_tringula: the laser of %s is %g long.\n", rt_laserless->GetName(), rt_laserless->GetLaserLen());
  });

  // A lamp close to the Extendios, positional, where it matters at which corner a flat triangle is lit.
  rt_near = rt_held<Lamp>("Near lamp");
  rt_near->SetDrawLamp(false);
  rt_near->SetLampScale(1);
  rt_near->SetPos(0.5, -60.7, -3.4);
  rt_near->SetDiffuse(0.7, 0.6, 0.4);
  rt_near->SetLinAtt(0.5);
  rt_near->SetQuadAtt(0.2);
  rt_both("nearlamp",    1, [sc]()
  {
    rt_close(true);
    {
      GLensWriteHolder wlck(rt_tsp->GetSelection());
      rt_tsp->GetSelection()->ClearList();
    }
    if (rt_laserless->GetMesh() == rt_behind)
    {
      // In the order of rt_crawler, whose laser comes from the default mesh.
      GLensWriteHolder wlck(rt_laserless);
      rt_laserless->SetMesh(rt_worlds[1].fTringula->GetDefDynMesh());
      rt_laserless->SetTringula(rt_worlds[1].fTringula);
      rt_laserless->SetMesh(rt_laserless_mesh);
      rt_laserless->update_aabb();
      rt_laserless->update_last_data();
    }
    sc->Add(rt_near);
    sc->GetGlobLamps()->Add(rt_near);
  });

  ZNode *cam = rt_lens<ZNode>("Cam");
  sc->Add(cam);
  cam->SetPos(0, -80, 0);
  cam->SetRotByDegrees(90, 0, 0);

  rt_keep = keep_dir != 0;
  rt_stem = GForm("%s/rnr_tringula_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(50);
  g_pupil->SetNearClip(0.5);
  g_pupil->SetFarClip(300);
  TTimer *t = new TTimer("rnr_tringula_tick()", 1000, kTRUE);
  t->TurnOn();
}
