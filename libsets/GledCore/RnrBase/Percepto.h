// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Percepto_H
#define GledCore_Percepto_H

namespace gled {

struct Impressio;

// Is given the data of a frame and recognises something in them, which it
// writes into the frame's Impressio. Keeps what it needs from frame to frame.
// Datum percepto: the given, to the perceiver.
class Percepto
{
public:
  virtual ~Percepto() {}
  virtual void Perceive(Impressio& imp) = 0;
};

} // endnamespace gled

#endif
