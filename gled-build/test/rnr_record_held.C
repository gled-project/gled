// Prints how the nodes that a headset's hands hold follow the hands, from the headset parts of a render record, the
// file that PupilInfo's RnrRecordFile names: the missed displays, the kinks of the hands' grip poses while they move,
// and for each held node and eye the lag in frames of the drawn transform behind the sent ones and the distance between
// the drawn and the sent position in mm. It checks its inputs first. See test/README.md.
//   root -l -b -q '$GLEDSYS/test/rnr_record_held.C("record.root")'
R__LOAD_LIBRARY(libGledCore)

#include <Stones/RnrRecord.h>
#include <ROOT/RDataFrame.hxx>
#include <ROOT/RNTupleReader.hxx>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <map>
#include <set>
#include <vector>

namespace
{
  using ROOT::VecOps::RVec;
  using namespace gled;

  // The longest lag looked for, in frames with a send; a drawn transform older than that counts as unmatched.
  const int rrh_max_lag = 5;

  // The value at the nearest rank of fraction q of the values; 0 for none.
  double rrh_quantile(std::vector<double> v, double q)
  {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t k = std::max<size_t>(1, (size_t) std::ceil(q * v.size()));
    return v[std::min(k, v.size()) - 1];
  }

  HVectorD rrh_pos(const HTransD& t) { return HVectorD(t.CM(0, 3), t.CM(1, 3), t.CM(2, 3)); }

  // Whether two transforms agree in their rotation and translation, to rounding.
  bool rrh_same(const HTransD& a, const HTransD& b)
  {
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 4; ++j)
        if (std::abs(a.CM(i, j) - b.CM(i, j)) > 1e-9) return false;
    return true;
  }

  // Whether a transform is a rotation and a translation: its axes of unit length, and its determinant 1.
  bool rrh_rigid(const HTransD& t)
  {
    double det = 0;
    for (int j = 0; j < 3; ++j)
    {
      const int j1 = (j + 1) % 3, j2 = (j + 2) % 3;
      det += t.CM(0, j) * (t.CM(1, j1) * t.CM(2, j2) - t.CM(1, j2) * t.CM(2, j1));
      const double len = std::sqrt(t.CM(0, j) * t.CM(0, j) + t.CM(1, j) * t.CM(1, j) + t.CM(2, j) * t.CM(2, j));
      if (std::abs(len - 1) > 1e-6) return false;
    }
    return std::abs(det - 1) < 1e-6;
  }

  // One eye's numbers for one held node, over the frames the hold sent a transform in.
  struct RrhEye
  {
    int    fLag[rrh_max_lag + 2] = {};  // Frames with each lag; the last one counts the unmatched.
    int    fMeasured = 0, fChanges = 0, fLast = -1;
    std::vector<double> fErr, fErrPct;  // The drawn position's distance from the sent one, in mm and in % of the step.
  };

  // The numbers of one held node, gathered over the frames it is held in.
  struct RrhNode
  {
    int    fHand = 0;
    bool   bLaser = false;
    int    fFrames = 0, fSent = 0;
    std::deque<HTransD> fHistory;        // The transforms sent in this hold, the latest first.
    RrhEye fEye[2];
    int    fSame = 0, fLeftBehind = 0, fRightBehind = 0;  // Frames in which both eyes have a lag.
  };
}

void rnr_record_held(const char* file)
{
  // The RNTuple's description names the pupil, the build and the start time; the reader also tells a missing file.
  try
  {
    auto reader = ROOT::RNTupleReader::Open("RnrRecord", file);
    printf("%s: %s\n", file, reader->GetDescriptor().GetDescription().c_str());
  }
  catch (const std::exception& e)
  {
    printf("rnr_record_held: no render record in '%s': %s\n", file, e.what());
    return;
  }

  // The frames' headset parts, and the kind and eye of each render. Taking them runs the event loop once.
  ROOT::RDataFrame df("RnrRecord", file);
  auto parts   = df.Take<RVec<RnrRecord::Headset>>("frame.fHeadset");
  auto kinds   = df.Take<RVec<std::uint8_t>>("frame.fRenders.fKind");
  auto eyes    = df.Take<RVec<std::uint8_t>>("frame.fRenders.fEye");
  const size_t nf = parts->size();
  // Frame k's headset part, or null outside a headset session.
  auto part = [&](size_t k) { return (*parts)[k].empty() ? nullptr : &(*parts)[k][0]; };

  // The inputs: every headset frame has its display time, no other frame renders eyes or the panel, a held node's sent
  // transform is rigid, and a held node is drawn by each eye that rendered in its frame.
  size_t n_headset = 0, no_time = 0, stray = 0, held_frames = 0, not_rigid = 0, drawn = 0, not_drawn = 0;
  size_t drawn_unrendered = 0;
  for (size_t k = 0; k < nf; ++k)
  {
    bool eye_drew[2] = { false, false }, xr = false;
    for (size_t i = 0; i < (*kinds)[k].size(); ++i)
    {
      const int kind = (*kinds)[k][i];
      if (kind == RnrRecord::K_Eye && (*eyes)[k][i] < 2) eye_drew[(*eyes)[k][i]] = true;
      if (kind == RnrRecord::K_Eye || kind == RnrRecord::K_Panel) xr = true;
    }
    if ( ! part(k))
    {
      if (xr) ++stray;
      continue;
    }
    ++n_headset;
    const RnrRecord::Headset &h = *part(k);
    if (h.fDisplayPeriod <= 0 || h.fDisplayTime <= 0) ++no_time;
    for (const RnrRecord::Held &x : h.fHeld)
    {
      ++held_frames;
      if ( ! rrh_rigid(x.fSent)) ++not_rigid;
      for (int e = 0; e < 2; ++e)
      {
        if (eye_drew[e]) ++(x.bDrawn[e] ? drawn : not_drawn);
        else if (x.bDrawn[e]) ++drawn_unrendered;
      }
    }
  }
  printf("inputs: %zu frames, %zu headset frames, %zu of them without a display time; %zu other frames with eye or "
         "panel renders\n", nf, n_headset, no_time, stray);
  printf("inputs: held nodes summed over the frames %zu, %zu sent transforms not rigid; drawn in %zu of %zu eye "
         "renders per held node, %zu drawn without one\n", held_frames, not_rigid, drawn, drawn + not_drawn,
         drawn_unrendered);
  const bool inputs_ok = n_headset > 0 && no_time == 0 && stray == 0 && not_rigid == 0 && not_drawn == 0 &&
                         drawn_unrendered == 0;
  printf("inputs: %s\n", inputs_ok ? "ok" : "NOT ok, the numbers below may mislead");
  if (n_headset == 0) return;

  // Missed displays: the predicted display time stepped by more than 1.5 periods from one headset frame to the next.
  // The missed periods are the step in periods, rounded, less one.
  size_t steps = 0, missed = 0;
  long long first = -1, prev = -1;
  for (size_t k = 0; k < nf; ++k)
  {
    if ( ! part(k)) continue;
    const RnrRecord::Headset &h = *part(k);
    if (prev >= 0 && h.fDisplayPeriod > 0 && h.fDisplayTime - prev > 1.5 * h.fDisplayPeriod)
    {
      ++steps;
      missed += std::lround((double) (h.fDisplayTime - prev) / h.fDisplayPeriod) - 1;
    }
    if (first < 0) first = h.fDisplayTime;
    prev = h.fDisplayTime;
  }
  const double span = 1e-9 * (prev - first);
  printf("displays over %.2f s: %zu steps over 1.5 periods, %zu displays missed, %.2f per second\n", span, steps,
         missed, span > 0 ? missed / span : 0.0);

  // A kink is the distance of a grip position from the point between its neighbours at its time, counted while the
  // hand moves faster than 2 cm/s. A kink over 20 mm counts as a jump, such as lost tracking or the harness's hands
  // appearing at their places.
  for (int hand = 0; hand < 2; ++hand)
  {
    std::vector<const Datum*> d;
    for (size_t k = 0; k < nf; ++k)
      if (part(k)) d.push_back(&part(k)->fData[hand]);
    std::vector<double> kinks;
    double moving = 0;
    size_t over1 = 0, over2 = 0, jumps = 0;
    for (size_t i = 1; i + 1 < d.size(); ++i)
    {
      const Datum &a = *d[i - 1], &b = *d[i], &c = *d[i + 1];
      if ( ! a.Valid(0) || ! b.Valid(0) || ! c.Valid(0) || b.fTime <= a.fTime || c.fTime <= b.fTime) continue;
      const double dt = 1e-9 * (c.fTime - a.fTime), f = (double) (b.fTime - a.fTime) / (c.fTime - a.fTime);
      const HVectorD pa = rrh_pos(a.fPose[0]), pb = rrh_pos(b.fPose[0]), pc = rrh_pos(c.fPose[0]);
      HVectorD q = pc;
      q -= pa;
      if (q.Mag() / dt <= 0.02) continue;
      q *= f;
      q += pa;
      const double kink = 1000 * pb.Distance(q);
      moving += 0.5 * dt;
      if (kink > 20)
      {
        ++jumps;
        continue;
      }
      kinks.push_back(kink);
      if (kink > 1) ++over1;
      if (kink > 2) ++over2;
    }
    printf("%s hand: moving %.2f s; kinks over 1 mm %zu, %.2f per second, over 2 mm %zu, %.2f per second; median %.3f "
           "mm, p95 %.3f mm, max %.3f mm; jumps %zu\n", hand ? "right" : "left", moving, over1,
           moving > 0 ? over1 / moving : 0.0, over2, moving > 0 ? over2 / moving : 0.0, rrh_quantile(kinks, 0.5),
           rrh_quantile(kinks, 0.95), rrh_quantile(kinks, 1), jumps);
  }

  // In the frames with a send, an eye's lag is the smallest j for which its drawn transform equals the one sent j sends
  // before. A node not held in a frame starts its history anew.
  std::map<UInt_t, RrhNode> nodes;
  for (size_t k = 0; k < nf; ++k)
  {
    if ( ! part(k)) continue;
    const RnrRecord::Headset &h = *part(k);
    std::set<UInt_t> held;
    for (const RnrRecord::Held &x : h.fHeld)
    {
      held.insert(x.fId);
      RrhNode &n = nodes[x.fId];
      n.fHand  = x.fHand;
      n.bLaser = x.bLaser;
      ++n.fFrames;
      if ( ! x.bSent) continue;
      ++n.fSent;
      n.fHistory.push_front(x.fSent);
      if (n.fHistory.size() > rrh_max_lag + 1) n.fHistory.pop_back();
      int lag[2] = { -1, -1 };
      for (int e = 0; e < 2; ++e)
      {
        if ( ! x.bDrawn[e]) continue;
        RrhEye &E = n.fEye[e];
        int j = 0;
        while (j < (int) n.fHistory.size() && ! rrh_same(x.fDrawn[e], n.fHistory[j])) ++j;
        if (j == (int) n.fHistory.size()) j = rrh_max_lag + 1;
        ++E.fLag[j];
        ++E.fMeasured;
        if (E.fLast >= 0 && j != E.fLast) ++E.fChanges;
        E.fLast = lag[e] = j;
        const double err = 1000 * h.fMetresPerUnit * rrh_pos(x.fDrawn[e]).Distance(rrh_pos(x.fSent));
        E.fErr.push_back(err);
        if (n.fHistory.size() > 1)
        {
          const double step = 1000 * h.fMetresPerUnit * rrh_pos(n.fHistory[0]).Distance(rrh_pos(n.fHistory[1]));
          if (step > 1e-6) E.fErrPct.push_back(100 * err / step);
        }
      }
      if (lag[0] >= 0 && lag[1] >= 0)
      {
        if      (lag[0] == lag[1]) ++n.fSame;
        else if (lag[0] >  lag[1]) ++n.fLeftBehind;
        else                       ++n.fRightBehind;
      }
    }
    for (auto &[id, n] : nodes)
    {
      if (held.count(id)) continue;
      n.fHistory.clear();
      n.fEye[0].fLast = n.fEye[1].fLast = -1;
    }
  }

  if (nodes.empty()) printf("no held nodes\n");
  printf("the drawn error in mm assumes that the held node's parent is not scaled against gled's world\n");
  for (auto &[id, n] : nodes)
  {
    printf("node %u, %s %s: held in %d frames, sent in %d\n", id, n.fHand ? "right" : "left",
           n.bLaser ? "laser" : "hand", n.fFrames, n.fSent);
    for (int e = 0; e < 2; ++e)
    {
      const RrhEye &E = n.fEye[e];
      if (E.fMeasured == 0)
      {
        printf("  eye %d: not drawn in a frame with a send\n", e);
        continue;
      }
      printf("  eye %d: lag in %d frames:", e, E.fMeasured);
      for (int j = 0; j <= rrh_max_lag; ++j)
        if (E.fLag[j]) printf(" %d: %d,", j, E.fLag[j]);
      printf(" unmatched: %d; changes %d times (%.1f%% of the frames)\n", E.fLag[rrh_max_lag + 1], E.fChanges,
             100.0 * E.fChanges / E.fMeasured);
      printf("  eye %d: drawn error median %.3f mm, p95 %.3f mm, max %.3f mm; of the step median %.1f%%, p95 %.1f%%, "
             "max %.1f%%\n", e, rrh_quantile(E.fErr, 0.5), rrh_quantile(E.fErr, 0.95), rrh_quantile(E.fErr, 1),
             rrh_quantile(E.fErrPct, 0.5), rrh_quantile(E.fErrPct, 0.95), rrh_quantile(E.fErrPct, 1));
    }
    const int both = n.fSame + n.fLeftBehind + n.fRightBehind;
    if (both > 0)
      printf("  both eyes in %d frames: the same lag in %d, the left one behind in %d, the right one behind in %d\n",
             both, n.fSame, n.fLeftBehind, n.fRightBehind);
  }
}
