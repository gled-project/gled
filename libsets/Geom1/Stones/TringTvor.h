// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Geom1_TringTvor_H
#define Geom1_TringTvor_H

#include <Gled/GledTypes.h>

namespace gled {

class TringTvor
{
private:
  void _init();

public:

  Int_t                mNVerts;
  Int_t                mNTrings;

  // Default normal, color, texture modes.

  enum Mode_e { M_None, M_PerVertex, M_PerTriangle };

  Mode_e               mNormalMode;
  Mode_e               mColorMode;
  Mode_e               mTextureMode;

  // Vertex data

  std::vector<Float_t> mVerts;  // Vertex coordinates, 3*mNVert
  std::vector<Float_t> mNorms;  // Normals, 3*mNVert
  std::vector<UChar_t> mCols;   // RGBA color, 4*mNVert
  std::vector<Float_t> mTexs;   // Texture coordinates, 2*mNVert

  bool HasNorms() { return ! mNorms.empty(); }
  bool HasCols()  { return ! mCols .empty(); }
  bool HasTexs()  { return ! mTexs .empty(); }

  void MakeNorms() { mNorms.resize(3*mNVerts); }
  void MakeCols()  { mCols .resize(4*mNVerts); }
  void MakeTexs()  { mTexs .resize(2*mNVerts); }

  void AssertNorms() { if ( ! HasNorms()) MakeNorms(); }
  void AssertCols()  { if ( ! HasCols())  MakeCols();  }
  void AssertTexs()  { if ( ! HasTexs())  MakeTexs();  }

  void WipeVerts() { std::vector<Float_t> v; mVerts.swap(v); }
  void WipeNorms() { std::vector<Float_t> v; mNorms.swap(v); }
  void WipeCols()  { std::vector<UChar_t> v; mCols.swap(v);  }
  void WipeTexs()  { std::vector<Float_t> v; mTexs.swap(v);  }

  Int_t    NVerts() { return mNVerts;    }
  Float_t* Verts()  { return &mVerts[0]; }
  Float_t* Norms()  { return &mNorms[0]; }
  UChar_t* Cols()   { return mCols.data(); }
  Float_t* Texs()   { return mTexs.data(); }

  Float_t* Vertex(Int_t i)  { return &(mVerts[3*i]); }
  Float_t* Normal(Int_t i)  { return &(mNorms[3*i]); }
  UChar_t* Color(Int_t i)   { return &(mCols[4*i]);  }
  Float_t* Texture(Int_t i) { return &(mTexs[2*i]);  }

  // Triangle data

  std::vector<Int_t>   mTrings;       // Vertex-indices of triangles, 3*mNTrings
  std::vector<Float_t> mTringNorms;   // Triangle normals, 3*mNTrings
  std::vector<UChar_t> mTringCols;    // Triangle colors, 4*mNTrings
  std::vector<Float_t> mTringTexs;    // Triangle texture coords, 6*mNTrings

  Bool_t HasTringNorms()  { return ! mTringNorms.empty(); }
  Bool_t HasTringCols()   { return ! mTringCols .empty(); }
  Bool_t HasTringTexs()   { return ! mTringTexs .empty(); }

  void MakeTringNorms()   { mTringNorms.resize(3*mNTrings); }
  void MakeTringCols()    { mTringCols .resize(4*mNTrings); }
  void MakeTringTexs()    { mTringTexs .resize(6*mNTrings); }

  void AssertTringNorms() { if ( ! HasTringNorms()) MakeTringNorms(); }
  void AssertTringCols()  { if ( ! HasTringCols())  MakeTringCols();  }
  void AssertTringTexs()  { if ( ! HasTringTexs())  MakeTringTexs();  }

  void WipeTrings()     { std::vector<Int_t>   v; mTrings.swap(v);     }
  void WipeTringNorms() { std::vector<Float_t> v; mTringNorms.swap(v); }
  void WipeTringCols()  { std::vector<UChar_t> v; mTringCols.swap(v);  }
  void WipeTringTexs()  { std::vector<Float_t> v; mTringTexs.swap(v);  }

  Int_t    NTrings()    { return mNTrings;        }
  Int_t*   Trings()     { return &mTrings[0];     }
  Float_t* TringNorms() { return &mTringNorms[0]; }
  UChar_t* TringCols()  { return mTringCols.data(); }
  Float_t* TringTexs()  { return mTringTexs.data(); }

  Int_t*   Triangle(Int_t i)       { return &mTrings[3*i];     }
  Float_t* TriangleNormal(Int_t i) { return &mTringNorms[3*i]; }
  UChar_t* TriangleColor(Int_t i)  { return &mTringCols[4*i];  }
  Float_t* TriangleTexture(Int_t i){ return &mTringTexs[6*i];  }

  Bool_t   TriangleOtherVertices(Int_t t, Int_t v, Int_t& v_prev, Int_t& v_next);

  // Bounding-box stuff

  Bool_t   mBBoxOK;
  Float_t  mMinMaxBox[6];
  Float_t  mCtrExtBox[6];
  Float_t  mMaxVertexDistance; // Maximum distance of any vertex from the origin.
  Float_t  mBBoxHalfDiagonal;  // Half-length of bounding-box diagonal.
  Float_t  mMinEdgeLen;
  Float_t  mMaxEdgeLen;

  // Triangle strip data

  Int_t    mNStripEls;    //! Number of trianlge strip vertices (= 2*n-strips + n-of-triangles).
  Int_t*   mStripEls;     //! [mNStripEls] Vertex indices for all strips.
  Int_t*   mStripTrings;  //! [mNStripEls] Indices of triangles belonging to strip vertices, mNStripEls (first two triangles of each strip are not used). Needed for flat shading.
  Int_t    mNStrips;      //! Number of trianlge strips.
  Int_t**  mStripBegs;    //! [mNStrips] Pointers to strip beginnings into mStripEls, needed for glMultiDrawElements.
  Int_t*   mStripLens;    //! [mNStrips] Lengths of strips.

  Bool_t   HasTrianlgeStrips() const { return mNStripEls != 0; }

  // Patches: runs of triangles, contiguous after MakePatches(), with the
  // bounds a renderer culls them by.

  struct Patch
  {
    Int_t   fFirstT, fNT;          // triangles [fFirstT, fFirstT + fNT)
    Int_t   fMinV, fMaxV;          // the vertices they use, inclusive
    Int_t   fFirstStrip, fNStrips; // into mStripBegs and mStripLens, when strips exist
    Float_t fCtrExt[6];            // box: centre, half-extents
    Float_t fConeAxis[3];          // unit; the normals by the winding lie around it
    Float_t fConeSin;              // sin of the half-angle; 1 for 90 degrees or more
  };

  struct PatchNode
  {
    Int_t   fFirstPatch, fNPatches;
    Int_t   fChild[2];             // node indices; -1 for a node of one patch
    Int_t   fFirstT, fNT;
    Int_t   fMinV, fMaxV;
    Float_t fCtrExt[6];
    Float_t fConeAxis[3];
    Float_t fConeSin;
  };

  std::vector<Patch>     mPatches;    //!
  std::vector<PatchNode> mPatchNodes; //! the root is 0; empty without a tree
  UInt_t                 mPatchStamp; //! new with each MakePatches() and WipePatches(); 0 for never

  Bool_t HasPatches() const { return ! mPatches.empty(); }

  // --------------------------------------------------------------

  TringTvor();
  TringTvor(Int_t nv, Int_t nt);
  TringTvor(Int_t nv, Int_t nt, Mode_e normal, Mode_e color, Mode_e texture);
  TringTvor(Int_t nv, Int_t nt, Bool_t smoothp, Bool_t colp=false, Bool_t texp=false);
  ~TringTvor();

  void Reset(Int_t nv, Int_t nt);
  void Reset(Int_t nv, Int_t nt, Mode_e normal, Mode_e color, Mode_e texture);

  void MakePrimaryArrays();
  void DeletePrimaryArrays();
  void MakeSecondaryArrays();
  void DeleteSecondaryArrays();

  void SetNormalMode(Mode_e mode)  { mNormalMode  = mode; }
  void SetColorMode(Mode_e mode)   { mColorMode   = mode; }
  void SetTextureMode(Mode_e mode) { mTextureMode = mode; }

  Int_t AddVertices(Int_t nv);
  Int_t AddTriangles(Int_t nt);

  void SetVertex(Int_t i, Float_t x, Float_t y, Float_t z)
  { Float_t* v = Vertex(i); v[0] = x; v[1] = y; v[2] = z; }
  void SetVertex(Int_t i, const Float_t q[3])
  { Float_t* v = Vertex(i); v[0] = q[0]; v[1] = q[1]; v[2] = q[2]; }
  void SetNormal(Int_t i, Float_t x, Float_t y, Float_t z)
  { Float_t* v = Normal(i); v[0] = x; v[1] = y; v[2] = z; }
  void SetTriangle(Int_t i, Int_t v0, Int_t v1, Int_t v2)
  { Int_t* t = Triangle(i); t[0] = v0; t[1] = v1; t[2] = v2; }
  void SetTriangleNormal(Int_t i, Float_t x, Float_t y, Float_t z)
  { Float_t* v = TriangleNormal(i); v[0] = x; v[1] = y; v[2] = z; }
  void SetTriangleColor(Int_t i, UChar_t r, UChar_t g, UChar_t b, UChar_t a=255)
  { UChar_t* c = TriangleColor(i); c[0] = r; c[1] = g; c[2] = b; c[3] = a; }
  void SetTriangleTexture(Int_t i, Float_t u0, Float_t v0, Float_t u1, Float_t v1, Float_t u2, Float_t v2)
  { Float_t* t = TriangleTexture(i); t[0] = u0; t[1] = v0; t[2] = u1; t[3] = v1; t[4] = u2; t[5] = v2; }

  void CalculateBoundingBox();
  void AssertBoundingBox() { if (mBBoxOK == false) CalculateBoundingBox(); }

  Float_t GetMaxVertexDistance()    const { return mMaxVertexDistance; }
  Float_t BoundingBoxDiagonal()     const { return 2.0f * mBBoxHalfDiagonal; }
  Float_t BoundingBoxHalfDiagonal() const { return mBBoxHalfDiagonal; }
  Float_t BoundingBoxXYArea()       const;
  Float_t BoundingBoxVolume()       const;
  Float_t GetMinEdgeLen()           const { return mMinEdgeLen; }
  Float_t GetMaxEdgeLen()           const { return mMaxEdgeLen; }

  Float_t CalculateTriangleNormal(Int_t ti, Float_t normal[3]);
  Float_t CalculateTriangleNormalAndCog(Int_t ti, Float_t normal[3], Float_t cog[3]);

  void GenerateTriangleNormals();
  void GenerateTriangleNormalsAndColors(void (*foo)(Float_t*, UChar_t*, void*),
                                        void* ud);

  void GenerateTriangleColorsFromVertexColors();
  void GenerateTriangleColorsFromVertexColors(UChar_t* VCA, UChar_t* TCA);
  void GenerateTriangleColorsFromVertexColors(std::set<Int_t>& triangles);
  void GenerateTriangleColorsFromVertexColors(std::set<Int_t>& triangles, UChar_t* VCA, UChar_t* TCA);

  void GenerateTriangleColorsFromTriangleStrips();

  void GenerateVertexNormals();

  // Helper function for determining vertex connectivity
  void  FindTrianglesPerVertex(std::vector<Int_t>* trings_per_vert);
  Int_t FindNeighboursPerVertex(std::vector<Int_t>* neighbours);

  // Triangle strips, patch by patch when there are patches.
  void GenerateTriangleStrips(Int_t max_verts=128);
  void DeleteTriangleStrips();

  // Reorders triangles by tring_patch and vertices by first use, deleting strips.
  // tree nodes need fFirstPatch, fNPatches and fChild; the rest is filled in.
  void MakePatches(const std::vector<Int_t>& tring_patch, Int_t n_patches,
                   const std::vector<PatchNode>* tree = nullptr);
  void WipePatches();

  // Export
  void ExportPovMesh(std::ostream& o, Bool_t smoothp=false);

  // FUQ (frequently used queries)
  Float_t SqrDistanceToVertex(Int_t vi, const Float_t p[3]);
  Float_t SqrLen(const Float_t a[3], const Float_t b[3]);
  void    SqrMinMaxEdgeLen(Int_t ti, Float_t& min, Float_t& max);

  // ----------------------------------------------------------------

  ClassDefNV(TringTvor, 1); // Tvor of triangles, a triangle mesh.
}; // endclass TringTvor


/**************************************************************************/
// Inlines
/**************************************************************************/

inline Bool_t TringTvor::TriangleOtherVertices(Int_t t, Int_t v,
                                               Int_t& v_prev, Int_t& v_next)
{
  // Find other two vertices (than v) in triangle t.
  // If you do: e1 = v_prev - v, e2 = v_next - v, then: e2 x e1 points
  // in the normal direction.

  Int_t * T = Triangle(t);
  if (T[0] == v) { v_prev = T[2]; v_next = T[1]; return true; }
  if (T[1] == v) { v_prev = T[0]; v_next = T[2]; return true; }
  if (T[2] == v) { v_prev = T[1]; v_next = T[0]; return true; }
  return false;
}

inline Float_t TringTvor::SqrDistanceToVertex(Int_t vi, const Float_t p[3])
{
  // Returns square distance from vertex vi to fiven point p.

  const Float_t* v = Vertex(vi);
  const Float_t dx = p[0] - v[0], dy = p[1] - v[1], dz = p[2] - v[2];
  return dx*dx + dy*dy + dz*dz;
}

inline Float_t TringTvor::SqrLen(const Float_t a[3], const Float_t b[3])
{
  // Returns square length of line between a and b.

  Float_t c[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
  return c[0]*c[0] + c[1]*c[1] + c[2]*c[2];
}

inline void TringTvor::SqrMinMaxEdgeLen(Int_t ti, Float_t& min, Float_t& max)
{
  // Stores min and max edge lengths into the passed refs.

  const Int_t    *t   = Triangle(ti);
  const Float_t *v[3] = { Vertex(t[0]), Vertex(t[1]), Vertex(t[2]) };
  const float ab = SqrLen(v[0], v[1]);
  const float ac = SqrLen(v[0], v[2]);
  const float bc = SqrLen(v[1], v[2]);

  if (ab > ac) { min = ac; max = ab; }
  else         { min = ab; max = ac; }

  if (bc > max)      max = bc;
  else if (bc < min) min = bc;
}

} // endnamespace gled

#endif
