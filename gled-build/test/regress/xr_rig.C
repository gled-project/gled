// Checks XrRig, the headset's scene placement, without a headset; see test/README.md.
#include <Gled/GledNS.h>
#include <RnrBase/XrRig.h>

#include <cmath>

using namespace gled;

namespace
{
  int n_failed = 0;

  void check(const char* what, Double_t dev, Double_t tol=1e-9)
  {
    printf("xr_rig: %-52s %s (%.2g)\n", what, dev < tol ? "ok" : "FAILED", dev);
    if ( ! (dev < tol)) ++n_failed;
  }

  ZPoint apply(const ZTrans& t, const ZPoint& p)
  { ZPoint q(p); t.MultiplyIP(q); return q; }

  ZPoint rotate(const ZTrans& t, const ZPoint& p)
  { ZPoint q(p); t.RotateIP(q); return q; }

  Double_t dist(const ZPoint& a, const ZPoint& b) { return a.Distance(b); }

  // The view of a ridden frame: gled's axes (x forward, y left, z up) to GL's eye axes.
  ZTrans look_of(const ZTrans& ride)
  {
    ZTrans r(ride);
    r.Invert();
    ZTrans axes;
    axes.CM(0, 0) = 0; axes.CM(0, 1) = -1;
    axes.CM(1, 1) = 0; axes.CM(1, 2) =  1;
    axes.CM(2, 2) = 0; axes.CM(2, 0) = -1;
    return axes * r;
  }

  ZTrans pose(Double_t x, Double_t y, Double_t z, Double_t yaw)
  {
    ZTrans t = XrRig::Yaw(yaw);
    t.CM(0, 3) = x; t.CM(1, 3) = y; t.CM(2, 3) = z;
    return t;
  }
}

void xr_rig()
{
  XrRig rig(0.2);

  // A ridden frame somewhere in the world, turned and tilted.
  ZTrans ride;
  ride.RotateLF(1, 2, 0.7);
  ride.RotateLF(1, 3, 0.2);
  ride.SetBaseVec(4, ZPoint(10, 5, 2));
  const ZPoint ride_pos(10, 5, 2);

  // Recentering: the frame at the head, its forward along the gaze.
  ZTrans head = pose(0.3, 1.6, -0.2, 0.5);
  rig.Follow(look_of(ride), head);
  check("recenter: the frame at the head",
        dist(apply(rig.RefFromWorld(), ride_pos), ZPoint(0.3, 1.6, -0.2)));
  ZPoint fwd = rotate(rig.RefFromWorld(), ZPoint(ride.CM(0, 0), ride.CM(1, 0), ride.CM(2, 0)));
  fwd.y = 0;
  fwd.Normalize();
  check("recenter: forward along the gaze", dist(fwd, ZPoint(-std::sin(0.5), 0, -std::cos(0.5))));
  check("recenter: the scale", std::abs(rig.Scale() - 0.2));

  // The ridden frame turns and moves, with the head stepped away from it:
  // the head keeps its place in the frame.
  head = pose(0.6, 1.5, 0.1, 0.5);
  auto in_ride = [&](const ZPoint& p) {
    ZTrans inv = rig.RefFromWorld();
    inv.Invert();
    ZTrans r(ride);
    r.Invert();
    return apply(r, apply(inv, p));
  };
  const ZPoint head_in_ride = in_ride(ZPoint(0.6, 1.5, 0.1));
  for (int i = 0; i < 10; ++i)
  {
    ride.RotateLF(1, 2, 0.05);
    ride.MoveLF(1, 0.3);
    rig.Follow(look_of(ride), head);
  }
  check("ride: the head keeps its place in the turning frame",
        dist(in_ride(ZPoint(0.6, 1.5, 0.1)), head_in_ride));

  // One hand carries the scene rigidly and keeps it level.
  const ZTrans h1 = pose(0.2, 1.2, -0.4, 0.1), h2 = pose(0.35, 1.3, -0.3, 0.4);
  const ZTrans* hands[2] = { &h1, 0 };
  rig.Grab(hands);
  ZTrans inv = rig.RefFromWorld();
  inv.Invert();
  const ZPoint under_hand = apply(inv, ZPoint(0.2, 1.2, -0.4));
  hands[0] = &h2;
  rig.Grab(hands);
  check("grab: the scene follows the hand",
        dist(apply(rig.RefFromWorld(), under_hand), ZPoint(0.35, 1.3, -0.3)));
  // The ridden frame's up was the reference space's up since recentering.
  ZPoint up = rotate(rig.RefFromWorld(), ZPoint(ride.CM(0, 2), ride.CM(1, 2), ride.CM(2, 2)));
  up.Normalize();
  check("grab: the scene stays level", dist(up, ZPoint(0, 1, 0)));

  // Two hands scale by their distance.
  const ZTrans l1 = pose(-0.2, 1.2, -0.4, 0), r1 = pose(0.2, 1.2, -0.4, 0);
  const ZTrans l2 = pose(-0.4, 1.2, -0.4, 0), r2 = pose(0.4, 1.2, -0.4, 0);
  const Double_t s0 = rig.Scale();
  const ZTrans* two[2] = { &l1, &r1 };
  rig.Grab(two);
  two[0] = &l2; two[1] = &r2;
  rig.Grab(two);
  check("two hands: twice the distance, twice the scale", std::abs(rig.Scale() - 2 * s0));
  const ZTrans* none[2] = { 0, 0 };
  rig.Grab(none);

  // Two hands turn the scene about their midpoint, and back the same way;
  // let go and take again, and turning back restores it too.
  {
    XrRig t(rig);
    const ZPoint w(3, -2, 1);
    const ZPoint p0 = apply(t.RefFromWorld(), w);
    auto pair = [](Double_t a, const ZTrans*& l, const ZTrans*& r, ZTrans& ls, ZTrans& rs)
    {
      ls = pose(-0.2 * std::cos(a), 1.2, -0.4 + 0.2 * std::sin(a), 0);
      rs = pose( 0.2 * std::cos(a), 1.2, -0.4 - 0.2 * std::sin(a), 0);
      l = &ls; r = &rs;
    };
    ZTrans ls, rs;
    const ZTrans* h[2];
    pair(0, h[0], h[1], ls, rs);   t.Grab(h);
    pair(1, h[0], h[1], ls, rs);   t.Grab(h);
    const ZPoint p1 = apply(t.RefFromWorld(), w);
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
    const ZPoint p2 = apply(t.RefFromWorld(), w);
    h[1] = 0;                      t.Grab(h);
    check("two hands: one lets go, no jump", dist(apply(t.RefFromWorld(), w), p2));
    t.Grab(none);
  }

  // Flying with the gaze pitched down stays level.
  ZTrans down = pose(0.6, 1.5, 0.1, 0.5);
  down.RotateLF(2, 3, -0.6);
  const ZPoint far(30, -20, 7);
  const Double_t y0 = apply(rig.RefFromWorld(), far).y;
  const Float_t push[4] = { 0.3f, 1, 0, 0 };
  for (int i = 0; i < 30; ++i) rig.Fly(down, push, 0.02);
  check("fly: level, no change in height", std::abs(apply(rig.RefFromWorld(), far).y - y0));

  // Realigning keeps the head's world point and the scale, and faces the
  // ridden frame along the gaze.
  head = pose(0.1, 1.6, 0.4, -1.1);
  rig.Follow(look_of(ride), head);
  inv = rig.RefFromWorld();
  inv.Invert();
  const ZPoint under_head2 = apply(inv, ZPoint(0.1, 1.6, 0.4));
  const Double_t s1 = rig.Scale();
  rig.Realign();
  rig.Follow(look_of(ride), head);
  const ZPoint h = apply(rig.RefFromWorld(), under_head2);
  check("realign: the head stays over its world point", std::hypot(h.x - 0.1, h.z - 0.4));
  check("realign: the scale", std::abs(rig.Scale() - s1));
  fwd = rotate(rig.RefFromWorld(), ZPoint(ride.CM(0, 0), ride.CM(1, 0), ride.CM(2, 0)));
  fwd.y = 0;
  fwd.Normalize();
  check("realign: forward along the gaze", dist(fwd, ZPoint(-std::sin(-1.1), 0, -std::cos(-1.1))));

  // A ridden frame that pitches as it moves: riding keeps its up as the
  // reference space's up; level mode keeps the up of recentering.
  XrRig ridden(0.2), level(0.2);
  level.SetLevel(true);
  ZTrans car;
  car.SetBaseVec(4, ZPoint(3, 1, 0));
  const ZPoint world_up(0, 0, 1);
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
  up = rotate(ridden.RefFromWorld(), ZPoint(car.CM(0, 2), car.CM(1, 2), car.CM(2, 2)));
  up.Normalize();
  check("ride: the frame's up stays up", dist(up, ZPoint(0, 1, 0)));
  up = rotate(level.RefFromWorld(), world_up);
  up.Normalize();
  check("level: the world's up stays up", dist(up, ZPoint(0, 1, 0)));

  printf("xr_rig: %s\n", n_failed ? "FAILED" : "all passed");
}
