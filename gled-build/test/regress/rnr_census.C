// The census of the GL driver (GLED_RNR_CENSUS) in still scenes of known content: the draws taken through Fabricate,
// empty ones too, falling back by reason, declined and without Fabricate, the old draws that emit, the transparent
// pass, a pure render, and pick renders left out, each count checked exactly per render. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <cstdio>
#include <functional>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch, the census switch and the census's counts.
namespace gled
{
  void      UseRenderables(Bool_t on);
  void      SetRnrCensus(Bool_t on);
  ULong64_t RnrCensus(const char* glass, const char* what);
}

namespace
{
  // A count per render: of a glass, or of all with ""; -1 for at least one.
  struct RcExpect { const char *fGlass, *fWhat; Int_t fPerRender; };
  struct RcShot
  {
    TString                fName;
    std::function<void()>  fSetup;
    std::vector<RcExpect>  fExpect;
    bool                   bPick = false;
    std::vector<ULong64_t> fBefore;
    ULong64_t              fRenders = 0, fPicks = 0;
  };

  std::vector<RcShot> rc_shots;
  std::vector<ZNode*> rc_groups;
  Scene              *rc_scene = 0;
  ZNode              *rc_cam   = 0;
  bool                rc_pick  = true;
  TString             rc_helper;

  template<class T> T* rc_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* rc_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = rc_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  Sphere* rc_sphere(ZList* l, const char* name, Float_t x, Float_t alpha = 1)
  {
    Sphere *s = rc_lens<Sphere>(name);
    s->SetRadius(0.8);
    s->SetLOD(16);
    s->SetColor(0.6, 0.8, 0.4, alpha);
    s->SetPos(x, 0, 0.8);
    l->Add(s);
    return s;
  }

  Box* rc_box(ZList* l, const char* name, Float_t x, Float_t c)
  {
    Box *b = rc_lens<Box>(name);
    b->SetABC(1.4, 1.4, c);
    b->SetColor(0.8, 0.5, 0.3);
    b->SetPos(x, 0, 0.8);
    l->Add(b);
    return b;
  }

  // A GLTesterOne serves as the glass without Fabricate: four small triangles drawn the old way.
  GLTesterOne* rc_tester(ZList* l, const char* name, Float_t x)
  {
    GLTesterOne *t = rc_lens<GLTesterOne>(name);
    t->SetRAtom(GLTesterOne::RA_Triangle);
    t->SetNSteps(4);
    t->SetXMax(0.9);
    t->SetTringU(0.3);
    t->SetTringV(0.3);
    t->SetPrint(false);
    t->SetPos(x, 0, 0.8);
    l->Add(t);
    return t;
  }

  // Only the group named draws its elements; every group draws itself, an empty ZNode draw.
  void rc_show(ZNode* shown, Float_t x)
  {
    for (ZNode *g : rc_groups)
    {
      GLensWriteHolder wlck(g);
      g->SetRnrElements(g == shown);
    }
    GLensWriteHolder wlck(rc_cam);
    rc_cam->SetPos(x, -10, 4);
    rc_cam->SetRotByDegrees(90, -20, 0);
  }

  void rc_shot(const char* name, std::function<void()> setup, std::vector<RcExpect> expect, bool pick = false)
  {
    RcShot s;
    s.fName   = name;
    s.fSetup  = setup;
    s.fExpect = expect;
    s.bPick   = pick;
    rc_shots.push_back(s);
  }

  // Moves the pointer across the pupil's window: each motion over a pupil with an overlay makes a pick render.
  void rc_write_helper()
  {
    FILE *fp = fopen(rc_helper, "w");
    fprintf(fp,
            "import sys, time\n"
            "from Xlib import display, X\n"
            "from Xlib.ext import xtest\n"
            "d = display.Display()\n"
            "found = []\n"
            "def walk(w):\n"
            "    try:\n"
            "        name = w.get_wm_name()\n"
            "        if name and 'pupil:' in str(name):\n"
            "            g = w.get_geometry(); t = w.translate_coords(d.screen().root, 0, 0)\n"
            "            found.append((g.width * g.height, w, -t.x, -t.y, g.width, g.height))\n"
            "        for c in w.query_tree().children: walk(c)\n"
            "    except Exception: pass\n"
            "walk(d.screen().root)\n"
            "if not found: print('rnr_census helper: no pupil window'); sys.exit(1)\n"
            "a, w, x, y, wd, ht = max(found, key=lambda f: f[0])\n"
            "w.configure(stack_mode=X.Above); d.sync(); time.sleep(0.3)\n"
            "for k in range(10):\n"
            "    xtest.fake_input(d, X.MotionNotify, x=x + wd // 4 + 15 * k, y=y + ht // 2); d.sync(); time.sleep(0.1)\n"
            "print('rnr_census helper: moved over the pupil at', x, y, wd, ht)\n");
    fclose(fp);
  }

  ULong64_t rc_count(const RcExpect& e) { return RnrCensus(e.fGlass, e.fWhat); }

  int rc_check(const RcShot& s, ULong64_t renders, ULong64_t picks)
  {
    int failed = 0;
    if (renders == 0) ++failed;
    for (size_t i = 0; i < s.fExpect.size(); ++i)
    {
      const RcExpect &e = s.fExpect[i];
      const ULong64_t got = rc_count(e) - s.fBefore[i];
      const bool      ok  = renders > 0 && (e.fPerRender < 0 ? got >= renders : got == renders * e.fPerRender);
      if ( ! ok) ++failed;
      printf("rnr_census: %-8s %-10s %-17s %8llu in %llu renders, expected %s%d a render  %s\n", s.fName.Data(),
             e.fGlass[0] ? e.fGlass : "(all)", e.fWhat, (unsigned long long) got, (unsigned long long) renders,
             e.fPerRender < 0 ? "at least " : "", e.fPerRender < 0 ? 1 : e.fPerRender, ok ? "ok" : "FAILED");
    }
    if (s.bPick)
    {
      const bool ok = picks > 0;
      if ( ! ok) ++failed;
      printf("rnr_census: %-8s pick renders not counted %llu, expected at least 1  %s\n", s.fName.Data(),
             (unsigned long long) picks, ok ? "ok" : "FAILED");
    }
    return failed;
  }
}

void rnr_census_tick()
{
  // Per shot: the setup and a render; once it is counted, the counts before, pointer moves for a pick shot, a render;
  // then the counts after, once a render was counted, and a quiet tick. A redraw is asked for only when none is
  // pending, so that no render runs between a setup's changes and their rays.
  static int       k = 0, shot = -1, n_wait = 0, failed = 0;
  static ULong64_t renders_at = 0, picks_at = 0;
  if (k == 9) return;
  const ULong64_t  renders = RnrCensus("", "renders"), picks = RnrCensus("", "picks");
  if (k == 0)
  {
    g_pupil->SetCameraBase(rc_cam);
    g_pupil->EmitCameraHomeRay();
    UseRenderables(true);
    SetRnrCensus(true);
    k = 1;
    return;
  }
  if (k == 1)
  {
    // The pupil has drawn a few renders with both switches on.
    if (renders < 3 && ++n_wait < 60)
    {
      g_pupil->EmitRedrawRay();
      return;
    }
    n_wait = 0;
    if (renders == 0)
    {
      printf("rnr_census: the census counted nothing; built without the instruments?\n");
      printf("rnr_census: FAILED\n");
      gSystem->Unlink(rc_helper);
      Gled::CoreTaskFinished("rnr_census.C", 1);
      k = 9;
      return;
    }
    k = 6;
    return;
  }
  if (k == 6)
  {
    k = 2;
    return;
  }
  if (k == 2)
  {
    if (++shot >= (int) rc_shots.size())
    {
      printf("rnr_census: %s\n", failed ? "FAILED" : "all passed");
      gSystem->Unlink(rc_helper);
      gSystem->Unlink(rc_helper + ".log");
      Gled::CoreTaskFinished("rnr_census.C", failed > 0 ? 1 : 0);
      k = 9;
      return;
    }
    rc_shots[shot].fSetup();
    g_pupil->EmitRedrawRay();
    renders_at = renders;
    k = 3;
    return;
  }
  RcShot &s = rc_shots[shot];
  if (k == 3)
  {
    // A render of the scene as set up has been counted: count from here.
    if (renders == renders_at && ++n_wait < 30) return;
    n_wait = 0;
    s.fBefore.clear();
    for (const RcExpect &e : s.fExpect) s.fBefore.push_back(rc_count(e));
    renders_at = RnrCensus("", "renders");
    picks_at   = RnrCensus("", "picks");
    if (s.bPick)
    {
      gSystem->Exec(GForm("python3 -I %s > %s.log 2>&1 &", rc_helper.Data(), rc_helper.Data()));
      k = 4;
      return;
    }
    g_pupil->EmitRedrawRay();
    k = 5;
    return;
  }
  if (k == 4)
  {
    if (picks == picks_at && ++n_wait < 30) return;
    n_wait = 0;
    g_pupil->EmitRedrawRay();
    k = 5;
    return;
  }
  if (k == 5)
  {
    // The counts are published at the end of each render; those before and after are of whole renders.
    if (RnrCensus("", "renders") == renders_at && ++n_wait < 30) return;
    n_wait = 0;
    const ULong64_t r = RnrCensus("", "renders") - renders_at, p = RnrCensus("", "picks") - picks_at;
    failed += rc_check(s, r, p);
    k = 6;
  }
}

// pick false leaves out the shot with pick renders, which needs python3 with Xlib and XTEST on the display.
void rnr_census(bool pick = true)
{
  ASSERT_MACRO(sun_demos);
  Gled::AddCoreTask("rnr_census.C");
  rc_pick   = pick;
  rc_helper = GForm("%s/rnr_census_%d_pointer.py", gSystem->TempDirectory(), gSystem->GetPid());
  rc_write_helper();

  rc_scene = new Scene("RnrCensus");
  g_queen->CheckIn(rc_scene);
  g_queen->Add(rc_scene);
  g_scene = rc_scene;
  // Back faces culled: the pupil draws them as lines, and faces whose back faces would show fall back.
  ZGlLightModel *cull = rc_lens<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  rc_scene->SetRnrMod(cull);

  Lamp *sun = rc_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetPos(-50, -60, 80);
  rc_scene->Add(sun);
  rc_scene->GetGlobLamps()->Add(sun);
  rc_cam = rc_lens<ZNode>("Cam");
  rc_scene->Add(rc_cam);

  // Through Fabricate only. An empty list, the scene and the pupil's info draw nothing, and their draws are taken.
  ZNode *pure = rc_node(rc_scene, "Pure");
  rc_groups.push_back(pure);
  rc_sphere(pure, "Pure sphere", -1.5);
  rc_box(pure, "Pure box", 1.5, 1.4);
  pure->Add(rc_lens<ZList>("Empty list"));

  // Taken, falling back under an image in scope, declined by a box with a side of 0, a glass without Fabricate.
  ZImage *img = rc_lens<ZImage>("Checker");
  ZList  *images = rc_lens<ZList>("Images");
  g_queen->Add(images);
  images->Add(img);
  img->SetFile(GForm("%s/demos/Geom1/checker_8.png", gSystem->Getenv("GLEDSYS")));
  img->Load();
  ZNode *mixed = rc_node(rc_scene, "Mixed");
  mixed->SetPos(100, 0, 0);
  rc_groups.push_back(mixed);
  rc_sphere(mixed, "Mixed sphere", -4.5);
  rc_box(mixed, "Mixed box", -2, 1.4);
  rc_box(mixed, "Flat box", 0, 0);
  rc_tester(mixed, "Tester", 2);
  ZNode *scope = rc_node(mixed, "ImageScope", img);
  rc_sphere(scope, "Scoped sphere", 4.5);

  // Under a sorted blending: a sphere taken and listed for the transparent pass, and a button drawn the old way, in
  // place. The group's own empty draw is taken and lists nothing.
  ZGlBlending *sorted = rc_lens<ZGlBlending>("Sorted");
  sorted->SetBlendOp(ZRnrModBase::O_On);
  sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
  sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *blended = rc_node(rc_scene, "Blended", sorted);
  blended->SetPos(200, 0, 0);
  rc_groups.push_back(blended);
  rc_sphere(blended, "Glass sphere", -1.5, 0.5);
  rc_tester(blended, "Glass tester", 1.5);

  // The overlay, drawn in every render after the scene, and alone in a pick render.
  ZNode *overlay = rc_lens<ZNode>("Overlay");
  g_queen->Add(overlay);
  overlay->SetRnrMod(cull);
  rc_sphere(overlay, "Overlay sphere", 0);

  // Per render. ZNode draws: Cam, the three groups and the overlay, and ImageScope when Mixed is shown. The overlay's
  // sphere is taken in every render.
  const std::vector<RcExpect> pure_expect = {
    { "Sphere", "draws", 2 }, { "Sphere", "taken", 2 }, { "Sphere", "renderables", 2 }, { "Sphere", "old", 0 },
    { "Box", "draws", 1 }, { "Box", "taken", 1 }, { "Box", "renderables", 1 }, { "GLTesterOne", "draws", 0 },
    { "ZNode", "draws", 5 }, { "ZNode", "taken", 5 }, { "ZNode", "old", 0 }, { "ZNode", "emitting", 0 },
    { "Lamp", "draws", 1 }, { "Lamp", "taken", 1 }, { "Lamp", "renderables", 0 }, { "Lamp", "emitting", 0 },
    { "Scene", "draws", 1 }, { "Scene", "taken", 1 }, { "PupilInfo", "draws", 1 }, { "PupilInfo", "taken", 1 },
    { "ZList", "draws", 1 }, { "ZList", "taken", 1 }, { "", "without", 0 }, { "", "old", 0 },
    { "", "fallback", 0 }, { "", "declined", 0 }, { "", "off", 0 }, { "", "listed", 0 }, { "", "mixed", 0 },
    { "", "emitting", 0 }, { "", "prims", 0 }, { "", "other", 0 }, { "", "other-prims", 0 },
    { "", "pure", 1 }, { "", "items", 3 }, { "", "batches", 2 }
  };
  rc_shot("pure", [=]() { rc_show(pure, 0); }, pure_expect);
  rc_shot("mixed", [=]() { rc_show(mixed, 100); }, {
    { "Sphere", "draws", 3 }, { "Sphere", "taken", 2 }, { "Sphere", "renderables", 2 }, { "Sphere", "fallback", 1 },
    { "Sphere", "texture-in-scope", 1 }, { "Sphere", "old", 1 }, { "Sphere", "emitting", 1 }, { "Sphere", "prims", -1 },
    { "Box", "draws", 2 }, { "Box", "taken", 1 }, { "Box", "renderables", 1 }, { "Box", "declined", 1 },
    { "Box", "old", 1 },
    { "Box", "emitting", 1 },
    { "GLTesterOne", "draws", 1 }, { "GLTesterOne", "without", 1 }, { "GLTesterOne", "old", 1 },
    { "GLTesterOne", "emitting", 1 }, { "GLTesterOne", "transparent", 0 },
    { "ZNode", "draws", 6 }, { "ZNode", "taken", 6 }, { "ZNode", "emitting", 0 },
    { "", "fallback", 1 }, { "", "texture-in-scope", 1 }, { "", "declined", 1 }, { "", "emitting", 3 },
    { "", "mixed", 0 }, { "", "other", 0 }, { "", "pure", 0 }, { "", "items", 3 },
    { "", "batches", 2 }
  });
  rc_shot("transparent", [=]() { rc_show(blended, 200); }, {
    { "Sphere", "draws", 2 }, { "Sphere", "taken", 2 }, { "Sphere", "renderables", 2 }, { "Sphere", "old", 0 },
    { "GLTesterOne", "draws", 1 }, { "GLTesterOne", "without", 1 }, { "GLTesterOne", "old", 1 },
    { "GLTesterOne", "emitting", 1 }, { "GLTesterOne", "transparent", 0 }, { "Sphere", "transparent", 1 },
    { "ZNode", "draws", 5 }, { "ZNode", "transparent", 0 }, { "", "transparent", 1 }, { "", "emitting", 1 },
    { "", "fallback", 0 }, { "", "other", 0 },
    { "", "pure", 0 }, { "", "items", 2 }, { "", "batches", 2 }
  });
  // Pointer moves make pick renders of the overlay, which list its sphere for the ID pass: none may be counted.
  if (rc_pick) rc_shot("pick", [=]() { rc_show(pure, 0); }, pure_expect, true);

  eye();
  {
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetOverlay(overlay);
  }
  g_pupil->SetZFov(60);
  TTimer *t = new TTimer("rnr_census_tick()", 500, kTRUE);
  t->TurnOn();
}
