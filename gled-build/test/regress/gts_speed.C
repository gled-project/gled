// Draws copies of a GTSurf sphere the old way and as renderables (GLED_RNR_RENDERABLES) in turn, four phases of secs
// seconds, while the GL driver prints its mean render time and the renderable binds per render. Not a pass or fail
// test; GLED_RNR_STATS has to be set when gled starts. See test/README.md.
//   GLED_RNR_STATS=50 gled --noprompt --auto-exit 'gts_speed.C(10, 5, 9)'
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <cmath>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver and how many they drew.
namespace gled { void UseRenderables(Bool_t on); ULong64_t RenderablesDrawn(); }

namespace
{
  int         gts_k = 0, gts_secs = 10;
  bool        gts_renderables = false;
  ULong64_t   gts_drawn = 0;
  TTimer     *gts_mark_timer = 0;
  const int   gts_n_phases = 4;
  const char *gts_way_names[2] = { "the old way", "renderables" };
}

// The count at the start of a phase, taken once the render that was running at the switch has ended.
void gts_speed_mark()
{
  UseRenderables(gts_renderables);
  gts_drawn = RenderablesDrawn();
}

void gts_speed_tick()
{
  gts_renderables = gts_k % 2 == 1;
  UseRenderables(gts_renderables);
  const ULong64_t d = RenderablesDrawn();
  if (gts_k > 0)
    printf("gts_speed: in the phase before, from 0.5 s after its start: renderables drawn %llu\n",
           (unsigned long long) (d - gts_drawn));
  gts_drawn = d;
  gts_mark_timer->Start(500, kTRUE);
  if (gts_k < gts_n_phases)
  {
    printf("gts_speed: from here drawn as %s for %d s\n", gts_way_names[gts_k % 2], gts_secs);
  }
  else
  {
    printf("gts_speed: done; compare the 'GLRnrDriver stats' means of the phases.\n");
    Gled::CoreTaskFinished("gts_speed.C");
  }
  ++gts_k;
}

// order: of the spheres, 20 * 4^order triangles each; copies: that many spheres, in a square, lit and filled;
// points: their vertices drawn too, three pixels wide.
void gts_speed(int secs = 10, int order = 5, int copies = 9, bool points = false)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("GledGTS");
  if ( ! gSystem->Getenv("GLED_RNR_STATS"))
    printf("gts_speed: GLED_RNR_STATS is not set, so the driver prints no render times.\n");
  Gled::AddCoreTask("gts_speed.C");
  gts_secs = secs > 0 ? secs : 10;
  copies   = copies > 0 ? copies : 1;

  Scene *sc = new Scene("GtsSpeed");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *lamp = new Lamp("Lamp");
  g_queen->CheckIn(lamp);
  lamp->SetDrawLamp(false);
  lamp->SetPos(0, -12, 12);
  lamp->SetAmbient(0.3, 0.3, 0.3);
  sc->Add(lamp);
  sc->GetGlobLamps()->Add(lamp);

  ZRnrModList *mods = new ZRnrModList("Surface mods");
  g_queen->CheckIn(mods);
  ZGlLightModel *lm = new ZGlLightModel("Light model");
  g_queen->CheckIn(lm);
  lm->SetFrontMode(GL_FILL);
  lm->SetBackMode(GL_FILL);
  lm->SetFaceCullOp(ZRnrModBase::O_On);
  ZGlBlending *bl = new ZGlBlending("Points");
  g_queen->CheckIn(bl);
  bl->SetAntiAliasOp(ZRnrModBase::O_On);
  bl->SetPointSize(3);
  mods->Add(lm);
  mods->Add(bl);

  // A holder turned slowly to keep the pupil rendering.
  ZNode *top = new ZNode("Surfaces");
  g_queen->CheckIn(top);
  top->SetRnrMod(mods);
  top->SetModSelf(false);
  top->SetModElements(true);
  sc->Add(top);
  const int   side = (int) std::ceil(std::sqrt((double) copies));
  const float step = 2.5;
  for (int i = 0; i < copies; ++i)
  {
    GTSurf *s = new GTSurf(GForm("Sphere %d", i));
    g_queen->CheckIn(s);
    s->SetPos(step * (i % side - 0.5 * (side - 1)), step * (i / side - 0.5 * (side - 1)), 0);
    s->SetColor(0.5 + 0.5 * (i % 3) / 2, 0.8, 0.3 + 0.2 * (i % 4));
    s->SetRnrPoints(points);
    s->GenerateSphere(order);
    top->Add(s);
  }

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
  const float dist = 3 + step * side;
  cam->SetPos(0, -dist, 0.6 * dist);
  cam->SetRotByDegrees(90, -30, 0);

  eye();
  g_pupil->SetCameraBase(cam);
  g_pupil->EmitCameraHomeRay();
  g_pupil->SetFarClip(10 * dist);
  etor->Start();

  gts_mark_timer = new TTimer("gts_speed_mark()", 500, kTRUE);
  TTimer *t = new TTimer("gts_speed_tick()", 1000 * gts_secs, kTRUE);
  t->TurnOn();
  gts_speed_tick();
}
