// Checks that a WSPoint's spread is the sheath's opening angle: along a straight seed the half-width grows by
// tan(S/2) per unit of length at the point, whatever the distance to the next one and the tension, in the
// old tube's cubic (WSPoint::Coff) and in the stroke's (EvalStroke); without a display. See test/README.md.
#include <Gled/GledNS.h>
#include <RnrBase/ResExtensa.h>

#include "sun_demos.C"

#include <algorithm>
#include <cmath>

using namespace gled;

namespace
{
  int    wo_failed = 0;
  double wo_worst[3] = { 0, 0, 0 }; // Coff's slopes, the stroke's slopes, the stroke's normals.

  void wo_check(int kind, const char* what, Double_t got, Double_t want, Double_t tol)
  {
    const Double_t dev = std::abs(got - want);
    wo_worst[kind] = std::max(wo_worst[kind], dev);
    if (dev < tol) return;
    printf("ws_opening: %s: %.9g, expected %.9g  FAILED\n", what, got, want);
    ++wo_failed;
  }

  // The slope of the half-width per unit of length for an opening angle held as a float, as WSPoint holds it,
  // its half held below 80 degrees.
  Double_t wo_slope(Double_t s)
  { return std::tan(std::clamp(0.5 * (Float_t) s, -80 * TMath::DegToRad(), 80 * TMath::DegToRad())); }

  WSPoint* wo_point(WSSeed* seed, Double_t x, Double_t w, Double_t s, Double_t t)
  {
    WSPoint *p = new WSPoint(GForm("P%d", seed->GetSize()));
    p->SetPos(x, 0, 0);
    p->SetW(w);
    p->SetS(s);
    p->SetT(t);
    g_queen->CheckIn(p);
    seed->Add(p);
    return p;
  }

  StrokePoint wo_record(Double_t x, Double_t w, Double_t s, Double_t t)
  {
    StrokePoint r {};
    r.fPos[0] = x; r.fW = w;
    r.fTan[0] = t; r.fS = t < 0 ? -s : s;
    r.fUp[2]  = 1;
    r.fSy = r.fSz = 1;
    return r;
  }
}

void ws_opening()
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("ws_opening.C");

  const Double_t deg = TMath::DegToRad();
  const Double_t dists[]  = { 0.25, 1, 4, 20 };
  const Double_t tens[]   = { 0.5, 1, 2.5 };
  const Double_t angles[] = { 20 * deg, 60 * deg, -90 * deg, 150 * deg, 170 * deg };
  int n = 0;
  for (Double_t d : dists)
  {
    for (Double_t tn : tens)
    {
      for (Double_t s : angles)
      {
        // A straight segment along x from 0 to d; the second point opens by -s/2.
        WSSeed *seed = new WSSeed(GForm("Seed %d", n++));
        g_queen->CheckIn(seed);
        WSPoint *a = wo_point(seed, 0, 0.3, s, tn), *b = wo_point(seed, d, 0.5, -0.5 * s, tn);
        a->Coff(b);
        const TMatrixD &c = a->RefCoffs();
        const Double_t dw0 = c(3, 1), dw1 = c(3, 1) + 2 * c(3, 2) + 3 * c(3, 3);
        const Double_t dx0 = c(0, 1), dx1 = c(0, 1) + 2 * c(0, 2) + 3 * c(0, 3);
        wo_check(0, GForm("Coff, d %g, T %g, S %g deg, at the first point", d, tn, s / deg), dw0 / dx0, wo_slope(s), 1e-9);
        wo_check(0, GForm("Coff, d %g, T %g, S %g deg, at the second point", d, tn, s / deg), dw1 / dx1,
                 wo_slope(-0.5 * s), 1e-9);

        // The stroke: the radius along the frame's y against the axis, and the normal's tilt by half the angle.
        const StrokePoint ra = wo_record(0, 0.3, s, tn), rb = wo_record(d, 0.5, -0.5 * s, tn);
        StrokeSample s0, s1;
        const Double_t h = 1e-7;
        EvalStroke(ra, rb, 0, 0, s0);
        EvalStroke(ra, rb, h, 0, s1);
        wo_check(1, GForm("EvalStroke, d %g, T %g, S %g deg, slope", d, tn, s / deg),
                 (s1.fPos[1] - s0.fPos[1]) / (s1.fPos[0] - s0.fPos[0]), wo_slope(s), 1e-4);
        const Double_t half = std::atan(wo_slope(s));
        wo_check(2, GForm("EvalStroke, d %g, T %g, S %g deg, normal", d, tn, s / deg), s0.fNrm[0], -std::sin(half), 1e-9);
      }
    }
  }
  printf("ws_opening: %d segments; the largest deviation of Coff's slopes %.2g, of the stroke's slopes %.2g by "
         "differences, of the stroke's normals %.2g\n", n, wo_worst[0], wo_worst[1], wo_worst[2]);
  printf("ws_opening: %s\n", wo_failed ? "FAILED" : "all passed");
  Gled::CoreTaskFinished("ws_opening.C", wo_failed ? 1 : 0);
}
