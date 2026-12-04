// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

//__________________________________________________________________________
// ZGeoNode
//
// A ZGeoNode serves for representation of root TGeoNode
// object in Gled framework.
//

#include "ZGeoNode.h"
using namespace gled;
#include "ZGeoNode.c7"

#include <Glasses/ZQueen.h>
#include <Stones/ZComet.h>

#include <TGeoMatrix.h>
#include <TROOT.h>
#include <TFile.h>
#include <Stones/GeoMesh.h>

#include <TBuffer3D.h>
#include <TColor.h>

typedef std::list<ZGeoNode*>           lpZGeoNode_t;
typedef std::list<ZGeoNode*>::iterator lpZGeoNode_i;

/**************************************************************************/

void ZGeoNode::_init()
{
  mTNode     = 0;
  mNNodes    = 0;
  mNodeAlpha = 1;
  mDefFile   = "ZGeoNodes.root";
}

void ZGeoNode::_assert_tnode(const Exc_t& _eh, bool ggeo_fallbackp)
{
  if(mTNode == 0)
  {
    if(ggeo_fallbackp && gGeoManager && gGeoManager->GetTopNode())
      mTNode = gGeoManager->GetTopNode();
    else
      throw(_eh + "top-node can not be resolved.");
  }
}

/**************************************************************************/

void ZGeoNode::SetTNode(TGeoNode* n)
{
  mTNode = n;
  mTNodeName = n ? n->GetName() : "";
  Stamp(FID());
}

/**************************************************************************/

void ZGeoNode::AssertUserData()
{
  // Creates the GeoMesh rendered by ZGeoNode_GL_Rnr
  // and saves it in TGeoVolume.

  TGeoVolume* v = GetVolume();
  if (v && ! v->IsAssembly()) {
    GeoUserData* userdata = dynamic_cast<GeoUserData*>(v->GetField());

    if (v->GetField() == 0) {
      userdata = new GeoUserData();
      v->SetField(userdata);
    }

    if (userdata->fMesh == 0) {
      TGeoVolume* vol = GetVolume();
      const TBuffer3D& buff = GetVolume()->GetShape()->
        GetBuffer3D(TBuffer3D::kRawSizes|TBuffer3D::kRaw, false);
      userdata->fMesh = new GeoMesh(buff);
      userdata->bIsImported = true;
      vol->SetField(userdata);
    }
  }
}

void ZGeoNode::AssignGGeoTopNode()
{
  static const Exc_t _eh("ZGeoNode::AssignGGeoTopNode ");
  _assert_tnode(_eh, true);
}

/**************************************************************************/
// Top-level imports from gGeoManager.
/**************************************************************************/

void ZGeoNode::ImportByRegExp(const Text_t* target, TRegexp filter)
{
  // Imports mTGeoNode and groups the created nodes by given regular
  // expression.

  static const Exc_t _eh("ZGeoNode::ImportByRegExp ");

  _assert_tnode(_eh, true);
  if(target == 0) target = "";

  // split target into list of node names
  lStr_t node_names;
  GledNS::split_string(target, node_names, '/');
  ZGeoNode* holder = set_holder(node_names);
  TIter next_node(mTNode->GetNodes());
  TGeoNode* geon;
  Int_t ni=0;
  while((geon = (TGeoNode*)next_node())) {
    TString vname = "<no-vol>";
    TString sname = "<no-shp>";

    TGeoVolume* v = geon->GetVolume();
    if(v) {
      vname = v->GetName();

      // add only nodes with volume names maching filter
      if (!vname.Contains(filter)){
        continue;
      }

      TGeoShape* s = v->GetShape();
      if(s) {
        sname = s->GetName();
      }
    }
    insert_node(geon, holder, GForm("%s::%s", vname.Data(), sname.Data()));
    ni++;
  }
  if(ni) SetRnrSelf(false);
}

void ZGeoNode::ImportByRegExp(const Text_t* target, const Text_t* filter)
{
  TRegexp re_filter(filter);
  ImportByRegExp(target, re_filter);
}

void ZGeoNode::ImportUnimported(const Text_t* target)
{
  static const Exc_t _eh("ZGeoNode::ImportUnimported ");

  _assert_tnode(_eh, true);
  Int_t ni=0;
  ZGeoNode* holder = dynamic_cast<ZGeoNode*>(GetElementByName(target));
  if ( holder == 0 ){
    // printf("create holder node %s \n", target);
    holder = new  ZGeoNode(target);
    mQueen->CheckIn(holder);
    Add(holder);
  }

  TIter next_node(mTNode->GetNodes());
  TGeoNode* geon;

  while((geon = (TGeoNode*)next_node())) {
    const char* vname = "<no-vol>";
    const char* sname = "<no-shp>";

    TGeoVolume* v = geon->GetVolume();
    if(v) {
      vname = v->GetName();
      TGeoShape* s = v->GetShape();
      if(s) {
        sname = s->GetName();
      }

      GeoUserData* ud = dynamic_cast<GeoUserData*> (v->GetField());
      if (ud == 0) {
        insert_node(geon, holder, GForm("%s::%s", vname, sname));
      }

      if (ud && ((ud->bIsImported) == false)) {
        insert_node(geon, holder, GForm("%s::%s", vname, sname));
      }
      ni++;
    }
  }
  if(ni) SetRnrSelf(false);
}

/**************************************************************************/
// Importers/Collapsors for daughters.
/**************************************************************************/

void ZGeoNode::ImportNodes()
{
  // Reads mTGeoNode and creates
  // representative ZGeoNode node.

  static const Exc_t _eh("ZGeoNode::ImportNodes ");
  _assert_tnode(_eh);

  RemoveLensesViaQueen(true);

  Int_t ni=0;
  TIter next_node(mTNode->GetNodes());
  TGeoNode* geon;

  while((geon = (TGeoNode*)next_node())) {
    const char* vname = "<no-vol>";
    const char* sname = "<no-shp>";

    TGeoVolume* v = geon->GetVolume();
    if(v) {
      vname = v->GetName();
      TGeoShape* s = v->GetShape();
      if(s) {
        sname = s->GetName();
      }
    }
    insert_node(geon, this, GForm("%s::%s", vname, sname));
    ni++;
  }
  if(ni) SetRnrSelf(false);
}

void  ZGeoNode::Collapse()
{
  RemoveLensesViaQueen(true);
  SetRnrSelf(true);
}

void ZGeoNode::ImportNodesWCollect()
{
  // Import mTGeoNode and groups the nodes by
  // mother volume name.

  static const Exc_t _eh("ZGeoNode::ImportNodesWCollect ");

  _assert_tnode(_eh);

  RemoveLensesViaQueen(true);

  std::map<TString, ZGeoNode*> nmap;
  TIter next_node(mTNode->GetNodes());
  TGeoNode* geon;
  Int_t ni=0;
  while((geon = (TGeoNode*)next_node())) {
    const char* vname = "<no-vol>";
    const char* sname = "<no-shp>";

    TGeoVolume* v = geon->GetVolume();
    if(v) {
      vname = v->GetName();
      TGeoShape* s = v->GetShape();
      if(s) {
        sname = s->GetName();
      }
    }

    ZGeoNode* holder = 0;
    std::map<TString, ZGeoNode*>::iterator i = nmap.find(vname);
    if(i == nmap.end()) {
      ZGeoNode* n = new ZGeoNode(vname);
      mQueen->CheckIn(n);
      Add(n);
      nmap[vname] = n;
      holder = n;
    } else {
      holder = i->second;
    }
    insert_node(geon, holder, GForm("%s::%s", vname, sname));
    ni++;
  }
  if(ni) SetRnrSelf(false);
}

void ZGeoNode::ImportNodesRec(Int_t depth)
{
  ImportNodes();

  if(depth > 0) {
    lpZGeoNode_t l; CopyListByGlass<ZGeoNode>(l);

    for(lpZGeoNode_i n=l.begin(); n!=l.end(); ++n) {
      if((*n)->mNNodes > 0)
        (*n)->ImportNodesRec(depth - 1);
    }
  }
}

/**************************************************************************/
// Save/Load/Restore
/***************************************************************************/

void ZGeoNode::SaveToFile(Bool_t as_top_level, Bool_t save_links,
                          const Text_t* file)
{
  static const Exc_t _eh("ZGeoNode::SaveToFile ");

  if(file == 0 || strcmp(file,"") == 0) file = mDefFile.Data();
  ISdebug(1, _eh + "saving to '" + file + "'.");

  ZComet c("ZGeoNodes");
  if(save_links)
    c.mIgnoredLinks.insert("ZNode::Parent");

  if(as_top_level) {
    c.AddTopLevel(this, save_links, true, -1);
  } else {
    GMutexHolder llck(mListMutex);
    Stepper<> s(this);
    while(s.step())
      c.AddTopLevel(*s, save_links, true, -1);
  }
  TFile f(file, "RECREATE");
  c.Write();
  f.Close();
}

void ZGeoNode::LoadFromFile(const Text_t* file)
{
  static const Exc_t _eh("ZGeoNode::LoadFromFile ");

  if(file == 0 || strcmp(file,"") == 0) file = mDefFile.Data();
  ISdebug(1, _eh + "loading from '" + file + "'.");

  RemoveLensesViaQueen(true);

  TFile f(file, "READ");
  std::unique_ptr<ZComet> c( dynamic_cast<ZComet*>(f.Get("ZGeoNodes")) );
  f.Close();
  if(c.get() == 0) {
    // This check should be more elaborate ... but need common infrastructure
    // anyway.
    throw(_eh + "could not read 'ZGeoNodes' from file '" + file + "'.");
  }
  mQueen->AdoptComet(this, 0, c.get());
}

void ZGeoNode::Restore()
{
  // Has to be called after Load to reinitialize pointers to TGeo
  // structures. The method is virtual and overriden by ZGeoOvl.

  static const Exc_t _eh("ZGeoNode::Restore");

  ISdebug(1, GForm("%s", _eh.Data()));
  // printf("restoring node %s:%p \n", GetName(), this);
  if (! mTNodeName.IsNull()) {
    // search TGeoVolume to set it to zgeonode
    TGeoNode* sp =  get_tnode_search_point();
    if(sp && locate_tnode(this, sp)){
      // printf("Asserting faceset/user-data for TGeoNode '%s'.\n", GetTNode()->GetName());
      AssertUserData();
    }
  }
  {
    GMutexHolder llck(mListMutex);
    Stepper<ZGeoNode> s(this);
    while(s.step())
      s->Restore();
  }
}

/**************************************************************************/
// Protected methods
/*************************************************************************/


void ZGeoNode::setup_ztrans(ZNode* zn, const TGeoMatrix* gm)
{
  const Double_t* rm = gm->GetRotationMatrix();
  const Double_t* tv = gm->GetTranslation();
  ZTrans t;
  t(1,1) = rm[0]; t(1,2) = rm[1]; t(1,3) = rm[2];
  t(2,1) = rm[3]; t(2,2) = rm[4]; t(2,3) = rm[5];
  t(3,1) = rm[6]; t(3,2) = rm[7]; t(3,3) = rm[8];
  t(1,4) = tv[0]; t(2,4) = tv[1]; t(3,4) = tv[2];
  zn->SetTrans(t);
}

void ZGeoNode::setup_color(Float_t alpha)
{
  Int_t ci = ((mTNode->GetColour() % 8) - 1) * 4;
  if(ci < 0) ci = 0;
  TColor* c = gROOT->GetColor(ci);
  if (c) {
    SetColor(c->GetRed(), c->GetGreen(), c->GetBlue(), alpha);
  } else {
    SetColor(1, 0, 0, alpha);
  }
}

/**************************************************************************/

ZGeoNode* ZGeoNode::insert_node(TGeoNode* geon, ZNode* holder,
                                const Text_t* title)
{
  // Creates ZGeoNode object from exported TGeoNode and adds it
  // to mGlasses list.

  TGeoVolume* v = geon->GetVolume();
  ZGeoNode *nn = new ZGeoNode(geon->GetName(), title);

  nn->mTNode = geon;
  setup_ztrans(nn, geon->GetMatrix());
  nn->mTNodeName = geon->GetName();
  TGeoMaterial* gmat = v->GetMedium() ? v->GetMaterial() : 0;
  TString m(gmat ? gmat->GetName() : "<null>");
  int j = m.First("$");
  if(j != kNPOS)
    m = m(0,j);
  nn->SetMaterial(m.Data());
  nn->mNNodes = geon->GetNdaughters();
  mQueen->CheckIn(nn);
  holder->Add(nn);
  nn->AssertUserData();
  nn->setup_color(mNodeAlpha);

  // printf("%-16s %-6s  [%p]\n", geon->GetName(), title,  v);
  return nn;
}

TGeoNode* ZGeoNode::get_tnode_search_point()
{
  static const Exc_t _eh("ZGeoNode::get_tnode_search_point ");

  ZGeoNode* p = dynamic_cast<ZGeoNode*>(GetParent());
  if(p && p->GetTNode() != 0) {
    return p->GetTNode();
  } else {
    // printf("GetTNodeSearchPoint searching from TOP node \n");
    if(!gGeoManager) {
      ISerr(GForm("%s gGeoManager not set.", _eh.Data()) );
      return 0;
    }
    return gGeoManager->GetTopNode();
  }
}

/**************************************************************************/

ZGeoNode* ZGeoNode::set_holder(lStr_t& node_names)
{
  if(node_names.empty()) return this;

  TString& name = node_names.front();
  ZGeoNode* next = dynamic_cast<ZGeoNode*>(GetElementByName(name));
  if(next == 0) {
    // printf("Create new node in LocateNode %s \n", name.Data());
    next = new ZGeoNode(name.Data());
    mQueen->CheckIn(next);
    Add(next);
  }

  node_names.pop_front();
  return next->set_holder(node_names);
}

/************************************************************************/

Bool_t ZGeoNode::locate_tnode(ZGeoNode* zn, TGeoNode* cur_node)
{
  // Searches TGeoNode from cur_node whith name zn->mTNodeName
  // and sets the mTNode value to zn. The function is needed when
  // restoring geometry from *.root files.

  TGeoVolume* vol = cur_node->GetVolume();

  TGeoNode* n = 0;
  if(vol->GetNodes()) {
    n = vol->FindNode(zn->GetTNodeName());
    if(n) {
      zn->SetTNode(n);
      return true;
    }
  }

  {
    TIter next_node(cur_node->GetVolume()->GetNodes());
    while((n = (TGeoNode*)next_node())) {
      if (locate_tnode(zn, n)){
        return true;
      }
    }
  }
  return false;
}
