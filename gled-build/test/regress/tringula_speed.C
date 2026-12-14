// Run after tringula.C: draws its scene the old way and as ResExtensas (GLED_RNR_REX) in turn, four phases of
// secs seconds, while the GL driver prints its mean render time and the ResExtensa binds per render. Not a pass
// or fail test; GLED_RNR_STATS has to be set before the pupil is made. See test/README.md.
//   GLED_RNR_STATS=50 gled --noprompt --auto-exit tringula.C 'tringula_speed.C(10)'
#include <Gled/GledNS.h>

using namespace gled;

// In GledCore's GL renderer library: the ResExtensa switch of every GL driver and how many they drew.
namespace gled { ULong64_t SetRnrRex(Bool_t on); }

namespace
{
  int         ts_k = 0, ts_secs = 10;
  bool        ts_rex = false;
  ULong64_t   ts_drawn = 0;
  TTimer     *ts_mark_timer = 0;
  const int   ts_n_phases = 4;
  const char *ts_way_names[2] = { "the old way", "ResExtensas" };
}

// The count at the start of a phase, taken once the render that was running at the switch has ended.
void tringula_speed_mark()
{
  ts_drawn = SetRnrRex(ts_rex);
}

void tringula_speed_tick()
{
  ts_rex = ts_k % 2 == 1;
  const ULong64_t d = SetRnrRex(ts_rex);
  if (ts_k > 0)
    printf("tringula_speed: in the phase before, from 0.5 s after its start: ResExtensas drawn %llu\n",
           (unsigned long long) (d - ts_drawn));
  ts_drawn = d;
  ts_mark_timer->Start(500, kTRUE);
  if (ts_k < ts_n_phases)
  {
    printf("tringula_speed: from here drawn as %s for %d s\n", ts_way_names[ts_k % 2], ts_secs);
  }
  else
  {
    printf("tringula_speed: done; compare the 'GLRnrDriver stats' means of the phases.\n");
    Gled::CoreTaskFinished("tringula_speed.C");
  }
  ++ts_k;
}

void tringula_speed(int secs = 10)
{
  if ( ! gSystem->Getenv("GLED_RNR_STATS"))
    printf("tringula_speed: GLED_RNR_STATS is not set, so the driver prints no render times.\n");
  Gled::AddCoreTask("tringula_speed.C");
  ts_secs = secs > 0 ? secs : 10;
  ts_mark_timer = new TTimer("tringula_speed_mark()", 500, kTRUE);
  TTimer *t = new TTimer("tringula_speed_tick()", 1000 * ts_secs, kTRUE);
  t->TurnOn();
  tringula_speed_tick();
}
