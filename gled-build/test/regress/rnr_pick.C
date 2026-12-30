// Picking by ID: picks at known pixels with the renderables off, where GL_SELECT finds every glass, and on, where the
// ID pass finds the renderables and GL_SELECT the old draws, in the default mode and in the list mode; the same lenses,
// name stacks and depths. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver, and the test hook's picks and the
// result of the last.
namespace gled
{
  void      UseRenderables(Bool_t on);
  ULong64_t RequestPick(Int_t x, Int_t y, Int_t n, Bool_t list);
  TString   PickResult();
}

namespace
{
  // An entry of a name stack: the lens's Saturn ID, the user data, and the part's instance and triangle, -1 for none.
  struct RpEntry
  {
    UInt_t fId;
    Long_t fUd;
    Int_t  fInstance, fTriangle;
  };
  // A lens a pick returned: its depth in [0, 2] and its name stack, innermost first.
  struct RpLens
  {
    Double_t             fZ;
    std::vector<RpEntry> fStack;
  };

  // A pick at a point of a scene, taken with the renderables off and on, each in the default and in the list mode.
  struct RpPick
  {
    TString              fName;
    ZNode               *fGroup;      // Shown alone.
    HVectorD             fAt;         // Global; with bOrtho, in the frame of a true-aspect ZGlPerspective.
    bool                 bOrtho = false;
    HVectorD             fCamPos;     // The camera's place and its yaw and pitch, in degrees.
    Double_t             fYaw = 90, fPitch = 0;
    ZGlass              *fTop;        // The lens expected on top.
    std::vector<ZGlass*> fList;       // The lenses expected in the list mode; empty for the old way's.
    // The part expected on top with the renderables on: its instance, -1 for no part, and with a terrain its cell.
    Int_t                fInstance = -1;
    RectTerrain         *fTerrain = 0;
    Int_t                fCell[2] = { -1, -1 };
    std::vector<RpLens>  fRes[4];     // Off, off in the list mode, on, on in the list mode.
    Int_t                fX = 0, fY = 0;
  };

  const char *rp_runs[4] = { "off", "off list", "on", "on list" };
  // The two ways' depths, as distances along the view, may differ by this share of the distance: GL_SELECT takes the
  // primitives clipped to the pick region, the ID pass its pixels' centres, half a pixel inside, where a slanted
  // surface is deeper.
  const Double_t rp_tol  = 0.005;
  const Double_t rp_near = 0.5, rp_far = 100, rp_fov = 60;

  std::vector<RpPick>  rp_picks;
  std::vector<ZNode*>  rp_groups;
  Scene               *rp_scene = 0;
  ZNode               *rp_cam   = 0;
  ZImage              *rp_img   = 0;
  Int_t                rp_w = 0, rp_h = 0;

  template<class T> T* rp_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* rp_node(ZList* l, const char* name, ZGlass* mod = 0, Float_t x = 0, Float_t y = 0, Float_t z = 0)
  {
    ZNode *n = rp_lens<ZNode>(name);
    n->SetPos(x, y, z);
    if (mod) n->SetRnrMod(mod);
    l->Add(n);
    return n;
  }

  ZNode* rp_group(const char* name)
  {
    ZNode *n = rp_node(rp_scene, name);
    rp_groups.push_back(n);
    return n;
  }

  Sphere* rp_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t r = 0.8)
  {
    Sphere *s = rp_lens<Sphere>(name);
    s->SetRadius(r);
    s->SetLOD(16);
    s->SetColor(0.6, 0.8, 0.4);
    s->SetPos(x, y, z);
    l->Add(s);
    return s;
  }

  Box* rp_box(ZList* l, const char* name, Float_t x, Float_t y, Float_t z, Float_t a, Float_t b, Float_t c)
  {
    Box *x_ = rp_lens<Box>(name);
    x_->SetABC(a, b, c);
    x_->SetColor(0.8, 0.5, 0.3);
    x_->SetPos(x, y, z);
    l->Add(x_);
    return x_;
  }

  RpPick& rp_pick(const char* name, ZNode* group, const HVectorD& at, ZGlass* top, const HVectorD& cam, Double_t pitch)
  {
    RpPick p;
    p.fName   = name;
    p.fGroup  = group;
    p.fAt     = at;
    p.fTop    = top;
    p.fCamPos = cam;
    p.fPitch  = pitch;
    rp_picks.push_back(p);
    return rp_picks.back();
  }

  void rp_setup(const RpPick& p)
  {
    for (ZNode *g : rp_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == p.fGroup);
    }
    GLensWriteHolder wlck(rp_cam);
    rp_cam->SetPos(p.fCamPos.x, p.fCamPos.y, p.fCamPos.z);
    rp_cam->SetRotByDegrees(p.fYaw, p.fPitch, 0);
  }

  // The window pixel of the pick's point, y down. The camera looks along its x axis, y left and z up; the pupil's
  // ZFov is the vertical angle. A true-aspect ZGlPerspective spans 2 vertically, more across.
  bool rp_pixel(RpPick& p)
  {
    const Double_t W = rp_w, H = rp_h;
    if (p.bOrtho)
    {
      const Double_t ww = W > H ? W / H : 1, hh = W > H ? 1 : H / W;
      p.fX = std::lround((p.fAt.x + ww) / (2 * ww) * W);
      p.fY = std::lround((1 - (p.fAt.y + hh) / (2 * hh)) * H);
      return true;
    }
    HTransD t;
    {
      GLensReadHolder rlck(rp_cam);
      t = rp_cam->RefTrans();
    }
    t.Invert();
    HVectorD c = p.fAt;
    t.MultiplyIP(c);
    if (c.x <= 0) return false;
    const Double_t ty = std::tan(0.5 * rp_fov * TMath::DegToRad()), tx = ty * W / H;
    p.fX = std::lround(W / 2 * (1 - c.y / c.x / tx));
    p.fY = std::lround(H / 2 * (1 - c.z / c.x / ty));
    return true;
  }

  // The result of the hook: the size on the first line, then a lens a line.
  void rp_parse(const TString& res, std::vector<RpLens>& lenses)
  {
    lenses.clear();
    TObjArray *lines = res.Tokenize("\n");
    for (Int_t i = 0; i < lines->GetEntriesFast(); ++i)
    {
      const TString line = ((TObjString*) lines->At(i))->GetString();
      if (i == 0)
      {
        Double_t secs;
        sscanf(line.Data(), "seconds %lf size %d %d", &secs, &rp_w, &rp_h);
        continue;
      }
      TObjArray *tok = line.Tokenize(" ");
      RpLens l;
      l.fZ = ((TObjString*) tok->At(0))->GetString().Atof();
      for (Int_t j = 1; j < tok->GetEntriesFast(); ++j)
      {
        RpEntry e = { 0, 0, -1, -1 };
        long    ud = 0;
        sscanf(((TObjString*) tok->At(j))->GetString().Data(), "%u:%ld:%d:%d", &e.fId, &ud, &e.fInstance,
               &e.fTriangle);
        e.fUd = ud;
        l.fStack.push_back(e);
      }
      delete tok;
      lenses.push_back(l);
    }
    delete lines;
  }

  // A depth in [0, 2] as the distance along the view, as the pick menu shows it.
  Double_t rp_dist(Double_t z, bool ortho)
  {
    if (ortho) return 0.5 * z;
    return rp_near * rp_far / (rp_far - 0.5 * z * (rp_far - rp_near));
  }

  // The part on top as expected: the instance, and the cell its triangle lies in.
  bool rp_part_ok(const RpPick& p, const RpEntry& e)
  {
    if (e.fInstance != p.fInstance || e.fTriangle < 0) return false;
    Int_t i, j;
    return ! p.fTerrain || (p.fTerrain->TriangleCell(e.fTriangle, i, j) && i == p.fCell[0] && j == p.fCell[1]);
  }

  // The two lists hold the same lenses, by the innermost names, with equal name stacks and depths within the
  // tolerance; a part only on the top of the second, when one is expected.
  int rp_compare(const RpPick& p, const std::vector<RpLens>& a, const std::vector<RpLens>& b, const char* what,
                 Double_t& worst)
  {
    int failed = 0;
    std::map<UInt_t, const RpLens*> ma, mb;
    for (const RpLens &l : a) if ( ! l.fStack.empty() && ! ma.count(l.fStack[0].fId)) ma[l.fStack[0].fId] = &l;
    for (const RpLens &l : b) if ( ! l.fStack.empty() && ! mb.count(l.fStack[0].fId)) mb[l.fStack[0].fId] = &l;
    if (ma.size() != mb.size()) ++failed;
    for (auto &[id, la] : ma)
    {
      auto ib = mb.find(id);
      if (ib == mb.end())
      {
        ++failed;
        continue;
      }
      const RpLens &lb = *ib->second;
      bool same = la->fStack.size() == lb.fStack.size();
      for (size_t k = 0; same && k < la->fStack.size(); ++k)
      {
        const RpEntry &ea = la->fStack[k], &eb = lb.fStack[k];
        same = ea.fId == eb.fId && ea.fUd == eb.fUd && ea.fInstance < 0 && ea.fTriangle < 0;
        // The old way gives no part; with the renderables on, the top lens's innermost name carries it.
        if (k == 0 && p.fInstance >= 0 && id == p.fTop->GetSaturnID())
          same = same && rp_part_ok(p, eb);
        else
          same = same && eb.fInstance < 0 && eb.fTriangle < 0;
      }
      if ( ! same) ++failed;
      const Double_t da = rp_dist(la->fZ, p.bOrtho), db = rp_dist(lb.fZ, p.bOrtho);
      const Double_t d  = std::abs(da - db) / std::max(da, 1e-9);
      worst = std::max(worst, d);
      if (d > rp_tol) ++failed;
    }
    if (failed)
    {
      printf("rnr_pick: %-14s %s differ:\n", p.fName.Data(), what);
      for (int k = 0; k < 2; ++k)
      {
        for (const RpLens &l : k ? b : a)
        {
          printf("rnr_pick:   %s %.7f", k ? "on " : "off", l.fZ);
          for (auto &e : l.fStack) printf(" %u:%ld:%d:%d", e.fId, e.fUd, e.fInstance, e.fTriangle);
          printf("\n");
        }
      }
    }
    return failed;
  }

  int rp_analyse()
  {
    int failed = 0;
    Double_t worst = 0;
    for (const RpPick &p : rp_picks)
    {
      int f = 0;
      // Top only by default; the expected lens on top both ways.
      for (int r : { 0, 2 })
      {
        const std::vector<RpLens> &x = p.fRes[r];
        if (x.size() != 1 || x[0].fStack.empty() || x[0].fStack[0].fId != p.fTop->GetSaturnID()) ++f;
      }
      f += rp_compare(p, p.fRes[0], p.fRes[2], "top", worst);
      f += rp_compare(p, p.fRes[1], p.fRes[3], "list", worst);
      // The list holds the lenses expected, the top among them.
      std::vector<UInt_t> got, exp;
      for (const RpLens &l : p.fRes[1]) if ( ! l.fStack.empty()) got.push_back(l.fStack[0].fId);
      for (ZGlass *g : p.fList) exp.push_back(g->GetSaturnID());
      std::sort(got.begin(), got.end());
      std::sort(exp.begin(), exp.end());
      got.erase(std::unique(got.begin(), got.end()), got.end());
      if ( ! exp.empty() && got != exp) ++f;
      if (std::find(got.begin(), got.end(), p.fTop->GetSaturnID()) == got.end()) ++f;
      failed += f > 0;
      TString part;
      if (p.fInstance >= 0 && ! p.fRes[2].empty() && ! p.fRes[2][0].fStack.empty())
      {
        const RpEntry &e = p.fRes[2][0].fStack[0];
        Int_t i = -1, j = -1;
        if (p.fTerrain) p.fTerrain->TriangleCell(e.fTriangle, i, j);
        part = p.fTerrain ? GForm("; triangle %d, cell (%d, %d), expected (%d, %d)", e.fTriangle, i, j, p.fCell[0],
                                  p.fCell[1])
                          : GForm("; instance %d, expected %d", e.fInstance, p.fInstance);
      }
      printf("rnr_pick: %-14s at %4d %4d top %-12s off %.7f on %.7f; list off %zu, on %zu lenses%s  %s\n",
             p.fName.Data(), p.fX, p.fY, p.fTop->GetName(), p.fRes[0].empty() ? 0 : p.fRes[0][0].fZ,
             p.fRes[2].empty() ? 0 : p.fRes[2][0].fZ, p.fRes[1].size(), p.fRes[3].size(), part.Data(),
             f ? "FAILED" : "ok");
    }
    printf("rnr_pick: the largest depth difference %.5f%% of the distance, at most %.3f%%\n", 100 * worst,
           100 * rp_tol);
    printf("rnr_pick: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }
}

void rnr_pick_tick()
{
  // A request of the hook is served by the pupil's next draw. First the window's size, from picks until it is the same
  // twice; then per pick its scene, and the four runs.
  static int       k = 0, pick = -1, run = 0, n_wait = 0, n_size = 0;
  static bool      pending = false;
  static ULong64_t done = 0;
  if (k == 9) return;
  if (pending)
  {
    if (RequestPick(-1, 0, 1, false) == done)
    {
      if (++n_wait <= 100)
      {
        g_pupil->EmitRedrawRay();
        return;
      }
      printf("rnr_pick: the pupil served no pick in 100 ticks  FAILED\n");
      Gled::CoreTaskFinished("rnr_pick.C", 1);
      k = 9;
      return;
    }
    pending = false;
    n_wait  = 0;
  }
  if (k == 0)
  {
    g_pupil->SetCameraBase(rp_cam);
    g_pupil->EmitCameraHomeRay();
    UseRenderables(false);
    k = 1;
    return;
  }
  if (k == 1)
  {
    static Int_t w = -1, h = -1;
    if (done > 0)
    {
      std::vector<RpLens> dummy;
      rp_parse(PickResult(), dummy);
      n_size = rp_w == w && rp_h == h ? n_size + 1 : 0;
      w = rp_w;
      h = rp_h;
    }
    if (n_size < 2)
    {
      done    = RequestPick(0, 0, 1, false);
      pending = true;
      g_pupil->EmitRedrawRay();
      return;
    }
    printf("rnr_pick: the pupil is %d by %d; %zu picks.\n", rp_w, rp_h, rp_picks.size());
    k = 2;
  }
  if (k == 4)
  {
    rp_parse(PickResult(), rp_picks[pick].fRes[run]);
    k = ++run < 4 ? 3 : 2;
    return;
  }
  if (k == 2)
  {
    if (++pick >= (int) rp_picks.size())
    {
      const int failed = rp_analyse();
      UseRenderables(false);
      Gled::CoreTaskFinished("rnr_pick.C", failed > 0 ? 1 : 0);
      k = 9;
      return;
    }
    rp_setup(rp_picks[pick]);
    g_pupil->EmitRedrawRay();
    run = 0;
    k = 3;
    return;
  }
  if (k == 3)
  {
    RpPick &p = rp_picks[pick];
    if ( ! rp_pixel(p)) printf("rnr_pick: %s is behind the camera.\n", p.fName.Data());
    UseRenderables(run >= 2);
    done    = RequestPick(p.fX, p.fY, 1, run % 2 == 1);
    pending = true;
    g_pupil->EmitRedrawRay();
    k = 4;
  }
}

void rnr_pick()
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_pick.C");

  rp_scene = new Scene("RnrPick");
  g_queen->CheckIn(rp_scene);
  g_queen->Add(rp_scene);
  g_scene = rp_scene;
  // Back faces culled: the pupil draws them as lines, and faces whose back faces would show fall back.
  ZGlLightModel *cull = rp_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  rp_scene->SetRnrMod(cull);
  Lamp *sun = rp_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetPos(-50, -60, 80);
  rp_scene->Add(sun);
  rp_scene->GetGlobLamps()->Add(sun);
  rp_cam = rp_lens<ZNode>("Cam");
  rp_scene->Add(rp_cam);

  // A texture in scope makes a sphere or a box draw the old way.
  rp_img = rp_lens<ZImage>("Checker");
  ZList *images = rp_lens<ZList>("Images");
  g_queen->Add(images);
  images->Add(rp_img);
  rp_img->SetFile(GForm("%s/demos/Geom1/checker_8.png", gSystem->Getenv("GLEDSYS")));
  rp_img->Load();

  // Renderables under nested nodes, a button among them, and the old way: a sphere under the texture.
  ZNode  *nested = rp_group("Nested");
  ZNode  *inner  = rp_node(rp_node(nested, "Outer", 0, -3, 0, 0), "Inner", 0, 0, 0, 0.5);
  Sphere *ball   = rp_sphere(inner, "Ball", 0, 0, 0);
  ZNode  *shelf  = rp_node(nested, "Shelf");
  Box    *crate  = rp_box(shelf, "Crate", 0, 0, 0.6, 1.2, 1.2, 1.2);
  Cylinder *can  = rp_lens<Cylinder>("Can");
  can->SetPos(3, 0, 0);
  can->SetHeight(1.6);
  can->SetROutBase(0.6);
  can->SetROutTop(0.6);
  can->SetColor(0.8, 0.3, 0.8);
  shelf->Add(can);
  Sphere *scoped = rp_sphere(rp_node(nested, "Textured", rp_img, 0, 3, 0), "Scoped", 0, 0, 0.8);
  // Its frame spans Dx and Dy from its origin, stood up in x and z.
  WGlButton *button = rp_lens<WGlButton>("Button");
  button->SetDx(1.4);
  button->SetDy(0.8);
  button->SetPos(3, 3, 0.2);
  button->SetRotByDegrees(0, 0, 90);
  rp_node(nested, "Panel")->Add(button);
  const HVectorD nested_cam(0, -10, 7);
  rp_pick("ball",   nested, HVectorD(-3, 0, 0.5), ball,   nested_cam, -30);
  rp_pick("crate",  nested, HVectorD(0, 0, 0.6),  crate,  nested_cam, -30);
  rp_pick("can",    nested, HVectorD(3, 0, 0.8),  can,    nested_cam, -30);
  rp_pick("scoped", nested, HVectorD(0, 3, 0.8),  scoped, nested_cam, -30);
  rp_pick("button", nested, HVectorD(3.7, 3, 0.6), button, nested_cam, -30);

  // On the view's axis, a glass in front of another: the old way before a renderable, a renderable before the old
  // way, and two renderables. The list holds both, hidden or not.
  ZNode  *overlap = rp_group("Overlap");
  overlap->SetPos(100, 0, 0);
  ZNode  *tex     = rp_node(overlap, "Texture", rp_img);
  Sphere *old_front = rp_sphere(tex, "OldFront", -3, 0, 2);
  Box    *new_back  = rp_box(overlap, "NewBack", -3, 3, 2, 2, 1, 2);
  Sphere *new_front = rp_sphere(overlap, "NewFront", 0, 0, 2);
  Box    *old_back  = rp_box(tex, "OldBack", 0, 3, 2, 2, 1, 2);
  Sphere *front     = rp_sphere(overlap, "Front", 3, 0, 2);
  Box    *back      = rp_box(overlap, "Back", 3, 3, 2, 2, 1, 2);
  const HVectorD overlap_cam(100, -10, 2);
  rp_pick("old_front", overlap, HVectorD(97, 0, 2),  old_front, overlap_cam, 0).fList = { old_front, new_back };
  rp_pick("new_front", overlap, HVectorD(100, 0, 2), new_front, overlap_cam, 0).fList = { new_front, old_back };
  rp_pick("hidden",    overlap, HVectorD(103, 0, 2), front,     overlap_cam, 0).fList = { front, back };

  // A box under a ZGlPerspective, drawn with the camera it pushes, before a wall of the scene.
  ZGlPerspective *ortho = rp_lens<ZGlPerspective>("Ortho");
  ortho->StandardTrueAspect();
  ortho->SetNear(-10);
  ortho->SetFar(10);
  ZNode *persp = rp_group("Perspective");
  persp->SetPos(200, 0, 0);
  Box   *wall  = rp_box(persp, "Wall", 0, 5, 2, 30, 1, 30);
  Box   *hud   = rp_box(rp_node(rp_node(persp, "PerspScope", ortho), "Hud", 0, 0.4, 0.3, 0), "HudBox", 0, 0, 0,
                        0.4, 0.4, 0.4);
  hud->SetRotByDegrees(30, 20, 10);
  const HVectorD persp_cam(200, -10, 2);
  RpPick &ph = rp_pick("hud", persp, HVectorD(0.4, 0.3, 0), hud, persp_cam, 0);
  ph.bOrtho = true;
  ph.fList  = { hud, wall };
  rp_pick("wall", persp, HVectorD(197, 4.5, 3), wall, persp_cam, 0).fList = { wall };

  // A seed of four segments: the part is the segment under the pick.
  ZNode  *tubes = rp_group("Tubes");
  tubes->SetPos(300, 0, 0);
  WSSeed *seed  = rp_lens<WSSeed>("Seed");
  seed->SetFat(true);
  seed->SetTLevel(8);
  seed->SetPLevel(12);
  seed->SetColor(0.4, 0.7, 0.9);
  tubes->Add(seed);
  for (int i = 0; i < 5; ++i)
  {
    WSPoint *p = rp_lens<WSPoint>(GForm("Seed P%d", i));
    p->SetPos(-4 + 2 * i, 0, 1);
    p->SetW(0.4);
    seed->Add(p);
  }
  const HVectorD tubes_cam(300, -10, 3);
  rp_pick("segment1", tubes, HVectorD(299, 0, 1), seed, tubes_cam, -10).fInstance = 1;
  rp_pick("segment3", tubes, HVectorD(303, 0, 1), seed, tubes_cam, -10).fInstance = 3;

  // A terrain of 7 by 5 cells of 1 m, nearly flat: the part is the triangle under the pick, in its cell. Cell (i, j)
  // spans i - 1 to i in x and j - 1 to j in y.
  ZNode       *fields  = rp_group("Fields");
  fields->SetPos(400, 0, 0);
  RectTerrain *terrain = rp_lens<RectTerrain>("Ground");
  std::vector<Float_t> heights(8 * 6);
  for (int k = 0; k < 8 * 6; ++k) heights[k] = 0.05 * std::sin(1.7 * k);
  terrain->SetFromArray(8, 6, heights.data());
  terrain->SetDx(1);
  terrain->SetDy(1);
  terrain->SetRnrMode(RectTerrain::RM_FlatTring);
  terrain->SetMinCol(0.5, 0.7, 0.4);
  fields->Add(terrain);
  const HVectorD fields_cam(403.5, -5, 8);
  const Int_t  cells[2][2] = { { 3, 2 }, { 6, 4 } };
  for (int c = 0; c < 2; ++c)
  {
    const Int_t i = cells[c][0], j = cells[c][1];
    RpPick &p = rp_pick(GForm("cell%d%d", i, j), fields, HVectorD(400 + i - 0.5, j - 0.5, 0), terrain, fields_cam, -45);
    p.fList     = { terrain };
    p.fInstance = 0;
    p.fTerrain  = terrain;
    p.fCell[0]  = i;
    p.fCell[1]  = j;
  }

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(rp_fov);
  g_pupil->SetNearClip(rp_near);
  g_pupil->SetFarClip(rp_far);
  TTimer *t = new TTimer("rnr_pick_tick()", 200, kTRUE);
  t->TurnOn();
}
