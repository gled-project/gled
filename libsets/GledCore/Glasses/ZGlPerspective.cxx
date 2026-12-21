// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

//__________________________________________________________________________
// ZGlPerspective
//
// Sets the projection of what is drawn under it, viewed from the frame it is
// in: orthographic in pixels, in a fixed width and height or in a true aspect,
// or a perspective with its own field of view. The offset moves the origin.
//
// Negative offsets are handled specially in OrthoPixel mode - they are
// interpreted as distance from right / upper edge.
//
// Mode OrthoTrueAspect takes the smaller of actual w/h as a unit and
// creates a (-1,1) view with center at the screen center; it ignores
// mOrthoW and mOrthoH.
//
// As a node's mod it holds for the node's subtree; as an element of a list
// it holds for the elements after it, to the end of the list.

#include "ZGlPerspective.h"

using namespace gled;

#include "ZGlPerspective.c7"

/**************************************************************************/

void ZGlPerspective::_init()
{
  mViewMode  = VM_Nop;
  mOrthoW    = 10; mOrthoH = 10;
  mPerspZFov = 30;
  mNear      = 0;  mFar    = 1;
  mOx = mOy = mOz = 0;
}

/**************************************************************************/

void ZGlPerspective::StandardPersp()
{
  ZGlPerspective& X = *this;
  X.SetViewMode(VM_Perspective);
  X.SetPerspZFov(30); X.SetNear(0.1); X.SetFar(100);
}

void ZGlPerspective::StandardFixed()
{
  ZGlPerspective& X = *this;
  X.SetViewMode(VM_OrthoFixed);
  X.SetOrthoW(10.000000); X.SetOrthoH(10.000000);
  X.SetNear(0); X.SetFar(1);
}

void ZGlPerspective::StandardTrueAspect()
{
  ZGlPerspective& X = *this;
  X.SetViewMode(VM_OrthoTrueAspect);
  X.SetNear(0); X.SetFar(1);
}

void ZGlPerspective::StandardPixel()
{
  ZGlPerspective& X = *this;
  X.SetViewMode(VM_OrthoPixel);
  X.SetOrthoW(10.000000); X.SetOrthoH(10.000000);
  X.SetNear(0); X.SetFar(1);
}

/**************************************************************************/
