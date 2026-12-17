// Times n spheres drawn in the six ways of Tmp1's provisional ShaderRnrMod and as renderables of the GL driver.
// Not a pass or fail test: it switches the way every secs seconds and the GL driver prints its mean render
// time. See test/README.md.
//   gled 'shader_rnr_speed.C(500, 20)'     many small draws: the cost per draw
//   gled 'shader_rnr_speed.C(20, 100)'     few heavy draws: the cost of the vertices
//   gled 'shader_rnr_speed.C(32768, 20)'   a cube of 32 on a side: the cost per lens
//   gled 'shader_rnr_speed.C(500, 20, 0, true)'   the camera turned away: no sphere is rasterised
#include <Gled/GledNS.h>
#include <gl_defines.h>
#include <TStopwatch.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver, and how many they drew.
namespace gled { void UseRenderables(Bool_t on); }

namespace
{
  ShaderRnrMod *ss_mod  = 0;
  int           ss_n    = 0, ss_lod = 0;
  bool          ss_away = false;
  const int     ss_n_paths = 7;
  const char   *ss_path_names[ss_n_paths] = { "gluSphere", "fixed function from buffers", "shader",
                                              "shader, state taken once per render", "shader, state compiled in",
                                              "shader, state compiled in, kept bound",
                                              "renderables of the GL driver" };

  // The resident memory of the process in MB, from /proc; 0 where there is none.
  double ss_rss_mb()
  {
    FILE  *f  = fopen("/proc/self/status", "r");
    double kb = 0;
    if ( ! f) return 0;
    char line[256];
    while (fgets(line, sizeof(line), f))
      if (sscanf(line, "VmRSS: %lf", &kb) == 1) break;
    fclose(f);
    return kb / 1024;
  }
}

void shader_rnr_speed_tick()
{
  static int k = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase((ZNode*) g_scene->FindLensByPath("Cam"));
    g_pupil->EmitCameraHomeRay();
  }
  if (k < ss_n_paths)
  {
    // The last way is the glass's gluSphere with the driver's renderables on, which come first.
    const bool renderables = k == ss_n_paths - 1;
    ss_mod->SetPath(renderables ? ShaderRnrMod::P_Off : (ShaderRnrMod::Path_e) k);
    UseRenderables(renderables);
    printf("shader_rnr_speed: %d spheres at LOD %d, camera %s, resident %.0f MB, from here drawn by: %s\n",
           ss_n, ss_lod, ss_away ? "away" : "in view", ss_rss_mb(), ss_path_names[k]);
  }
  else if (k == ss_n_paths)
  {
    printf("shader_rnr_speed: done; compare the 'GLRnrDriver stats' means of the seven parts.\n");
    // The test's core task ends here; --auto-exit then exits.
    Gled::CoreTaskFinished("shader_rnr_speed.C");
  }
  ++k;
}

// secs is the time per path, 0 for 8 s and one more per thousand spheres. With away the camera looks away
// from the spheres: Sphere has no cull box, so they are walked, drawn and clipped, but not rasterised.
void shader_rnr_speed(int n = 500, int lod = 20, int secs = 0, bool away = false)
{
  // The demo queen holds 256 k lenses, unless the spheres need more.
  ASSERT_MACRO(sun_demos, std::max(256 * 1024, n + 1024));
  Gled::theOne->AssertLibSet("Tmp1");
  Gled::AddCoreTask("shader_rnr_speed.C");
  // The driver reads these when the pupil is made; a value set by the user is kept. A render of many
  // thousand spheres can take seconds, so the stats come every 10 renders.
  if ( ! gSystem->Getenv("GLED_RNR_STATS"))      gSystem->Setenv("GLED_RNR_STATS", n >= 5000 ? "10" : "100");
  if ( ! gSystem->Getenv("__GL_SYNC_TO_VBLANK")) gSystem->Setenv("__GL_SYNC_TO_VBLANK", "0");
  if (secs <= 0) secs = 8 + n / 1000;
  ss_n = n; ss_lod = lod; ss_away = away;
  const double rss_before = ss_rss_mb();
  TStopwatch   build_time;

  Scene *sc = new Scene("ShaderRnrSpeed");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *lamp = new Lamp("Lamp");
  lamp->SetDiffuse(0.8, 0.8, 0.8);
  lamp->SetPos(0, 0, 40);
  g_queen->CheckIn(lamp);
  sc->Add(lamp);
  sc->GetGlobLamps()->Add(lamp);

  ss_mod = new ShaderRnrMod("ShaderRnrMod");
  g_queen->CheckIn(ss_mod);
  ZNode *top = new ZNode("Top");
  g_queen->CheckIn(top);
  sc->Add(top);
  top->SetRnrMod(ss_mod);
  top->SetModSelf(false);
  top->SetModElements(true);

  // A cube when n is one of at least 10 on a side, otherwise a square; one unit apart, centred on the origin.
  const int   cube = (int) std::lround(std::cbrt((double) n));
  const bool  cubic = cube >= 10 && (long) cube * cube * cube == n;
  const int   side = cubic ? cube : (int) std::ceil(std::sqrt((double) n));
  const float off  = 0.5f * (side - 1);
  for (int i = 0; i < n; ++i)
  {
    const float x = i % side - off, y = (i / side) % side - off, z = cubic ? i / (side * side) - off : 0;
    Sphere *s = new Sphere(GForm("S%d", i));
    s->SetRadius(0.4);
    s->SetLOD(lod);
    s->SetColor(0.5 + 0.5 * x / side, 0.6, 0.5 - 0.5 * y / side, 1);
    s->SetPos(x, y, z);
    g_queen->CheckIn(s);
    top->Add(s);
  }

  ZNode *cam = new ZNode("Cam");
  g_queen->CheckIn(cam);
  sc->Add(cam);
  const float dist = (cubic ? 1.1 : 0.9) * side;
  cam->SetPos(0, -dist, dist);
  if (away)
    cam->SetRotByDegrees(-90, 45, 0);
  else
    cam->SetRotByDegrees(90, -45, 0);

  // A slow turn of the grid keeps the pupil rendering.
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

  printf("shader_rnr_speed: built %d spheres in %.1f s; resident %.0f MB before, %.0f MB after\n", n,
         build_time.RealTime(), rss_before, ss_rss_mb());

  eye();
  g_pupil->SetFarClip(std::max(100.0f, 4.0f * side));
  etor->Start();

  TTimer *t = new TTimer("shader_rnr_speed_tick()", 1000 * secs, kTRUE);
  t->TurnOn();
  shader_rnr_speed_tick();
}
