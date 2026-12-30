// Checks YrGrab, a node held by a headset's controller, and YrDial, a knob
// worked by the hand's motion, without a headset; see test/README.md.
#include <Gled/GledNS.h>
#include <RnrBase/YrGrab.h>
#include <RnrBase/YrDial.h>
#include <RnrBase/YrRig.h>

#include <cmath>

using namespace gled;

namespace
{
  int n_failed = 0;

  void check(const char* what, Double_t dev, Double_t tol=1e-9)
  {
    printf("yr_grab: %-52s %s (%.2g)\n", what, dev < tol ? "ok" : "FAILED", dev);
    if ( ! (dev < tol)) ++n_failed;
  }

  Double_t diff(const HTransD& a, const HTransD& b)
  {
    Double_t d = 0;
    for (int i = 0; i < 4; ++i)
      for (int j = 0; j < 4; ++j)
        d = TMath::Max(d, std::abs(a.CM(i, j) - b.CM(i, j)));
    return d;
  }

  HVectorD pos_of(const HTransD& t) { return HVectorD(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }
  HVectorD axis_of(const HTransD& t, int i) { return HVectorD(t.CM(0, i), t.CM(1, i), t.CM(2, i)); }

  // Deviation of the rotation part from orthonormal.
  Double_t non_ortho(const HTransD& t)
  {
    Double_t d = 0;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        d = TMath::Max(d, std::abs(axis_of(t, i).Dot(axis_of(t, j)) - (i == j ? 1 : 0)));
    return d;
  }

  HTransD pose(Double_t x, Double_t y, Double_t z, Double_t a1, Double_t a2, Double_t a3)
  {
    HTransD t;
    t.RotateLF(1, 2, a1);
    t.RotateLF(2, 3, a2);
    t.RotateLF(3, 1, a3);
    t.SetBaseVec(4, HVectorD(x, y, z));
    return t;
  }

  HTransD mul(const HTransD& a, const HTransD& b) { HTransD t(a); t *= b; return t; }

  // The node in the reference space.
  HTransD in_ref(const HTransD& rfw, const HTransD& parent, const HTransD& local)
  { HTransD t(rfw); t *= parent; t *= local; return t; }
}

void yr_grab()
{
  // A placement of the scene: 0.2 m per unit, turned and moved.
  HTransD rfw = YrRig::Translation(0.1, -1.2, -0.5) * YrRig::Yaw(0.4) * YrRig::Scaling(0.2);
  // A parent turned, moved and scaled, and the node in it.
  HTransD parent = pose(3, -2, 1, 0.3, -0.2, 0.9);
  parent.Scale(1.5, 1.5, 1.5);
  const HTransD local = pose(1, 2, 0.5, -0.7, 0.4, 0.1);
  // The laser from the right hand, pointing forward and down.
  const HTransD aim = pose(0.25, 1.1, -0.3, 0.2, -0.5, 0.1);

  YrGrab g;
  g.Take(aim, rfw, parent, local);

  Double_t len = 0;
  check("held still: the node stays", diff(g.Local(aim, rfw, parent, &len), local));
  check("held still: the laser's length is the distance",
        std::abs(len - pos_of(in_ref(rfw, parent, local)).Distance(pos_of(aim))));

  // The hand moves and turns: the node moves and turns with it, rigidly.
  const HTransD hand = pose(-0.1, 0.05, 0.2, 0.6, 0.3, -0.4);
  const HTransD aim2 = mul(hand, aim);
  const HTransD loc2 = g.Local(aim2, rfw, parent);
  check("hand turns: the node turns with it", diff(in_ref(rfw, parent, loc2), mul(hand, in_ref(rfw, parent, local))));
  check("hand turns: the node's transform has no scale", non_ortho(loc2));

  // The placement changes, as when riding or flying: the node keeps its place at the hand.
  const HTransD rfw2 = mul(YrRig::Translation(0.4, 0.1, 0.3) * YrRig::Yaw(-0.8), rfw);
  check("scene moves: the node stays at the hand",
        diff(in_ref(rfw2, parent, g.Local(aim, rfw2, parent)), in_ref(rfw, parent, local)));
  // The parent moves, as when the other hand holds it: the node stays at the hand.
  const HTransD parent2 = mul(pose(0.3, -0.1, 0.2, 0.2, -0.3, 0.1), parent);
  check("parent moves: the node stays at the hand",
        diff(in_ref(rfw2, parent2, g.Local(aim, rfw2, parent2)), in_ref(rfw, parent, local)));

  // Left in the world: taken again at every frame, the node stays when the
  // placement changes, and moves with the hand from where it is.
  YrGrab s;
  s.Take(aim, rfw, parent, local);
  s.Stay(rfw2);
  const HTransD sl = s.Local(aim, rfw2, parent);
  check("left: the scene moves, the node stays in the world", diff(sl, local));
  s.Stay(rfw2);
  const HTransD sl2 = s.Local(aim2, rfw2, parent);
  check("left: the hand turns, the node turns with it",
        diff(in_ref(rfw2, parent, sl2), mul(hand, in_ref(rfw2, parent, sl))));
  const HTransD rfw3 = mul(YrRig::Translation(-0.2, 0, 0.6) * YrRig::Yaw(0.3), rfw2);
  const HTransD aim3 = mul(pose(0.05, -0.02, 0.1, -0.1, 0.2, 0.3), aim2);
  s.Stay(rfw3);
  const HTransD sl3 = s.Local(aim3, rfw3, parent);
  HTransD back(aim2);
  back.Invert();
  check("left: both at once, only the hand's motion moves it",
        diff(in_ref(rfw3, parent, sl3), mul(mul(aim3, back), in_ref(rfw3, parent, sl2))));
  s.Stay(rfw3);
  check("left: the parent moves, the node stays in the world",
        diff(mul(parent2, s.Local(aim3, rfw3, parent2)), mul(parent, sl3)));

  // A dial: 1.5 cm dead zone, 10 cm doubles when slow, at 90 frames a second.
  const Double_t dt = 1.0 / 90;
  auto dial = [] { return YrDial(0.015, 0.10 / M_LN2, 0.25, 1, 5); };
  auto run  = [&](YrDial& d, Double_t& v, Double_t from, Double_t to, Double_t secs)
  {
    const int n = (int) std::lround(secs / dt);
    for (int i = 1; i <= n; ++i) v = d.Step(from + (to - from) * i / n, dt, v);
  };
  {
    YrDial d = dial(); Double_t v = 1;
    d.Start(1);
    run(d, v, 1, 1.012, 0.5); run(d, v, 1.012, 1.012, 1);
    check("dial: within the dead zone, no change", std::abs(v - 1));
  }
  {
    YrDial d = dial(); Double_t v = 1;
    d.Start(0);
    run(d, v, 0, 0.05, 10);
    check("dial: slow drift of 5 cm in 10 s, no change", std::abs(v - 1));
  }
  Double_t slow, fast;
  {
    YrDial d = dial(); Double_t v = 1;
    d.Start(0);
    run(d, v, 0, 0.115, 2);
    run(d, v, 0.115, 0.115, 1);
    slow = v;
    const Double_t held = v;
    run(d, v, 0.115, 0.115, 3);
    check("dial: 11.5 cm in 2 s about doubles", std::abs(slow - 2), 0.35);
    check("dial: the hand stops, the value stays", std::abs(v - held));
  }
  {
    YrDial d = dial(); Double_t v = 1;
    d.Start(0);
    run(d, v, 0, 0.115, 0.25);
    run(d, v, 0.115, 0.115, 1);
    fast = v;
    check("dial: the same in 0.25 s changes more", fast > slow ? 0 : 1);
  }
  {
    YrDial d = dial(); Double_t v = 2;
    d.Start(0.2);
    run(d, v, 0.2, 0.085, 2);
    run(d, v, 0.085, 0.085, 1);
    check("dial: down by as much about halves", std::abs(v - 1), 0.2);
  }
  {
    // A roll across +-pi is a small turn, not a jump.
    YrDial d(4 * TMath::DegToRad(), 45 * TMath::DegToRad() / M_LN2, 2, 1, 0.5, true);
    Double_t v = 1;
    d.Start(3.1);
    for (int i = 1; i <= 45; ++i) v = d.Step(std::remainder(3.1 + 0.006 * i, TMath::TwoPi()), dt, v);
    for (int i = 0; i < 90; ++i)  v = d.Step(std::remainder(3.37, TMath::TwoPi()), dt, v);
    check("dial: a roll of 15 degrees across pi changes a little", std::abs(v - 1.2), 0.1);
  }
  printf("yr_grab: %s\n", n_failed ? "FAILED" : "all passed");
}
