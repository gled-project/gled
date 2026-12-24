// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "RnrRecordWriter.h"
#include "gled-config-build.h"
#include <Gled/GThread.h>
#include <Gled/GTime.h>
#include <Rnr/GL/GLRnrDriver.h>

#ifdef GLED_RNR_RECORD
#include <ROOT/RNTupleModel.hxx>
#include <ROOT/RNTupleWriter.hxx>
#endif

#include <cstdio>
#include <exception>
#include <memory>

using namespace gled;
using namespace gled::RnrRecord;

void RnrRecord::StartWriter(GLRnrDriver& rd, const TString& file, const TString& pupil)
{
#ifdef GLED_RNR_RECORD
  const TString desc = TString::Format("Gled render record of pupil '%s'; gled %s of %s; started %s", pupil.Data(),
                                       GLED_BUILD_VERSION, GLED_BUILD_DATE, GTime::Now().ToDateTimeLocal(false).Data());
  auto writer = std::make_shared<Writer>(file, desc);
  rd.StartScribe([writer](Frame&& f) { writer->Push(std::move(f)); });
#else
  static bool s_said = false;
  if ( ! s_said) printf("Pupil: this build has no render record (configure --rnr-record); RnrRecordFile is ignored.\n");
  s_said = true;
#endif
}

#ifdef GLED_RNR_RECORD

Writer::Writer(const TString& file, const TString& description) :
  mFile(file), mDescription(description), bStop(false), mThread(0)
{
  mThread = new GThread("RnrRecord-Writer", (GThread_foo) tl_Loop, this);
  mThread->SetNice(20);
  mThread->Spawn();
}

Writer::~Writer()
{
  Close();
}

void Writer::Push(Frame&& frame)
{
  GMutexHolder _lck(mCond);
  if (bStop) return;
  mQueue.push_back(std::move(frame));
  mCond.Signal();
}

void Writer::Close()
{
  {
    GMutexHolder _lck(mCond);
    if (bStop) return;
    bStop = true;
    mCond.Signal();
  }
  mThread->Join();
  delete mThread;
  mThread = 0;
}

void* Writer::tl_Loop(Writer* w)
{
  w->loop();
  return 0;
}

void Writer::loop()
{
  // Opening the file and compressing its pages happen here, away from the frames.
  std::unique_ptr<ROOT::RNTupleWriter> writer;
  std::shared_ptr<Frame>               entry;
  try
  {
    auto model = ROOT::RNTupleModel::Create();
    entry = model->MakeField<Frame>("frame");
    model->SetDescription(mDescription.Data());
    writer = ROOT::RNTupleWriter::Recreate(std::move(model), "RnrRecord", mFile.Data());
  }
  catch (std::exception& e)
  {
    printf("RnrRecord::Writer could not open '%s': %s\n", mFile.Data(), e.what());
  }

  Long64_t           written = 0;
  std::vector<Frame> frames;
  while (true)
  {
    bool stop;
    {
      GMutexHolder _lck(mCond);
      while (mQueue.empty() && ! bStop) mCond.Wait();
      frames.swap(mQueue);
      stop = bStop;
    }
    try
    {
      for (Frame &f : frames)
      {
        if ( ! writer) break;
        *entry = std::move(f);
        writer->Fill();
        ++written;
      }
    }
    catch (std::exception& e)
    {
      printf("RnrRecord::Writer stopped writing '%s': %s\n", mFile.Data(), e.what());
      writer.reset();
    }
    frames.clear();
    if (stop) break;
  }

  if ( ! writer) return;
  try
  {
    writer->CommitDataset();
    writer.reset();
    printf("RnrRecord: wrote %lld frames to '%s'.\n", written, mFile.Data());
  }
  catch (std::exception& e)
  {
    printf("RnrRecord::Writer could not close '%s': %s\n", mFile.Data(), e.what());
  }
}

#endif
