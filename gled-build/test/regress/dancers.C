// Starts eventors' threads on the Mountain and stops, suspends or shuts them
// down at once, starts an eventor whose PreDance fails and one whose thread
// cannot be spawned, and runs an amoeba started through a MIR; then suspends
// and stops dancers back to back, and resumes one while it is about to
// suspend; see test/README.md.
#include <Gled/GledNS.h>
#include <Ephra/Mountain.h>

#include "sun_demos.C"

#include <sys/resource.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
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

  bool has_left(Eventor* e, Double_t secs = 10)
  {
    return wait_for([e]{ return e->GetTotalTime() > 0 && ! e->GetRunning(); }, secs);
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
    check("stop right after start: no beat runs", e->GetLocBeatsDone() == 0);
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

  // A Suspend and then a Stop from a thread that holds the write lock, as two
  // MIRs do; the dancer must not wait for that lock with its fSuspendidor held.
  void suspend_stop(Mountain* m)
  {
    Eventor* e = make_eventor("Suspended, then stopped");
    e->SetInterBeatMS(50);
    m->Start(e);
    wait_for([e]{ return e->GetLocBeatsDone() > 0; });
    auto stopped = std::make_shared<std::atomic<bool>>(false);
    std::thread mir_like([e, m, stopped]{
      e->WriteLock();
      m->Suspend(e);
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      m->Stop(e);
      *stopped = true;
      e->WriteUnlock();
    });
    mir_like.detach();
    check("suspend, then stop: the stop returns",
          wait_for([stopped]{ return stopped->load(); }, 5));
    check("suspend, then stop: the dancer leaves", has_left(e, 5));
  }

  // Suspend and Stop MIRs shot back to back, as two quick clicks.
  void suspend_stop_mir()
  {
    int n_done = 0;
    for (int i = 0; i < 300; ++i)
    {
      Eventor* e = make_eventor(GForm("Pair %d", i));
      e->SetInterBeatMS(5);
      g_saturn->ShootMIR(e->S_Start());
      if ( ! wait_for([e]{ return e->GetLocBeatsDone() > 0; }, 5))
      {
        printf("dancers: pair %d: the dancer did not start\n", i);
        break;
      }
      g_saturn->ShootMIR(e->S_Suspend());
      g_saturn->ShootMIR(e->S_Stop());
      if ( ! has_left(e, 5))
      {
        printf("dancers: pair %d: the dancer did not leave; suspended %d, running %d\n",
               i, e->GetSuspended(), e->GetRunning());
        break;
      }
      ++n_done;
    }
    check("suspend and stop MIRs, 300 pairs: every dancer leaves", n_done == 300);
  }

  struct EarlyResume
  {
    Mountain* fMountain;
    Eventor*  fEventor;
    std::atomic<bool> fDone{false};
  };

  // Holds the write lock, as a MIR does, from the Suspend until after the Resume.
  void* early_resume_tl(EarlyResume* r)
  {
    r->fEventor->WriteLock();
    r->fMountain->Suspend(r->fEventor);
    gSystem->Sleep(200);
    r->fMountain->Resume(r->fEventor);
    r->fEventor->WriteUnlock();
    r->fDone = true;
    return 0;
  }

  // After things settle, the eventor's flag must equal its dancer's state, and
  // the beats must agree: stopped when suspended, advancing when not.
  bool converged(Mountain* m, Eventor* e, const char* what, bool& dancer_suspended)
  {
    gSystem->Sleep(1000);
    e->WriteLock();
    bool dancing = m->IsDancing(e, &dancer_suspended);
    bool flag    = e->GetSuspended();
    e->WriteUnlock();
    Int_t b0 = e->GetLocBeatsDone();
    gSystem->Sleep(1500);
    Int_t b1 = e->GetLocBeatsDone();
    bool flag1 = e->GetSuspended();
    printf("dancers: %s: dancer suspended %d, flag %d %d, beats %d -> %d\n",
           what, dancer_suspended, flag, flag1, b0, b1);
    return dancing && flag == dancer_suspended && flag1 == dancer_suspended &&
           (dancer_suspended ? b1 == b0 : b1 > b0);
  }

  // A Resume that comes while the dancer is about to suspend, so that the two
  // reflections can run in either order. Then a plain suspend and resume.
  void resume(Mountain* m)
  {
    Eventor* e = make_eventor("Resumed early");
    e->SetInterBeatMS(500);
    m->Start(e);
    wait_for([e]{ return e->GetLocBeatsDone() > 0; });
    gSystem->Sleep(100);

    // The dancer sleeps between beats; the Suspend wakes it into its suspend check.
    EarlyResume* r = new EarlyResume;
    r->fMountain = m; r->fEventor = e;
    GThread* t = new GThread("dancers-EarlyResume", (GThread_foo) early_resume_tl, r);
    t->Spawn();
    bool done = wait_for([r]{ return r->fDone.load(); }, 5);
    check("early resume: suspend and resume return", done);
    if ( ! done) return;
    t->Join();
    delete t; delete r;

    bool suspended;
    check("early resume: the flag converges to the dancer",
          converged(m, e, "early resume", suspended));
    if (suspended)
    {
      e->WriteLock();
      m->Resume(e);
      e->WriteUnlock();
    }

    e->WriteLock();
    m->Suspend(e);
    e->WriteUnlock();
    check("suspend: the flag converges to a suspended dancer",
          converged(m, e, "suspend", suspended) && suspended);
    e->WriteLock();
    m->Resume(e);
    e->WriteUnlock();
    check("resume: the flag converges to a running dancer",
          converged(m, e, "resume", suspended) && ! suspended);
    e->WriteLock();
    m->Stop(e);
    e->WriteUnlock();
    check("resume: the dancer leaves on stop", has_left(e));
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
  if (all || w == "suspend_stop")     suspend_stop(m);
  if (all || w == "suspend_stop_mir") suspend_stop_mir();
  if (all || w == "resume")   resume(m);
  if (all || w == "shutdown") shutdown_at_once(m);

  printf("dancers: %s\n", n_failed ? "FAILED" : "all passed");
  Gled::CoreTaskFinished("dancers.C", n_failed ? 1 : 0);
}
