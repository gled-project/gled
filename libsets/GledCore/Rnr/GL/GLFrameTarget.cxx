// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLFrameTarget.h"

#include <algorithm>

using namespace gled;

namespace
{
  GLuint new_texture_2d(GLenum format, Int_t w, Int_t h)
  {
    GLuint t;
    glCreateTextures(GL_TEXTURE_2D, 1, &t);
    glTextureStorage2D(t, 1, format, w, h);
    glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
  }

  // Every attachment of a framebuffer must have the same samples and the same fixed sample locations.
  GLuint new_texture_ms(GLenum format, Int_t w, Int_t h, Int_t samples)
  {
    GLuint t;
    glCreateTextures(GL_TEXTURE_2D_MULTISAMPLE, 1, &t);
    glTextureStorage2DMultisample(t, samples, format, w, h, GL_TRUE);
    return t;
  }

  Int_t max_samples()
  {
    static GLint s_max = -1;
    if (s_max < 0)
    {
      GLint m[3];
      glGetIntegerv(GL_MAX_SAMPLES, &m[0]);
      glGetIntegerv(GL_MAX_COLOR_TEXTURE_SAMPLES, &m[1]);
      glGetIntegerv(GL_MAX_DEPTH_TEXTURE_SAMPLES, &m[2]);
      s_max = std::max(1, std::min({ m[0], m[1], m[2] }));
    }
    return s_max;
  }
}

GLFrameTarget::Status_e GLFrameTarget::Setup(Int_t w, Int_t h, Int_t samples, const GLenum* formats, Int_t n_colors,
                                             bool depth)
{
  if ( ! GLEW_VERSION_4_5) return S_NoGL45;
  w        = std::max(w, 1);
  h        = std::max(h, 1);
  samples  = std::min(std::max(samples, 1), max_samples());
  n_colors = std::min(std::max(n_colors, 1), MaxColors);
  bool same = mColor[0][0] && w == mW && h == mH && samples == mSamples && n_colors == mNColors && depth == bDepth;
  for (Int_t i = 0; same && i < n_colors; ++i) same = formats[i] == mFormat[i];
  if ( ! same)
  {
    delete_textures();
    mW       = w;
    mH       = h;
    mSamples = samples;
    mNColors = n_colors;
    bDepth   = depth;
    std::fill(mFormat, mFormat + MaxColors, (GLenum) GL_NONE);
    std::copy(formats, formats + n_colors, mFormat);
    make_textures();
  }
  for (int k = 0; k < 2; ++k)
  {
    if (k == 1 && mSamples == 1)
    {
      // With one sample, a resolve framebuffer left from an earlier Setup detaches its deleted textures.
      if ( ! same && mFramebuffer[1] && glIsFramebuffer(mFramebuffer[1])) attach(1);
      continue;
    }
    if (mFramebuffer[k] == 0 || ! glIsFramebuffer(mFramebuffer[k]))
    {
      glCreateFramebuffers(1, &mFramebuffer[k]);
      ++mFramebuffersMade;
      attach(k);
    }
    else if ( ! same)
    {
      attach(k);
    }
    if (glCheckNamedFramebufferStatus(mFramebuffer[k], GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return S_Incomplete;
  }
  return S_Ok;
}

void GLFrameTarget::NewContext()
{
  mFramebuffer[0] = mFramebuffer[1] = 0;
}

void GLFrameTarget::Release()
{
  delete_textures();
  NewContext();
}

void GLFrameTarget::Bind()
{
  glBindFramebuffer(GL_FRAMEBUFFER, mFramebuffer[0]);
}

void GLFrameTarget::Resolve()
{
  if (mSamples <= 1) return;
  // A blit honours the scissor test.
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  if (scissor) glDisable(GL_SCISSOR_TEST);
  for (Int_t i = 0; i < mNColors; ++i)
  {
    glNamedFramebufferReadBuffer(mFramebuffer[0], GL_COLOR_ATTACHMENT0 + i);
    glNamedFramebufferDrawBuffer(mFramebuffer[1], GL_COLOR_ATTACHMENT0 + i);
    glBlitNamedFramebuffer(mFramebuffer[0], mFramebuffer[1], 0, 0, mW, mH, 0, 0, mW, mH, GL_COLOR_BUFFER_BIT,
                           GL_NEAREST);
  }
  glNamedFramebufferReadBuffer(mFramebuffer[0], GL_COLOR_ATTACHMENT0);
  glNamedFramebufferDrawBuffer(mFramebuffer[1], GL_COLOR_ATTACHMENT0);
  if (scissor) glEnable(GL_SCISSOR_TEST);
}

const char* GLFrameTarget::StatusName(Status_e s)
{
  switch (s)
  {
    case S_Ok:         return "complete";
    case S_NoGL45:     return "no GL 4.5";
    case S_Incomplete: return "not complete";
  }
  return "unknown";
}

//==============================================================================

void GLFrameTarget::make_textures()
{
  const bool ms = mSamples > 1;
  for (Int_t i = 0; i < mNColors; ++i)
  {
    if (ms) mColor[0][i] = new_texture_ms(mFormat[i], mW, mH, mSamples);
    mColor[ms][i] = new_texture_2d(mFormat[i], mW, mH);
  }
  if (bDepth)
    mDepth = ms ? new_texture_ms(GL_DEPTH24_STENCIL8, mW, mH, mSamples) : new_texture_2d(GL_DEPTH24_STENCIL8, mW, mH);
  mSamplesGot = 1;
  if (ms) glGetTextureLevelParameteriv(mColor[0][0], 0, GL_TEXTURE_SAMPLES, &mSamplesGot);
}

void GLFrameTarget::delete_textures()
{
  for (GLuint *c : mColor)
  {
    glDeleteTextures(MaxColors, c);
    std::fill(c, c + MaxColors, 0);
  }
  glDeleteTextures(1, &mDepth);
  mDepth = 0;
}

void GLFrameTarget::attach(int k)
{
  const GLuint fb = mFramebuffer[k];
  for (Int_t i = 0; i < MaxColors; ++i)
    glNamedFramebufferTexture(fb, GL_COLOR_ATTACHMENT0 + i, i < mNColors ? mColor[k][i] : 0, 0);
  glNamedFramebufferTexture(fb, GL_DEPTH_STENCIL_ATTACHMENT, k == 0 ? mDepth : 0, 0);
  glNamedFramebufferDrawBuffer(fb, GL_COLOR_ATTACHMENT0);
  glNamedFramebufferReadBuffer(fb, GL_COLOR_ATTACHMENT0);
}
