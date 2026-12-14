// Ways the exit of gled can go wrong: a fault in the thread that runs the
// shutdown, an exit started from a thread Gled did not start, and a shutdown
// that hangs after a dancer faulted. Run by exit_paths.sh; see test/README.md.
#include <Gled/GledNS.h>
#include <Ephra/Mountain.h>

#include "sun_demos.C"

#include <TEnv.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <set>
#include <thread>
#include <dirent.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace gled;

namespace
{
  bool wait_for(std::function<bool()> cond, Double_t secs = 10)
  {
    for (int i = 0; i < 100 * secs; ++i)
    {
      if (cond()) return true;
      gSystem->Sleep(10);
    }
    return cond();
  }

  std::set<int> list_tids()
  {
    std::set<int> s;
    DIR* d = opendir("/proc/self/task");
    while (dirent* e = readdir(d))
      if (e->d_name[0] != '.') s.insert(atoi(e->d_name));
    closedir(d);
    return s;
  }

  int* volatile s_null = nullptr;
}

// Faults in PostBeat of the given beat, under the eventor's write lock.
class FaultingEventor : public Eventor
{
public:
  int fFaultAtBeat = -1;

  FaultingEventor(const char* n) : Eventor(n) {}

  void PostBeat(Operator::Arg* a) override
  {
    Eventor::PostBeat(a);
    if (a->fBeatID == fFaultAtBeat)
    {
      printf("exit_paths: PostBeat of '%s' faults now\n", GetName());
      *s_null = 1;
    }
  }
};

Eventor* make_eventor(Eventor* e, int inter_beat_ms)
{
  g_queen->CheckIn(e);
  g_queen->Add(e);
  e->SetInterBeatMS(inter_beat_ms);
  e->SetStampInterval(1);
  return e;
}

// A watcher sends SIGSEGV to the first thread started after the macro returns,
// which is the Gled Terminator, or only reports it.
void watch_terminator(bool do_kill)
{
  std::atomic<bool>* ready = new std::atomic<bool>(false);
  std::thread watcher([do_kill, ready]{
    std::set<int> before = list_tids();
    *ready = true;
    for (int i = 0; i < 20000; ++i)
    {
      std::set<int> now = list_tids();
      for (int t : now)
      {
        if (before.count(t)) continue;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (do_kill)
        {
          printf("exit_paths: watcher sends SIGSEGV to the new thread %d\n", t);
          syscall(SYS_tgkill, getpid(), t, SIGSEGV);
        }
        else
        {
          printf("exit_paths: watcher sees the new thread %d\n", t);
        }
        for (int k = 1; k <= 60; ++k)
        {
          std::this_thread::sleep_for(std::chrono::seconds(1));
          printf("exit_paths: watcher: the process is alive %d s after the exit began\n", k);
        }
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  watcher.detach();
  while ( ! *ready) gSystem->Sleep(1);
}

void exit_paths(const char* which = "terminator_control")
{
  ASSERT_MACRO(sun_demos);
  gEnv->SetValue("Root.Stacktrace", 0);
  setvbuf(stdout, 0, _IONBF, 0);
  Gled::AddCoreTask("exit_paths.C");
  printf("exit_paths: case %s, pid %d\n", which, getpid());

  TString w(which);
  Mountain* m = g_saturn->GetChaItOss();

  if (w == "terminator" || w == "terminator_control")
  {
    Eventor* e = make_eventor(new Eventor("Slow dancer"), 1000);
    m->Start(e);
    wait_for([e]{ return e->GetLocBeatsDone() > 0; });
    watch_terminator(w == "terminator");
  }
  else if (w == "foreign_exit")
  {
    std::thread t([]{
      std::this_thread::sleep_for(std::chrono::seconds(1));
      printf("exit_paths: a std::thread finishes the core task\n");
      Gled::CoreTaskFinished("exit_paths.C", 0);
      printf("exit_paths: CoreTaskFinished returned in the std::thread\n");
    });
    t.detach();
    printf("exit_paths: macro done, a std::thread will finish the core task\n");
    return;
  }
  else if (w == "fault")
  {
    // The dancer leaves its write lock held for good: the queen is frozen, and the
    // shutdown hangs in the join of the MIR thread, which waits for that lock.
    Eventor* other = make_eventor(new Eventor("Other lens, same queen"), 10);
    FaultingEventor* e = new FaultingEventor("Faulting dancer");
    e->fFaultAtBeat = 2;
    make_eventor(e, 20);
    m->Start(e);
    wait_for([e]{ return e->GetTotalTime() > 0 && ! e->GetRunning(); }, 3);
    g_saturn->ShootMIR(other->S_SetInterBeatMS(777));
    printf("exit_paths: a MIR to another lens of the queen executed within 2 s: %d\n",
           wait_for([other]{ return other->GetInterBeatMS() == 777; }, 2));
  }
  else
  {
    printf("exit_paths: unknown case '%s'\n", which);
  }

  printf("exit_paths: macro done, finishing the core task\n");
  Gled::CoreTaskFinished("exit_paths.C", 0);
}
