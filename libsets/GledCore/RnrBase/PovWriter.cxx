// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "PovWriter.h"
#include "A_Rnr.h"
#include <Glasses/ZGlass.h>
#include <Glasses/ZGlBlending.h>
#include <Glasses/ZGlLightModel.h>
#include <Glasses/ZGlMaterial.h>

#include <TMD5.h>
#include <TMath.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <unistd.h>

using namespace gled;

namespace fs = std::filesystem;

namespace
{
  typedef REveRenderData RD;

  // The glasses hold these as GL's numbers.
  const Int_t s_gl_front = 0x0404, s_gl_back = 0x0405, s_gl_front_and_back = 0x0408;
  const Int_t s_gl_cw = 0x0900, s_gl_fill = 0x1B02, s_gl_flat = 0x1D00;
  const Int_t s_gl_src_alpha = 0x0302, s_gl_one_minus_src_alpha = 0x0303, s_gl_func_add = 0x8006;
  const Int_t s_gl_less = 0x0201, s_gl_lequal = 0x0203;
  const Int_t s_gl_linear = 0x2601, s_gl_exp = 0x0800;

  const char* const s_invisible = "texture { pigment { rgbt 1 } finish { ambient 0 diffuse 0 specular 0 emission 0 } }";

  Double_t clamp01(Double_t x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

  TString vec(const Double_t* v) { return TString::Format("<%.9g, %.9g, %.9g>", v[0], v[1], v[2]); }
  TString col(const Double_t* c) { return TString::Format("<%.6g, %.6g, %.6g>", c[0], c[1], c[2]); }
  TString col(const Float_t* c)  { return TString::Format("<%.6g, %.6g, %.6g>", c[0], c[1], c[2]); }
  TString col(const ZColor& c)   { return col(c()); }

  void normalize(Double_t* v)
  {
    const Double_t l = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    if (l > 0) for (int i = 0; i < 3; ++i) v[i] /= l;
  }

  // GL's attenuation and spot factor of a lamp at a point.
  Double_t gl_att(const RnrLamp& l, const Double_t* p)
  {
    Double_t att = 1, vp[3];
    if (l.fPos[3] != 0)
    {
      Double_t dist = 0;
      for (int i = 0; i < 3; ++i) { vp[i] = l.fPos[i] / l.fPos[3] - p[i]; dist += vp[i] * vp[i]; }
      dist = std::sqrt(dist);
      normalize(vp);
      att = 1 / (l.fAtten[0] + l.fAtten[1] * dist + l.fAtten[2] * dist * dist);
    }
    else
    {
      for (int i = 0; i < 3; ++i) vp[i] = l.fPos[i];
      normalize(vp);
    }
    if (l.fSpotCutOff != 180)
    {
      Double_t d[3] = { l.fSpotDir[0], l.fSpotDir[1], l.fSpotDir[2] };
      normalize(d);
      const Double_t sd = -(vp[0]*d[0] + vp[1]*d[1] + vp[2]*d[2]);
      att *= sd > std::cos(l.fSpotCutOff * TMath::DegToRad()) ? std::pow(sd, (Double_t) l.fSpotExp) : 0;
    }
    return att;
  }

  Double_t mean3(const Float_t* c) { return (c[0] + c[1] + c[2]) / 3; }

  // In the names of the mesh files, so that a file an older writer wrote is not taken.
  const char* const s_mesh_format = "_v3";

  // For a comment: control characters, newlines among them, as spaces.
  TString one_line(const TString& s)
  {
    TString o(s);
    for (Ssiz_t i = 0; i < o.Length(); ++i)
      if ((UChar_t) o[i] < 0x20) o[i] = ' ';
    return o;
  }

  // GL keeps where a x + b y + c z + d >= 0 for each plane; POV-Ray keeps what is inside, opposite the plane's normal.
  TString clipped_by(const std::vector<std::array<Double_t, 4>>& planes)
  {
    if (planes.empty()) return "";
    TString b;
    for (const std::array<Double_t, 4> &c : planes)
    {
      const Double_t n = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
      const Double_t nrm[3] = { -c[0] / n, -c[1] / n, -c[2] / n };
      b += TString::Format(" plane { %s, %.9g }", vec(nrm).Data(), c[3] / n);
    }
    return planes.size() > 1 ? "    clipped_by { intersection {" + b + " } }\n" : "    clipped_by {" + b + " }\n";
  }

  // A texture layer of the fog's colour over an object's, its transmit GL's fog factor of a point's distance from the
  // eye's xy plane by the view v.
  TString fog_layer(const ZGlBlending& b, const HTransD& v)
  {
    const TString c = TString::Format("abs(%.9g*x + %.9g*y + %.9g*z + %.9g)", v.CM(2,0), v.CM(2,1), v.CM(2,2),
                                      v.CM(2,3));
    TString f;
    if (b.GetFogMode() == s_gl_linear)
    {
      const Double_t s = b.GetFogEnd() != b.GetFogBeg() ? 1.0 / (b.GetFogEnd() - b.GetFogBeg()) : 1;
      f = TString::Format("(%.9g - %s) * %.9g", b.GetFogEnd(), c.Data(), s);
    }
    else if (b.GetFogMode() == s_gl_exp)
    {
      f = TString::Format("exp(-%.9g * %s)", b.GetFogDensity(), c.Data());
    }
    else
    {
      f = TString::Format("exp(-pow(%.9g * %s, 2))", b.GetFogDensity(), c.Data());
    }
    const ZColor &k = b.GetFogColor();
    return TString::Format(" texture { pigment { function { min(max(%s, 0), 1) } color_map { [0 rgbt <%.6g, %.6g, "
                           "%.6g, 0>] [1 rgbt <%.6g, %.6g, %.6g, 1>] } } finish { ambient 0 diffuse 0 specular 0 "
                           "emission 1 } }", f.Data(), k.r(), k.g(), k.b(), k.r(), k.g(), k.b());
  }

  bool clips(const std::vector<std::array<Double_t, 4>>& planes, const Double_t* p)
  {
    for (const std::array<Double_t, 4> &c : planes)
      if (c[0] * p[0] + c[1] * p[1] + c[2] * p[2] + c[3] < 0) return true;
    return false;
  }

  // POV-Ray's matrix, a row vector times it: its rows are GL's columns, the translation last. False when POV-Ray,
  // which refuses the whole scene for one matrix it cannot invert, could find it singular as written.
  bool pov_matrix(const HTransD& t, TString& m)
  {
    m = TString::Format("%.9g, %.9g, %.9g,  %.9g, %.9g, %.9g,  %.9g, %.9g, %.9g,  %.9g, %.9g, %.9g",
                        t.CM(0,0), t.CM(1,0), t.CM(2,0), t.CM(0,1), t.CM(1,1), t.CM(2,1), t.CM(0,2), t.CM(1,2),
                        t.CM(2,2), t.CM(0,3), t.CM(1,3), t.CM(2,3));
    Double_t a[12], big = 0;
    if (std::sscanf(m.Data(), "%lf, %lf, %lf, %lf, %lf, %lf, %lf, %lf, %lf, %lf, %lf, %lf", a, a + 1, a + 2, a + 3,
                    a + 4, a + 5, a + 6, a + 7, a + 8, a + 9, a + 10, a + 11) != 12) return false;
    for (int i = 0; i < 9; ++i) big = std::max(big, std::abs(a[i]));
    const Double_t det = a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) +
                         a[2] * (a[3] * a[7] - a[4] * a[6]);
    return std::abs(det) > 1e-12 * big * big * big;
  }
}

//==============================================================================

void PovWriter::SetFile(const TString& file)
{
  std::lock_guard<std::mutex> lock(mFileMutex);
  mNextFile = file;
}

void PovWriter::BeginRender(const RnrView& view)
{
  {
    std::lock_guard<std::mutex> lock(mFileMutex);
    mFile = mNextFile;
  }
  mDir = fs::path(mFile.Data()).parent_path().string();
  if (mDir.IsNull()) mDir = ".";
  mView = view;
  mRenderStates.clear();
  mObjects.clear();
  mSky = Sky();
  mIncludes.clear();
  mChecked.clear();
  mSkipped.clear();
  mUnderPushedCamera = 0;
  bWriteFailed = false;
  bInRender    = ! mFile.IsNull();
}

void PovWriter::ReceiveRenderable(const Renderable& rable, const RnrRenderState& st)
{
  if ( ! bInRender) return;
  ZGlass *lens = rable.fRnr ? rable.fRnr->fImg->fLens : 0;
  TString who  = lens ? one_line(TString::Format("%s %s", lens->VGlassInfo()->fName.Data(), lens->Identify().Data()))
                      : TString("an unknown lens");
  // The picture is of the scene: what is drawn in window pixels is left out.
  if (rable.InPixels())
  {
    mSkipped.push_back(who + ": drawn in window pixels");
    return;
  }
  // POV-Ray has the render's camera only.
  if (rable.fCameraIndex != 0)
  {
    ++mUnderPushedCamera;
    return;
  }
  if (rable.fPlace == Renderable::P_Sky)
  {
    if (mSky.bOn)
    {
      mSkipped.push_back(who + ": a second sky");
      return;
    }
    mSky.bOn    = true;
    mSky.fRot   = rable.fGlobal;
    mSky.fColor = rable.fColor;
    mSky.fWho   = who;
    const RnrTexture *tex = rable.fTex[Renderable::TR_Color];
    if (tex && tex->fName)
    {
      mSky.fImage = image_file(*tex, true);
      mSky.fEnv   = tex->fEnv;
    }
    return;
  }
  if (rable.fText)
  {
    // Each glyph is POV-Ray's text of one character, scaled to the layout's em and placed at Gled's pen. POV-Ray puts
    // the outline's left at the text's origin, so the text moves from the pen by that left.
    const RnrText &t = *rable.fText;
    if (t.fGlyphs.empty() || t.fFontFile.IsNull() || t.fEm <= 0)
    {
      mSkipped.push_back(who + ": text without glyphs or a font file");
      return;
    }
    // An OpenType file of CFF outlines begins with "OTTO".
    auto tt = mTrueType.find(t.fFontFile);
    if (tt == mTrueType.end())
    {
      char tag[4] = {};
      FILE *fp = fopen(t.fFontFile, "rb");
      const bool read = fp && fread(tag, 1, 4, fp) == 4;
      if (fp) fclose(fp);
      tt = mTrueType.emplace(t.fFontFile, read && memcmp(tag, "OTTO", 4) != 0).first;
    }
    if ( ! tt->second)
    {
      mSkipped.push_back(who + ": text of a font of CFF outlines, which POV-Ray does not read");
      return;
    }
    RenderState &L = rs(rable, st);
    Object o;
    for (const RnrText::Glyph &g : t.fGlyphs)
      o.fMesh += TString::Format(" text { ttf \"%s\" \"\\u%04X\" 0.001, 0 scale %.9g translate <%.9g, %.9g, %.9g> }",
                                 t.fFontFile.Data(), g.fChar, t.fEm, g.fX + g.fLeft, g.fY, g.fZ);
    o.fMesh    = t.fGlyphs.size() > 1 ? "union {" + o.fMesh + " }" : o.fMesh.Strip(TString::kLeading);
    o.fGlobal  = rable.fGlobal;
    o.fColor   = rable.fColor;
    o.fWho     = who;
    o.bUnlit   = rable.bUnlit;
    o.bColours = false;
    L.fNotes.insert("text as POV-Ray's glyphs of the font file, filled where GL draws distance fields");
    L.fObjects.push_back(mObjects.size());
    mObjects.push_back(o);
    return;
  }
  if (rable.fKind == Renderable::K_LitTriangles && rable.fMesh && ! rable.fMesh->Find("idx"))
  {
    const RD::Entry *pos = rable.fMesh->Find("pos");
    if (pos && pos->GetPrim() == RD::EPrim::kPoints)
    {
      if (pos->GetType() != RD::EType::kF32 || pos->GetItemSize() != 3 || rable.fPointSize <= 0)
      {
        mSkipped.push_back(who + ": points without pos as 3 floats, or of no size");
        return;
      }
      RenderState &L = rs(rable, st);
      Object o;
      o.fGlobal    = rable.fGlobal;
      o.fColor     = rable.fColor;
      o.fWho       = who;
      o.bUnlit     = true;
      o.bColours   = false;
      o.fPointSize = rable.fPointSize;
      const Float_t *x = reinterpret_cast<const Float_t*>(pos->RawData());
      const HTransD &t = rable.fGlobal;
      o.fPoints.resize(3 * pos->Count());
      for (size_t i = 0; i < pos->Count(); ++i)
        for (int j = 0; j < 3; ++j)
          o.fPoints[3*i + j] = t.CM(j,0) * x[3*i] + t.CM(j,1) * x[3*i + 1] + t.CM(j,2) * x[3*i + 2] + t.CM(j,3);
      L.fNotes.insert("points as spheres, GL draws them as squares unless smoothed");
      L.fObjects.push_back(mObjects.size());
      mObjects.push_back(o);
      return;
    }
  }
  if (rable.fKind == Renderable::K_LitTriangles && rable.fMesh && receive_lines(rable, st, who)) return;
  const bool      known = rable.fKind == Renderable::K_LitTriangles || rable.fKind == Renderable::K_Stroke;
  const MeshFile *m     = known && rable.fMesh ? &mesh_file(rable) : 0;
  if ( ! m || m->fHash.IsNull())
  {
    mSkipped.push_back(who + (m ? ": " + m->fComment : TString(": neither lit triangles nor a stroke")));
    return;
  }
  RenderState &L = rs(rable, st);
  const bool flat = rable.fShade == Renderable::S_RenderState ? L.bFlat : rable.fShade == Renderable::S_Flat;
  Object o;
  o.fMesh    = include_mesh(*m, m->fStroke ? *m->fStroke : *rable.fMesh, flat);
  if (o.fMesh.IsNull())
  {
    mSkipped.push_back(who + ": its mesh file could not be written");
    return;
  }
  o.fGlobal  = rable.fGlobal;
  o.fColor   = rable.fColor;
  o.fWho     = who;
  o.bUnlit   = rable.bUnlit;
  o.bColours = m->bColours;
  const RnrTexture *tex = rable.fTex[Renderable::TR_Color];
  if (tex && tex->fName)
  {
    if (m->bUV)
    {
      // Without blending GL shows the texels opaque, but for DECAL, and POV-Ray takes an image's alpha as transmit.
      o.fImage  = image_file(*tex, ! L.bBlend && tex->fEnv != RnrTexture::E_Decal);
      o.fEnv    = tex->fEnv;
      o.fTexels = tex->fTexels;
      o.fUV[0]  = rable.fUVScale[0];
      o.fUV[1]  = rable.fUVScale[1];
      o.fUV[2]  = rable.fUVOffset[0];
      o.fUV[3]  = rable.fUVOffset[1];
      if (o.fImage.IsNull()) L.fNotes.insert("a texture whose image could not be written, left out");
    }
    else
    {
      L.fNotes.insert("a texture on a mesh without uv, left out");
    }
  }
  L.fObjects.push_back(mObjects.size());
  mObjects.push_back(o);
}

const TString& PovWriter::image_file(const RnrTexture& t, bool opaque)
{
  // Written again for a scene in another directory, as the meshes are. The name is the MD5 of the file's own bytes. A
  // texture whose texels are on the CPU is written again for each version of them.
  TString &name = mImages[{ &t, t.Version() ? t.Version() : t.fStamp, opaque }];
  std::error_code ec;
  if ( ! name.IsNull() && fs::exists((mDir + "/" + name).Data(), ec)) return name;
  name = "";
  fs::create_directories((mDir + "/meshes").Data(), ec);
  const TString tmp = mDir + TString::Format("/meshes/image.%d.tmp.tga", (int) getpid());
  std::unique_ptr<TMD5> md5(t.WriteImage(tmp, opaque) ? TMD5::FileChecksum(tmp) : 0);
  if ( ! md5)
  {
    printf("PovWriter can not write the image of texture %u to '%s'.\n", t.fName, tmp.Data());
    fs::remove(tmp.Data(), ec);
    bWriteFailed = true;
    return name;
  }
  const TString file = TString("meshes/") + md5->AsString() + ".tga", path = mDir + "/" + file;
  if (fs::exists(path.Data(), ec))
  {
    fs::remove(tmp.Data(), ec);
  }
  else
  {
    fs::rename(tmp.Data(), path.Data(), ec);
    if (ec)
    {
      printf("PovWriter can not write '%s'.\n", path.Data());
      fs::remove(tmp.Data(), ec);
      bWriteFailed = true;
      return name;
    }
  }
  name = file;
  return name;
}

void PovWriter::EndRender()
{
  if ( ! bInRender) return;
  bInRender = false;
  const bool ok = write_scene(mFile);
  if (ok && ! bWriteFailed) ++mFramesWritten;
  else if (ok) printf("PovWriter wrote '%s' without a mesh or image it could not write; the frame is not counted.\n",
                      mFile.Data());
  mRenderStates.clear();
  mObjects.clear();
}

//==============================================================================
// The values of a render state, in POV-Ray's terms
//==============================================================================

PovWriter::RenderState& PovWriter::rs(const Renderable& rable, const RnrRenderState& st)
{
  // A draw with its own state gets a render state of its own: its base render state with that state applied.
  const Int_t own = rable.fCull | rable.fBlend << 2 | rable.fDepthWrite << 4 | (rable.bFilled ? 1 : 0) << 6;
  if (own == 0) return base_render_state(rable.fRenderState, st);
  auto li = mRenderStates.find({ rable.fRenderState, own });
  if (li != mRenderStates.end()) return li->second;
  RenderState &L = mRenderStates[{ rable.fRenderState, own }];
  L = base_render_state(rable.fRenderState, st);
  L.fObjects.clear();
  if (rable.fCull != Renderable::C_RenderState)
  {
    L.bShow[0] = rable.fCull != Renderable::C_Front;
    L.bShow[1] = rable.fCull != Renderable::C_Back;
  }
  if (rable.fBlend != Renderable::B_RenderState) L.bBlend = rable.fBlend != Renderable::B_Off;
  if (rable.bFilled)
  {
    L.fNotes.erase("front faces drawn filled, GL draws them as lines or points");
    L.fNotes.erase("back faces drawn filled, GL draws them as lines or points");
  }
  return L;
}

PovWriter::RenderState& PovWriter::base_render_state(Int_t id, const RnrRenderState& st)
{
  auto li = mRenderStates.find({ id, 0 });
  if (li != mRenderStates.end()) return li->second;
  RenderState &L = mRenderStates[{ id, 0 }];

  ZGlass* const *lm  = st.Lenses(ZGlLightModel::GlassInfo());
  ZGlass* const *mat = st.Lenses(ZGlMaterial::GlassInfo());
  ZGlass* const *bl  = st.Lenses(ZGlBlending::GlassInfo());
  L.bLit = L.bTwoSide = L.bFlat = L.bBlend = L.bCW = false;
  L.bShow[0] = L.bShow[1] = true;
  L.fLamps = st.fLamps;
  for (const std::array<Double_t, 4> &c : st.fClipPlanes)
    if (c[0] != 0 || c[1] != 0 || c[2] != 0) L.fClipPlanes.push_back(c);

  if (lm)
  {
    const ZGlLightModel &x = *static_cast<ZGlLightModel*>(lm[0]);
    L.bLit       = x.GetLightModelOp() == ZRnrModBase::O_On;
    L.bTwoSide   = x.GetLiMoTwoSide();
    L.bFlat      = x.GetShadeModel() == s_gl_flat;
    L.bCW        = x.GetFrontFace() == s_gl_cw;
    L.fLmAmbient = x.GetLiMoAmbient();
    if (x.GetFaceCullOp() == ZRnrModBase::O_On)
    {
      const Int_t m = x.GetFaceCullMode();
      L.bShow[0] = m != s_gl_front && m != s_gl_front_and_back;
      L.bShow[1] = m != s_gl_back  && m != s_gl_front_and_back;
    }
    if (L.bShow[0] && x.GetFrontMode() != s_gl_fill)
      L.fNotes.insert("front faces drawn filled, GL draws them as lines or points");
    if (x.GetLiMoLocViewer() == false && L.bLit)
      L.fNotes.insert("highlights seen from the eye, GL takes the viewer at infinity");
  }
  else
  {
    L.fNotes.insert("no light model in the render state: drawn unlit");
  }

  if (mat)
  {
    for (int k = 0; k < 2; ++k)
    {
      const ZGlMaterial &x = *static_cast<ZGlMaterial*>(mat[k]);
      Face &f = L.fFace[k];
      f.fAmb = x.GetAmbient(); f.fDif = x.GetDiffuse(); f.fSpe = x.GetSpecular(); f.fEmi = x.GetEmission();
      f.fShin    = x.GetShininess();
      f.fTracked = st.fTracked[k];
    }
  }
  else
  {
    L.bLit = false;
    L.fNotes.insert("no material in the render state: drawn unlit");
  }

  if (bl)
  {
    const ZGlBlending &x = *static_cast<ZGlBlending*>(bl[0]);
    L.bBlend = x.GetBlendOp() == ZRnrModBase::O_On;
    if (L.bBlend && (x.GetBSrcFac() != s_gl_src_alpha || x.GetBDstFac() != s_gl_one_minus_src_alpha ||
                     x.GetBEquation() != s_gl_func_add))
      L.fNotes.insert("blended by alpha, GL blends with other factors");
    if (x.GetFogOp() == ZRnrModBase::O_On && L.bBlend)
      L.fNotes.insert("no fog on blended objects: a layer of fog would make them more opaque");
    else if (x.GetFogOp() == ZRnrModBase::O_On)
      L.fFog = fog_layer(x, mView.fCamera.fView);
    if (x.GetDepthOp() == ZRnrModBase::O_Off ||
        (x.GetDepthFunc() != s_gl_less && x.GetDepthFunc() != s_gl_lequal))
      L.fNotes.insert("depth by distance, GL tests depth otherwise or not at all");
  }
  if (lm && L.bBlend && L.bShow[1] && static_cast<ZGlLightModel*>(lm[0])->GetBackMode() != s_gl_fill)
    L.fNotes.insert("back faces drawn filled, GL draws them as lines or points");
  if (L.bFlat && L.bLit)
    L.fNotes.insert("flat: lit per pixel with the face's normal, GL lights a face at one vertex");
  if (L.bTwoSide == false && L.bLit && (L.bBlend || ! L.bShow[0]) && L.bShow[1])
    L.fNotes.insert("back faces lit from their side, GL lights them with the front's normal");
  return L;
}

//==============================================================================
// Meshes
//==============================================================================

const PovWriter::MeshFile& PovWriter::mesh_file(const Renderable& rable)
{
  // A stroke's triangles depend on its steps too.
  const bool stroke = rable.fKind == Renderable::K_Stroke;
  const auto key    = std::make_tuple(rable.fMesh, stroke ? rable.fAlong : 0, stroke ? rable.fAround : 0);
  auto mi = mMeshes.find(key);
  if (mi != mMeshes.end() && mi->second.fStamp == rable.fMeshStamp) return mi->second;

  MeshFile &m = mMeshes[key];
  m.fStamp   = rable.fMeshStamp;
  m.fHash    = "";
  m.bNormals = m.bColours = m.bUV = false;
  m.fStroke.reset();

  if (stroke)
  {
    const RD::Entry *pts = 0;
    for (const RD::Entry &e : rable.fMesh->RefEntries())
      if (e.GetRole() == RD::ERole::kInstance) { pts = &e; break; }
    if ( ! pts || pts->GetType() != RD::EType::kF32 || pts->GetItemSize() != 16)
    {
      m.fComment = "a stroke without its points as 16 floats";
      return m;
    }
    m.fStroke = std::make_shared<RD>("stroke");
    MakeStrokeMesh(*m.fStroke, reinterpret_cast<const StrokePoint*>(pts->RawData()), pts->Count(),
                   2 * rable.fAlong, 2 * rable.fAround);
  }
  const RD &rd = m.fStroke ? *m.fStroke : *rable.fMesh;
  const RD::Entry *pos = rd.Find("pos"), *nrm = rd.Find("nrm"), *idx = rd.Find("idx");
  if ( ! pos || pos->GetType() != RD::EType::kF32 || pos->GetItemSize() != 3 ||
       ! idx || idx->GetType() != RD::EType::kU32 || idx->GetItemSize() != 3 ||
       idx->GetPrim() != RD::EPrim::kTriangles)
  {
    m.fComment = "a mesh without pos as 3 floats and idx as unsigned triangles";
    return m;
  }
  if (idx->Count() == 0)
  {
    m.fComment = "a mesh without triangles";
    return m;
  }
  m.bNormals = nrm && nrm->GetType() == RD::EType::kF32 && nrm->GetItemSize() == 3 && nrm->Count() == pos->Count();
  const RD::Entry *col = rd.Find("col");
  m.bColours = col && col->GetType() == RD::EType::kU8 && col->GetItemSize() == 4 && col->Count() == pos->Count();
  const RD::Entry *uv = rd.Find("uv");
  m.bUV      = uv && uv->GetType() == RD::EType::kF32 && uv->GetItemSize() == 2 && uv->Count() == pos->Count();

  TMD5 md5;
  auto add = [&](const void* p, size_t n) { md5.Update(static_cast<const UChar_t*>(p), n); };
  add(rd.GetRnrFunc().data(), rd.GetRnrFunc().size());
  for (const RD::Entry &e : rd.RefEntries())
  {
    const Int_t meta[5] = { (Int_t) e.GetType(), (Int_t) e.GetRole(), (Int_t) e.GetPrim(), e.GetItemSize(),
                            (Int_t) e.NElements() };
    add(e.Tag().data(), e.Tag().size() + 1);
    add(meta, sizeof(meta));
    add(e.RawData(), e.Bytes());
  }
  md5.Final();
  m.fHash    = md5.AsString();
  m.fComment = one_line(TString::Format("%s, %zu vertices, %zu triangles", rd.GetRnrFunc().c_str(), pos->Count(),
                                        idx->Count()));
  return m;
}

TString PovWriter::include_mesh(const MeshFile& m, const REveRenderData& rd, bool flat)
{
  // Flat drops the normals, and takes a face's colour from its last vertex.
  const bool    variant = flat && (m.bNormals || m.bColours);
  const TString id      = "M_" + m.fHash + (variant ? "_f" : "");
  const TString name    = "meshes/" + m.fHash + (variant ? "_flat" : "") + s_mesh_format + ".inc";
  auto ci = mChecked.find(name);
  if (ci == mChecked.end())
  {
    const TString   path = mDir + "/" + name;
    std::error_code ec;
    const bool      ok = fs::exists(path.Data(), ec) || write_mesh(path, id, m, rd, m.bNormals && ! flat, flat);
    ci = mChecked.emplace(name, ok).first;
    if ( ! ok) bWriteFailed = true;
  }
  if ( ! ci->second) return "";
  mIncludes[name] = m.fComment + (variant ? (m.bNormals ? ", without normals" : ", flat") : "");
  return m.bColours ? id + "()" : id;
}

bool PovWriter::write_mesh(const TString& path, const TString& id, const MeshFile& m, const REveRenderData& rd,
                           bool normals, bool flat)
{
  std::error_code ec;
  fs::create_directories(fs::path(path.Data()).parent_path(), ec);
  const TString tmp = path + TString::Format(".%d.tmp", (int) getpid());
  FILE *f = fopen(tmp, "w");
  if ( ! f)
  {
    printf("PovWriter can not write '%s'.\n", tmp.Data());
    return false;
  }
  const RD::Entry &pos = *rd.Find("pos"), &idx = *rd.Find("idx");
  const Float_t   *p   = reinterpret_cast<const Float_t*>(pos.RawData());
  const UInt_t    *t   = reinterpret_cast<const UInt_t*>(idx.RawData());
  fprintf(f, "// A mesh of Gled: %s. The file is named by the MD5 of its entries.\n", m.fComment.Data());
  // POV-Ray takes a triangle's outside from its normals, or else from the winding opposite to GL's.
  // It treats a triangle with three equal normals as one without normals.
  if ( ! normals) fprintf(f, "// Without normals: each triangle written in the reverse order, so that GL's front is POV-Ray's outside.\n");
  else fprintf(f, "// A triangle whose normals are equal is written in the reverse order, as POV-Ray takes it as flat.\n");
  if (m.bColours)
  {
    fprintf(f, "// A colour per vertex: the faces' textures come from GledTex(<r, g, b, a>), defined where the mesh is "
               "used; %s.\n", flat ? "a face takes the colour of its last vertex" : "a face blends its vertices' colours");
    fprintf(f, "#macro %s()\nmesh2\n{\n  vertex_vectors\n  {\n    %zu", id.Data(), pos.Count());
  }
  else
  {
    fprintf(f, "#declare %s = mesh2\n{\n  vertex_vectors\n  {\n    %zu", id.Data(), pos.Count());
  }
  for (size_t i = 0; i < pos.Count(); ++i) fprintf(f, ",\n    <%.9g, %.9g, %.9g>", p[3*i], p[3*i + 1], p[3*i + 2]);
  fprintf(f, "\n  }\n");
  if (normals)
  {
    const Float_t *n = reinterpret_cast<const Float_t*>(rd.Find("nrm")->RawData());
    fprintf(f, "  normal_vectors\n  {\n    %zu", pos.Count());
    for (size_t i = 0; i < pos.Count(); ++i) fprintf(f, ",\n    <%.9g, %.9g, %.9g>", n[3*i], n[3*i + 1], n[3*i + 2]);
    fprintf(f, "\n  }\n");
  }
  // One per vertex: the faces' indices index them too.
  if (m.bUV)
  {
    const Float_t *u = reinterpret_cast<const Float_t*>(rd.Find("uv")->RawData());
    fprintf(f, "  uv_vectors\n  {\n    %zu", pos.Count());
    for (size_t i = 0; i < pos.Count(); ++i) fprintf(f, ",\n    <%.9g, %.9g>", u[2*i], u[2*i + 1]);
    fprintf(f, "\n  }\n");
  }
  // Each distinct colour the faces use once: flat, their last vertices'.
  std::vector<Int_t> tex;
  if (m.bColours)
  {
    const UChar_t *c = reinterpret_cast<const UChar_t*>(rd.Find("col")->RawData());
    std::map<UInt_t, Int_t> ids;
    std::vector<UInt_t>     list;
    tex.assign(pos.Count(), -1);
    for (size_t i = 0; i < 3 * idx.Count(); ++i)
    {
      const UInt_t v = t[i];
      if (tex[v] >= 0 || (flat && i % 3 != 2)) continue;
      UInt_t key;
      std::memcpy(&key, c + 4*v, 4);
      auto ki = ids.try_emplace(key, (Int_t) list.size()).first;
      if (ki->second == (Int_t) list.size()) list.push_back(key);
      tex[v] = ki->second;
    }
    fprintf(f, "  texture_list\n  {\n    %zu", list.size());
    for (UInt_t key : list)
    {
      const UChar_t *k = reinterpret_cast<const UChar_t*>(&key);
      fprintf(f, ",\n    GledTex(<%.6g, %.6g, %.6g, %.6g>)", k[0] / 255.0, k[1] / 255.0, k[2] / 255.0, k[3] / 255.0);
    }
    fprintf(f, "\n  }\n");
  }
  const Float_t *nv = normals ? reinterpret_cast<const Float_t*>(rd.Find("nrm")->RawData()) : 0;
  auto same_normal = [nv](UInt_t u, UInt_t v) { return std::equal(nv + 3*u, nv + 3*u + 3, nv + 3*v); };
  fprintf(f, "  face_indices\n  {\n    %zu", idx.Count());
  for (size_t i = 0; i < idx.Count(); ++i)
  {
    const bool   swap = ! normals || (same_normal(t[3*i], t[3*i + 1]) && same_normal(t[3*i], t[3*i + 2]));
    const UInt_t a = t[3*i], b = swap ? t[3*i + 2] : t[3*i + 1], d = swap ? t[3*i + 1] : t[3*i + 2];
    fprintf(f, ",\n    <%u, %u, %u>", a, b, d);
    if (m.bColours && flat) fprintf(f, ", %d", tex[t[3*i + 2]]);
    else if (m.bColours)    fprintf(f, ", %d, %d, %d", tex[a], tex[b], tex[d]);
  }
  fprintf(f, "\n  }\n}\n");
  if (m.bColours) fprintf(f, "#end\n");
  const bool ok = fclose(f) == 0;
  std::error_code rc;
  if (ok) fs::rename(tmp.Data(), path.Data(), rc);
  if ( ! ok || rc)
  {
    printf("PovWriter can not write '%s'.\n", path.Data());
    fs::remove(tmp.Data(), rc);
    return false;
  }
  return true;
}

//==============================================================================
// The scene
//==============================================================================

TString PovWriter::face_texture(const RenderState& L, Int_t face, const Object& o, TString& notes)
{
  if ( ! L.bShow[face]) return s_invisible;
  Double_t p[4];
  TString  finish;
  face_parts(L, face, o, notes, p, finish);
  return TString::Format("texture { pigment { rgbt <%.6g, %.6g, %.6g, %.6g> } finish { %s } }", p[0], p[1], p[2], p[3],
                         finish.Data());
}

TString PovWriter::image_texture(const RenderState& L, Int_t face, const Object& o, TString& notes)
{
  if ( ! L.bShow[face] || o.fImage.IsNull()) return "";
  if (o.bColours)
  {
    notes += " The texture is left out: a colour per vertex times an image is not written.";
    return "";
  }
  // Texels of alpha alone leave the colour as it is under REPLACE and MODULATE; their alpha shows only blended.
  const bool alpha_only = o.fTexels == RnrTexture::T_Alpha;
  if (alpha_only && (o.fEnv == RnrTexture::E_Replace || o.fEnv == RnrTexture::E_Modulate))
  {
    if (L.bBlend) notes += " The texture's alpha is left out.";
    return "";
  }
  // U and V's scale and offset: the pattern at s uv + o.
  // POV-Ray layers no texture over one that is mapped as a whole, so the pigment is mapped; gamma 1, as GL's texels.
  TString img = "pigment { uv_mapping image_map { tga \"" + o.fImage + "\" gamma 1.0 interpolate 2 }";
  const Float_t *uv = o.fUV;
  if (uv[2] != 0 || uv[3] != 0) img += TString::Format(" translate <%.9g, %.9g, 0>", -uv[2], -uv[3]);
  if ((uv[0] != 1 || uv[1] != 1) && uv[0] != 0 && uv[1] != 0)
    img += TString::Format(" scale <%.9g, %.9g, 1>", 1 / uv[0], 1 / uv[1]);
  img += " }";
  const char *emit = "finish { ambient 0 diffuse 0 specular 0 emission 1 }";
  const bool  rgba = o.fTexels == RnrTexture::T_RGBA;
  // REPLACE takes the alpha of texels that have one; GL's other cases blend by the colour's alpha.
  const bool  tex_alpha = o.fTexels != RnrTexture::T_RGB && o.fTexels != RnrTexture::T_Luminance;
  if (L.bBlend && ! (o.fEnv == RnrTexture::E_Replace && tex_alpha))
    notes += " Blended: the colour's alpha is not applied to the texture.";
  switch (o.fEnv)
  {
    case RnrTexture::E_Replace:
      return TString::Format("texture { %s %s }", img.Data(), emit);
    case RnrTexture::E_Decal:
      if ( ! rgba && o.fTexels != RnrTexture::T_RGB)
      {
        notes += " The texture is left out: GL leaves DECAL undefined for these texels.";
        return "";
      }
      // The image over the lit colour by its alpha, which POV-Ray takes as transmit.
      if ( ! rgba) return TString::Format("texture { %s %s }", img.Data(), emit);
      return face_texture(L, face, o, notes) + TString::Format(" texture { %s %s }", img.Data(), emit);
    case RnrTexture::E_Modulate:
    {
      // The image lit as the colour is, then filtered by the colour.
      Double_t p[4];
      TString  finish;
      face_parts(L, face, o, notes, p, finish);
      if (L.bLit && ! o.bUnlit) notes += " The highlight is not multiplied by the texture, as GL does.";
      return TString::Format("texture { %s finish { %s } } texture { pigment { rgbf <%.6g, %.6g, %.6g, 1> } }",
                             img.Data(), finish.Data(), p[0], p[1], p[2]);
    }
    default:
      notes += " The texture is left out: BLEND is not written.";
      return "";
  }
}

void PovWriter::face_parts(const RenderState& L, Int_t face, const Object& o, TString& notes, Double_t* rgbt,
                           TString& finish)
{
  const ZColor &c = o.fColor;
  if ( ! L.bLit || o.bUnlit)
  {
    rgbt[0] = clamp01(c.r());
    rgbt[1] = clamp01(c.g());
    rgbt[2] = clamp01(c.b());
    rgbt[3] = L.bBlend ? 1 - clamp01(c.a()) : 0;
    finish  = "ambient 0 diffuse 0 specular 0 emission 1";
    return;
  }

  // GL 1's sum of emission, ambient, diffuse and specular: diffuse is POV-Ray's, exact; ambient and emission
  // are divided by the pigment, the diffuse colour, as POV-Ray multiplies them by it.
  const Face &F = L.fFace[L.bTwoSide ? face : 0];
  auto pick = [&](const ZColor& x, int bit)
  {
    if (F.fTracked & bit) return c;
    if (std::isnan(x.r()))
    {
      notes += " A colour GL froze is taken as the object's.";
      return c;
    }
    return x;
  };
  const ZColor amb = pick(F.fAmb, 1), dif = pick(F.fDif, 2), spe = pick(F.fSpe, 4), emi = pick(F.fEmi, 8);
  const Double_t alpha = clamp01(dif.a());

  Double_t centre[3], asum[3] = { L.fLmAmbient.r(), L.fLmAmbient.g(), L.fLmAmbient.b() }, num = 0, den = 0;
  for (int i = 0; i < 3; ++i) centre[i] = o.fGlobal.CM(i, 3);
  for (const RnrLamp &l : L.fLamps)
  {
    // A lamp's ambient and specular, which POV-Ray's lights do not have apart, at the object's centre.
    const Double_t att = gl_att(l, centre);
    for (int i = 0; i < 3; ++i) asum[i] += att * l.fAmbient[i];
    num += att * (spe.r() * l.fSpecular[0] + spe.g() * l.fSpecular[1] + spe.b() * l.fSpecular[2]) / 3;
    den += att * mean3(l.fDiffuse);
  }
  const Double_t P[3] = { std::max<Double_t>(dif.r(), 1e-4), std::max<Double_t>(dif.g(), 1e-4),
                          std::max<Double_t>(dif.b(), 1e-4) };
  const Double_t A[3] = { amb.r() * asum[0] / P[0], amb.g() * asum[1] / P[1], amb.b() * asum[2] / P[2] };
  const Double_t E[3] = { emi.r() / P[0], emi.g() / P[1], emi.b() / P[2] };
  // POV-Ray does not dim a highlight by transmit; GL blends it with the rest.
  const Double_t t = L.bBlend ? 1 - alpha : 0;
  const Double_t s = (den > 0 ? num / den : 0) * (L.bBlend ? alpha : 1);
  TString spec = "specular 0";
  if (s > 0) spec = TString::Format("specular %.6g roughness %.6g", s, F.fShin >= 1 ? 1 / F.fShin : 1.0);
  for (int i = 0; i < 3; ++i) rgbt[i] = P[i];
  rgbt[3] = t;
  finish  = TString::Format("ambient rgb %s emission rgb %s diffuse 1 %s", col(A).Data(), col(E).Data(), spec.Data());
}

TString PovWriter::colour_texture(const RenderState& L, Int_t face, const Object& o)
{
  // As face_texture, with C in place of the colours colour material tracks and of the frozen ones.
  if ( ! L.bLit)
    return TString("texture { pigment { rgbt <min(max(C.x, 0), 1), min(max(C.y, 0), 1), min(max(C.z, 0), 1), ") +
           (L.bBlend ? "1 - min(max(C.t, 0), 1)" : "0") + "> } finish { ambient 0 diffuse 0 specular 0 emission 1 } }";
  static const char* const s_c[4] = { "C.x", "C.y", "C.z", "C.t" };
  const Face &F = L.fFace[L.bTwoSide ? face : 0];
  auto pick = [&](const ZColor& x, int bit, int i) -> TString
  {
    if ((F.fTracked & bit) || std::isnan(x.r())) return s_c[i];
    return TString::Format("%.6g", x()[i]);
  };
  TString P[3], A[3], E[3], S = "0";
  Double_t centre[3], asum[3] = { L.fLmAmbient.r(), L.fLmAmbient.g(), L.fLmAmbient.b() }, ssum[3] = { 0, 0, 0 };
  Double_t den = 0;
  for (int i = 0; i < 3; ++i) centre[i] = o.fGlobal.CM(i, 3);
  for (const RnrLamp &l : L.fLamps)
  {
    const Double_t att = gl_att(l, centre);
    for (int i = 0; i < 3; ++i) { asum[i] += att * l.fAmbient[i]; ssum[i] += att * l.fSpecular[i]; }
    den += att * mean3(l.fDiffuse);
  }
  for (int i = 0; i < 3; ++i)
  {
    P[i] = "max(" + pick(F.fDif, 2, i) + ", 1e-4)";
    A[i] = TString::Format("(%s)*%.6g/%s", pick(F.fAmb, 1, i).Data(), asum[i], P[i].Data());
    E[i] = TString::Format("(%s)/%s", pick(F.fEmi, 8, i).Data(), P[i].Data());
    if (den > 0) S += TString::Format(" + (%s)*%.6g", pick(F.fSpe, 4, i).Data(), ssum[i] / (3 * den));
  }
  const TString t = L.bBlend ? "1 - min(max(" + pick(F.fDif, 2, 3) + ", 0), 1)" : TString("0");
  return TString::Format("texture { pigment { rgbt <%s, %s, %s, %s> } finish { ambient rgb <%s, %s, %s> "
                         "emission rgb <%s, %s, %s> diffuse 1 specular %s roughness %.6g } }",
                         P[0].Data(), P[1].Data(), P[2].Data(), t.Data(), A[0].Data(), A[1].Data(), A[2].Data(),
                         E[0].Data(), E[1].Data(), E[2].Data(), S.Data(), F.fShin >= 1 ? 1 / F.fShin : 1.0);
}

void PovWriter::write_lamp(FILE* f, const RnrLamp& l, const Double_t* centre, RenderState& L)
{
  const Float_t *a = l.fAtten;
  if (l.fPos[3] == 0)
  {
    Double_t d[3] = { l.fPos[0], l.fPos[1], l.fPos[2] };
    normalize(d);
    for (int i = 0; i < 3; ++i) d[i] *= 1e6;
    fprintf(f, "  // Lamp at infinity; diffuse %s, ambient %s, specular %s.\n", col(l.fDiffuse).Data(),
            col(l.fAmbient).Data(), col(l.fSpecular).Data());
    fprintf(f, "  light_source { %s color rgb %s parallel point_at <0, 0, 0> }\n", vec(d).Data(),
            col(l.fDiffuse).Data());
    if (l.fSpotCutOff != 180) L.fNotes.insert("a spot at infinity drawn without its cone");
    return;
  }

  Double_t p[3];
  for (int i = 0; i < 3; ++i) p[i] = l.fPos[i] / l.fPos[3];
  fprintf(f, "  // Lamp at %s; diffuse %s, ambient %s, specular %s; attenuation %g %g %g",
          vec(p).Data(), col(l.fDiffuse).Data(), col(l.fAmbient).Data(),
          col(l.fSpecular).Data(), a[0], a[1], a[2]);
  if (l.fSpotCutOff != 180) fprintf(f, "; spot of %g degrees, exponent %g", l.fSpotCutOff, l.fSpotExp);
  fprintf(f, ".\n");

  // POV-Ray's fade is 2 / (1 + (d/D)^n); GL's attenuation 1 / (c + l d + q d^2). One of l and q matches
  // exactly; both are fitted at d = 0 and at the distance to the centre of the render state's objects.
  Double_t k = 1;
  TString  fade;
  if (a[1] == 0 && a[2] == 0)
  {
    k = a[0] > 0 ? 1 / a[0] : 1;
  }
  else
  {
    const Double_t c = a[0] > 0 ? a[0] : 1e-3;
    if (a[0] <= 0) L.fNotes.insert("constant attenuation 0 taken as 0.001");
    Double_t D, n = a[2] > 0 ? 2 : 1;
    if (a[2] == 0)
    {
      D = c / a[1];
    }
    else if (a[1] == 0)
    {
      D = std::sqrt(c / a[2]);
    }
    else
    {
      Double_t dr = 0;
      for (int i = 0; i < 3; ++i) dr += (p[i] - centre[i]) * (p[i] - centre[i]);
      dr = std::sqrt(dr);
      D  = dr > 0 ? dr * std::sqrt(c / (a[1] * dr + a[2] * dr * dr)) : std::sqrt(c / a[2]);
      L.fNotes.insert("linear and quadratic attenuation fitted at the centre of the objects");
    }
    k    = 1 / (2 * c);
    fade = TString::Format(" fade_distance %.9g fade_power %g", D, n);
  }
  const Double_t lc[3] = { k * l.fDiffuse[0], k * l.fDiffuse[1], k * l.fDiffuse[2] };
  TString spot;
  if (l.fSpotCutOff != 180)
  {
    Double_t d[3] = { l.fSpotDir[0], l.fSpotDir[1], l.fSpotDir[2] }, at[3];
    normalize(d);
    for (int i = 0; i < 3; ++i) at[i] = p[i] + d[i];
    // Radius equal to falloff: GL's cone has a hard edge, inside it the cosine to the exponent's power.
    spot = TString::Format(" spotlight point_at %s radius %g falloff %g tightness %g", vec(at).Data(),
                           l.fSpotCutOff, l.fSpotCutOff, l.fSpotExp);
  }
  fprintf(f, "  light_source { %s color rgb %s%s%s }\n", vec(p).Data(), col(lc).Data(), fade.Data(), spot.Data());
}

void PovWriter::write_points(FILE* f, const RenderState& L, const Object& o)
{
  // A pixel's size at distance 1 in front of the eye, or anywhere in an orthographic view.
  const RnrView    &v     = mView;
  const HTransD    &V     = v.fCamera.fView;
  const RnrProjection &F = v.fCamera.fProjection;
  const bool        persp = ! F.bOrtho;
  const Double_t    px    = (F.fTop - F.fBottom) / (persp ? F.fNear : 1) / v.fHeight;
  TString           spheres;
  Int_t             n = 0;
  for (size_t i = 0; i + 2 < o.fPoints.size(); i += 3)
  {
    const Double_t *p = &o.fPoints[i];
    const Double_t  d = persp ? -(V.CM(2,0) * p[0] + V.CM(2,1) * p[1] + V.CM(2,2) * p[2] + V.CM(2,3)) : 1;
    // GL clips a point by its centre.
    if (d <= 0 || clips(L.fClipPlanes, p)) continue;
    spheres += TString::Format("    sphere { %s, %.6g }\n", vec(p).Data(), 0.5 * o.fPointSize * px * d);
    ++n;
  }
  if (n == 0)
  {
    fprintf(f, "  // Not drawn: no point in front of the eye.\n");
    return;
  }
  const ZColor   &c = o.fColor;
  const Double_t  t = L.bBlend ? 1 - clamp01(c.a()) : 0;
  fprintf(f, "  // %d points of %g pixels.\n  %s\n  {\n%s", n, o.fPointSize, n > 1 ? "union" : "object", spheres.Data());
  fprintf(f, "    no_shadow\n    texture { pigment { rgbt <%.6g, %.6g, %.6g, %.6g> } "
             "finish { ambient 0 diffuse 0 specular 0 emission 1 } }%s\n  }\n",
          clamp01(c.r()), clamp01(c.g()), clamp01(c.b()), t, L.fFog.Data());
}

bool PovWriter::receive_lines(const Renderable& rable, const RnrRenderState& st, const TString& who)
{
  const RD::Entry *pos = rable.fMesh->Find("pos"), *idx = rable.fMesh->Find("idx");
  const RD::EPrim  prim = idx ? idx->GetPrim() : pos ? pos->GetPrim() : RD::EPrim::kNone;
  if (prim != RD::EPrim::kLines && prim != RD::EPrim::kLineStrip && prim != RD::EPrim::kLineLoop) return false;
  if (pos->GetType() != RD::EType::kF32 || pos->GetItemSize() != 3 || (idx && idx->GetType() != RD::EType::kU32))
  {
    mSkipped.push_back(who + ": lines without pos as 3 floats or idx as unsigned");
    return true;
  }
  const Float_t *x = reinterpret_cast<const Float_t*>(pos->RawData());
  const UInt_t  *t = idx ? reinterpret_cast<const UInt_t*>(idx->RawData()) : 0;
  const size_t   nv = pos->Count(), n = idx ? idx->Count() * idx->GetItemSize() : nv;
  Object o;
  o.fGlobal         = rable.fGlobal;
  o.fColor          = rable.fColor;
  o.fWho            = who;
  o.bUnlit          = true;
  o.bColours        = false;
  o.fPointSize      = 0;
  o.fLineWidth      = rable.fLineWidth > 0 ? rable.fLineWidth : 1;
  o.fStippleFactor  = rable.fStippleFactor;
  o.fStipplePattern = rable.fStipplePattern;
  // Each index range is a primitive of its own, since the driver draws the ranges apart; with GL_LINES each
  // segment is a primitive.
  std::vector<std::pair<size_t, size_t>> parts;
  if (rable.fRanges)
    for (Int_t r = 0; r < rable.fNRanges; ++r)
      parts.push_back({ std::min<size_t>(rable.fRanges[2*r], n),
                        std::min<size_t>(rable.fRanges[2*r] + rable.fRanges[2*r + 1], n) });
  else
    parts.push_back({ 0, n });
  const HTransD &g = rable.fGlobal;
  auto point = [&](size_t i, std::vector<Double_t>& p)
  {
    const UInt_t v = t ? t[i] : (UInt_t) i;
    if (v >= nv) return;
    const Float_t *q = x + 3*v;
    for (int j = 0; j < 3; ++j) p.push_back(g.CM(j,0) * q[0] + g.CM(j,1) * q[1] + g.CM(j,2) * q[2] + g.CM(j,3));
  };
  for (auto [b, e] : parts)
  {
    if (prim == RD::EPrim::kLines)
    {
      for (size_t i = b; i + 1 < e; i += 2)
      {
        o.fLines.emplace_back();
        point(i, o.fLines.back());
        point(i + 1, o.fLines.back());
      }
      continue;
    }
    o.fLines.emplace_back();
    for (size_t i = b; i < e; ++i) point(i, o.fLines.back());
    if (prim == RD::EPrim::kLineLoop && e > b) point(b, o.fLines.back());
  }
  RenderState &L = rs(rable, st);
  L.fNotes.insert("lines as cones of their width at each end, unlit; GL lights lines with a normal");
  L.fObjects.push_back(mObjects.size());
  mObjects.push_back(o);
  return true;
}

void PovWriter::write_lines(FILE* f, const RenderState& L, const Object& o)
{
  // px is the size of a pixel at distance 1 from the eye, or at any distance in an orthographic view.
  const RnrView    &v     = mView;
  const HTransD    &V     = v.fCamera.fView;
  const RnrProjection &F = v.fCamera.fProjection;
  const bool        persp = ! F.bOrtho;
  const Double_t    px    = (F.fTop - F.fBottom) / (persp ? F.fNear : 1) / v.fHeight;
  auto eye = [&](const Double_t* p, Double_t* e)
  {
    for (int j = 0; j < 3; ++j) e[j] = V.CM(j,0) * p[0] + V.CM(j,1) * p[1] + V.CM(j,2) * p[2] + V.CM(j,3);
  };
  TString cones;
  Int_t   n = 0;
  auto cone = [&](const Double_t* a, const Double_t* b, Double_t ra, Double_t rb)
  {
    // Skip a cone whose ends print as one point, which POV-Ray rejects; a ring's last point lies on its first.
    const TString va = vec(a), vb = vec(b);
    if (va == vb) return;
    cones += TString::Format("    cone { %s, %.6g, %s, %.6g }\n", va.Data(), ra, vb.Data(), rb);
    ++n;
  };
  for (const std::vector<Double_t> &l : o.fLines)
  {
    // GL's stipple counter advances by one pixel along each segment's major axis and runs on across the
    // segments of a primitive.
    Long64_t count = 0;
    for (size_t i = 0; i + 5 < l.size(); i += 3)
    {
      const Double_t *a = &l[i], *b = &l[i + 3];
      Double_t ea[3], eb[3];
      eye(a, ea);
      eye(b, eb);
      const Double_t da = persp ? -ea[2] : 1, db = persp ? -eb[2] : 1;
      if (da <= 0 || db <= 0) continue;
      const Double_t ra = 0.5 * o.fLineWidth * px * da, rb = 0.5 * o.fLineWidth * px * db;
      if (o.fStippleFactor <= 0)
      {
        cone(a, b, ra, rb);
        continue;
      }
      // GL makes one fragment for each pixel centre that the segment crosses along its major axis in the window.
      const Double_t ax = ea[0] / da / px + 0.5 * v.fWidth, ay = ea[1] / da / px + 0.5 * v.fHeight;
      const Double_t bx = eb[0] / db / px + 0.5 * v.fWidth, by = eb[1] / db / px + 0.5 * v.fHeight;
      const bool     xmaj = std::abs(bx - ax) >= std::abs(by - ay);
      const Double_t ma   = xmaj ? ax : ay, mb = xmaj ? bx : by, dir = mb >= ma ? 1 : -1;
      const Long64_t len  = std::llabs((Long64_t) std::floor(mb - 0.5) - (Long64_t) std::floor(ma - 0.5));
      // Returns where the near (side -0.5) or far (side 0.5) edge of fragment k's pixel lies along the segment,
      // 0 at its start and 1 at its end.
      auto at = [&](Long64_t k, Double_t side)
      {
        const Double_t c = std::floor(ma - 0.5) + (dir > 0 ? 1.5 + k : 0.5 - k);
        return std::clamp((c + side * dir - ma) / (mb - ma), 0.0, 1.0);
      };
      for (Long64_t k = 0; k < len; )
      {
        auto on = [&](Long64_t c) { return (o.fStipplePattern >> ((c / o.fStippleFactor) % 16)) & 1; };
        Long64_t e = k + 1;
        while (e < len && on(count + e) == on(count + k)) ++e;
        if (on(count + k))
        {
          Double_t p0[3], p1[3];
          const Double_t t0 = at(k, -0.5), t1 = at(e - 1, 0.5);
          for (int j = 0; j < 3; ++j) { p0[j] = a[j] + t0 * (b[j] - a[j]); p1[j] = a[j] + t1 * (b[j] - a[j]); }
          cone(p0, p1, ra + t0 * (rb - ra), ra + t1 * (rb - ra));
        }
        k = e;
      }
      count += len;
    }
  }
  if (n == 0)
  {
    fprintf(f, "  // Not drawn: no line in front of the eye.\n");
    return;
  }
  const ZColor   &c = o.fColor;
  const Double_t  t = L.bBlend ? 1 - clamp01(c.a()) : 0;
  fprintf(f, "  // %d cones of lines of %g pixels%s.\n  %s\n  {\n%s", n, o.fLineWidth,
          o.fStippleFactor > 0 ? TString::Format(", stippled %d 0x%04x", o.fStippleFactor, o.fStipplePattern).Data() : "",
          n > 1 ? "union" : "object", cones.Data());
  fprintf(f, "%s", clipped_by(L.fClipPlanes).Data());
  fprintf(f, "    no_shadow\n    texture { pigment { rgbt <%.6g, %.6g, %.6g, %.6g> } "
             "finish { ambient 0 diffuse 0 specular 0 emission 1 } }%s\n  }\n",
          clamp01(c.r()), clamp01(c.g()), clamp01(c.b()), t, L.fFog.Data());
}

void PovWriter::write_render_state(FILE* f, std::pair<Int_t, Int_t> id, RenderState& L)
{
  // A base render state with no objects exists only to be copied for draws with their own state.
  if (L.fObjects.empty()) return;
  Double_t centre[3] = { 0, 0, 0 };
  for (Int_t oi : L.fObjects)
    for (int i = 0; i < 3; ++i) centre[i] += mObjects[oi].fGlobal.CM(i, 3) / L.fObjects.size();

  fprintf(f, "\n// Render state %d%s: %s%s, %zu lamp%s, %zu clip plane%s, %zu object%s.\n", id.first,
          id.second ? TString::Format(", the draw's own state %d", id.second).Data() : "", L.bLit ? "lit" : "unlit",
          L.bBlend ? ", blended" : "", L.fLamps.size(), L.fLamps.size() == 1 ? "" : "s", L.fClipPlanes.size(),
          L.fClipPlanes.size() == 1 ? "" : "s", L.fObjects.size(), L.fObjects.size() == 1 ? "" : "s");
  if (L.bLit)
  {
    static const char* const s_names[4] = { "ambient", "diffuse", "specular", "emission" };
    fprintf(f, "//   Light model ambient %s%s.\n", col(L.fLmAmbient).Data(), L.bTwoSide ? ", two-sided" : "");
    for (int k = 0; k < (L.bTwoSide ? 2 : 1); ++k)
    {
      const Face &F = L.fFace[k];
      const ZColor *cs[4] = { &F.fAmb, &F.fDif, &F.fSpe, &F.fEmi };
      fprintf(f, "//   %s material:", k ? "Back" : "Front");
      for (int p = 0; p < 4; ++p)
        fprintf(f, " %s %s,", s_names[p], (F.fTracked & (1 << p)) ? "the object's colour" : col(*cs[p]).Data());
      fprintf(f, " shininess %g.\n", F.fShin);
    }
  }
  const char *culled = ! L.bShow[0] && ! L.bShow[1] ? "front and back" : ! L.bShow[0] ? "front" : ! L.bShow[1] ? "back" : 0;
  if (culled) fprintf(f, "//   Faces culled: %s%s.\n", culled, L.bCW ? "; front faces clockwise" : "");

  fprintf(f, "light_group\n{\n");
  for (const RnrLamp &l : L.fLamps) write_lamp(f, l, centre, L);
  for (Int_t oi : L.fObjects)
  {
    const Object &o = mObjects[oi];
    fprintf(f, "  // %s, colour <%.6g, %.6g, %.6g, %.6g>.\n", o.fWho.Data(), o.fColor.r(), o.fColor.g(),
            o.fColor.b(), o.fColor.a());
    if ( ! o.fPoints.empty())
    {
      write_points(f, L, o);
      continue;
    }
    if ( ! o.fLines.empty())
    {
      write_lines(f, L, o);
      continue;
    }
    if ( ! L.bShow[0] && ! L.bShow[1])
    {
      fprintf(f, "  // Not drawn: both faces culled.\n");
      continue;
    }
    TString matrix;
    if ( ! pov_matrix(o.fGlobal, matrix))
    {
      fprintf(f, "  // Not drawn: a transform POV-Ray cannot invert, as a scale of 0.\n");
      continue;
    }
    // A mesh's outside is GL's front, or its back when front faces are clockwise.
    const Int_t out = L.bCW ? 1 : 0;
    TString     notes;
    TString     tex_out = image_texture(L, out, o, notes), tex_in = image_texture(L, 1 - out, o, notes);
    if (tex_out.IsNull()) tex_out = face_texture(L, out, o, notes);
    if (tex_in.IsNull())  tex_in  = face_texture(L, 1 - out, o, notes);
    // An interior texture has one layer.
    if (tex_in != tex_out && tex_in.Contains("} texture {"))
    {
      tex_in = face_texture(L, 1 - out, o, notes);
      notes += " The inside is written untextured.";
    }
    if (o.bColours)
    {
      RenderState U = L;
      U.bLit = L.bLit && ! o.bUnlit;
      notes += " Inside as outside: the faces carry their textures.";
      if ( ! L.fFog.IsNull()) notes += " Without fog.";
      fprintf(f, "  #macro GledTex(C) %s #end\n", colour_texture(U, out, o).Data());
    }
    if (tex_in != tex_out && ! o.bColours && ! L.fFog.IsNull()) notes += " The inside without fog.";
    if ( ! notes.IsNull()) fprintf(f, "  //%s\n", notes.Data());
    fprintf(f, "  object\n  {\n    %s\n", o.fMesh.Data());
    fprintf(f, "    matrix <%s>\n", matrix.Data());
    // After the matrix, so the planes are global.
    fprintf(f, "%s", clipped_by(L.fClipPlanes).Data());
    if (o.bColours)
    {
      fprintf(f, "    no_shadow\n  }\n  #undef GledTex\n");
      continue;
    }
    fprintf(f, "    no_shadow\n    %s%s\n", tex_out.Data(), L.fFog.Data());
    if (tex_in != tex_out) fprintf(f, "    interior_%s\n", tex_in.Data());
    fprintf(f, "  }\n");
  }
  fprintf(f, "  global_lights off\n}\n");
  for (const TString &n : L.fNotes) fprintf(f, "// Not as GL: %s.\n", n.Data());
}

void PovWriter::write_sky(FILE* f)
{
  const Sky &k = mSky;
  // POV-Ray's spherical map at p, its pole along y and u from +x towards +z, is the sky's at s with
  // p = (-s.x, s.z, s.y): the image's middle column along the sky's +x, its top row at the zenith.
  HTransD a;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) a.CM(i, j) = 0;
  a.CM(0, 0) = -1;
  a.CM(1, 2) = a.CM(2, 1) = 1;
  HTransD t(k.fRot);
  t *= a;
  TString matrix;
  if ( ! pov_matrix(t, matrix))
  {
    fprintf(f, "// Not drawn: the sky of %s, a rotation POV-Ray cannot invert.\n", k.fWho.Data());
    return;
  }
  fprintf(f, "// The sky: %s, colour <%.6g, %.6g, %.6g>.\n", k.fWho.Data(), k.fColor.r(), k.fColor.g(),
          k.fColor.b());
  TString pigment = TString::Format("pigment { rgb %s }", col(k.fColor).Data()), emission;
  if ( ! k.fImage.IsNull())
  {
    pigment = "pigment { image_map { tga \"" + k.fImage + "\" gamma 1.0 map_type 1 interpolate 2 } }";
    if (k.fEnv == RnrTexture::E_Modulate)
      emission = TString::Format("emission rgb %s", col(k.fColor).Data());
    else if (k.fEnv != RnrTexture::E_Replace)
      fprintf(f, "// Not as GL: the sky's image is written alone, its env not.\n");
  }
  fprintf(f, "sky_sphere\n{\n  %s\n", pigment.Data());
  if ( ! emission.IsNull()) fprintf(f, "  %s\n", emission.Data());
  fprintf(f, "  matrix <%s>\n}\n", matrix.Data());
}

bool PovWriter::write_scene(const TString& path)
{
  std::error_code ec;
  if ( ! mDir.IsNull()) fs::create_directories(mDir.Data(), ec);
  const TString tmp = path + TString::Format(".%d.tmp", (int) getpid());
  FILE *f = fopen(tmp, "w");
  if ( ! f)
  {
    printf("PovWriter can not write '%s'.\n", tmp.Data());
    return false;
  }
  const RnrView &v   = mView;
  const TString  out = fs::path(path.Data()).stem().string() + ".tga";
  fprintf(f, "// A render of a Gled pupil, written by PovWriter: %zu objects in %zu render states.\n",
          mObjects.size(), mRenderStates.size());
  // GL's pictures hold the computed values, without gamma: assumed_gamma 1 and File_Gamma=1 keep POV-Ray's so.
  fprintf(f, "// povray +I%s +O%s +FT +W%d +H%d -A File_Gamma=1.0 -D\n",
          fs::path(path.Data()).filename().c_str(), out.Data(), v.fWidth, v.fHeight);
  fprintf(f, "#version 3.7;\nglobal_settings { assumed_gamma 1.0 ambient_light rgb 1 max_trace_level 10 }\n\n");
  for (auto &[name, comment] : mIncludes) fprintf(f, "#include \"%s\" // %s\n", name.Data(), comment.Data());

  HTransD inv(v.fCamera.fView);
  inv.Invert();
  Double_t loc[3], ex[3], ey[3], ez[3];
  for (int i = 0; i < 3; ++i) { loc[i] = inv.CM(i,3); ex[i] = inv.CM(i,0); ey[i] = inv.CM(i,1); ez[i] = -inv.CM(i,2); }
  normalize(ex); normalize(ey); normalize(ez);
  // The window, at distance 1 in a perspective view: direction goes to its centre, right and up span it. A window
  // off the view's axis makes POV-Ray warn that the vectors are not perpendicular; it renders them as given.
  const RnrProjection &F = v.fCamera.fProjection;
  const Double_t    s = F.bOrtho ? 1 : 1 / F.fNear;
  const Double_t    cx = 0.5 * (F.fLeft + F.fRight) * s, cy = 0.5 * (F.fBottom + F.fTop) * s;
  const Double_t    w  = (F.fRight - F.fLeft) * s,      h  = (F.fTop - F.fBottom) * s;
  Double_t dir[3];
  for (int i = 0; i < 3; ++i)
  {
    if (F.bOrtho) { loc[i] += cx * ex[i] + cy * ey[i]; dir[i] = ez[i]; }
    else          dir[i] = ez[i] + cx * ex[i] + cy * ey[i];
    ey[i] *= h; ex[i] *= w;
  }
  fprintf(f, "\n// The eye's frame as GL has it; right is given, so POV-Ray's picture is not mirrored. GL clips at"
             " %g and %g, POV-Ray does not.\n", F.fNear, F.fFar);
  fprintf(f, "camera\n{\n  %s\n  location  %s\n  direction %s\n  up        %s\n  right     %s\n}\n",
          F.bOrtho ? "orthographic" : "perspective", vec(loc).Data(), vec(dir).Data(), vec(ey).Data(),
          vec(ex).Data());
  fprintf(f, "background { rgb %s }\n", col(v.fBackground).Data());
  if (mSky.bOn) write_sky(f);

  for (auto &[id, L] : mRenderStates) write_render_state(f, id, L);
  for (const TString &s : mSkipped) fprintf(f, "\n// Not written: %s.", s.Data());
  if (mUnderPushedCamera > 0)
    fprintf(f, "\n// Not written: %d renderables drawn with a camera pushed in the render.", mUnderPushedCamera);
  fprintf(f, "\n");

  const bool ok = fclose(f) == 0;
  std::error_code rc;
  if (ok) fs::rename(tmp.Data(), path.Data(), rc);
  if ( ! ok || rc)
  {
    printf("PovWriter can not write '%s'.\n", path.Data());
    fs::remove(tmp.Data(), rc);
    return false;
  }
  return true;
}
