// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GLResourceCache_H
#define GledCore_GLResourceCache_H

#include "GLShaderNS.h"

#include <map>
#include <span>
#include <tuple>
#include <unordered_map>

namespace gled {

class Eye;

// The GL copies of renderables' meshes and of the textures whose texels are on the CPU, the strokes' unit patches and
// the renderable programs. The pupils of an Eye share one, as FLTK makes all contexts in one share group.
class GLResourceCache
{
public:
  GLResourceCache(Eye* eye) : mEye(eye) {}

  // The cache of the Eye, made at the first call; each call counts a driver.
  static GLResourceCache* Acquire(Eye* eye);
  // A driver goes. With delete_gl, which needs a context of the share group current, the last driver deletes the GL
  // objects and the cache; without, the cache stays for the Eye's next pupil.
  void Release(bool delete_gl);

  // The buffers of a mesh, uploaded again when its stamp moved; uploads counts the uploads.
  const GLShaderNS::GLMesh& Mesh(const REveRenderData* rd, TimeStamp_t stamp, ULong64_t& uploads);
  // Returns the GL texture of a texture with texels on the CPU, a new one when the texture grew. Uploads the rows newer
  // than its copy, counting the uploads in uploads; needs a context of the share group current.
  GLuint Texture(const RnrTexture* t, ULong64_t& uploads);
  // A stroke's unit patch of these steps, which all strokes with them share.
  const REveRenderData* StrokePatch(Int_t along, Int_t around);
  // The program of lit triangles or of strokes, by the bits flat 1, a colour per vertex 2, unlit 4, instanced 8,
  // textured 16, pick 32; an instanced program takes both colours without bit 2. The pick variant uses only bit 8.
  // Built at the first call; 0 when it does not build.
  GLuint Program(bool stroke, int variant);
  // The program if it was built, without building it.
  GLuint FindProgram(bool stroke, int variant) const { return mPrograms[stroke][variant]; }
#ifdef GLED_RNR_INSTRUMENTS
  // All the programs, for validation.
  std::span<const GLuint> Programs() const { return { &mPrograms[0][0], 2 * 64 }; }
#endif

private:
  Eye   *mEye;
  Int_t  mDrivers = 0;
  std::unordered_map<const REveRenderData*, GLShaderNS::GLMesh> mMeshes;
  std::map<std::pair<Int_t, Int_t>, REveRenderData>             mPatches; // By the steps along and around.
  // The GL name, and the version and the height of the texels it holds.
  std::unordered_map<const RnrTexture*, std::tuple<GLuint, UInt_t, Int_t>> mTextures;
  GLuint mPrograms[2][64] = {};
  bool   mFailed[2][64]   = {};
};

} // endnamespace gled

#endif
