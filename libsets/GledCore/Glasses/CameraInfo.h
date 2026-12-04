// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_CameraInfo_H
#define GledCore_CameraInfo_H

#include <Glasses/ZGlass.h>
#include <Glasses/ZNode.h>

namespace gled {

class CameraInfo : public ZGlass {
  MAC_RNR_FRIENDS(CameraInfo);

public:
  enum Projection_e { P_Perspective, P_Orthographic };

private:
  void _init();

protected:
  Bool_t        bFixCameraBase;  // X{GS} 7 Bool()
  Bool_t        bFixLookAt;      // X{GS} 7 Bool()
  Bool_t        bFixUpReference; // X{GS} 7 Bool()

  ZLink<ZNode>  mCameraBase;    // X{gS} L{}

  ZLink<ZNode>  mLookAt;        // X{gS} L{}
  Float_t       mLookAtMinDist; // X{gS} 7 Value(-range=>[0,1000,1,1000])

  ZLink<ZNode>  mUpReference;   // X{gS} L{}
  UChar_t       mUpRefAxis;     // X{gS} 7 Value(-range=>[1,3,1,1], -join=>1)
  Bool_t        bUpRefLockDir;  // X{gS} 7 Bool()
  Float_t       mUpRefMinAngle; // X{gS} 7 Value(-range=>[0,90,1,100])

  Projection_e  mProjMode;      // X{GS} 7 PhonyEnum()
  Float_t       mZFov;          // X{gS} 7 Value(-width=>6, -range=>[1e-6,180,  1,1000], -join=>1)
  Float_t       mZSize;         // X{gS} 7 Value(-width=>6, -range=>[1e-6,1000, 1,1000])
  Float_t       mYFac;          // X{gS} 7 Value(-width=>6, -range=>[1e-6,1000, 1,1000], -join=>1)
  Float_t       mXDist;         // X{gS} 7 Value(-width=>6, -range=>[1e-6,1000, 1,1000])
  Float_t       mNearClip;      // X{gS} 7 Value(-width=>6, -range=>[0,1000,1,1000],-join=>1)
  Float_t       mFarClip;       // X{gS} 7 Value(-width=>6, -range=>[0,1000,1,1000])
  Float_t       mDefZFov;       // X{gS}
  Float_t       mDefZSize;      // X{gS}

public:
  CameraInfo(const Text_t* n="CameraInfo", const Text_t* t=0) :
    ZGlass(n,t) { _init(); }

  void SetupZFov (Float_t zfov);
  void SetupZSize(Float_t zsize);

#include "CameraInfo.h7"
  ClassDef(CameraInfo, 1);
}; // endclass CameraInfo


} // endnamespace gled

#endif
