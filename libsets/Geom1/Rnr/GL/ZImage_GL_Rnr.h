// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_ZImage_GL_RNR_H
#define Geom1_ZImage_GL_RNR_H

#include <Glasses/ZImage.h>
#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <RnrBase/Renderable.h>

#include <GL/glew.h>

namespace gled {

// The texture of a ZImage's renderer, which writes its level 0 as GL holds it.
struct ZImageTexture : public RnrTexture
{
  virtual bool WriteImage(const char* file, bool opaque) const;
};

class ZImage_GL_Rnr : public ZGlass_GL_Rnr
{
private:
  void _init();

protected:
  ZImage*       mImage;
  TimeStamp_t   mStampTexture;
  GLuint        mTexture;
  ZImageTexture mTex;     // The texture as a lens names it for its renderable; its name is mTexture.

  void  check_rescale();
  Int_t nearest_pow2(Int_t d);

public:
  ZImage_GL_Rnr(ZImage* idol) : ZGlass_GL_Rnr(idol), mImage(idol) { _init(); }
  virtual ~ZImage_GL_Rnr();

  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);

  virtual void Triangulate(RnrDriver* rd);

  static Int_t sRescaleToPow2; // -1 unknown, 0 no rescale, 1

  // What the texels of a GL internal format hold.
  static RnrTexture::Texels_e TexelsOf(Int_t int_fmt);
  // The texture of the image's renderer, for a lens's renderer to name in its renderable; 0 without an image. The
  // image's PreDraw fills its env before the lens's draw, as the wrap-self rule orders them.
  static const RnrTexture* TextureOf(RnrDriver* rd, ZImage* image);

}; // endclass ZImage_GL_Rnr

} // endnamespace gled

#endif
