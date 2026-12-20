// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLFrameTarget_H
#define GledCore_GLFrameTarget_H

#include <Gled/GledTypes.h>

#include <GL/glew.h>

namespace gled {

// A framebuffer of GL 4.5 for a pupil to render into, with up to MaxColors colour textures that share one depth and
// stencil texture. With more than one sample, a second framebuffer of one sample takes the resolved colours.
class GLFrameTarget
{
public:
  enum Status_e { S_Ok, S_NoGL45, S_Incomplete };
  static const Int_t MaxColors = 4;

  // Makes the textures anew when the size, the samples, the colour formats or the depth differ from the last call,
  // and a framebuffer object anew when GL does not know its name. Needs the pupil's context current.
  Status_e Setup(Int_t w, Int_t h, Int_t samples, const GLenum* formats, Int_t n_colors, bool depth = true);
  // Forgets the framebuffer objects, which belong to the old context, so that Setup makes them in the new one.
  void     NewContext();
  // With a context of the share group current: deletes the textures. GL does not share framebuffer objects, so they
  // are left to their context.
  void     Release();

  // Binds the framebuffer to render into for drawing and reading. Only colour 0 is a draw buffer.
  void     Bind();
  // With more than one sample: blits each colour into the framebuffer of one sample.
  void     Resolve();

  GLuint   Framebuffer() const      { return mFramebuffer[0]; }
  // The framebuffer of one sample and its colours, which a dump reads and a pass samples.
  GLuint   ResultFramebuffer() const { return mFramebuffer[mSamples > 1]; }
  GLuint   ResultColor(Int_t i = 0) const { return mColor[mSamples > 1][i]; }
  GLuint   DepthStencil() const     { return mDepth; }

  Int_t     GetW() const       { return mW; }
  Int_t     GetH() const       { return mH; }
  // The samples GL gave, which can be more than were asked for.
  Int_t     GetSamples() const { return mSamplesGot; }
  GLenum    GetFormat(Int_t i = 0) const { return mFormat[i]; }
  // The number of framebuffer objects that Setup has made.
  ULong64_t FramebuffersMade() const { return mFramebuffersMade; }

  static const char* StatusName(Status_e s);

private:
  // The framebuffer to render into, and the one of one sample that takes the resolved colours of more samples.
  GLuint    mFramebuffer[2] = {};
  GLuint    mColor[2][MaxColors] = {};
  GLuint    mDepth = 0;
  GLenum    mFormat[MaxColors] = {};
  Int_t     mNColors = 0, mW = 0, mH = 0;
  // Samples asked for after the clamp to GL's maximum, and those the colour textures have.
  Int_t     mSamples = 0, mSamplesGot = 0;
  bool      bDepth = false;
  ULong64_t mFramebuffersMade = 0;

  void make_textures();
  void delete_textures();
  // Attaches the textures of framebuffer k, and none in the slots it does not use.
  void attach(int k);
};

} // endnamespace gled

#endif
