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
