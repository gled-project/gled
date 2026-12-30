// Prints the numbers of a render record, the file that PupilInfo's RnrRecordFile names: the frames, their durations
// and the intervals between their starts, and for each kind of render the CPU and GPU time of each phase at the median
// and the 99th percentile, and the times and the counts per render. The phases, times and counts are found in the
// dictionary of RnrRecord's structs, so a new float or unsigned integer field shows without a change here. See
// test/README.md.
//   root -l -b -q '$GLEDSYS/test/rnr_record_sum.C("record.root")'
R__LOAD_LIBRARY(libGledCore)

#include <ROOT/RDataFrame.hxx>
#include <ROOT/RNTupleReader.hxx>
#include <TClass.h>
#include <TDataMember.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iterator>
#include <string>
#include <vector>

namespace
{
  using ROOT::VecOps::RVec;
  template <class T> using RrsResult = ROOT::RDF::RResultPtr<T>;

  // The value at the nearest rank of fraction q of the values; 0 for none.
  double rrs_quantile(std::vector<double> v, double q)
  {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t k = std::max<size_t>(1, (size_t) std::ceil(q * v.size()));
    return v[std::min(k, v.size()) - 1];
  }

  // The names of a struct's data members of one type, in their declaration order.
  std::vector<std::string> rrs_members(const char* cls, const char* type)
  {
    std::vector<std::string> names;
    TIter next(TClass::GetClass(cls)->GetListOfDataMembers());
    while (auto *dm = (TDataMember*) next())
      if (std::string(dm->GetTrueTypeName()) == type) names.push_back(dm->GetName());
    return names;
  }

  // A member's name in words: fProgramBinds as "program binds".
  std::string rrs_words(const std::string& name)
  {
    std::string w;
    for (size_t i = 1; i < name.size(); ++i)
    {
      if (i > 1 && std::isupper(name[i]) && std::islower(name[i - 1])) w += ' ';
      w += std::tolower(name[i]);
    }
    return w;
  }

  // The sum of a count over the renders of kind k in one frame. Written out, as RVec's Sum takes its start value in the
  // element's type: with a 64-bit start on 32-bit elements, the call converts them to bools and counts the non-zero
  // ones.
  template <class T>
  ULong64_t rrs_sum(const RVec<std::uint8_t>& kind, const RVec<T>& v, int k)
  {
    ULong64_t s = 0;
    for (size_t i = 0; i < v.size(); ++i)
      if (kind[i] == k) s += v[i];
    return s;
  }

  // The values that a Take gave per frame, joined over the frames.
  std::vector<double> rrs_flat(const std::vector<RVec<float>>& per_frame)
  {
    std::vector<double> v;
    for (const auto &f : per_frame) v.insert(v.end(), f.begin(), f.end());
    return v;
  }
}

void rnr_record_sum(const char* file)
{
  // The RNTuple's description names the pupil, the build and the start time. RDataFrame does not show it, so a reader
  // opens the file first; it also tells a missing file or one without a record.
  try
  {
    auto reader = ROOT::RNTupleReader::Open("RnrRecord", file);
    printf("%s: %s\n", file, reader->GetDescriptor().GetDescription().c_str());
  }
  catch (const std::exception& e)
  {
    printf("rnr_record_sum: no render record in '%s': %s\n", file, e.what());
    return;
  }
  // RDataFrame shows each field of a frame as a column, and each field of its renders as an RVec with one element per
  // render, e.g. frame.fRenders.fKind and frame.fRenders.fGL.fDrawn.
  ROOT::RDataFrame df("RnrRecord", file);

  // A phase is a float of both a render and its GL part, the CPU and the GPU time; the GL part's other floats are
  // times per render. The counts are the unsigned integers of both.
  const char *R = "gled::RnrRecord::Render", *G = "gled::RnrRecord::GL";
  const auto r_floats = rrs_members(R, "float");
  std::vector<std::string> phases, times;
  for (const auto &n : rrs_members(G, "float"))
    (std::find(r_floats.begin(), r_floats.end(), n) != r_floats.end() ? phases : times).push_back(n);
  std::vector<std::string> counts32, counts64;
  for (const auto &n : rrs_members(R, "unsigned int")) counts32.push_back("frame.fRenders." + n);
  for (const auto &n : rrs_members(G, "unsigned int")) counts32.push_back("frame.fRenders.fGL." + n);
  for (const auto &n : rrs_members(G, "unsigned long long")) counts64.push_back("frame.fRenders.fGL." + n);

  // The Takes, the Count and the Sums below are booked, not run. The event loop runs once, at the first read of a
  // result, and fills them all.
  auto starts  = df.Take<double>("frame.fStart");
  auto ends    = df.Take<double>("frame.fEnd");
  auto headset = df.Filter([](const RVec<Long64_t>& t) { return ! t.empty(); },
                           {"frame.fHeadset.fDisplayTime"}).Count();

  // For each kind of render, the floats are taken as values and the counts as sums over the kind's renders.
  const char *kinds[] = { "window", "eye", "panel", "pick", "queue pick" };
  const int nk = std::size(kinds);
  // The booked results of one kind of render.
  struct Kind
  {
    RrsResult<ULong64_t> fN;
    std::vector<RrsResult<std::vector<RVec<float>>>> fCpu, fGpu, fTimes;
    std::vector<RrsResult<ULong64_t>> fCounts;
  };
  std::vector<Kind> ks(nk);
  int col = 0;
  for (int k = 0; k < nk; ++k)
  {
    const std::string kc = "frame.fRenders.fKind";
    // Each Define adds a column, which needs a name of its own. v[kind == k] keeps the elements of kind k.
    auto floats = [&](const std::string& c) {
      const std::string name = "rrs" + std::to_string(col++);
      auto sel = [k](const RVec<std::uint8_t>& kind, const RVec<float>& v) { return RVec<float>(v[kind == k]); };
      return df.Define(name, sel, {kc, c}).Take<RVec<float>>(name);
    };
    auto sum32 = [&](const std::string& c) {
      const std::string name = "rrs" + std::to_string(col++);
      auto sel = [k](const RVec<std::uint8_t>& kind, const RVec<std::uint32_t>& v) { return rrs_sum(kind, v, k); };
      return df.Define(name, sel, {kc, c}).Sum<ULong64_t>(name);
    };
    auto sum64 = [&](const std::string& c) {
      const std::string name = "rrs" + std::to_string(col++);
      auto sel = [k](const RVec<std::uint8_t>& kind, const RVec<std::uint64_t>& v) { return rrs_sum(kind, v, k); };
      return df.Define(name, sel, {kc, c}).Sum<ULong64_t>(name);
    };
    Kind &K = ks[k];
    const std::string nn = "rrs" + std::to_string(col++);
    // The mask's sum is the number of renders of kind k in a frame.
    auto count = [k](const RVec<std::uint8_t>& kind) { return (ULong64_t) Sum(kind == k); };
    K.fN = df.Define(nn, count, {kc}).Sum<ULong64_t>(nn);
    for (const auto &p : phases)
    {
      K.fCpu.push_back(floats("frame.fRenders." + p));
      K.fGpu.push_back(floats("frame.fRenders.fGL." + p));
    }
    for (const auto &t : times)    K.fTimes.push_back(floats("frame.fRenders.fGL." + t));
    for (const auto &c : counts32) K.fCounts.push_back(sum32(c));
    for (const auto &c : counts64) K.fCounts.push_back(sum64(c));
  }

  // This first read runs the event loop.
  const size_t nf = starts->size();
  if (nf == 0)
  {
    printf("no frames\n");
    return;
  }
  std::vector<double> intervals, work;
  for (size_t i = 0; i < nf; ++i)
  {
    work.push_back(1000 * ((*ends)[i] - (*starts)[i]));
    if (i > 0) intervals.push_back(1000 * ((*starts)[i] - (*starts)[i - 1]));
  }
  printf("frames %zu (headset %llu) over %.2f s; interval median %.2f ms, p99 %.2f ms; frame median %.2f ms, p99 "
         "%.2f ms\n", nf, *headset, ends->back() - starts->front(), rrs_quantile(intervals, 0.5),
         rrs_quantile(intervals, 0.99), rrs_quantile(work, 0.5), rrs_quantile(work, 0.99));

  for (int k = 0; k < nk; ++k)
  {
    Kind &K = ks[k];
    const size_t n = *K.fN;
    printf("%s renders %zu, %.2f per frame\n", kinds[k], n, (double) n / nf);
    if (n == 0) continue;

    printf("  %-12s %9s %9s %9s %9s   (ms)\n", "phase", "CPU med", "CPU p99", "GPU med", "GPU p99");
    std::vector<double> cpu_all(n, 0), gpu_all(n, 0);
    size_t no_gpu = 0;
    // The renders of a kind are in the same order in every phase's values, so element i is one render throughout. A GPU
    // time of -1 is a query without a result; such a render has no GPU sum.
    for (size_t p = 0; p < phases.size(); ++p)
    {
      const auto cpu = rrs_flat(*K.fCpu[p]), gpu_raw = rrs_flat(*K.fGpu[p]);
      std::vector<double> gpu;
      for (size_t i = 0; i < n; ++i)
      {
        cpu_all[i] += cpu[i];
        if (gpu_raw[i] >= 0) gpu.push_back(gpu_raw[i]);
        if (gpu_raw[i] < 0 || gpu_all[i] < 0) gpu_all[i] = -1; else gpu_all[i] += gpu_raw[i];
      }
      no_gpu = std::max(no_gpu, n - gpu.size());
      printf("  %-12s %9.3f %9.3f %9.3f %9.3f\n", rrs_words(phases[p]).c_str(), rrs_quantile(cpu, 0.5),
             rrs_quantile(cpu, 0.99), rrs_quantile(gpu, 0.5), rrs_quantile(gpu, 0.99));
    }
    std::vector<double> gpu_sum;
    for (double g : gpu_all) if (g >= 0) gpu_sum.push_back(g);
    printf("  %-12s %9.3f %9.3f %9.3f %9.3f\n", "all phases", rrs_quantile(cpu_all, 0.5), rrs_quantile(cpu_all, 0.99),
           rrs_quantile(gpu_sum, 0.5), rrs_quantile(gpu_sum, 0.99));
    if (no_gpu) printf("  without GPU times: %zu of %zu renders\n", no_gpu, n);

    printf("  per render:");
    for (size_t t = 0; t < times.size(); ++t)
    {
      const auto v = rrs_flat(*K.fTimes[t]);
      double s = 0;
      for (double x : v) s += x;
      printf(" %s %.4f ms,", rrs_words(times[t]).c_str(), s / n);
    }
    // The counts that are not zero are named; the others are only counted.
    int zero = 0;
    const size_t n32 = counts32.size();
    for (size_t c = 0; c < K.fCounts.size(); ++c)
    {
      const ULong64_t s = *K.fCounts[c];
      const std::string &col_name = c < n32 ? counts32[c] : counts64[c - n32];
      if (s == 0) { ++zero; continue; }
      printf(" %s %.2f,", rrs_words(col_name.substr(col_name.rfind('.') + 1)).c_str(), (double) s / n);
    }
    printf(" %d counts 0\n", zero);
    // A queue pick's fWalked holds the items its ID pass could draw, and fCulled those the pick's volume culled.
    if (std::string(kinds[k]) == "queue pick")
    {
      auto per_ask = [&](const char* m) {
        const auto at = std::find(counts32.begin(), counts32.end(), std::string("frame.fRenders.") + m);
        return at == counts32.end() ? 0.0 : (double) *K.fCounts[at - counts32.begin()] / n;
      };
      const double could = per_ask("fWalked"), culled = per_ask("fCulled");
      printf("  items per ask: could draw %.2f, culled %.2f, drawn %.2f\n", could, culled, could - culled);
    }
  }
}
