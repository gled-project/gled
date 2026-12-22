// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrProfile_H
#define GledCore_RnrProfile_H

// The macros mark a frame's end, a named zone that lasts to the end of the enclosing scope, and a plotted value
// for the Tracy profiler. With configure's --tracy they go to Tracy's client; without it they are empty.
#ifdef GLED_PROFILE
#include <tracy/Tracy.hpp>
#define GLED_PROF_FRAME()         FrameMark
#define GLED_PROF_ZONE(name)      ZoneScopedN(name)
#define GLED_PROF_PLOT(name, val) TracyPlot(name, val)
#else
#define GLED_PROF_FRAME()
#define GLED_PROF_ZONE(name)
#define GLED_PROF_PLOT(name, val)
#endif

#endif
