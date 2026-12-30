// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Var1_TringulaTester_H
#define Var1_TringulaTester_H

#include <Glasses/ZNode.h>

#include <Opcode/Opcode.h>

namespace gled {

class Tringula;
class TSPupilInfo;

class TringulaTester : public ZNode
{
  MAC_RNR_FRIENDS(TringulaTester);

private:
  void _init();

protected:
  ZLink<Tringula>         mTringula;    // X{GS} L{a}

  Bool_t                  bRnrRay;      // X{GS}   7 Bool(-join=>1)
  Float_t                 mRayLen;      // X{GS}   7 Value(-range=>[0,10000,1,100])
  HVectorD                mRayPos;      // X{GSRr} 7 HVectorD()
  HVectorD                mRayDir;      // X{GSRr} 7 HVectorD()
  Opcode::CollisionFaces  mRayColFaces; //!

  Bool_t                  bRnrItsLines; // X{GS} 7 Bool() Intersection lines
  std::vector<Opcode::Segment> mItsLines;    //!

public:
  TringulaTester(const Text_t* n="TringulaTester", const Text_t* t=0);
  virtual ~TringulaTester();

  void SetRayVectors(const HVectorD& pos, const HVectorD& dir);

  void RayCollideTerrain(); // X{ED} 7 MButt()

  void FullBoxPrunning(Bool_t accumulate=false, Bool_t verbose=false);   // X{ED} 7 MCWButt()

#include "TringulaTester.h7"
  ClassDef(TringulaTester, 1);
}; // endclass TringulaTester

} // endnamespace gled

#endif
