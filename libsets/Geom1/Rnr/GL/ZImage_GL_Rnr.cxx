// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZImage_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <Eye/Eye.h>
#include <Stones/ZMIR.h> // Required by gcc-3.2 (not by gcc-4)

#include <TMath.h>

#include <cstdio>
#include <vector>

using namespace gled;


/**************************************************************************/

Int_t ZImage_GL_Rnr::sRescaleToPow2 = -1;

void ZImage_GL_Rnr::_init()
{
  mStampTexture = 0;
  mTexture = 0;
  // Its PreDraw and PostDraw set GL 1's unit 0, which the renderables do not read, and tell the driver.
  bBatchSafe = true;
}

ZImage_GL_Rnr::~ZImage_GL_Rnr()
{
  if(mTexture) glDeleteTextures(1, &mTexture);
}

/**************************************************************************/

void  ZImage_GL_Rnr::check_rescale()
{
  static const Exc_t _eh("ZImage_GL_Rnr::check_rescale ");

  if (sRescaleToPow2 == -1)
  {
    sRescaleToPow2 = 0;
    TString vendor((const char*) glGetString(GL_VENDOR));

    TString version((const char*) glGetString(GL_VERSION));
    version.Replace(version.First(' '), 1024, 0, 0);
    lStr_t vs; GledNS::split_string(version, vs, '.');
    Int_t major = 1, minor = 0, patch = 0;
    if(!vs.empty()) { major = atoi(vs.front().Data()); vs.pop_front(); }
    if(!vs.empty()) { minor = atoi(vs.front().Data()); vs.pop_front(); }
    if(!vs.empty()) { patch = atoi(vs.front().Data()); vs.pop_front(); }

    Exc_t mh = _eh + "enabling pow2 texture rescale: ";
    if (major < 1 || (major == 1 && minor < 4)) {
      ISmess(mh + GForm("GL < 1.4 (%d.%d.%d).", major, minor, patch));
      sRescaleToPow2 = 1;
    }
    else if (vendor.BeginsWith("ATI")) {
      if (major <= 2 && minor <= 1) {
        ISmess(mh + "ATI, GL <= 2.1.xyzz (very slow rendering).");
        sRescaleToPow2 = 1;
      }
    }
  }

  if (sRescaleToPow2 == 1) {
    Int_t w = nearest_pow2(mImage->mW);
    Int_t h = nearest_pow2(mImage->mH);
    if (w != mImage->mW || h != mImage->mH) {
      ISmess(GForm("%srescaling '%s' (%d,%d) -> (%d,%d).", _eh.Data(),
                   mImage->GetName(), mImage->mW, mImage->mH, w, h));
      iluImageParameter(ILU_FILTER, ILU_BILINEAR);
      iluScale(w, h, 1);
      mImage->mW = w;
      mImage->mH = h;
      std::unique_ptr<ZMIR> m( mImage->S_UpdateAllViews() );
      fImg->fEye->Send(*m);
    }
  }
}

Int_t ZImage_GL_Rnr::nearest_pow2(Int_t d)
{
  Int_t np2 = TMath::Nint(TMath::Log2(d));
  return 1 << np2;
}

void ZImage_GL_Rnr::Triangulate(RnrDriver* rd)
{
  // An open instanced draw may name the texture made again or deleted here.
  rd->FlushBatch();
  if (mImage->IsBindable())
  {
    if (mTexture == 0)
      glGenTextures(1, &mTexture);

    glBindTexture(GL_TEXTURE_2D, mTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, mImage->mSWrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, mImage->mTWrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mImage->mMagFilter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mImage->mMinFilter);

    ZImage::sILMutex.Lock();
    mImage->bind();
    check_rescale();
    glTexImage2D(GL_TEXTURE_2D, 0, mImage->mIntFmt, mImage->mW, mImage->mH, 0,
                 mImage->gl_format(), mImage->gl_type(), mImage->data());
    mImage->unbind();
    ZImage::sILMutex.Unlock();

    if (mImage->mMinFilter != GL_NEAREST && mImage->mMinFilter != GL_LINEAR)
    {
      glGenerateMipmapEXT(GL_TEXTURE_2D);
    }
    mTex.fTexels = TexelsOf(mImage->mIntFmt);
    mTex.fWidth  = mImage->mW;
    mTex.fHeight = mImage->mH;
  }
  else
  {
    if(mTexture)
    {
      glDeleteTextures(1, &mTexture);
      mTexture = 0;
    }
  }
  mTex.fName  = mTexture;
  mTex.fStamp = NewMeshStamp();
}

bool ZImageTexture::WriteImage(const char* file, bool opaque) const
{
  if (fName == 0 || fWidth <= 0 || fHeight <= 0) return false;
  // A receiver can be fed with the renderable draws off, so without GL 4.5 checked.
  if ( ! GLEW_VERSION_4_5 && ! GLEW_ARB_direct_state_access) return false;
  std::vector<UChar_t> px(4 * (size_t) fWidth * fHeight);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glGetTextureImage(fName, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.size(), px.data());
  // GL returns luminance and intensity in red alone; spread them as a shader samples them.
  for (size_t i = 0; i < px.size(); i += 4)
  {
    UChar_t *p = &px[i];
    if (fTexels == T_Luminance || fTexels == T_LuminanceAlpha || fTexels == T_Intensity) p[1] = p[2] = p[0];
    if (fTexels == T_Intensity) p[3] = p[0];
    if (fTexels == T_Alpha)     p[0] = p[1] = p[2] = 0;
    if (opaque)                 p[3] = 255;
    std::swap(p[0], p[2]);
  }
  // A TGA of 32 bits, rows from the bottom as GL's t.
  FILE *f = fopen(file, "wb");
  if ( ! f) return false;
  UChar_t hd[18] = { 0 };
  hd[2]  = 2;
  hd[12] = fWidth & 0xff; hd[13] = fWidth >> 8; hd[14] = fHeight & 0xff; hd[15] = fHeight >> 8;
  hd[16] = 32; hd[17] = 8;
  const bool ok = fwrite(hd, 1, 18, f) == 18 && fwrite(px.data(), 1, px.size(), f) == px.size();
  return fclose(f) == 0 && ok;
}

RnrTexture::Texels_e ZImage_GL_Rnr::TexelsOf(Int_t int_fmt)
{
  switch (int_fmt)
  {
    case 3: case GL_RGB: case GL_R3_G3_B2: case GL_RGB4: case GL_RGB5: case GL_RGB8: case GL_RGB10: case GL_RGB12:
    case GL_RGB16:
      return RnrTexture::T_RGB;
    case 1: case GL_LUMINANCE: case GL_LUMINANCE4: case GL_LUMINANCE8: case GL_LUMINANCE12: case GL_LUMINANCE16:
      return RnrTexture::T_Luminance;
    case 2: case GL_LUMINANCE_ALPHA: case GL_LUMINANCE4_ALPHA4: case GL_LUMINANCE6_ALPHA2: case GL_LUMINANCE8_ALPHA8:
    case GL_LUMINANCE12_ALPHA4: case GL_LUMINANCE12_ALPHA12: case GL_LUMINANCE16_ALPHA16:
      return RnrTexture::T_LuminanceAlpha;
    case GL_INTENSITY: case GL_INTENSITY4: case GL_INTENSITY8: case GL_INTENSITY12: case GL_INTENSITY16:
      return RnrTexture::T_Intensity;
    case GL_ALPHA: case GL_ALPHA4: case GL_ALPHA8: case GL_ALPHA12: case GL_ALPHA16:
      return RnrTexture::T_Alpha;
    default:
      return RnrTexture::T_RGBA;
  }
}

const RnrTexture* ZImage_GL_Rnr::TextureOf(RnrDriver* rd, ZImage* image)
{
  if ( ! image) return 0;
  ZImage_GL_Rnr *r = dynamic_cast<ZImage_GL_Rnr*>(rd->GetLensRnr(image));
  return r ? &r->mTex : 0;
}

/**************************************************************************/

void ZImage_GL_Rnr::PreDraw(RnrDriver* rd)
{
  ZGlass_GL_Rnr::PreDraw(rd);
  glPushAttrib(GL_TEXTURE_BIT);
  if(mTexture) {
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, mTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, mImage->mEnvMode);
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, mImage->mEnvColor());
  } else {
    glDisable(GL_TEXTURE_2D);
  }
  // The same as a value, for the renderables that name this texture, and for the driver, which compares them.
  const Int_t e = mImage->mEnvMode;
  mTex.fEnv = e == GL_DECAL ? RnrTexture::E_Decal : e == GL_BLEND ? RnrTexture::E_Blend :
              e == GL_REPLACE ? RnrTexture::E_Replace : RnrTexture::E_Modulate;
  for (int i = 0; i < 4; ++i) mTex.fEnvColor[i] = mImage->mEnvColor()[i];
  rd->GL()->PushTexture(&mTex);
}

void ZImage_GL_Rnr::Draw(RnrDriver* rd)
{}

void ZImage_GL_Rnr::PostDraw(RnrDriver* rd)
{
  glPopAttrib();
  rd->GL()->PopTexture(&mTex);
  ZGlass_GL_Rnr::PostDraw(rd);
}
