// check_overlaps: visualization of overlaps in ALICE geometry
//
// libs: Geom1, RootGeo

#include <glass_defines.h>

#include "common_foos.C"

#include "sun_demos.C"

using namespace gled;

/**************************************************************************/
// main
/**************************************************************************/

void check_overlaps(Float_t epsilon=1)
{
  // epsilon: minimal overlap that is imported for inspection
  //
  // usage: ./aligled <options> -- <gled-options> 'check_overlaps(0.1)'

  ASSERT_MACRO(sun_demos);

  Gled::theOne->AssertLibSet("Geom1");
  Gled::theOne->AssertLibSet("RootGeo");

  //--------------------------------------------------------------

  printf("Importing geometry ...\n");
  TGeoManager::Import("alice_all.root");
  printf("Done importing geometry.\n");

  //--------------------------------------------------------------

  Scene* rscene = create_basic_scene(); // Returned also in g_scene

  //--------------------------------------------------------------

  ZGeoOvlMgr* ovl = new ZGeoOvlMgr("Overlap Mgr");
  g_queen->CheckIn(ovl);
  rscene->Add(ovl);
  ovl->SetResol(epsilon);
  ovl->RecalculateOvl();
  ovl->SetUseOM(1);
  ovl->SetOM(-2);

  // The overlap manager makes the mother volumes see-through: each is blended, sorted in the blended pass, and
  // the overlapping volumes in it are drawn opaque. The mod is kept where nothing draws it.
  CREATE_ADD_GLASS(mods, ZNode, rscene, "Overlap mods", 0);
  mods->SetRnrElements(false);
  CREATE_ADD_GLASS(mother_blend, ZGlBlending, mods, "Mother blending", 0);
  mother_blend->SetBlendOp(ZRnrModBase::O_On);
  mother_blend->SetRnrAlgo(ZGlBlending::RA_Sorted);
  mother_blend->SetDepthMaskOp(ZRnrModBase::O_Off);
  lpZGlass_t mothers;
  ovl->CopyList(mothers);
  for (ZGlass *g : mothers)
  {
    ZGeoOvl *m = dynamic_cast<ZGeoOvl*>(g);
    if ( ! m) continue;
    m->SetRnrMod(mother_blend);
    m->SetModElements(false);
  }

  // create an empty node to test save/load from file
  ZGeoNode* em_node = new ZGeoNode("Empty Node");
  em_node->SetOM(-2.5);
  em_node->SetPos(6.5, 0, 0);
  em_node->SetUseOM(true);
  g_queen->CheckIn(em_node);
  rscene->Add(em_node);

  //--------------------------------------------------------------

  setup_default_gui();
  spawn_default_gui();
}
