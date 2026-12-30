// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_HTrans_H
#define GledCore_HTrans_H

#include <Rtypes.h>
#include <TMath.h>

#include <ostream>

namespace Opcode
{
  class Point;
  class Matrix4x4;
}


namespace gled {

template<class TT> class HTrans;

//==============================================================================
// HVector -- a simple 3D vector
//==============================================================================

template<class TT>
class HVector
{
public:
  TT x, y, z;

  HVector() : x(0), y(0), z(0) {}
  HVector(const Float_t* p)  : x(p[0]), y(p[1]), z(p[2]) {}
  HVector(const Double_t* p) : x(p[0]), y(p[1]), z(p[2]) {}
  HVector(TT _x, TT _y, TT _z) : x(_x), y(_y), z(_z) {}

  operator const TT*() const { return &x; }
  operator       TT*()       { return &x; }

  const TT* Arr() const { return &x; }
        TT* Arr()       { return &x; }

  TT  operator [] (Int_t idx) const { return (&x)[idx]; }
  TT& operator [] (Int_t idx)       { return (&x)[idx]; }

  void Set(TT _x, TT _y, TT _z) { x = _x; y = _y; z = _z; }
  void Set(const Float_t* p)    { x = p[0]; y = p[1]; z = p[2]; }
  void Set(const Double_t* p)   { x = p[0]; y = p[1]; z = p[2]; }
  void Zero()                   { x = y = z = 0; }

  HVector& Neg() { x = -x; y = -y; z = -z; return *this; }

  HVector& Add(TT _x, TT _y, TT _z) { x += _x; y += _y; z += _z; return *this; }

  HVector& operator+=(const HVector& a)   { x += a.x;  y += a.y;  z += a.z;  return *this; }
  HVector& operator+=(const Float_t*  v) { x += v[0]; y += v[1]; z += v[2]; return *this; }
  HVector& operator+=(const Double_t* v) { x += v[0]; y += v[1]; z += v[2]; return *this; }

  HVector& operator-=(const HVector& a)   { x -= a.x;  y -= a.y;  z -= a.z;  return *this; }
  HVector& operator-=(const Float_t*  v) { x -= v[0]; y -= v[1]; z -= v[2]; return *this; }
  HVector& operator-=(const Double_t* v) { x -= v[0]; y -= v[1]; z -= v[2]; return *this; }

  HVector& operator*=(TT f) { x *= f; y *= f; z *= f; return *this; }
  HVector& operator/=(TT d) { return operator*=(1/d); }

  TT Dot(const HVector& v)   const { return x*v.x  + y*v.y  + z*v.z;  }
  TT Dot(const Float_t* v)  const { return x*v[0] + y*v[1] + z*v[2]; }
  TT Dot(const Double_t* v) const { return x*v[0] + y*v[1] + z*v[2]; }

  TT SquareMagnitude() const { return x*x + y*y + z*z; }
  TT Magnitude()       const { return TMath::Sqrt(SquareMagnitude()); }
  TT Mag2()            const { return x*x + y*y + z*z; }
  TT Mag()             const { return TMath::Sqrt(SquareMagnitude()); }

  TT   Perp2() const { return x*x + y*y; }
  TT   Perp()  const { return TMath::Sqrt(Perp2()); }

  TT   Phi()      const { return TMath::ATan2(y, x); }
  TT   Theta()    const { return TMath::ATan2(Perp(), z); }
  TT   CosTheta() const { TT m = Mag(); return m == 0 ? 1 : z / m; }
  TT   Eta()      const;

  TT Normalize(TT length=1);

  TT SquareDistance(const HVector& v) const;
  TT Distance(const HVector& v) const;

  HVector& Cross(const HVector& a, const HVector& b);
  HVector Cross(const HVector& b) const;

  HVector Orthogonal() const;
  void    OrthoNormBase(HVector& a, HVector& b) const;

  void Print() const;

  // No ClassDef
};

template<class TT>
std::ostream& operator<<(std::ostream& s, const HVector<TT>& t);

//------------------------------------------------------------------------------

template<typename TT>
inline TT HVector<TT>::SquareDistance(const HVector& b) const
{
   return ((x - b.x) * (x - b.x) +
           (y - b.y) * (y - b.y) +
           (z - b.z) * (z - b.z));
}

template<typename TT>
inline TT HVector<TT>::Distance(const HVector& b) const
{
  return TMath::Sqrt(SquareDistance(b));
}

template<typename TT>
HVector<TT> HVector<TT>::Cross(const HVector<TT>& b) const
{
  return HVector<TT>(y * b.z - z * b.y,
                    z * b.x - x * b.z,
                    x * b.y - y * b.x);
}

template<typename TT>
HVector<TT>& HVector<TT>::Cross(const HVector<TT>& a, const HVector<TT>& b)
{
  x = a.y * b.z - a.z * b.y;
  y = a.z * b.x - a.x * b.z;
  z = a.x * b.y - a.y * b.x;
  return *this;
}

//------------------------------------------------------------------------------

template<typename TT>
inline HVector<TT> operator+(const HVector<TT>& a, const HVector<TT>& b)
{
   HVector<TT> r(a);
   return r += b;
}

template<typename TT>
inline HVector<TT> operator-(const HVector<TT>& a, const HVector<TT>& b)
{
   HVector<TT> r(a);
   return r -= b;
}

template<typename TT>
inline HVector<TT> operator*(const HVector<TT>& a, TT b)
{
   HVector<TT> r(a);
   return r *= b;
}

template<typename TT>
inline HVector<TT> operator*(TT b, const HVector<TT>& a)
{
   HVector<TT> r(a);
   return r *= b;
}

template<typename TT>
inline HVector<TT> operator/(const HVector<TT>& a, TT b)
{
   HVector<TT> r(a);
   return r /= b;
}

//------------------------------------------------------------------------------
// HVectorF
//------------------------------------------------------------------------------

class HVectorF : public HVector<Float_t>
{
  typedef HVector<Float_t> TP;

public:
  HVectorF() : TP() {}
  HVectorF(const Float_t* p)  : TP(p) {}
  HVectorF(const Double_t* p) : TP(p) {}
  HVectorF(Float_t _x, Float_t _y, Float_t _z) : TP(_x, _y, _z) {}
  template <typename OO>
  HVectorF(const HVector<OO>& v) : TP(v.x, v.y, v.z) {}

  operator Opcode::Point* () { return  (Opcode::Point*) &x; }
  operator Opcode::Point& () { return *(Opcode::Point*) &x; }
  operator const Opcode::Point* () const { return  (Opcode::Point*) &x; }
  operator const Opcode::Point& () const { return *(Opcode::Point*) &x; }

  ClassDefNV(HVectorF, 1); // Simple, streamable 3D vector.
};

//------------------------------------------------------------------------------
// HVectorD
//------------------------------------------------------------------------------

class HVectorD : public HVector<Double_t>
{
  typedef HVector<Double_t> TP;

public:
  HVectorD() : TP() {}
  HVectorD(const Float_t* p)  : TP(p) {}
  HVectorD(const Double_t* p) : TP(p) {}
  HVectorD(Double_t _x, Double_t _y, Double_t _z) : TP(_x, _y, _z) {}
  template <typename OO>
  HVectorD(const HVector<OO>& v) : TP(v.x, v.y, v.z) {}

  ClassDefNV(HVectorD, 1); // Simple, streamable 3D vector.
};


//==============================================================================
// HVector4 -- a 3D vector with a fourth component, t
//==============================================================================

template<class TT>
class HVector4 : public HVector<TT>
{
  typedef HVector<TT> TP;

public:
  TT t;

  HVector4() : TP(), t(0) {}
  HVector4(TT _x, TT _y, TT _z, TT _t=0) : TP(_x, _y, _z), t(_t) {}
  template <typename OO>
  HVector4(const HVector<OO>& v, TT _t) : TP(v.x, v.y, v.z), t(_t) {}

  void Set(TT _x, TT _y, TT _z, TT _t) { TP::Set(_x, _y, _z); t = _t; }

  HVector4& operator*=(TT f)              { TP::operator*=(f); t *= f;   return *this; }
  HVector4& operator/=(TT d)              { return operator*=(1/d); }
  HVector4& operator+=(const HVector4& a) { TP::operator+=(a); t += a.t; return *this; }
  HVector4& operator-=(const HVector4& a) { TP::operator-=(a); t -= a.t; return *this; }

  HVector4& Neg() { TP::Neg(); t = -t; return *this; }

  bool operator==(const HVector4& a) const
  { return this->x == a.x && this->y == a.y && this->z == a.z && t == a.t; }

  // No ClassDef
};

// HVector's free operators accept an HVector4 and drop t; these keep it.
template<class TT>
inline HVector4<TT> operator+(const HVector4<TT>& a, const HVector4<TT>& b)
{
  return HVector4<TT>(a.x + b.x, a.y + b.y, a.z + b.z, a.t + b.t);
}

template<class TT>
inline HVector4<TT> operator-(const HVector4<TT>& a, const HVector4<TT>& b)
{
  return HVector4<TT>(a.x - b.x, a.y - b.y, a.z - b.z, a.t - b.t);
}

template<class TT>
inline HVector4<TT> operator*(const HVector4<TT>& a, TT b)
{
  return HVector4<TT>(a.x * b, a.y * b, a.z * b, a.t * b);
}

template<class TT>
inline HVector4<TT> operator*(TT b, const HVector4<TT>& a)
{
  return HVector4<TT>(a.x * b, a.y * b, a.z * b, a.t * b);
}

template<class TT>
inline HVector4<TT> operator/(const HVector4<TT>& a, TT b)
{
  return a * (1 / b);
}

//------------------------------------------------------------------------------
// HVector4F
//------------------------------------------------------------------------------

class HVector4F : public HVector4<Float_t>
{
  typedef HVector4<Float_t> TP;

public:
  HVector4F() : TP() {}
  HVector4F(Float_t _x, Float_t _y, Float_t _z, Float_t _t=0) : TP(_x, _y, _z, _t) {}
  template <typename OO>
  HVector4F(const HVector<OO>& v, Float_t _t) : TP(v, _t) {}
  template <typename OO>
  HVector4F(const HVector4<OO>& v) : TP(v.x, v.y, v.z, v.t) {}

  ClassDefNV(HVector4F, 1); // Simple, streamable 4D vector.
};

//------------------------------------------------------------------------------
// HVector4D
//------------------------------------------------------------------------------

class HVector4D : public HVector4<Double_t>
{
  typedef HVector4<Double_t> TP;

public:
  HVector4D() : TP() {}
  HVector4D(Double_t _x, Double_t _y, Double_t _z, Double_t _t=0) : TP(_x, _y, _z, _t) {}
  template <typename OO>
  HVector4D(const HVector<OO>& v, Double_t _t) : TP(v, _t) {}
  template <typename OO>
  HVector4D(const HVector4<OO>& v) : TP(v.x, v.y, v.z, v.t) {}

  ClassDefNV(HVector4D, 1); // Simple, streamable 4D vector.
};


//==============================================================================
// HTrans -- 3D transformation in generalised coordinates
//==============================================================================

template<class TT>
class HTrans
{
protected:
  TT       M[16];

public:
  HTrans();
  HTrans(const HTrans& z);
  HTrans(const Float_t*  x);
  HTrans(const Double_t* x);

  operator const TT*() const { return M; }
  operator       TT*()       { return M; }


  // Element access

  TT* Array() { return M; }      const TT* Array() const { return M; }
  TT* ArrX()  { return M; }      const TT* ArrX()  const { return M; }
  TT* ArrY()  { return M +  4; } const TT* ArrY()  const { return M +  4; }
  TT* ArrZ()  { return M +  8; } const TT* ArrZ()  const { return M +  8; }
  TT* ArrT()  { return M + 12; } const TT* ArrT()  const { return M + 12; }

  TT  operator[](Int_t i) const { return M[i]; }
  TT& operator[](Int_t i)       { return M[i]; }

  TT  CM(Int_t i, Int_t j) const { return M[4*j + i]; }
  TT& CM(Int_t i, Int_t j)       { return M[4*j + i]; }

  TT  operator()(Int_t i, Int_t j) const { return M[4*j + i - 5]; }
  TT& operator()(Int_t i, Int_t j)       { return M[4*j + i - 5]; }


  // General operations

  void UnitTrans();
  void UnitRot();
  void SetTrans(const HTrans& t);
  void SetFromArray(const Float_t*  arr);
  void SetFromArray(const Double_t* arr);
  void SetupRotation(Int_t i, Int_t j, TT f);

  TT   Norm3Column(Int_t col);
  TT   Orto3Column(Int_t col, Int_t ref);
  TT   OrtoNorm3Column(Int_t col, Int_t ref);
  void OrtoNorm3();
  void SetBaseVecViaCross(Int_t i);

  void Transpose();
  void TransposeRotationPart();
  TT   Invert();
  TT   InvertWithoutRow4();

  void MultLeft(const HTrans& t);
  void MultRight(const HTrans& t);
  void operator*=(const HTrans& t) { MultRight(t); }

  HTrans operator*(const HTrans& t);

  void MultLeft3x3(const TT* m);
  void MultRight3x3(const TT* m);

  void MultLeft3x3transposed(const TT* m);
  void MultRight3x3transposed(const TT* m);

  // Move & Rotate

  void MoveLF(Int_t ai, TT amount);
  void Move3LF(TT x, TT y, TT z);
  void RotateLF(Int_t i1, Int_t i2, TT amount);

  void MovePF(Int_t ai, TT amount);
  void Move3PF(TT x, TT y, TT z);
  void RotatePF(Int_t i1, Int_t i2, TT amount);

  void Move(const HTrans& a, Int_t ai, TT amount);
  void Move3(const HTrans& a, TT x, TT y, TT z);
  void Rotate(const HTrans& a, Int_t i1, Int_t i2, TT amount);


  // Base-vector interface

  void SetBaseVec(Int_t b, TT x, TT y, TT z)
  { TT* C = M + 4*--b; C[0] = x; C[1] = y; C[2] = z; }

  template <typename OO>
  void SetBaseVec(Int_t b, const HVector<OO>& v)
  { SetBaseVec(b, v.x, v.y, v.z); }

  void SetBaseVec(Int_t b, Float_t* x)
  { TT* C = M + 4*--b; C[0] = x[0]; C[1] = x[1]; C[2] = x[2]; }

  void SetBaseVec(Int_t b, Double_t* x)
  { TT* C = M + 4*--b; C[0] = x[0]; C[1] = x[1]; C[2] = x[2]; }

  TT*       PtrBaseVec(Int_t b)       { return &M[4*(b-1)]; }
  const TT* PtrBaseVec(Int_t b) const { return &M[4*(b-1)]; }
  TT*       PtrBaseVecX()             { return &M[0]; }
  const TT* PtrBaseVecX()       const { return &M[0]; }
  TT*       PtrBaseVecY()             { return &M[4]; }
  const TT* PtrBaseVecY()       const { return &M[4]; }
  TT*       PtrBaseVecZ()             { return &M[8]; }
  const TT* PtrBaseVecZ()       const { return &M[8]; }

  HVector<TT> GetBaseVec(Int_t b) const
  { const TT* C = M + 4*--b; return HVector<TT>(C[0], C[1], C[2]); }

  void GetBaseVec(Int_t b, Float_t* x) const
  { const TT* C = M + 4*--b; x[0] = C[0], x[1] = C[1], x[2] = C[2]; }

  void GetBaseVec(Int_t b, Double_t* x) const
  { const TT* C = M + 4*--b; x[0] = C[0], x[1] = C[1], x[2] = C[2]; }


  // Position interface (can also use base-vec with idx 4)

  void SetPos(TT x, TT y, TT z) { M[12] = x; M[13] = y; M[14] = z; }
  template <typename OO>
  void SetPos(const HVector<OO>& v) { SetPos(v.x,   v.y,   v.z);   }
  void SetPos(const Float_t* x)    { SetPos(x[0],  x[1],  x[2]);  }
  void SetPos(const Double_t* x)   { SetPos(x[0],  x[1],  x[2]);  }
  void SetPos(const HTrans& t)     { SetPos(t[12], t[13], t[14]); }

  void GetPos(TT& x, TT& y, TT& z) const { x = M[12]; y = M[13]; z = M[14];  }
  HVector<TT> GetPos()              const { return HVector<TT>(M[12], M[13], M[14]); }
  void GetPos(Float_t* x)          const { x[0] = M[12]; x[1] = M[13]; x[2] = M[14]; }
  void GetPos(Double_t* x)         const { x[0] = M[12]; x[1] = M[13]; x[2] = M[14]; }
  TT*  PtrPos()                          { return &M[12]; }


  // Cardan angle interface

  void SetRotByAngles(Float_t a1, Float_t a2, Float_t a3);
  void SetRotByAnyAngles(Float_t a1, Float_t a2, Float_t a3, const Text_t* pat);
  void GetRotAngles(Float_t* x) const;


  // Scaling

  void Scale(TT sx, TT sy, TT sz);
  void GetScale(TT& sx, TT& sy, TT& sz) const;
  void Unscale(TT& sx, TT& sy, TT& sz);
  TT   Unscale();


  // Operations on vectors

  void MultiplyIP(HVector<TT>& v, TT w=1) const;
  void RotateIP(HVector<TT>& v) const;

  HVector<TT> Multiply(const HVector<TT>& v, TT w=1) const;
  HVector<TT> Rotate(const HVector<TT>& v) const;

  void MultiplyVec3IP(TT* in, TT w) const;
  void MultiplyVec3(const TT* in, TT w, TT* out) const;
  void RotateVec3IP(TT* in) const;
  void RotateVec3(const TT* in, TT* out) const;
  void RotateBackVec3(const TT* in, TT* out) const;

  void Print() const;

  // No ClassDef
};


template<class TT>
std::ostream& operator<<(std::ostream& s, const HTrans<TT>& t);


//------------------------------------------------------------------------------
// HTransF
//------------------------------------------------------------------------------

class HTransF : public HTrans<Float_t>
{
  typedef HTrans<Float_t> TP;

public:
  HTransF()                          : TP()  {}
  HTransF(const HTransF& z)          : TP(z) {}
  HTransF(const HTrans<Double_t>& z) : HTrans<Float_t>(z.Array()) {}
  ~HTransF() {}

  Opcode::Point& ref_base_vec(Int_t i) { return * (Opcode::Point*) PtrBaseVec(i); }
  Opcode::Point& ref_base_vec_x()      { return * (Opcode::Point*) PtrBaseVecX(); }
  Opcode::Point& ref_base_vec_y()      { return * (Opcode::Point*) PtrBaseVecY(); }
  Opcode::Point& ref_base_vec_z()      { return * (Opcode::Point*) PtrBaseVecZ(); }
  Opcode::Point& ref_pos()             { return * (Opcode::Point*) PtrPos(); }

  operator Opcode::Matrix4x4* () { return  (Opcode::Matrix4x4*)M; }
  operator Opcode::Matrix4x4& () { return *(Opcode::Matrix4x4*)M; }
  operator const Opcode::Matrix4x4* () const { return  (Opcode::Matrix4x4*)M; }
  operator const Opcode::Matrix4x4& () const { return *(Opcode::Matrix4x4*)M; }

  ClassDefNV(HTransF, 1);
};


//------------------------------------------------------------------------------
// HTransD
//------------------------------------------------------------------------------

class HTransD : public HTrans<Double_t>
{
  typedef HTrans<Double_t> TP;

public:
  HTransD() : TP() {}
  HTransD(const HTransD& z)          : TP(z) {}
  HTransD(const HTrans<Double_t>& z) : TP(z) {}
  HTransD(const HTrans<Float_t>& z)  : TP(z.Array()) {}
  ~HTransD() {}

  ClassDefNV(HTransD, 1); // Column-major 4x4 matrix for homogeneous coordinates.
};

} // endnamespace gled

#endif
