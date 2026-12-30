// Compares picks from the render queue of the last render (GLQueuePick) with the old pick, along rays as a headset's
// laser takes them. test/README.md lists the rays.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the test hook's picks along rays and the result of the last.
namespace gled
{
  ULong64_t RequestQueuePicks(Int_t n, const Double_t* rays, UInt_t ridden);
  TString   QueuePickResult();
}

namespace
{
  // A ray from a point towards another, and what the queue must give: its refusal, or "served"; the node, unless 0;
  // the refused node, unless 0; a node it must not give, unless 0; whether its ID pass must draw only the strokes.
  // With bBox the pick is the grip's box about the first point.
  struct QpRay
  {
    TString  fName;
    HVectorD fFrom, fTo;
    TString  fExpect = "served";
    ZGlass  *fNode = 0, *fRefused = 0, *fNot = 0;
    bool     bStrokesOnly = false, bBox = false;
  };
  // Per phase and ray the hook's result: the refusal or served, the whole volume in view, the queue's node, refused
  // node and distance, the old pick's; the items the ID pass could draw, culled and drew; the exact check's culled
  // items with a fragment and drawn items with other depths.
  struct QpRes
  {
    TString   fWhy;
    Int_t     fWhole = 0;
    UInt_t    fQ[2] = {}, fO[2] = {};
    Double_t  fQd = 0, fOd = 0;
    ULong64_t fItems[3] = {}, fCheck[2] = {};
  };

  const char *qp_phases[3] = { "scene", "old draw", "pushed camera" };
  const Double_t qp_tol = 0.005;
  // The seed is drawn as a stroke, which has no box, so the ID pass always draws it.
  const ULong64_t qp_strokes = 1;

  std::vector<QpRay>   qp_rays;
  std::vector<QpRes>   qp_res[3];
  ZNode               *qp_cam = 0, *qp_old = 0, *qp_hud = 0;
  Sphere              *qp_rider = 0;
  Box                 *qp_hudbox = 0;

  template<class T> T* qp_lens(ZList* l, const char* name, Float_t x = 0, Float_t y = 0, Float_t z = 0)
  {
    T *g = new T(name);
    g_queen->CheckIn(g);
    if (ZNode *n = dynamic_cast<ZNode*>(g)) n->SetPos(x, y, z);
    l->Add(g);
    return g;
  }

  template<class T> T* qp_mod(const char* name)
  {
    T *g = new T(name);
    g_queen->CheckIn(g);
    return g;
  }

  QpRay& qp_ray(const char* name, const HVectorD& from, const HVectorD& to, ZGlass* node = 0)
  {
    QpRay r;
    r.fName = name;
    r.fFrom = from;
    r.fTo = to;
    r.fNode = node;
    qp_rays.push_back(r);
    return qp_rays.back();
  }

  void qp_parse(const TString& res, std::vector<QpRes>& out)
  {
    out.clear();
    TObjArray *lines = res.Tokenize("\n");
    for (Int_t i = 0; i < lines->GetEntriesFast(); ++i)
    {
      TObjArray *f = ((TObjString*) lines->At(i))->GetString().Tokenize(";");
      QpRes r;
      if (f->GetEntriesFast() == 6)
      {
        r.fWhy = ((TObjString*) f->At(0))->GetString();
        r.fWhole = ((TObjString*) f->At(1))->GetString().Atoi();
        sscanf(((TObjString*) f->At(2))->GetString().Data(), "%u %u %lf", &r.fQ[0], &r.fQ[1], &r.fQd);
        sscanf(((TObjString*) f->At(3))->GetString().Data(), "%u %u %lf", &r.fO[0], &r.fO[1], &r.fOd);
        sscanf(((TObjString*) f->At(4))->GetString().Data(), "%llu %llu %llu", &r.fItems[0], &r.fItems[1],
               &r.fItems[2]);
        sscanf(((TObjString*) f->At(5))->GetString().Data(), "%llu %llu", &r.fCheck[0], &r.fCheck[1]);
      }
      delete f;
      out.push_back(r);
    }
    delete lines;
  }

  UInt_t qp_id(ZGlass* g) { return g ? g->GetSaturnID() : 0; }

  bool qp_same(UInt_t n1, UInt_t r1, Double_t d1, UInt_t n2, UInt_t r2, Double_t d2, Double_t& worst)
  {
    if (n1 != n2 || r1 != r2) return false;
    const Double_t d = std::abs(d1 - d2) / std::max({ d1, d2, 1e-9 });
    worst = std::max(worst, d);
    return d <= qp_tol;
  }

  int qp_analyse()
  {
    int failed = 0, served = 0, whole = 0, hud_old = 0;
    ULong64_t items[3] = {}, check[2] = {};
    Double_t worst = 0;
    for (int ph = 0; ph < 3; ++ph)
    {
      if (qp_res[ph].size() != qp_rays.size())
      {
        printf("rnr_queue_pick: %s: %zu results for %zu rays  FAILED\n", qp_phases[ph], qp_res[ph].size(),
               qp_rays.size());
        ++failed;
        continue;
      }
      for (size_t i = 0; i < qp_rays.size(); ++i)
      {
        const QpRay &y = qp_rays[i];
        const QpRes &r = qp_res[ph][i], &r0 = qp_res[0][i];
        bool ok = true;
        if (ph == 0)
        {
          // The queue must give the refusal and nodes expected, and where it serves, what the old pick gives.
          ok = r.fWhy == y.fExpect;
          if (r.fWhy == "served")
          {
            ++served;
            whole += r.fWhole;
            ok = ok && qp_same(r.fQ[0], r.fQ[1], r.fQd, r.fO[0], r.fO[1], r.fOd, worst);
            ok = ok && ( ! y.fNode || r.fQ[0] == qp_id(y.fNode)) && ( ! y.fRefused || r.fQ[1] == qp_id(y.fRefused));
            ok = ok && ( ! y.fNot || r.fQ[0] != qp_id(y.fNot));
            ok = ok && ( ! y.bStrokesOnly || r.fItems[2] == qp_strokes);
          }
          for (int k = 0; k < 3; ++k) items[k] += r.fItems[k];
        }
        else if (ph == 1)
        {
          // The queue refuses for the old draw. The rays miss its glass, so the old pick gives what it gave before.
          ok = r.fWhy == "old draws" && qp_same(r.fO[0], r.fO[1], r.fOd, r0.fO[0], r0.fO[1], r0.fOd, worst);
        }
        else
        {
          // The queue leaves out what a pushed camera draws; the old pick draws it into its target, and may take it.
          ok = r.fWhy == r0.fWhy && qp_same(r.fQ[0], r.fQ[1], r.fQd, r0.fQ[0], r0.fQ[1], r0.fQd, worst);
          if (r.fO[0] == qp_id(qp_hudbox)) ++hud_old;
        }
        // The exact check compares the pass with and without the cull, and must find no difference.
        ok = ok && r.fCheck[0] == 0 && r.fCheck[1] == 0;
        for (int k = 0; k < 2; ++k) check[k] += r.fCheck[k];
        failed += ! ok;
        printf("rnr_queue_pick: %-13s %-12s %-11s %d queue %6u %6u %8.4f old %6u %6u %8.4f items %3llu %3llu %3llu "
               "check %llu %llu  %s\n", qp_phases[ph], y.fName.Data(), r.fWhy.Data(), r.fWhole, r.fQ[0], r.fQ[1],
               r.fQd, r.fO[0], r.fO[1], r.fOd, r.fItems[0], r.fItems[1], r.fItems[2], r.fCheck[0], r.fCheck[1],
               ok ? "ok" : "FAILED");
      }
    }
    printf("rnr_queue_pick: %d of %zu rays served, %d of them wholly in view; the largest distance difference %.5f%%, "
           "at most %.3f%%; the old pick took the box under the pushed camera on %d rays\n", served, qp_rays.size(),
           whole, 100 * worst, 100 * qp_tol, hud_old);
    printf("rnr_queue_pick: the scene's ID passes could draw %llu items, culled %llu and drew %llu; the exact check "
           "found %llu culled items with a fragment and %llu drawn items with other depths\n", items[0], items[1],
           items[2], check[0], check[1]);
    printf("rnr_queue_pick: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }
}

void rnr_queue_pick_tick()
{
  // A request is served after the pupil's next draw. An empty request comes first, so that the scene is drawn. Then
  // each phase asks for the rays, the later ones a tick after they set the visibility of their glasses.
  static int k = 0, n_wait = 0, asked = -1;
  static bool pending = false;
  static ULong64_t done = 0;
  if (k == 9) return;
  if (pending)
  {
    if (RequestQueuePicks(-1, 0, 0) == done)
    {
      if (++n_wait <= 100)
      {
        g_pupil->EmitRedrawRay();
        return;
      }
      printf("rnr_queue_pick: the pupil served no request in 100 ticks  FAILED\n");
      Gled::CoreTaskFinished("rnr_queue_pick.C", 1);
      k = 9;
      return;
    }
    pending = false;
    n_wait = 0;
    if (asked >= 0) qp_parse(QueuePickResult(), qp_res[asked]);
  }
  auto show = [](ZNode* n, bool on) { GLensWriteHolder wlck(n); n->SetRnrElements(on); };
  auto ask = [&](int phase)
  {
    asked = phase;
    std::vector<Double_t> v;
    for (const QpRay &r : qp_rays)
    {
      HVectorD d = r.fTo - r.fFrom;
      d.Normalize();
      v.insert(v.end(), { r.fFrom.x, r.fFrom.y, r.fFrom.z, d.x, d.y, d.z, r.bBox ? 1.0 : 0.0 });
    }
    done = RequestQueuePicks(qp_rays.size(), v.data(), qp_rider->GetSaturnID());
    pending = true;
    g_pupil->EmitRedrawRay();
  };
  switch (k++)
  {
    case 0:
      g_pupil->SetCameraBase(qp_cam);
      g_pupil->EmitCameraHomeRay();
      done = RequestQueuePicks(0, 0, 0);
      pending = true;
      g_pupil->EmitRedrawRay();
      return;
    case 1: ask(0); return;
    case 2: show(qp_old, true); g_pupil->EmitRedrawRay(); return;
    case 3: ask(1); return;
    case 4: show(qp_old, false); show(qp_hud, true); g_pupil->EmitRedrawRay(); return;
    case 5: ask(2); return;
    default:
    {
      const int failed = qp_analyse();
      Gled::CoreTaskFinished("rnr_queue_pick.C", failed > 0 ? 1 : 0);
      k = 9;
    }
  }
}

void rnr_queue_pick()
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_queue_pick.C");

  Scene *scene = new Scene("QueuePick");
  g_queen->CheckIn(scene);
  g_queen->Add(scene);
  g_scene = scene;
  // Culls back faces: the pupil draws back faces as lines, and a face whose back face would show falls back.
  ZGlLightModel *cull = qp_mod<ZGlLightModel>("Cull");
  cull->SetFaceCullOp(ZRnrModBase::O_On);
  cull->SetFaceCullMode(GL_BACK);
  scene->SetRnrMod(cull);
  Lamp *sun = qp_lens<Lamp>(scene, "Sun", -50, -60, 80);
  sun->SetDrawLamp(false);
  scene->GetGlobLamps()->Add(sun);
  qp_cam = qp_lens<ZNode>(scene, "Cam", 0, -12, 4);
  qp_cam->SetRotByDegrees(90, -15, 0);

  Rect *floor = qp_lens<Rect>(scene, "Floor");
  floor->SetUnitSquare(20);

  // WS_demo.C's seed with its collars, a thin tube between two morphs.
  ZRlHandleStyle *handles = qp_lens<ZRlHandleStyle>(scene, "Handles");
  handles->SetHandleR(0.15);
  WSSeed *seed = qp_lens<WSSeed>(scene, "Seed");
  seed->SetFat(true);
  std::vector<WSPoint*> points;
  for (int i = 0; i < 5; ++i)
  {
    WSPoint *p = new WSPoint(GForm("Point %d", i));
    p->SetPos(-4 + 2 * i, 0, 1);
    p->SetW(0.3);
    g_queen->CheckIn(p);
    seed->Add(p);
    points.push_back(p);
  }
  SMorph *ta = qp_lens<SMorph>(scene, "TubeA", -5, 6, 0.5);
  SMorph *tb = qp_lens<SMorph>(scene, "TubeB", 5, 6, 3);
  for (SMorph *m : { ta, tb })
  {
    m->SetTLevel(12);
    m->SetPLevel(4);
    m->SetScales(0.3, 0.3, 0.3);
    m->SetUseScale(true);
  }
  WSTube *tube = qp_lens<WSTube>(scene, "Tube");
  tube->SetTLevel(30);
  tube->SetFat(false);
  tube->SetNodeA(ta);
  tube->SetNodeB(tb);
  tube->Connect();

  // A marker with its region, a blended puff, a sphere taken as ridden.
  WGlMarker *marker = qp_lens<WGlMarker>(scene, "Marker", 6, 2, 0.5);
  marker->SetRadius(0.4);
  marker->SetRegion(1.2);
  marker->SetRegionBelow(0.5);
  marker->SetRegionAbove(1.5);
  ZGlBlending *sorted = qp_mod<ZGlBlending>("Sorted");
  sorted->SetBlendOp(ZRnrModBase::O_On);
  sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
  sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode  *puffs = qp_lens<ZNode>(scene, "Puffs");
  puffs->SetRnrMod(sorted);
  SMorph *puff  = qp_lens<SMorph>(puffs, "Puff", -6, 3, 1.5);
  puff->SetTLevel(8);
  puff->SetPLevel(12);
  puff->SetScales(0.9, 0.9, 0.6);
  puff->SetUseScale(true);
  puff->SetColor(0.9, 0.9, 1, 0.5);
  qp_rider = qp_lens<Sphere>(scene, "Rider", 6, -2, 1);
  qp_rider->SetRadius(0.5);
  qp_rider->SetLOD(16);

  // Shown in their phases: a glass drawn the old way, in view and away from the rays; a box under a ZGlPerspective.
  qp_old = qp_lens<ZNode>(scene, "Old");
  qp_old->SetRnrElements(false);
  GLTesterOne *tester = qp_lens<GLTesterOne>(qp_old, "Tester", -7, 9, 5);
  tester->SetRAtom(GLTesterOne::RA_Triangle);
  tester->SetNSteps(4);
  tester->SetXMax(0.9);
  tester->SetTringU(0.3);
  tester->SetTringV(0.3);
  tester->SetPrint(false);
  ZGlPerspective *ortho = qp_mod<ZGlPerspective>("Ortho");
  ortho->StandardTrueAspect();
  ortho->SetNear(-10);
  ortho->SetFar(10);
  qp_hud = qp_lens<ZNode>(scene, "Hud");
  qp_hud->SetRnrElements(false);
  ZNode *scope = qp_lens<ZNode>(qp_hud, "HudScope");
  scope->SetRnrMod(ortho);
  qp_hudbox = qp_lens<Box>(scope, "HudBox", 0.3, 0.2, 0);
  qp_hudbox->SetABC(0.4, 0.4, 0.4);

  // The rays, from a hand in front of the camera, right and below.
  const HVectorD hand(0.2, -11.4, 3.75);
  for (int i = 0; i < 5; ++i)
  {
    const Double_t x = -4 + 2 * i;
    qp_ray(GForm("collar %d", i), hand, HVectorD(x, 0, 1.45), points[i]);
    if (i % 2) qp_ray(GForm("hole %d", i), hand, HVectorD(x, 0, 1), points[i]);
    if (i < 4) qp_ray(GForm("tube %d", i), hand, HVectorD(x + 1, 0, 1), seed);
  }
  for (Double_t t : { 0.4, 0.5, 0.6 })
    qp_ray(GForm("thin %.2f", t), hand, HVectorD(-5 + 10 * t, 6, 0.5 + 2.5 * t));
  qp_ray("marker", hand, HVectorD(6, 2, 0.5), marker);
  qp_ray("region", hand, HVectorD(7.2, 2, 0.6)).fNot = marker;
  qp_ray("puff", hand, HVectorD(-6, 3, 1.5), puff);
  qp_ray("rider", hand, HVectorD(6, -2, 1)).fRefused = qp_rider;
  qp_ray("floor 1", hand, HVectorD(-2, -5, 0), floor);
  qp_ray("floor 2", hand, HVectorD(3, -3, 0), floor);
  qp_ray("sky", hand, HVectorD(0, 20, 30)).bStrokesOnly = true;
  qp_ray("below", HVectorD(0, -11.7, 3.3), HVectorD(2, 0, 1));
  // Out of the view: served, as the render culled no lens and no part.
  qp_ray("out up", HVectorD(0, -11.7, 4.5), HVectorD(0, -11.69, 50)).bStrokesOnly = true;
  qp_ray("out back", HVectorD(0, -12.3, 4), HVectorD(0, -50, 4)).bStrokesOnly = true;
  // The grip's box, 10 cm across, on the top of the marker's sphere, and in empty space.
  qp_ray("box marker", HVectorD(6, 2, 0.9), HVectorD(6, 3, 0.9), marker).bBox = true;
  QpRay &box_empty = qp_ray("box empty", HVectorD(0, -8, 3), HVectorD(0, -7, 3));
  box_empty.bBox = true;
  box_empty.bStrokesOnly = true;

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetZFov(60);
  g_pupil->SetNearClip(0.1);
  g_pupil->SetFarClip(100);
  TTimer *t = new TTimer("rnr_queue_pick_tick()", 200, kTRUE);
  t->TurnOn();
}
