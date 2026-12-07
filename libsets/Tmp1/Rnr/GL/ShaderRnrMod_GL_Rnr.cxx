// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ShaderRnrMod_GL_Rnr.h"
#include "REveRenderData.h"
#include <Glasses/Sphere.h>
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlColorFader.h>
#include <Glasses/ZGlLightModel.h>
#include <Glasses/ZGlMaterial.h>

#include <GL/glew.h>
#include <TMath.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace gled;

#define PARENT ZRnrModBase_GL_Rnr

namespace
{
  GLItemDrawerRegistration<ShaderRnrMod, ShaderRnrMod_GL_Rnr> s_item_drawer_registration;

  typedef REveRenderData RD;

  // The path of the driver's default lens, the one in no queen.
  ShaderRnrMod::Path_e env_path()
  {
    static const ShaderRnrMod::Path_e s_path = []
    {
      const char *s = getenv("GLED_RNR_SHADER");
      const int   p = s ? atoi(s) : 0;
      return p >= ShaderRnrMod::P_Off && p <= ShaderRnrMod::P_ShaderStateCompiledBound ? (ShaderRnrMod::Path_e) p : ShaderRnrMod::P_Off;
    }();
    return s_path;
  }

  //============================================================================
  // GLU's sphere on the CPU
  //============================================================================

  // gluSphere of SGI's libGLU for GLU_FILL, GLU_SMOOTH and GLU_OUTSIDE without texture coordinates, in
  // entries pos, nrm and idx: its vertices and normals bit for bit, its fans and quad strips as triangles.
  void glu_sphere(RD& rd, Double_t radius, Int_t slices, Int_t stacks)
  {
    const int cache = 240;
    if (slices >= cache) slices = cache - 1;
    if (stacks >= cache) stacks = cache - 1;
    if (slices < 2 || stacks < 1 || radius < 0.0) return;

    Float_t sin1a[cache], cos1a[cache], sin2a[cache], cos2a[cache];
    Float_t sin1b[cache], cos1b[cache], sin2b[cache], cos2b[cache];
    const Double_t pi = 3.14159265358979323846;
    for (int i = 0; i < slices; ++i)
    {
      const Float_t angle = 2 * pi * i / slices;
      sin1a[i] = sin2a[i] = std::sin((Double_t) angle);
      cos1a[i] = cos2a[i] = std::cos((Double_t) angle);
    }
    for (int j = 0; j <= stacks; ++j)
    {
      const Float_t angle = pi * j / stacks;
      sin2b[j] = std::sin((Double_t) angle);
      cos2b[j] = std::cos((Double_t) angle);
      sin1b[j] = radius * std::sin((Double_t) angle);
      cos1b[j] = radius * std::cos((Double_t) angle);
    }
    sin1b[0] = sin1b[stacks] = 0;
    sin1a[slices] = sin2a[slices] = sin1a[0];
    cos1a[slices] = cos2a[slices] = cos1a[0];

    RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    UInt_t n_vert = 0;
    auto vertex = [&](Float_t x, Float_t y, Float_t z, Float_t nx, Float_t ny, Float_t nz)
    {
      pos.Push(x, y, z);
      nrm.Push(nx, ny, nz);
      return n_vert++;
    };
    std::map<int, UInt_t> rings;
    auto ring = [&](int j)
    {
      auto r = rings.find(j);
      if (r != rings.end()) return r->second;
      const UInt_t first = n_vert;
      for (int i = 0; i <= slices; ++i)
        vertex(sin1b[j] * sin1a[i], sin1b[j] * cos1a[i], cos1b[j], sin2a[i] * sin2b[j], cos2a[i] * sin2b[j], cos2b[j]);
      rings[j] = first;
      return first;
    };

    // The fans; GLU reads the slice cache at index stacks for the lower pole's normal, and Sphere has
    // as many stacks as slices.
    const int    sa  = stacks <= slices ? stacks : slices;
    const UInt_t top = vertex(0, 0, radius, sin2a[0] * sin2b[0], cos2a[0] * sin2b[0], cos2b[0]);
    const UInt_t r1  = ring(1);
    for (int i = slices; i > 0; --i) idx.Push(top, r1 + i, r1 + i - 1);
    const UInt_t bot = vertex(0, 0, -radius, sin2a[sa] * sin2b[stacks], cos2a[sa] * sin2b[stacks], cos2b[stacks]);
    const UInt_t rl  = ring(stacks - 1);
    for (int i = 0; i < slices; ++i) idx.Push(bot, rl + i, rl + i + 1);
    // The quad strips. Mesa splits quad (a_i, b_i, a_i+1, b_i+1) along a_i, b_i+1, and both triangles
    // end on b_i+1, the quad's provoking vertex.
    for (int j = 1; j < stacks - 1; ++j)
    {
      const UInt_t a = ring(j + 1), b = ring(j);
      for (int i = 0; i < slices; ++i)
      {
        idx.Push(a + i + 1, a + i, b + i + 1);
        idx.Push(a + i, b + i, b + i + 1);
      }
    }
  }

  //============================================================================
  // Render data in GL buffers
  //============================================================================

  // Each vertex and index entry in a GL buffer of its own. The buffers are shared by the pupils'
  // contexts and kept for the life of the process.
  struct GLEntry
  {
    std::string fTag;
    RD::ERole   fRole;
    GLenum      fType;
    GLint       fItemSize;
    GLsizei     fNElements;
    GLuint      fBuffer;
  };

  struct GLRenderData
  {
    std::vector<GLEntry> fEntries;

    const GLEntry* Find(const char* tag) const
    {
      for (const GLEntry &e : fEntries)
        if (e.fTag == tag) return &e;
      return 0;
    }
    const GLEntry* Index() const
    {
      for (const GLEntry &e : fEntries)
        if (e.fRole == RD::ERole::kIndex) return &e;
      return 0;
    }
  };

  GLenum gl_type(RD::EType t)
  {
    switch (t)
    {
      case RD::EType::kF32: return GL_FLOAT;
      case RD::EType::kU32: return GL_UNSIGNED_INT;
      case RD::EType::kI32: return GL_INT;
      case RD::EType::kU16: return GL_UNSIGNED_SHORT;
      case RD::EType::kI16: return GL_SHORT;
      case RD::EType::kU8:  return GL_UNSIGNED_BYTE;
      case RD::EType::kI8:  return GL_BYTE;
    }
    return GL_NONE;
  }

  // Vertex entries go to GL_ARRAY_BUFFER, the index entry to GL_ELEMENT_ARRAY_BUFFER; other roles are not used yet.
  GLRenderData upload(const RD& rd)
  {
    GLRenderData g;
    for (const RD::Entry &e : rd.RefEntries())
    {
      GLenum target;
      if      (e.GetRole() == RD::ERole::kVertex) target = GL_ARRAY_BUFFER;
      else if (e.GetRole() == RD::ERole::kIndex)  target = GL_ELEMENT_ARRAY_BUFFER;
      else continue;
      GLEntry x { e.Tag(), e.GetRole(), gl_type(e.GetType()), e.GetItemSize(), (GLsizei) e.NElements(), 0 };
      glGenBuffers(1, &x.fBuffer);
      glBindBuffer(target, x.fBuffer);
      glBufferData(target, e.Bytes(), e.RawData(), GL_STATIC_DRAW);
      glBindBuffer(target, 0);
      g.fEntries.push_back(x);
    }
    return g;
  }

  // Fixed function takes the vertex entries by tag.
  void draw_fixed(const GLRenderData& g)
  {
    glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    for (const GLEntry &e : g.fEntries)
    {
      if (e.fRole != RD::ERole::kVertex) continue;
      glBindBuffer(GL_ARRAY_BUFFER, e.fBuffer);
      if (e.fTag == "pos")
      {
        glVertexPointer(e.fItemSize, e.fType, 0, 0);
        glEnableClientState(GL_VERTEX_ARRAY);
      }
      else if (e.fTag == "nrm")
      {
        glNormalPointer(e.fType, 0, 0);
        glEnableClientState(GL_NORMAL_ARRAY);
      }
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    const GLEntry *idx = g.Index();
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx->fBuffer);
    glDrawElements(GL_TRIANGLES, idx->fNElements, idx->fType, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glPopClientAttrib();
  }

  // By radius and LOD; the radius is in the vertices, as GLU puts it there.
  const GLRenderData& sphere_mesh(Float_t radius, Int_t lod)
  {
    static std::map<std::pair<Float_t, Int_t>, GLRenderData> s_meshes;
    auto i = s_meshes.find({ radius, lod });
    if (i == s_meshes.end())
    {
      RD rd("sphere");
      glu_sphere(rd, radius, lod, lod);
      i = s_meshes.emplace(std::make_pair(radius, lod), upload(rd)).first;
    }
    return i->second;
  }

  //============================================================================
  // The shaders: GL 1.x per-vertex lighting, written once. Every input and output has its location
  // and every uniform is in a std140 block with its binding, so that the source also suits SPIR-V.
  //============================================================================

  const char* const s_glsl_types = R"glsl(
#if FLAT
#define INTERP flat
#else
#define INTERP smooth
#endif

struct Material { vec4 amb; vec4 dif; vec4 spe; vec4 emi; vec4 shin; };
// spot: unit direction and the cosine of the cutoff; atten: constant, linear, quadratic, spot exponent;
// flags.x: a spot.
struct Light    { vec4 pos; vec4 amb; vec4 dif; vec4 spe; vec4 spot; vec4 atten; ivec4 flags; };

layout(std140, binding = 0) uniform Render { mat4 uProj; };
layout(std140, binding = 1) uniform Draw   { mat4 uModelView; mat4 uNormalMatrix; vec4 uColor; };
)glsl";

  // In place of these the timing path P_ShaderStateCompiled declares constants (glsl_constants).
  const char* const s_glsl_state_blocks = R"glsl(// uLmFlags: lighting, two-sided, local viewer, separate specular. uCmFlags: colour material, its faces
// (bit 0 front, 1 back), the colours it tracks (bit 0 ambient, 1 diffuse, 2 specular, 3 emission).
layout(std140, binding = 2) uniform Scope  { vec4 uLmAmbient; ivec4 uLmFlags; ivec4 uCmFlags; Material uMat[2]; };
layout(std140, binding = 3) uniform Lights { ivec4 uNLights; Light uLight[8]; };
// uGlass.x: the debug view.
layout(std140, binding = 4) uniform Glass  { ivec4 uGlass; };

)glsl";

  const char* const s_glsl_lighting = R"glsl(vec4 tracked(int face, int bit, vec4 v)
{
  return uCmFlags.x != 0 && (uCmFlags.y & (1 << face)) != 0 && (uCmFlags.z & bit) != 0 ? uColor : v;
}

// One face at eye position V with unit normal n; the terms in the order Mesa's fixed function adds them.
void light_face(vec3 V, vec3 n, int face, out vec4 pri, out vec4 sec)
{
  vec4  amb  = tracked(face, 1, uMat[face].amb);
  vec4  dif  = tracked(face, 2, uMat[face].dif);
  vec4  spe  = tracked(face, 4, uMat[face].spe);
  vec4  emi  = tracked(face, 8, uMat[face].emi);
  float shin = uMat[face].shin.x;
  vec3  c0   = emi.rgb + amb.rgb * uLmAmbient.rgb;
  vec3  c1   = vec3(0.0);
  for (int i = 0; i < uNLights.x; ++i)
  {
    vec3  VP;
    float att = 1.0;
    if (uLight[i].pos.w != 0.0)
    {
      vec3  d    = uLight[i].pos.xyz / uLight[i].pos.w - V;
      float rd   = inversesqrt(dot(d, d));
      float dist = 1.0 / rd;
      VP  = d * rd;
      att = 1.0 / dot(uLight[i].atten.xyz, vec3(1.0, dist, dist * dist));
    }
    else
    {
      VP = normalize(uLight[i].pos.xyz);
    }
    if (uLight[i].flags.x != 0)
    {
      float sd = dot(-VP, uLight[i].spot.xyz);
      att *= sd > uLight[i].spot.w ? pow(abs(sd), uLight[i].atten.w) : 0.0;
    }
    vec3  h   = normalize(uLmFlags.z != 0 ? VP - normalize(V) : VP + vec3(0.0, 0.0, 1.0));
    float nVP = dot(n, VP);
    float kd  = max(nVP, 0.0) * att;
    float ks  = nVP > 0.0 ? (shin == 0.0 ? 1.0 : pow(max(dot(n, h), 0.0), shin)) * att : 0.0;
    c0 += att * (amb.rgb * uLight[i].amb.rgb);
    c0 += kd  * (dif.rgb * uLight[i].dif.rgb);
    if (uLmFlags.w != 0) c1 += ks * (spe.rgb * uLight[i].spe.rgb);
    else                 c0 += ks * (spe.rgb * uLight[i].spe.rgb);
  }
  pri = clamp(vec4(c0, dif.a), 0.0, 1.0);
  sec = vec4(clamp(c1, 0.0, 1.0), 0.0);
}

// Front and back colours, primary and secondary, clamped as GL clamps vertex colours.
void shade(vec3 V, vec3 n, out vec4 fp, out vec4 fs, out vec4 bp, out vec4 bs)
{
  fs = bs = vec4(0.0);
  if (uGlass.x == 1)
  {
    fp = bp = vec4(n * 0.5 + 0.5, 1.0);
  }
  else if (uLmFlags.x == 0)
  {
    fp = bp = clamp(uColor, 0.0, 1.0);
  }
  else
  {
    light_face(V, n, 0, fp, fs);
    if (uLmFlags.y != 0)
    {
      light_face(V, -n, 1, bp, bs);
    }
    else
    {
      bp = fp;
      bs = fs;
    }
  }
}
)glsl";

  const char* const s_glsl_vertex = R"glsl(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;

#if PER_FRAGMENT
layout(location = 0) INTERP out vec3 vEyePos;
layout(location = 1) INTERP out vec3 vEyeNrm;
#else
layout(location = 0) INTERP out vec4 vFrontPri;
layout(location = 1) INTERP out vec4 vFrontSec;
layout(location = 2) INTERP out vec4 vBackPri;
layout(location = 3) INTERP out vec4 vBackSec;
#endif

void main()
{
  vec4 eye = uModelView * vec4(aPos, 1.0);
  vec3 n   = normalize(mat3(uNormalMatrix) * aNrm);
  gl_Position = uProj * eye;
#if PER_FRAGMENT
  vEyePos = eye.xyz;
  vEyeNrm = n;
#else
  shade(eye.xyz, n, vFrontPri, vFrontSec, vBackPri, vBackSec);
#endif
}
)glsl";

  const char* const s_glsl_fragment = R"glsl(
#if PER_FRAGMENT
layout(location = 0) INTERP in vec3 vEyePos;
layout(location = 1) INTERP in vec3 vEyeNrm;
#else
layout(location = 0) INTERP in vec4 vFrontPri;
layout(location = 1) INTERP in vec4 vFrontSec;
layout(location = 2) INTERP in vec4 vBackPri;
layout(location = 3) INTERP in vec4 vBackSec;
#endif

layout(location = 0) out vec4 oColor;

void main()
{
#if PER_FRAGMENT
  vec4 fp, fs, bp, bs;
  shade(vEyePos, normalize(vEyeNrm), fp, fs, bp, bs);
#else
  vec4 fp = vFrontPri, fs = vFrontSec, bp = vBackPri, bs = vBackSec;
#endif
  vec4 pri = gl_FrontFacing ? fp : bp;
  vec4 sec = gl_FrontFacing ? fs : bs;
  oColor = vec4(pri.rgb + sec.rgb, pri.a);
}
)glsl";

  //============================================================================
  // The state of a draw
  //============================================================================

  // What a pipeline would bind, from the resolved lenses. This slice leaves it in GL as the mods set it.
  struct PipelineState
  {
    bool   fBlend;
    GLenum fBlendSrc, fBlendDst, fBlendEq;
    bool   fDepthTest, fDepthWrite;
    GLenum fDepthFunc;
    bool   fCull;
    GLenum fCullMode, fFrontFace, fFrontMode, fBackMode;

    // A triangle mesh shows its diagonals in line mode and draws its points in another order in point
    // mode. Filled front faces of a closed mesh hide its back faces but for a few pixels at the outline.
    bool UnfilledFacesShow() const
    {
      const bool front  = ! fCull || fCullMode == GL_BACK;
      const bool back   = ! fCull || fCullMode == GL_FRONT;
      const bool hidden = front && fDepthTest && fDepthWrite && (fDepthFunc == GL_LESS || fDepthFunc == GL_LEQUAL);
      return (front && fFrontMode != GL_FILL) || (back && ! hidden && fBackMode != GL_FILL);
    }
  };

  void pipeline_state(const ZGlBlending& b, const ZGlLightModel& l, PipelineState& p)
  {
    p.fBlend      = b.GetBlendOp() == ZRnrModBase::O_On;
    p.fBlendSrc   = b.GetBSrcFac();
    p.fBlendDst   = b.GetBDstFac();
    p.fBlendEq    = b.GetBEquation();
    p.fDepthTest  = b.GetDepthOp() == ZRnrModBase::O_On;
    p.fDepthFunc  = b.GetDepthFunc();
    p.fDepthWrite = b.GetDepthMaskOp() == ZRnrModBase::O_On;
    p.fCull       = l.GetFaceCullOp() == ZRnrModBase::O_On;
    p.fCullMode   = l.GetFaceCullMode();
    p.fFrontFace  = l.GetFrontFace();
    p.fFrontMode  = l.GetFrontMode();
    p.fBackMode   = l.GetBackMode();
  }

  // The uniform blocks, std140, grouped by how often they change.
  enum Block_e { B_Render, B_Draw, B_Scope, B_Lights, B_Glass, B_N };
  const char* const s_block_names[B_N] = { "render", "draw", "scope", "lights", "glass" };

  struct BlockRender { Float_t fProj[16]; };
  struct BlockDraw   { Float_t fModelView[16], fNormal[16], fColor[4]; };
  struct Std140Mat   { Float_t fAmb[4], fDif[4], fSpe[4], fEmi[4], fShin[4]; };
  struct BlockScope  { Float_t fLmAmbient[4]; Int_t fLmFlags[4], fCmFlags[4]; Std140Mat fMat[2]; };
  struct Std140Light { Float_t fPos[4], fAmb[4], fDif[4], fSpe[4], fSpot[4], fAtten[4]; Int_t fFlags[4]; };
  struct BlockLights { Int_t fN[4]; Std140Light fLight[8]; };
  struct BlockGlass  { Int_t fFlags[4]; };
  static_assert(sizeof(BlockRender) == 64 && sizeof(BlockDraw) == 144 && sizeof(BlockScope) == 208 &&
                sizeof(BlockLights) == 912 && sizeof(BlockGlass) == 16, "std140 block sizes");

  void copy4(Float_t* d, const Float_t* s) { for (int i = 0; i < 4; ++i) d[i] = s[i]; }

  void render_block(GLRnrDriver* rd, BlockRender& b)
  {
    for (int i = 0; i < 16; ++i) b.fProj[i] = rd->mProjAtBegin[i];
  }

  // The normal matrix is the inverse transpose of the model-view; the colour is the item's times the fader,
  // as GLRnrDriver::Color sets it.
  void draw_block(const ZTrans& mv, const ZColor& col, const ZColor& fac, BlockDraw& b)
  {
    ZTrans inv(mv);
    inv.Invert();
    for (int i = 0; i < 16; ++i) b.fModelView[i] = mv[i];
    for (int c = 0; c < 3; ++c)
      for (int r = 0; r < 3; ++r)
        b.fNormal[4*c + r] = inv.CM(c, r);
    b.fColor[0] = col.r() * fac.r();
    b.fColor[1] = col.g() * fac.g();
    b.fColor[2] = col.b() * fac.b();
    b.fColor[3] = col.a() * fac.a();
  }

  int cm_faces(GLint f)  { return f == GL_FRONT ? 1 : f == GL_BACK ? 2 : 3; }
  int cm_params(GLint p)
  {
    switch (p)
    {
      case GL_AMBIENT:             return 1;
      case GL_DIFFUSE:             return 2;
      case GL_SPECULAR:            return 4;
      case GL_AMBIENT_AND_DIFFUSE: return 3;
      case GL_EMISSION:            return 8;
    }
    return 0;
  }

  // A colour colour material tracks goes in as zero, the shader takes the item's; one it froze has no
  // value in the resolved lens and is read back from GL.
  void scope_block(const ZGlLightModel& l, ZGlass* const* mat, BlockScope& b, ULong64_t& frozen)
  {
    copy4(b.fLmAmbient, l.GetLiMoAmbient()());
    b.fLmFlags[0] = l.GetLightModelOp() == ZRnrModBase::O_On;
    b.fLmFlags[1] = l.GetLiMoTwoSide();
    b.fLmFlags[2] = l.GetLiMoLocViewer();
    b.fLmFlags[3] = l.GetLiMoColorCtrl() == GL_SEPARATE_SPECULAR_COLOR;

    const ZGlMaterial &front = *static_cast<ZGlMaterial*>(mat[0]);
    const bool cm = front.GetModeOp() == ZRnrModBase::O_On;
    b.fCmFlags[0] = cm;
    b.fCmFlags[1] = cm_faces(front.GetModeFace());
    b.fCmFlags[2] = cm_params(front.GetModeColor());

    const GLenum params[4] = { GL_AMBIENT, GL_DIFFUSE, GL_SPECULAR, GL_EMISSION };
    for (int k = 0; k < 2; ++k)
    {
      const ZGlMaterial &m = *static_cast<ZGlMaterial*>(mat[k]);
      const ZColor cols[4] = { m.GetAmbient(), m.GetDiffuse(), m.GetSpecular(), m.GetEmission() };
      Float_t *out[4] = { b.fMat[k].fAmb, b.fMat[k].fDif, b.fMat[k].fSpe, b.fMat[k].fEmi };
      for (int p = 0; p < 4; ++p)
      {
        if ( ! std::isnan(cols[p].r()))
        {
          copy4(out[p], cols[p]());
        }
        else if ( ! (cm && (b.fCmFlags[1] & (1 << k)) && (b.fCmFlags[2] & (1 << p))))
        {
          glGetMaterialfv(k ? GL_BACK : GL_FRONT, params[p], out[p]);
          ++frozen;
        }
      }
      b.fMat[k].fShin[0] = m.GetShininess();
    }
  }

  // The enabled lights as GL holds them, in eye coordinates, as GLRnrDriver::pop_to_base reads them;
  // this also takes the pupil's default light, which no lamp turned on.
  void lights_block(BlockLights& b)
  {
    int n = 0;
    for (int l = 0; l < 8; ++l)
    {
      const GLenum L = GL_LIGHT0 + l;
      if ( ! glIsEnabled(L)) continue;
      Std140Light &x = b.fLight[n++];
      GLfloat dir[3], cut;
      glGetLightfv(L, GL_POSITION, x.fPos);
      glGetLightfv(L, GL_AMBIENT,  x.fAmb);
      glGetLightfv(L, GL_DIFFUSE,  x.fDif);
      glGetLightfv(L, GL_SPECULAR, x.fSpe);
      glGetLightfv(L, GL_SPOT_DIRECTION, dir);
      glGetLightfv(L, GL_SPOT_CUTOFF,    &cut);
      glGetLightfv(L, GL_SPOT_EXPONENT,  &x.fAtten[3]);
      glGetLightfv(L, GL_CONSTANT_ATTENUATION,  &x.fAtten[0]);
      glGetLightfv(L, GL_LINEAR_ATTENUATION,    &x.fAtten[1]);
      glGetLightfv(L, GL_QUADRATIC_ATTENUATION, &x.fAtten[2]);
      x.fFlags[0] = cut != 180;
      if (x.fFlags[0])
      {
        const Double_t len = std::sqrt(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
        for (int i = 0; i < 3; ++i) x.fSpot[i] = dir[i] / len;
        x.fSpot[3] = std::cos(cut * TMath::DegToRad());
      }
    }
    b.fN[0] = n;
  }

  //============================================================================
  // Programs, shared by the pupils' contexts; VAOs and uniform buffers, per driver
  //============================================================================

  GLuint compile_stage(GLenum type, const std::string& src, const char* name)
  {
    GLuint s = glCreateShader(type);
    const char *p = src.c_str();
    glShaderSource(s, 1, &p, 0);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if ( ! ok)
    {
      char log[4096];
      glGetShaderInfoLog(s, sizeof(log), 0, log);
      printf("ShaderRnrMod_GL_Rnr %s shader does not compile:\n%s\n", name, log);
      glDeleteShader(s);
      return 0;
    }
    return s;
  }

  std::string glsl_head(bool flat, bool per_fragment)
  {
    return std::string("#version 450 core\n#define FLAT ") + (flat ? "1" : "0") +
           "\n#define PER_FRAGMENT " + (per_fragment ? "1" : "0") + "\n" + s_glsl_types;
  }

  // From the part common to both stages; 0 when it does not build.
  GLuint build_program(const std::string& head)
  {
    GLuint vs = compile_stage(GL_VERTEX_SHADER,   head + s_glsl_vertex,   "vertex");
    GLuint fs = compile_stage(GL_FRAGMENT_SHADER, head + s_glsl_fragment, "fragment");
    GLuint p  = 0;
    if (vs && fs)
    {
      p = glCreateProgram();
      glAttachShader(p, vs);
      glAttachShader(p, fs);
      glLinkProgram(p);
      GLint ok;
      glGetProgramiv(p, GL_LINK_STATUS, &ok);
      if ( ! ok)
      {
        char log[4096];
        glGetProgramInfoLog(p, sizeof(log), 0, log);
        printf("ShaderRnrMod_GL_Rnr program does not link:\n%s\n", log);
        glDeleteProgram(p);
        p = 0;
      }
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    return p;
  }

  // Variants by shade model and by where lighting is evaluated; 0 when one does not build.
  GLuint program(bool flat, bool per_fragment)
  {
    static GLuint s_programs[4] = {};
    static bool   s_failed[4]   = {};
    const int k = (flat ? 1 : 0) + (per_fragment ? 2 : 0);
    if (s_programs[k] || s_failed[k]) return s_programs[k];
    const GLuint p = build_program(glsl_head(flat, per_fragment) + s_glsl_state_blocks + s_glsl_lighting);
    s_programs[k] = p;
    s_failed[k]   = p == 0;
    return p;
  }

  // The scope, lights and glass blocks as GLSL constants, which the compiler can fold into the lighting.
  std::string glsl_constants(const BlockScope& s, const BlockLights& l, const BlockGlass& g)
  {
    auto v4  = [](const Float_t* f) { return std::string(GForm("vec4(%.9g, %.9g, %.9g, %.9g)", f[0], f[1], f[2], f[3])); };
    auto i4  = [](const Int_t* i)   { return std::string(GForm("ivec4(%d, %d, %d, %d)", i[0], i[1], i[2], i[3])); };
    auto mat = [&](const Std140Mat& m)
    { return "Material(" + v4(m.fAmb) + ", " + v4(m.fDif) + ", " + v4(m.fSpe) + ", " + v4(m.fEmi) + ", " + v4(m.fShin) + ")"; };
    const int n = std::max(l.fN[0], 1);
    std::string c = "const vec4 uLmAmbient = " + v4(s.fLmAmbient) + ";\nconst ivec4 uLmFlags = " + i4(s.fLmFlags) +
                    ";\nconst ivec4 uCmFlags = " + i4(s.fCmFlags) + ";\nconst Material uMat[2] = Material[2](" +
                    mat(s.fMat[0]) + ", " + mat(s.fMat[1]) + ");\nconst ivec4 uNLights = " + i4(l.fN) + ";\n" +
                    GForm("const Light uLight[%d] = Light[%d](", n, n);
    for (int i = 0; i < n; ++i)
    {
      const Std140Light &x = l.fLight[i];
      c += std::string(i ? ", " : "") + "Light(" + v4(x.fPos) + ", " + v4(x.fAmb) + ", " + v4(x.fDif) + ", " +
           v4(x.fSpe) + ", " + v4(x.fSpot) + ", " + v4(x.fAtten) + ", " + i4(x.fFlags) + ")";
    }
    return c + ");\nconst ivec4 uGlass = " + i4(g.fFlags) + ";\n";
  }

  GLuint compiled_program(bool flat, bool per_fragment, const std::string& constants)
  {
    return build_program(glsl_head(flat, per_fragment) + constants + s_glsl_lighting);
  }

  // Timing only: the state of one shader draw, kept for the draws after it.
  struct Snapshot
  {
    bool        fTaken    = false;
    UInt_t      fRender   = 0;  // The render of the last draw.
    UInt_t      fSerial   = 0;  // P_ShaderStateCompiled: the entry into the path it was compiled for.
    Int_t       fFallback = -1;
    GLuint      fProgram  = 0;  // P_ShaderStateCompiled owns its program.
    BlockScope  fScope {};
    BlockLights fLights {};
    BlockGlass  fGlass {};
  };

  struct DriverGL
  {
    Int_t                fIndex = 0;
    GLuint               fVAO   = 0;
    GLuint               fUBO[B_N] = {};
    std::vector<UChar_t> fLast[B_N];
    ULong64_t            fUploads[B_N] = {}, fDraws = 0;
    Snapshot             fSnap[2]; // P_ShaderStatePerRender, and P_ShaderStateCompiled with its bound variant.
    // P_ShaderStateCompiledBound: the program and mesh left bound, with the render and draw blocks.
    bool                 fKept = false;
    GLuint               fKeptProgram = 0;
    const GLRenderData  *fKeptMesh = 0;
  };
  std::map<GLRnrDriver*, DriverGL> s_drivers;

  // Made again when the VAO is not one in the current context, as for a new pupil at a reused address.
  DriverGL& driver_gl(GLRnrDriver* rd)
  {
    DriverGL &d = s_drivers[rd];
    if (d.fVAO && glIsVertexArray(d.fVAO)) return d;
    const Int_t index = d.fVAO ? d.fIndex : (Int_t) s_drivers.size() - 1;
    if (d.fSnap[1].fProgram) glDeleteProgram(d.fSnap[1].fProgram);
    d = DriverGL();
    d.fIndex = index;
    glGenVertexArrays(1, &d.fVAO);
    glBindVertexArray(d.fVAO);
    glBindVertexArray(0);
    const size_t sizes[B_N] = { sizeof(BlockRender), sizeof(BlockDraw), sizeof(BlockScope), sizeof(BlockLights),
                                sizeof(BlockGlass) };
    glGenBuffers(B_N, d.fUBO);
    for (int b = 0; b < B_N; ++b)
    {
      glBindBuffer(GL_UNIFORM_BUFFER, d.fUBO[b]);
      glBufferData(GL_UNIFORM_BUFFER, sizes[b], 0, GL_DYNAMIC_DRAW);
    }
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    return d;
  }

  // Uploads a block only when its content changed since the last upload of this driver.
  void bind_block(DriverGL& d, int b, const void* data, size_t size)
  {
    std::vector<UChar_t> &last = d.fLast[b];
    if (last.size() != size || std::memcmp(last.data(), data, size) != 0)
    {
      glBindBuffer(GL_UNIFORM_BUFFER, d.fUBO[b]);
      glBufferSubData(GL_UNIFORM_BUFFER, 0, size, data);
      last.assign((const UChar_t*) data, (const UChar_t*) data + size);
      ++d.fUploads[b];
    }
    glBindBufferBase(GL_UNIFORM_BUFFER, b, d.fUBO[b]);
  }

  // The vertex entries go to the attribute locations of the vertex shader, by tag.
  GLint attrib_location(const std::string& tag) { return tag == "pos" ? 0 : tag == "nrm" ? 1 : -1; }

  // Leaves program, VAO and buffers unbound.
  void draw_shader(DriverGL& d, GLuint prog, const GLRenderData& g)
  {
    glUseProgram(prog);
    glBindVertexArray(d.fVAO);
    for (const GLEntry &e : g.fEntries)
    {
      const GLint loc = attrib_location(e.fTag);
      if (e.fRole != RD::ERole::kVertex || loc < 0) continue;
      glBindBuffer(GL_ARRAY_BUFFER, e.fBuffer);
      glVertexAttribPointer(loc, e.fItemSize, e.fType, GL_FALSE, 0, 0);
      glEnableVertexAttribArray(loc);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    const GLEntry *idx = g.Index();
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx->fBuffer);
    glDrawElements(GL_TRIANGLES, idx->fNElements, idx->fType, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    for (int b = 0; b < B_N; ++b) glBindBufferBase(GL_UNIFORM_BUFFER, b, 0);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    glUseProgram(0);
    d.fKept = false;
  }

  // Uploads a block when its content changed, without binding it.
  void upload_block(DriverGL& d, int b, const void* data, size_t size)
  {
    std::vector<UChar_t> &last = d.fLast[b];
    if (last.size() != size || std::memcmp(last.data(), data, size) != 0)
    {
      glNamedBufferSubData(d.fUBO[b], 0, size, data);
      last.assign((const UChar_t*) data, (const UChar_t*) data + size);
      ++d.fUploads[b];
    }
  }

  // Binds only what is not bound already, and leaves it bound for the next draw.
  void draw_kept(DriverGL& d, GLuint prog, const GLRenderData& g)
  {
    if ( ! d.fKept)
    {
      glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, d.fUBO[B_Render]);
      glBindBufferBase(GL_UNIFORM_BUFFER, B_Draw,   d.fUBO[B_Draw]);
      glBindVertexArray(d.fVAO);
      d.fKept        = true;
      d.fKeptProgram = 0;
      d.fKeptMesh    = 0;
    }
    if (d.fKeptProgram != prog)
    {
      glUseProgram(prog);
      d.fKeptProgram = prog;
    }
    const GLEntry *idx = g.Index();
    if (d.fKeptMesh != &g)
    {
      for (const GLEntry &e : g.fEntries)
      {
        const GLint loc = attrib_location(e.fTag);
        if (e.fRole != RD::ERole::kVertex || loc < 0) continue;
        glBindBuffer(GL_ARRAY_BUFFER, e.fBuffer);
        glVertexAttribPointer(loc, e.fItemSize, e.fType, GL_FALSE, 0, 0);
        glEnableVertexAttribArray(loc);
      }
      glBindBuffer(GL_ARRAY_BUFFER, 0);
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx->fBuffer);
      d.fKeptMesh = &g;
    }
    glDrawElements(GL_TRIANGLES, idx->fNElements, idx->fType, 0);
  }

  // At the end of a ShaderRnrMod's scope: GL as draw_shader leaves it.
  void unbind_kept(GLRnrDriver* rd)
  {
    auto di = s_drivers.find(rd);
    if (di == s_drivers.end() || ! di->second.fKept) return;
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, 0);
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Draw,   0);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    glUseProgram(0);
    di->second.fKept = false;
  }

  //============================================================================
  // Check mode
  //============================================================================

  bool same_matrix(const ZTrans& a, const ZTrans& b)
  {
    Double_t d = 0, s = 0;
    for (int i = 0; i < 16; ++i)
    {
      d = std::max(d, std::abs(a[i] - b[i]));
      s = std::max(s, std::abs(a[i]));
    }
    return d <= 1e-4 * std::max(s, 1.0);
  }

  //============================================================================
  // Counts, printed at exit in check mode
  //============================================================================

  enum Fallback_e { F_PolygonMode, F_ClipPlane, F_Texture, F_Program, F_Fog, F_N };
  const char* const s_fallback_names[F_N] = { "polygon-mode", "clip-plane", "texture", "program", "fog" };

  struct Counts
  {
    ULong64_t fBuffers = 0, fShader = 0, fFallback[F_N] = {}, fFrozen = 0, fMatrixDiffs = 0;
    ULong64_t fStatePerRender = 0, fStateCompiled = 0, fStateBound = 0, fSnapshots = 0, fCompiled = 0;
  };
  Counts s_counts;
  bool   s_print_at_exit = false;
  UInt_t s_compiled_serials = 0;

  void print_counts()
  {
    printf("ShaderRnrMod_GL_Rnr draws: buffers %llu, shader %llu; fallbacks:",
           (unsigned long long) s_counts.fBuffers, (unsigned long long) s_counts.fShader);
    for (int f = 0; f < F_N; ++f) printf(" %s %llu", s_fallback_names[f], (unsigned long long) s_counts.fFallback[f]);
    printf("; frozen colours read back %llu; matrices differing from GL %llu\n",
           (unsigned long long) s_counts.fFrozen, (unsigned long long) s_counts.fMatrixDiffs);
    if (s_counts.fSnapshots > 0)
      printf("ShaderRnrMod_GL_Rnr timing draws: state per render %llu, state compiled in %llu, kept bound %llu; "
             "snapshots %llu, programs compiled %llu\n", (unsigned long long) s_counts.fStatePerRender,
             (unsigned long long) s_counts.fStateCompiled, (unsigned long long) s_counts.fStateBound,
             (unsigned long long) s_counts.fSnapshots, (unsigned long long) s_counts.fCompiled);
    for (auto &[rd, d] : s_drivers)
    {
      printf("ShaderRnrMod_GL_Rnr block uploads of driver %d in %llu shader draws:", d.fIndex,
             (unsigned long long) d.fDraws);
      for (int b = 0; b < B_N; ++b) printf(" %s %llu", s_block_names[b], (unsigned long long) d.fUploads[b]);
      printf("\n");
    }
  }

  bool has_gl45()
  {
    if (GLEW_VERSION_4_5) return true;
    static bool s_warned = false;
    if ( ! s_warned) printf("ShaderRnrMod_GL_Rnr needs GL 4.5, the context has %s.\n", glGetString(GL_VERSION));
    s_warned = true;
    return false;
  }

  // What the shader does not do, left to gluSphere; -1 for nothing.
  int fallback_reason(const ZGlBlending& blend)
  {
    int   reason = -1;
    GLint prog;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    for (int i = 0; i < 8 && reason < 0; ++i)
      if (glIsEnabled(GL_CLIP_PLANE0 + i)) reason = F_ClipPlane;
    if (reason < 0 && (glIsEnabled(GL_TEXTURE_1D) || glIsEnabled(GL_TEXTURE_2D) || glIsEnabled(GL_TEXTURE_3D) ||
                       glIsEnabled(GL_TEXTURE_CUBE_MAP)))
      reason = F_Texture;
    if (reason < 0 && prog != 0)                             reason = F_Program;
    if (reason < 0 && blend.GetFogOp() == ZRnrModBase::O_On) reason = F_Fog;
    return reason;
  }

  // Check mode: the model-view and projection a shader draw takes against GL's.
  void check_matrices(GLRnrDriver* rd, const ZTrans& mv, Sphere* sphere)
  {
    ZTrans gl_mv, gl_proj;
    glGetDoublev(GL_MODELVIEW_MATRIX,  gl_mv.Array());
    glGetDoublev(GL_PROJECTION_MATRIX, gl_proj.Array());
    const bool mv_ok = same_matrix(mv, gl_mv), proj_ok = same_matrix(rd->mProjAtBegin, gl_proj);
    if ( ! mv_ok || ! proj_ok)
    {
      static std::set<TString> s_reported;
      const TString what = TString::Format("%s%s", mv_ok ? "" : "model-view ", proj_ok ? "" : "projection ");
      const TString line = TString::Format("ShaderRnrMod_GL_Rnr %sdiffers from GL at %s", what.Data(),
                                           sphere->Identify().Data());
      if (s_reported.insert(line).second) printf("%s\n", line.Data());
      ++s_counts.fMatrixDiffs;
    }
  }
}

//==============================================================================

void ShaderRnrMod_GL_Rnr::_init()
{}

ShaderRnrMod_GL_Rnr::ShaderRnrMod_GL_Rnr(ShaderRnrMod* idol) :
  ZRnrModBase_GL_Rnr(idol),
  mShaderRnrMod(idol),
  mPrevPath(-1),
  mCompiledSerial(0)
{
  _init();
}

ShaderRnrMod_GL_Rnr::~ShaderRnrMod_GL_Rnr()
{}

//==============================================================================

void ShaderRnrMod_GL_Rnr::PreDraw(RnrDriver* rd)
{
  PARENT::PreDraw(rd);
  update_tring_stamp(rd);
  rd->PushRnrMod(ShaderRnrMod::FID(), mRnrMod);
}

void ShaderRnrMod_GL_Rnr::Draw(RnrDriver* rd)
{
  update_tring_stamp(rd);
  rd->SetDefRnrMod(ShaderRnrMod::FID(), mRnrMod);
}

void ShaderRnrMod_GL_Rnr::PostDraw(RnrDriver* rd)
{
  unbind_kept(rd->GL());
  rd->PopRnrMod(ShaderRnrMod::FID());
  PARENT::PostDraw(rd);
}

//==============================================================================

bool ShaderRnrMod_GL_Rnr::DrawItem(GLRnrDriver* rd, A_Rnr* item)
{
  Sphere *sphere = dynamic_cast<Sphere*>(item->fImg->fLens);
  if ( ! sphere) return false;
  const ShaderRnrMod::Path_e path = mShaderRnrMod->GetQueen() ? mShaderRnrMod->GetPath() : env_path();
  if (path >= ShaderRnrMod::P_ShaderStateCompiled && mPrevPath != path) mCompiledSerial = ++s_compiled_serials;
  mPrevPath = path;
  if (path == ShaderRnrMod::P_Off) return false;

  const bool check = rd->CheckMode();
  if (check && ! s_print_at_exit)
  {
    s_print_at_exit = true;
    std::atexit(print_counts);
    printf("ShaderRnrMod_GL_Rnr GL_VERSION %s; GLSL %s; renderer %s\n", glGetString(GL_VERSION),
           glGetString(GL_SHADING_LANGUAGE_VERSION), glGetString(GL_RENDERER));
  }
  if (path >= ShaderRnrMod::P_ShaderStatePerRender) return draw_from_state(rd, sphere, path);

  ZGlass* const *bl  = rd->FoldTop(ZGlBlending::GlassInfo());
  ZGlass* const *lm  = rd->FoldTop(ZGlLightModel::GlassInfo());
  ZGlass* const *mat = rd->FoldTop(ZGlMaterial::GlassInfo());
  if ( ! bl || ! lm || ! mat) return false;
  const ZGlBlending   &blend = *static_cast<ZGlBlending*>(bl[0]);
  const ZGlLightModel &limo  = *static_cast<ZGlLightModel*>(lm[0]);

  PipelineState ps;
  pipeline_state(blend, limo, ps);
  if (ps.UnfilledFacesShow())
  {
    ++s_counts.fFallback[F_PolygonMode];
    return false;
  }

  const GLRenderData &mesh = sphere_mesh(sphere->GetRadius(), sphere->GetLOD());
  if (path == ShaderRnrMod::P_FixedFromBuffers)
  {
    draw_fixed(mesh);
    ++s_counts.fBuffers;
    return true;
  }

  if ( ! has_gl45()) return false;

  // What the shader does not do: fixed function draws these.
  const int reason = fallback_reason(blend);
  if (reason >= 0)
  {
    ++s_counts.fFallback[reason];
    return false;
  }

  const bool   flat = limo.GetShadeModel() == GL_FLAT;
  const GLuint prog = program(flat, mShaderRnrMod->GetLighting() == ShaderRnrMod::L_Fragment);
  if ( ! prog) return false;

  const ZTrans mv = rd->mViewAtBegin * rd->ToGCS();
  if (check) check_matrices(rd, mv, sphere);

  // The state the draw is made under, by how often it changes.
  DriverGL   &d = driver_gl(rd);
  BlockRender br {};
  BlockDraw   bd {};
  BlockScope  bs {};
  BlockLights bli {};
  BlockGlass  bg {};
  render_block(rd, br);
  draw_block(mv, sphere->RefColor(), rd->ColorFader().RefColorFac(), bd);
  scope_block(limo, mat, bs, s_counts.fFrozen);
  lights_block(bli);
  bg.fFlags[0] = mShaderRnrMod->GetDebug();
  bind_block(d, B_Render, &br,  sizeof(br));
  bind_block(d, B_Draw,   &bd,  sizeof(bd));
  bind_block(d, B_Scope,  &bs,  sizeof(bs));
  bind_block(d, B_Lights, &bli, sizeof(bli));
  bind_block(d, B_Glass,  &bg,  sizeof(bg));

  // Blend, depth, cull, front face and polygon mode (ps) stay in GL as the mods set them.
  draw_shader(d, prog, mesh);
  ++d.fDraws;
  ++s_counts.fShader;
  return true;
}

// The state of the first shader draw of a render (P_ShaderStatePerRender), or of the first after the path was
// entered, compiled in as constants (P_ShaderStateCompiled), serves the draws after it with no GL queries.
bool ShaderRnrMod_GL_Rnr::draw_from_state(GLRnrDriver* rd, Sphere* sphere, ShaderRnrMod::Path_e path)
{
  // P_ShaderStateCompiledBound keeps program, VAO and blocks bound until this mod's PostDraw, so a fixed-function
  // draw in its scope is made with the shader bound; outside a scope, as the driver's default glass, it keeps nothing.
  const bool   compiled = path >= ShaderRnrMod::P_ShaderStateCompiled;
  const bool   keep     = path == ShaderRnrMod::P_ShaderStateCompiledBound &&
                          rd->TopRnrMod(ShaderRnrMod::FID()) == mRnrMod;
  const UInt_t render   = rd->GetRnrCount();
  auto         di       = s_drivers.find(rd);
  const Snapshot *old   = di != s_drivers.end() ? &di->second.fSnap[compiled] : 0;
  const bool   take     = ! old || ! old->fTaken || (compiled ? old->fSerial != mCompiledSerial : old->fRender != render);

  DriverGL &d = take ? driver_gl(rd) : di->second;
  Snapshot &s = d.fSnap[compiled];
  if (take)
  {
    ZGlass* const *bl  = rd->FoldTop(ZGlBlending::GlassInfo());
    ZGlass* const *lm  = rd->FoldTop(ZGlLightModel::GlassInfo());
    ZGlass* const *mat = rd->FoldTop(ZGlMaterial::GlassInfo());
    if ( ! bl || ! lm || ! mat || ! has_gl45()) return false;
    const ZGlBlending   &blend = *static_cast<ZGlBlending*>(bl[0]);
    const ZGlLightModel &limo  = *static_cast<ZGlLightModel*>(lm[0]);
    PipelineState ps;
    pipeline_state(blend, limo, ps);
    if (compiled && s.fProgram) glDeleteProgram(s.fProgram);
    s = Snapshot();
    s.fTaken    = true;
    s.fSerial   = mCompiledSerial;
    s.fRender   = render;
    s.fFallback = ps.UnfilledFacesShow() ? F_PolygonMode : fallback_reason(blend);
    scope_block(limo, mat, s.fScope, s_counts.fFrozen);
    lights_block(s.fLights);
    s.fGlass.fFlags[0] = mShaderRnrMod->GetDebug();
    const bool flat = limo.GetShadeModel() == GL_FLAT;
    const bool frag = mShaderRnrMod->GetLighting() == ShaderRnrMod::L_Fragment;
    if (compiled)
    {
      s.fProgram = compiled_program(flat, frag, glsl_constants(s.fScope, s.fLights, s.fGlass));
      ++s_counts.fCompiled;
    }
    else
    {
      s.fProgram = program(flat, frag);
    }
    ++s_counts.fSnapshots;
  }
  const bool new_render = take || s.fRender != render;
  s.fRender = render;
  if (s.fFallback >= 0)
  {
    ++s_counts.fFallback[s.fFallback];
    return false;
  }
  if ( ! s.fProgram) return false;

  const ZTrans mv = rd->mViewAtBegin * rd->ToGCS();
  if (rd->CheckMode()) check_matrices(rd, mv, sphere);
  BlockDraw bd {};
  draw_block(mv, sphere->RefColor(), rd->ColorFader().RefColorFac(), bd);
  if (keep)
  {
    upload_block(d, B_Draw, &bd, sizeof(bd));
    if (new_render)
    {
      BlockRender br {};
      render_block(rd, br);
      upload_block(d, B_Render, &br, sizeof(br));
    }
    draw_kept(d, s.fProgram, sphere_mesh(sphere->GetRadius(), sphere->GetLOD()));
    ++d.fDraws;
    ++s_counts.fStateBound;
    return true;
  }
  bind_block(d, B_Draw, &bd, sizeof(bd));
  if (new_render)
  {
    BlockRender br {};
    render_block(rd, br);
    bind_block(d, B_Render, &br, sizeof(br));
  }
  else
  {
    glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, d.fUBO[B_Render]);
  }
  if ( ! compiled && take)
  {
    bind_block(d, B_Scope,  &s.fScope,  sizeof(s.fScope));
    bind_block(d, B_Lights, &s.fLights, sizeof(s.fLights));
    bind_block(d, B_Glass,  &s.fGlass,  sizeof(s.fGlass));
  }
  else if ( ! compiled)
  {
    for (int b : { B_Scope, B_Lights, B_Glass }) glBindBufferBase(GL_UNIFORM_BUFFER, b, d.fUBO[b]);
  }

  draw_shader(d, s.fProgram, sphere_mesh(sphere->GetRadius(), sphere->GetLOD()));
  ++d.fDraws;
  ++(compiled ? s_counts.fStateCompiled : s_counts.fStatePerRender);
  return true;
}
