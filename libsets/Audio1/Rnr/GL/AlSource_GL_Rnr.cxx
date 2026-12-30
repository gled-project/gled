// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "AlSource_GL_Rnr.h"
#include <RnrBase/RnrDriver.h>

#include <AL/alut.h>
#include <GL/glew.h>

using namespace gled;


/**************************************************************************/

//void AlSource_GL_Rnr::PreDraw(RnrDriver* rd)
//{}

// Draw places the OpenAL source with no GL call, so Fabricate calls Draw and submits no renderable.
bool AlSource_GL_Rnr::Fabricate(RnrDriver* rd)
{
  Draw(rd);
  return true;
}

void AlSource_GL_Rnr::Draw(RnrDriver* rd)
{
  if (mAlSource->mAlSrc)
  {
    HTransD* tp = 0;
    bool deletep = false;
    switch (mAlSource->mLocationType)
    {
      case AlSource::LT_FollowParents:
        tp = &rd->ToGCS();
        break;
      case AlSource::LT_CamDelta:
        tp = new HTransD(*rd->GetCamAbsTrans());
        tp->MultRight(mAlSource->RefTrans());
        deletep = true;
        break;
    }
    HTransD& t = *tp;
    alSource3f(mAlSource->mAlSrc, AL_POSITION, t(1,4), t(2,4), t(3,4));
    // printf("Source: %f %f %f\n", t(1,4), t(2,4), t(3,4));
    alSource3f(mAlSource->mAlSrc, AL_DIRECTION, t(1,1), t(2,1), t(3,1));

    if (deletep)
      delete tp;
  }
}

//void AlSource_GL_Rnr::PostDraw(RnrDriver* rd)
//{}
