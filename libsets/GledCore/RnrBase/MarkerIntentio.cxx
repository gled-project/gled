// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "MarkerIntentio.h"
#include "Cortex.h"
#include <Glasses/WGlMarker.h>
#include <Glasses/PupilInfo.h>
#include <Stones/ZMIR.h>

#include <cstdio>
#include <memory>

using namespace gled;

void MarkerIntentio::Act(Impressio& imp, Cortex& cx)
{
  // Leaving first, so that moving from one region into the next stops the
  // one before the other starts.
  for (int enter = 0; enter < 2; ++enter)
    for (ID_t id : enter ? imp.fMarkersEntered : imp.fMarkersLeft)
    {
      WGlMarker *m = dynamic_cast<WGlMarker*>(cx.Fx().Lens(id));
      if ( ! m) continue;
      std::unique_ptr<ZMIR> mir;
      {
        GLensReadHolder _lck(m);
        mir.reset(enter ? m->MakeCbackMir() : m->MakeLeaveMir());
      }
      printf("PupilXr: %s %s%s.\n", enter ? "entered" : "left", m->Identify().Data(),
             mir ? "" : enter ? ", which has no callback" : ", which has no leave method");
      if (mir) cx.Fx().Send(*mir);
      if (enter)
      {
        PupilInfo *PI = cx.Fx().Info();
        GLensReadHolder _lck(PI);
        cx.fJumpBack     = id;
        cx.fJumpBackBase = PI->GetCameraBase();
      }
      for (int h = 0; h < 2; ++h) cx.Fx().Buzz(h, enter ? 0.2f : 0.1f, enter ? 20000000 : 12000000);
    }
}
