// Spheres drawn as renderables of the GL driver (GLED_RNR_RENDERABLES) and by gluSphere, in seven static scenes;
// compares the pictures. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace gled;

// In GledCore's GL renderer library: the renderables switch of every GL driver, and how many they drew.
namespace gled { void UseRenderables(Bool_t on); ULong64_t RenderablesDrawn(); }

namespace
{
  const int    rx_n_scenes = 7;
  const char  *rx_scene_names[rx_n_scenes] = { "mods", "lamps", "between", "blended", "old", "zero", "fog" };
  const char  *rx_way_names[2]             = { "off", "renderables" };
  ZNode       *rx_scenes[rx_n_scenes];
  ULong64_t    rx_drawn[rx_n_scenes];
  TString      rx_stem;
  bool         rx_keep = false;

  template<class T> T* rx_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  bool rx_grey = false; // Spheres grey, for the colours of the lamps.

  Sphere* rx_sphere(ZList* l, const char* name, Float_t x, Float_t y, Float_t a = 1, Float_t r = 0.8, Int_t lod = 20)
  {
    Sphere *s = rx_lens<Sphere>(name);
    s->SetRadius(r);
    s->SetLOD(lod);
    if (rx_grey)
      s->SetColor(0.8, 0.8, 0.8, a);
    else
      s->SetColor(0.3 + 0.1 * x, 0.6, 0.9 - 0.1 * x, a);
    s->SetPos(x, y, 0);
    l->Add(s);
    return s;
  }

  ZNode* rx_node(ZList* l, const char* name, ZGlass* mod, Bool_t self = true, Bool_t elements = true)
  {
    ZNode *n = rx_lens<ZNode>(name);
    l->Add(n);
    if (mod)
    {
      n->SetRnrMod(mod);
      n->SetModSelf(self);
      n->SetModElements(elements);
    }
    return n;
  }

  // A lamp is turned on in a scope that holds it: it needs a route to the scope's node.
  Lamp* rx_lamp(ZList* sc, const char* name, Float_t x, Float_t y, Float_t z, Float_t r, Float_t g, Float_t b)
  {
    Lamp *l = rx_lens<Lamp>(name);
    l->SetDrawLamp(false);
    l->SetPos(x, y, z);
    l->SetDiffuse(r, g, b);
    sc->Add(l);
    return l;
  }

  LampLink* rx_lamp_link(ZList* l, const char* name, Lamp* lamp, bool on)
  {
    LampLink *ll = rx_lens<LampLink>(name);
    ll->SetLamp(lamp);
    ll->SetTurnOn(on);
    ll->SetTurnOff( ! on);
    l->Add(ll);
    return ll;
  }

  // All groups Nop: a scope for the unscoped mods in it.
  ZRnrModList* rx_neutral(const char* name, ZGlass* mod = 0)
  {
    ZRnrModList *list = rx_lens<ZRnrModList>(name);
    if (mod) list->Add(mod);
    ZGlMaterial *mat = rx_lens<ZGlMaterial>(GForm("%sMaterial", name));
    mat->SetMatOp(ZRnrModBase::O_Nop);
    list->Add(mat);
    list->Add(rx_lens<ZGlLightModel>(GForm("%sLightModel", name)));
    list->Add(rx_lens<ZGlBlending>(GForm("%sBlending", name)));
    return list;
  }

  // Materials, blending and the light model varied over sibling scopes, as in rnr_state.C, with a colour
  // that colour material froze.
  void rx_mods_scene(ZNode* sc)
  {
    ZGlMaterial *red = rx_lens<ZGlMaterial>("Red");
    red->SetDiffuse(0.9, 0.2, 0.2, 1);
    red->SetSpecular(0.6, 0.6, 0.6, 1);
    red->SetShininess(30);
    red->SetModeOp(ZRnrModBase::O_Off);
    ZNode *reds = rx_node(sc, "RedScope", red);
    rx_sphere(reds, "R1", -6, 4);
    rx_sphere(reds, "R2", -4, 4);

    ZGlMaterial *glow = rx_lens<ZGlMaterial>("Glow");
    glow->SetEmission(0.3, 0.3, 0, 1);
    ZNode *glows = rx_node(sc, "GlowScope", glow);
    rx_sphere(glows, "G1", -2, 4);

    ZGlLightModel *flat = rx_lens<ZGlLightModel>("Flat");
    flat->SetShadeModelOp(ZRnrModBase::O_On);
    flat->SetShadeModel(GL_FLAT);
    ZNode *flats = rx_node(sc, "FlatScope", rx_neutral("FlatList", flat), false, true);
    rx_sphere(flats, "F1", 0, 4, 1, 0.8, 10);
    ZGlMaterial *unscoped = rx_lens<ZGlMaterial>("Unscoped");
    unscoped->SetEmission(0, 0, 0.4, 1);
    flats->Add(unscoped);
    rx_sphere(flats, "F2", 2, 4, 1, 0.8, 10);

    ZGlLightModel *unlit = rx_lens<ZGlLightModel>("Unlit");
    unlit->SetLightModelOp(ZRnrModBase::O_Off);
    ZNode *unlits = rx_node(sc, "UnlitScope", unlit);
    rx_sphere(unlits, "U1", 4, 4);

    // Front faces culled, so that the inside shows, under two-sided lighting.
    ZGlLightModel *inside = rx_lens<ZGlLightModel>("Inside");
    inside->SetLightModelOp(ZRnrModBase::O_On);
    inside->SetLiMoTwoSide(true);
    inside->SetLiMoLocViewer(true);
    inside->SetLiMoColorCtrl(GL_SEPARATE_SPECULAR_COLOR);
    inside->SetFaceCullOp(ZRnrModBase::O_On);
    inside->SetFaceCullMode(GL_FRONT);
    ZNode *insides = rx_node(sc, "InsideScope", inside);
    ZGlMaterial *back = rx_lens<ZGlMaterial>("BackMat");
    back->SetFace(GL_BACK);
    back->SetSpecular(0.9, 0.9, 0.9, 1);
    back->SetEmission(0, 0, 0.3, 1);
    back->SetShininess(30);
    ZNode *backs = rx_node(insides, "BackMatScope", back);
    rx_sphere(backs, "I1", -6, 0, 1, 1);

    ZGlBlending *depth = rx_lens<ZGlBlending>("DepthLequal");
    depth->SetDepthOp(ZRnrModBase::O_On);
    depth->SetDepthFunc(GL_LEQUAL);
    ZNode *depths = rx_node(sc, "DepthScope", depth);
    rx_sphere(depths, "D1", -3, 0);

    // Blending in place, with depth writes.
    ZGlBlending *glass = rx_lens<ZGlBlending>("InPlace");
    glass->SetBlendOp(ZRnrModBase::O_On);
    ZNode *glasses = rx_node(sc, "InPlaceScope", glass);
    rx_sphere(glasses, "B1", -1, 0, 0.5);

    ZGlMaterial *mode = rx_lens<ZGlMaterial>("TrackSpecular");
    mode->SetMatOp(ZRnrModBase::O_Off);
    mode->SetModeOp(ZRnrModBase::O_On);
    mode->SetModeColor(GL_SPECULAR);
    ZNode *modes = rx_node(sc, "TrackScope", mode);
    rx_sphere(modes, "M1", 1, 0);

    // Colour material off with the ambient and diffuse that it tracked left frozen: GL holds the last
    // sphere's colour, which the renderable draws leave as gluSphere does.
    rx_sphere(sc, "Before", 3, 0);
    ZGlMaterial *freeze = rx_lens<ZGlMaterial>("Freeze");
    freeze->SetMatOp(ZRnrModBase::O_Off);
    freeze->SetModeOp(ZRnrModBase::O_Off);
    ZNode *frozen = rx_node(sc, "FrozenScope", freeze);
    rx_sphere(frozen, "Frozen", 5, 0);

    ZGlLightModel *two = rx_lens<ZGlLightModel>("TwoSide");
    two->SetLightModelOp(ZRnrModBase::O_On);
    two->SetLiMoTwoSide(true);
    two->SetLiMoAmbient(0.4, 0.3, 0.3, 1);
    ZNode *twos = rx_node(sc, "TwoSideScope", two);
    ZGlMaterial *outer = rx_lens<ZGlMaterial>("FrontOuter");
    outer->SetFace(GL_FRONT);
    outer->SetSpecular(0.2, 0.9, 0.2, 1);
    outer->SetEmission(0, 0.3, 0, 1);
    ZNode *outers = rx_node(twos, "FrontOuterScope", outer);
    rx_sphere(outers, "T1", -4, -4);
    ZGlMaterial *both = rx_lens<ZGlMaterial>("BothInner");
    both->SetSpecular(0.9, 0.2, 0.2, 1);
    both->SetEmission(0.4, 0, 0, 1);
    ZNode *boths = rx_node(outers, "BothInnerScope", both);
    rx_sphere(boths, "T2", -2, -4);
    rx_sphere(sc, "Plain", 2, -4, 1, 1, 30);
  }

  // Lamps turned on and off in scopes; the scene's own lamp is on everywhere.
  void rx_lamps_scene(ZNode* sc)
  {
    GlobalLamps *with_red = rx_lens<GlobalLamps>("WithRed");
    ZNode *reds = rx_node(sc, "RedLit", with_red, false, true);
    with_red->Add(rx_lamp(reds, "RedLamp", -6, -2, 4, 1, 0.2, 0.2));
    rx_sphere(reds, "L1", -6, 4);
    rx_sphere(reds, "L2", -4, 4);
    GlobalLamps *with_blue = rx_lens<GlobalLamps>("WithBlueSpot");
    ZNode *blues = rx_node(reds, "BlueLit", with_blue, false, true);
    with_blue->Add(rx_lamp(blues, "BlueLamp", 6, -2, 4, 0.2, 0.2, 1));
    Lamp *spot = rx_lamp(blues, "SpotLamp", 0, 4, 6, 0.8, 0.8, 0.4);
    spot->SetLampScale(1);
    spot->RotateLF(1, 3, -TMath::PiOver2());
    spot->SetSpotCutOff(25);
    spot->SetSpotExp(4);
    with_blue->Add(spot);
    rx_sphere(blues, "L3", -2, 4);
    rx_sphere(blues, "L4", 0, 4);
    rx_sphere(reds, "L5", 2, 4);
    rx_sphere(sc, "L6", 4, 4);

    GlobalLamps *with_near = rx_lens<GlobalLamps>("WithNear");
    ZNode *nears = rx_node(sc, "NearLit", with_near, false, true);
    Lamp *near = rx_lamp(nears, "NearLamp", 2, -3, 2, 0.9, 0.9, 0.3);
    near->SetLampScale(1);
    near->SetLinAtt(0.1);
    near->SetQuadAtt(0.05);
    with_near->Add(near);
    rx_sphere(nears, "L7", 0, 0, 1, 1.2, 30);
    rx_sphere(nears, "L8", 3, 0);
    // A lamp equal to the first red one in a sibling scope: equal content, so the same render state.
    GlobalLamps *with_red2 = rx_lens<GlobalLamps>("WithRedAgain");
    ZNode *reds2 = rx_node(sc, "RedLitAgain", with_red2, false, true);
    with_red2->Add(rx_lamp(reds2, "RedLampAgain", -6, -2, 4, 1, 0.2, 0.2));
    rx_sphere(reds2, "L9", -4, -3);
    rx_sphere(reds2, "L10", -1, -3);
  }

  // Lamps and mods that change between consecutive spheres of one list.
  void rx_between_scene(ZNode* sc)
  {
    ZNode *row = rx_node(sc, "Row", rx_neutral("RowList"), false, true);
    Lamp  *green = rx_lamp(row, "GreenLamp", -4, -3, 3, 0.2, 1, 0.2);
    Lamp  *warm  = rx_lamp(row, "WarmLamp",   4, -3, 3, 1, 0.7, 0.3);
    rx_sphere(row, "B0", -6, 4);
    rx_lamp_link(row, "GreenOn", green, true);
    rx_sphere(row, "B1", -4, 4);
    ZGlMaterial *glow = rx_lens<ZGlMaterial>("Glow");
    glow->SetEmission(0.3, 0, 0.3, 1);
    row->Add(glow);
    rx_sphere(row, "B2", -2, 4);
    rx_lamp_link(row, "GreenOff", green, false);
    rx_sphere(row, "B3", 0, 4);
    ZGlLightModel *flat = rx_lens<ZGlLightModel>("Flat");
    flat->SetShadeModelOp(ZRnrModBase::O_On);
    flat->SetShadeModel(GL_FLAT);
    row->Add(flat);
    rx_sphere(row, "B4", 2, 4, 1, 0.8, 8);
    rx_lamp_link(row, "WarmOn", warm, true);
    rx_sphere(row, "B5", 4, 4, 1, 0.8, 8);
    ZGlColorFader *fader = rx_lens<ZGlColorFader>("Fader");
    fader->SetColorFac(1.4, 0.6, 0.6, 1);
    Sphere *faded = rx_sphere(row, "B6", -6, 0);
    faded->SetRnrMod(fader);
    ZGlLightModel *smooth = rx_lens<ZGlLightModel>("Smooth");
    smooth->SetShadeModelOp(ZRnrModBase::O_On);
    smooth->SetShadeModel(GL_SMOOTH);
    smooth->SetLiMoAmbient(0.1, 0.1, 0.4, 1);
    row->Add(smooth);
    rx_sphere(row, "B7", -4, 0);
    rx_lamp_link(row, "WarmOff", warm, false);
    rx_sphere(row, "B8", -2, 0);
    rx_lamp_link(row, "GreenOnAgain", green, true);
    rx_sphere(row, "B9", 0, 0);
    ZGlBlending *depth = rx_lens<ZGlBlending>("Always");
    depth->SetDepthOp(ZRnrModBase::O_On);
    depth->SetDepthFunc(GL_ALWAYS);
    row->Add(depth);
    rx_sphere(row, "B10", 2, 0, 1, 0.6);
    ZGlBlending *less = rx_lens<ZGlBlending>("Less");
    less->SetDepthOp(ZRnrModBase::O_On);
    less->SetDepthFunc(GL_LESS);
    row->Add(less);
    rx_sphere(row, "B11", 4, 0);
    rx_lamp_link(row, "GreenOffAgain", green, false);
    rx_sphere(row, "B12", 0, -4, 1, 1.2, 24);
  }

  // Blended spheres among opaque ones: the sorted ones go to the transparent pass.
  void rx_blended_scene(ZNode* sc)
  {
    rx_sphere(sc, "O1", -4, 2, 1, 1.2, 24);
    ZGlBlending *sorted = rx_lens<ZGlBlending>("Sorted");
    sorted->SetBlendOp(ZRnrModBase::O_On);
    sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
    sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
    // Back faces culled: with the pupil's back faces in lines and no depth writes they would show.
    ZGlLightModel *cull = rx_lens<ZGlLightModel>("Cull");
    cull->SetFaceCullOp(ZRnrModBase::O_On);
    ZNode *culls = rx_node(sc, "CullScope", cull);
    ZNode *blended = rx_node(culls, "SortedScope", sorted);
    rx_sphere(blended, "T1", -3, 1.5, 0.5, 1.2, 24);
    rx_sphere(blended, "T2", -1.5, 1, 0.4, 1, 24);
    rx_sphere(sc, "O2", 0, 2, 1, 1.2, 24);
    // Without the cull: falling back with depth writes off, drawn by gluSphere in place.
    ZNode *plain = rx_node(sc, "SortedPlainScope", sorted);
    rx_sphere(plain, "T3", 1.5, 1.5, 0.5, 1, 24);
    rx_sphere(sc, "O3", 3, 2, 1, 1, 24);
    ZGlBlending *ordered = rx_lens<ZGlBlending>("Ordered");
    ordered->SetBlendOp(ZRnrModBase::O_On);
    ordered->SetRnrAlgo(ZGlBlending::RA_Ordered);
    ordered->SetDepthMaskOp(ZRnrModBase::O_Off);
    ZNode *culls2  = rx_node(sc, "CullScope2", cull);
    ZNode *ordereds = rx_node(culls2, "OrderedScope", ordered);
    rx_sphere(ordereds, "T4", -2, -2, 0.6, 1.4, 24);
    rx_sphere(ordereds, "T5", 0, -2, 0.6, 1.4, 24);
    rx_sphere(sc, "O4", 2, -2, 1, 1.4, 24);
  }

  // Spheres near and far under GL 1's three fogs, and a blended one under the linear fog, in the transparent pass.
  void rx_fog_scene(ZNode* sc)
  {
    const Int_t   modes[3]   = { GL_LINEAR, GL_EXP, GL_EXP2 };
    const char   *names[3]   = { "FogLinear", "FogExp", "FogExp2" };
    const Float_t density[3] = { 0, 0.12, 0.09 };
    ZNode *scopes[3];
    for (int i = 0; i < 3; ++i)
    {
      ZGlBlending *fog = rx_lens<ZGlBlending>(names[i]);
      fog->SetFogOp(ZRnrModBase::O_On);
      fog->SetFogMode(modes[i]);
      fog->SetFogColor(0.55, 0.6, 0.7);
      fog->SetFogDensity(density[i]);
      fog->SetFogBeg(6);
      fog->SetFogEnd(14);
      scopes[i] = rx_node(sc, GForm("%sScope", names[i]), fog);
      rx_sphere(scopes[i], GForm("F%d", 2 * i), -4 + 4 * i, 2);
      rx_sphere(scopes[i], GForm("F%d", 2 * i + 1), -4 + 4 * i, -2);
    }
    ZGlLightModel *cull = rx_lens<ZGlLightModel>("FogCull");
    cull->SetFaceCullOp(ZRnrModBase::O_On);
    ZGlBlending *sorted = rx_lens<ZGlBlending>("FogSorted");
    sorted->SetBlendOp(ZRnrModBase::O_On);
    sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
    sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
    ZNode *blended = rx_node(rx_node(scopes[0], "FogCullScope", cull), "FogSortedScope", sorted);
    rx_sphere(blended, "FT", -2, 0, 0.5);
  }

  // Spheres interleaved with boxes, cylinders and text, which draws with fixed function, under mods: its font draws
  // FTGL's glyphs, the old way, not distance fields.
  void rx_old_scene(ZNode* sc)
  {
    ZRlFont *ftgl = rx_lens<ZRlFont>("FTGL font");
    ftgl->SetMode(ZRlFont::FM_Texture);
    ZGlMaterial *mat = rx_lens<ZGlMaterial>("Shiny");
    mat->SetSpecular(0.8, 0.8, 0.8, 1);
    mat->SetShininess(40);
    ZNode *row = rx_node(sc, "ShinyScope", mat);
    rx_sphere(row, "S1", -6, 4);
    Box *box = rx_lens<Box>("Box");
    box->SetABC(1.4, 1.4, 1.4);
    box->SetPos(-4, 4, 0);
    box->SetColor(0.9, 0.5, 0.2);
    row->Add(box);
    rx_sphere(row, "S2", -2, 4);
    Cylinder *cyl = rx_lens<Cylinder>("Cylinder");
    cyl->SetPos(0, 4, -0.7);
    cyl->SetHeight(1.4);
    cyl->SetROutBase(0.7); cyl->SetROutTop(0.5);
    cyl->SetColor(0.3, 0.8, 0.4);
    row->Add(cyl);
    rx_sphere(row, "S3", 2, 4);
    Text *text = rx_lens<Text>("Text");
    text->SetText("rex");
    text->SetFont(ftgl);
    text->SetPos(3.5, 3.5, 0.5);
    text->SetFGCol(1, 1, 0.3);
    row->Add(text);
    rx_sphere(row, "S4", 6, 4);

    ZGlLightModel *flat = rx_lens<ZGlLightModel>("Flat");
    flat->SetShadeModelOp(ZRnrModBase::O_On);
    flat->SetShadeModel(GL_FLAT);
    ZNode *flats = rx_node(sc, "FlatScope", flat);
    Box *box2 = rx_lens<Box>("FlatBox");
    box2->SetABC(1.2, 1.2, 1.2);
    box2->SetPos(-5, 0, 0);
    box2->SetColor(0.4, 0.4, 0.9);
    flats->Add(box2);
    rx_sphere(flats, "S5", -3, 0, 1, 0.8, 12);
    rx_sphere(flats, "S6", -1, 0, 1, 0.8, 12);
    Cylinder *cyl2 = rx_lens<Cylinder>("FlatCylinder");
    cyl2->SetPos(1, 0, -0.6);
    cyl2->SetHeight(1.2);
    cyl2->SetROutBase(0.6); cyl2->SetROutTop(0.6);
    cyl2->SetColor(0.9, 0.3, 0.6);
    flats->Add(cyl2);
    rx_sphere(flats, "S7", 3, 0, 1, 0.8, 12);
    Text *text2 = rx_lens<Text>("FlatText");
    text2->SetText("old");
    text2->SetFont(ftgl);
    text2->SetPos(4.5, -0.5, 0.5);
    flats->Add(text2);

    rx_sphere(sc, "S8", -4, -4);
    Box *box3 = rx_lens<Box>("PlainBox");
    box3->SetABC(1, 1, 1);
    box3->SetPos(-2, -4, 0);
    sc->Add(box3);
    rx_sphere(sc, "S9", 0, -4);
    rx_sphere(sc, "S10", 2, -4);
  }

  // Transforms without an inverse, which fall back: a sphere of radius 0, spheres under a node flattened to a
  // plane and under one of scale 0, in one list with spheres before and after them, which must all be drawn.
  void rx_zero_scene(ZNode* sc)
  {
    rx_sphere(sc, "Z1", -6, 4);
    rx_sphere(sc, "Radius0", -4, 4, 1, 0);
    rx_sphere(sc, "Z2", -2, 4);
    ZNode *flat = rx_node(sc, "Flattened", 0);
    flat->SetUseScale(true);
    flat->SetScales(1, 1, 0);
    rx_sphere(flat, "Disc1", 0, 4);
    rx_sphere(flat, "Disc2", 2, 4);
    ZNode *none = rx_node(sc, "Scale0", 0);
    none->SetUseScale(true);
    none->SetScales(0, 0, 0);
    rx_sphere(none, "Point", 4, 4);
    rx_sphere(sc, "Z3", 6, 4);
    rx_sphere(sc, "Z4", -4, 0, 1, 1.2, 24);
    rx_sphere(sc, "Radius0b", -1, 0, 1, 0);
    rx_sphere(sc, "Z5", 2, 0, 1, 1.2, 24);
    Box *box = rx_lens<Box>("Box");
    box->SetABC(1.4, 1.4, 1.4);
    box->SetPos(0, -4, 0);
    box->SetColor(0.9, 0.5, 0.2);
    sc->Add(box);
  }

  TString rx_file(int scene, int way)
  { return GForm("%s_%s_%s", rx_stem.Data(), rx_scene_names[scene], rx_way_names[way]); }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool rx_read(int scene, int way, std::vector<UChar_t>& pix)
  {
    const TString f = rx_file(scene, way) + ".tga";
    FILE *fp = fopen(f, "rb");
    if ( ! fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp) - 18;
    fseek(fp, 18, SEEK_SET);
    pix.resize(n > 0 ? n : 0);
    bool ok = n > 0 && (long) fread(&pix[0], 1, n, fp) == n;
    fclose(fp);
    if ( ! rx_keep) gSystem->Unlink(f);
    return ok;
  }

  // The size of the warm-up picture's file, 0 when there is none; removes the file.
  long rx_warm_size()
  {
    const TString f = rx_stem + "_warm.tga";
    FILE *fp = fopen(f, "rb");
    if ( ! fp) return 0;
    fseek(fp, 0, SEEK_END);
    const long n = ftell(fp);
    fclose(fp);
    gSystem->Unlink(f);
    return n;
  }

  // Returns the number of failed comparisons. A pair fails when more than max_share of its pixels differ by more than
  // tol in a channel.
  int rx_analyse()
  {
    const int    tol       = 2;
    const double max_share = 0.0005;
    int failed = 0;
    for (int s = 0; s < rx_n_scenes; ++s)
    {
      std::vector<UChar_t> a, b;
      if ( ! rx_read(s, 0, a) || ! rx_read(s, 1, b) || a.size() != b.size())
      {
        printf("rnr_renderables: %-8s images missing or of another size  FAILED\n", rx_scene_names[s]);
        ++failed;
        continue;
      }
      const size_t npx = a.size() / 3;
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
      // Only renderables go to the transparent pass: the old way draws the blended spheres in place.
      const bool   in_place = TString(rx_scene_names[s]) == "blended";
      const double share    = (double) nover / npx;
      const bool   pass     = (share <= max_share || in_place) && rx_drawn[s] > 0;
      if ( ! pass) ++failed;
      printf("rnr_renderables: %-8s off - renderables max %3d, differing %6zu, over %d %6zu of %zu (%.4f%%); "
             "renderables drawn %llu%s  %s\n",
             rx_scene_names[s], dmax, ndiff, tol, nover, npx, 100 * share, (unsigned long long) rx_drawn[s],
             in_place ? "; the old way draws the blended in place, not compared" : "", pass ? "ok" : "FAILED");
    }
    printf("rnr_renderables: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }
}

void rnr_renderables_tick()
{
  // Per scene: show it with renderables off, dump, turn them on, dump, turn them off; one tick each, as the
  // switch takes effect at the next render.
  static int       k = 0, n_warm = 0, n_same = 0;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase((ZNode*) g_scene->FindLensByPath("Cam"));
    g_pupil->EmitCameraHomeRay();
    UseRenderables(false);
    k = 1;
    return;
  }
  if (k == 1)
  {
    // The pupil may be resized after it is shown: wait until three dumps in a row have one size.
    const long n = n_warm > 0 ? rx_warm_size() : 0;
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rx_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_renderables: the pupil's size has settled; taking %d pictures.\n", 2 * rx_n_scenes);
    k = 2;
  }
  const int i = k++ - 2, s = i / 5, step = i % 5;
  if (s < rx_n_scenes)
  {
    switch (step)
    {
      case 0:
        for (int j = 0; j < rx_n_scenes; ++j) rx_scenes[j]->SetRnrElements(j == s);
        break;
      case 1:
        g_pupil->EmitDumpImageRay(rx_file(s, 0), 1, false, false);
        break;
      case 2:
        UseRenderables(true);
        drawn_before = RenderablesDrawn();
        break;
      case 3:
        g_pupil->EmitDumpImageRay(rx_file(s, 1), 1, false, false);
        break;
      case 4:
        UseRenderables(false);
        rx_drawn[s] = RenderablesDrawn() - drawn_before;
        break;
    }
  }
  else if (s == rx_n_scenes && step == 0)
  {
    // The test's core task ends here, with status 1 when a comparison failed; --auto-exit then exits.
    Gled::CoreTaskFinished("rnr_renderables.C", rx_analyse() > 0 ? 1 : 0);
  }
}

void rnr_renderables(const char* keep_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::AddCoreTask("rnr_renderables.C");

  Scene *sc = new Scene("RnrRenderables");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *lamp = rx_lamp(sc, "Lamp", 0, 0, 20, 0.7, 0.7, 0.7);
  sc->GetGlobLamps()->Add(lamp);

  ZNode *top = rx_node(sc, "Top", 0);
  for (int s = 0; s < rx_n_scenes; ++s) rx_scenes[s] = rx_node(top, rx_scene_names[s], 0);
  rx_mods_scene(rx_scenes[0]);
  rx_grey = true;
  rx_lamps_scene(rx_scenes[1]);
  rx_between_scene(rx_scenes[2]);
  rx_grey = false;
  rx_blended_scene(rx_scenes[3]);
  rx_old_scene(rx_scenes[4]);
  rx_zero_scene(rx_scenes[5]);
  rx_fog_scene(rx_scenes[6]);
  for (int s = 1; s < rx_n_scenes; ++s) rx_scenes[s]->SetRnrElements(false);

  ZNode *cam = rx_lens<ZNode>("Cam");
  sc->Add(cam);
  cam->SetPos(0, -7, 6);
  cam->SetRotByDegrees(90, -45, 0);

  rx_keep = keep_dir != 0;
  rx_stem = GForm("%s/rnr_renderables_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  TTimer *t = new TTimer("rnr_renderables_tick()", 1000, kTRUE);
  t->TurnOn();
}
