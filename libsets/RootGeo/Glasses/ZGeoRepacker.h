// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef RootGeo_ZGeoRepacker_H
#define RootGeo_ZGeoRepacker_H

#include <Glasses/ZGlass.h>
#include <Glasses/ZGeoNode.h>

class TGeoManager;
class TGeoShape; class TGeoVolume; class TGeoNode;
#include <unordered_map>

namespace gled {

class TGeoShapeExtract;

class ZGeoRepacker : public ZGlass
{
  MAC_RNR_FRIENDS(ZGeoRepacker);

private:
  void _init();

protected:
#ifndef __CINT__
  typedef std::unordered_map<TObject*, int>            foo_t;
  typedef std::unordered_map<TObject*, int>::iterator  foo_i;

#define _PAIN_(X) \
  foo_t mh ## X; \
  bool Has ## X(TObject* o) { foo_i i=mh ## X.find(o); return i!=mh ## X.end();} \
  void Put ## X(TObject* o) { mh ## X[o]++; } \
  int  Get ## X(TObject* o) { return mh ## X[o]; }

  _PAIN_(Shape);
  _PAIN_(Volume);
  //  _PAIN_(Node);

#undef _PAIN_
#endif

  TGeoManager*    mSrcGeo;  //!
  TGeoManager*    mNeoGeo;  //!

  ZLink<ZGeoNode> mRoot;    // X{gS} L{}
  TString         mOutFile; // X{GS} 7 Textor()

  void repack_geometry(ZGeoNode* zgnode, TGeoVolume* parent_volume);

  TGeoShapeExtract* dump_shape_tree(ZGeoNode* zgnode, TGeoShapeExtract* parent);

public:
  ZGeoRepacker(const Text_t* n="ZGeoRepacker", const Text_t* t=0) :
    ZGlass(n,t) { _init(); }

  void RepackGeometry(); // X{Ed} 7 MButt()
  void DumpShapeTree(const Text_t* name="Gentle");  // X{Ed} 7 MCWButt()

#include "ZGeoRepacker.h7"
  ClassDef(ZGeoRepacker, 1);
}; // endclass ZGeoRepacker

} // endnamespace gled

#endif
