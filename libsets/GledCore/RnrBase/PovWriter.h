// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PovWriter_H
#define GledCore_PovWriter_H

#include <RnrBase/Renderable.h>
#include <TString.h>

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <tuple>
#include <vector>

namespace gled {

// Writes the renderables of a render as a POV-Ray 3.7 scene, a file per render, each mesh and texture once into
// meshes/ beside it, named by an MD5. Lines are left out; points are spheres as wide as GL's points; a sky is the
// sky_sphere; text of distance fields is POV-Ray's text, a glyph at each pen, unless its font has CFF outlines.
class PovWriter : public RnrRenderableReceiver
{
public:
  PovWriter() : bInRender(false), mUnderPushedCamera(0), bWriteFailed(false), mFramesWritten(0) {}
  virtual ~PovWriter() {}

  // The scene file of the next render received; from any thread.
  void      SetFile(const TString& file);
  ULong64_t FramesWritten() const { return mFramesWritten.load(); }

  virtual void BeginRender(const RnrView& view);
  virtual void ReceiveRenderable(const Renderable& rable, const RnrRenderState& state);
  virtual void EndRender();

protected:
  struct Face
  {
    ZColor  fAmb, fDif, fSpe, fEmi;
    Float_t fShin;
    UChar_t fTracked;
  };
  struct RenderState
  {
    bool                 bLit, bTwoSide, bFlat, bBlend, bCW;
    bool                 bShow[2];  // Front and back faces, as GL names them, not culled.
    ZColor               fLmAmbient;
    Face                 fFace[2];
    std::vector<RnrLamp> fLamps;
    std::vector<std::array<Double_t, 4>> fClipPlanes; // The render state's, global, without the free slots' zeros.
    TString              fFog;      // A texture layer of the fog over each object's texture; empty for none.
    std::set<TString>    fNotes;    // What the scene file does not draw as GL does.
    std::vector<Int_t>   fObjects;
  };
  struct Object
  {
    TString fMesh;  // The identifier of the declared mesh, or the call of its macro.
    ZTrans  fGlobal;
    ZColor  fColor;
    TString fWho;
    bool    bUnlit;
    bool    bColours; // A colour per vertex.
    std::vector<Double_t> fPoints;    // Of a mesh of points, in the global frame; fMesh is then empty.
    Float_t               fPointSize; // In pixels.
    // For a mesh of lines: one polyline in the global frame for each primitive GL draws. fMesh is empty then.
    std::vector<std::vector<Double_t>> fLines;
    Float_t               fLineWidth = 0; // In pixels.
    Int_t                 fStippleFactor = 0;
    UShort_t              fStipplePattern = 0xffff;
    TString               fImage;     // The colour texture's file; empty for none.
    Int_t                 fEnv, fTexels; // As RnrTexture's.
    Float_t               fUV[4];     // U and V's scale, then offset.
  };
  struct Sky
  {
    bool    bOn = false;
    ZTrans  fRot;            // From the sky's frame to the global one.
    ZColor  fColor;
    TString fImage, fWho;    // The colour texture's file; empty for none.
    Int_t   fEnv = 0;        // As RnrTexture's.
  };
  struct MeshFile
  {
    TimeStamp_t                     fStamp;
    TString                         fHash;    // Empty for a mesh that cannot be written.
    TString                         fComment;
    bool                            bNormals;
    bool                            bColours;
    bool                            bUV;      // Texture coordinates, two floats a vertex.
    std::shared_ptr<REveRenderData> fStroke;  // A stroke's triangles, made here.
  };

  std::mutex             mFileMutex;
  TString                mNextFile;
  TString                mFile, mDir;
  bool                   bInRender;
  RnrView                mView;
  // Keyed by the render state and the draw's own state, 0 for none.
  std::map<std::pair<Int_t, Int_t>, RenderState> mRenderStates;
  std::vector<Object>    mObjects;
  Sky                    mSky;
  std::map<TString, TString> mIncludes; // Mesh file to its comment.
  std::map<TString, bool> mChecked;     // Mesh files of this render, and whether they are there.
  std::vector<TString>   mSkipped;
  Int_t                  mUnderPushedCamera; // Renderables drawn with a camera pushed in the render, not written.
  bool                   bWriteFailed;  // A file of this render could not be written: the frame is not counted.
  // By address and a stroke's steps; hashed again only when the stamp moves, so a mesh made at a dead one's address
  // with an equal stamp would be taken for it.
  std::map<std::tuple<const REveRenderData*, Int_t, Int_t>, MeshFile> mMeshes;
  // By font file: whether its outlines are TrueType's, the only ones POV-Ray 3.7 reads.
  std::map<TString, bool> mTrueType;
  // By texture, stamp or version and opaque: the image file in meshes/, empty when it could not be written.
  std::map<std::tuple<const RnrTexture*, TimeStamp_t, bool>, TString> mImages;
  std::atomic<ULong64_t> mFramesWritten;

  RenderState&    rs(const Renderable& rable, const RnrRenderState& st);
  RenderState&    base_render_state(Int_t id, const RnrRenderState& st);
  const MeshFile& mesh_file(const Renderable& rable);
  // The mesh's identifier, written into meshes/ when it is not there; empty when it cannot be written.
  TString         include_mesh(const MeshFile& m, const REveRenderData& rd, bool flat);
  bool            write_mesh(const TString& path, const TString& id, const MeshFile& m,
                             const REveRenderData& rd, bool normals, bool flat);
  // With alpha 1 when opaque, for a render state that does not blend.
  const TString&  image_file(const RnrTexture& t, bool opaque);
  // A face's colour and transmit, as its pigment has them, and its finish.
  void            face_parts(const RenderState& L, Int_t face, const Object& o, TString& notes, Double_t* rgbt,
                             TString& finish);
  TString         face_texture(const RenderState& L, Int_t face, const Object& o, TString& notes);
  // The texture of a face with the object's colour texture, by its env; empty to write the face untextured.
  TString         image_texture(const RenderState& L, Int_t face, const Object& o, TString& notes);
  // The body of GledTex(C), a face's texture with the colour C, <r, g, b, a>, where face_texture has the object's.
  TString         colour_texture(const RenderState& L, Int_t face, const Object& o);
  void            write_lamp(FILE* f, const RnrLamp& l, const Double_t* centre, RenderState& L);
  void            write_points(FILE* f, const RenderState& L, const Object& o);
  void            write_lines(FILE* f, const RenderState& L, const Object& o);
  bool            receive_lines(const Renderable& rable, const RnrRenderState& st, const TString& who);
  void            write_render_state(FILE* f, std::pair<Int_t, Int_t> id, RenderState& L);
  void            write_sky(FILE* f);
  bool            write_scene(const TString& path);
};

} // endnamespace gled

#endif
