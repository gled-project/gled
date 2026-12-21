// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLDrawCensus.h"
#include "GLStateStats.h"

#include <cstdlib>
#include <cxxabi.h>
#include <mutex>
#include <set>
#include <typeinfo>

#ifdef GLED_RNR_INSTRUMENTS

using namespace gled;
using enum RnrDriver::CensusKind_e;
using enum RnrDriver::CensusOutcome_e;

namespace
{
  // The censuses that print at exit; the mutex of the counts published for RnrCensus. The names of the columns, by
  // CensusCol_e up to the fallback reasons.
  std::set<GLDrawCensus*>& censuses()     { static std::set<GLDrawCensus*> s; return s; }
  std::mutex&              census_mutex() { static std::mutex m; return m; }
  const char* const s_census_cols[] = { "draws", "taken", "renderables", "fallback", "declined", "without", "off",
                                        "listed", "mixed", "old", "emitting", "prims", "transparent", "other",
                                        "other-prims" };
  const char* const s_census_outside = "(outside-ops)";
}

GLDrawCensus::GLDrawCensus(GLRnrDriver& rd) : fRD(rd)
{
  const char* census = getenv("GLED_RNR_CENSUS");
  mCensusEvery   = census ? std::max(atoi(census), 0) : 0;
  mCensusAsked   = -1;
  bCensusOn      = mCensusEvery > 0;
  mCensusId      = 0;
  mCensusQuery   = -1;
  std::fill(mCensusRenders, mCensusRenders + 2, 0);
  std::fill(mCensusPure,    mCensusPure + 2,    0);
  std::fill(mCensusPicks,   mCensusPicks + 2,   0);
  std::fill(mCensusItems,   mCensusItems + 2,   0);
  std::fill(mCensusBatches, mCensusBatches + 2, 0);
  std::fill(mCensusPubTot,  mCensusPubTot + 5,  0);
  mBatchesInRender = 0;
  if (mCensusEvery > 0)
  {
    static int s_count = 0;
    if (s_count == 0)
    {
      censuses(); // Made first, so destroyed after the handler has run.
      std::atexit(print_at_exit);
    }
    mCensusId = s_count++;
    censuses().insert(this);
  }
}

GLDrawCensus::~GLDrawCensus()
{
  if (mCensusEvery > 0)
  {
    print(true);
    censuses().erase(this);
  }
}

Int_t GLDrawCensus::census_class(A_Rnr* rnr)
{
  GledNS::ClassInfo *ci = rnr && rnr->fImg ? rnr->fImg->GetCI() : 0;
  auto i = mCensusIdx.find(ci);
  if (i != mCensusIdx.end()) return i->second;
  CensusClass k;
  k.fCI = ci;
  if (ci)
  {
    int   st = 0;
    char *dm = abi::__cxa_demangle(typeid(*rnr).name(), 0, 0, &st);
    TString n(st == 0 && dm ? dm : typeid(*rnr).name());
    free(dm);
    if (n.BeginsWith("gled::")) n.Remove(0, 6);
    if (n != ci->fName + "_GL_Rnr") k.fRnrName = n;
  }
  mCensusIdx[ci] = mCensusClasses.size();
  mCensusClasses.push_back(k);
  return mCensusClasses.size() - 1;
}

void GLDrawCensus::Suspend()
{
  // Query commands in a display-list compile would be compiled; the query open goes on, the list draws nothing.
  if (mCensusQuery < 0 || fRD.bInDLRebuild) return;
  glEndQuery(GL_PRIMITIVES_GENERATED);
  mCensusQuery = -1;
}

void GLDrawCensus::Resume()
{
  // A draw op is measured from its old draw on: Fabricate draws renderables.
  if (mCensusQuery >= 0 || fRD.bInDLRebuild || mCensusFrames.empty()) return;
  CensusFrame &f = mCensusFrames.back();
  if (f.bListed || (f.fKind == CK_Draw && ! f.bOld)) return;
  if (f.fRec < 0)
  {
    f.fRec = mCensusRecs.size();
    mCensusRecs.push_back({ f.fClass, f.fKind == CK_Draw, 0 });
  }
  const GLuint q = fRD.next_query();
  glBeginQuery(GL_PRIMITIVES_GENERATED, q);
  mCensusQueries.push_back({ f.fRec, q });
  mCensusQuery = mCensusFrames.size() - 1;
}

void GLDrawCensus::Push(A_Rnr* rnr, CensusKind_e kind)
{
  Suspend();
  mCensusFrames.push_back({ census_class(rnr), -1, (UChar_t) kind, (UChar_t) CO_Taken, false, (bool) fRD.bInDLRebuild,
                            0, 0, 0 });
  Resume();
}

void GLDrawCensus::Pop()
{
  if (mCensusQuery == (Int_t) mCensusFrames.size() - 1) Suspend();
  const CensusFrame f = mCensusFrames.back();
  mCensusFrames.pop_back();
  if (f.fKind == CK_Draw)
  {
    CensusCounts &c = mCensusClasses[f.fClass].fRender;
    ++c[CC_Draws];
    c[CC_Renderables] += f.fRenderables;
    c[CC_Transparent] += f.fTransparent;
    if (f.bListed)
    {
      ++c[CC_Listed];
    }
    else
    {
      switch (f.fOutcome)
      {
        case CO_Taken:      ++c[CC_Taken]; break;
        case CO_Fabricated: ++c[f.fFallbacks ? CC_Fallback : CC_Declined]; break;
        case CO_Without:    ++c[CC_Without]; break;
        case CO_Off:        ++c[CC_Off]; break;
      }
      if (f.bOld) ++c[CC_Old];
    }
    // A part that fell back in a draw taken is lost; a part drawn in a draw that fell back is drawn twice.
    if (f.fOutcome == CO_Taken ? f.fFallbacks > 0 : f.fRenderables > 0) ++c[CC_Mixed];
  }
  Resume();
}

void GLDrawCensus::Outcome(CensusOutcome_e o)
{
  CensusFrame &f = mCensusFrames.back();
  f.fOutcome = o;
  if (o == CO_Taken) return;
  f.bOld = true;
  Resume();
}

void GLDrawCensus::BeginRender()
{
  mBatchesInRender = 0;
  const Int_t asked = mCensusAsked.exchange(-1);
  if (asked >= 0) bCensusOn = asked;
  fRD.bCensus = false;
  if ( ! bCensusOn || ! fRD.bCountedRender) return;
  if (fRD.bInPicking)
  {
    ++mCensusPicks[0];
    ++mCensusPicks[1];
    return;
  }
  if ((fRD.mStateStats && fRD.mStateStats->On()) || ! GLEW_VERSION_3_0)
  {
    printf("GLRnrDriver GLED_RNR_CENSUS needs GL 3.0 for GL_PRIMITIVES_GENERATED, and GLED_RNR_STATE_STATS off, "
           "which uses the same queries; off.\n");
    bCensusOn = false;
    return;
  }
  fRD.bCensus        = true;
  mCensusFrames.clear();
  mCensusRecs.clear();
  mCensusQueries.clear();
  mCensusQuery       = -1;
  fRD.mQueryPoolUsed = 0;
  // What the pupil and the driver draw between the ops.
  Push(0, CK_Mod);
}

void GLDrawCensus::EndRender()
{
  if ( ! bCensusOn) return;
  if (fRD.bCensus)
  {
    while ( ! mCensusFrames.empty()) Pop();
    fRD.bCensus = false;
    for (auto &[rec, q] : mCensusQueries)
    {
      GLuint n = 0;
      glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
      mCensusRecs[rec].fPrims += n;
    }
    ULong64_t prims = 0;
    for (const CensusRec &r : mCensusRecs)
    {
      CensusCounts &c = mCensusClasses[r.fClass].fRender;
      if (r.fPrims > 0) ++c[r.bOld ? CC_OldEmitting : CC_OtherEmitting];
      c[r.bOld ? CC_OldPrims : CC_OtherPrims] += r.fPrims;
      prims += r.fPrims;
    }
    for (CensusClass &k : mCensusClasses)
    {
      for (int i = 0; i < CC_N; ++i)
      {
        k.fWindow[i] += k.fRender[i];
        k.fAll[i]    += k.fRender[i];
      }
      k.fRender.fill(0);
    }
    ++mCensusRenders[0];
    ++mCensusRenders[1];
    for (int w = 0; w < 2; ++w)
    {
      mCensusItems[w]   += fRD.mRenderQueue.size();
      mCensusBatches[w] += mBatchesInRender;
    }
    if (prims == 0)
    {
      ++mCensusPure[0];
      ++mCensusPure[1];
    }
    if (mCensusEvery > 0 && mCensusRenders[0] >= (ULong64_t) mCensusEvery)
    {
      print(false);
      for (CensusClass &k : mCensusClasses) k.fWindow.fill(0);
      mCensusRenders[0] = mCensusPure[0] = mCensusPicks[0] = mCensusItems[0] = mCensusBatches[0] = 0;
    }
  }
  std::lock_guard<std::mutex> lock(census_mutex());
  for (const CensusClass &k : mCensusClasses) mCensusPub[k.fCI ? k.fCI->fName : TString(s_census_outside)] = k.fAll;
  mCensusPubTot[0] = mCensusRenders[1];
  mCensusPubTot[1] = mCensusPure[1];
  mCensusPubTot[2] = mCensusPicks[1];
  mCensusPubTot[3] = mCensusItems[1];
  mCensusPubTot[4] = mCensusBatches[1];
}

void GLDrawCensus::print(bool all)
{
  const int       w = all ? 1 : 0;
  const ULong64_t n = mCensusRenders[w];
  if (n == 0) return;
  const Double_t r = n;
  auto counts = [&](const CensusClass& k) -> const CensusCounts& { return all ? k.fAll : k.fWindow; };
  CensusCounts t {};
  for (const CensusClass &k : mCensusClasses)
    for (int i = 0; i < CC_N; ++i) t[i] += counts(k)[i];

  const char *what = all ? "census over all renders" : "census";
  printf("GLRnrDriver %s, driver %d, %llu renders, per render: draw ops %.1f, taken %.1f, renderables %.1f, in the "
         "transparent pass %.1f, fallback %.1f, declined %.1f, without Fabricate %.1f, path off %.1f, in a list "
         "compile %.1f, mixed %.1f; old draws %.1f, emitting %.1f, primitives %.0f; other ops emitting %.1f, "
         "primitives %.0f; render queue items %.1f in %.1f batches; pure renders %llu; pick renders "
         "not counted %llu\n", what, mCensusId,
         (unsigned long long) n,
         t[CC_Draws] / r, t[CC_Taken] / r, t[CC_Renderables] / r, t[CC_Transparent] / r, t[CC_Fallback] / r,
         t[CC_Declined] / r, t[CC_Without] / r, t[CC_Off] / r, t[CC_Listed] / r, t[CC_Mixed] / r, t[CC_Old] / r,
         t[CC_OldEmitting] / r, t[CC_OldPrims] / r, t[CC_OtherEmitting] / r, t[CC_OtherPrims] / r,
         mCensusItems[w] / r, mCensusBatches[w] / r,
         (unsigned long long) mCensusPure[w],
         (unsigned long long) mCensusPicks[w]);
  TString fallbacks;
  for (int i = 0; i < GLRnrDriver::FR_N; ++i)
    if (t[CC_FallbackReason + i] > 0)
      fallbacks += TString::Format(" %s %.1f", GLRnrDriver::FallbackName(i), t[CC_FallbackReason + i] / r);
  printf("GLRnrDriver %s fallbacks, driver %d, per render:%s\n", what, mCensusId,
         fallbacks.IsNull() ? " none" : fallbacks.Data());

  // By glass name, the code outside the ops first.
  std::vector<const CensusClass*> v;
  for (const CensusClass &k : mCensusClasses)
    if (std::any_of(counts(k).begin(), counts(k).end(), [](ULong64_t x) { return x > 0; })) v.push_back(&k);
  std::sort(v.begin(), v.end(), [](const CensusClass* a, const CensusClass* b)
            { return ! a->fCI ? b->fCI != 0 : b->fCI && a->fCI->fName < b->fCI->fName; });
  for (const CensusClass *k : v)
  {
    const CensusCounts &c = counts(*k);
    TString l = TString::Format("GLRnrDriver %s-class %d %-22s draws %6.1f taken %6.1f renderables %6.1f transparent "
                                "%5.1f fallback %6.1f declined %6.1f without %6.1f off %6.1f listed %5.1f old %6.1f "
                                "emitting %6.1f prims %8.0f other %5.1f prims %7.0f", all ? "census-all" : "census",
                                mCensusId, k->fCI ? k->fCI->fName.Data() : s_census_outside, c[CC_Draws] / r,
                                c[CC_Taken] / r, c[CC_Renderables] / r, c[CC_Transparent] / r, c[CC_Fallback] / r,
                                c[CC_Declined] / r, c[CC_Without] / r, c[CC_Off] / r, c[CC_Listed] / r, c[CC_Old] / r,
                                c[CC_OldEmitting] / r, c[CC_OldPrims] / r, c[CC_OtherEmitting] / r,
                                c[CC_OtherPrims] / r);
    if (c[CC_Mixed] > 0) l += TString::Format(" mixed %.1f", c[CC_Mixed] / r);
    bool by = false;
    for (int i = 0; i < GLRnrDriver::FR_N; ++i)
    {
      if (c[CC_FallbackReason + i] == 0) continue;
      l += TString::Format("%s %s %.1f", by ? "" : " fallback-by", GLRnrDriver::FallbackName(i),
                           c[CC_FallbackReason + i] / r);
      by = true;
    }
    if ( ! k->fRnrName.IsNull()) l += " rnr " + k->fRnrName;
    printf("%s\n", l.Data());
  }
}

void GLDrawCensus::print_at_exit()
{
  for (GLDrawCensus *c : censuses()) c->print(true);
}

ULong64_t GLDrawCensus::Count(const char* glass, const char* what)
{
  const TString w(what);
  const bool    all = ! glass || ! glass[0];
  Int_t col = -1;
  for (int i = 0; i < CC_FallbackReason; ++i) if (w == s_census_cols[i]) col = i;
  for (int i = 0; i < GLRnrDriver::FR_N; ++i) if (w == GLRnrDriver::FallbackName(i)) col = CC_FallbackReason + i;
  std::lock_guard<std::mutex> lock(census_mutex());
  const char *tots[5] = { "renders", "pure", "picks", "items", "batches" };
  for (int i = 0; i < 5 && all; ++i)
    if (w == tots[i]) return mCensusPubTot[i];
  if (col < 0)
  {
    printf("GLRnrDriver::CensusCount no count '%s'.\n", what);
    return 0;
  }
  ULong64_t n = 0;
  for (auto &[g, c] : mCensusPub)
    if (all || g == glass) n += c[col];
  return n;
}

void GLDrawCensus::CountFallback(Int_t reason)
{
  CensusFrame &f = mCensusFrames.back();
  ++f.fFallbacks;
  ++mCensusClasses[f.fClass].fRender[CC_FallbackReason + reason];
}

void GLDrawCensus::CountRenderable()
{
  ++mCensusFrames.back().fRenderables;
}

void GLDrawCensus::CountTransparent()
{
  ++mCensusFrames.back().fTransparent;
}

#endif
