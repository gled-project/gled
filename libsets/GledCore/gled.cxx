// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

// This file contains main() for gled.

#include <Gled/GledTypes.h>
#include <Gled/GledNS.h>
#include <Gled/Gled.h>
#include <GledView/GledGUI.h>
#include <Gled/GThread.h>

#include <Getline.h>
#include <TROOT.h>

#include <cstdio>
#include <cstdlib>
#include <cerrno>

#ifndef __APPLE__
#include <X11/Xlib.h>

using namespace gled;

#endif

/**************************************************************************/

int main(int argc, char **argv)
{
  // This is not so beautiful, but needs to be called first.
  // See also the X include above.
  // This is principle called from TApplication constructor, we call it
  // much later - in principle should really sub-class Gled from TRint or
  // have a TRint derived class as i used to (Gint).
  // Also - GledGUI should NOT inherit from Fl_Window.
  // !!!!
#ifndef __APPLE__
  // Gled draws with GLX on X11 windows; FLTK 1.4 would pick Wayland when it
  // can. XWayland serves X11. FLTK_BACKEND in the environment overrides.
  setenv("FLTK_BACKEND", "x11", 0);
  if (XInitThreads() == 0)
  {
    fprintf(stderr, "XThreads not enabled ... might get into a mess.\n");
  }
#endif

  // Threads inherit the creator's signal mask, and FLTK's font setup spawns
  // Pango's fontconfig thread before Initialize(); block the signals first.
  GThread::BlockAsyncSignals();

  GledGUI* gled = new GledGUI();
  gled->ReadArguments(argc, argv);
  gled->ParseArguments(false);

  if (gled->GetQuit())
  {
    exit(0);
  }

  gled->Initialize();

  // Run Root Application thread
  GThread *app_thread = gled->SpawnRootAppThread("gled.cxx");

  // Run Gled ... FLTK event loop for GledGUI. [ This is somewhat silly. ]
  gled->Run();

  Gled::SetShutdownStep("gled main stopping the ROOT thread.");
  if (gled->GetRootAppRunning())
  {
    app_thread->Kill(GThread::SigTERM);
  }
  else
  {
    Getlinem(kCleanUp, 0);
  }
  app_thread->Join();

  // Mac only.
  // Seems we need to stop all threads that are still alive.
  // Not that any should be ...
#ifdef __APPLE__
  GThread::CancelAllThreads(true);
#endif

  Gled::SetShutdownStep("gled main deleting Gled.");
  gled->StopLogging();
  delete gled;

  GThread::FiniMain();

  // Mac only.
  // Consistent crash in:
  // #0  0x0000000100daf2db in TObject::TestBit ()
  // #1  0x000000010238c6a1 in TObject::IsOnHeap (this=0x10d80fb90) at TObject.h:138
  // #2  0x000000010244af5f in TList::Delete (this=0x104613a40, option=0x1029263f0 "") at TList.cxx:412
  // #3  0x00000001023bfeac in TROOT::~TROOT (this=0x104613a40) at TROOT.cxx:490
  // #4  0x00007fff8f92d7c8 in __cxa_finalize ()
  // #5  0x00007fff8f92d652 in exit ()
  // #6  0x000000010000145e in main ()
  // Here, all seems well.
#ifdef __APPLE__
  if (true)
  {
    TSeqCollection *s = gROOT->GetListOfSpecials();
    printf("About to ditch gROOT, now is %p, is-valid %d; s=%p, s_on_heap=%d\n",
           gROOT, gROOT->TestBit(TObject::kInvalidObject),
           s, s->IsOnHeap());
  }
  // So, let's trick ~TROOT into not doing anything.
  gROOT = 0;
#endif

  Gled::SetShutdownStep("gled main in exit().");
  exit(Gled::GetExitStatus());
}
