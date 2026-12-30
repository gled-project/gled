// Times n WSSeeds of m points each, drawn as the old tube and as strokes, renderables of the GL driver. Not a
// pass or fail test: it switches the way every secs seconds and the GL driver prints its mean render time.
// See test/README.md.
//   gled 'stroke_speed.C(100, 50)'                 nothing changes
//   gled 'stroke_speed.C(100, 50, 8, 12, 0, true)' one point of every seed moved at every tick
#include <Gled/GledNS.h>
#include <TStopwatch.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace gled;

// In GledCore's and Geom1's GL renderer libraries: the renderables switch of every GL driver and how many they
// drew; the old tubes the seeds' renderers built.
namespace gled { void UseRenderables(Bool_t on); ULong64_t RenderablesDrawn(); ULong64_t WSSeedTubesBuilt(); }

namespace
{
  int       st_n = 0, st_m = 0, st_tl = 0, st_pl = 0, st_tick = 0;
  bool      st_moving = false, st_renderables = false;
  ULong64_t st_drawn = 0, st_tubes = 0;
  TTimer   *st_mark_timer = 0;
  std::vector<std::vector<WSPoint*>> st_points;
  const int   st_n_phases = 4;
  const char *st_way_names[2] = { "the old tube", "strokes" };
}

// Moves one point of every seed, under its lock; the next one at the next tick.
void stroke_speed_move()
{
  const int k = st_tick % st_m;
  const Double_t dz = 0.3 * std::sin(0.37 * st_tick);
  for (auto &ps : st_points)
  {
    WSPoint *p = ps[k];
    GLensWriteHolder wlck(p);
    HTransD t = p->RefTrans();
    t.SetPos(t.ArrT()[0], t.ArrT()[1], dz);
    p->SetTrans(t);
  }
  ++st_tick;
}

// The counts at the start of a phase, taken once the render that was running at the switch has ended.
void stroke_speed_mark()
{
  UseRenderables(st_renderables);
  st_drawn = RenderablesDrawn();
  st_tubes = WSSeedTubesBuilt();
}

void stroke_speed_tick()
{
  static int k = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase((ZNode*) g_scene->FindLensByPath("Cam"));
    g_pupil->EmitCameraHomeRay();
    st_mark_timer = new TTimer("stroke_speed_mark()", 500, kTRUE);
  }
  st_renderables = k % 2 == 1;
  UseRenderables(st_renderables);
  const ULong64_t d = RenderablesDrawn(), t = WSSeedTubesBuilt();
  if (k > 0)
    printf("stroke_speed: in the phase before, from 0.5 s after its start: renderables drawn %llu, old tubes "
           "built %llu\n", (unsigned long long) (d - st_drawn), (unsigned long long) (t - st_tubes));
  st_drawn = d;
  st_tubes = t;
  st_mark_timer->Start(500, kTRUE);
  if (k < st_n_phases)
  {
    printf("stroke_speed: %d seeds of %d points, steps %d by %d, %s, from here drawn as %s\n", st_n, st_m, st_tl,
           st_pl, st_moving ? "a point of each moved at every tick" : "nothing changing", st_way_names[k % 2]);
  }
  else
  {
    printf("stroke_speed: done; compare the 'GLRnrDriver stats' means of the phases.\n");
    // The test's core task ends here; --auto-exit then exits.
    Gled::CoreTaskFinished("stroke_speed.C");
  }
  ++k;
}

// secs is the time per phase, 0 for 10. The phases are the old tube, strokes, the old tube, strokes.
void stroke_speed(int n = 100, int m = 50, int tl = 8, int pl = 12, int secs = 0, bool moving = false)
{
  ASSERT_MACRO(sun_demos, std::max(256 * 1024, n * (m + 1) + 1024));
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("stroke_speed.C");
  if ( ! gSystem->Getenv("GLED_RNR_STATS"))      gSystem->Setenv("GLED_RNR_STATS", "50");
  if ( ! gSystem->Getenv("__GL_SYNC_TO_VBLANK")) gSystem->Setenv("__GL_SYNC_TO_VBLANK", "0");
  if (secs <= 0) secs = 10;
  st_n = n; st_m = m; st_tl = tl; st_pl = pl; st_moving = moving;
  TStopwatch build_time;

  Scene *sc = new Scene("StrokeSpeed");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *lamp = new Lamp("Lamp");
  lamp->SetDiffuse(0.8, 0.8, 0.8);
  lamp->SetPos(0, 0, 40);
  g_queen->CheckIn(lamp);
  sc->Add(lamp);
  sc->GetGlobLamps()->Add(lamp);

  ZNode *top = new ZNode("Top");
  g_queen->CheckIn(top);
  sc->Add(top);

  // Waves along x, one unit apart in y, centred on the origin.
  const Double_t len = 0.5 * m, w = 0.15;
  for (int i = 0; i < n; ++i)
  {
    WSSeed *s = new WSSeed(GForm("S%d", i));
    s->SetFat(true);
    s->SetTLevel(tl);
    s->SetPLevel(pl);
    s->SetColor(0.5 + 0.5 * i / n, 0.6, 0.9 - 0.5 * i / n);
    s->SetRnrElements(false);
    g_queen->CheckIn(s);
    top->Add(s);
    std::vector<WSPoint*> ps;
    const Double_t y0 = i - 0.5 * (n - 1);
    for (int j = 0; j < m; ++j)
    {
      const Double_t x = -0.5 * len + len * j / (m - 1), ph = 1.1 * x + 0.3 * i;
      HTransD t;
      HVectorD dir(1, 0.3 * 1.1 * std::cos(ph), 0);
      dir.Normalize();
      t.SetBaseVec(1, dir);
      t.SetBaseVec(2, HVectorD(0, 0, 1).Cross(dir));
      t.SetBaseVec(3, HVectorD(0, 0, 1));
      t.SetPos(x, y0 + 0.3 * std::sin(ph), 0);
      WSPoint *p = new WSPoint(GForm("S%d P%d", i, j));
      p->SetTrans(t);
      p->SetW(w);
      g_queen->CheckIn(p);
      s->Add(p);
      ps.push_back(p);
    }
    st_points.push_back(ps);
  }

  ZNode *cam = new ZNode("Cam");
  g_queen->CheckIn(cam);
  sc->Add(cam);
  const float dist = 0.6 * std::max<double>(len, n);
  cam->SetPos(0, -dist, dist);
  cam->SetRotByDegrees(90, -45, 0);

  // A slow turn of the seeds keeps the pupil rendering; it changes no seed.
  Eventor *etor = new Eventor("Dynamo");
  etor->SetBeatsToDo(-1);
  etor->SetInterBeatMS(1);
  etor->SetStampInterval(1);
  g_queen->CheckIn(etor);
  sc->Add(etor);
  Mover *mv = new Mover("Turner");
  mv->SetNode(top); mv->SetRi(1); mv->SetRj(2); mv->SetRa(0.002);
  g_queen->CheckIn(mv);
  etor->Add(mv);

  printf("stroke_speed: built %d seeds of %d points in %.1f s\n", n, m, build_time.RealTime());

  eye();
  g_pupil->SetFarClip(std::max(100.0f, 4.0f * dist));
  etor->Start();

  if (moving)
  {
    TTimer *mt = new TTimer("stroke_speed_move()", 10, kTRUE);
    mt->TurnOn();
  }
  TTimer *t = new TTimer("stroke_speed_tick()", 1000 * secs, kTRUE);
  t->TurnOn();
  stroke_speed_tick();
}
