// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_PovWriter_H
#define GledCore_PovWriter_H

#include <RnrBase/ResExtensa.h>
#include <TString.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace gled {

// Writes the ResExtensas of a render as a POV-Ray 3.7 scene, a file per render. Each mesh goes once to an
// include file in meshes/ beside the scene, named by the MD5 of its entries. A stroke is first made into
// triangles by MakeStrokeMesh, with twice the steps GL takes. A mesh with a colour per vertex is a macro whose
// faces take their textures from GledTex, which the scene file defines for each object. Lines are left out; points
// without an index entry are spheres in the scene file, as wide as GL's points at their distance. A colour texture
// goes once to an image file in meshes/, named by its MD5, mapped by the mesh's uv.
class PovWriter : public RnrRexReceiver
{
public:
  PovWriter() : bInRender(false), mFramesWritten(0) {}
  virtual ~PovWriter() {}

  // The scene file of the next render received; from any thread.
  void      SetFile(const TString& file);
  ULong64_t FramesWritten() const { return mFramesWritten.load(); }

  virtual void BeginRender(const RnrView& view);
  virtual void ReceiveRex(const ResExtensa& rex, const RnrLabelState& state);
  virtual void EndRender();

protected:
  struct Face
  {
    ZColor  fAmb, fDif, fSpe, fEmi;
    Float_t fShin;
    UChar_t fTracked;
  };
  struct Label
  {
    bool                 bLit, bTwoSide, bFlat, bBlend, bCW;
    bool                 bShow[2];  // Front and back faces, as GL names them, not culled.
    ZColor               fLmAmbient;
    Face                 fFace[2];
    std::vector<RnrLamp> fLamps;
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
    TString               fImage;     // The colour texture's file; empty for none.
    Int_t                 fEnv, fTexels; // As RnrTexture's.
    Float_t               fUV[4];     // U and V's scale, then offset.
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
  std::map<Int_t, Label> mLabels;
  std::vector<Object>    mObjects;
  std::map<TString, TString> mIncludes; // Mesh file to its comment.
  std::set<TString>      mChecked;      // Mesh files known to exist in this render.
  std::vector<TString>   mSkipped;
  // By address; hashed again only when the stamp moves. A mesh deleted and another made at its address
  // with an equal stamp would be taken for it.
  std::map<const REveRenderData*, MeshFile> mMeshes;
  // By texture and stamp: the image file in meshes/, empty when it could not be written.
  std::map<std::pair<const RnrTexture*, TimeStamp_t>, TString> mImages;
  std::atomic<ULong64_t> mFramesWritten;

  Label&          label(const ResExtensa& rex, const RnrLabelState& st);
  const MeshFile& mesh_file(const ResExtensa& rex);
  TString         include_mesh(const MeshFile& m, const REveRenderData& rd, bool flat);
  bool            write_mesh(const TString& path, const TString& id, const MeshFile& m,
                             const REveRenderData& rd, bool normals, bool flat);
  const TString&  image_file(const RnrTexture& t);
  // A face's colour and transmit, as its pigment has them, and its finish.
  void            face_parts(const Label& L, Int_t face, const Object& o, TString& notes, Double_t* rgbt,
                             TString& finish);
  TString         face_texture(const Label& L, Int_t face, const Object& o, TString& notes);
  // The texture of a face with the object's colour texture, by its env; empty to write the face untextured.
  TString         image_texture(const Label& L, Int_t face, const Object& o, TString& notes);
  // The body of GledTex(C), a face's texture with the colour C, <r, g, b, a>, where face_texture has the object's.
  TString         colour_texture(const Label& L, Int_t face, const Object& o);
  void            write_lamp(FILE* f, const RnrLamp& l, const Double_t* centre, Label& L);
  void            write_points(FILE* f, const Label& L, const Object& o);
  void            write_label(FILE* f, Int_t id, Label& L);
  bool            write_scene(const TString& path);
};

} // endnamespace gled

#endif
