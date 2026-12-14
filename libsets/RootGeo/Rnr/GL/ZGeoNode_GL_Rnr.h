// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef RootGeo_ZGeoNode_GL_RNR_H
#define RootGeo_ZGeoNode_GL_RNR_H

#include <Glasses/ZGeoNode.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>
#include <Stones/GeoUserData.h>

#include <memory>

namespace gled {

struct GeoRexMeshes;

class ZGeoNode_GL_Rnr : public ZNode_GL_Rnr {
private:
  void _init();

protected:
  ZGeoNode*                     mZGeoNode;
  std::shared_ptr<GeoRexMeshes> mRexMeshes; // The arrays of the node's GeoMesh, shared by the nodes of its volume.

public:
  ZGeoNode_GL_Rnr(ZGeoNode* idol) : ZNode_GL_Rnr(idol), mZGeoNode(idol) { _init(); }

  virtual void Draw(RnrDriver* rd);
  // The faces, or their edges when the label draws faces as lines; false below alpha 1, which Draw blends in place.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass ZGeoNode_GL_Rnr

} // endnamespace gled

#endif
