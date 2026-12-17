// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "GLShaderNS.h"
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlLightModel.h>
#include <Glasses/ZGlMaterial.h>

#include <TMath.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace gled;

namespace
{
  typedef REveRenderData RD;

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

layout(std140, binding = 0) uniform Render { mat4 uProj; mat4 uView; mat4 uViewNormal; };
layout(std140, binding = 1) uniform Draw   { mat4 uModel; mat4 uNormalMatrix; vec4 uColor; };

// The colour lit or shown: uColor, or the vertex's with VERTEX_COLOUR.
vec4 sColor;

#if TEXTURED
// uTexFlags.x: GL 1's env mode, .y: the texels, as RnrTexture's enums. uTexUV: U and V's scale, then offset.
layout(std140, binding = 5) uniform Texture { ivec4 uTexFlags; vec4 uTexEnvColor; vec4 uTexUV; };
layout(binding = 1) uniform sampler2D uTexColor;
#endif
)glsl";

  // In place of these a program can be built with GlslConstants.
  const char* const s_glsl_state_blocks = R"glsl(// uLmFlags: lighting, two-sided, local viewer, separate specular. uCmFlags: colour material, its faces
// (bit 0 front, 1 back), the colours it tracks (bit 0 ambient, 1 diffuse, 2 specular, 3 emission).
layout(std140, binding = 2) uniform Scope  { vec4 uLmAmbient; ivec4 uLmFlags; ivec4 uCmFlags; Material uMat[2]; };
layout(std140, binding = 3) uniform Lights { ivec4 uNLights; Light uLight[8]; };
// uGlass.x: the debug view.
layout(std140, binding = 4) uniform Glass  { ivec4 uGlass; };

)glsl";

  const char* const s_glsl_lighting = R"glsl(vec4 tracked(int face, int bit, vec4 v)
{
  return uCmFlags.x != 0 && (uCmFlags.y & (1 << face)) != 0 && (uCmFlags.z & bit) != 0 ? sColor : v;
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
  else if (uLmFlags.x == 0 || UNLIT != 0)
  {
    fp = bp = clamp(sColor, 0.0, 1.0);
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
#if STROKE
// The unit patch: t along the segment, the fraction of a turn around it, the angle's cosine and sine.
layout(location = 0) in vec4 aPatch;
// The segment's two StrokePoints.
layout(location = 2) in vec4 aA[4];
layout(location = 6) in vec4 aB[4];
#else
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
#endif
#if VERTEX_COLOUR || INSTANCED
layout(location = 10) in vec4 aCol;
#endif
#if TEXTURED && ! STROKE
layout(location = 11) in vec2 aUV;
#endif
#if TEXTURED
// Not flat under flat shading, as GL interpolates texture coordinates.
layout(location = 4) smooth out vec2 vUV;
#endif

#if PER_FRAGMENT
layout(location = 0) INTERP out vec3 vEyePos;
layout(location = 1) INTERP out vec3 vEyeNrm;
#else
layout(location = 0) INTERP out vec4 vFrontPri;
layout(location = 1) INTERP out vec4 vFrontSec;
layout(location = 2) INTERP out vec4 vBackPri;
layout(location = 3) INTERP out vec4 vBackSec;
#endif

#if INSTANCED
// The draws of the rows of a let-go, one Draw block an instance; a row starts at its base instance.
struct DrawRecord { mat4 model; mat4 nrm; vec4 col; };
layout(std430, binding = 0) readonly buffer Instances { DrawRecord uInstance[]; };
#define DRAW_INDEX      (gl_BaseInstanceARB + gl_InstanceID)
#define DRAW_MODEL      uInstance[DRAW_INDEX].model
#define DRAW_NORMAL     uInstance[DRAW_INDEX].nrm
#define DRAW_COLOR      uInstance[DRAW_INDEX].col
#else
#define DRAW_MODEL      uModel
#define DRAW_NORMAL     uNormalMatrix
#define DRAW_COLOR      uColor
#endif

void emit(vec3 pos, vec3 nrm)
{
  vec4 eye = uView * (DRAW_MODEL * vec4(pos, 1.0));
  vec3 n   = normalize(mat3(uViewNormal) * (mat3(DRAW_NORMAL) * nrm));
  gl_Position = uProj * eye;
#if PER_FRAGMENT
  vEyePos = eye.xyz;
  vEyeNrm = n;
#else
  shade(eye.xyz, n, vFrontPri, vFrontSec, vBackPri, vBackSec);
#endif
}

#if STROKE
// As EvalStroke in RnrBase/Renderable.cxx, which the backends without a shader use.
float width_slope(vec4 tan_s, float d)
{
  return tan(clamp(0.5 * tan_s.w, -MAX_HALF_OPENING, MAX_HALF_OPENING)) * length(tan_s.xyz) * d;
}

vec3 normal_to(vec3 x)
{
  vec3 a = abs(x);
  vec3 e = a.x <= a.y && a.x <= a.z ? vec3(1.0, 0.0, 0.0) : a.y <= a.z ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
  return normalize(e - x * dot(e, x));
}

void main()
{
  sColor = uColor;
  vec3  P = aB[0].xyz - aA[0].xyz;
  float d = length(P);
  // A segment of length zero draws nothing: its vertices go outside the view.
  if (d == 0.0)
  {
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
    return;
  }
  float t  = aPatch.x, t2 = t * t, t3 = t2 * t;
  vec3  Q  = aA[1].xyz * d, R = aB[1].xyz * d - 2.0 * P + Q, C = P - Q - R;
  vec3  p  = aA[0].xyz + Q * t + C * t2 + R * t3;
  vec3  x  = Q + 2.0 * C * t + 3.0 * R * t2;
  float wa = aA[0].w, wb = aB[0].w, sa = width_slope(aA[1], d), sb = width_slope(aB[1], d);
  float Aw = sb - 2.0 * (wb - wa) + sa, Cw = (wb - wa) - sa - Aw;
  float w  = wa + sa * t + Cw * t2 + Aw * t3;
  float dw = sa + 2.0 * Cw * t + 3.0 * Aw * t2;
  float speed = max(length(x), 1e-12);
  if (dot(x, x) < 1e-30) x = mix(aA[1].xyz, aB[1].xyz, t);
  if (dot(x, x) < 1e-30) x = P;
  x = normalize(x);
  vec3 z = mix(aA[2].xyz, aB[2].xyz, t);
  z -= x * dot(z, x);
  z = dot(z, z) < 1e-12 ? normal_to(x) : normalize(z);
  vec3  y  = cross(z, x);
  // The half-widths w sy and w sz along y and z; the normal of that ellipse, tilted by their slopes.
  float sy = mix(aA[3].y, aB[3].y, t), sz = mix(aA[3].z, aB[3].z, t);
  float dsy = aB[3].y - aA[3].y, dsz = aB[3].z - aA[3].z;
  float c  = aPatch.z, s = aPatch.w;
  // Tilted by the slopes per unit of length, their derivatives in t over the axis's.
  float tilt = -(dw * sy * sz + w * (dsy * sz * c * c + sy * dsz * s * s)) / speed;
  vec3  n    = tilt * x + sz * c * y + sy * s * z;
  // A scale of zero makes a ribbon, whose edges have no normal: there the radial direction.
  if (dot(n, n) < 1e-20) n = c * y + s * z;
#if TEXTURED
  // U and V reached at the two points, and V a turn further around, as WSSeed::ring and EvalStroke.
  vUV = vec2(mix(aA[2].w, aB[2].w, t), mix(aA[3].x, aB[3].x, t) + aPatch.y) * uTexUV.xy + uTexUV.zw;
#endif
  emit(p + w * (sy * c * y + sz * s * z), n);
}
#else
void main()
{
#if INSTANCED
  // A mesh without colours leaves the attribute's value, which the driver sets negative: the instance's colour.
  sColor = aCol.a < 0.0 ? DRAW_COLOR : aCol;
#elif VERTEX_COLOUR
  sColor = aCol;
#else
  sColor = DRAW_COLOR;
#endif
#if TEXTURED
  vUV = aUV * uTexUV.xy + uTexUV.zw;
#endif
  emit(aPos, aNrm);
}
#endif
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

#if TEXTURED
layout(location = 4) smooth in vec2 vUV;

// GL 1's texture functions on the primary colour f, by the base format of the texels. A shader samples luminance
// as (L, L, L, 1), luminance and alpha as (L, L, L, A), intensity as (I, I, I, I) and alpha as (0, 0, 0, A).
vec4 tex_env(vec4 f)
{
  vec4 t = texture(uTexColor, vUV);
  int  k = uTexFlags.y;
  bool colour = k != 5, alpha = k == 1 || k == 3 || k == 4 || k == 5;
  vec3 c = f.rgb;
  float a = f.a;
  switch (uTexFlags.x)
  {
    case 0: // Modulate.
      if (colour) c = f.rgb * t.rgb;
      if (alpha)  a = f.a * t.a;
      break;
    case 1: // Decal, of RGB and RGBA only.
      c = mix(f.rgb, t.rgb, k == 1 ? t.a : 1.0);
      break;
    case 2: // Blend.
      if (colour) c = mix(f.rgb, uTexEnvColor.rgb, t.rgb);
      if (k == 4) a = mix(f.a, uTexEnvColor.a, t.a);
      else if (alpha) a = f.a * t.a;
      break;
    default: // Replace.
      if (colour) c = t.rgb;
      if (alpha)  a = t.a;
      break;
  }
  return vec4(c, a);
}
#endif

void main()
{
#if PER_FRAGMENT
  sColor = uColor;
  vec4 fp, fs, bp, bs;
  shade(vEyePos, normalize(vEyeNrm), fp, fs, bp, bs);
#else
  vec4 fp = vFrontPri, fs = vFrontSec, bp = vBackPri, bs = vBackSec;
#endif
  vec4 pri = gl_FrontFacing ? fp : bp;
  vec4 sec = gl_FrontFacing ? fs : bs;
#if TEXTURED
  // The secondary colour is added after the texture, as GL's colour sum.
  pri = tex_env(pri);
#endif
  oColor = vec4(pri.rgb + sec.rgb, pri.a);
}
)glsl";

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
      printf("GLShaderNS %s shader does not compile:\n%s\n", name, log);
      glDeleteShader(s);
      return 0;
    }
    return s;
  }

  void copy4(Float_t* d, const Float_t* s) { for (int i = 0; i < 4; ++i) d[i] = s[i]; }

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

  // Colour p (ambient, diffuse, specular, emission) of face k (front, back) has no value in the stack's
  // lens and colour material does not track it: GL holds the colour of the moment tracking stopped.
  bool frozen(const ZGlMaterial& front, const ZColor& c, int k, int p)
  {
    if ( ! std::isnan(c.r())) return false;
    const bool cm = front.GetModeOp() == ZRnrModBase::O_On;
    return ! (cm && (cm_faces(front.GetModeFace()) & (1 << k)) && (cm_params(front.GetModeColor()) & (1 << p)));
  }
}

//==============================================================================
// The uniform blocks
//==============================================================================

const char* const GLShaderNS::BlockNames[B_N] = { "render", "draw", "scope", "lights", "glass" };
const size_t      GLShaderNS::BlockSizes[B_N] = { sizeof(BlockRender), sizeof(BlockPerDraw), sizeof(BlockScope),
                                                  sizeof(BlockLights), sizeof(BlockGlass) };
static_assert(sizeof(GLShaderNS::BlockRender) == 192 && sizeof(GLShaderNS::BlockPerDraw) == 144 &&
              sizeof(GLShaderNS::BlockScope) == 208 && sizeof(GLShaderNS::BlockLights) == 912 &&
              sizeof(GLShaderNS::BlockGlass) == 16 && sizeof(GLShaderNS::BlockTexture) == 48, "std140 block sizes");

namespace
{
  // The inverse transpose of t's rotation and scale, in a std140 mat4; false when t has no inverse with finite values.
  bool normal_matrix(const ZTrans& t, Float_t* n)
  {
    ZTrans inv(t);
    // Invert throws on a determinant of 0; a tiny one gives values that are not finite.
    try
    {
      inv.Invert();
    }
    catch (Exc_t&)
    {
      return false;
    }
    for (int c = 0; c < 3; ++c)
    {
      for (int r = 0; r < 3; ++r)
      {
        n[4*c + r] = inv.CM(c, r);
        if ( ! std::isfinite(n[4*c + r])) return false;
      }
    }
    return true;
  }
}

void GLShaderNS::RenderBlock(const ZTrans& proj, const ZTrans& view, BlockRender& b)
{
  for (int i = 0; i < 16; ++i)
  {
    b.fProj[i] = proj[i];
    b.fView[i] = view[i];
  }
  normal_matrix(view, b.fViewNormal);
}

void GLShaderNS::RenderBlock(const ZTrans& proj, BlockRender& b)
{
  RenderBlock(proj, ZTrans(), b);
}

void GLShaderNS::TextureBlock(const RnrTexture& t, const Float_t* uv_scale, const Float_t* uv_offset, BlockTexture& b)
{
  b.fFlags[0] = t.fEnv;
  b.fFlags[1] = t.fTexels;
  b.fFlags[2] = b.fFlags[3] = 0;
  // GL clamps the env colour.
  for (int i = 0; i < 4; ++i) b.fEnvColor[i] = std::min(std::max(t.fEnvColor[i], 0.0f), 1.0f);
  b.fUV[0] = uv_scale[0];
  b.fUV[1] = uv_scale[1];
  b.fUV[2] = uv_offset[0];
  b.fUV[3] = uv_offset[1];
}

bool GLShaderNS::PerDrawBlock(const ZTrans& model, const ZColor& col, const ZColor& fac, BlockPerDraw& b)
{
  if ( ! normal_matrix(model, b.fNormal)) return false;
  for (int i = 0; i < 16; ++i) b.fModel[i] = model[i];
  b.fColor[0] = col.r() * fac.r();
  b.fColor[1] = col.g() * fac.g();
  b.fColor[2] = col.b() * fac.b();
  b.fColor[3] = col.a() * fac.a();
  return true;
}

// A colour colour material tracks goes in as zero, the shader takes the colour of the draw.
void GLShaderNS::ScopeBlock(const ZGlLightModel& l, ZGlass* const* mat, BlockScope& b, ULong64_t& n_frozen)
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
      else if (frozen(front, cols[p], k, p))
      {
        glGetMaterialfv(k ? GL_BACK : GL_FRONT, params[p], out[p]);
        ++n_frozen;
      }
    }
    b.fMat[k].fShin[0] = m.GetShininess();
  }
}

bool GLShaderNS::HasFrozenColour(ZGlass* const* mat)
{
  const ZGlMaterial &front = *static_cast<ZGlMaterial*>(mat[0]);
  for (int k = 0; k < 2; ++k)
  {
    const ZGlMaterial &m = *static_cast<ZGlMaterial*>(mat[k]);
    const ZColor cols[4] = { m.GetAmbient(), m.GetDiffuse(), m.GetSpecular(), m.GetEmission() };
    for (int p = 0; p < 4; ++p)
      if (frozen(front, cols[p], k, p)) return true;
  }
  return false;
}

void GLShaderNS::TrackedColours(ZGlass* const* mat, UChar_t* tracked)
{
  const ZGlMaterial &front = *static_cast<ZGlMaterial*>(mat[0]);
  const bool         cm    = front.GetModeOp() == ZRnrModBase::O_On;
  for (int k = 0; k < 2; ++k)
    tracked[k] = cm && (cm_faces(front.GetModeFace()) & (1 << k)) ? cm_params(front.GetModeColor()) : 0;
}

void GLShaderNS::LightsBlock(const std::vector<RnrLamp>& lamps, BlockLights& b)
{
  const int n = std::min<int>(lamps.size(), 8);
  for (int i = 0; i < n; ++i)
  {
    const RnrLamp &l = lamps[i];
    Std140Light   &x = b.fLight[i];
    copy4(x.fPos, l.fPosEye);
    copy4(x.fAmb, l.fAmbient);
    copy4(x.fDif, l.fDiffuse);
    copy4(x.fSpe, l.fSpecular);
    for (int j = 0; j < 3; ++j) x.fAtten[j] = l.fAtten[j];
    x.fAtten[3] = l.fSpotExp;
    x.fFlags[0] = l.fSpotCutOff != 180;
    if (x.fFlags[0])
    {
      const Float_t *dir = l.fSpotDirEye;
      const Double_t len = std::sqrt(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
      for (int j = 0; j < 3; ++j) x.fSpot[j] = dir[j] / len;
      x.fSpot[3] = std::cos(l.fSpotCutOff * TMath::DegToRad());
    }
  }
  b.fN[0] = n;
}

// As GLRnrDriver::pop_to_base reads them; this also takes the pupil's default light, which no lamp turned on.
void GLShaderNS::ReadLamps(std::vector<RnrLamp>& lamps, const ZTrans* view, UInt_t candidates)
{
  lamps.clear();
  ZTrans inv;
  if (view)
  {
    inv = *view;
    inv.Invert();
  }
  for (int l = 0; l < 8; ++l)
  {
    const GLenum L = GL_LIGHT0 + l;
    if ( ! (candidates & (1u << l)) || ! glIsEnabled(L)) continue;
    RnrLamp &x = lamps.emplace_back();
    glGetLightfv(L, GL_POSITION, x.fPosEye);
    glGetLightfv(L, GL_AMBIENT,  x.fAmbient);
    glGetLightfv(L, GL_DIFFUSE,  x.fDiffuse);
    glGetLightfv(L, GL_SPECULAR, x.fSpecular);
    glGetLightfv(L, GL_SPOT_DIRECTION, x.fSpotDirEye);
    glGetLightfv(L, GL_SPOT_CUTOFF,    &x.fSpotCutOff);
    glGetLightfv(L, GL_SPOT_EXPONENT,  &x.fSpotExp);
    glGetLightfv(L, GL_CONSTANT_ATTENUATION,  &x.fAtten[0]);
    glGetLightfv(L, GL_LINEAR_ATTENUATION,    &x.fAtten[1]);
    glGetLightfv(L, GL_QUADRATIC_ATTENUATION, &x.fAtten[2]);
    for (int i = 0; i < 4; ++i)
      x.fPos[i] = view ? inv.CM(i,0)*x.fPosEye[0] + inv.CM(i,1)*x.fPosEye[1] + inv.CM(i,2)*x.fPosEye[2] +
                         inv.CM(i,3)*x.fPosEye[3] : 0;
    for (int i = 0; i < 3; ++i)
      x.fSpotDir[i] = view ? inv.CM(i,0)*x.fSpotDirEye[0] + inv.CM(i,1)*x.fSpotDirEye[1] +
                             inv.CM(i,2)*x.fSpotDirEye[2] : 0;
  }
}

//==============================================================================
// What the shader does not do
//==============================================================================

const char* const GLShaderNS::FallbackNames[F_N] = { "polygon-mode", "clip-plane", "texture", "program", "fog" };

bool GLShaderNS::PipelineState::UnfilledFacesShow(bool open) const
{
  const bool front  = ! fCull || fCullMode == GL_BACK;
  const bool back   = ! fCull || fCullMode == GL_FRONT;
  const bool hidden = ! open && front && fDepthTest && fDepthWrite &&
                      (fDepthFunc == GL_LESS || fDepthFunc == GL_LEQUAL);
  return (front && fFrontMode != GL_FILL) || (back && ! hidden && fBackMode != GL_FILL);
}

void GLShaderNS::GetPipelineState(const ZGlBlending& b, const ZGlLightModel& l, PipelineState& p)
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
  // The mods set neither the depth clamp nor the line stipple; a draw's own state can set both.
  p.fDepthClamp     = false;
  p.fStippleFactor  = 0;
  p.fStipplePattern = 0xffff;
}

int GLShaderNS::GLFallbackReason(bool clip_planes, bool* tex_2d)
{
  int   reason = -1;
  GLint prog;
  glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
  for (int i = 0; i < 8 && reason < 0 && clip_planes; ++i)
    if (glIsEnabled(GL_CLIP_PLANE0 + i)) reason = F_ClipPlane;
  if (reason < 0)
  {
    const bool on_2d = glIsEnabled(GL_TEXTURE_2D);
    if (tex_2d) *tex_2d = on_2d;
    if (glIsEnabled(GL_TEXTURE_1D) || (on_2d && ! tex_2d) || glIsEnabled(GL_TEXTURE_3D) ||
        glIsEnabled(GL_TEXTURE_CUBE_MAP))
      reason = F_Texture;
  }
  if (reason < 0 && prog != 0) reason = F_Program;
  return reason;
}

int GLShaderNS::FallbackReason(const ZGlBlending& blend)
{
  const int reason = GLFallbackReason();
  return reason < 0 && blend.GetFogOp() == ZRnrModBase::O_On ? F_Fog : reason;
}

bool GLShaderNS::HasGL45(const char* who)
{
  if (GLEW_VERSION_4_5) return true;
  static bool s_warned = false;
  if ( ! s_warned) printf("%s needs GL 4.5, the context has %s.\n", who, glGetString(GL_VERSION));
  s_warned = true;
  return false;
}

//==============================================================================
// Programs
//==============================================================================

GLuint GLShaderNS::BuildProgram(bool flat, bool per_fragment, const std::string& state, Renderable::Kind_e kind,
                                bool vertex_colour, bool unlit, bool instanced, bool textured)
{
  const bool        inst   = instanced && kind != Renderable::K_Stroke;
  const std::string common = std::string("#version 450 core\n") +
                             (inst ? "#extension GL_ARB_shader_draw_parameters : require\n" : "") +
                             "#define FLAT " + (flat ? "1" : "0") +
                             "\n#define PER_FRAGMENT " + (per_fragment ? "1" : "0") +
                             "\n#define STROKE " + (kind == Renderable::K_Stroke ? "1" : "0") +
                             "\n#define VERTEX_COLOUR " + (vertex_colour && ! per_fragment ? "1" : "0") +
                             "\n#define UNLIT " + (unlit ? "1" : "0") +
                             "\n#define INSTANCED " + (inst ? "1" : "0") +
                             "\n#define TEXTURED " + (textured && ! per_fragment ? "1" : "0") +
                             GForm("\n#define MAX_HALF_OPENING %.9g\n", StrokePoint::sMaxHalfOpening) + s_glsl_types +
                             (state.empty() ? std::string(s_glsl_state_blocks) : state) + s_glsl_lighting;
  GLuint vs = compile_stage(GL_VERTEX_SHADER,   common + s_glsl_vertex,   "vertex");
  GLuint fs = compile_stage(GL_FRAGMENT_SHADER, common + s_glsl_fragment, "fragment");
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
      printf("GLShaderNS program does not link:\n%s\n", log);
      glDeleteProgram(p);
      p = 0;
    }
  }
  if (vs) glDeleteShader(vs);
  if (fs) glDeleteShader(fs);
  return p;
}

std::string GLShaderNS::GlslConstants(const BlockScope& s, const BlockLights& l, const BlockGlass& g)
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

//==============================================================================
// Meshes in GL buffers
//==============================================================================

const GLShaderNS::GLEntry* GLShaderNS::GLMesh::Find(const char* tag) const
{
  for (const GLEntry &e : fEntries)
    if (e.fTag == tag) return &e;
  return 0;
}

const GLShaderNS::GLEntry* GLShaderNS::GLMesh::Index() const
{
  for (const GLEntry &e : fEntries)
    if (e.fRole == RD::ERole::kIndex) return &e;
  return 0;
}

const GLShaderNS::GLEntry* GLShaderNS::GLMesh::Instances() const
{
  for (const GLEntry &e : fEntries)
    if (e.fRole == RD::ERole::kInstance) return &e;
  return 0;
}

namespace
{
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

  GLenum gl_prim(RD::EPrim p)
  {
    switch (p)
    {
      case RD::EPrim::kPoints:    return GL_POINTS;
      case RD::EPrim::kLines:     return GL_LINES;
      case RD::EPrim::kLineStrip: return GL_LINE_STRIP;
      case RD::EPrim::kLineLoop:  return GL_LINE_LOOP;
      default:                    return GL_TRIANGLES;
    }
  }
}

// Through GL_ARRAY_BUFFER also the index entry, as GL_ELEMENT_ARRAY_BUFFER belongs to the bound vertex array.
GLShaderNS::GLMesh GLShaderNS::Upload(const REveRenderData& rd)
{
  GLMesh g;
  for (const RD::Entry &e : rd.RefEntries())
  {
    if (e.GetRole() == RD::ERole::kData) continue;
    GLEntry x { e.Tag(), e.GetRole(), gl_type(e.GetType()), e.GetItemSize(), (GLsizei) e.NElements(), 0,
                gl_prim(e.GetPrim()) };
    glGenBuffers(1, &x.fBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, x.fBuffer);
    glBufferData(GL_ARRAY_BUFFER, e.Bytes(), e.RawData(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    g.fEntries.push_back(x);
  }
  return g;
}

void GLShaderNS::Delete(GLMesh& m)
{
  for (GLEntry &e : m.fEntries) glDeleteBuffers(1, &e.fBuffer);
  m.fEntries.clear();
}

GLint GLShaderNS::AttribLocation(const std::string& tag)
{
  return tag == "pos" || tag == "patch" ? 0 : tag == "nrm" ? 1 : tag == "col" ? 10 : tag == "uv" ? 11 : -1;
}

//==============================================================================
// Strokes
//==============================================================================

void GLShaderNS::MakeStrokePatch(REveRenderData& rd, Int_t along, Int_t around)
{
  RD::Entry &patch = rd.NewEntry("patch", RD::EType::kF32, 4).Role(RD::ERole::kVertex);
  RD::Entry &idx   = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
  for (Int_t i = 0; i <= along; ++i)
  {
    for (Int_t j = 0; j <= around; ++j)
    {
      const Double_t phi = -TMath::TwoPi() * j / around;
      patch.Push((Float_t) ((Double_t) i / along), (Float_t) ((Double_t) j / around),
                 (Float_t) std::cos(phi), (Float_t) std::sin(phi));
    }
  }
  // A quad of rings i and i + 1 as GL splits it in a quad strip: both triangles end on its last vertex.
  for (UInt_t i = 0; i < (UInt_t) along; ++i)
  {
    const UInt_t r0 = i * (around + 1), r1 = r0 + around + 1;
    for (UInt_t j = 0; j < (UInt_t) around; ++j)
    {
      idx.Push(r0 + j + 1, r0 + j, r1 + j + 1);
      idx.Push(r0 + j, r1 + j, r1 + j + 1);
    }
  }
}

void GLShaderNS::StrokeFormat(GLuint vao)
{
  for (GLuint k = 0; k < 8; ++k)
  {
    glVertexArrayAttribFormat(vao, 2 + k, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(Float_t) * (k % 4));
    glVertexArrayAttribBinding(vao, 2 + k, k < 4 ? 2 : 3);
  }
  glVertexArrayBindingDivisor(vao, 2, 1);
  glVertexArrayBindingDivisor(vao, 3, 1);
}

void GLShaderNS::BindStrokePoints(GLuint vao, GLuint buffer)
{
  glVertexArrayVertexBuffer(vao, 2, buffer, 0, sizeof(StrokePoint));
  glVertexArrayVertexBuffer(vao, 3, buffer, sizeof(StrokePoint), sizeof(StrokePoint));
}
