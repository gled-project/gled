// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef RootGeo_ZGeoOverlap_H
#define RootGeo_ZGeoOverlap_H

#include <Glasses/ZNode.h>
#include <Glasses/ZGeoOvl.h>
#include <Stones/ZColor.h>

#include <TObject.h>
#include <TGeoNode.h>

namespace gled {

class ZGeoOvlMgr : public ZGeoNode
{
  MAC_RNR_FRIENDS(ZGeoOvlMgr);

private:
  void _init();

  // Overlap import / markup.
protected:
  ZColor                mMotherCol;        // X{GSP} 7 ColorButt()
  ZColor                mExtrCol;          // X{GSP} 7 ColorButt()
  ZColor                mOvlpCol1;         // X{GSP} 7 ColorButt()
  ZColor                mOvlpCol2;         // X{GSP} 7 ColorButt()
  ZColor                mPMExtrCol;        // X{GSP} 7 ColorButt()
  ZColor                mPMOvlpCol;        // X{GSP} 7 ColorButt()
  Float_t               mResol;            // X{GS}  7 Value(-range=>[0,100,1,1000], -join=>1)
public:
  void                  RecalculateOvl();  // X{Ed}  7 MButt()

  // Selection of displayed overlaps.
protected:
  Float_t               mMinOvl;           // X{GS}  7 Value(-range=>[0,100,1,1000], -join=>1)
  Float_t               mMaxOvl;           // X{GS}  7 Value(-range=>[0,100,1,1000])
public:
  void                  RnrOvlInterval();  // X{ED}  7 MButt()

  typedef std::list<TGeoNode*>                   lgn_t;
  typedef std::list<TGeoNode*>::iterator         lgn_i;
  typedef std::list<TGeoNode*>::reverse_iterator lgn_ri;

protected:
  ZTrans      get_ztrans(TGeoMatrix* gm);
  Bool_t      locate_first_from_top(TGeoNode* cur_node, TGeoVolume* v,
                                    ZGeoNode* zn, lgn_t& result);
  TString     setup_absolute_matrix(TGeoNode* top_node, TGeoVolume* v,
                                    ZGeoNode* zn);
  ZGeoNode*   create_standalone_node(const Text_t* n, const Text_t* t,
                                     TGeoNode* gnode=0, TGeoMatrix* gmatrix=0);
  void        set_tnode_by_path(TString path, TGeoNode*& gn);

public:
  ZGeoOvlMgr(const Text_t* n="ZGeoOvlMgr", const Text_t* t=0) :
    ZGeoNode(n,t) { _init(); }
  virtual ~ZGeoOvlMgr() {}

  void         ImportOverlaps(TObjArray* lOverlaps, TGeoNode* top_node);

  virtual void Restore();    // X{Ed}

  void         DumpOvlMgr(); //! X{E} 7 MButt()

#include "ZGeoOvlMgr.h7"
  ClassDef(ZGeoOvlMgr, 1);
}; // endclass ZGeoOvlMgr

} // endnamespace gled

#endif
