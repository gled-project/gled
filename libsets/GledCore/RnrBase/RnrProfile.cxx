// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

// Builds Tracy's client into GledCore when configure's --tracy is set. The pragmas silence the warnings that
// Tracy's sources give under gled's flags.
#ifdef GLED_PROFILE
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include <TracyClient.cpp>
#pragma GCC diagnostic pop
#endif
