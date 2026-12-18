// The transparent pass of the GL driver (GLED_RNR_RENDERABLES): renderables under a sorted or an ordered ZGlBlending,
// listed at the traversal with their op's sort point and drawn after the rest of the scene. Checks the colours of
// overlaps and compares the pass with the same draws in an order set by hand, and counts the parts listed per render
// through the census. With GLED_RNR_TRANSPARENT=0 it expects every draw in place. See test/README.md.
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

// In GledCore's GL renderer library: the renderables and instancing switches, the census and its counts.
namespace gled
{
  void      UseRenderables(Bool_t on);
  void      UseInstancing(Bool_t on);
  void      SetRnrCensus(Bool_t on);
  ULong64_t RnrCensus(const char* glass, const char* what);
}

namespace
{
  struct BlShot
  {
    TString               fName;
    bool                  bRenderables;
    std::function<void()> fSetup;   // Run in the tick before the picture.
    Int_t                 fTransparent; // Parts listed for the transparent pass per render, with the pass on.
    ULong64_t             fListed = 0, fRenders = 0;
  };

  // Pixels with a channel more than 2 levels apart, at most this share, for pictures that must agree.
  const int    bl_tol       = 2;
  const double bl_max_share = 0.0005;

  std::vector<BlShot> bl_shots;
  TString             bl_stem;
  bool                bl_keep = false, bl_pass = true;
  Scene              *bl_scene = 0;
  ZNode              *bl_cam   = 0;
  std::vector<ZNode*> bl_groups;
  int                 bl_failed = 0;

  template<class T> T* bl_lens(const char* name)
  {
    T *x = new T(name);
    g_queen->CheckIn(x);
    return x;
  }

  ZNode* bl_node(ZList* l, const char* name, std::initializer_list<ZGlass*> mods = {})
  {
    ZNode *n = bl_lens<ZNode>(name);
    l->Add(n);
    for (ZGlass *m : mods) n->MakeRnrModList(m);
    return n;
  }

  ZNode* bl_group(const char* name, std::initializer_list<ZGlass*> mods = {})
  {
    ZNode *n = bl_node(bl_scene, name, mods);
    bl_groups.push_back(n);
    return n;
  }

  Sphere* bl_sphere(const char* name, Float_t x, Float_t y, Float_t z, Float_t r, Float_t red, Float_t g, Float_t b,
                    Float_t a = 0.5)
  {
    Sphere *s = bl_lens<Sphere>(name);
    s->SetPos(x, y, z);
    s->SetRadius(r);
    s->SetLOD(40);
    s->SetColor(red, g, b, a);
    return s;
  }

  ZGlBlending* bl_blending(const char* name, ZGlBlending::RnrAlgo_e algo)
  {
    ZGlBlending *b = bl_lens<ZGlBlending>(name);
    b->SetBlendOp(ZRnrModBase::O_On);
    b->SetRnrAlgo(algo);
    return b;
  }

  // Only the groups named are drawn.
  void bl_show(std::initializer_list<ZNode*> shown)
  {
    for (ZNode *g : bl_groups)
    {
      const bool on = std::find(shown.begin(), shown.end(), g) != shown.end();
      GLensWriteHolder wlck(g);
      g->SetRnrElements(on);
    }
  }

  void bl_look(Double_t x, Double_t y, Double_t z, Float_t yaw, Float_t pitch)
  {
    GLensWriteHolder wlck(bl_cam);
    bl_cam->SetPos(x, y, z);
    bl_cam->SetRotByDegrees(yaw, pitch, 0);
  }

  void bl_shot(const char* name, bool renderables, std::function<void()> setup, Int_t blended)
  {
    BlShot s;
    s.fName        = name;
    s.bRenderables = renderables;
    s.fSetup       = setup;
    s.fTransparent = blended;
    bl_shots.push_back(s);
  }

  TString bl_file(const TString& name) { return bl_stem + "_" + name; }

  // Pupil::dump_image writes an 18-byte header and BGR rows.
  bool bl_read(const TString& name, std::vector<UChar_t>& pix)
  {
    FILE *fp = fopen(bl_file(name) + ".tga", "rb");
    if ( ! fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp) - 18;
    fseek(fp, 18, SEEK_SET);
    pix.resize(n > 0 ? n : 0);
    bool ok = n > 0 && (long) fread(&pix[0], 1, n, fp) == n;
    fclose(fp);
    return ok;
  }

  void bl_check(const TString& what, bool ok, const TString& detail)
  {
    printf("rnr_transparent: %-34s %s  %s\n", what.Data(), detail.Data(), ok ? "ok" : "FAILED");
    if ( ! ok) ++bl_failed;
  }

  // The parts listed per render, an exact multiple of the shot's renders. Without the instruments the census counts
  // nothing, which fails once.
  void bl_counts()
  {
    if (RnrCensus("", "renders") == 0)
    {
      printf("rnr_transparent: the census counted nothing; built without the instruments?\n");
      ++bl_failed;
      return;
    }
    for (const BlShot &s : bl_shots)
    {
      const Int_t expect = bl_pass && s.bRenderables ? s.fTransparent : 0;
      const bool  ok     = s.fRenders > 0 && s.fListed == s.fRenders * expect;
      bl_check(s.fName + " listed", ok, GForm("%llu in %llu renders, expected %d a render",
                                              (unsigned long long) s.fListed, (unsigned long long) s.fRenders, expect));
    }
  }

  // The mean colour over the overlap of the near and the far sphere, as RGB, each pixel within 4 of the expected.
  void bl_colour(const TString& shot, const std::vector<size_t>& ov, const int* e)
  {
    std::vector<UChar_t> im;
    if ( ! bl_read(shot, im) || ov.empty() || ov.back() + 2 >= im.size())
    {
      bl_check(shot + " overlap", false, "picture missing");
      return;
    }
    int    n_off = 0;
    double sum[3] = { 0, 0, 0 };
    for (size_t p : ov)
    {
      const int c[3] = { im[p + 2], im[p + 1], im[p] };
      for (int k = 0; k < 3; ++k) sum[k] += c[k];
      if (std::abs(c[0] - e[0]) > 4 || std::abs(c[1] - e[1]) > 4 || std::abs(c[2] - e[2]) > 4) ++n_off;
    }
    const double nn = ov.size();
    bl_check(shot + " overlap", n_off <= 0.01 * nn, GForm("mean %.0f,%.0f,%.0f, expected %d,%d,%d, %d of %d off",
                                                         sum[0] / nn, sum[1] / nn, sum[2] / nn, e[0], e[1], e[2],
                                                         n_off, (int) nn));
  }

  // Pixels with a channel more than bl_tol apart.
  bool bl_diff(const TString& a, const TString& b, size_t& over, size_t& npx)
  {
    std::vector<UChar_t> pa, pb;
    if ( ! bl_read(a, pa) || ! bl_read(b, pb) || pa.size() != pb.size()) return false;
    npx  = pa.size() / 3;
    over = 0;
    for (size_t i = 0; i < npx; ++i)
    {
      int d = 0;
      for (int c = 0; c < 3; ++c) d = std::max(d, std::abs((int) pa[3*i + c] - (int) pb[3*i + c]));
      if (d > bl_tol) ++over;
    }
    return true;
  }

  // Two pictures that must agree, or, with same false, must differ in more than ten times the share allowed.
  void bl_compare(const TString& a, const TString& b, bool same, const char* why)
  {
    size_t over = 0, npx = 1;
    const bool   read  = bl_diff(a, b, over, npx);
    const double share = (double) over / npx;
    const bool   ok    = read && (same ? share <= bl_max_share : share > 10 * bl_max_share);
    bl_check(a + (same ? " == " : " != ") + b, ok, GForm("over %d %zu (%.4f%%): %s", bl_tol, over, 100 * share, why));
  }

  void bl_analyse()
  {
    bl_counts();

    // The overlap of the pair: red in the picture of the near sphere alone, blue in that of the far one.
    std::vector<UChar_t> near, far;
    std::vector<size_t>  ov;
    if (bl_read("pair_near", near) && bl_read("pair_far", far) && near.size() == far.size())
      for (size_t p = 0; p + 2 < near.size(); p += 3)
        if (near[p + 2] > 64 && far[p] > 64) ov.push_back(p);
    bl_check("pair overlap found", ov.size() > 500, GForm("%zu pixels", ov.size()));
    // Alpha 0.5 on black: near over far, far over near, and the near one's depth hiding the far one.
    const int near_over[3] = { 128, 0, 64 }, far_over[3] = { 64, 0, 128 }, hidden[3] = { 128, 0, 0 };
    if (ov.size() > 500)
    {
      bl_colour("pair_sorted",  ov, bl_pass ? near_over : hidden);
      bl_colour("pair_ordered", ov, bl_pass ? far_over : hidden);
      bl_colour("pair_inplace", ov, hidden);
      bl_colour("pair_off",     ov, hidden);
      // The far sphere sorted and first in the tree, the near one in order: in order first, so the far over it. In
      // place the near one is drawn over the far one.
      bl_colour("mix",          ov, bl_pass ? far_over : near_over);
    }

    if (bl_pass)
    {
      bl_compare("depths_sorted", "depths_ref", true, "interleaved branches, back to front");
      bl_compare("depths_sorted", "depths_tree", false, "the tree order differs");
      bl_compare("ties_sorted", "ties_ref", true, "a tie in tree order");
      bl_compare("ties_sorted", "ties_rev", false, "the other order differs");
      bl_compare("parts_sorted", "parts_ref", true, "the parts of a marker by one point, behind the puff");
      bl_compare("board_shared", "board_two", true, "a board on a flat and a smooth path");
      bl_compare("widths_sorted", "widths_inplace", true, "lines of no width of their own");
    }
    printf("rnr_transparent: %s\n", bl_failed ? "FAILED" : "all passed");
  }

  void bl_clean()
  {
    if (bl_keep) return;
    for (const BlShot &s : bl_shots) gSystem->Unlink(bl_file(s.fName) + ".tga");
  }
}

void rnr_transparent_tick()
{
  // As rnr_frame.C: per shot, run its setup and set the switch in one tick; count and dump in the next.
  static int       k = 0, n_warm = 0, n_same = 0, shot = -1;
  static long      warm_size = 0;
  static ULong64_t listed_before = 0, renders_before = 0;
  if (k == 0)
  {
    g_pupil->SetCameraBase(bl_cam);
    g_pupil->EmitCameraHomeRay();
    UseRenderables(false);
    UseInstancing(true);
    SetRnrCensus(true);
    k = 1;
    return;
  }
  if (k == 1)
  {
    long n = 0;
    if (n_warm > 0)
    {
      FileStat_t st;
      if (gSystem->GetPathInfo(bl_stem + "_warm.tga", st) == 0) n = st.fSize;
      gSystem->Unlink(bl_stem + "_warm.tga");
    }
    n_same    = (n > 0 && n == warm_size) ? n_same + 1 : 0;
    warm_size = n;
    if (n_same < 2 && n_warm++ < 30)
    {
      g_pupil->EmitDumpImageRay(bl_stem + "_warm", 1, false, false);
      return;
    }
    printf("rnr_transparent: the pupil's size has settled; taking %zu pictures.\n", bl_shots.size());
    k = 2;
  }
  if (k == 2)
  {
    // The picture of the shot before is written by the render that dumps it: wait for it, at most 30 s.
    static int n_wait = 0;
    if (shot >= 0 && gSystem->AccessPathName(bl_file(bl_shots[shot].fName) + ".tga") && n_wait++ < 30) return;
    n_wait = 0;
    if (shot >= 0)
    {
      BlShot &s = bl_shots[shot];
      s.fListed  = RnrCensus("", "transparent") - listed_before;
      s.fRenders = RnrCensus("", "renders") - renders_before;
    }
    if (++shot >= (int) bl_shots.size())
    {
      bl_analyse();
      bl_clean();
      Gled::CoreTaskFinished("rnr_transparent.C", bl_failed > 0 ? 1 : 0);
      k = 4;
      return;
    }
    BlShot &s = bl_shots[shot];
    if (s.fSetup) s.fSetup();
    UseRenderables(s.bRenderables);
    k = 3;
    return;
  }
  if (k == 3)
  {
    // The renders of the setup are over: count from here.
    listed_before  = RnrCensus("", "transparent");
    renders_before = RnrCensus("", "renders");
    g_pupil->EmitDumpImageRay(bl_file(bl_shots[shot].fName), 1, false, false);
    k = 2;
  }
}

// keep_dir keeps the pictures there.
void rnr_transparent(const char* keep_dir = 0)
{
  ASSERT_MACRO(sun_demos);
  Gled::AddCoreTask("rnr_transparent.C");
  const char *pass = gSystem->Getenv("GLED_RNR_TRANSPARENT");
  bl_pass = ! (pass && (pass[0] == 0 || TString(pass) == "0"));

  bl_scene = new Scene("RnrTransparent");
  g_queen->CheckIn(bl_scene);
  g_queen->Add(bl_scene);
  g_scene = bl_scene;
  // Unlit, back faces culled: a sphere at alpha 0.5 on black is half its colour, and only its front faces show.
  ZGlLightModel *unlit = bl_lens<ZGlLightModel>("Unlit");
  unlit->SetLightModelOp(ZRnrModBase::O_Off);
  unlit->SetFaceCullOp(ZRnrModBase::O_On);
  unlit->SetFaceCullMode(GL_BACK);
  // Blendings that leave the depth writes as they are: the transparent pass draws without them.
  ZGlBlending *pair_blend = bl_blending("Pair blending", ZGlBlending::RA_Sorted);
  ZGlBlending *sorted     = bl_blending("Sorted", ZGlBlending::RA_Sorted);
  ZGlBlending *ordered    = bl_blending("Ordered", ZGlBlending::RA_Ordered);

  // Two overlapping spheres, the near one first in the tree, under one blending whose algorithm each shot sets.
  ZNode  *pair = bl_group("Pair", { unlit, pair_blend });
  Sphere *near = bl_sphere("Near", 10, 0, 0, 1.5, 1, 0, 0);
  Sphere *far  = bl_sphere("Far", 20, 2.5, 0, 3, 0, 0, 1);
  pair->Add(near);
  pair->Add(far);
  auto algo = [=](ZGlBlending::RnrAlgo_e a)
  {
    GLensWriteHolder wlck(pair_blend);
    pair_blend->SetRnrAlgo(a);
  };
  auto self = [](ZNode* n, bool on)
  {
    GLensWriteHolder wlck(n);
    n->SetRnrSelf(on);
  };

  // The same two spheres: the far one sorted and first in the tree, the near one in order.
  ZNode *mix = bl_group("Mix", { unlit });
  bl_node(mix, "Sorted far", { sorted })->Add(far);
  bl_node(mix, "Ordered near", { ordered })->Add(near);

  // Four spheres along the view, two in each of two branches, at interleaved depths; in tree order and by hand.
  Sphere *d10 = bl_sphere("Depth 10", 10, 0, 0, 0.8, 1, 0, 0), *d14 = bl_sphere("Depth 14", 14, 0, 0, 0.8, 0, 0, 1);
  Sphere *d12 = bl_sphere("Depth 12", 12, 0, 0, 0.8, 0, 1, 0), *d16 = bl_sphere("Depth 16", 16, 0, 0, 0.8, 1, 1, 0);
  ZNode *depth_a = bl_lens<ZNode>("Branch A"), *depth_b = bl_lens<ZNode>("Branch B");
  depth_a->Add(d10);
  depth_a->Add(d14);
  depth_b->Add(d12);
  depth_b->Add(d16);
  ZNode *depths_sorted = bl_group("Depths sorted", { unlit, sorted });
  depths_sorted->Add(depth_a);
  depths_sorted->Add(depth_b);
  ZNode *depths_tree = bl_group("Depths in tree order", { unlit, ordered });
  depths_tree->Add(depth_a);
  depths_tree->Add(depth_b);
  ZNode *depths_ref = bl_group("Depths by hand", { unlit, ordered });
  for (Sphere *s : { d16, d14, d12, d10 }) depths_ref->Add(s);

  // Two spheres around one centre, one sort point, in two branches: the tree order decides.
  Sphere *tie_a = bl_sphere("Tie A", 12, 0, 0, 2, 1, 0, 0), *tie_b = bl_sphere("Tie B", 12, 0, 0, 1.2, 0, 1, 0);
  ZNode  *ties_sorted = bl_group("Ties sorted", { unlit, sorted });
  bl_node(ties_sorted, "Tie branch A")->Add(tie_a);
  bl_node(ties_sorted, "Tie branch B")->Add(tie_b);
  ZNode *ties_ref = bl_group("Ties by hand", { unlit, ordered });
  ties_ref->Add(tie_a);
  ties_ref->Add(tie_b);
  ZNode *ties_rev = bl_group("Ties reversed", { unlit, ordered });
  ties_rev->Add(tie_b);
  ties_rev->Add(tie_a);

  // Seen from above, a marker whose wall and ring lie 4 below it, blended by its own state, and a puff 2.5 below it
  // over the ring: by the marker's one point the puff is behind all its parts. By hand, the puff in order first.
  WGlMarker *marker = bl_lens<WGlMarker>("Marker");
  marker->SetPos(100, 0, 4);
  marker->SetRadius(0.6);
  marker->SetRegion(2.5);
  marker->SetRegionBelow(4);
  marker->SetRegionAbove(0.5);
  marker->SetRegionAlpha(0.3);
  marker->SetPulse(0);
  marker->SetLOD(24);
  marker->SetColor(1, 0.7, 0.3);
  Sphere *puff = bl_sphere("Puff", 102.5, 0, 1.5, 1, 0.3, 0.6, 1);
  ZNode  *parts_sorted = bl_group("Parts sorted");
  parts_sorted->Add(marker);
  bl_node(parts_sorted, "Puff sorted", { unlit, sorted })->Add(puff);
  ZNode *parts_ref = bl_group("Parts by hand");
  parts_ref->Add(marker);
  bl_node(parts_ref, "Puff in order", { unlit, ordered })->Add(puff);

  // One board on a flat and a smooth path in one render, whose single quad splits by the shading; and two boards.
  ZGlLightModel *flat = bl_lens<ZGlLightModel>("Flat");
  flat->SetShadeModelOp(ZRnrModBase::O_On);
  flat->SetShadeModel(GL_FLAT);
  ZGlLightModel *smooth = bl_lens<ZGlLightModel>("Smooth");
  smooth->SetShadeModelOp(ZRnrModBase::O_On);
  smooth->SetShadeModel(GL_SMOOTH);
  auto board = [](const char* name)
  {
    Board *b = bl_lens<Board>(name);
    b->SetULen(2);
    b->SetVLen(2);
    b->SetColor(0.3, 0.8, 0.4, 0.5);
    return b;
  };
  Board *shared = board("Board");
  ZNode *board_shared = bl_group("Board shared", { unlit, sorted });
  ZNode *bf = bl_node(board_shared, "Flat path", { flat });
  ZNode *bs = bl_node(board_shared, "Smooth path", { smooth });
  bf->SetPos(198.5, 0, 0);
  bs->SetPos(201.5, 0, 0);
  bf->Add(shared);
  bs->Add(shared);
  ZNode *board_two = bl_group("Two boards", { unlit, sorted });
  ZNode *tf = bl_node(board_two, "Flat path 2", { flat });
  ZNode *ts = bl_node(board_two, "Smooth path 2", { smooth });
  tf->SetPos(198.5, 0, 0);
  ts->SetPos(201.5, 0, 0);
  tf->Add(board("Board 1"));
  ts->Add(board("Board 2"));

  // A stage and chairs, lines of no width of their own, drawn at the blending's width 4, sorted and in place; one
  // colour, so that crossing lines look alike in any order.
  auto wide = [](const char* name, ZGlBlending::RnrAlgo_e a)
  {
    ZGlBlending *b = bl_blending(name, a);
    b->SetAntiAliasOp(ZRnrModBase::O_On);
    b->SetLineSmooth(false);
    b->SetPointSmooth(false);
    b->SetLineWidth(4);
    b->SetDepthMaskOp(ZRnrModBase::O_On);
    return b;
  };
  Amphitheatre *amphi = bl_lens<Amphitheatre>("Amphitheatre");
  amphi->SetPos(300, 0, 0);
  amphi->SetStageSides(9);
  amphi->SetStageSize(1.2);
  amphi->SetChairSize(0.3);
  amphi->SetStageCol(0.9, 0.8, 0.3, 1);
  amphi->SetChairCol(0.9, 0.8, 0.3, 1);
  amphi->CreateChairs(2.5, 0, 0, 120, 7);
  ZNode *widths_sorted  = bl_group("Widths sorted", { unlit, wide("Wide sorted", ZGlBlending::RA_Sorted) });
  ZNode *widths_inplace = bl_group("Widths in place", { unlit, wide("Wide in place", ZGlBlending::RA_InPlace) });
  widths_sorted->Add(amphi);
  widths_inplace->Add(amphi);

  bl_cam = bl_lens<ZNode>("Cam");
  bl_scene->Add(bl_cam);

  auto along_x = []() { bl_look(0, 0, 0, 0, 0); };
  bl_shot("pair_near", true, [=]() { bl_show({ pair }); along_x(); algo(ZGlBlending::RA_InPlace); self(far, false); },
          0);
  bl_shot("pair_far", true, [=]() { self(far, true); self(near, false); }, 0);
  bl_shot("pair_sorted", true, [=]() { self(near, true); algo(ZGlBlending::RA_Sorted); }, 2);
  bl_shot("pair_ordered", true, [=]() { algo(ZGlBlending::RA_Ordered); }, 2);
  bl_shot("pair_inplace", true, [=]() { algo(ZGlBlending::RA_InPlace); }, 0);
  // The old way draws every blended draw in place.
  bl_shot("pair_off", false, [=]() { algo(ZGlBlending::RA_Sorted); }, 0);
  bl_shot("mix", true, [=]() { bl_show({ mix }); }, 2);
  bl_shot("depths_sorted", true, [=]() { bl_show({ depths_sorted }); }, 4);
  bl_shot("depths_tree", true, [=]() { bl_show({ depths_tree }); }, 4);
  bl_shot("depths_ref", true, [=]() { bl_show({ depths_ref }); }, 4);
  bl_shot("ties_sorted", true, [=]() { bl_show({ ties_sorted }); }, 2);
  bl_shot("ties_ref", true, [=]() { bl_show({ ties_ref }); }, 2);
  bl_shot("ties_rev", true, [=]() { bl_show({ ties_rev }); }, 2);
  // The marker's sphere, wall and ring, and the puff.
  bl_shot("parts_sorted", true, [=]() { bl_show({ parts_sorted }); bl_look(100, 0, 12, 0, -90); }, 4);
  bl_shot("parts_ref", true, [=]() { bl_show({ parts_ref }); }, 4);
  bl_shot("board_shared", true, [=]() { bl_show({ board_shared }); bl_look(200, 0, 7, 0, -90); }, 2);
  bl_shot("board_two", true, [=]() { bl_show({ board_two }); }, 2);
  // The stage and seven chairs, as one draw of eight parts.
  bl_shot("widths_sorted", true, [=]() { bl_show({ widths_sorted }); bl_look(300, 0, 7, 0, -90); }, 8);
  bl_shot("widths_inplace", true, [=]() { bl_show({ widths_inplace }); }, 0);

  bl_keep = keep_dir != 0;
  bl_stem = GForm("%s/rnr_transparent_%d", keep_dir ? keep_dir : gSystem->TempDirectory(), gSystem->GetPid());

  eye(true, false); // Without the renders per second, which change from run to run.
  g_pupil->SetClearColor(0, 0, 0);
  g_pupil->SetZFov(60);
  TTimer *t = new TTimer("rnr_transparent_tick()", 1000, kTRUE);
  t->TurnOn();
}
