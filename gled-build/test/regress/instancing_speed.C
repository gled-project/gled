// Draws a scene the old way, as renderables without instancing and as renderables with instancing
// (GLED_RNR_RENDERABLES, GLED_RNR_INSTANCING) in turn, six phases of secs seconds, while the GL driver prints its mean
// render time and the binds and instanced draws per render. Not a pass or fail test; GLED_RNR_STATS has to be set when
// gled starts. See test/README.md.
//   GLED_RNR_STATS=50 gled --noprompt --auto-exit --pupil-only 'instancing_speed.C(10, "boxes", 10000)'
//   GLED_RNR_STATS=20 gled --noprompt --auto-exit --pupil-only 'instancing_speed.C(10, "cylinders", 5000)'
//   GLED_RNR_STATS=10 gled --noprompt --auto-exit --pupil-only tringula.C 'instancing_speed.C(20)'
//   GLED_RNR_STATS=5 gled --noprompt --auto-exit --pupil-only 'instancing_speed.C(20, "clouds", 3000)'
//   GLED_RNR_STATS=5 gled --noprompt --auto-exit --pupil-only 'instancing_speed.C(20, "boards", 3000)'
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <cmath>

using namespace gled;

// In GledCore's GL renderer library: the renderables and instancing switches of every GL driver and how many
// renderables and instanced draws they made.
namespace gled
{
  void      UseRenderables(Bool_t on);
  ULong64_t RenderablesDrawn();
  void      UseInstancing(Bool_t on);
  ULong64_t InstancedDrawn();
}

namespace
{
  int         rs_k = 0, rs_secs = 10;
  ULong64_t   rs_drawn = 0, rs_instanced = 0;
  TTimer     *rs_mark_timer = 0;
  const int   rs_n_phases = 6;
  const char *rs_way_names[3] = { "the old way", "renderables without instancing", "renderables with instancing" };

  bool rs_renderables_on(int k) { return k % 3 > 0; }
  bool rs_instancing_on(int k) { return k % 3 == 2; }

  // A holder turned slowly, which keeps the pupil rendering, and a camera looking down on it from side units away.
  ZNode* rs_holder(Scene* sc, float side, ZGlass* mod = 0)
  {
    ZNode *top = new ZNode("Holder");
    g_queen->CheckIn(top);
    sc->Add(top);
    if (mod) top->SetRnrMod(mod);

    Eventor *etor = new Eventor("Dynamo");
    etor->SetBeatsToDo(-1);
    etor->SetInterBeatMS(1);
    etor->SetStampInterval(1);
    g_queen->CheckIn(etor);
    sc->Add(etor);
    Mover *mv = new Mover("Turner");
    mv->SetNode(top);
    mv->SetRi(1);
    mv->SetRj(2);
    mv->SetRa(0.002);
    g_queen->CheckIn(mv);
    etor->Add(mv);

    ZNode *cam = new ZNode("Cam");
    g_queen->CheckIn(cam);
    sc->Add(cam);
    cam->SetPos(0, -side, side);
    cam->SetRotByDegrees(90, -45, 0);

    eye();
    g_pupil->SetCameraBase(cam);
    g_pupil->EmitCameraHomeRay();
    g_pupil->SetFarClip(10 * side);
    etor->Start();
    return top;
  }

  Scene* rs_scene()
  {
    Scene *sc = new Scene("InstancingSpeed");
    g_queen->CheckIn(sc);
    g_queen->Add(sc);
    g_scene = sc;
    Lamp *lamp = new Lamp("Lamp");
    g_queen->CheckIn(lamp);
    lamp->SetDrawLamp(false);
    lamp->SetLampScale(0);
    lamp->SetDiffuse(0.8, 0.8, 0.8);
    lamp->SetPos(-200, -300, 400);
    sc->Add(lamp);
    sc->GetGlobLamps()->Add(lamp);
    return sc;
  }

  // n boxes as coaster.C's track has them: ties of one size and colour, and pillars of one colour with a height each,
  // under two nodes, in a square.
  void rs_boxes(int n)
  {
    Scene *sc   = rs_scene();
    const int   side = (int) std::ceil(std::sqrt((double) n));
    const float off  = 0.5f * (side - 1);
    ZNode *top = rs_holder(sc, 1.1f * side);
    ZNode *ties = new ZNode("Ties"), *pillars = new ZNode("Pillars");
    g_queen->CheckIn(ties);
    g_queen->CheckIn(pillars);
    top->Add(ties);
    top->Add(pillars);
    for (int i = 0; i < n; ++i)
    {
      const float x = i % side - off, y = i / side - off;
      Box *b = new Box(GForm("B%d", i));
      if (i % 5 == 0)
      {
        const float h = 0.9f + 0.4f * std::sin(0.3f * x) * std::cos(0.2f * y);
        b->SetABC(0.2, 0.2, h);
        b->SetColor(0.85, 0.85, 0.8);
        b->SetPos(x, y, 0.5f * h);
        g_queen->CheckIn(b);
        pillars->Add(b);
      }
      else
      {
        b->SetABC(0.15, 0.7, 0.06);
        b->SetColor(0.3, 0.3, 0.35);
        b->SetPos(x, y, 1);
        b->SetRotByDegrees(10 * x, 0, 5 * y);
        g_queen->CheckIn(b);
        ties->Add(b);
      }
    }
    printf("instancing_speed: %d boxes, ties and pillars\n", n);
  }

  // n cylinders of three shapes in turn, a plain one, a cone and a hollow one, at 12 slices, in a square, under one
  // node; the old way draws them from display lists.
  void rs_cylinders(int n)
  {
    Scene *sc   = rs_scene();
    const int   side = (int) std::ceil(std::sqrt((double) n));
    const float off  = 0.5f * (side - 1);
    ZNode *top = rs_holder(sc, 1.1f * side);
    for (int i = 0; i < n; ++i)
    {
      const float x = i % side - off, y = i / side - off;
      Cylinder *c = new Cylinder(GForm("C%d", i));
      c->SetHeight(0.8);
      c->SetROutBase(0.35);
      c->SetROutTop(i % 3 == 1 ? 0.15 : 0.35);
      if (i % 3 == 2) { c->SetRInBase(0.2); c->SetRInTop(0.2); }
      c->SetLodPhi(12);
      c->SetColor(0.5 + 0.5 * x / side, 0.6, 0.5 - 0.5 * y / side, 1);
      c->SetPos(x, y, 0);
      g_queen->CheckIn(c);
      top->Add(c);
    }
    printf("instancing_speed: %d cylinders of three shapes\n", n);
  }

  // n spheres at LOD 8 in a square, under one node.
  void rs_spheres(int n)
  {
    Scene *sc   = rs_scene();
    const int   side = (int) std::ceil(std::sqrt((double) n));
    const float off  = 0.5f * (side - 1);
    ZNode *top = rs_holder(sc, 0.9f * side);
    for (int i = 0; i < n; ++i)
    {
      const float x = i % side - off, y = i / side - off;
      Sphere *s = new Sphere(GForm("S%d", i));
      s->SetRadius(0.4);
      s->SetLOD(8);
      s->SetColor(0.5 + 0.5 * x / side, 0.6, 0.5 - 0.5 * y / side, 1);
      s->SetPos(x, y, 0);
      g_queen->CheckIn(s);
      top->Add(s);
    }
    printf("instancing_speed: %d spheres at LOD 8\n", n);
  }

  // n copies of simple_geo.root, filled, in a square, as geo_speed.C draws them.
  void rs_geo(int n)
  {
    Gled::theOne->AssertLibSet("RootGeo");
    TGeoManager::Import(GForm("%s/demos/RootGeo/simple_geo.root", gSystem->Getenv("GLEDSYS")));
    Scene *sc = rs_scene();
    sc->SetUseOM(true);
    ZGlLightModel *lm = new ZGlLightModel("Light model");
    g_queen->CheckIn(lm);
    lm->SetLightModelOp(ZRnrModBase::O_On);
    lm->SetFaceCullOp(ZRnrModBase::O_On);
    const int   side = (int) std::ceil(std::sqrt((double) n));
    const float step = 22;
    ZNode *top = rs_holder(sc, 14 + step * side, lm);
    top->SetUseOM(true);
    for (int i = 0; i < n; ++i)
    {
      ZGeoNode *g = new ZGeoNode(GForm("Geometry %d", i));
      g_queen->CheckIn(g);
      g->SetTNode(gGeoManager->GetTopNode());
      g->SetOM(-2);
      g->SetUseOM(true);
      g->SetPos(step * (i % side - 0.5 * (side - 1)), step * (i / side - 0.5 * (side - 1)), 0);
      top->Add(g);
      g->SetRnrSelf(false);
      g->ImportNodesRec(3);
    }
    printf("instancing_speed: %d copies of simple_geo.root, filled\n", n);
  }

  // n puffs of coaster.C's three kinds under its mods, a kind a layer: a quarter cumuli, a quarter altocumuli, half
  // cirri. All are drawn in the transparent pass, and the turning holder changes their sorted order.
  void rs_clouds(int n)
  {
    Gled::theOne->AssertLibSet("Geom1");
    Scene *sc = rs_scene();
    auto light_model = [](const char* name, bool lit)
    {
      ZGlLightModel *lm = new ZGlLightModel(name);
      g_queen->CheckIn(lm);
      lm->SetLightModelOp(lit ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
      if (lit) lm->SetLiMoTwoSide(true);
      lm->SetShadeModelOp(ZRnrModBase::O_On);
      lm->SetFaceCullOp(ZRnrModBase::O_Off);
      return lm;
    };
    auto blending = [](const char* name, bool depth_writes)
    {
      ZGlBlending *b = new ZGlBlending(name);
      g_queen->CheckIn(b);
      b->SetBlendOp(ZRnrModBase::O_On);
      b->SetRnrAlgo(ZGlBlending::RA_Sorted);
      b->SetDepthMaskOp(depth_writes ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
      return b;
    };
    ZGlLightModel *lm[3] = { light_model("CumulusLightModel", true), light_model("CloudLightModel", true),
                             light_model("SkyLightModel", false) };
    lm[0]->SetLiMoAmbient(0.55, 0.55, 0.6);
    ZGlBlending *bl[3] = { blending("CumulusBlend", true), blending("SkyBlending", false), 0 };
    bl[2] = bl[1];
    const char   *names[3] = { "Cumuli", "Altocumuli", "Cirri" };
    const ZColor  cols[3]  = { ZColor(1, 1, 1), ZColor(0.97, 0.97, 1, 0.85), ZColor(1, 1, 1, 0.16) };
    const float   side     = 1.5f * std::sqrt((float) n);
    ZNode *top = rs_holder(sc, side);
    ZNode *dirs[3];
    for (int k = 0; k < 3; ++k)
    {
      dirs[k] = new ZNode(names[k]);
      g_queen->CheckIn(dirs[k]);
      top->Add(dirs[k]);
      dirs[k]->MakeRnrModList(lm[k]);
      dirs[k]->MakeRnrModList(bl[k]);
    }
    for (int i = 0; i < n; ++i)
    {
      const int   k = i % 4 < 2 ? i % 4 : 2;
      const float x = side * (0.5f * std::sin(1.7f * i) + 0.3f * std::sin(0.31f * i));
      const float y = side * (0.5f * std::cos(1.3f * i) + 0.3f * std::cos(0.23f * i));
      SMorph *p = new SMorph(GForm("Puff %d", i));
      p->SetPos(x, y, 1 + 2 * k + 0.3f * std::sin(2.9f * i));
      p->RotateLF(1, 2, 0.5f * i);
      if (k == 2)
        p->SetScales(2.5, 0.7, 0.15);
      else if (k == 1)
        p->SetScales(1.2, 1, 0.35);
      else
        p->SetScales(1, 1, 0.8);
      p->SetTLevel(k == 2 ? 6 : 8);
      p->SetPLevel(k == 2 ? 8 : 12);
      p->SetColor(cols[k].r(), cols[k].g(), cols[k].b(), cols[k].a());
      g_queen->CheckIn(p);
      dirs[k]->Add(p);
    }
    printf("instancing_speed: %d puffs, coaster's three kinds\n", n);
  }
}

namespace
{
  // n boards of one shape, divided in two by two, textured by two images in turn by MODULATE, in a square.
  void rs_boards(int n)
  {
    Gled::theOne->AssertLibSet("Geom1");
    Scene *sc = rs_scene();
    const TString demos = GForm("%s/demos/Geom1", gSystem->Getenv("GLEDSYS"));
    const char *files[2] = { "gledlogo.png", "checker_4.png" };
    ZImage *im[2];
    for (int i = 0; i < 2; ++i)
    {
      im[i] = new ZImage(GForm("Image %d", i));
      g_queen->CheckIn(im[i]);
      im[i]->SetFile(demos + "/" + files[i]);
      im[i]->SetEnvMode(GL_MODULATE);
      im[i]->SetMagFilter(GL_LINEAR);
      im[i]->SetMinFilter(GL_LINEAR_MIPMAP_LINEAR);
      im[i]->Load();
    }
    const int   side_n = (int) std::ceil(std::sqrt((float) n));
    const float side   = 1.6f * side_n;
    ZNode *top = rs_holder(sc, side);
    for (int i = 0; i < n; ++i)
    {
      Board *b = new Board(GForm("Board %d", i));
      b->SetULen(1.2);
      b->SetVLen(1.2);
      b->SetUDivs(1);
      b->SetVDivs(1);
      b->SetColor(0.9, 0.85 + 0.1 * (i % 2), 0.8);
      b->SetPos(1.6f * (i % side_n) - 0.5f * side, 1.6f * (i / side_n) - 0.5f * side, 0);
      b->SetRotByDegrees(0, 0, 20 * std::sin(0.7f * i));
      b->SetTexture(im[i % 2]);
      g_queen->CheckIn(b);
      top->Add(b);
    }
    printf("instancing_speed: %d boards of one shape, two images in turn\n", n);
  }
}

// The counts at the start of a phase, taken once the render that was running at the switch has ended.
void instancing_speed_mark()
{
  UseRenderables(rs_renderables_on(rs_k - 1));
  rs_drawn = RenderablesDrawn();
  UseInstancing(rs_instancing_on(rs_k - 1));
  rs_instanced  = InstancedDrawn();
}

void instancing_speed_tick()
{
  UseInstancing(rs_instancing_on(rs_k));
  UseRenderables(rs_renderables_on(rs_k));
  const ULong64_t d = RenderablesDrawn(), r = InstancedDrawn();
  if (rs_k > 0)
    printf("instancing_speed: in the phase before, from 0.5 s after its start: renderables drawn %llu, instanced draws "
           "%llu\n",
           (unsigned long long) (d - rs_drawn), (unsigned long long) (r - rs_instanced));
  rs_drawn     = d;
  rs_instanced = r;
  if (rs_k < rs_n_phases)
  {
    rs_mark_timer->Start(500, kTRUE);
    printf("instancing_speed: from here drawn as %s for %d s\n", rs_way_names[rs_k % 3], rs_secs);
  }
  else
  {
    printf("instancing_speed: done; compare the 'GLRnrDriver stats' means of the phases.\n");
    Gled::CoreTaskFinished("instancing_speed.C");
  }
  ++rs_k;
}

// scene: "boxes", "cylinders", "spheres", "geo", "clouds" or "boards", n of them; empty for the scene of a macro run
// before this one.
void instancing_speed(int secs = 10, const char* scene = "", int n = 0)
{
  ASSERT_MACRO(sun_demos);
  if ( ! gSystem->Getenv("GLED_RNR_STATS"))
    printf("instancing_speed: GLED_RNR_STATS is not set, so the driver prints no render times.\n");
  Gled::AddCoreTask("instancing_speed.C");
  rs_secs = secs > 0 ? secs : 10;
  const TString s(scene ? scene : "");
  if (s == "boxes")
    rs_boxes(n > 0 ? n : 10000);
  else if (s == "cylinders")
    rs_cylinders(n > 0 ? n : 5000);
  else if (s == "spheres")
    rs_spheres(n > 0 ? n : 5000);
  else if (s == "geo")
    rs_geo(n > 0 ? n : 4);
  else if (s == "clouds")
    rs_clouds(n > 0 ? n : 3000);
  else if (s == "boards")
    rs_boards(n > 0 ? n : 3000);
  else if ( ! s.IsNull())
    printf("instancing_speed: no scene '%s'; switching the scene already made.\n", s.Data());

  rs_mark_timer = new TTimer("instancing_speed_mark()", 500, kTRUE);
  TTimer *t = new TTimer("instancing_speed_tick()", 1000 * rs_secs, kTRUE);
  t->TurnOn();
  instancing_speed_tick();
}
