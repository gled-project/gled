// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Mountain.h"

#include <Glasses/Eventor.h>
#include <TSystem.h>

#include <set>

//#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <pthread.h>

#ifdef __APPLE__
#define _XOPEN_SOURCE
#endif
#include <ucontext.h>
#include <fenv.h> // requires _GNU_SOURCE to be defined for trap control

using namespace gled;


class MountainThread : public GThread
{
public:
  MountainThread(const Text_t* name, GThread_foo foo, void* arg=0, bool detached=false) :
    GThread(name, foo, arg, detached),
    fTerminalSignalId(SigUNDEF),
    fInSigLock(false)
  {}
  virtual ~MountainThread() {}

  ucontext_t   fTerminalSignalRetourContext;
  Signal       fTerminalSignalId;

  bool         fInSigLock;
};

/**************************************************************************/
// Rhythm section ... static level
/**************************************************************************/

void Mountain::DancerCooler(DancerInfo* di)
{
  static const Exc_t _eh("Mountain::DancerCooler ");

  ISdebug(1, _eh + GForm("thread exit for %s", di->fEventor->GetName()));

  di->fOpArg->fStop.SetNow();

  GLensWriteHolder wrlck(di->fEventor);

  DancerInfo* rdi = di->fMountain->UnregisterThread(di->fEventor);
  if (di != rdi)
  {
    ISerr(_eh + "mismatch between local and global thread data.");
  }
  di->fEventor->OnExit(di->fOpArg);
  delete di->fOpArg;
  delete di;
}

/**************************************************************************/

namespace
{
  // For signal-safe eventors -- signal handlers for USR1 and USR2.
  // Now we wait USR1 signal handler until USR2 arrives.
  // Could also be done with two contexts and a condition variable.

  void sh_DancerSuspender(GSignal*)
  {
    MountainThread* mt = (MountainThread*) GThread::Self();

    if (mt->fInSigLock)
      return;

    mt->fInSigLock = true;
    do
    {
      GTime::SleepMiliSec(1000000ul, true, false);
    } while (mt->fInSigLock);
  }

  void sh_DancerUnsuspender(GSignal*)
  {
    MountainThread* mt = (MountainThread*) GThread::Self();
    mt->fInSigLock = false;
  }


  // Handler for terminal signals -- if special handling is requested
  // by the Eventor.
  void sh_TerminalSigHandler(GSignal* sig)
  {
    // ucontext_t *sctx = (ucontext_t*) sfoo;

    fprintf(stderr, "Terminal signal handler entered ...\n");

    MountainThread* mt = (MountainThread*) GThread::Self();
    fprintf(stderr, "thread id=%d name='%s' state=%s.\n", mt->GetIndex(), mt->GetName(),
            GThread::RunningStateName(mt->GetRunningState()));

    switch (sig->fSignal)
    {
      case GThread::SigILL:
        fprintf(stderr, "Illegal instruction.\n");
        break;
      case GThread::SigBUS:
        fprintf(stderr, "Bus error.\n");
        break;
      case GThread::SigSEGV:
        fprintf(stderr, "Segmentation violation.\n");
        break;
      case GThread::SigFPE:
        fprintf(stderr, "Floating-point exception.\n");
        // The bits are not set ... seems trap setting overrides it.
        // {
        //   int foo = fetestexcept(FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
        //   printf(" FE: DIVBYZERO=%d, INVALID=%d, OVERFLOW=%d\n", foo & FE_DIVBYZERO, foo & FE_INVALID, foo & FE_OVERFLOW);
        // }
        // Clear excepts - no need.
        break;

      default:
        fprintf(stderr, "Unexpected signal %d\n", sig->fSignal);
        break;
    }

    gSystem->StackTrace();

    mt->fTerminalSignalId = sig->fSignal;

    if (setcontext(&mt->fTerminalSignalRetourContext))
    {
      perror("Mountain -- setcontext failed in signal handler (will exit):");
      gSystem->Exit(sig->fSignal);
    }
  }
}

namespace
{
  // Acts on a stop or a suspend, from the beat before or from outside, before the next beat, and holds a suspended
  // dancer here. Returns false when the dancer leaves.
  bool stay_on_stage(DancerInfo* di, bool exit_p, bool& suspend_p)
  {
    Operator::Arg* op_arg = di->fOpArg;
    bool suspend_now;
    {
      GMutexHolder lck(di->fOpArg->fSuspendidor);
      if (exit_p || di->fShouldExit)
        return false;
      suspend_now = suspend_p || di->fShouldSuspend;
      if (suspend_now)
        di->fSuspended = true;
    }

    if (suspend_now)
    {
      // The state is decided; the eventor's flag only reflects it, and reads it back.
      {
        GLensWriteHolder wrlck(di->fEventor);
        di->fEventor->OnSuspend(op_arg);
      }
      if (op_arg->fSignalSafe)
        di->fThread->Kill(GThread::SigUSR1);

      GMutexHolder lck(di->fOpArg->fSuspendidor);
      if ( ! op_arg->fSignalSafe)
      {
        while (di->fSuspended && ! di->fShouldExit)
          di->fOpArg->fSuspendidor.Wait();
      }
      if (di->fShouldExit)
        return false;
      // The eventor's own wait, from OE_Wait, is over.
      suspend_p = false;
    }

    return true;
  }

  // Sleeps until the next beat is due. Returns false when a stop or a suspend wakes the dancer first.
  bool wait_for_beat(DancerInfo* di, const GTime& next_beat)
  {
    Operator::Arg* op_arg = di->fOpArg;
    if (next_beat > GTime::Now())
    {
      if (op_arg->fSignalSafe)
      {
        Long64_t ms = (next_beat - GTime::Now()).ToMiliSec();
        if (ms > di->fEventor->GetInterBeatMS()) ms = di->fEventor->GetInterBeatMS();
        if (ms > 0) gSystem->Sleep(UInt_t(ms));
      }
      else
      {
        bool woken;
        {
          GMutexHolder lck(di->fOpArg->fSuspendidor);
          di->fSleeping = true;
          while ( ! di->fShouldExit && ! di->fShouldSuspend)
          {
            if (di->fOpArg->fSuspendidor.TimedWaitUntil(next_beat))
              break;
          }
          woken = di->fShouldExit || di->fShouldSuspend;
          di->fSleeping = false;
        }
        if (woken)
          return false;
      }
    }

    return true;
  }

  // Runs one beat, PreBeat, Operate and PostBeat, and does what the operator's exceptions ask for.
  void dance_beat(DancerInfo* di, bool& exit_p, bool& suspend_p)
  {
    static const Exc_t _eh("Mountain::DancerBeat ");

    Operator::Arg* op_arg = di->fOpArg;
    bool exc_p = false;
    exit_p = suspend_p = false;

    op_arg->fBeatStart.SetNow();
    ++op_arg->fBeatID;
    try
    {
      {
        GLensWriteHolder wrlck(di->fEventor);
        di->fEventor->PreBeat(op_arg);
      }
      // Operate this the only method NOT called with write lock.
      di->fEventor->Operate(op_arg);
      {
        GLensWriteHolder wrlck(di->fEventor);
        di->fEventor->PostBeat(op_arg);
      }
    }
    catch (Operator::Exception& op_exc)
    {
      exc_p = true;

      switch (op_exc.fExc)
      {
        case Operator::OE_Done:
        {
          GLensWriteHolder wrlck(di->fEventor);
          di->fEventor->PostDance(op_arg);
          exit_p = true;
          break;
        }
        case Operator::OE_Continue:
        {
          GLensWriteHolder wrlck(di->fEventor);
          di->fEventor->OnContinue(op_arg, op_exc);
          break;
        }
        case Operator::OE_Wait:
        {
          GLensWriteHolder wrlck(di->fEventor);
          di->fEventor->OnWait(op_arg, op_exc);
          suspend_p = true;
          break;
        }
        case Operator::OE_Stop:
        {
          GLensWriteHolder wrlck(di->fEventor);
          di->fEventor->OnStop(op_arg, op_exc);
          exit_p = true;
          break;
        }
        case Operator::OE_Break:
        {
          ISerr(_eh + GForm("[%s] Exit with Break", di->fEventor->GetName()));
          GLensWriteHolder wrlck(di->fEventor);
          di->fEventor->OnBreak(op_arg, op_exc);
          exit_p = true;
          break;
        }
      }
    }
    catch (Exc_t& exc)
    {
      exc_p = true;
      ISerr(_eh + GForm("[%s] Unhandled exception, breaking event loop, Exc_t: '%s'",
                        di->fEventor->GetName(), exc.Data()));
      GLensWriteHolder wrlck(di->fEventor);
      di->fEventor->OnBreak(op_arg, exc);
      exit_p = true;
    }
    catch (std::exception& exc)
    {
      exc_p = true;
      ISerr(_eh + GForm("[%s] Unhandled exception, breaking event loop, std::exception: '%s'",
                        di->fEventor->GetName(), exc.what()));
      GLensWriteHolder wrlck(di->fEventor);
      di->fEventor->OnBreak(op_arg, exc.what());
      exit_p = true;
    }
    catch (...)
    {
      exc_p = true;
      ISerr(_eh + GForm("[%s] Unhandled unknown exception, breaking event loop.",
                        di->fEventor->GetName()));
      GLensWriteHolder wrlck(di->fEventor);
      di->fEventor->OnBreak(op_arg, "");
      exit_p = true;
      throw;
    }

    op_arg->fBeatStop.SetNow();
    op_arg->fBeatSum += op_arg->fBeatStop - op_arg->fBeatStart;
    if (!exc_p && !op_arg->fContinuous)
    {
      GLensWriteHolder wrlck(di->fEventor);
      di->fEventor->PostDance(op_arg);
      exit_p = true;
    }

  }
}

void* Mountain::DancerBeat(DancerInfo* di)
{
  static const Exc_t _eh("Mountain::DancerBeat ");

  void* err_ret = (void*) 1;

  GThread::SetCancelState(GThread::CS_Enable);
  GThread::SetCancelType(GThread::CT_Async);
  //GThread::SetCancelType(GThread::CT_Deferred);

  { // Signal handle init; only used for SignalSafe threads
    GThread::SetSignalHandler(GThread::SigUSR1, sh_DancerSuspender);
    GThread::SetSignalHandler(GThread::SigUSR2, sh_DancerUnsuspender);
    GThread::UnblockSignal(GThread::SigUSR1);
    GThread::UnblockSignal(GThread::SigUSR2);
  }

  GThread::Self()->SetTerminalPolicy(GThread::TP_ThreadExit);

  Operator::Arg* op_arg = di->fOpArg;
  op_arg->fStart.SetNow();
  op_arg->fBeatID = -1;
  {
    GLensWriteHolder wrlck(di->fEventor);
    di->fEventor->OnStart(op_arg);
  }

  {
    if (di->fEventor->GetTrapILL())
    {
      GThread::SetSignalHandler(GThread::SigILL, sh_TerminalSigHandler);
    }

    if (di->fEventor->GetTrapBUS())
    {
      GThread::SetSignalHandler(GThread::SigBUS, sh_TerminalSigHandler);
    }

    if (di->fEventor->GetTrapSEGV())
    {
      GThread::SetSignalHandler(GThread::SigSEGV, sh_TerminalSigHandler);
    }

    if (di->fEventor->GetTrapFPE())
    {
      GThread::SetSignalHandler(GThread::SigFPE, sh_TerminalSigHandler);

      // This is platform dependant.
#ifdef __APPLE__
      fenv_t fe;
      fegetenv(&fe);
#if (defined(__ppc__) || defined(__ppc64__))
      fe |= (FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
#elif (defined (__i386__) || defined( __x86_64__ ))
      fe.__control |= (FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
      fe.__mxcsr   |= (FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
#else
#error Unknown architecture
#endif
      fesetenv(&fe);
#else
      feenableexcept(FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
#endif
    }

    MountainThread *mt = (MountainThread*) di->fThread;

    if (getcontext(&mt->fTerminalSignalRetourContext))
    {
      perror("getcontext failed:");
      return err_ret;
    }

    if (mt->fTerminalSignalId != GThread::SigUNDEF)
    {
      printf("Strange strange -- who was dead now walks again.\n  The number of his cross was %d and its name %s.\n",
             mt->fTerminalSignalId, GThread::SignalName(mt->fTerminalSignalId));
      int foo = fetestexcept(FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
      printf(" FE: DIVBYZERO=%d, INVALID=%d, OVERFLOW=%d\n", foo & FE_DIVBYZERO, foo & FE_INVALID, foo & FE_OVERFLOW);

      di->fEventor->OnTerminalSignal(op_arg, mt->fTerminalSignalId);

      mt->fTerminalSignalId = GThread::SigUNDEF;
    }
  }

  bool exit_p = false, suspend_p = false;

  // The first beat is due at once, and each later one the inter-beat time after the start of the beat before it.
  GTime next_beat(GTime::I_Now);

  while (stay_on_stage(di, exit_p, suspend_p))
  {
    if ( ! wait_for_beat(di, next_beat))
      continue;
    dance_beat(di, exit_p, suspend_p);
    next_beat = op_arg->fBeatStart + GTime::MiliSec(di->fEventor->GetInterBeatMS());
  }
  return 0;
}

/**************************************************************************/
// Rhythm section ... Mountain<->Eventor interface
/**************************************************************************/

void Mountain::Start(Eventor* e, bool suspend_immediately)
{
  static const Exc_t _eh("Mountain::Start ");

  if (bInSuspend)
  {
    // !!! should use mutex ... rethink suspend all !!!
    // In fact ... should add it to on stage w/ fThread=0 ...
    ISerr(_eh + "Mountain suspended, stalling.");
    return;
  }

  // Every Start and every leaving dancer hold the eventor's write lock, so
  // the entry cannot appear or go between the check and the insertion.
  GLensWriteHolder wrlck(e);
  {
    GMutexHolder stg_lck(hStageLock);
    if (hOnStage.find(e) != hOnStage.end())
    {
      ISerr(_eh + "Thread of " + e->GetName() + " already alive.");
      return;
    }
  }

  // A dancer goes on stage only with its operator argument.
  Operator::Arg* op_arg = e->PreDance();
  if (op_arg == 0)
  {
    ISerr(_eh + "PreDance of " + e->GetName() + " failed.");
    return;
  }

  GThread* t = new MountainThread("Mountain-DancerBeat",
                                  (GThread_foo) DancerBeat, 0,
                                  true);
  DancerInfo* di = new DancerInfo(t, e, this, op_arg);
  di->fShouldSuspend = suspend_immediately;
  t->SetStartArg((void*) di);
  t->CleanupPush((GThread_cu_foo) DancerCooler, di);
  {
    GMutexHolder stg_lck(hStageLock);
    hOnStage[e] = di;
  }

  if (t->Spawn())
  {
    ISerr(_eh + "spawning the thread of " + e->GetName() + " failed.");
    // Leave the stage through DancerCooler, as a dancer does.
    op_arg->fStart.SetNow();
    t->CleanupPop(true);
    delete t;
  }
}

/**************************************************************************/

namespace
{
  // Asks a dancer to stop, with its fSuspendidor held.
  void stop_thread_l(DancerInfo* di)
  {
    if(di->fOpArg->fSignalSafe) {
      if(di->fSuspended) {
        di->fShouldExit = true;
        di->fThread->Kill(GThread::SigUSR2);
      } else {
        di->fOpArg->fSignalodor.Lock();
        di->fThread->Cancel();
        di->fOpArg->fSignalodor.Unlock();
      }
    } else {
      di->fShouldExit = true;
      if(di->fSuspended || di->fSleeping) {
        di->fOpArg->fSuspendidor.Signal();
      }
    }
  }
}

void Mountain::stop_thread(DancerInfo* di)
{
  di->fOpArg->fSuspendidor.Lock();
  stop_thread_l(di);
  di->fOpArg->fSuspendidor.Unlock();
}

void Mountain::Stop(Eventor* e)
{
  hStageLock.Lock();
  hEv2DI_i i = hOnStage.find(e);
  if(i == hOnStage.end() || i->second==0) {
    hStageLock.Unlock();
    ISerr(GForm("Mountain::Stop ... can't find thread of %s",
                e->GetName()));
    return;
  }
  DancerInfo* di = i->second;
  hStageLock.Unlock();

  stop_thread(di);
}

void Mountain::Suspend(Eventor* e)
{
  hStageLock.Lock();
  hEv2DI_i i = hOnStage.find(e);
  if(i == hOnStage.end() || i->second==0) {
    hStageLock.Unlock();
    ISerr(GForm("Mountain::Suspend ... can't find thread of %s",
                e->GetName()));
    return;
  }
  DancerInfo* di = i->second;
  hStageLock.Unlock();

  di->fOpArg->fSuspendidor.Lock();
  if(di->fOpArg->fSignalSafe) {
    di->fOpArg->fSignalodor.Lock();
    di->fThread->Kill(GThread::SigUSR1);
    di->fOpArg->fSignalodor.Unlock();
    di->fSuspended = true;
  } else {
    di->fShouldSuspend = true;
    if(di->fSleeping) {
      di->fOpArg->fSuspendidor.Signal();
    }
  }
  di->fOpArg->fSuspendidor.Unlock();

  // OnSuspend posts a MIR, so it runs outside fSuspendidor, under the caller's write lock.
  if(di->fOpArg->fSignalSafe) {
    di->fEventor->OnSuspend(di->fOpArg);
  }
}

void Mountain::Resume(Eventor* e)
{
  hStageLock.Lock();
  hEv2DI_i i = hOnStage.find(e);
  if(i == hOnStage.end() || i->second==0) {
    hStageLock.Unlock();
    ISerr(GForm("Mountain::Resume ... can't find thread of %s",
                e->GetName()));
    return;
  }
  DancerInfo* di = i->second;
  hStageLock.Unlock();

  di->fOpArg->fSuspendidor.Lock();
  di->fSuspended = false;
  di->fShouldSuspend = false;
  if(di->fOpArg->fSignalSafe) {
    di->fThread->Kill(GThread::SigUSR2);
  } else {
    di->fOpArg->fSuspendidor.Signal();
  }
  di->fOpArg->fSuspendidor.Unlock();

  // Outside fSuspendidor, under the caller's write lock, as in Suspend.
  di->fEventor->OnResume(di->fOpArg);
}

void Mountain::Cancel(Eventor* e)
{
  hStageLock.Lock();
  hEv2DI_i i = hOnStage.find(e);
  if(i == hOnStage.end() || i->second==0) {
    hStageLock.Unlock();
    ISerr(GForm("Mountain::Cancel ... can't find thread of %s",
                e->GetName()));
    return;
  }
  DancerInfo* di = i->second;
  hStageLock.Unlock();

  di->fThread->Cancel();
}

/**************************************************************************/

bool Mountain::IsDancing(Eventor* e, bool* suspended)
{
  // The caller holds the eventor's write lock, which keeps a dancer from leaving.
  hStageLock.Lock();
  hEv2DI_i i = hOnStage.find(e);
  if(i == hOnStage.end() || i->second==0) {
    hStageLock.Unlock();
    return false;
  }
  DancerInfo* di = i->second;
  hStageLock.Unlock();

  if(suspended) {
    GMutexHolder lck(di->fOpArg->fSuspendidor);
    *suspended = di->fSuspended;
  }
  return true;
}

/**************************************************************************/

DancerInfo* Mountain::UnregisterThread(Eventor* e)
{
  static const Exc_t _eh("Mountain::UnregisterThread ");

  GMutexHolder stg_lck(hStageLock);
  hEv2DI_i i = hOnStage.find(e);
  if(i == hOnStage.end() || i->second==0) {
    ISerr(_eh + GForm("thread of %s not found.", e->GetName()));
    return 0;
  }
  DancerInfo* ret = i->second;
  hOnStage.erase(i);
  return ret;
}

void Mountain::WipeThread(Eventor* e)
{
  DancerInfo* di = UnregisterThread(e);
  delete di;
}

/**************************************************************************/
// Suspending
/**************************************************************************/

Int_t Mountain::SuspendAll()
{
  // Tries to suspend all operators ...
  // fails miserably if some threads have longer periods ... should timeout!!!!
  //
  // Also ... this is not entirely appropriate.
  // Should have per-queen list of threads ... ie dancers.
  // For each of them should also know in what way it affects other structures.

  hSuspendCond.Lock(); // unlocked in resume all
  hSuspendCount = 0;
  bInSuspend = true;
  UInt_t n;
  hStageLock.Lock(); n = hOnStage.size(); hStageLock.Unlock();
  if (n == 0)
  {
    //hSuspendCond.Unlock();
    return 0;
  }
  do
  {
    int ws = hSuspendCond.TimedWait(GTime::MiliSec(5));
    if (ws == 0) hSuspendCount++;
    hStageLock.Lock(); n = hOnStage.size(); hStageLock.Unlock();
    if (ws && hSuspendCount < n)
    {
      ISerr("Mountain::SuspendAll timed out ... stalling");
      //hSuspendCond.Unlock();
      return 1;
    }
  } while(hSuspendCount < n);
  ISmess(GForm("Mountain::SuspendAll success ... %d threads SIGSUSP-ed",
               hSuspendCount));
  //hSuspendCond.Unlock();
  return 0;
}

void Mountain::ResumeAll()
{
  if(bInSuspend==false) return;
  bInSuspend = false;
  hStageLock.Lock();
  for(hEv2DI_i i=hOnStage.begin(); i!=hOnStage.end(); i++) {
    hSuspendCount--;
    if(i->second->fSuspended) {
      ISmess(GForm("Mountain::RestartAll restarting thread of %s",
                   i->second->fEventor->GetName()));
      i->second->fSuspended = false;
      i->second->fThread->Kill(GThread::SigUSR2);
    }
  }
  hStageLock.Unlock();
  hSuspendCond.Unlock();
}

void Mountain::ConsiderSuspend(DancerInfo* di)
{
  // Called from each DancerBeat ... like offering the mountain to suspend it

  if(bInSuspend) {
    hSuspendCond.Lock(); hSuspendCond.Signal(); hSuspendCond.Unlock();
    ISmess(GForm("Mountain::ConsiderSuspend suspending thread of %s",
                 di->fEventor->GetName()));
    di->fSuspended = true;
    di->fThread->Kill(GThread::SigUSR1);
  }
}

/**************************************************************************/

void Mountain::Shutdown()
{
  // Called from Saturn on shutdown. Kills all threads.
  // hStageLock keeps the dancers on stage, so under it a dancer's fSuspendidor
  // is only tried; a dancer whose lock is busy is asked in a later round.

  std::set<DancerInfo*> asked;
  auto ask = [&]() {
    for(hEv2DI_i i=hOnStage.begin(); i!=hOnStage.end(); ++i) {
      DancerInfo* di = i->second;
      if(asked.count(di) == 0 && di->fOpArg->fSuspendidor.TryLock() == GMutex::ok) {
        stop_thread_l(di);
        di->fOpArg->fSuspendidor.Unlock();
        asked.insert(di);
      }
    }
  };

  hStageLock.Lock();
  if(hOnStage.size() == 0) {
    hStageLock.Unlock();
    return;
  }
  ask();
  hStageLock.Unlock();

  int  count = 0;
  while(1) {
    gSystem->Sleep(100);
    hStageLock.Lock();
    int n = hOnStage.size();
    ask();
    if(n > 0 && count > 10) {
      for(hEv2DI_i i=hOnStage.begin(); i!=hOnStage.end(); ++i) {
        i->second->fThread->Cancel();
      }
    }
    hStageLock.Unlock();
    if(n == 0) break;
    ISmess(GForm("Mountain::Shutdown waiting for %d threads", n));
    ++count;
  }
  ISmess("Mountain::Shutdown all threads stopped");
}
