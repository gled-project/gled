// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef Gled_ZNode_GL_Rnr
#define Gled_ZNode_GL_Rnr

#include <Glasses/ZNode.h>
#include <Rnr/GL/ZGlass_GL_Rnr.h>
#include <RnrBase/PMSEntry.h>

namespace gled {
class RnrDriver;
namespace GLTextNS { struct SdfText; }

class ZNode_GL_Rnr : public ZGlass_GL_Rnr
{
  void _init();
protected:
  ZNode*        mNode;
  TimeStamp_t   mStampTrans;

  PMSEntry      mPMSE;

  bool          bNormP;
  bool          bNormWasOffP;
  Float_t       mExDOM;

  // The name label's meshes, made at its first draw as renderables, and its top left corner from the anchor in
  // pixels.
  GLTextNS::SdfText *mLabel;
  Float_t            mLabelCorner[2];
  // The name label anchored at the node's origin, as GLTextNS::RnrTextBar draws it; false to draw it the old way.
  bool fabricate_label(RnrDriver* rd, const TString& name);

public:
  ZNode_GL_Rnr(ZNode* n) : ZGlass_GL_Rnr(n), mNode(n), mStampTrans(0)
  { _init(); }
  virtual ~ZNode_GL_Rnr();

  virtual void PreDraw(RnrDriver* rd);
  virtual void PostDraw(RnrDriver* rd);
  // A plain node draws nothing, so Fabricate returns true and the driver skips Draw. A derived renderer without a
  // Fabricate of its own draws by its Draw.
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass ZNode_GL_Rnr

} // endnamespace gled

#endif
