// WSSeeds drawn as strokes, renderables of the GL driver (GLED_RNR_RENDERABLES), and as the old tube, in static scenes;
// compares the pictures. See test/README.md.
#include <Gled/GledNS.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

using namespace gled;

// In GledCore's and Geom1's GL renderer libraries: the renderables switch of every GL driver and how many they
// drew; the old tubes the seeds' renderers built.
namespace gled { void UseRenderables(Bool_t on); ULong64_t RenderablesDrawn(); ULong64_t WSSeedTubesBuilt(); }

namespace
{
  struct RsShot
  {
    TString               fName;   // Of the picture: <scene>_<what>_<off|renderables>.
    Int_t                 fScene;
    bool                  bRenderables;
    std::function<void()> fSetup;  // Run in the tick before the picture, under the locks it takes.
    double                fMaxShare = 0;
    ULong64_t             fDrawn = 0, fTubes = 0;
  };

  // The share of pixels with a channel more than 2 levels apart: 0.05%, and 0.2% where a seed leaves its plane
  // and the frame mixed along a segment turns the sheath against the slid one (test/README.md).
  const int    rs_tol        = 2;
  const double rs_max_share  = 0.0005;
  const double rs_max_turned = 0.002;

  std::vector<TString> rs_scene_names;
  std::vector<ZNode*>  rs_scenes;
  std::vector<RsShot>  rs_shots;
  TString              rs_stem, rs_only;
  bool                 rs_keep = false;

  template<class T> T* rs_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* rs_node(ZList* l, const char* name, ZGlass* mod = 0)
  {
    ZNode *n = rs_lens<ZNode>(name);
    l->Add(n);
    if (mod) n->SetRnrMod(mod);
    return n;
  }

  // Scenes are added only when rs_only is empty or names them.
  ZNode* rs_scene(ZNode* top, const char* name)
  {
    if ( ! rs_only.IsNull() && ! rs_only.Contains(name)) return 0;
    ZNode *n = rs_node(top, name);
    n->SetRnrElements(false);
    rs_scene_names.push_back(name);
    rs_scenes.push_back(n);
    return n;
  }

  WSSeed* rs_seed(ZList* l, const char* name, Float_t r, Float_t g, Float_t b, Int_t tl = 16, Int_t pl = 16)
  {
    WSSeed *s = rs_lens<WSSeed>(name);
    s->SetFat(true);
    s->SetTLevel(tl);
    s->SetPLevel(pl);
    s->SetColor(r, g, b);
    l->Add(s);
    return s;
  }

  // A point at pos whose x axis is dir, rolled by roll about it from the frame whose z is nearest to z up;
  // spread is the sheath's opening angle, in degrees.
  WSPoint* rs_point(WSSeed* s, const HVectorD& pos, HVectorD dir, Float_t w, Float_t spread = 0, Float_t tension = 1,
                    Double_t roll = 0)
  {
    dir.Normalize();
    HVectorD z(0, 0, 1);
    z -= dir * z.Dot(dir);
    if (z.Mag() < 1e-6) z = HVectorD(0, 1, 0) - dir * dir.y;
    z.Normalize();
    HTransD t;
    t.SetBaseVec(1, dir);
    t.SetBaseVec(2, z.Cross(dir));
    t.SetBaseVec(3, z);
    t.SetPos(pos);
    t.RotateLF(2, 3, roll);
    WSPoint *p = new WSPoint(GForm("%s P%d", s->GetName(), s->GetSize()));
    p->SetTrans(t);
    p->SetW(w);
    p->SetS(spread * TMath::DegToRad());
    p->SetT(tension);
    g_queen->CheckIn(p);
    s->Add(p);
    return p;
  }

  // A wavy seed along x through y0, its points' x axes along the curve, in the plane z0 unless lifted out of it;
  // returns the points. In a plane the slid frame and the mixed one are the same.
  std::vector<WSPoint*> rs_wave(WSSeed* s, Float_t y0, Float_t z0, Int_t n, Float_t w, Float_t amp,
                                Float_t tension = 1, Double_t roll_step = 0, Float_t lift = 0)
  {
    std::vector<WSPoint*> ps;
    for (int i = 0; i < n; ++i)
    {
      const Double_t x = -5 + 10.0 * i / (n - 1), ph = 1.3 * x;
      const HVectorD pos(x, y0 + amp * std::sin(ph), z0 + lift * amp * std::cos(0.7 * ph));
      const HVectorD dir(1, 1.3 * amp * std::cos(ph), -lift * 0.7 * 1.3 * amp * std::sin(0.7 * ph));
      ps.push_back(rs_point(s, pos, dir, w, 0, tension, roll_step * i));
    }
    return ps;
  }

  void rs_shot(const TString& scene_what, Int_t scene, bool renderables, std::function<void()> setup = {},
               double max_share = rs_max_share)
  {
    RsShot s;
    s.fName        = scene_what + (renderables ? "_renderables" : "_off");
    s.fScene       = scene;
    s.bRenderables = renderables;
    s.fSetup       = setup;
    s.fMaxShare    = max_share;
    rs_shots.push_back(s);
  }

  // Each scene as a stroke first, so that no tube is built before it, then the old way.
  void rs_both(Int_t scene, double max_share = rs_max_share)
  {
    const TString n = rs_scene_names[scene];
    rs_shot(n, scene, true, {}, max_share);
    rs_shot(n, scene, false);
  }

  //----------------------------------------------------------------------------
  // The scenes
  //----------------------------------------------------------------------------

  // Straight seeds, with varying widths and opening angles; the second closed at both ends by width zero.
  void rs_straight(ZNode* sc)
  {
    WSSeed *a = rs_seed(sc, "Straight", 0.9, 0.5, 0.3);
    const Float_t w[] = { 0.3, 0.7, 0.4, 0.9, 0.5 }, sp[] = { 0, 27, -23, 14, -9 };
    for (int i = 0; i < 5; ++i) rs_point(a, HVectorD(-5 + 2.5 * i, 2.5, 0), HVectorD(1, 0, 0), w[i], sp[i]);
    WSSeed *b = rs_seed(sc, "StraightClosed", 0.4, 0.7, 0.9, 12, 24);
    const Float_t w2[] = { 0, 0.8, 0.3, 1, 0 }, sp2[] = { 62, 0, 23, -18, -62 };
    for (int i = 0; i < 5; ++i) rs_point(b, HVectorD(-5 + 2.5 * i, -1.5, 0), HVectorD(1, 0, 0), w2[i], sp2[i]);
  }

  // Opening angles at points with unequal distances to their neighbours, where the slope per unit of the
  // parameter, the spread's old unit, would open them differently: a straight seed and a wave.
  void rs_opening(ZNode* sc)
  {
    WSSeed *a = rs_seed(sc, "OpeningStraight", 0.9, 0.7, 0.3);
    const Float_t x[] = { -6, -5.4, -2.5, -1.9, 2.5, 6 }, w[] = { 0.2, 0.4, 0.5, 0.6, 0.4, 0.2 },
                  sp[] = { 40, 30, -20, 25, -35, -30 };
    for (int i = 0; i < 6; ++i) rs_point(a, HVectorD(x[i], 2.5, 0), HVectorD(1, 0, 0), w[i], sp[i]);
    WSSeed *b = rs_seed(sc, "OpeningWave", 0.4, 0.8, 0.9);
    const Float_t xb[] = { -6, -4.8, -4.3, -1, 0.2, 4.5, 6 };
    for (int i = 0; i < 7; ++i)
      rs_point(b, HVectorD(xb[i], -1.5 + std::sin(0.8 * xb[i]), 0), HVectorD(1, 0.8 * std::cos(0.8 * xb[i]), 0),
               0.35 + 0.1 * (i % 3), (i % 2) ? 30 : -30);
  }

  // A Lissajou curve and one from formulas, made by the seed, in the plane z = 0.
  void rs_curved(ZNode* sc)
  {
    WSSeed *s = rs_seed(sc, "Lissajou", 0.8, 0.8, 0.3);
    s->MakeLissajou(0, 0.9 * TMath::TwoPi(), 14, 5, 1, 0, 3.5, 2, 0, 0, 3, 0.5, 0.35);
    WSSeed *f = rs_seed(sc, "Formulas", 0.3, 0.8, 0.5, 8, 12);
    f->MakeFromFormulas(-4, 4, 9, "x", "0.15*x*x - 4.5", "0*x", 0.25);
  }

  // Out of a plane, where the mixed frame turns from the slid one inside a segment: 64 steps around hide it.
  void rs_spatial(ZNode* sc)
  {
    WSSeed *s = rs_seed(sc, "Lissajou3D", 0.8, 0.8, 0.3, 16, 64);
    s->MakeLissajou(0, 0.9 * TMath::TwoPi(), 14, 5, 1, 0, 2.5, 2, 0, 1, 3, 0.5, 0.35);
    rs_wave(rs_seed(sc, "Lifted", 0.4, 0.6, 0.9, 16, 64), -3.5, 0, 6, 0.35, 1, 1, 0, 0.8);
  }

  // Three waves with tensions 0.4, 1 and 2.5.
  void rs_tension(ZNode* sc)
  {
    rs_wave(rs_seed(sc, "Tension0.4", 0.9, 0.4, 0.4), 3, 0, 6, 0.35, 1, 0.4);
    rs_wave(rs_seed(sc, "Tension1",   0.4, 0.9, 0.4), 0, 0, 6, 0.35, 1, 1);
    rs_wave(rs_seed(sc, "Tension2.5", 0.4, 0.4, 0.9), -3, 0, 6, 0.35, 1, 2.5);
  }

  // UpFromPoints: the points' own z axes, which for the first seed are the slid ones; the second's points are
  // rolled about their x axes, and 64 steps around hide the turn of the sheath; the third slides past them.
  void rs_up(ZNode* sc)
  {
    WSSeed *a = rs_seed(sc, "UpFromPoints", 0.9, 0.6, 0.2);
    a->SetUpFromPoints(true);
    rs_wave(a, 3, 0, 7, 0.4, 1);
    WSSeed *b = rs_seed(sc, "UpRolled", 0.2, 0.9, 0.6, 16, 64);
    b->SetUpFromPoints(true);
    rs_wave(b, 0, 0, 7, 0.4, 1, 1, 0.9);
    rs_wave(rs_seed(sc, "Slid", 0.2, 0.6, 0.9), -3, 0, 7, 0.4, 1, 1, 0.9);
  }

  // Under a parent scaled unevenly and rotated.
  void rs_parent(ZNode* sc)
  {
    ZNode *p = rs_node(sc, "ScaledTurned");
    p->SetUseScale(true);
    p->SetScales(1.3, 0.7, 1.6);
    p->SetRotByDegrees(25, 15, -20);
    rs_wave(rs_seed(p, "UnderParent", 0.7, 0.4, 0.8), 1, 0, 6, 0.4, 1.2);
    ZNode *q = rs_node(sc, "Turned");
    q->SetPos(0, -3, 0);
    q->SetRotByDegrees(-30, 0, 40);
    rs_wave(rs_seed(q, "UnderTurned", 0.4, 0.8, 0.7, 10, 20), 0, 0, 5, 0.35, 0.8);
  }

  // A shiny material, a coloured lamp in a scope, flat shading, two-sided lighting with a back material.
  void rs_lamps(ZNode* sc)
  {
    ZGlMaterial *shiny = rs_lens<ZGlMaterial>("Shiny");
    shiny->SetSpecular(0.9, 0.9, 0.9, 1);
    shiny->SetShininess(40);
    rs_wave(rs_seed(rs_node(sc, "ShinyScope", shiny), "Shiny", 0.8, 0.3, 0.3), 3.5, 0, 6, 0.4, 0.8);

    GlobalLamps *with_blue = rs_lens<GlobalLamps>("WithBlue");
    ZNode *blues = rs_node(sc, "BlueLit", with_blue);
    blues->SetModSelf(false);
    Lamp *blue = rs_lens<Lamp>("BlueLamp");
    blue->SetDrawLamp(false);
    blue->SetPos(4, -2, 3);
    blue->SetDiffuse(0.3, 0.4, 1);
    blue->SetLampScale(1);
    blue->SetLinAtt(0.1);
    blues->Add(blue);
    with_blue->Add(blue);
    rs_wave(rs_seed(blues, "BlueLit", 0.8, 0.8, 0.8), 1.2, 0, 6, 0.4, 0.8);

    ZGlLightModel *flat = rs_lens<ZGlLightModel>("Flat");
    flat->SetShadeModelOp(ZRnrModBase::O_On);
    flat->SetShadeModel(GL_FLAT);
    rs_wave(rs_seed(rs_node(sc, "FlatScope", flat), "Flat", 0.5, 0.8, 0.4, 8, 10), -1.2, 0, 6, 0.4, 0.8);

    ZGlLightModel *two = rs_lens<ZGlLightModel>("TwoSide");
    two->SetLightModelOp(ZRnrModBase::O_On);
    two->SetLiMoTwoSide(true);
    two->SetLiMoAmbient(0.3, 0.2, 0.2, 1);
    ZNode *twos = rs_node(sc, "TwoSideScope", two);
    ZGlMaterial *back = rs_lens<ZGlMaterial>("BackMat");
    back->SetFace(GL_BACK);
    back->SetEmission(0, 0, 0.4, 1);
    rs_wave(rs_seed(rs_node(twos, "BackScope", back), "TwoSide", 0.9, 0.7, 0.3), -3.5, 0, 6, 0.4, 0.8);
  }

  // A blended seed in front of an opaque one, back faces culled.
  void rs_blended(ZNode* sc)
  {
    rs_wave(rs_seed(sc, "Behind", 0.3, 0.7, 0.9), 2, -1, 6, 0.6, 1);
    ZGlLightModel *cull = rs_lens<ZGlLightModel>("Cull");
    cull->SetFaceCullOp(ZRnrModBase::O_On);
    ZGlBlending *sorted = rs_lens<ZGlBlending>("Sorted");
    sorted->SetBlendOp(ZRnrModBase::O_On);
    sorted->SetRnrAlgo(ZGlBlending::RA_Sorted);
    sorted->SetDepthMaskOp(ZRnrModBase::O_Off);
    WSSeed *s = rs_seed(rs_node(rs_node(sc, "CullScope", cull), "SortedScope", sorted), "Blended", 0.9, 0.5, 0.2);
    s->SetColor(0.9, 0.5, 0.2, 0.5);
    rs_wave(s, 0.5, 1, 6, 0.8, 1);
  }

  // Six seeds of equal steps in a row: the program and the patch are bound once per render.
  void rs_row(ZNode* sc)
  {
    for (int k = 0; k < 6; ++k)
      rs_wave(rs_seed(sc, GForm("Row%d", k), 0.3 + 0.1 * k, 0.6, 0.9 - 0.1 * k), 4 - 1.6 * k, 0, 6, 0.3, 0.5);
  }

  // A seed sets its line width and gives the scope's back, 3 pixels; a flat box after it, drawn the old way, shows
  // its back face as lines of the width left in GL.
  void rs_widths(ZNode* sc)
  {
    ZGlBlending *wide = rs_lens<ZGlBlending>("Wide");
    wide->SetAntiAliasOp(ZRnrModBase::O_On);
    wide->SetPointSmooth(false);
    wide->SetLineSmooth(false);
    wide->SetLineWidth(3);
    ZGlLightModel *cull = rs_lens<ZGlLightModel>("Cull");
    cull->SetFaceCullOp(ZRnrModBase::O_On);
    ZNode *scope = rs_node(sc, "WideScope", wide);
    rs_wave(rs_seed(rs_node(scope, "CullScope", cull), "Widths", 0.5, 0.8, 0.4), 1.5, 0, 6, 0.5, 0.8);
    Box *flat = rs_lens<Box>("Flat box");
    flat->SetABC(5, 2, 0);
    flat->SetColor(0.9, 0.6, 0.3);
    flat->SetPos(0, -2.5, 0);
    scope->Add(flat);
  }

  WSPoint *rs_moved = 0;

  std::vector<WSSeed*> rs_textured;

  // Textured seeds, as WS_demo.C's, under MODULATE by pictures that are not symmetric: one plain, one with stretch
  // and twist at its points, one with its length renormalised and an offset and a scale of U and V.
  void rs_texture(ZNode* sc)
  {
    const TString demos = GForm("%s/demos/Geom1", gSystem->Getenv("GLEDSYS"));
    const char *files[2] = { "gledlogo.png", "earth.png" };
    ZImage *im[2];
    for (int i = 0; i < 2; ++i)
    {
      im[i] = rs_lens<ZImage>(GForm("Seed image %d", i));
      im[i]->SetFile(demos + "/" + files[i]);
      im[i]->SetEnvMode(GL_MODULATE);
      im[i]->SetMagFilter(GL_LINEAR);
      im[i]->SetMinFilter(GL_LINEAR);
      im[i]->Load();
    }
    WSSeed *a = rs_seed(sc, "TexturedPlain", 0.9, 0.9, 0.8, 16, 24);
    rs_wave(a, 3, 0, 6, 0.5, 0.8);
    a->SetTexture(im[0]);
    WSSeed *b = rs_seed(sc, "TexturedTwist", 0.8, 0.9, 0.9, 16, 24);
    std::vector<WSPoint*> ps = rs_wave(b, 0, 0, 6, 0.5, 0.8);
    for (size_t i = 0; i < ps.size(); ++i)
    {
      ps[i]->SetStretch(0.5 + 0.3 * i);
      ps[i]->SetTwist(0.15 * i - 0.3);
    }
    b->SetTexture(im[1]);
    WSSeed *c = rs_seed(sc, "TexturedRenorm", 0.9, 0.8, 0.9, 16, 24);
    rs_wave(c, -3, 0, 6, 0.5, 1.2);
    c->SetRenormLen(true);
    c->SetLength(7);
    c->SetTexUScale(1.7);
    c->SetTexVScale(0.6);
    c->SetTexUOffset(0.3);
    c->SetTexVOffset(0.25);
    c->SetTexture(im[0]);
    rs_textured = { a, b, c };
  }

  void rs_edit(ZNode* sc)
  {
    std::vector<WSPoint*> ps = rs_wave(rs_seed(sc, "Edited", 0.9, 0.4, 0.6), 0, 0, 7, 0.5, 1.5);
    rs_moved = ps[3];
  }

  WSSeed *rs_dup_a = 0, *rs_dup_b = 0;

  // The same seed with one point given twice, a segment of length zero: the old tube divides by zero there.
  void rs_zero(ZNode* sc)
  {
    rs_dup_a = rs_seed(sc, "NoDouble", 0.8, 0.6, 0.3);
    rs_dup_b = rs_seed(sc, "Double", 0.8, 0.6, 0.3);
    for (WSSeed *s : { rs_dup_a, rs_dup_b })
    {
      for (int i = 0; i < 6; ++i)
      {
        const Double_t x = -5 + 2 * i;
        rs_point(s, HVectorD(x, std::sin(x), 0), HVectorD(1, std::cos(x), 0), 0.5);
        if (s == rs_dup_b && i == 2) rs_point(s, HVectorD(x, std::sin(x), 0), HVectorD(1, std::cos(x), 0), 0.5);
      }
    }
    rs_dup_b->SetRnrSelf(false);
  }

  WSSeed *rs_hairpin = 0;

  // A U-turn whose middle ring's tangent is the first point's y axis, with two steps per segment: the old
  // tube's slide divides by zero there.
  void rs_hairpin_scene(ZNode* sc)
  {
    rs_hairpin = rs_seed(sc, "Hairpin", 0.6, 0.9, 0.5, 2, 48);
    rs_point(rs_hairpin, HVectorD(-2, -1, 0), HVectorD(1, 0, 0), 0.5);
    rs_point(rs_hairpin, HVectorD(-2,  2, 0), HVectorD(-1, 0, 0), 0.5);
  }

  //----------------------------------------------------------------------------
  // Pictures
  //----------------------------------------------------------------------------

  // The picture's file without its extension, which the dump adds.
  TString rs_file(const TString& name) { return rs_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool rs_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(rs_file(name) + ".tga", "rb");
    if ( ! fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp) - 18;
    fseek(fp, 18, SEEK_SET);
    pix.resize(n > 0 ? n : 0);
    bool ok = n > 0 && (long) fread(&pix[0], 1, n, fp) == n;
    fclose(fp);
    return ok;
  }

  // The pixels with a channel more than tol apart, and the largest difference.
  bool rs_diff(const TString& a, const TString& b, size_t& over, int& dmax, size_t& npx, int tol)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! rs_read(a, pa) || ! rs_read(b, pb) || pa.size() != pb.size()) return false;
    npx  = pa.size() / 3;
    over = 0;
    dmax = 0;
    for (size_t i = 0; i < npx; ++i)
    {
      int d = 0;
      for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) pa[3*i + c] - (int) pb[3*i + c]));
      dmax = std::max(dmax, d);
      if (d > tol) ++over;
    }
    return true;
  }

  const RsShot* rs_find(const TString& name)
  {
    for (const RsShot &s : rs_shots) if (s.fName == name) return &s;
    return 0;
  }

  // Returns the number of failed checks.
  int rs_analyse()
  {
    const int tol = rs_tol;
    int failed = 0;

    // The old tube against the stroke, and that a stroke drew and built no tube.
    for (const RsShot &s : rs_shots)
    {
      if ( ! s.bRenderables) continue;
      const TString base = s.fName(0, s.fName.Length() - 12);
      const RsShot *off  = rs_find(base + "_off");
      bool   pass = s.fDrawn > 0 && s.fTubes == 0;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      if (off && ! rs_diff(off->fName, s.fName, over, dmax, npx, tol)) pass = false;
      const double share = (double) over / npx;
      if (off && share > s.fMaxShare) pass = false;
      if ( ! pass) ++failed;
      if (off)
        printf("rnr_stroke: %-12s off - renderables max %3d, over %d %5zu of %zu (%.4f%%, max %.2f%%); renderables "
               "drawn %llu, tubes built %llu, then %llu by the old way  %s\n",
               base.Data(), dmax, tol, over, npx, 100 * share,
               100 * s.fMaxShare, (unsigned long long) s.fDrawn, (unsigned long long) s.fTubes,
               (unsigned long long) off->fTubes, pass ? "ok" : "FAILED");
      else
        printf("rnr_stroke: %-12s renderables only; renderables drawn %llu, tubes built %llu  %s\n", base.Data(),
               (unsigned long long) s.fDrawn, (unsigned long long) s.fTubes, pass ? "ok" : "FAILED");
    }

    // Pictures that must be equal, or must differ.
    struct Pair { const char *fA, *fB; bool bEqual; const char *fWhy; };
    const Pair pairs[] = {
      { "edit_renderables",          "edit_moved_renderables",       false, "the edit reaches the stroke" },
      { "zero_renderables",          "zero_double_renderables",      true,  "a segment of length zero draws nothing" },
      { "hairpin_slid_renderables",  "hairpin_points_renderables",   true,  "the slide passes the hairpin" },
      { "texture_renderables",       "texture_moved_renderables",    false, "the offset and scale of U and V reach the "
                                                                            "stroke" },
    };
    for (const Pair &p : pairs)
    {
      if ( ! rs_find(p.fA) || ! rs_find(p.fB)) continue;
      size_t over = 0, npx = 1;
      int    dmax = 0;
      bool   pass = rs_diff(p.fA, p.fB, over, dmax, npx, tol);
      pass = pass && (p.bEqual ? over == 0 : over > 1000);
      if ( ! pass) ++failed;
      printf("rnr_stroke: %-18s %s %-20s max %3d, over %d %6zu: %s  %s\n", p.fA, p.bEqual ? "==" : "!=", p.fB, dmax,
             tol, over, p.fWhy, pass ? "ok" : "FAILED");
    }
    printf("rnr_stroke: %s\n", failed ? "FAILED" : "all passed");
    return failed;
  }

  void rs_clean()
  {
    if (rs_keep) return;
    for (const RsShot &s : rs_shots) gSystem->Unlink(rs_file(s.fName) + ".tga");
  }
}

void rnr_stroke_tick()
{
  // Per shot: in one tick show its scene, run its setup, set the switch; dump in the next. The switch takes
  // effect at the next render. The counts of a shot are read in the tick after its picture.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t drawn_before = 0, tubes_before = 0;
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
    long n = 0;
    if (n_warm > 0)
    {
      FileStat_t st;
      if (gSystem->GetPathInfo(rs_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(rs_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(rs_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_stroke: the pupil's size has settled; taking %zu pictures.\n", rs_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The counts of the shot before, then the next shot set up.
    UseRenderables(false);
    const ULong64_t drawn = RenderablesDrawn(), tubes = WSSeedTubesBuilt();
    if (shot >= 0)
    {
      rs_shots[shot].fDrawn = drawn - drawn_before;
      rs_shots[shot].fTubes = tubes - tubes_before;
    }
    if (++shot >= (int) rs_shots.size())
    {
      const int failed = rs_analyse();
      rs_clean();
      // The test's core task ends here, with status 1 when a check failed; --auto-exit then exits.
      Gled::CoreTaskFinished("rnr_stroke.C", failed > 0 ? 1 : 0);
      k = 4;
      return;
    }
    RsShot &s = rs_shots[shot];
    for (size_t j = 0; j < rs_scenes.size(); ++j) rs_scenes[j]->SetRnrElements((int) j == s.fScene);
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    drawn_before = RenderablesDrawn();
    tubes_before = tubes;
    k = 3;
    return;
  }
  if (k == 3)
  {
    g_pupil->EmitDumpImageRay(rs_file(rs_shots[shot].fName), 1, false, false);
    k = 2;
  }
}

// keep_dir keeps the pictures there; only, when given, names the scenes to take.
void rnr_stroke(const char* keep_dir = 0, const char* only = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");
  Gled::AddCoreTask("rnr_stroke.C");
  rs_only = only ? only : "";

  Scene *sc = new Scene("RnrStroke");
  g_queen->CheckIn(sc);
  g_queen->Add(sc);
  g_scene = sc;

  Lamp *lamp = rs_lens<Lamp>("Lamp");
  lamp->SetDrawLamp(false);
  lamp->SetPos(-3, -4, 20);
  lamp->SetDiffuse(0.75, 0.75, 0.75);
  sc->Add(lamp);
  sc->GetGlobLamps()->Add(lamp);

  ZNode *top = rs_node(sc, "Top");
  ZNode *n;
  if ((n = rs_scene(top, "straight"))) { rs_straight(n); rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "opening")))  { rs_opening(n);  rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "curved")))   { rs_curved(n);   rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "spatial")))  { rs_spatial(n);  rs_both(rs_scenes.size() - 1, rs_max_turned); }
  if ((n = rs_scene(top, "tension")))  { rs_tension(n);  rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "up")))       { rs_up(n);       rs_both(rs_scenes.size() - 1, rs_max_turned); }
  if ((n = rs_scene(top, "parent")))   { rs_parent(n);   rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "lamps")))    { rs_lamps(n);    rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "blended")))  { rs_blended(n);  rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "row")))      { rs_row(n);      rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "widths")))   { rs_widths(n);   rs_both(rs_scenes.size() - 1); }
  if ((n = rs_scene(top, "edit")))
  {
    rs_edit(n);
    const Int_t s = rs_scenes.size() - 1;
    rs_both(s);
    // One point moved, under its lock, with the strokes on.
    rs_shot("edit_moved", s, true, []() { GLensWriteHolder wlck(rs_moved); rs_moved->SetPos(0.2, 1.6, 0); });
    rs_shot("edit_moved", s, false);
  }
  if ((n = rs_scene(top, "texture")))
  {
    rs_texture(n);
    const Int_t s = rs_scenes.size() - 1;
    rs_both(s);
    // An offset and a scale changed between renders, under the seeds' locks.
    auto move_uv = []()
    {
      for (WSSeed *x : rs_textured)
      {
        GLensWriteHolder wlck(x);
        x->SetTexUOffset(x->GetTexUOffset() + 0.37);
        x->SetTexVScale(x->GetTexVScale() * 1.6);
      }
    };
    rs_shot("texture_moved", s, true, move_uv);
    rs_shot("texture_moved", s, false);
  }
  if ((n = rs_scene(top, "zero")))
  {
    rs_zero(n);
    const Int_t s = rs_scenes.size() - 1;
    rs_both(s);
    auto show_b = [](bool b) { return [b]() { rs_dup_a->SetRnrSelf( ! b); rs_dup_b->SetRnrSelf(b); }; };
    rs_shot("zero_double", s, true, show_b(true));
    // The old tube of a segment of length zero, to look at: not compared.
    rs_shot("zero_double_old", s, false);
  }
  if ((n = rs_scene(top, "hairpin")))
  {
    rs_hairpin_scene(n);
    const Int_t s = rs_scenes.size() - 1;
    rs_shot("hairpin_slid", s, true);
    rs_shot("hairpin_points", s, true, []() { rs_hairpin->SetUpFromPoints(true); });
    // The old tube of the hairpin, to look at: not compared.
    rs_shot("hairpin_old", s, false);
  }

  ZNode *cam = rs_lens<ZNode>("Cam");
  sc->Add(cam);
  cam->SetPos(0, -8, 8);
  cam->SetRotByDegrees(90, -45, 0);

  rs_keep = keep_dir != 0;
  rs_stem = GForm("%s/rnr_stroke_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  TTimer *t = new TTimer("rnr_stroke_tick()", 1000, kTRUE);
  t->TurnOn();
}
