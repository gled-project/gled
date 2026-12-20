// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLResourceCache.h"

using namespace gled;
using namespace GLShaderNS;

namespace
{
  // Per Eye; kept when its last driver goes without a context, for the next pupil.
  std::map<Eye*, GLResourceCache>& resource_caches() { static std::map<Eye*, GLResourceCache> s; return s; }
}

GLResourceCache* GLResourceCache::Acquire(Eye* eye)
{
  GLResourceCache &c = resource_caches().try_emplace(eye, eye).first->second;
  ++c.mDrivers;
  return &c;
}

void GLResourceCache::Release(bool delete_gl)
{
  if (--mDrivers > 0 || ! delete_gl) return;
  for (auto &[rd, m] : mMeshes) Delete(m);
  for (auto &[t, nvh] : mTextures) glDeleteTextures(1, &std::get<0>(nvh));
  for (auto &kind : mPrograms)
    for (GLuint p : kind) if (p) glDeleteProgram(p);
  // Deletes this cache.
  resource_caches().erase(mEye);
}

const GLMesh& GLResourceCache::Mesh(const REveRenderData* rd, TimeStamp_t stamp, ULong64_t& uploads)
{
  auto mi = mMeshes.find(rd);
  if (mi != mMeshes.end() && mi->second.fStamp == stamp) return mi->second;
  if (mi == mMeshes.end())
    mi = mMeshes.emplace(rd, GLMesh()).first;
  else
    Delete(mi->second);
  mi->second        = Upload(*rd);
  mi->second.fStamp = stamp;
  ++uploads;
  return mi->second;
}

GLuint GLResourceCache::Texture(const RnrTexture* t, ULong64_t& uploads)
{
  auto &[name, version, height] = mTextures[t];
  if (t->Version() == version) return name;
  GLint unpack = 0;
  glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
  glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
  glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_FALSE);
  glPixelStorei(GL_UNPACK_LSB_FIRST, GL_FALSE);
  version = t->RowsChangedSince(version, height, [&](Int_t h, Int_t y0, Int_t y1, const UChar_t* rows)
  {
    if (h != height)
    {
      // Immutable storage cannot grow, so a texture of the new height replaces the old one. The new texture is made
      // first, so that GL cannot reuse the old name, which the queue may take as bound already.
      GLuint n = 0;
      glCreateTextures(GL_TEXTURE_2D, 1, &n);
      glTextureStorage2D(n, 1, GL_R8, t->fWidth, h);
      glTextureParameteri(n, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTextureParameteri(n, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTextureParameteri(n, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTextureParameteri(n, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      // Texels of alpha alone, as GL 1's GL_ALPHA: a shader samples (0, 0, 0, A).
      const GLint swizzle[4] = { GL_ZERO, GL_ZERO, GL_ZERO, GL_RED };
      glTextureParameteriv(n, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
      if (name) glDeleteTextures(1, &name);
      name   = n;
      height = h;
    }
    glTextureSubImage2D(name, 0, 0, y0, t->fWidth, y1 - y0, GL_RED, GL_UNSIGNED_BYTE, rows);
    ++uploads;
  });
  glPopClientAttrib();
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpack);
  return name;
}

const REveRenderData* GLResourceCache::StrokePatch(Int_t along, Int_t around)
{
  auto pi = mPatches.find({ along, around });
  if (pi == mPatches.end())
  {
    pi = mPatches.try_emplace({ along, around }, "stroke patch").first;
    MakeStrokePatch(pi->second, along, around);
  }
  return &pi->second;
}

GLuint GLResourceCache::Program(bool stroke, int variant)
{
  GLuint &prog = mPrograms[stroke][variant];
  if ( ! prog && ! mFailed[stroke][variant])
  {
    prog = BuildProgram(variant & 1, stroke ? Renderable::K_Stroke : Renderable::K_LitTriangles, (variant & 2) != 0,
                        (variant & 4) != 0, (variant & 8) != 0, (variant & 16) != 0, (variant & 32) != 0);
    mFailed[stroke][variant] = prog == 0;
  }
  return prog;
}
