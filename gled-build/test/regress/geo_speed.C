// Draws copies of simple_geo.root's ZGeoNodes the old way and as renderables (GLED_RNR_RENDERABLES) in turn, four
// phases of secs seconds, while the GL driver prints its mean render time and the renderable binds per render. Not a
// pass or fail test; GLED_RNR_STATS has to be set when gled starts. See test/README.md.
//   GLED_RNR_STATS=50 gled --noprompt --auto-exit 'geo_speed.C(10, false, 4)'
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
  int         gs_k = 0, gs_secs = 10;
  bool        gs_renderables = false;
  ULong64_t   gs_drawn = 0;
  TTimer     *gs_mark_timer = 0;
  const int   gs_n_phases = 4;
  const char *gs_way_names[2] = { "the old way", "renderables" };
}

// The count at the start of a phase, taken once the render that was running at the switch has ended.
void geo_speed_mark()
{
  UseRenderables(gs_renderables);
  gs_drawn = RenderablesDrawn();
}

void geo_speed_tick()
{
  gs_renderables = gs_k % 2 == 1;
  UseRenderables(gs_renderables);
  const ULong64_t d = RenderablesDrawn();
  if (gs_k > 0)
    printf("geo_speed: in the phase before, from 0.5 s after its start: renderables drawn %llu\n",
           (unsigned long long) (d - gs_drawn));
  gs_drawn = d;
  gs_mark_timer->Start(500, kTRUE);
  if (gs_k < gs_n_phases)
  {
    printf("geo_speed: from here drawn as %s for %d s\n", gs_way_names[gs_k % 2], gs_secs);
  }
  else
  {
    printf("geo_speed: done; compare the 'GLRnrDriver stats' means of the phases.\n");
    Gled::CoreTaskFinished("geo_speed.C");
  }
  ++gs_k;
}

// filled: lit, filled and back faces culled; otherwise unlit lines, as alice_simple.C draws. copies: the geometry
// imported that many times, in a square.
void geo_speed(int secs = 10, bool filled = false, int copies = 1)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("RootGeo");
  if ( ! gSystem->Getenv("GLED_RNR_STATS"))
    printf("geo_speed: GLED_RNR_STATS is not set, so the driver prints no render times.\n");
  Gled::AddCoreTask("geo_speed.C");
  gs_secs = secs > 0 ? secs : 10;
  copies  = copies > 0 ? copies : 1;

  TGeoManager::Import(GForm("%s/demos/RootGeo/simple_geo.root", gSystem->Getenv("GLEDSYS")));

  Scene *sc = new Scene("GeoSpeed");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  sc->SetUseOM(true);
  g_scene = sc;

  Lamp *lamp = new Lamp("Lamp");
  g_queen->CheckIn(lamp);
  lamp->SetDrawLamp(false);
  lamp->SetPos(0, 12, 12);
  lamp->SetAmbient(0.3, 0.3, 0.3);
  sc->Add(lamp);
  sc->GetGlobLamps()->Add(lamp);

  ZGlLightModel *lm = new ZGlLightModel("Light model");
  g_queen->CheckIn(lm);
  lm->SetLightModelOp(filled ? ZRnrModBase::O_On : ZRnrModBase::O_Off);
  lm->SetShadeModelOp(ZRnrModBase::O_On);
  lm->SetFrontMode(filled ? GL_FILL : GL_LINE);
  lm->SetBackMode(filled ? GL_FILL : GL_LINE);
  lm->SetFaceCullOp(filled ? ZRnrModBase::O_On : ZRnrModBase::O_Off);

  // A holder that uses OM, so that the OM of the geometry under it scales it, turned slowly to keep the pupil
  // rendering.
  ZNode *top = new ZNode("Geometries");
  g_queen->CheckIn(top);
  top->SetUseOM(true);
  top->SetRnrMod(lm);
  sc->Add(top);
  const int   side = (int) std::ceil(std::sqrt((double) copies));
  const float step = 22;
  for (int i = 0; i < copies; ++i)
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
  const float dist = 14 + step * side;
  cam->SetPos(0, -dist, 0.6 * dist);
  cam->SetRotByDegrees(90, -30, 0);

  eye();
  g_pupil->SetCameraBase(cam);
  g_pupil->EmitCameraHomeRay();
  g_pupil->SetFarClip(10 * dist);
  etor->Start();

  gs_mark_timer = new TTimer("geo_speed_mark()", 500, kTRUE);
  TTimer *t = new TTimer("geo_speed_tick()", 1000 * gs_secs, kTRUE);
  t->TurnOn();
  geo_speed_tick();
}
