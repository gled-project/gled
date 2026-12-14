// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_ZBigSky_GL_RNR_H
#define GledCore_ZBigSky_GL_RNR_H

#include <Glasses/ZBigSky.h>
#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <RnrBase/ResExtensa.h>

#include <vector>

namespace gled {

// The gradient of a sky's renderer, which writes its own texels for a backend that reads files.
struct ZBigSkyTexture : public RnrTexture
{
  std::vector<UChar_t> fRGB; // fWidth by fHeight texels, rows from the nadir up.
  virtual bool WriteImage(const char* file, bool opaque) const;
};

class ZBigSky_GL_Rnr : public ZGlass_GL_Rnr
{
private:
  void _init();

protected:
  ZBigSky        *mBigSky;
  ZBigSkyTexture  mTex;      // The gradient, bound on unit 0 from PreDraw to PostDraw without an image.
  bool            bGradient; // Bound by this PreDraw.

public:
  ZBigSky_GL_Rnr(ZBigSky* idol) : ZGlass_GL_Rnr(idol), mBigSky(idol) { _init(); }
  virtual ~ZBigSky_GL_Rnr();

  // All draw only in the pupil's sky pass.
  virtual void PreDraw(RnrDriver* rd);
  virtual void Draw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);
  virtual bool Fabricate(RnrDriver* rd);

  virtual void Triangulate(RnrDriver* rd);

  // The sphere both ways draw: radius 1, 64 slices by 32 stacks, the seam doubled, entries pos, uv and idx.
  static const REveRenderData* SkyMesh();

}; // endclass ZBigSky_GL_Rnr

} // endnamespace gled

#endif
