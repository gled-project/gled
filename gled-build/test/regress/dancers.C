// Starts eventors' threads on the Mountain and stops, suspends or shuts them
// down at once, starts an eventor whose PreDance fails and one whose thread
// cannot be spawned, and runs an amoeba started through a MIR; see
// test/README.md.
#include <Gled/GledNS.h>
#include <Ephra/Mountain.h>

#include "sun_demos.C"

#include <sys/resource.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

using namespace gled;

namespace
{
  int n_failed = 0;

  void check(const char* what, bool ok)
  {
    printf("dancers: %-56s %s\n", what, ok ? "ok" : "FAILED");
    if ( ! ok) ++n_failed;
  }

  bool wait_for(std::function<bool()> cond, Double_t secs = 10)
  {
    for (int i = 0; i < 100 * secs; ++i)
    {
      if (cond()) return true;
      gSystem->Sleep(10);
    }
    return cond();
  }

  Eventor* make_eventor(const char* name)
  {
    Eventor* e = new Eventor(name);
    g_queen->CheckIn(e);
    g_queen->Add(e);
    e->SetInterBeatMS(10);
    return e;
  }

  bool has_left(Eventor* e)
  {
    return wait_for([e]{ return e->GetTotalTime() > 0 && ! e->GetRunning(); });
  }

  // Under the write lock, as Eventor::Stop() and Suspend() run from a MIR.
  void stop_at_once(Mountain* m)
  {
    Eventor* e = make_eventor("Stopped at once");
    e->WriteLock();
    m->Start(e);
    m->Stop(e);
    e->WriteUnlock();
    check("stop right after start: the dancer leaves", has_left(e));
  }

  void suspend_at_once(Mountain* m)
  {
    Eventor* e = make_eventor("Suspended at once");
    e->WriteLock();
    m->Start(e);
    m->Suspend(e);
    e->WriteUnlock();
    check("suspend right after start: the dancer suspends",
          wait_for([e]{ return e->GetSuspended(); }));
    m->Stop(e);
    check("suspend right after start: the dancer leaves on stop", has_left(e));
  }

  // Another thread holds the eventor's write lock while Start and Shutdown
  // are called, so the dancer cannot get it in the meantime.
  void shutdown_at_once(Mountain* m)
  {
    Eventor* e = make_eventor("Shut down at once");
    std::atomic<bool> held(false);
    std::thread holder([e, &held]{
      e->WriteLock();
      held = true;
      std::this_thread::sleep_for(std::chrono::seconds(1));
      e->WriteUnlock();
    });
    while ( ! held) gSystem->Sleep(1);
    m->Start(e);
    m->Shutdown();
    holder.join();
    check("shutdown right after start: the dancer leaves", has_left(e));
  }

  // A WarmAmoeba without a master fails in PreDance.
  void failed_predance(Mountain* m)
  {
    WarmAmoeba* a = new WarmAmoeba("Amoeba without a master");
    g_queen->CheckIn(a);
    g_queen->Add(a);
    m->Start(a);
    m->Start(a);
    gSystem->Sleep(200);
    m->Stop(a);
    m->Suspend(a);
    check("failed PreDance, started twice: nothing on stage",
          ! a->GetRunning() && ! a->GetPerforming());
  }

  // With the soft limit of processes at 1 the thread cannot be created.
  void failed_spawn(Mountain* m)
  {
    Eventor* e = make_eventor("Not spawned");
    rlimit old_lim, low_lim;
    getrlimit(RLIMIT_NPROC, &old_lim);
    low_lim = old_lim; low_lim.rlim_cur = 1;
    setrlimit(RLIMIT_NPROC, &low_lim);
    m->Start(e);
    setrlimit(RLIMIT_NPROC, &old_lim);
    if (wait_for([e]{ return e->GetRunning(); }, 0.5))
    {
      printf("dancers: %-56s %s\n", "failed spawn", "not tested, the thread was spawned");
      m->Stop(e);
      has_left(e);
      return;
    }
    m->Start(e);
    check("failed spawn: a second start runs the dancer",
          wait_for([e]{ return e->GetRunning(); }));
    m->Stop(e);
    check("failed spawn: the second dancer leaves",
          wait_for([e]{ return ! e->GetRunning(); }));
  }

  // PreDance of WarmAmoeba posts MIRs; here it runs in the MIR thread.
  void amoeba_through_mir()
  {
    Spheror* s = new Spheror("Spheror");
    g_queen->CheckIn(s);
    g_queen->Add(s);
    s->SetNVert(10);
    s->Install();
    s->SelfInit();
    WarmAmoeba* a = s->GetAmoeba();
    a->SetNumSteps(50);
    g_saturn->ShootMIR(a->S_Start());
    check("amoeba started through a MIR: all beats done, then left",
          wait_for([a]{ return a->GetBeatsDone() == 50 && a->GetTotalTime() > 0 &&
                               ! a->GetRunning(); }, 60));
  }
}

void dancers(const char* which = "all")
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Numerica");
  Gled::AddCoreTask("dancers.C");

  Mountain* m = g_saturn->GetChaItOss();
  TString w(which);
  bool all = (w == "all");

  if (all || w == "stop")     stop_at_once(m);
  if (all || w == "suspend")  suspend_at_once(m);
  if (all || w == "predance") failed_predance(m);
  if (all || w == "spawn")    failed_spawn(m);
  if (all || w == "amoeba")   amoeba_through_mir();
  if (all || w == "shutdown") shutdown_at_once(m);

  printf("dancers: %s\n", n_failed ? "FAILED" : "all passed");
  Gled::CoreTaskFinished("dancers.C", n_failed ? 1 : 0);
}
