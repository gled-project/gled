// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrRecordWriter_H
#define GledCore_RnrRecordWriter_H

#include <Stones/RnrRecord.h>
#include <Gled/GCondition.h>

#include <TString.h>

#include <vector>

namespace gled {

class GThread;
class GLRnrDriver;

namespace RnrRecord
{
  // Starts the render record of a pupil's driver into file, with the driver's scribe handing its frames to a writer
  // that closes the file when GLRnrDriver::StopScribe deletes the scribe. Without configure's --rnr-record, it says
  // once that the build has no render record.
  void StartWriter(GLRnrDriver& rd, const TString& file, const TString& pupil);

#ifdef GLED_RNR_RECORD
  // Writes a pupil's render record into an RNTuple named RnrRecord, from a thread of its own; the frame thread only
  // queues the frames. The file is complete when Close returns.
  class Writer
  {
  public:
    // Starts the thread, which recreates file with the given description of the RNTuple.
    Writer(const TString& file, const TString& description);
    ~Writer();

    void Push(Frame&& frame);
    // Writes out the queue, closes the file and joins the thread. Later calls and pushes do nothing.
    void Close();

  private:
    TString            mFile, mDescription;
    GCondition         mCond;   // Guards the queue and bStop.
    std::vector<Frame> mQueue;
    bool               bStop;
    GThread           *mThread;

    static void* tl_Loop(Writer* w);
    void         loop();
  };
#endif
}

} // endnamespace gled

#endif
