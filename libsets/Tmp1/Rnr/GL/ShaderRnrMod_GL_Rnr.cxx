// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "ShaderRnrMod_GL_Rnr.h"
#include <Rnr/GL/GLShaderNS.h>
#include <Glasses/Sphere.h>
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlColorFader.h>
#include <Glasses/ZGlLightModel.h>
#include <Glasses/ZGlMaterial.h>

#include <GL/glew.h>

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
  using namespace GLShaderNS;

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
  // Render data in GL buffers
  //============================================================================

  // Fixed function takes the vertex entries by tag.
  void draw_fixed(const GLMesh& g)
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
  const GLMesh& sphere_mesh(Float_t radius, Int_t lod)
  {
    static std::map<std::pair<Float_t, Int_t>, GLMesh> s_meshes;
    auto i = s_meshes.find({ radius, lod });
    if (i == s_meshes.end())
    {
      RD rd("sphere");
      MakeSphereMesh(rd, radius, lod, lod);
      i = s_meshes.emplace(std::make_pair(radius, lod), Upload(rd)).first;
    }
    return i->second;
  }

  //============================================================================
  // The state of a draw
  //============================================================================

  // The enabled lights as GL holds them, in eye coordinates, read at every draw.
  void lights_block(BlockLights& b)
  {
    static std::vector<RnrLamp> s_lamps;
    ReadLamps(s_lamps, 0);
    LightsBlock(s_lamps, b);
  }

  //============================================================================
  // Programs, shared by the pupils' contexts; VAOs and uniform buffers, per driver
  //============================================================================

  // Variants by shade model and by where lighting is evaluated; 0 when one does not build.
  GLuint program(bool flat, bool per_fragment)
  {
    static GLuint s_programs[4] = {};
    static bool   s_failed[4]   = {};
    const int k = (flat ? 1 : 0) + (per_fragment ? 2 : 0);
    if (s_programs[k] || s_failed[k]) return s_programs[k];
    const GLuint p = BuildProgram(flat, per_fragment);
    s_programs[k] = p;
    s_failed[k]   = p == 0;
    return p;
  }

  GLuint compiled_program(bool flat, bool per_fragment, const std::string& constants)
  {
    return BuildProgram(flat, per_fragment, constants);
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
    const GLMesh        *fKeptMesh = 0;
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
    glGenBuffers(B_N, d.fUBO);
    for (int b = 0; b < B_N; ++b)
    {
      glBindBuffer(GL_UNIFORM_BUFFER, d.fUBO[b]);
      glBufferData(GL_UNIFORM_BUFFER, BlockSizes[b], 0, GL_DYNAMIC_DRAW);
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

  // Leaves program, VAO and buffers unbound.
  void draw_shader(DriverGL& d, GLuint prog, const GLMesh& g)
  {
    glUseProgram(prog);
    glBindVertexArray(d.fVAO);
    for (const GLEntry &e : g.fEntries)
    {
      const GLint loc = AttribLocation(e.fTag);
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
  void draw_kept(DriverGL& d, GLuint prog, const GLMesh& g)
  {
    if ( ! d.fKept)
    {
      glBindBufferBase(GL_UNIFORM_BUFFER, B_Render, d.fUBO[B_Render]);
      glBindBufferBase(GL_UNIFORM_BUFFER, B_PerDraw, d.fUBO[B_PerDraw]);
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
        const GLint loc = AttribLocation(e.fTag);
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
    glBindBufferBase(GL_UNIFORM_BUFFER, B_PerDraw, 0);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    glUseProgram(0);
    di->second.fKept = false;
  }

  // The render's projection: the projection base times the camera's frustum.
  ZTrans projection(GLRnrDriver* rd)
  {
    return rd->GetProjBase() * rd->mCamera.fFrustum.ProjectionMatrix();
  }

  //============================================================================
  // Validation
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
  // Counts, printed at exit in validation
  //============================================================================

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
    for (int f = 0; f < F_N; ++f) printf(" %s %llu", FallbackNames[f], (unsigned long long) s_counts.fFallback[f]);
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
      for (int b = 0; b < B_N; ++b) printf(" %s %llu", BlockNames[b], (unsigned long long) d.fUploads[b]);
      printf("\n");
    }
  }

  // Validation: the model-view and projection a shader draw takes against GL's.
  void check_matrices(GLRnrDriver* rd, const ZTrans& mv, Sphere* sphere)
  {
    ZTrans gl_mv, gl_proj;
    glGetDoublev(GL_MODELVIEW_MATRIX,  gl_mv.Array());
    glGetDoublev(GL_PROJECTION_MATRIX, gl_proj.Array());
    const bool mv_ok = same_matrix(mv, gl_mv), proj_ok = same_matrix(projection(rd), gl_proj);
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

  const bool check = rd->ValidationOn();
  if (check && ! s_print_at_exit)
  {
    s_print_at_exit = true;
    std::atexit(print_counts);
    printf("ShaderRnrMod_GL_Rnr GL_VERSION %s; GLSL %s; renderer %s\n", glGetString(GL_VERSION),
           glGetString(GL_SHADING_LANGUAGE_VERSION), glGetString(GL_RENDERER));
  }
  if (path >= ShaderRnrMod::P_ShaderStatePerRender) return draw_from_state(rd, sphere, path);

  ZGlass* const *bl  = rd->StateTracker().StateTop(ZGlBlending::GlassInfo());
  ZGlass* const *lm  = rd->StateTracker().StateTop(ZGlLightModel::GlassInfo());
  ZGlass* const *mat = rd->StateTracker().StateTop(ZGlMaterial::GlassInfo());
  if ( ! bl || ! lm || ! mat) return false;
  const ZGlBlending   &blend = *static_cast<ZGlBlending*>(bl[0]);
  const ZGlLightModel &limo  = *static_cast<ZGlLightModel*>(lm[0]);

  PipelineState ps;
  GetPipelineState(blend, limo, ps);
  if (ps.UnfilledFacesShow())
  {
    ++s_counts.fFallback[F_PolygonMode];
    return false;
  }

  const GLMesh &mesh = sphere_mesh(sphere->GetRadius(), sphere->GetLOD());
  if (path == ShaderRnrMod::P_FixedFromBuffers)
  {
    draw_fixed(mesh);
    ++s_counts.fBuffers;
    return true;
  }

  if ( ! HasGL45("ShaderRnrMod_GL_Rnr")) return false;

  // What the shader does not do: fixed function draws these.
  const int reason = FallbackReason(blend);
  if (reason >= 0)
  {
    ++s_counts.fFallback[reason];
    return false;
  }

  const bool   flat = limo.GetShadeModel() == GL_FLAT;
  const GLuint prog = program(flat, mShaderRnrMod->GetLighting() == ShaderRnrMod::L_Fragment);
  if ( ! prog) return false;

  const ZTrans mv = rd->mCamera.fView * rd->ToGCS();
  if (check) check_matrices(rd, mv, sphere);

  // The state the draw is made under, by how often it changes.
  DriverGL   &d = driver_gl(rd);
  BlockRender  br {};
  BlockPerDraw bd {};
  BlockScope   bs {};
  BlockLights  bli {};
  BlockGlass   bg {};
  RenderBlock(projection(rd), br);
  // A sphere of radius 0, or under a scale of 0, has no normal matrix.
  if ( ! PerDrawBlock(mv, sphere->RefColor(), rd->ColorFader().RefColorFac(), bd)) return false;
  ScopeBlock(limo, mat, bs, s_counts.fFrozen);
  lights_block(bli);
  bg.fFlags[0] = mShaderRnrMod->GetDebug();
  bind_block(d, B_Render, &br,  sizeof(br));
  bind_block(d, B_PerDraw, &bd, sizeof(bd));
  bind_block(d, B_Scope,   &bs,  sizeof(bs));
  bind_block(d, B_Lights, &bli, sizeof(bli));
  bind_block(d, B_Glass,   &bg,  sizeof(bg));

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
    ZGlass* const *bl  = rd->StateTracker().StateTop(ZGlBlending::GlassInfo());
    ZGlass* const *lm  = rd->StateTracker().StateTop(ZGlLightModel::GlassInfo());
    ZGlass* const *mat = rd->StateTracker().StateTop(ZGlMaterial::GlassInfo());
    if ( ! bl || ! lm || ! mat || ! HasGL45("ShaderRnrMod_GL_Rnr")) return false;
    const ZGlBlending   &blend = *static_cast<ZGlBlending*>(bl[0]);
    const ZGlLightModel &limo  = *static_cast<ZGlLightModel*>(lm[0]);
    PipelineState ps;
    GetPipelineState(blend, limo, ps);
    if (compiled && s.fProgram) glDeleteProgram(s.fProgram);
    s = Snapshot();
    s.fTaken    = true;
    s.fSerial   = mCompiledSerial;
    s.fRender   = render;
    s.fFallback = ps.UnfilledFacesShow() ? F_PolygonMode : FallbackReason(blend);
    ScopeBlock(limo, mat, s.fScope, s_counts.fFrozen);
    lights_block(s.fLights);
    s.fGlass.fFlags[0] = mShaderRnrMod->GetDebug();
    const bool flat = limo.GetShadeModel() == GL_FLAT;
    const bool frag = mShaderRnrMod->GetLighting() == ShaderRnrMod::L_Fragment;
    if (compiled)
    {
      s.fProgram = compiled_program(flat, frag, GlslConstants(s.fScope, s.fLights, s.fGlass));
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

  const ZTrans mv = rd->mCamera.fView * rd->ToGCS();
  if (rd->ValidationOn()) check_matrices(rd, mv, sphere);
  BlockPerDraw bd {};
  if ( ! PerDrawBlock(mv, sphere->RefColor(), rd->ColorFader().RefColorFac(), bd)) return false;
  if (keep)
  {
    upload_block(d, B_PerDraw, &bd, sizeof(bd));
    if (new_render)
    {
      BlockRender br {};
      RenderBlock(projection(rd), br);
      upload_block(d, B_Render, &br, sizeof(br));
    }
    draw_kept(d, s.fProgram, sphere_mesh(sphere->GetRadius(), sphere->GetLOD()));
    ++d.fDraws;
    ++s_counts.fStateBound;
    return true;
  }
  bind_block(d, B_PerDraw, &bd, sizeof(bd));
  if (new_render)
  {
    BlockRender br {};
    RenderBlock(projection(rd), br);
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
