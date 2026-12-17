// Spheres under the mods of backend.uses, scoped, nested and unscoped, for the
// state-stack check of GLED_RNR_VALIDATION=1; runs until killed; see test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

using namespace gled;

namespace
{
  Sphere* state_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t a = 1)
  {
    Sphere *s = new Sphere(name);
    s->SetRadius(0.8);
    s->SetLOD(20);
    s->SetColor(0.3 + 0.1 * x, 0.6, 0.9 - 0.1 * x, a);
    s->SetPos(x, y, 0);
    l->GetQueen()->CheckIn(s);
    l->Add(s);
    return s;
  }

  ZNode* state_node(ZList* l, const char* name, ZGlass* mod, Bool_t self = true, Bool_t elements = true)
  {
    ZNode *n = new ZNode(name);
    l->GetQueen()->CheckIn(n);
    l->Add(n);
    n->SetRnrMod(mod);
    n->SetModSelf(self);
    n->SetModElements(elements);
    return n;
  }
}

void rnr_state()
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");

  Scene *sc = new Scene("RnrState");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *lamp = new Lamp("Lamp");
  lamp->SetDiffuse(0.8, 0.8, 0.8);
  lamp->SetPos(0, 0, 20);
  g_queen->CheckIn(lamp);
  sc->Add(lamp);
  sc->GetGlobLamps()->Add(lamp);

  // Light models, the inner one nested in the outer; an unscoped material in
  // the outer, which the light model's pop leaves in place.
  ZGlLightModel *lm_outer = new ZGlLightModel("LmOuter");
  g_queen->CheckIn(lm_outer);
  lm_outer->SetLightModelOp(ZRnrModBase::O_On);
  lm_outer->SetLiMoAmbient(0.4, 0.4, 0.4, 1);
  lm_outer->SetShadeModelOp(ZRnrModBase::O_On);
  lm_outer->SetShadeModel(GL_FLAT);
  lm_outer->SetBackMode(GL_LINE);
  ZNode *light = state_node(sc, "LightScope", lm_outer);
  state_sphere(light, "S1", -6, 4);

  ZGlMaterial *mat_unscoped = new ZGlMaterial("MatUnscoped");
  g_queen->CheckIn(mat_unscoped);
  mat_unscoped->SetEmission(0.3, 0, 0, 1);
  light->Add(mat_unscoped);
  state_sphere(light, "S2", -4, 4);

  ZGlLightModel *lm_inner = new ZGlLightModel("LmInner");
  g_queen->CheckIn(lm_inner);
  lm_inner->SetShadeModelOp(ZRnrModBase::O_On);
  lm_inner->SetFaceCullOp(ZRnrModBase::O_On);
  ZNode *inner = state_node(light, "InnerLight", lm_inner);
  state_sphere(inner, "S3", -2, 4);
  // Unscoped into the inner scope of its own class: popped with it.
  ZGlLightModel *lm_unscoped = new ZGlLightModel("LmUnscoped");
  g_queen->CheckIn(lm_unscoped);
  lm_unscoped->SetFaceCullOp(ZRnrModBase::O_Off);
  inner->Add(lm_unscoped);
  state_sphere(inner, "S3b", -2, 6);

  state_sphere(sc, "S4", 0, 4);

  // Materials: a front-only material with colour material off, then a nested mode-only one.
  ZGlMaterial *mat_front = new ZGlMaterial("MatFront");
  g_queen->CheckIn(mat_front);
  mat_front->SetFace(GL_FRONT);
  mat_front->SetDiffuse(0.2, 0.8, 0.2, 1);
  mat_front->SetSpecular(0.5, 0.5, 0.5, 1);
  mat_front->SetShininess(20);
  mat_front->SetModeOp(ZRnrModBase::O_Off);
  ZNode *mats = state_node(sc, "MatScope", mat_front);
  state_sphere(mats, "S5", -6, 0);

  ZGlMaterial *mat_mode = new ZGlMaterial("MatModeOnly");
  g_queen->CheckIn(mat_mode);
  mat_mode->SetMatOp(ZRnrModBase::O_Off);
  mat_mode->SetModeOp(ZRnrModBase::O_On);
  mat_mode->SetModeColor(GL_DIFFUSE);
  ZNode *mats2 = state_node(mats, "MatNested", mat_mode, false, true);
  state_sphere(mats2, "S6", -4, 0);

  // Two-sided lighting over a front-only material and a nested front-and-back one; the
  // sphere after the inner pop has the back face of the bottom again.
  ZGlLightModel *two_side = new ZGlLightModel("TwoSide");
  g_queen->CheckIn(two_side);
  two_side->SetLightModelOp(ZRnrModBase::O_On);
  two_side->SetLiMoTwoSide(true);
  ZNode *faces = state_node(sc, "TwoSideScope", two_side);
  ZGlMaterial *mat_outer = new ZGlMaterial("MatFrontOuter");
  g_queen->CheckIn(mat_outer);
  mat_outer->SetFace(GL_FRONT);
  mat_outer->SetSpecular(0.2, 0.9, 0.2, 1);
  mat_outer->SetEmission(0, 0.3, 0, 1);
  ZNode *outer = state_node(faces, "MatFrontOuterScope", mat_outer);
  ZGlMaterial *mat_both = new ZGlMaterial("MatBothInner");
  g_queen->CheckIn(mat_both);
  mat_both->SetSpecular(0.9, 0.2, 0.2, 1);
  mat_both->SetEmission(0.4, 0, 0, 1);
  ZNode *both = state_node(outer, "MatBothInnerScope", mat_both);
  state_sphere(both, "S12", -6, -4);
  state_sphere(outer, "S13", -4, -4);

  // Blendings, the inner one nested in the outer, as RnrMods.
  ZGlBlending *aa_scoped = new ZGlBlending("AAScoped");
  g_queen->CheckIn(aa_scoped);
  aa_scoped->SetAntiAliasOp(ZRnrModBase::O_On);
  aa_scoped->SetLineWidth(2);
  aa_scoped->SetPointHint(GL_NICEST);
  ZNode *aas = state_node(sc, "BlendScope", aa_scoped);
  state_sphere(aas, "S10", 2, 6);
  ZGlBlending *depth_scoped = new ZGlBlending("DepthScoped");
  g_queen->CheckIn(depth_scoped);
  depth_scoped->SetDepthOp(ZRnrModBase::O_On);
  depth_scoped->SetDepthFunc(GL_LEQUAL);
  ZNode *depths = state_node(aas, "DepthScope", depth_scoped);
  state_sphere(depths, "S11", 4, 6);

  // A list of mods of all three classes as one node's RnrMod, around its elements only.
  ZRnrModList *list = new ZRnrModList("ModList");
  g_queen->CheckIn(list);
  ZGlLightModel *lm_list = new ZGlLightModel("LmList");
  g_queen->CheckIn(lm_list);
  lm_list->SetLightModelOp(ZRnrModBase::O_Off);
  list->Add(lm_list);
  ZGlBlending *bl_list = new ZGlBlending("BlendList");
  g_queen->CheckIn(bl_list);
  bl_list->SetDepthOp(ZRnrModBase::O_On);
  bl_list->SetDepthFunc(GL_LEQUAL);
  bl_list->SetAntiAliasOp(ZRnrModBase::O_On);
  bl_list->SetLineWidth(2);
  list->Add(bl_list);
  ZGlMaterial *mat_list = new ZGlMaterial("MatList");
  g_queen->CheckIn(mat_list);
  mat_list->SetShininess(10);
  list->Add(mat_list);
  ZNode *lists = state_node(sc, "ListScope", list, false, true);
  state_sphere(lists, "S7", -2, 0);

  // A list of mods as an element: its own pre and post, its elements drawn between.
  ZRnrModList *fog_list = new ZRnrModList("FogList");
  g_queen->CheckIn(fog_list);
  ZGlBlending *fog = new ZGlBlending("Fog");
  g_queen->CheckIn(fog);
  fog->SetFogOp(ZRnrModBase::O_On);
  fog->SetFogMode(GL_LINEAR);
  fog->SetFogBeg(10);
  fog->SetFogEnd(60);
  fog_list->Add(fog);
  sc->Add(fog_list);
  state_sphere(sc, "S8", 0, 0);

  // Two translucent spheres, sorted in the transparent pass.
  ZGlBlending *translucent = new ZGlBlending("Translucent");
  g_queen->CheckIn(translucent);
  translucent->SetBlendOp(ZRnrModBase::O_On);
  translucent->SetRnrAlgo(ZGlBlending::RA_Sorted);
  translucent->SetDepthMaskOp(ZRnrModBase::O_Off);
  ZNode *blended = state_node(sc, "Blended", translucent);
  state_sphere(blended, "T1", 2, 2, 0.5);
  state_sphere(blended, "T2", 3, 2.5, 0.5);

  // Unscoped at the top: stays to the end of the render, in the stack's lens and in GL.
  ZGlBlending *aa = new ZGlBlending("AAUnscoped");
  g_queen->CheckIn(aa);
  aa->SetAntiAliasOp(ZRnrModBase::O_On);
  aa->SetLineWidth(3);
  sc->Add(aa);
  state_sphere(sc, "S9", 2, -2);

  // Turns the light scope, so that the scene renders continuously.
  Eventor *etor = new Eventor("Turner");
  etor->SetBeatsToDo(-1);
  etor->SetInterBeatMS(40);
  g_queen->CheckIn(etor);
  sc->Add(etor);
  Mover *mv = new Mover("LightScopeTurner");
  mv->SetNode(light); mv->SetRi(1); mv->SetRj(2); mv->SetRa(0.01);
  g_queen->CheckIn(mv);
  etor->Add(mv);

  eye();
  etor->Start();
}
