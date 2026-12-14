// alice_geom: prototype of ALICE detector visualization
//
// libs: Geom1, RootGeo

#include <glass_defines.h>

#include "common_foos.C"

#include "sun_demos.C"

using namespace gled;

void import_by_regexp(ZGeoNode* volt);
void import_with_collect(ZGeoNode* volt);
void select_some_dets(ZGeoNode* volt);

/**************************************************************************/
// main
/**************************************************************************/

void alice_geom(Int_t import_mode=0)
{
  // import_mode: controls how top-level volumes are grouped in the list
  //    = 0: import by regexp (hand-written)
  //    = 1: import by common volume-name-prefix (automatic)
  //
  // usage: aligled <options> -- <gled-options> 'alice_geom(1)'

  ASSERT_MACRO(sun_demos);

  Gled::theOne->AssertLibSet("Geom1");
  Gled::theOne->AssertLibSet("RootGeo");

  //--------------------------------------------------------------

  printf("Importing geometry ...\n");
  if (TGeoManager::Import("alice_all.root") == 0)
  {
    printf("alice_geom.C: can not import geometry from alice_all.root.\n");
    return;
  }
  printf("Done importing geometry.\n");

  //--------------------------------------------------------------

  Scene* rscene = create_basic_scene(); // Returned also in g_scene

  //--------------------------------------------------------------

  ZGeoNode* znode = new ZGeoNode("MasterVolume");
  znode->SetTNode(gGeoManager->GetTopNode());
  znode->SetOM(-2);
  znode->SetUseOM(true);
  g_queen->CheckIn(znode);
  rscene->Add(znode);
  znode->SetRnrSelf(false);

  import_by_regexp(znode);
  select_some_dets(znode);

  // create an empty node to test save/load from file
  CREATE_ADD_GLASS(em_node, ZGeoNode, rscene, "A GeoNode", "");
  em_node->SetTNode(gGeoManager->GetTopNode());
  em_node->SetOM(-2.5);
  em_node->SetUseOM(true);
  em_node->SetPos(6.5, 0, 0);
  em_node->SetDefFile("geoview.root");

  // create an empty OvlMgr.
  CREATE_ADD_GLASS(em_ovlm, ZGeoOvlMgr, rscene, "A GeoOvlMgr", "");
  em_ovlm->SetOM(-2.5);
  em_ovlm->SetPos(-6.5, 0, 0);
  em_ovlm->SetUseOM(true);

  // Geo repacker
  CREATE_ADD_GLASS(repack, ZGeoRepacker, rscene, "GeoRepacker", "");
  repack->SetRoot(znode);

  //--------------------------------------------------------------

  setup_default_gui();
  spawn_default_gui();
}

/**************************************************************************/
// Functions
/**************************************************************************/

#define DECLARE_CAST(_var_, _type_, _val_) \
  _type_* _var_ = dynamic_cast<_type_*>(_val_)

ZGeoNode* rnr_self(ZGeoNode* root, const Text_t* path, Bool_t rnr)
{
  DECLARE_CAST(x, ZGeoNode, root->FindLensByPath(path));
  if(x) {
    x->SetRnrSelf(rnr);
  }
  return x;
}

ZGeoNode* rnr_elements(ZGeoNode* root, const Text_t* path, Bool_t rnr)
{
  DECLARE_CAST(x, ZGeoNode, root->FindLensByPath(path));
  if(x) {
    x->SetRnrElements(rnr);
  }
  return x;
}

ZGeoNode* import_nodes(ZGeoNode* root, const Text_t* path)
{
  DECLARE_CAST(x, ZGeoNode, root->FindLensByPath(path));
  if(x) x->ImportNodes();
  return x;
}

/**************************************************************************/

void import_by_regexp(ZGeoNode* volt)
{
  // This demonstrates use of ZGeoNode::ImportByRegexp().
  // Relies on volume-naming conventions.

  printf("Import by regexp ...\n");

  volt->ImportByRegExp("PHOS", "^PHOS");
  volt->ImportByRegExp("RICH", "^RICH");
  volt->ImportByRegExp("ITSV", "^ITS");
  volt->ImportByRegExp("TPC",  "^TPC");

  // import, but not show
  volt->ImportByRegExp("TRD TOF", "^B"); rnr_elements(volt, "TRD TOF", false);
  volt->ImportByRegExp("EPM", "^EPM");   rnr_elements(volt, "EPM", false);
  volt->ImportByRegExp("ZDC", "^ZDC");   rnr_elements(volt, "ZDC", false);
  volt->ImportByRegExp("ZEM", "^ZEM");   rnr_elements(volt, "ZEM", false);
  volt->ImportByRegExp("FMD", "^FMD");   rnr_elements(volt, "FMD", false);

  volt->ImportByRegExp("Hall", "^H");    rnr_elements(volt, "Hall", false);

  printf("Importing remaining top-levels ...\n");
  volt->ImportUnimported("Remaining top-levels");
  rnr_elements(volt, "Remaining top-levels", false);
}

/**************************************************************************/

void import_with_collect(ZGeoNode* volt)
{
  // This demonstrates use of ZGeoNode::ImportNodesWCollect().
  // Top-level volumes are grouped by common head of their name.

  printf("Import nodes with collect\n");
  volt->ImportNodesWCollect();
}

/**************************************************************************/
/**************************************************************************/

void select_some_dets(ZGeoNode* volt)
{
  import_nodes(volt, "ITSV/ITSV_1");

  ZGeoNode* tpc1 = import_nodes(volt, "TPC/TPC_1");
  if(tpc1) {
    tpc1->RnrOffForDaughters();
    DECLARE_CAST(tpcgas, ZGeoNode, tpc1->FindLensByPath("TDGN_1"));
    if(tpcgas) {
      tpcgas->SetColor(0.3, 0.7, 0.5, 0.75);
      tpcgas->SetRnrSelf(true);
      // See-through: blended, sorted in the blended pass. The mod is kept where nothing draws it.
      CREATE_ADD_GLASS(mods, ZNode, g_scene, "TPC gas mods", 0);
      mods->SetRnrElements(false);
      CREATE_ADD_GLASS(gas_blend, ZGlBlending, mods, "TPC gas blending", 0);
      gas_blend->SetBlendOp(ZRnrModBase::O_On);
      gas_blend->SetRnrAlgo(ZGlBlending::RA_Sorted);
      gas_blend->SetDepthMaskOp(ZRnrModBase::O_Off);
      tpcgas->SetRnrMod(gas_blend);
      tpcgas->SetModElements(false);
    }
  }

  for(int i=1; i<=5; ++i) rnr_self(volt, GForm("PHOS/PHOS_%d", i), true);
  for(int i=1; i<=7; ++i) rnr_self(volt, GForm("RICH/RICH_%d", i),true);
}
