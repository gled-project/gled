// Checks YrRig, the headset's scene placement, without a headset; see test/README.md.
#include <Gled/GledNS.h>
#include <RnrBase/YrRig.h>

#include <cmath>

using namespace gled;

namespace
{
  int n_failed = 0;

  void check(const char* what, Double_t dev, Double_t tol=1e-9)
  {
    printf("yr_rig: %-52s %s (%.2g)\n", what, dev < tol ? "ok" : "FAILED", dev);
    if ( ! (dev < tol)) ++n_failed;
  }

  HVectorD apply(const HTransD& t, const HVectorD& p)
  { HVectorD q(p); t.MultiplyIP(q); return q; }

  HVectorD rotate(const HTransD& t, const HVectorD& p)
  { HVectorD q(p); t.RotateIP(q); return q; }

  Double_t dist(const HVectorD& a, const HVectorD& b) { return a.Distance(b); }

  // The view of a ridden frame: gled's axes (x forward, y left, z up) to GL's eye axes.
  HTransD look_of(const HTransD& ride)
  {
    HTransD r(ride);
    r.Invert();
    HTransD axes;
    axes.CM(0, 0) = 0; axes.CM(0, 1) = -1;
    axes.CM(1, 1) = 0; axes.CM(1, 2) =  1;
    axes.CM(2, 2) = 0; axes.CM(2, 0) = -1;
    return axes * r;
  }

  HTransD pose(Double_t x, Double_t y, Double_t z, Double_t yaw)
  {
    HTransD t = YrRig::Yaw(yaw);
    t.CM(0, 3) = x; t.CM(1, 3) = y; t.CM(2, 3) = z;
    return t;
  }
}

void yr_rig()
{
  YrRig rig(0.2);

  // A ridden frame somewhere in the world, turned and tilted.
  HTransD ride;
  ride.RotateLF(1, 2, 0.7);
  ride.RotateLF(1, 3, 0.2);
  ride.SetBaseVec(4, HVectorD(10, 5, 2));
  const HVectorD ride_pos(10, 5, 2);

  // Recentering: the frame at the head, its forward along the gaze.
  HTransD head = pose(0.3, 1.6, -0.2, 0.5);
  rig.Follow(look_of(ride), head);
  check("recenter: the frame at the head",
        dist(apply(rig.RefFromWorld(), ride_pos), HVectorD(0.3, 1.6, -0.2)));
  HVectorD fwd = rotate(rig.RefFromWorld(), HVectorD(ride.CM(0, 0), ride.CM(1, 0), ride.CM(2, 0)));
  fwd.y = 0;
  fwd.Normalize();
  check("recenter: forward along the gaze", dist(fwd, HVectorD(-std::sin(0.5), 0, -std::cos(0.5))));
  check("recenter: the scale", std::abs(rig.Scale() - 0.2));

  // The ridden frame turns and moves, with the head stepped away from it:
  // the head keeps its place in the frame.
  head = pose(0.6, 1.5, 0.1, 0.5);
  auto in_ride = [&](const HVectorD& p) {
    HTransD inv = rig.RefFromWorld();
    inv.Invert();
    HTransD r(ride);
    r.Invert();
    return apply(r, apply(inv, p));
  };
  const HVectorD head_in_ride = in_ride(HVectorD(0.6, 1.5, 0.1));
  for (int i = 0; i < 10; ++i)
  {
    ride.RotateLF(1, 2, 0.05);
    ride.MoveLF(1, 0.3);
    rig.Follow(look_of(ride), head);
  }
  check("ride: the head keeps its place in the turning frame",
        dist(in_ride(HVectorD(0.6, 1.5, 0.1)), head_in_ride));

  // One hand carries the scene rigidly and keeps it level.
  const HTransD h1 = pose(0.2, 1.2, -0.4, 0.1), h2 = pose(0.35, 1.3, -0.3, 0.4);
  const HTransD* hands[2] = { &h1, 0 };
  rig.Grab(hands);
  HTransD inv = rig.RefFromWorld();
  inv.Invert();
  const HVectorD under_hand = apply(inv, HVectorD(0.2, 1.2, -0.4));
  hands[0] = &h2;
  rig.Grab(hands);
  check("grab: the scene follows the hand",
        dist(apply(rig.RefFromWorld(), under_hand), HVectorD(0.35, 1.3, -0.3)));
  // The ridden frame's up was the reference space's up since recentering.
  HVectorD up = rotate(rig.RefFromWorld(), HVectorD(ride.CM(0, 2), ride.CM(1, 2), ride.CM(2, 2)));
  up.Normalize();
  check("grab: the scene stays level", dist(up, HVectorD(0, 1, 0)));

  // Two hands scale by their distance.
  const HTransD l1 = pose(-0.2, 1.2, -0.4, 0), r1 = pose(0.2, 1.2, -0.4, 0);
  const HTransD l2 = pose(-0.4, 1.2, -0.4, 0), r2 = pose(0.4, 1.2, -0.4, 0);
  const Double_t s0 = rig.Scale();
  const HTransD* two[2] = { &l1, &r1 };
  rig.Grab(two);
  two[0] = &l2; two[1] = &r2;
  rig.Grab(two);
  check("two hands: twice the distance, twice the scale", std::abs(rig.Scale() - 2 * s0));
  const HTransD* none[2] = { 0, 0 };
  rig.Grab(none);

  // Two hands turn the scene about their midpoint, and back the same way;
  // let go and take again, and turning back restores it too.
  {
    YrRig t(rig);
    const HVectorD w(3, -2, 1);
    const HVectorD p0 = apply(t.RefFromWorld(), w);
    auto pair = [](Double_t a, const HTransD*& l, const HTransD*& r, HTransD& ls, HTransD& rs)
    {
      ls = pose(-0.2 * std::cos(a), 1.2, -0.4 + 0.2 * std::sin(a), 0);
      rs = pose( 0.2 * std::cos(a), 1.2, -0.4 - 0.2 * std::sin(a), 0);
      l = &ls; r = &rs;
    };
    HTransD ls, rs;
    const HTransD* h[2];
    pair(0, h[0], h[1], ls, rs);   t.Grab(h);
    pair(1, h[0], h[1], ls, rs);   t.Grab(h);
    const HVectorD p1 = apply(t.RefFromWorld(), w);
    check("two hands: a turn moves the scene", dist(p1, p0) > 0.1 ? 0 : 1);
    pair(0, h[0], h[1], ls, rs);   t.Grab(h);
    check("two hands: turning back restores it", dist(apply(t.RefFromWorld(), w), p0));
    pair(1, h[0], h[1], ls, rs);   t.Grab(h);
    t.Grab(none);
    pair(1, h[0], h[1], ls, rs);   t.Grab(h);
    pair(0, h[0], h[1], ls, rs);   t.Grab(h);
    check("two hands: let go and turned back, restored", dist(apply(t.RefFromWorld(), w), p0));
    // Letting go of one hand keeps the scene where the two left it.
    pair(1, h[0], h[1], ls, rs);   t.Grab(h);
    const HVectorD p2 = apply(t.RefFromWorld(), w);
    h[1] = 0;                      t.Grab(h);
    check("two hands: one lets go, no jump", dist(apply(t.RefFromWorld(), w), p2));
    t.Grab(none);
  }

  // Flying with the gaze pitched down stays level.
  HTransD down = pose(0.6, 1.5, 0.1, 0.5);
  down.RotateLF(2, 3, -0.6);
  const HVectorD far(30, -20, 7);
  const Double_t y0 = apply(rig.RefFromWorld(), far).y;
  const Float_t push[4] = { 0.3f, 1, 0, 0 };
  for (int i = 0; i < 30; ++i) rig.Fly(down, push, 0.02);
  check("fly: level, no change in height", std::abs(apply(rig.RefFromWorld(), far).y - y0));

  // The sticks: left y drives along the gaze, left x slides sideways at the
  // slide rate; right x turns about the head at the turn rate, right y climbs
  // as the push squared past its dead zone. The right stick near one axis
  // works it only; the left one moves along both.
  {
    const HTransD fh = pose(0.2, 1.6, -0.3, 0.4);
    const HVectorD wp(5, 3, 1);
    auto heading = [&](const YrRig& r) { const HVectorD x = rotate(r.RefFromWorld(), HVectorD(1, 0, 0)); return std::atan2(x.z, x.x); };
    // How much the scene turned, how far it moved up or down, and how far the
    // point under the head went sideways or along, in 1 s.
    auto run = [&](Float_t lx, Float_t ly, Float_t rx, Float_t ry, Double_t& turned, Double_t& climbed, Double_t& moved)
    {
      YrRig f(0.2);
      f.Follow(look_of(ride), fh);
      HTransD inv = f.RefFromWorld();
      inv.Invert();
      const HVectorD under = apply(inv, HVectorD(0.2, 1.6, -0.3));
      const Double_t a0 = heading(f), y0 = apply(f.RefFromWorld(), wp).y;
      const Float_t  st[4] = { lx, ly, rx, ry };
      for (int i = 0; i < 50; ++i) f.Fly(fh, st, 0.02);
      const HVectorD u = apply(f.RefFromWorld(), under);
      turned  = std::abs(std::remainder(heading(f) - a0, 2 * TMath::Pi()));
      climbed = std::abs(apply(f.RefFromWorld(), wp).y - y0);
      moved   = std::hypot(u.x - 0.2, u.z + 0.3);
    };
    Double_t t, c, m;
    run(0, 0, 1, 0.45f, t, c, m);
    check("fly: right stick sideways, a little up: turns 1.6 rad in 1 s", std::abs(t - 1.6), 1e-6);
    check("fly: ... and does not move", c + m);
    run(0, 0, 0, 1, t, c, m);
    check("fly: right stick up: climbs 1 m in 1 s, no turn", std::abs(c - 1) + t + m, 1e-6);
    run(0, 0, 0, 0.6f, t, c, m);
    check("fly: right stick 0.6 up: climbs a quarter as fast", std::abs(c - 0.25), 1e-6);
    run(0, 0, 0, 0.15f, t, c, m);
    check("fly: right stick 0.15 up, in the dead zone: no climb", c);
    run(0, 0, 0.4f, 1, t, c, m);
    check("fly: right stick up, a little sideways: no turn", t);
    run(0, 0, 0.8f, 0.8f, t, c, m);
    check("fly: right stick diagonal: turns and climbs", (t > 0.5 && c > 0.3) ? 0 : 1);
    run(1, 0, 0, 0, t, c, m);
    check("fly: left stick sideways: slides 2 m in 1 s", std::abs(m - 2) + t + c, 1e-6);
    run(0.1f, 0, 0, 0, t, c, m);
    check("fly: left stick 0.1 sideways, in the dead zone: no slide", m);
    run(0.6f, 1, 0, 0, t, c, m);
    check("fly: left stick diagonal: drives and slides, no turn", (m > 1 && t == 0 && c == 0) ? 0 : 1);
  }

  // Realigning keeps the head's world point and the scale, and faces the
  // ridden frame along the gaze.
  head = pose(0.1, 1.6, 0.4, -1.1);
  rig.Follow(look_of(ride), head);
  inv = rig.RefFromWorld();
  inv.Invert();
  const HVectorD under_head2 = apply(inv, HVectorD(0.1, 1.6, 0.4));
  const Double_t s1 = rig.Scale();
  rig.Realign();
  rig.Follow(look_of(ride), head);
  const HVectorD h = apply(rig.RefFromWorld(), under_head2);
  check("realign: the head stays over its world point", std::hypot(h.x - 0.1, h.z - 0.4));
  check("realign: the scale", std::abs(rig.Scale() - s1));
  fwd = rotate(rig.RefFromWorld(), HVectorD(ride.CM(0, 0), ride.CM(1, 0), ride.CM(2, 0)));
  fwd.y = 0;
  fwd.Normalize();
  check("realign: forward along the gaze", dist(fwd, HVectorD(-std::sin(-1.1), 0, -std::cos(-1.1))));

  // A ridden frame that pitches as it moves: riding keeps its up as the
  // reference space's up; level mode keeps the up of recentering.
  YrRig ridden(0.2), level(0.2);
  level.SetLevel(true);
  HTransD car;
  car.SetBaseVec(4, HVectorD(3, 1, 0));
  const HVectorD world_up(0, 0, 1);
  head = pose(0, 1.6, 0, 0);
  ridden.Follow(look_of(car), head);
  level.Follow(look_of(car), head);
  for (int i = 0; i < 20; ++i)
  {
    car.MoveLF(1, 0.1);
    car.RotateLF(1, 3, 0.03);
    car.RotateLF(2, 3, 0.02);
    ridden.Follow(look_of(car), head);
    level.Follow(look_of(car), head);
  }
  up = rotate(ridden.RefFromWorld(), HVectorD(car.CM(0, 2), car.CM(1, 2), car.CM(2, 2)));
  up.Normalize();
  check("ride: the frame's up stays up", dist(up, HVectorD(0, 1, 0)));
  up = rotate(level.RefFromWorld(), world_up);
  up.Normalize();
  check("level: the world's up stays up", dist(up, HVectorD(0, 1, 0)));

  // Recentering at a frame, after flying away: its place at the head, at the
  // ridden frame's height, its x along the gaze, at the starting scale.
  {
    YrRig rig_at(0.2);
    HTransD cam;
    cam.SetBaseVec(4, HVectorD(1, 2, 3));
    head = pose(0.4, 1.7, -0.3, 0.8);
    rig_at.Follow(look_of(cam), head);
    const Float_t away[4] = { 0.5f, 1, 0.4f, 0 };
    rig_at.Fly(head, away, 1);
    rig_at.Follow(look_of(cam), head);
    HTransD mk;
    mk.RotateLF(1, 2, 1.2);
    mk.SetBaseVec(4, HVectorD(6, -4, 1.5));
    rig_at.RecenterAt(mk);
    rig_at.Follow(look_of(cam), head);
    check("recenter at: its place at the head, at the ridden height",
          dist(apply(rig_at.RefFromWorld(), HVectorD(6, -4, 3)), HVectorD(0.4, 1.7, -0.3)));
    fwd = rotate(rig_at.RefFromWorld(), HVectorD(mk.CM(0, 0), mk.CM(1, 0), mk.CM(2, 0)));
    fwd.y = 0;
    fwd.Normalize();
    check("recenter at: its x along the gaze", dist(fwd, HVectorD(-std::sin(0.8), 0, -std::cos(0.8))));
    check("recenter at: the scale", std::abs(rig_at.Scale() - 0.2));
    rig_at.Recenter();
    rig_at.Follow(look_of(cam), head);
    check("recenter after it: the ridden frame at the head",
          dist(apply(rig_at.RefFromWorld(), HVectorD(1, 2, 3)), HVectorD(0.4, 1.7, -0.3)));
  }

  printf("yr_rig: %s\n", n_failed ? "FAILED" : "all passed");
}
