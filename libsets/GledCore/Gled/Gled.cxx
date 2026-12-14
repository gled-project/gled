// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "Gled.h"
#include "gled-config-build.h"

#include <Gled/GledNS.h>
#include <Gled/GMutex.h>
#include <Gled/GCondition.h>
#include <Gled/GThread.h>
#include <Gled/TRootXTReq.h>
#include <Gled/GKeyRSA.h>
#include <Ephra/Saturn.h>
#include <Glasses/ZQueen.h>
#include <Glasses/SaturnInfo.h>
#include <Glasses/ShellInfo.h>

#include <TSystem.h>
#include <TSysEvtHandler.h>
#include <TTimer.h>
#include <TROOT.h>
#include <TInterpreter.h>
#include <TRint.h>
#include <TObjArray.h>
#include <TObjString.h>
#include <TException.h>
#include <TMath.h>
#include <TPRegexp.h>
#include <TPluginManager.h>
#include <TSocket.h>
#include <TObjectTable.h>
#include <TSystemDirectory.h>
#include <TThread.h>
#include <TH1.h>
#include <Getline.h>
#include <TEnv.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <fstream>
#include <thread>

#include <cerrno>
#include <unistd.h>

// Needed for daemon socket hack ...
#include <sys/socket.h>

using namespace gled;

extern void *GledCore_GLED_init;

/**************************************************************************/

Gled* Gled::theOne      = 0;
int   Gled::sExitStatus = 0;

// Core tasks and auto-exit: one process has one Gled, so the state is local to this file.
namespace
{
  GMutex   sCoreTaskMutex;
  Int_t    sCoreTaskRefCount   = 0;     // Started minus finished core tasks; negative after unmatched finishes.
  Int_t    sCoreTaskStatus     = 0;     // The first non-zero status a finished core task reported.
  Bool_t   sCoreTaskStarted    = false; // Whether any core task was ever started.
  Bool_t   sAutoExitOn         = false;
  Bool_t   sAutoExitArmed      = false; // Time 0: the command-line macros have returned.
  Bool_t   sAutoExitMinReached = false;
  Bool_t   sAutoExitDone       = false;
  Double_t sAutoExitTtlMin     = -1;    // Earliest and latest exit in seconds from time 0, -1 when not given.
  Double_t sAutoExitTtlMax     = -1;

  bool   auto_exit_due_l();
  void   arm_auto_exit();
  void*  auto_exit_ttl_tl(void*);
  double parse_seconds(const TString& opt, const TString& arg);

  // Once Gled::Exit has begun the shutdown, gled aborts if it has not ended within this time.
  const int                sShutdownDeadlineSec = 30;
  std::atomic<const char*> sShutdownStep{"none"};

  void*  shutdown_deadline_tl(void*);
}

int Gled::GetExitStatus()
{
  return sExitStatus;
}

void Gled::SetShutdownStep(const char* step)
{
  sShutdownStep = step;
}

//==============================================================================

void Gled::AddCoreTask(const char* name)
{
  Int_t count;
  {
    GMutexHolder lck(sCoreTaskMutex);
    count = ++sCoreTaskRefCount;
    sCoreTaskStarted = true;
  }
  ISmess(TString::Format("Gled core task started: '%s'; count %d.", name, count));
}

void Gled::CoreTaskFinished(const char* name, Int_t status)
{
  Int_t count, exit_status;
  bool  exit_now;
  {
    GMutexHolder lck(sCoreTaskMutex);
    if (sCoreTaskStatus == 0) sCoreTaskStatus = status;
    count       = --sCoreTaskRefCount;
    exit_status = sCoreTaskStatus;
    exit_now    = auto_exit_due_l();
  }
  ISmess(TString::Format("Gled core task finished: '%s', status %d; count %d.", name, status, count));
  if (exit_now)
  {
    ISmess(TString::Format("Gled auto-exit: core-task count %d, exit status %d.", count, exit_status));
    theOne->Exit(exit_status);
  }
}

namespace
{

// The rule, with the lock held: from the earliest exit time on, no task open, and a task ever started or an
// earliest exit time given; only once. The latest exit time is auto_exit_ttl_tl's.
bool auto_exit_due_l()
{
  if ( ! sAutoExitOn || ! sAutoExitArmed || ! sAutoExitMinReached || sCoreTaskRefCount > 0 || sAutoExitDone ||
       ! (sCoreTaskStarted || sAutoExitTtlMin >= 0))
    return false;
  sAutoExitDone = true;
  return true;
}

// Time 0, once the command-line macros have returned: auto-exit may fire from now on, and the times start.
void arm_auto_exit()
{
  Int_t count, exit_status;
  bool  exit_now, no_task;
  {
    GMutexHolder lck(sCoreTaskMutex);
    sAutoExitArmed      = true;
    sAutoExitMinReached = sAutoExitTtlMin <= 0;
    count       = sCoreTaskRefCount;
    exit_status = sCoreTaskStatus;
    exit_now    = auto_exit_due_l();
    no_task     = sAutoExitOn && ! sCoreTaskStarted;
  }
  if (sAutoExitTtlMin > 0 || sAutoExitTtlMax >= 0)
  {
    GThread *thr = new GThread("Gled-AutoExitTtl", (GThread_foo) auto_exit_ttl_tl, (void*) 0, true);
    thr->Spawn();
  }
  if (no_task && ! exit_now)
  {
    if (sAutoExitTtlMin >= 0)
    {
      ISmess(TString::Format("Gled auto-exit: the macros started no core task; without one gled exits at the earliest "
                             "exit time, %g s.", sAutoExitTtlMin));
    }
    else if (sAutoExitTtlMax >= 0)
    {
      ISmess(TString::Format("Gled auto-exit: the macros started no core task; without one gled exits only at the "
                             "latest exit time, %g s.", sAutoExitTtlMax));
    }
    else
    {
      ISwarn("Gled auto-exit: the macros started no core task; without one gled will not exit by itself.");
    }
  }
  if (exit_now)
  {
    ISmess(TString::Format("Gled auto-exit: core-task count %d, exit status %d.", count, exit_status));
    Gled::theOne->Exit(exit_status);
  }
}

// The earliest exit time lets the rule fire; at the latest gled exits whatever runs, with 124 if core tasks are open.
void* auto_exit_ttl_tl(void*)
{
  // One thread for both times, counted from now, time 0: the earliest exit time, if given, then the latest.
  const GTime t0 = GTime::Now();
  GCondition  cond;
  for (int stage = 0; stage < 2; ++stage)
  {
    const bool   at_max = stage == 1;
    const double ttl    = at_max ? sAutoExitTtlMax : sAutoExitTtlMin;
    if (at_max ? ttl < 0 : ttl <= 0) continue;

    const GTime end = t0 + GTime(ttl);
    cond.Lock();
    while (GTime::Now() < end) cond.TimedWaitUntil(end);
    cond.Unlock();

    Int_t count, exit_status;
    bool  exit_now;
    {
      GMutexHolder lck(sCoreTaskMutex);
      if (sAutoExitDone) return 0;
      count = sCoreTaskRefCount;
      if (at_max)
      {
        if (count > 0 && sCoreTaskStatus == 0) sCoreTaskStatus = 124;
        sAutoExitDone = true;
        exit_now      = true;
      }
      else
      {
        sAutoExitMinReached = true;
        exit_now = auto_exit_due_l();
      }
      exit_status = sCoreTaskStatus;
    }
    if (at_max && count > 0)
    {
      ISwarn(TString::Format("Gled auto-exit: the latest exit time, %g s, is reached with %d core task%s open; "
                             "exit status %d.", ttl, count, count == 1 ? "" : "s", exit_status));
    }
    else
    {
      const TString st = exit_now ? TString::Format(", exit status %d", exit_status) : TString();
      ISmess(TString::Format("Gled auto-exit: the %s exit time, %g s, is reached; core-task count %d%s.",
                             at_max ? "latest" : "earliest", ttl, count, st.Data()));
    }
    if (exit_now)
    {
      Gled::theOne->Exit(exit_status);
      return 0;
    }
  }
  return 0;
}

// Seconds with an optional fraction and an optional trailing s: 20, 2.5 or 20s.
double parse_seconds(const TString& opt, const TString& arg)
{
  char *end;
  const double t = strtod(arg, &end);
  if (end == arg.Data() || (*end != 0 && strcmp(end, "s") != 0) || ! (t >= 0))
  {
    std::cerr << "Error: " << opt << " takes seconds, as 20, 2.5 or 20s; got '" << arg << "'.\n";
    exit(1);
  }
  return t;
}

} // end anonymous namespace

void Gled::EnableAutoExit()
{
  GMutexHolder lck(sCoreTaskMutex);
  sAutoExitOn = true;
}

/**************************************************************************/

void Gled::next_arg_or_die(lStr_t& args, lStr_i& i, bool allow_single_minus)
{
  lStr_i j = i;
  if (++j == args.end() || j->EndsWith(".C") ||
      ((*j)[0] == '-' && ! (*j == '-' && allow_single_minus)))
  {
    std::cerr <<"Error: option "<< *i <<" requires an argument.\n";
    exit(1);
  }
  i = j;
}

/**************************************************************************/

Gled::Gled() :
  mSaturn       (0),
  bIsSun        (false),
  mSunKey       (0),
  bQuit         (false),
  bHasPrompt    (true),
  bShowSplash   (true),
  bPreExec      (false),
  bAutoSpawn    (false),
  bEarlySrvSock (false),
  bAllowMoons   (false),
  bIsDaemon     (false),
  mRootWebDisplay("off"),
  mPidFile      (0),
  bSetupFinished(false),
  bRootAppRunning(false),
  mRootApp      (0),
  mLoggingMutex (GMutex::recursive),
  mLogFile      (0),
  mExitCondVar  (0),
  mRootAppThread(0),
  mExitThread   (0)
{
  if (theOne)
  {
    fprintf(stderr, "Gled::Gled trying to instantiate another Gled object.\n");
    exit(1);
  }

  theOne = this;

  // Set-up SaturnInfo, set defaults

  mSaturnInfo = new SaturnInfo;
  mSaturnInfo->SetHostName(gSystem->HostName());

  SysInfo_t sys; gSystem->GetSysInfo(&sys);
  MemInfo_t mem; gSystem->GetMemInfo(&mem);

  mSaturnInfo->SetOS        (sys.fOS);
  mSaturnInfo->SetCPU_Model (sys.fModel);
  mSaturnInfo->SetCPU_Type  (sys.fCpuType);
  mSaturnInfo->SetCPU_Freq  (sys.fCpuSpeed);
  mSaturnInfo->SetCPU_Num   (sys.fCpus);
  mSaturnInfo->SetMemory    (mem.fMemTotal);
  mSaturnInfo->SetSwap      (mem.fSwapTotal);

  mLogFileName = "<stdout>"; mLogFile = 0;
  mOutFileName = "<stdout>";
  mErrFileName = "<stderr>";

  // Figure out libdir and datadir, can also be passed as arguments later.
  TString gsys(gSystem->Getenv("GLEDSYS"));
  if (gsys.IsNull())
  {
#ifdef GLED_PREFIX
    mIncDir  = GLED_INC_DIR;
    mLibDir  = GLED_LIB_DIR;
    mDataDir = GLED_DATA_DIR;
#endif
  }
  else
  {
    mIncDir  = gsys + "/include";
    mLibDir  = gsys + "/lib";
    mDataDir = gsys;
  }
  mHomeDir = gSystem->HomeDirectory();

  mAuthDir = GForm("%s/.gled/auth", mHomeDir.Data());
  mDefEyeIdentity = "guest";
}

void Gled::AddArgument(const char* arg)
{
  // Add a command-line argument.

  mArgs.push_back(arg);
}

namespace
{
  bool s_log_flush = false; // --logflush
}

void Gled::ReadArguments(int argc, char **argv)
{
  // Read given command-line arguments, zeroth argument is taken as
  // command name.

  mCmdName = argv[0];
  for (int i = 1; i < argc; ++i)
  {
    mArgs.push_back(argv[i]);
  }
}

void Gled::ParseArguments(Bool_t allow_daemon)
{
  // Parse command-line arguments.

  lStr_i i  = mArgs.begin();
  while (i != mArgs.end())
  {
    lStr_i start = i;

    if (*i == "-h" || *i == "-help" || *i == "--help" || *i == "-?")
    {
      const char* daemon_help = "";
      if (allow_daemon)
      {
        daemon_help = 
             "  --daemon            run as daemon; implies --noprompt, std streams get closed\n";
      }

      printf(
             "Arguments: [options] [dir] [file(s)]\n"
             "                     dir   ~ cd to dir prior to exec of files\n"
             "                     files ~ ROOT macro scripts to process\n"
             "\n"
             "  Short options use a single '-' and can not be aggregated.\n"
             "\n"
             "Gled options:\n"
             "-------------\n"
             "  --datadir   <dir>   directory containing Gled data\n"
             "  --libdir    <dir>   directory containing Gled libraries\n"
             "  --preexec <m1:m2..> pre-exec specified macros\n"
             "  --r[un]             spawn Saturn/Sun immediately (before processing files)\n"
             "                      Saturn if -master is specified, Sun otherwise\n"
             "  --opensrvsock       open server socket early on (needed for eyes over IP)\n"
             "  --allowmoons        accept moon connections\n"
             "  --root-web  <type>  ROOT web display for TCanvas & co., as root --web=<type>:\n"
             "                      on, chrome, firefox, server:<port>, ... (def: off;\n"
             "                      a web display starts an http server thread)\n"
             "  --noprompt          no ROOT prompt (runs TApplication insted of TRint)\n"
             "  --auto-exit         exit when the core tasks started by the macros have all\n"
             "                      finished (Gled::AddCoreTask, CoreTaskFinished). The exit\n"
             "                      status is that of the first task that failed, else 0.\n"
             "                      Without a core task gled keeps running.\n"
             "  --auto-exit-ttl-min <s>\n"
             "                      do not exit before <s> seconds; implies --auto-exit.\n"
             "                      A run without core tasks exits at <s>.\n"
             "  --auto-exit-ttl-max <s>\n"
             "                      exit after <s> seconds at the latest, also when core\n"
             "                      tasks are still running; the exit status is then 124.\n"
             "                      Can be used without --auto-exit.\n"
             "                      Both times count from the moment the command-line macros\n"
             "                      have returned; <s> is in seconds: 20, 2.5 or 20s.\n"
             "                      In a script, give --noprompt as well.\n"
             "%s"                   // daemon_help
             "  --pidfile   <file>  write PID into given file\n"
             "  --s[ssize]  <num>   specify size of sun-space (can be eg. 2e20)\n"
             "  --p[ort]    <num>   specify server port (def: 9061)\n"
             "  --portscan  <num>   if server port can not be opened, try <num> higher ports\n"
             "  --m[aster] <host>[:<port>] master Saturn address (def port: 9061)\n"
             "  --n[ame]    <str>   name of Saturn\n"
             "  --t[itle]   <str>   title of Saturn\n"
             "\n"
             "Logging options:\n"
             "  --log    <file>     specify log file name (saturn:'<stdout>', gled:'<null>')\n"
             "                      shorthands: '-' => <null>, '+' => <stdout>\n"
             "  --out    <file>     specify file name for stdout redirection\n"
             "  --err    <file>     specify file name for stderr redirection\n"
             "  --outerr <file>     specify file name for stdout and stderr redirection\n"
             "                      shorthands: '-' => <null>, '=' => same as log\n"
             "  --logflush          flush log and stdout after every line, stderr at once\n"
             "                      (follow the files live; nothing is lost on a hang)\n"
             "  --debug  <lvl>      set debug level (some messages require debug build)\n"
             "  -l                  no splash info\n"
             "\n"
             "Authentication options:\n"
             "  --auth              use authentication\n"
             "  --authdir   <str>   directory containing auth data (def: ~/.gled/auth)\n"
             "  --saturnid  <str>   identity of the Saturn (def: 'sun.absolute' or 'saturn')\n"
             "  --eyeid     <str>   default identity of Eyes (def: 'guest')\n"
             "\n"
             "Renderer loading options:\n"
             "  --rnr <r1>:<r2>:... specify which rendering libraries to load (for gled: GL)\n",
             daemon_help);
      bQuit = true;
      return;
    }
    else if (*i == "--datadir")
    {
      next_arg_or_die(mArgs, i);
      mDataDir = *i;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--libdir")
    {
      next_arg_or_die(mArgs, i);
      mLibDir = *i;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--preexec")
    {
      next_arg_or_die(mArgs, i);
      bPreExec = true;
      mPreExecString   = *i;
      mArgs.erase(start, ++i);
    }
    else if (*i ==  "-r" || *i == "--run")
    {
      bAutoSpawn = true;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--opensrvsock")
    {
      bEarlySrvSock = true;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--allowmoons")
    {
      bAllowMoons = true;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--root-web")
    {
      next_arg_or_die(mArgs, i);
      mRootWebDisplay = *i;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--noprompt")
    {
      bHasPrompt = false;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--auto-exit")
    {
      EnableAutoExit();
      mArgs.erase(start, ++i);
    }
    else if (*i == "--auto-exit-ttl-min" || *i == "--auto-exit-ttl-max")
    {
      const bool is_min = *i == "--auto-exit-ttl-min";
      next_arg_or_die(mArgs, i);
      (is_min ? sAutoExitTtlMin : sAutoExitTtlMax) = parse_seconds(is_min ? "--auto-exit-ttl-min" : "--auto-exit-ttl-max", *i);
      if (is_min) EnableAutoExit();
      mArgs.erase(start, ++i);
    }
    else if (*i == "--logflush")
    {
      s_log_flush = true;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--daemon")
    {
      if ( ! allow_daemon) {
        fprintf(stderr, "Error: %s does not support the --daemon option.\n", mCmdName.Data());
        exit(1);
      }
      bIsDaemon = true;
      bHasPrompt = false;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--pidfile")
    {
      next_arg_or_die(mArgs, i);
      mPidFile = fopen(*i, "w");
      if ( ! mPidFile) {
        fprintf(stderr, "Error: Opening of pidfile '%s' failed: %s.\n", i->Data(), strerror(errno));
        exit(1);
      }
      mArgs.erase(start, ++i);
    }
    else if (*i == "-s" || *i == "--sssize")
    {
      next_arg_or_die(mArgs, i);
      if (index(*i, 'e')) {
        int m, e, num = sscanf(*i, "%de%d", &m, &e);
        if (num != 2) { std::cerr <<"-sssize poor exp format: "<< *i <<"\n"; exit(1); }
        mSaturnInfo->SetSunSpaceSize( ID_t(TMath::Power(m, e)) );
      } else {
        mSaturnInfo->SetSunSpaceSize( ID_t(atoll(*i)) );
      }
      mArgs.erase(start, ++i);
    }
    else if (*i == "-p" || *i == "--port")
    {
      next_arg_or_die(mArgs, i);
      mSaturnInfo->SetServerPort( atoi(*i) );
      mArgs.erase(start, ++i);
    }
    else if (*i == "--portscan")
    {
      next_arg_or_die(mArgs, i);
      mSaturnInfo->SetServPortScan( atoi(*i) );
      mArgs.erase(start, ++i);
    }
    else if (*i == "-m" || *i == "--master")
    {
      next_arg_or_die(mArgs, i);
      // !!! Cast required by gcc-4.4.1-1ubuntu3, Aug 2009. Seems strange.
      char* col = (char*) strchr(*i, ':');
      if (col) {
        *(col++) = 0;
        UShort_t p = UShort_t(atoi(col));
        mSaturnInfo->SetMasterPort(p);
      }
      mSaturnInfo->SetMasterName(*i);
      mArgs.erase(start, ++i);
    }
    else if (*i == "-n" || *i == "--name")
    {
      next_arg_or_die(mArgs, i);
      mSaturnInfo->SetName(*i);
      mArgs.erase(start, ++i);
    }
    else if (*i == "-t" || *i == "--title")
    {
      next_arg_or_die(mArgs, i);
      mSaturnInfo->SetTitle(*i);
      mArgs.erase(start, ++i);
    }

    // Logging options

    else if (*i == "--log")
    {
      next_arg_or_die(mArgs, i, true);
      if (*i == "-")
      {
        mLogFileName = "<null>";
      }
      else if (*i == "+")
      {
        mLogFileName = mOutFileName;
      }
      else if (*i == "=")
      {
        fprintf(stderr, "Error: Option '--log' does not accept the '=' shorthand.\n");
        exit(1);
      }
      else
      {
        mLogFileName = *i;
      }
      mArgs.erase(start, ++i);
    }
    else if (*i == "--out")
    {
      next_arg_or_die(mArgs, i, true);
      if (*i == "-")
      {
        mOutFileName = "<null>";
      }
      else if (*i == "=")
      {
        mOutFileName = mLogFileName;
      }
      else if (*i == "+")
      {
        fprintf(stderr, "Error: Option '--out' does not accept the '+' shorthand.\n");
        exit(1);
      }
      else
      {
        mOutFileName = *i;
      }
      mArgs.erase(start, ++i);
    }
    else if (*i == "--err")
    {
      next_arg_or_die(mArgs, i, true);
      if (*i == "-")
      {
        mErrFileName = "<null>";
      }
      else if (*i == "=")
      {
        mErrFileName = mLogFileName;
      }
      else if (*i == "+")
      {
        fprintf(stderr, "Error: Option '--out' does not accept the '+' shorthand.\n");
        exit(1);
      }
      else
      {
        mErrFileName = *i;
      }
      mArgs.erase(start, ++i);
    }
    else if (*i == "--outerr")
    {
      next_arg_or_die(mArgs, i, true);
      if (*i == "-")
      {
        mOutFileName = mErrFileName = "<null>";
      }
      else if (*i == "=")
      {
        mOutFileName = mErrFileName = mLogFileName;
      }
      else
      {
        mOutFileName = mErrFileName = *i;
      }
      mArgs.erase(start, ++i);
    }
    else if (*i == "--debug")
    {
      next_arg_or_die(mArgs, i);
      G_DEBUG = atoi(*i);
      mArgs.erase(start, ++i);
    }
    else if (*i == "-l")
    {
      bShowSplash = false;
      mArgs.erase(start, ++i);
    }

    // Authentication options

    else if (*i == "--auth")
    {
      mSaturnInfo->SetUseAuth(true);
      mArgs.erase(start, ++i);
    }
    else if (*i == "--authdir")
    {
      next_arg_or_die(mArgs, i);
      mAuthDir = *i;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--saturnid")
    {
      next_arg_or_die(mArgs, i);
      mSaturnInfo->SetLogin(*i);;
      mArgs.erase(start, ++i);
    }
    else if (*i == "--eyeid")
    {
      next_arg_or_die(mArgs, i);
      mDefEyeIdentity = *i;
      mArgs.erase(start, ++i);
    }

    // Renderer loading options

    else if (*i == "--rnr")
    {
      next_arg_or_die(mArgs, i);
      mRenderers = *i;
      mArgs.erase(start, ++i);
    }
    else
    {
      ++i;
    }
  }

  if (sAutoExitTtlMin >= 0 && sAutoExitTtlMax >= 0 && sAutoExitTtlMin > sAutoExitTtlMax)
  {
    std::cerr << "Error: --auto-exit-ttl-min (" << sAutoExitTtlMin << " s) is later than --auto-exit-ttl-max ("
              << sAutoExitTtlMax << " s).\n";
    exit(1);
  }

  if (mLibDir.IsNull() || mDataDir.IsNull())
  {
    std::cerr << "libdir or datadir unknown.\n";
    exit(1);
  }
}

void Gled::Initialize()
{
  // Top level initialization function that calls all others in sequence.

  if (mPidFile)
  {
    fprintf(mPidFile, "%d\n", gSystem->GetPid());
    fclose(mPidFile);
    mPidFile = 0;
  }

  GThread::InitMain();

  SpawnTimeBeatThread();
  InitLogging();
  InitGledCore();
}

void Gled::InitLogging()
{
  // Initialize logging and redirect log, stdout and stderr according to
  // command-line options.

  // If we are daemonized, make sure that things that would otherwise go to
  // stdout or stderr now go to /dev/null.

  if (bIsDaemon)
  {
    fclose(stdin);
    stdin = fopen("/dev/null", "r");
    dup2(fileno(stdin), 0);

    if (mLogFileName == "<stdin>" || mLogFileName == "<stdout>")
    {
      mLogFileName = "<null>";
    }
    if (mOutFileName == "<stdin>" || mOutFileName == "<stdout>")
    {
      mOutFileName = "<null>";
    }
    if (mErrFileName == "<stdin>" || mErrFileName == "<stdout>")
    {
      mErrFileName = "<null>";
    }
  }

  // Handle mLogFile

  if (mLogFileName == "<null>")
  {
    mLogFile = 0;
  }
  else if (mLogFileName == "<stdout>")
  {
    mLogFile = stdout;
  }
  else if (mLogFileName == "<stderr>")
  {
    mLogFile = stderr;
  }
  else
  {
    mLogFile = fopen(mLogFileName, "a");
    if (mLogFile == 0) {
      perror("Gled::InitLogging opening of log file failed.");
      exit(1);
    }
  }

  // Handle stdout

  if ( ! mOutFileName.IsNull() && mOutFileName != "<stdout>")
  {
    bool fix_log = (mLogFile == stdout);

    fclose(stdout);
    if (mOutFileName == "<stderr>")
    {
      stdout = stderr;
    }
    else if (mOutFileName == "<null>" || (mOutFileName == mLogFileName && mLogFile == 0))
    {
      stdout = fopen("/dev/null", "w");
    }
    else if (mOutFileName == mLogFileName)
    {
      stdout = mLogFile;
    }
    else
    {
      stdout = fopen(mOutFileName, "a");
      if (stdout == 0) {
        perror("Gled::InitLogging redirection of standard output to file failed.");
        exit(1);
      }
    }

    if (fix_log) mLogFile = stdout;
  }

  // Handle stderr

  if ( ! mErrFileName.IsNull() && mErrFileName != "<stderr>")
  {
    bool fix_log = (mLogFile == stderr);
    bool fix_out = (stdout   == stderr);

    fclose(stderr);
    if (mErrFileName == "<stdout>" || mErrFileName == mOutFileName)
    {
      stderr = stdout;
    }
    else if (mErrFileName == "<null>" || (mOutFileName == mLogFileName && mLogFile == 0))
    {
      stderr = fopen("/dev/null", "w");
    }
    else if (mErrFileName == mLogFileName)
    {
      stderr = mLogFile;
    }
    else
    {
      stderr = fopen(mErrFileName, "a");
      if (stderr == 0) {
        stderr = stdout;
        perror("Gled::InitLogging redirection of standard error to file failed.");
        exit(1);
      }
    }

    if (fix_log) mLogFile = stderr;
    if (fix_out) stdout   = stderr;
  }

  if (s_log_flush)
  {
    if (mLogFile) setvbuf(mLogFile, 0, _IOLBF, 0);
    setvbuf(stdout, 0, _IOLBF, 0);
    if (stderr != stdout) setvbuf(stderr, 0, _IONBF, 0);
  }

  if (fileno(stdout) != 1) dup2(fileno(stdout), 1);
  if (fileno(stderr) != 2) dup2(fileno(stderr), 2);

  if (bShowSplash)
  {
    GMutexHolder mh(mLoggingMutex);
    message("+----------------------------------------------------------+");
    message(GForm("| This is Gled, version %s", GLED_BUILD_VERSION));
    message(GForm("|   Build date: %s", GLED_BUILD_DATE));
    message("| Gled is free software, released under GNU LGPL version 3 or later");
    message("| For further information visit http://www.gled.org/");
    message("+----------------------------------------------------------+");
    message("Gled now bootstraping.");
  }
}

void Gled::InitGledCore()
{
  gROOT->SetMacroPath(GForm(".:%s/.gled:%s/macros", mHomeDir.Data(), mDataDir.Data()));
  gInterpreter->AddIncludePath(GForm("%s/.gled",  mHomeDir.Data()));
  gInterpreter->AddIncludePath(GForm("%s/macros", mDataDir.Data()));

  TPRegexp::SetThrowAtCompileError(true);

  GledNS::GledRoot = new TDirectory("Gled", "Gled root directory");
  GledNS::InitFD(0, GledNS::GledRoot);

  TThread a_root_thread; // Enforce ROOT thread init.

  ((void(*)())GledCore_GLED_init)();

  if (mRenderers != "")
  {
    lStr_t rnrs;
    GledNS::split_string(mRenderers.Data(), rnrs, ':');
    for (lStr_i r = rnrs.begin(); r != rnrs.end(); ++r)
      GledNS::AddRenderer(*r);

    GledNS::AssertRenderers();
  }
}

void Gled::ProcessCmdLineMacros()
{
  // Prepare remaining args for ROOT, weed out remaining options

  static const Exc_t _eh("Gled::ProcessCmdLineMacros ");

  // Argument count and strings to be passed to root.
  int         rargc = 0;
  const char* rargv[24]; // ???? mArgs.size() + 2];

  gEnv->SetValue("Rint.Includes", 0);
  
  rargv[rargc++] = mCmdName.Data();
  if (!bShowSplash)
    rargv[rargc++] = "-l";
  for (lStr_i i = mArgs.begin(); i != mArgs.end(); ++i)
  {
    if ((*i)[0] == '-')
    {
      std::cerr << "Error: unknown command-line option '" << *i << "'.\n";
      exit(1);
    } else {
      rargv[rargc++] = i->Data();
    }
  }

  // Call pre-exec macros if any.
  if (bPreExec)
  {
    PreExec();
  }

  // Spawn Root Application
  if (bShowSplash)
  {
    printf("Staring ROOT command-line interpreter ...\n");
  }

  if (bHasPrompt)
  {
    mRootApp = new TRint("TRint", &rargc, (char**) rargv);
  }
  else
  {
    mRootApp = new TApplication("TApplication", &rargc, (char**) rargv);
  }

  // ROOT >= 6.30 defaults canvases to the web display, whose civetweb threads
  // are not GThreads. Use X11 unless --root-web asks for it.
  gROOT->SetWebDisplay(mRootWebDisplay);

  gROOT->GetPluginManager()->LoadHandlersFromPluginDirs("TFile");
  gROOT->GetPluginManager()->LoadHandlersFromPluginDirs("TArchiveFile");
  gROOT->GetPluginManager()->LoadHandlersFromPluginDirs("TSystem");

  // Spawn saturn
  if (bAutoSpawn)
  {
    SpawnSunOrSaturn();
  }

  // Provisional: Tmp1's ShaderRnrMod then draws every Sphere (test/README.md).
  if (gSystem->Getenv("GLED_RNR_SHADER")) AssertLibSet("Tmp1");

  try
  {
    GThread::OwnerChanger _chown(mSaturnInfo);

    // This is a shameless cut-n-paste from TRint::Run()

    Long_t retval = 0;
    Int_t  error = 0;

    if (strlen(mRootApp->WorkingDirectory()))
    {
      // if directory specified as argument make it the working directory
      gSystem->ChangeDirectory(mRootApp->WorkingDirectory());
      TSystemDirectory *workdir = new TSystemDirectory("workdir", gSystem->WorkingDirectory());
      TObject *w = gROOT->GetListOfBrowsables()->FindObject("workdir");
      TObjLink *lnk = gROOT->GetListOfBrowsables()->FirstLink();
      while (lnk) {
        if (lnk->GetObject() == w) {
          lnk->SetObject(workdir);
          lnk->SetOption(gSystem->WorkingDirectory());
          break;
        }
        lnk = lnk->Next();
      }
      delete w;
    }

    // Process shell command line input files
    if (mRootApp->InputFiles())
    {
      // Make sure that calls into the event loop
      // ignore end-of-file on the terminal.
      // fInputHandler->DeActivate();
      TIter next(mRootApp->InputFiles());
      RETRY {
        retval = 0; error = 0;
        Int_t nfile = 0;
        TObjString *file;
        while ((file = (TObjString *)next())) {
          char cmd[kMAXPATHLEN+50];
          Bool_t rootfile = kFALSE;
            
          if (file->String().EndsWith(".root") || file->String().BeginsWith("file:")) {
            rootfile = kTRUE;
          } else {
            FILE *mayberootfile = fopen(file->String(),"rb");
            if (mayberootfile) {
              char header[5];
              if (fgets(header,5,mayberootfile)) {
                rootfile = strncmp(header,"root",4)==0;
              }
              fclose(mayberootfile);
            }
          }
          if (rootfile) {
            // special trick to be able to open files using UNC path names
            if (file->String().BeginsWith("\\\\"))
              file->String().Prepend("\\\\");
            file->String().ReplaceAll("\\","/");
            const char *rfile = (const char*)file->String();
            Printf("Attaching file %s as _file%d...", rfile, nfile);
            snprintf(cmd, kMAXPATHLEN+50, "TFile *_file%d = TFile::Open(\"%s\")", nfile++, rfile);
          } else {
            Printf("Processing %s...", (const char*)file->String());
            snprintf(cmd, kMAXPATHLEN+50, ".x %s", (const char*)file->String());
          }
          if (bHasPrompt) {
            Gl_histadd(cmd);
          }

          // The ProcessLine might throw an 'exception'.  In this case,
          // GetLinem(kInit,"Root >") is called and we are jump back
          // to RETRY ... and we have to avoid the Getlinem(kInit, GetPrompt());
          retval = mRootApp->ProcessLine(cmd, kFALSE, &error);
          gCling->EndOfLineAction();
          if (retval) {
            Printf("Command '%s' returned %ld.", cmd, retval);
          }

          if (error != 0) break;
        }
      } ENDTRY;
    }
  }
  catch (std::exception& exc)
  {
    fprintf(stderr, "%sexception caught during macro processing:\n%s\n",
            _eh.Data(), exc.what());
    exit(1);
  }

  if (mRootApp->InputFiles())
  {
    mRootApp->ClearInputFiles();
  }
  if (bHasPrompt)
  {
    ((TRint*)mRootApp)->SetPrompt(mCmdName + "[%d] ");
    Getlinem(kInit, ((TRint*)mRootApp)->GetPrompt());
  }

  if (bAllowMoons)
  {
    AllowMoonConnections();
  }
}

void Gled::StopLogging()
{
  message("Logging stopped.");

  GMutexHolder mh(mLoggingMutex);

  if (mLogFile && mLogFile != stdout && mLogFile != stderr)
  {
    fclose(mLogFile);
  }
  mLogFile = 0;
}

Gled::~Gled()
{
  delete mSaturn;
  delete mRootApp;
  delete mSunKey;
}

/**************************************************************************/

void Gled::PreExec()
{
  lStr_t l;
  GledNS::split_string(mPreExecString, l, ':');
  for(lStr_i i=l.begin(); i!=l.end(); ++i)
    gROOT->Macro(i->Data());
}

/**************************************************************************/

void Gled::SpawnSunOrSaturn()
{
  if (mSaturnInfo->RefMasterName().IsNull())
  {
    SpawnSun();
  }
  else
  {
    SpawnSaturn();
  }
}

void Gled::SpawnSun()
{
  static const Exc_t _eh("Gled::SpawnSun ");

  if (mSaturn) return;
  mSaturnInfo->SetMasterPort(0);

  if (mSaturnInfo->RefName() == "SaturnInfo")
  {
    mSaturnInfo->SetName(GForm("Sun at %s", gSystem->HostName()));
  }
  if (mSaturnInfo->RefLogin().IsNull())
  {
    mSaturnInfo->SetLogin("sun.absolute");
  }

  if (mSaturnInfo->GetUseAuth())
  {
    CheckAuthDir();
    mSunKey = new GKeyRSA;
    try
    {
      mSunKey->ReadPrivKey(GetPrivKeyFile(mSaturnInfo->mLogin));
    }
    catch (Exc_t& exc)
    {
      std::cerr << _eh << "can not read server private key: " << exc << "\n";
      exit(1);
    }
  }

  mSaturn = new Saturn;
  mSaturn->Create(mSaturnInfo);
  if (bEarlySrvSock)
  {
    mSaturn->OpenServerSocket();
  }
  bIsSun = true;
}

void Gled::SpawnSaturn()
{
  static const Exc_t _eh("Gled::SpawnSaturn ");

  if (mSaturn) return;
  if (mSaturnInfo->RefName() == "SaturnInfo")
  {
    mSaturnInfo->SetName(GForm("Saturn at %s", gSystem->HostName()));
  }
  if (mSaturnInfo->RefLogin().IsNull())
  {
    mSaturnInfo->SetLogin("saturn");
  }

  CheckAuthDir();

  // Warn for missing RSA-key files
  if (GetPrivKeyFile(mSaturnInfo->mLogin, false) == 0)
  {
    ISwarn(_eh + "private key for Saturn identity not found.");
  }
  if (mDefEyeIdentity != "guest" && GetPrivKeyFile(mDefEyeIdentity, false) == 0)
  {
    ISwarn(_eh + "private key for default Eye identity not found.");
  }

  mSaturn = new Saturn;
  try
  {
    SaturnInfo* si = mSaturn->Connect(mSaturnInfo);
    if (si)
    {
      delete mSaturnInfo;
      mSaturnInfo = si;
    }
    else
    {
      std::cerr << _eh <<"failed ... dying\n";
      exit(1);
    }
    WaitUntilQueensLoaded();
    if (bEarlySrvSock)
    {
      mSaturn->OpenServerSocket();
    }
  }
  catch(Exc_t& exc)
  {
    std::cerr << _eh <<" failed ... dying at:\n  "<< exc <<"\n";
    exit(1);
  }
}

//==============================================================================

void Gled::AfterSetup(ZMIR* mir)
{
  if (bSetupFinished)
  {
    mSaturn->ShootMIR(mir);
  }
  else
  {
    mAfterSetupMirs.push_back(mir);
  }
}

void Gled::ShootAfterSetupMirs()
{
  while (! mAfterSetupMirs.empty())
  {
    mSaturn->ShootMIR(mAfterSetupMirs.front());
    mAfterSetupMirs.pop_front();
  }
}

//==============================================================================

void Gled::CheckAuthDir()
{
  static const Exc_t _eh("Gled::CheckAuthDir ");

  if (gSystem->AccessPathName(mAuthDir.Data(), kReadPermission))
  {
    ISwarn(_eh + GForm("auth dir '%s' not accessible. Use command gled-auth-init to create one.",
                       mAuthDir.Data()));
  }
}

const char* Gled::PubKeyFile(TString& id)
{
  return GForm("%s/public_keys/%s", mAuthDir.Data(), id.Data());
}

const char* Gled::PrivKeyFile(TString& id)
{
  return GForm("%s/private_keys/%s", mAuthDir.Data(), id.Data());
}

const char* Gled::GetPubKeyFile(TString& id, Bool_t use_exc)
{
  static const Exc_t _eh("Gled::GetPubKeyFile ");

  const char* ret = PubKeyFile(id);
  if (gSystem->AccessPathName(ret, kReadPermission))
  {
    if (use_exc)
      throw _eh + "can not access file:" + ret + ".";
    else
      ret = 0;
  }
  return ret;
}

const char* Gled::GetPrivKeyFile(TString& id, Bool_t use_exc)
{
  static const Exc_t _eh("Gled::GetPrivKeyFile ");

  const char* ret = PrivKeyFile(id);
  if (gSystem->AccessPathName(ret, kReadPermission))
  {
    if (use_exc)
      throw _eh + "can not access file:" + ret + ".";
    else
      ret = 0;
  }
  return ret;
}

/**************************************************************************/

Bool_t Gled::IsIdentityInGroup(const char* id, const char* group)
{
  // The group file lists one identity per line.
  if (strchr(group, '/')) return false;

  std::ifstream f(GForm("%s/groups/%s", mAuthDir.Data(), group));
  std::string   line;
  while (std::getline(f, line))
  {
    size_t b = line.find_first_not_of(" \t\r");
    if (b == std::string::npos) continue;
    size_t e = line.find_last_not_of(" \t\r");
    if (line.compare(b, e - b + 1, id) == 0) return true;
  }
  return false;
}

/**************************************************************************/

void Gled::WaitUntilQueensLoaded()
{
  // Wait until number of arriving queens is zero.

  mSaturn->RefQueenLoadCnd().Lock();
  while (true)
  {
    int n = mSaturn->GetQueenLoadNum();
    ISmess(GForm("Gled::WaitUntilQueensLoaded() #queens=%d", n));
    if (n == 0)
    {
      mSaturn->RefQueenLoadCnd().Unlock();
      break;
    }
    mSaturn->RefQueenLoadCnd().Wait();
  }
}

void Gled::AllowMoonConnections()
{
  // Signal Saturn to allow connections by Moons.

  if (mSaturn)
  {
    mSaturn->AllowMoons();
  }
}

/**************************************************************************/
// Gled stuff
/**************************************************************************/

void Gled::Run()
{
  // This is never called ... saturn.cxx just waits on the exit condition.
}

void Gled::Exit(Int_t status)
{
  static GMutex exit_moo;
  {
    GMutexHolder lck(exit_moo);
    if (mExitThread)
      return;
    {
      GMutexHolder ct_lck(sCoreTaskMutex);
      sExitStatus = sCoreTaskStatus != 0 ? sCoreTaskStatus : status;
    }
    SetShutdownStep("Gled::Exit starting the Gled Terminator.");
    mExitThread = new GThread("Gled Terminator", Exit_tl, 0, true);
    // A fault in the shutdown ends the process, whatever the policy of the thread that began it.
    mExitThread->SetTerminalPolicy(GThread::TP_SysExit);
  }
  mExitThread->Spawn();

  GThread* deadline = new GThread("Gled-ShutdownDeadline", shutdown_deadline_tl, 0, true);
  deadline->SetTerminalPolicy(GThread::TP_SysExit);
  deadline->Spawn();
}

void* Gled::Exit_tl(void*)
{
  theOne->ExitVirtual();
  SetShutdownStep("GledNS::ShutdownLibSets.");
  GledNS::ShutdownLibSets();
  // Shutdown GledCore manually, when needed.
  return 0;
}

namespace
{
// Ends a shutdown that hangs or runs on, with a core.
void* shutdown_deadline_tl(void*)
{
  std::this_thread::sleep_until(std::chrono::steady_clock::now() + std::chrono::seconds(sShutdownDeadlineSec));

  // The log goes out first, unless a stuck thread holds stdout.
  if (ftrylockfile(stdout) == 0)
  {
    fflush(stdout);
    funlockfile(stdout);
  }
  char buf[512];
  int  len = snprintf(buf, sizeof(buf), "Gled shutdown deadline: the shutdown did not end within %d s; "
                      "it is at: %s Aborting.\n", sShutdownDeadlineSec, sShutdownStep.load());
  [[maybe_unused]] ssize_t n_written = write(2, buf, std::min(len, (int) sizeof(buf) - 1));

  // abort() leaves a core only with the default action; Gled's threads start with SIGABRT blocked.
  signal(SIGABRT, SIG_DFL);
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGABRT);
  pthread_sigmask(SIG_UNBLOCK, &set, 0);
  abort();
  return 0;
}
} // end anonymous namespace

void Gled::ExitVirtual()
{
  if (mSaturn)
  {
    mSaturn->Shutdown();
  }
  bQuit = true;
  if (mExitCondVar)
  {
    mExitCondVar->Lock();
    mExitCondVar->Signal();
    mExitCondVar->Unlock();
  }
}

/**************************************************************************/

Int_t Gled::LoadLibSet(const Text_t* lib_set)
{
  if (lib_set == 0 || strlen(lib_set) == 0)
  {
    warning("Gled::LoadLibSet() called with an empty argument. Ignoring.");
    return 9;
  }
  return GledNS::LoadSoSet(lib_set);
}

Int_t Gled::LoadLibSet(LID_t lid)
{
  if(GledNS::IsLoaded(lid)) {
    return 0;
  } else {
    Text_t buf[80];
    FILE* f = fopen(GForm("%s/gled_lid_%u", mLibDir.Data(), lid), "r");
    if(f == 0) {
      ISerr(GForm("Gled::LoadLibSet lid %u can not be demangled", lid));
      return -1;
    }
    fgets(buf, 80, f);
    fclose(f);
    int i = 0; while(i<79 && (isalnum(buf[i]) || buf[i]=='_')) {++i;} buf[i]=0;
    return LoadLibSet(buf);
  }
}

/**************************************************************************/

void Gled::SetDebugLevel(Int_t d)
{
  if (d<0) d=0;
  G_DEBUG = d;
}

/**************************************************************************/
// Info Stream methods
/**************************************************************************/

void Gled::info(const char* s)
{
  GThread::CancelDisabler tka;
  GMutexHolder mh(mLoggingMutex);
  if (mLogFile)
  {
    fputs("INF: ", mLogFile);
    fputs(s, mLogFile);
    putc(10, mLogFile);
  }
}

void Gled::message(const char* s)
{
  GThread::CancelDisabler tka;
  GMutexHolder mh(mLoggingMutex);
  if (mLogFile)
  {
    fputs("MSG: ", mLogFile);
    fputs(s, mLogFile);
    putc(10, mLogFile);
  }
}

void Gled::warning(const char* s)
{
  GThread::CancelDisabler tka;
  GMutexHolder mh(mLoggingMutex);
  if (mLogFile)
  {
    fputs("WRN: ", mLogFile);
    fputs(s, mLogFile);
    putc(10, mLogFile);
  }
}

void Gled::error(const char* s)
{
  GThread::CancelDisabler tka;
  GMutexHolder mh(mLoggingMutex);
  if (mLogFile)
  {
    fputs("ERR: ", mLogFile);
    fputs(s, mLogFile);
    putc(10, mLogFile);
  }
}

/**************************************************************************/

EyeInfo* Gled::SpawnEye(const TString& libset, const TString& eyector)
{
  if(mSaturn == 0) {
    ISerr("Gled::SpawnEye Saturn has not been spawned");
    return 0;
  }

  return SpawnEye(0, 0, libset, eyector);
}


/**************************************************************************/
// LibSet / Macro loaders
/**************************************************************************/

void Gled::AssertLibSet(const Text_t* lib_set)
{
  // Makes sure libset 'lib_set' is loaded.

  if(GledNS::IsLoaded(lib_set) == false)
    theOne->LoadLibSet(lib_set);
}

namespace
{
  struct MacroEls
  {
    TString fFoo, fExt, fArgs;

    MacroEls(TPMERegexp& r) : fFoo(r[1]), fExt(r[2]), fArgs(r[3])
    {}

    TString FunctionCall() const { return fFoo + "(" + fArgs + ")"; }
    TString MacroFile()    const { return fFoo + fExt; }
  };

  MacroEls parse_macro(const TString& s)
  {
    TPMERegexp macro_re("(\\w+)(\\.\\w+)(?:\\((.*)\\))?");

    Int_t n = macro_re.Match(s);
    if (n != 3 && n != 4)
    {
      std::cout << "A fishy macro request received: '" << s << "'. There's a bumpy road ahead.\n";
    }
    if (n >= 3 && macro_re[2] != ".C")
    {
      std::cout << "A macro without '.C' received: '" << s << "'. Not sure we'll get much further.\n";
    }

    return MacroEls(macro_re);
  }
}

void Gled::AssertMacro(const Text_t* mac)
{
  // Load and execute macro 'mac' if it has not been loaded yet.

  MacroEls m = parse_macro(mac);
  if (gROOT->GetGlobalFunction(m.fFoo.Data(), 0, true) == 0)
  {
    gROOT->LoadMacro(m.MacroFile().Data());
    gROOT->ProcessLine(m.FunctionCall().Data());
  }
}

void Gled::Macro(const Text_t* mac)
{
  // Execute macro 'mac'. Do not reload the macro.

  MacroEls m = parse_macro(mac);
  if (gROOT->GetGlobalFunction(m.fFoo, 0, true) == 0)
  {
    gROOT->LoadMacro(m.MacroFile());
  }
  gROOT->ProcessLine(m.FunctionCall());
}

void Gled::LoadMacro(const Text_t* mac)
{
  // Makes sure that macro 'mac' is loaded, but do not reload it.

  MacroEls m = parse_macro(mac);
  if (gROOT->GetGlobalFunction(m.fFoo.Data(), 0, true) == 0)
  {
    gROOT->LoadMacro(m.MacroFile().Data());
  }
}

/**************************************************************************/
// Thread foos
/**************************************************************************/

namespace
{
  class GExceptionHandler : public TStdExceptionHandler
  {
  public:
    GExceptionHandler() : TStdExceptionHandler() { Add(); }
    virtual ~GExceptionHandler()                 { Remove(); }

    virtual EStatus  Handle(std::exception& exc)
    {
      // Handle exceptions deriving from TEveException.

      Exc_t* ex = dynamic_cast<Exc_t*>(&exc);
      if (ex) {
        std::cout <<"RootApp runner caught exception: "<< ex << "\n";
        std::cout <<"RootApp runner reentering event loop ...\n";
        return kSEHandled;
      } else {
        std::cout <<"RootApp runner caught std exception: "<< exc.what() <<"\n";
        return kSEProceed;
      }
    }
  };

  // Arms auto-exit from within TApplication::Run(), where an exit it starts finds the event loop.
  class GAutoExitArmer : public TTimer
  {
  public:
    GAutoExitArmer() : TTimer(0, kTRUE) { TurnOn(); }

    Bool_t Notify() override
    {
      TurnOff();
      arm_auto_exit();
      return kTRUE;
    }
  };

  class GTerminateHandler : public TSignalHandler
  {
  public:
    GTerminateHandler() : TSignalHandler(kSigTermination, kTRUE) { Add(); }
    virtual ~GTerminateHandler() {}

    virtual Bool_t Notify()
    {
      std::cout << "Received SIGTERM ... initiating shutdown.\n";
      gSystem->ExitLoop();
      return kFALSE;
    }
  };

  // This one is only use when no prompt / TApplication is used.
  class GInterruptHandler : public TSignalHandler
  {
  public:
    GInterruptHandler() : TSignalHandler(kSigInterrupt, kTRUE) { Add(); }
    virtual ~GInterruptHandler() {}

    virtual Bool_t Notify()
    {
      std::cout << "\nReceived SIGINT ... initiating shutdown.\n";
      gSystem->ExitLoop();
      return kFALSE;
    }
  };

  class GSigChildHandler : public TSignalHandler
  {
  public:
    GSigChildHandler() : TSignalHandler(kSigChild, kTRUE) { Add(); }
    virtual ~GSigChildHandler() {}

    virtual Bool_t Notify() { return kTRUE; }
  };

  class GDaemonFileHandler : public TFileHandler
  {
  public:
    GDaemonFileHandler(int fd, int mask) : TFileHandler(fd, mask) {}

    virtual Bool_t ReadNotify()
    {
      // This should never be entered, in principle.
      char *buf[4096];
      while (true)
      {
        ssize_t rd = read(fFileNum, buf, 4096);
        if (rd < 4096)
        {
          fprintf(stderr, "GDaemonFileHandler::ReadNotify rd=%zu", rd);
          if (rd == -1)
          {
            perror("");
          }
          break;
        }
      }
      return kTRUE;
    }
  };

  void AbortSignalHandler(GSignal* sig)
  {
    fprintf(stderr, "\n\nAbort signal received, will dump stack-trace and exit.\n\n");
    gSystem->StackTrace();
    gSystem->Exit(128 + sig->fSysSignal);
  }
}

GThread* Gled::SpawnRootAppThread(const TString& name_prefix)
{
  // Spawns thread running ROOT's main event loop.
  // Makes sure the stack size is at least 8MB.

  static const Exc_t _eh("Gled::SpawnRootAppThread ");

  GThread* thr = new GThread(name_prefix + "-TRintRunner",
                             (GThread_foo) RootApp_runner_tl, 0, false);
  thr->SetStackSize(8*1024*1024);
  if (thr->Spawn())
  {
    perror(_eh + "can not create RootApp thread, aborting.");
    exit(1);
    return 0;
  }
  return thr;
}

void* Gled::RootApp_runner_tl(void*)
{
  // Runs the ROOT application.
  // Ownership set to mSaturnInfo.

  ROOT::EnableThreadSafety();
  gCling->SetProcessLineLock();

  GThread* self = GThread::Self();

  self->set_owner(Gled::theOne->mSaturnInfo);

  Gled::theOne->mRootAppThread = self;
  GThread::SetForeignSignalSink(self);

  // Activate some signals -- this thread handles most system signals.
  // Handler for those (and for CPU exceptions) is installed in
  // TUnixSystem::Init(). This is called from TROOT constructor.
  // And TROOT constructor is called via static initialization of gROOT.
  //
  // For TRint, SigINT is set from TRint constructor (instantiated in, not
  // very intuitively, in ProcessCmdLineMacros()). For TApplication we install
  // our own ... that will exit like SigTERM.

  self->SetTerminalPolicy(GThread::TP_SysExit);

  GThread::SetSignalHandler(GThread::SigHUP,   GThread::ToRootsSignalHandler, true);     
  GThread::SetSignalHandler(GThread::SigINT,   GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigTERM,  GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigCONT,  GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigTSTP,  GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigPIPE,  GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigCHLD,  GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigALRM,  GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigURG,   GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigSYS,   GThread::ToRootsSignalHandler, true);
  GThread::SetSignalHandler(GThread::SigWINCH, GThread::ToRootsSignalHandler, true);

  // SIGTERM, and SIGINT without a prompt, stay pending until Run() below: a
  // macro pumping ProcessEvents() would run ExitLoop(), which Run() resets.
  GThread::BlockSignal(GThread::SigTERM);
  if ( ! Gled::theOne->GetHasPrompt())
  {
    GThread::BlockSignal(GThread::SigINT);
  }

  // Root does not want TThread to exist for the main thread.
  // Hmmh ... or maybe it does now.
  // self->ClearRootTThreadRepresentation();

  // The sig-handlers will be deleted in ~TROOT().
  new GSigChildHandler;
  new GTerminateHandler;
  if ( ! Gled::theOne->GetHasPrompt())
  {
    new GInterruptHandler;
  }

  new GExceptionHandler;

  if ( ! Gled::theOne->HasGUILibs())
  {
    gROOT->SetBatch(kTRUE);
  }
  else
  {
    gCling->ProcessLine("#define GLED_HAS_GUI_LIBS true\n");
  }

  if ( ! Gled::theOne->GetHasPrompt())
  {
    // Hack ... create a fake fd to listen on, otherwise TApplication::Run()
    // will go into a tight loop burning 100% in this thread.
    // This will eventually get fixed in ROOT.
    // 203-05-15: Hmmh, maybe it won't :)
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    gSystem->AddFileHandler(new GDaemonFileHandler(fd, TFileHandler::kRead));
  }

  // Global ROOT settings.
  TH1::AddDirectory(kFALSE);

  self->CleanupPush((GThread_cu_foo) RootApp_cleanup_tl, 0);

  Gled::theOne->ProcessCmdLineMacros();

  TRootXTReq::Bootstrap(self);
  GThread::UnblockSignal(GThread::SigUSR1);

  GThread::SetSignalHandler(GThread::SigABRT, AbortSignalHandler, true);

  Gled::theOne->bSetupFinished = true;
  Gled::theOne->ShootAfterSetupMirs();

  self->SetTerminalPolicy(GThread::TP_GledExit);

  GThread::UnblockSignal(GThread::SigTERM);
  if ( ! Gled::theOne->GetHasPrompt())
  {
    GThread::UnblockSignal(GThread::SigINT);
  }

  new GAutoExitArmer;
  Gled::theOne->bRootAppRunning = true;
  Gled::theOne->mRootApp->TApplication::Run(true);
  Gled::theOne->bRootAppRunning = false;
  std::cout << "TApplication::Run() exit ...\n";

  GThread::BlockSignal(GThread::SigUSR1);
  TRootXTReq::Shutdown();

  self->CleanupPop(false);

  if (Gled::theOne->GetQuit() == false)
    Gled::theOne->Exit();

  Gled::theOne->mRootAppThread = 0;

  return 0;
}

void Gled::RootApp_cleanup_tl(void*)
{
  std::cout << "Thread running TApplication::Run() canceled ... expect trouble.\n";
  Gled::theOne->mRootApp->Terminate(0);
}

//==============================================================================

void Gled::SpawnTimeBeatThread()
{
  GThread* thr = new GThread("Gled-TimeBeat",
                             (GThread_foo) TimeBeat_tl, 0, true);
  thr->Spawn();
}

void* Gled::TimeBeat_tl(void*)
{
  GTime      now;
  GCondition cond;
  cond.Lock();

  while (true)
  {
    now = GTime::Now();
    now = GTime(GTime::UpdateApproximateTime(now) + 1, 0);
    cond.TimedWaitUntil(now);
  }

  return 0;
}

/**************************************************************************/
/**************************************************************************/
// Info stream functions
/**************************************************************************/
/**************************************************************************/

void gled::InfoStream(InfoStream_e type, const char* s)
{
  switch (type) {
    case ISinfo:    Gled::theOne->info(s);    break;
    case ISmessage: Gled::theOne->message(s); break;
    case ISwarning: Gled::theOne->warning(s); break;
    case ISerror:   Gled::theOne->error(s);   break;
  }
}

/**************************************************************************/
/**************************************************************************/
