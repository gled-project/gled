// Spheres drawn by gluSphere, from buffers with fixed function and through a shader, under Tmp1's
// provisional ShaderRnrMod, in two static scenes; compares the pictures. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace gled;

namespace
{
  ShaderRnrMod *sm_mod = 0;
  ZNode        *sm_scenes[2] = { 0, 0 };
  TString       sm_stem;
  bool          sm_keep = false;
  const char   *sm_scene_names[2] = { "state", "lamps" };
  const char   *sm_path_names[3]  = { "off", "buffers", "shader" };

  Sphere* sm_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t a = 1, Float_t r = 0.8, Int_t lod = 20)
  {
    Sphere *s = new Sphere(name);
    s->SetRadius(r);
    s->SetLOD(lod);
    s->SetColor(0.3 + 0.1 * x, 0.6, 0.9 - 0.1 * x, a);
    s->SetPos(x, y, 0);
    l->GetQueen()->CheckIn(s);
    l->Add(s);
    return s;
  }

  ZNode* sm_node(ZList* l, const char* name, ZGlass* mod, Bool_t self = true, Bool_t elements = true)
  {
    ZNode *n = new ZNode(name);
    l->GetQueen()->CheckIn(n);
    l->Add(n);
    if (mod)
    {
      n->SetRnrMod(mod);
      n->SetModSelf(self);
      n->SetModElements(elements);
    }
    return n;
  }

  template<class T> T* sm_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  // The lamps of both scenes: rnr_state.C's, a positional lamp with attenuation and a spotlight.
  void sm_lamps(Scene* sc)
  {
    Lamp *lamp = sm_lens<Lamp>("Lamp");
    lamp->SetDiffuse(0.8, 0.8, 0.8);
    lamp->SetPos(0, 0, 20);
    Lamp *point = sm_lens<Lamp>("PointLamp");
    point->SetLampScale(1);
    point->SetPos(-3, -3, 5);
    point->SetDiffuse(0.9, 0.9, 0.8);
    point->SetSpecular(1, 1, 1);
    point->SetLinAtt(0.05);
    point->SetQuadAtt(0.02);
    Lamp *spot = sm_lens<Lamp>("SpotLamp");
    spot->SetLampScale(1);
    spot->SetPos(0, 2, 6);
    spot->RotateLF(1, 3, -TMath::PiOver2());
    spot->SetDiffuse(0.8, 0.8, 1);
    spot->SetSpotCutOff(15);
    spot->SetSpotExp(8);
    Lamp *lamps[3] = { lamp, point, spot };
    for (Lamp *l : lamps)
    {
      sc->Add(l);
      sc->GetGlobLamps()->Add(l);
    }
  }

  // The scene of rnr_state.C, static and without its antialiasing: under smooth lines llvmpipe's
  // fixed function draws wedges to a corner from back faces in line mode.
  void sm_state_scene(ZNode* sc)
  {
    ZGlLightModel *lm_outer = sm_lens<ZGlLightModel>("LmOuter");
    lm_outer->SetLightModelOp(ZRnrModBase::O_On);
    lm_outer->SetLiMoAmbient(0.4, 0.4, 0.4, 1);
    lm_outer->SetShadeModelOp(ZRnrModBase::O_On);
    lm_outer->SetShadeModel(GL_FLAT);
    lm_outer->SetBackMode(GL_LINE);
    ZNode *light = sm_node(sc, "LightScope", lm_outer);
    sm_sphere(light, "S1", -6, 4);
    ZGlMaterial *mat_unscoped = sm_lens<ZGlMaterial>("MatUnscoped");
    mat_unscoped->SetEmission(0.3, 0, 0, 1);
    light->Add(mat_unscoped);
    sm_sphere(light, "S2", -4, 4);
    ZGlLightModel *lm_inner = sm_lens<ZGlLightModel>("LmInner");
    lm_inner->SetShadeModelOp(ZRnrModBase::O_On);
    lm_inner->SetFaceCullOp(ZRnrModBase::O_On);
    ZNode *inner = sm_node(light, "InnerLight", lm_inner);
    sm_sphere(inner, "S3", -2, 4);
    ZGlLightModel *lm_unscoped = sm_lens<ZGlLightModel>("LmUnscoped");
    lm_unscoped->SetFaceCullOp(ZRnrModBase::O_Off);
    inner->Add(lm_unscoped);
    sm_sphere(inner, "S3b", -2, 6);
    sm_sphere(sc, "S4", 0, 4);

    ZGlMaterial *mat_front = sm_lens<ZGlMaterial>("MatFront");
    mat_front->SetFace(GL_FRONT);
    mat_front->SetDiffuse(0.2, 0.8, 0.2, 1);
    mat_front->SetSpecular(0.5, 0.5, 0.5, 1);
    mat_front->SetShininess(20);
    mat_front->SetModeOp(ZRnrModBase::O_Off);
    ZNode *mats = sm_node(sc, "MatScope", mat_front);
    sm_sphere(mats, "S5", -6, 0);
    ZGlMaterial *mat_mode = sm_lens<ZGlMaterial>("MatModeOnly");
    mat_mode->SetMatOp(ZRnrModBase::O_Off);
    mat_mode->SetModeOp(ZRnrModBase::O_On);
    mat_mode->SetModeColor(GL_DIFFUSE);
    ZNode *mats2 = sm_node(mats, "MatNested", mat_mode, false, true);
    sm_sphere(mats2, "S6", -4, 0);

    ZGlLightModel *two_side = sm_lens<ZGlLightModel>("TwoSide");
    two_side->SetLightModelOp(ZRnrModBase::O_On);
    two_side->SetLiMoTwoSide(true);
    ZNode *faces = sm_node(sc, "TwoSideScope", two_side);
    ZGlMaterial *mat_outer = sm_lens<ZGlMaterial>("MatFrontOuter");
    mat_outer->SetFace(GL_FRONT);
    mat_outer->SetSpecular(0.2, 0.9, 0.2, 1);
    mat_outer->SetEmission(0, 0.3, 0, 1);
    ZNode *outer = sm_node(faces, "MatFrontOuterScope", mat_outer);
    ZGlMaterial *mat_both = sm_lens<ZGlMaterial>("MatBothInner");
    mat_both->SetSpecular(0.9, 0.2, 0.2, 1);
    mat_both->SetEmission(0.4, 0, 0, 1);
    ZNode *both = sm_node(outer, "MatBothInnerScope", mat_both);
    sm_sphere(both, "S12", -6, -4);
    sm_sphere(outer, "S13", -4, -4);

    ZGlBlending *blend_scoped = sm_lens<ZGlBlending>("BlendScoped");
    ZNode *aas = sm_node(sc, "BlendScope", blend_scoped);
    sm_sphere(aas, "S10", 2, 6);
    ZGlBlending *depth_scoped = sm_lens<ZGlBlending>("DepthScoped");
    depth_scoped->SetDepthOp(ZRnrModBase::O_On);
    depth_scoped->SetDepthFunc(GL_LEQUAL);
    ZNode *depths = sm_node(aas, "DepthScope", depth_scoped);
    sm_sphere(depths, "S11", 4, 6);

    ZRnrModList *list = sm_lens<ZRnrModList>("ModList");
    ZGlLightModel *lm_list = sm_lens<ZGlLightModel>("LmList");
    lm_list->SetLightModelOp(ZRnrModBase::O_Off);
    list->Add(lm_list);
    ZGlBlending *bl_list = sm_lens<ZGlBlending>("BlendList");
    bl_list->SetDepthOp(ZRnrModBase::O_On);
    bl_list->SetDepthFunc(GL_LEQUAL);
    list->Add(bl_list);
    ZGlMaterial *mat_list = sm_lens<ZGlMaterial>("MatList");
    mat_list->SetShininess(10);
    list->Add(mat_list);
    ZNode *lists = sm_node(sc, "ListScope", list, false, true);
    sm_sphere(lists, "S7", -2, 0);

    ZRnrModList *fog_list = sm_lens<ZRnrModList>("FogList");
    ZGlBlending *fog = sm_lens<ZGlBlending>("Fog");
    fog->SetFogOp(ZRnrModBase::O_On);
    fog->SetFogMode(GL_LINEAR);
    fog->SetFogBeg(10);
    fog->SetFogEnd(60);
    fog_list->Add(fog);
    sc->Add(fog_list);
    sm_sphere(sc, "S8", 0, 0);

    ZGlBlending *translucent = sm_lens<ZGlBlending>("Translucent");
    translucent->SetBlendOp(ZRnrModBase::O_On);
    translucent->SetRnrAlgo(ZGlBlending::RA_Sorted);
    translucent->SetDepthMaskOp(ZRnrModBase::O_Off);
    ZNode *blended = sm_node(sc, "Blended", translucent);
    sm_sphere(blended, "T1", 2, 2, 0.5);
    sm_sphere(blended, "T2", 3, 2.5, 0.5);
    sm_sphere(sc, "S9", 2, -2);
  }

  // A fixed-function plane through a sphere, a scaled node, a fader, flat shading, filled back faces
  // under two-sided lighting, and fog, under which the shader leaves the sphere to gluSphere.
  void sm_lamps_scene(ZNode* sc)
  {
    sm_sphere(sc, "Plain", -4, 2, 1, 1.2, 30);
    sm_sphere(sc, "Cut", 0, 2, 1, 1.2, 40);
    Box *plane = sm_lens<Box>("Plane");
    plane->SetA(5); plane->SetB(4); plane->SetC(0.02);
    plane->SetColor(0.8, 0.8, 0.5);
    plane->SetPos(0, 2, 0.3);
    plane->RotateLF(1, 3, 0.3);
    sc->Add(plane);

    ZNode *scaled = sm_node(sc, "Scaled", 0);
    scaled->SetPos(4, 2, 0);
    scaled->SetUseScale(true);
    scaled->SetScales(1.6, 0.8, 1);
    sm_sphere(scaled, "InScaled", 0, 0, 1, 1, 24);

    ZGlColorFader *fader = sm_lens<ZGlColorFader>("Fader");
    fader->SetColorFac(0.5, 1, 1.6, 1);
    ZNode *faded = sm_node(sc, "Faded", fader);
    sm_sphere(faded, "InFader", -4, -2, 1, 1, 24);

    ZGlLightModel *flat = sm_lens<ZGlLightModel>("Flat");
    flat->SetShadeModelOp(ZRnrModBase::O_On);
    flat->SetShadeModel(GL_FLAT);
    ZNode *flats = sm_node(sc, "FlatScope", flat);
    sm_sphere(flats, "InFlat", 0, -2, 1, 1, 12);

    // Front faces culled, so that the inside, the back faces, shows.
    ZGlLightModel *inside = sm_lens<ZGlLightModel>("Inside");
    inside->SetLightModelOp(ZRnrModBase::O_On);
    inside->SetLiMoTwoSide(true);
    inside->SetLiMoLocViewer(true);
    inside->SetLiMoColorCtrl(GL_SEPARATE_SPECULAR_COLOR);
    inside->SetShadeModelOp(ZRnrModBase::O_On);
    inside->SetFaceCullOp(ZRnrModBase::O_On);
    inside->SetFaceCullMode(GL_FRONT);
    ZNode *insides = sm_node(sc, "InsideScope", inside);
    ZGlMaterial *back = sm_lens<ZGlMaterial>("BackMat");
    back->SetFace(GL_BACK);
    back->SetSpecular(0.9, 0.9, 0.9, 1);
    back->SetEmission(0, 0, 0.3, 1);
    back->SetShininess(30);
    ZNode *backs = sm_node(insides, "BackMatScope", back);
    sm_sphere(backs, "Inside", 4, -2, 1, 1.2, 30);

    ZGlBlending *fog = sm_lens<ZGlBlending>("Fog");
    fog->SetFogOp(ZRnrModBase::O_On);
    fog->SetFogMode(GL_LINEAR);
    fog->SetFogBeg(2);
    fog->SetFogEnd(20);
    ZNode *fogs = sm_node(sc, "FogScope", fog);
    sm_sphere(fogs, "InFog", -2, 0, 1, 0.6, 20);
  }

  TString sm_file(int scene, int path) { return GForm("%s_%s_%s", sm_stem.Data(), sm_scene_names[scene], sm_path_names[path]); }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool sm_read(int scene, int path, std::vector<UChar_t>& pix)
  {
    const TString f = sm_file(scene, path) + ".tga";
    FILE *fp = fopen(f, "rb");
    if ( ! fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp) - 18;
    fseek(fp, 18, SEEK_SET);
    pix.resize(n > 0 ? n : 0);
    bool ok = n > 0 && (long) fread(&pix[0], 1, n, fp) == n;
    fclose(fp);
    if ( ! sm_keep) gSystem->Unlink(f);
    return ok;
  }

  // The size of the warm-up picture's file, 0 when there is none; removes the file.
  long sm_warm_size()
  {
    const TString f = sm_stem + "_warm.tga";
    FILE *fp = fopen(f, "rb");
    if ( ! fp) return 0;
    fseek(fp, 0, SEEK_END);
    const long n = ftell(fp);
    fclose(fp);
    gSystem->Unlink(f);
    return n;
  }

  // Returns the number of failed comparisons.
  int sm_analyse()
  {
    // Per pair the largest difference in a channel, and the share of pixels with one over the tolerance.
    const int    tol       = 2;
    const double max_share = 0.0005;
    const int    pairs[3][2] = { { 0, 1 }, { 1, 2 }, { 0, 2 } };
    int failed = 0;
    for (int s = 0; s < 2; ++s)
    {
      std::vector<UChar_t> img[3];
      bool ok = true;
      for (int p = 0; p < 3; ++p) ok = sm_read(s, p, img[p]) && img[p].size() == img[0].size() && ok;
      if ( ! ok)
      {
        printf("shader_rnr_mod: %-6s images missing or of another size  FAILED\n", sm_scene_names[s]);
        ++failed;
        continue;
      }
      const size_t npx = img[0].size() / 3;
      for (auto &pr : pairs)
      {
        const std::vector<UChar_t> &a = img[pr[0]], &b = img[pr[1]];
        int    dmax = 0;
        size_t ndiff = 0, nover = 0;
        for (size_t i = 0; i < npx; ++i)
        {
          int d = 0;
          for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) a[3*i + c] - (int) b[3*i + c]));
          dmax = std::max(dmax, d);
          if (d > 0)   ++ndiff;
          if (d > tol) ++nover;
        }
        const double share = (double) nover / npx;
        const bool   pass  = share <= max_share;
        if ( ! pass) ++failed;
        printf("shader_rnr_mod: %-6s %-7s - %-7s max %3d, differing %6zu, over %d %6zu of %zu (%.4f%%)  %s\n",
               sm_scene_names[s], sm_path_names[pr[0]], sm_path_names[pr[1]], dmax, ndiff, tol, nover, npx,
               100 * share, pass ? "ok" : "FAILED");
      }
    }
    printf("shader_rnr_mod: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }
}

void shader_rnr_mod_tick()
{
  // Each change gets a tick before its dump.
  static int  k = 0, n_warm = 0, n_same = 0;
  static long warm_size = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase((ZNode*) g_scene->FindLensByPath("Cam"));
    g_pupil->EmitCameraHomeRay();
    k = 1;
    return;
  }
  if (k == 1)
  {
    // The pupil may be resized after it is shown, by a window manager or by hand: wait until
    // three dumps in a row have one size.
    const long n = n_warm > 0 ? sm_warm_size() : 0;
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(sm_stem + "_warm", 1, false, false);
      return;
    }
    printf("shader_rnr_mod: the pupil's size has settled; taking six pictures, leave the window alone for 15 s.\n");
    k = 2;
  }
  const int i = k++ - 1;
  const int step = (i - 1) / 2, s = step / 3, p = step % 3;
  if (s < 2)
  {
    if ((i - 1) % 2 == 0)
    {
      sm_scenes[s]->SetRnrElements(true);
      sm_scenes[1 - s]->SetRnrElements(false);
      sm_mod->SetPath((ShaderRnrMod::Path_e) p);
    }
    else
    {
      g_pupil->EmitDumpImageRay(sm_file(s, p), 1, false, false);
    }
  }
  else if (i == 14)
  {
    // The test's core task ends here, with status 1 when a comparison failed; --auto-exit then exits.
    Gled::CoreTaskFinished("shader_rnr_mod.C", sm_analyse() > 0 ? 1 : 0);
  }
}

void shader_rnr_mod(const char* keep_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Tmp1");
  Gled::AddCoreTask("shader_rnr_mod.C");

  Scene *sc = new Scene("ShaderRnrMod");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  sm_lamps(sc);
  sm_mod = sm_lens<ShaderRnrMod>("ShaderRnrMod");
  ZNode *top = sm_node(sc, "Top", sm_mod, false, true);
  sm_scenes[0] = sm_node(top, "State", 0);
  sm_scenes[1] = sm_node(top, "Lamps", 0);
  sm_state_scene(sm_scenes[0]);
  sm_lamps_scene(sm_scenes[1]);
  sm_scenes[1]->SetRnrElements(false);

  ZNode *cam = sm_lens<ZNode>("Cam");
  sc->Add(cam);
  cam->SetPos(0, -7, 6);
  cam->SetRotByDegrees(90, -45, 0);

  sm_keep = keep_dir != 0;
  sm_stem = GForm("%s/shader_rnr_mod_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  TTimer *t = new TTimer("shader_rnr_mod_tick()", 1000, kTRUE);
  t->TurnOn();
}
