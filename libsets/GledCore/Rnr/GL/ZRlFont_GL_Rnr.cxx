// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ZRlFont_GL_Rnr.h"
#include <RnrBase/RnrDriver.h>
#include <GL/glew.h>

#include "FTGL.h"

using namespace gled;


#define PARENT ZRnrModBase_GL_Rnr

/**************************************************************************/

void ZRlFont_GL_Rnr::_init()
{
  mFont = 0;
  bFillGlyphs = false;
  mSdfFont = 0;
  bSdfTried = false;
  LoadFont();
}

void ZRlFont_GL_Rnr::fill_glyphs()
{
  // A texture font places each glyph in its texture at first use. Placing printable ASCII in one order makes the
  // pixels of ASCII text independent of the texts drawn before it.
  if ( ! bFillGlyphs) return;
  if ( ! dynamic_cast<FTGLTextureFont*>(mFont)) { bFillGlyphs = false; return; }
  GLint list = 0;
  glGetIntegerv(GL_LIST_INDEX, &list);
  if (list) return;
  static const std::string ascii = [] { std::string s; for (char c = 32; c < 127; ++c) s += c; return s; }();
  glPushAttrib(GL_TEXTURE_BIT);
  mFont->Advance(ascii.c_str());
  glPopAttrib();
  bFillGlyphs = false;
}

FTFont* ZRlFont_GL_Rnr::GetFont()
{
  fill_glyphs();
  return mFont;
}

FTGLSdfFont* ZRlFont_GL_Rnr::GetSdfFont()
{
  const ZRlFont &x = *mZRlFont;
  if (x.mMode != ZRlFont::FM_Sdf) return 0;
  if ( ! mSdfFont && ! bSdfTried && mFont)
  {
    bSdfTried = true;
    mSdfFont = new FTGLSdfFont(x.mFontFile, FTSdfAtlas::Get(x.mFontFile, x.mTexelsPerEm, x.mSpread));
    if (mSdfFont->Error())
    {
      delete mSdfFont;
      mSdfFont = 0;
    }
    else
    {
      mSdfFont->UseDisplayList(false);
      mSdfFont->FaceSize(x.mSize);
    }
    if ( ! mSdfFont)
      printf("ZRlFont_GL_Rnr no distance fields of '%s'; text draws the old way.\n", x.mFontFile.Data());
  }
  return mSdfFont;
}

ZRlFont_GL_Rnr::~ZRlFont_GL_Rnr()
{
  delete mFont;
  delete mSdfFont;
}

/**************************************************************************/

void ZRlFont_GL_Rnr::AbsorbRay(Ray& ray)
{
  static const Exc_t _eh("ZRlFont_GL_Rnr::AbsorbRay ");

  if (ray.fFID == ZRlFont::FID())
  {
    switch (ray.fRQN)
    {
      case ZRlFont::PRQN_font_change:
        if (LoadFont() == false)
          throw _eh + "loading of font '" + mZRlFont->mFontFile + "' failed.";
        break;
      case ZRlFont::PRQN_size_change:
        if (mFont)
        {
          mFont->FaceSize(mZRlFont->mSize);
          bFillGlyphs = true;
        }
        if (mSdfFont) mSdfFont->FaceSize(mZRlFont->mSize);
        break;
      case ZRlFont::PRQN_depth_change:
        if (mFont)
          mFont->Depth(mZRlFont->mDepthFac * mZRlFont->mSize);
        break;
    }
  }
}

/**************************************************************************/

void ZRlFont_GL_Rnr::PreDraw(RnrDriver* rd)
{
  if(mFont) {
    PARENT::PreDraw(rd);
    update_tring_stamp(rd);
    rd->PushRnrMod(ZRlFont::FID(), mRnrMod);
  }
}

void ZRlFont_GL_Rnr::Draw(RnrDriver* rd)
{
  if(mFont) {
    update_tring_stamp(rd);
    rd->SetDefRnrMod(ZRlFont::FID(), mRnrMod);
  }
}

void ZRlFont_GL_Rnr::PostDraw(RnrDriver* rd)
{
  if(mFont) {
    rd->PopRnrMod(ZRlFont::FID());
    PARENT::PostDraw(rd);
  }
}

/**************************************************************************/

bool ZRlFont_GL_Rnr::LoadFont()
{
  static const Exc_t _eh("ZRlFont_GL_Rnr::LoadFont ");

  if (mFont)
  {
    delete mFont;
    mFont = 0;
  }
  delete mSdfFont;
  mSdfFont  = 0;
  bSdfTried = false;

  ZRlFont& x = *mZRlFont;
  if (x.mFontFile.IsNull())
    return false;

  switch (x.mMode)
  {
    // FM_Sdf also gets FTGL's texture font, for the widgets and for text that draws the old way.
    case ZRlFont::FM_Sdf:
    case ZRlFont::FM_Texture:
      mFont = new FTGLTextureFont(x.mFontFile);
      break;
    case ZRlFont::FM_Outline:
      mFont = new FTGLOutlineFont(x.mFontFile);
      break;
    case ZRlFont::FM_Polygon:
      mFont = new FTGLPolygonFont(x.mFontFile);
      break;
    case ZRlFont::FM_Extrude:
      mFont = new FTGLExtrdFont(x.mFontFile);
      mFont->Depth(x.mDepthFac * x.mSize);
      break;
    default:
      ISerr(_eh + "invalid FTGL type.");
      return false;
      break;
  }
  if (mFont->Error())
  {
    ISerr(_eh + "failed loading font from '" + x.mFontFile + "'.");
    delete mFont;
    mFont = 0;
    return false;
  }
  mFont->UseDisplayList(false); 
  mFont->FaceSize(x.mSize);
  bFillGlyphs = true;
  return true;
}
