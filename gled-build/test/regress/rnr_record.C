// Draws a still scene with PupilInfo's RnrRecordFile set for some redraws and a pick, then empties RnrRecordFile and
// reads the file back. Checks the frames' order, a window render per frame, the pick in the frame after the draw that
// served it, the counts against the GL drivers', the phases of each render against the next render's start or its
// frame's end, and the GPU times. Needs a build configured with --rnr-record. See test/README.md.
#include <Gled/GledNS.h>
#include <Stones/RnrRecord.h>

#include "sun_demos.C"
#include "eye.C"

#include <ROOT/RNTupleReader.hxx>

#include <cstdio>
#include <exception>
#include <memory>
#include <vector>

using namespace gled;

// Defined in GledCore's GL renderer library: the test hook's picks, and the GL drivers' totals of renderables drawn
// and of instanced draws up to their last render.
namespace gled
{
  ULong64_t RequestPick(Int_t x, Int_t y, Int_t n, Bool_t list);
  TString   PickResult();
  ULong64_t RenderablesDrawn();
  ULong64_t InstancedDrawn();
}

namespace
{
  // Redraws with the record on before the pick is served and after the frame that holds the pick. The redraw of that
  // frame comes between them.
  const int rr_before = 8, rr_after = 4;

  TString   rr_file;
  Scene    *rr_scene = 0;
  ZNode    *rr_cam   = 0;
  Int_t     rr_w = 0, rr_h = 0;
  ULong64_t rr_drawn0 = 0, rr_inst0 = 0;

  template<class T> T* rr_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  void rr_set_file(const char* file)
  {
    GLensWriteHolder wlck(g_pupil);
    g_pupil->SetRnrRecordFile(file);
  }

  int rr_check(const char* what, bool ok)
  {
    if ( ! ok) printf("rnr_record: %s  FAILED\n", what);
    return ok ? 0 : 1;
  }

  Float_t rr_phases(const RnrRecord::Render& r)
  {
    return r.fBegin + r.fScene + r.fTransparent + r.fOverlay + r.fEnd;
  }

  Float_t rr_gpu(const RnrRecord::GL& g, bool& all)
  {
    const Float_t p[5] = { g.fBegin, g.fScene, g.fTransparent, g.fOverlay, g.fEnd };
    Float_t sum = 0;
    all = true;
    for (Float_t x : p)
    {
      if (x < 0) all = false;
      else       sum += x;
    }
    return sum;
  }

  int rr_analyse(ROOT::RNTupleReader& reader)
  {
    int failed = 0;
    const ULong64_t drawn = RenderablesDrawn() - rr_drawn0, inst = InstancedDrawn() - rr_inst0;
    const TString   desc  = reader.GetDescriptor().GetDescription().c_str();
    printf("rnr_record: %s\n", desc.Data());
    failed += rr_check("the description names the pupil", desc.Contains(g_pupil->GetName()));

    std::vector<RnrRecord::Frame> frames;
    auto view = reader.GetView<RnrRecord::Frame>("frame");
    for (auto i : reader.GetEntryRange()) frames.push_back(view(i));
    const int n_redraws = rr_before + 1 + rr_after;
    printf("rnr_record: %zu frames for %d redraws\n", frames.size(), n_redraws);
    failed += rr_check("a frame per redraw", (int) frames.size() == n_redraws);

    ULong64_t sum_drawn = 0, sum_inst = 0;
    Double_t  sum_window = 0, sum_span = 0, sum_gpu = 0;
    int       n_renders = 0, n_gpu = 0, n_pick_frames = 0, bad_order = 0, bad_window = 0, bad_phases = 0;
    int       bad_counts = 0;
    UInt_t    window_drawn = 0;
    for (size_t i = 0; i < frames.size(); ++i)
    {
      const RnrRecord::Frame &f = frames[i];
      const Double_t prev_end = i > 0 ? frames[i - 1].fEnd : 0;
      if ( ! f.fHeadset.empty() || f.fStart > f.fEnd || f.fStart < prev_end ||
          (i > 0 && f.fFrame != frames[i - 1].fFrame + 1))
        ++bad_order;
      sum_span += 1000 * (f.fEnd - f.fStart);
      int n_window = 0, n_pick = 0;
      bool pick_ok = true;
      for (size_t j = 0; j < f.fRenders.size(); ++j)
      {
        const RnrRecord::Render &r = f.fRenders[j];
        ++n_renders;
        if (r.fStart < prev_end || r.fStart > f.fEnd || (j > 0 && r.fStart < f.fRenders[j - 1].fStart)) ++bad_order;
        sum_drawn += r.fGL.fDrawn;
        sum_inst  += r.fGL.fInstancedDraws;
        if (r.fCulled > r.fWalked) ++bad_counts;
        // The phases follow each other from the render's start, so they end before the next render starts or, for the
        // last render, before the frame ends.
        const Float_t  ph  = rr_phases(r);
        const Double_t end = j + 1 < f.fRenders.size() ? f.fRenders[j + 1].fStart : f.fEnd;
        if (ph <= 0 || r.fStart + 1e-3 * ph > end + 1e-6) ++bad_phases;
        bool all;
        sum_gpu += rr_gpu(r.fGL, all);
        if (all) ++n_gpu;
        if (r.fKind == RnrRecord::K_Window)
        {
          ++n_window;
          sum_window += ph;
          if (r.fW != rr_w || r.fH != rr_h || ! r.bScene || r.fWalked == 0 || r.fGL.fDrawn == 0) ++bad_window;
          // The window render lies inside its frame.
          if (r.fStart < f.fStart) ++bad_phases;
          // The scene is still: every window render after the first draws the same.
          if (window_drawn && r.fGL.fDrawn != window_drawn) ++bad_counts;
          window_drawn = r.fGL.fDrawn;
        }
        else if (r.fKind == RnrRecord::K_Pick)
        {
          // Served after the window render of the frame before, so before this frame began and before its window
          // render.
          ++n_pick;
          if (n_window > 0 || r.fStart >= f.fStart || r.fGL.fPickReadBytes == 0 || r.fGL.fPickReadTime < 0)
            pick_ok = false;
        }
        else
        {
          ++bad_window;
        }
      }
      if (n_window != 1) ++bad_window;
      if (n_pick > 0)
      {
        ++n_pick_frames;
        failed += rr_check("the pick in a frame after the first, before its window render", i > 0 && pick_ok);
        const RnrRecord::Render &p = f.fRenders.front();
        printf("rnr_record: frame %lld has %d pick render(s); the first read %u bytes in %.3f ms, %.3f ms after the "
               "frame before\n", f.fFrame, n_pick, p.fGL.fPickReadBytes, p.fGL.fPickReadTime,
               1000 * (p.fStart - prev_end));
      }
    }
    failed += rr_check("frames and renders in order", bad_order == 0);
    failed += rr_check("one window render per frame, of the window's size", bad_window == 0);
    failed += rr_check("one frame with the pick", n_pick_frames == 1);
    printf("rnr_record: renderables drawn %llu, the drivers' %llu; instanced draws %llu, the drivers' %llu; %u a "
           "window render\n", sum_drawn, drawn, sum_inst, inst, window_drawn);
    failed += rr_check("the counts sum to the GL drivers'", sum_drawn == drawn && sum_inst == inst);
    failed += rr_check("the counts of the still scene", bad_counts == 0);
    printf("rnr_record: %d renders; the window renders' phases %.3f ms of the frames' %.3f ms (%.1f%%)\n", n_renders,
           sum_window, sum_span, sum_span > 0 ? 100 * sum_window / sum_span : 0.0);
    failed += rr_check("the phases of each render before the next render, the window's inside its frame",
                       bad_phases == 0);
    printf("rnr_record: GPU times in %d of %d renders, %.3f ms in all\n", n_gpu, n_renders, sum_gpu);
    failed += rr_check("GPU times in every render", n_gpu == n_renders && sum_gpu > 0);
    return failed;
  }

  void rr_finish(int failed)
  {
    printf("rnr_record: %s\n", failed ? "FAILED" : "all passed");
    Gled::CoreTaskFinished("rnr_record.C", failed ? 1 : 0);
  }
}

void rnr_record_tick()
{
  // A redraw ray draws the pupil at once; a pick request is served at the end of the next draw, after its frame. The
  // record opens and closes after the change rays of PupilInfo, and the file is complete when it can be read.
  static int       k = 0, n = 0, wait = 0;
  static ULong64_t done = 0;
  if (k == 99) return;
  // While a pick asked for is not served yet, the next tick looks again.
  if ((k == 1 || k == 4) && RequestPick(-1, 0, 1, false) == done)
  {
    if (++wait <= 50) return;
    printf("rnr_record: the pupil served no pick\n");
    rr_finish(1);
    k = 99;
    return;
  }
  wait = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(rr_cam);
    g_pupil->EmitCameraHomeRay();
    done = RequestPick(0, 0, 1, false);
    g_pupil->EmitRedrawRay();
    k = 1;
    return;
  }
  if (k == 1)
  {
    // Reads the window's size from the pick's result.
    Double_t secs;
    sscanf(PickResult().Data(), "seconds %lf size %d %d", &secs, &rr_w, &rr_h);
    printf("rnr_record: the pupil is %d by %d\n", rr_w, rr_h);
    rr_drawn0 = RenderablesDrawn();
    rr_inst0  = InstancedDrawn();
    rr_set_file(rr_file);
    n = 0;
    k = 2;
    return;
  }
  if (k == 2)
  {
    g_pupil->EmitRedrawRay();
    if (++n < rr_before) return;
    done = RequestPick(rr_w / 2, rr_h / 2, 1, false);
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The draw of the last redraw serves the pick at its end, so the frame of this redraw holds the pick.
    g_pupil->EmitRedrawRay();
    n = 0;
    k = 4;
    return;
  }
  if (k == 4)
  {
    g_pupil->EmitRedrawRay();
    if (++n < rr_after) return;
    k = 5;
    return;
  }
  if (k == 5)
  {
    rr_set_file("");
    n = 0;
    k = 6;
    return;
  }
  if (k == 6)
  {
    std::unique_ptr<ROOT::RNTupleReader> reader;
    try
    {
      reader = ROOT::RNTupleReader::Open("RnrRecord", rr_file.Data());
    }
    catch (std::exception& e)
    {
      if (++n <= 50) return;
      printf("rnr_record: no record in '%s' (%s); is the build configured with --rnr-record?\n", rr_file.Data(),
             e.what());
      rr_finish(1);
      k = 99;
      return;
    }
    rr_finish(rr_analyse(*reader));
    k = 99;
  }
}

void rnr_record(const char* file = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_record.C");
  rr_file = file ? TString(file) : TString::Format("%s/rnr_record.root", gSystem->TempDirectory());
  gSystem->Unlink(rr_file);

  rr_scene = new Scene("RnrRecord");
  g_queen->CheckIn(rr_scene);
  g_queen->Add(rr_scene);
  g_scene = rr_scene;
  Lamp *sun = rr_lens<Lamp>("Sun");
  sun->SetDrawLamp(false);
  sun->SetPos(-50, -60, 80);
  rr_scene->Add(sun);
  rr_scene->GetGlobLamps()->Add(sun);
  // The camera looks along x at a sphere in the window's middle, with spheres and a box about it.
  rr_cam = rr_lens<ZNode>("Cam");
  rr_cam->SetPos(-6, 0, 0);
  rr_scene->Add(rr_cam);
  for (int i = 0; i < 5; ++i)
  {
    Sphere *s = rr_lens<Sphere>(GForm("Ball %d", i));
    s->SetRadius(0.8);
    s->SetLOD(16);
    s->SetColor(0.6, 0.8, 0.4);
    s->SetPos(0, 2.5 * (i - 2), i == 2 ? 0 : 1);
    rr_scene->Add(s);
  }
  Box *box = rr_lens<Box>("Crate");
  box->SetABC(1.2, 1.2, 1.2);
  box->SetColor(0.8, 0.5, 0.3);
  box->SetPos(2, 0, -2);
  rr_scene->Add(box);

  eye(true, false);
  // Only the macro's redraw rays draw the pupil.
  g_pupil->SetAutoRedraw(false);
  TTimer *t = new TTimer("rnr_record_tick()", 150, kTRUE);
  t->TurnOn();
}
