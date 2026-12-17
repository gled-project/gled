// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLStateStats.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <numeric>
#include <set>

#ifdef GLED_RNR_INSTRUMENTS

using namespace gled;

namespace
{
  // The pupils are not deleted at exit, so their drivers print the top render states then.
  std::set<GLStateStats*>& state_stats() { static std::set<GLStateStats*> s; return s; }
}

GLStateStats::GLStateStats(GLRnrDriver& rd, Int_t n) : fRD(rd)
{
  mStateStatsEvery = n;
  mStateStatsN = mStateStatsId = 0;
  std::fill(mStateStatsSums, mStateStatsSums + 14, 0);
  bQueryOpen = false;
  static int s_count = 0;
  if (s_count == 0)
  {
    state_stats(); // Made first, so destroyed after the handler has run.
    std::atexit(print_at_exit);
  }
  mStateStatsId = s_count++;
  state_stats().insert(this);
}

GLStateStats::~GLStateStats()
{
  print_top();
  state_stats().erase(this);
}

bool GLStateStats::BeginRender()
{
  if (mStateStatsEvery <= 0 || fRD.bInPicking) return false;
  if ( ! GLEW_VERSION_3_0)
  {
    printf("GLRnrDriver GLED_RNR_STATE_STATS needs GL 3.0 for GL_PRIMITIVES_GENERATED; off.\n");
    mStateStatsEvery = 0;
    return false;
  }
  mDrawsMeasured.clear();
  mDrawQueries.clear();
  mDrawsOpen.clear();
  mRenderStatePushers.clear();
  mRenderStateByRnrIds.clear();
  fRD.mQueryPoolUsed = 0;
  return true;
}

void GLStateStats::MeasureDraw(A_Rnr* rnr, bool after)
{
  if ( ! after)
  {
    // A display-list compile draws nothing; the query of a draw around it goes on.
    const Int_t rs = fRD.bInDLRebuild ? -1 : fRD.mStateTracker.CurrentRenderState();
    if (rs < 0) { mDrawsOpen.push_back(-1); return; }
    if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
    if (rs >= (Int_t) mRenderStatePushers.size()) mRenderStatePushers.resize(rs + 1);
    if (mRenderStatePushers[rs].IsNull()) mRenderStatePushers[rs] = render_state_pushers();
    // What the serials of the lamps over-count: the render state's stack numbers with the lamps' renderers.
    mRenderStateBytes.assign(reinterpret_cast<const char*>(fRD.mStateTracker.mRenderStateKey.data()),
                             (fRD.mStateTracker.mRenderStateKey.size() - 1) * sizeof(Int_t));
    for (Int_t i = 0; i < fRD.mMaxLamps; ++i)      AppendBytes(mRenderStateBytes, fRD.mLamps[i]);
    for (Int_t i = 0; i < fRD.mMaxClipPlanes; ++i) AppendBytes(mRenderStateBytes, fRD.mClipPlanes[i]);
    const Int_t by_rnr = mRenderStateByRnrIds.emplace(mRenderStateBytes, mRenderStateByRnrIds.size()).first->second;
    const Int_t d = mDrawsMeasured.size();
    mDrawsMeasured.push_back({ rs, by_rnr, rnr->fImg->GetCI(), 0, true });
    mDrawsOpen.push_back(d);
    begin_draw_query(d);
    return;
  }
  if (mDrawsOpen.empty()) return;
  const Int_t d = mDrawsOpen.back();
  mDrawsOpen.pop_back();
  if (d < 0) return;
  if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
  // Queries of a target cannot nest: the draw this one was called in counts on in a new one.
  for (auto i = mDrawsOpen.rbegin(); i != mDrawsOpen.rend(); ++i)
    if (*i >= 0) { begin_draw_query(*i); break; }
}

void GLStateStats::begin_draw_query(Int_t draw)
{
  const GLuint q = fRD.next_query();
  glBeginQuery(GL_PRIMITIVES_GENERATED, q);
  mDrawQueries.push_back({ draw, q });
  bQueryOpen = true;
}

void GLStateStats::CloseQueries()
{
  // Draws left open by a renderer that threw end here.
  if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
  mDrawsOpen.clear();
}

TString GLStateStats::render_state_pushers()
{
  // With the numbers of the render state's parts in brackets: an unscoped mod changes an entry, not its pusher.
  TString s;
  const Int_t ns = fRD.mStateTracker.mStateStacks.size();
  for (Int_t k = 0; k < ns; ++k)
  {
    const GLStateTracker::StateStack &f = fRD.mStateTracker.mStateStacks[k];
    ZGlass *p = f.fPushers[f.fTop];
    s += k ? ", " : "";
    s += f.fCI->fName + " ";
    s += p ? TString("'") + p->GetName() + "'" : TString("bottom");
    s += TString::Format(" [%d]", fRD.mStateTracker.mRenderStateKey[k]);
  }
  Int_t nl = 0, nc = 0;
  for (Int_t i = 0; i < fRD.mMaxLamps; ++i)      if (fRD.mLamps[i])      ++nl;
  for (Int_t i = 0; i < fRD.mMaxClipPlanes; ++i) if (fRD.mClipPlanes[i]) ++nc;
  s += TString::Format(", lamps %d, clip planes %d [%d]", nl, nc, fRD.mStateTracker.mRenderStateKey[ns]);
  return s;
}

void GLStateStats::EndRender()
{
  CloseQueries();
  fRD.bMeasureDraws = false;
  for (auto &[d, q] : mDrawQueries)
  {
    GLuint n = 0;
    glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
    mDrawsMeasured[d].fPrims += n;
  }

  // Over the emitting draws in the order drawn: changes of the render state and distinct render states, the same for
  // the pair of render state and glass class, and the runs of equal pairs; the render states by lamp renderer; the
  // draws in place.
  std::vector<UInt_t> per_state(mRenderStatePushers.size(), 0), per_by_rnr(mRenderStateByRnrIds.size(), 0);
  std::vector<UInt_t> per_state_in(mRenderStatePushers.size(), 0);
  std::set<std::pair<Int_t, GledNS::ClassInfo*>> pairs;
  UInt_t n = 0, changes = 0, states = 0, changes2 = 0, runs = 0, run = 0, longest = 0, changes_r = 0, states_r = 0;
  UInt_t n_in = 0, changes_in = 0, states_in = 0;
  ULong64_t prims = 0;
  const MeasuredDraw *prev = 0, *prev_in = 0;
  for (const MeasuredDraw &m : mDrawsMeasured)
  {
    if (m.fPrims == 0) continue;
    ++n;
    prims += m.fPrims;
    if (per_state[m.fRenderState]++ == 0) ++states;
    if (per_by_rnr[m.fRenderStateByRnr]++ == 0) ++states_r;
    if (prev && prev->fRenderStateByRnr != m.fRenderStateByRnr) ++changes_r;
    if (m.bInPlace)
    {
      ++n_in;
      if (per_state_in[m.fRenderState]++ == 0) ++states_in;
      if (prev_in && prev_in->fRenderState != m.fRenderState) ++changes_in;
      prev_in = &m;
    }
    pairs.insert({ m.fRenderState, m.fCI });
    const bool same_state = prev && prev->fRenderState == m.fRenderState;
    const bool same_pair  = same_state && prev->fCI == m.fCI;
    if (prev && ! same_state) ++changes;
    if (prev && ! same_pair)  ++changes2;
    if (same_pair) { ++run; } else { ++runs; run = 1; }
    longest = std::max(longest, run);
    prev = &m;
  }
  const Double_t v[14] = { (Double_t) mDrawsMeasured.size(), (Double_t) n, (Double_t) prims, (Double_t) changes,
                           (Double_t) states, (Double_t) changes2, (Double_t) pairs.size(), (Double_t) runs,
                           (Double_t) longest, (Double_t) changes_r, (Double_t) states_r, (Double_t) n_in,
                           (Double_t) changes_in, (Double_t) states_in };
  for (int i = 0; i < 14; ++i) mStateStatsSums[i] += v[i];

  std::vector<Int_t> order(per_state.size());
  std::iota(order.begin(), order.end(), 0);
  const size_t ntop = std::min<size_t>(10, order.size());
  std::partial_sort(order.begin(), order.begin() + ntop, order.end(), [&](Int_t a, Int_t b)
                    { return per_state[a] != per_state[b] ? per_state[a] > per_state[b] : a < b; });
  mStateStatsTop.clear();
  for (size_t k = 0; k < ntop && per_state[order[k]] > 0; ++k)
    mStateStatsTop.push_back(TString::Format("%u draws: %s", per_state[order[k]],
                                             mRenderStatePushers[order[k]].Data()));

  std::map<GledNS::ClassInfo*, std::pair<UInt_t, ULong64_t>> per_class;
  for (const MeasuredDraw &m : mDrawsMeasured)
  {
    if (m.fPrims == 0) continue;
    auto &c = per_class[m.fCI];
    ++c.first;
    c.second += m.fPrims;
  }
  std::vector<std::pair<GledNS::ClassInfo*, std::pair<UInt_t, ULong64_t>>> classes(per_class.begin(), per_class.end());
  std::sort(classes.begin(), classes.end(), [](const auto& x, const auto& y)
            { return x.second.second != y.second.second ? x.second.second > y.second.second : x.first->fName < y.first->fName; });
  mStateStatsByClass.clear();
  for (const auto &c : classes)
    mStateStatsByClass.push_back(TString::Format("%-24s %5u draws %9llu primitives", c.first->fName.Data(),
                                                 c.second.first, (unsigned long long) c.second.second));

  if (++mStateStatsN == mStateStatsEvery)
  {
    const Double_t *s = mStateStatsSums;
    const Int_t     r = mStateStatsN;
    printf("GLRnrDriver state stats, driver %d, %d renders, per render: draw ops %.1f, emitting %.1f, "
           "primitives %.0f, render-state changes %.1f, render states %.1f, render-state-class changes %.1f, "
           "render-state-classes %.1f, runs %.1f, longest run %.1f; lamps by renderer: render-state changes %.1f, "
           "render states %.1f; in place: emitting %.1f, render-state changes %.1f, render states %.1f\n",
           mStateStatsId, r, s[0] / r, s[1] / r, s[2] / r, s[3] / r, s[4] / r, s[5] / r, s[6] / r, s[7] / r,
           s[8] / r, s[9] / r, s[10] / r, s[11] / r, s[12] / r, s[13] / r);
    mStateStatsN = 0;
    std::fill(mStateStatsSums, mStateStatsSums + 14, 0);
  }
}

void GLStateStats::print_top()
{
  if (mStateStatsTop.empty()) return;
  printf("GLRnrDriver state stats, driver %d: the render states with the most emitting draws in the last render "
         "measured, with the mod on top of each state stack.\n", mStateStatsId);
  for (const TString &l : mStateStatsTop)
    printf("GLRnrDriver top-render-state %d %s\n", mStateStatsId, l.Data());
  for (const TString &l : mStateStatsByClass)
    printf("GLRnrDriver by-class %d %s\n", mStateStatsId, l.Data());
}

void GLStateStats::print_at_exit()
{
  for (GLStateStats *s : state_stats()) s->print_top();
}

void GLStateStats::TransparentItem(Int_t draw, Int_t& open)
{
  if (draw == open) return;
  if (bQueryOpen) { glEndQuery(GL_PRIMITIVES_GENERATED); bQueryOpen = false; }
  open = draw;
  if (open < 0) return;
  MeasuredDraw m = mDrawsMeasured[open];
  m.fPrims   = 0;
  m.bInPlace = false;
  mDrawsMeasured.push_back(m);
  begin_draw_query(mDrawsMeasured.size() - 1);
}

#endif
