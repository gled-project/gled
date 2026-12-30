// A gallery of Weaver Symbols inside a tunnel. The tunnel is a closed WSSeed
// whose texture drifts all the time, above a floor. Along its centre line 24
// Lissajou symbols stand to the right and left in turn, each with a marker
// before it. In a headset, flying into a marker's region starts its symbol's
// flow, and leaving it stops the flow. Holding A returns to the last marker
// entered, facing along the tunnel.
//
// The centre line is the level loop p(t) = (B cos t, A sin t, 0), 56 units
// along y and 42 along x, moved so that p(0) is the default camera at
// (0, -5, 2), heading along +y. The tunnel's points have a negative width, so
// its normals point inwards, and a light model with clockwise front faces
// makes its inside the front. The lamps above the centre line light it from
// inside. The floor is a second WSSeed along the loop, flattened by its node's
// scale, 6 units (1.2 m in a headset) below the centre line. The symbols stand
// 5.5 units to the sides, at the height of the centre line.
//
// WS_gallery_tunnel(tex) takes the tunnel's texture, eg "gluon.png".
//
// vars: ZQueen* g_queen
// libs: Geom1

#include <glass_defines.h>
#include <gl_defines.h>
#include <RnrBase/RnrDriver.h>

#include "sun_demos.C"
#include "eye.C"
#include "xr_tools.C"

#include <algorithm>
#include <cmath>

using namespace gled;

void WS_gallery_tunnel(const char* tex="stars-muted.png")
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");

  // Half-lengths of the loop along y and x, the tunnel's radius and the
  // floor's depth below the centre line, in units.
  const Double_t A = 28, B = 21, R = 9, H = 6;
  const Int_t    n_loop = 64, n_symbols = 24;
  // In a headset the textures step every 11 ms, once per frame at 90 frames per second.
  const UInt_t   anim_ms = RnrEnvFlag("GLED_XR", false) ? 11 : 40;

  auto centre  = [&](Double_t t) { return HVectorD(B*cos(t), A*sin(t), 0); };
  auto heading = [&](Double_t t) { return HVectorD(-B*sin(t), A*cos(t), 0); };

  Scene* gallery = new Scene("Tunnel Gallery");
  g_queen->CheckIn(gallery);
  g_queen->Add(gallery);
  g_scene = gallery;

  CREATE_ADD_GLASS(loop, ZNode, gallery, "Loop", 0);
  loop->SetPos(-B, -5, 2);

  // The default filter takes the nearest texel without mip-maps, so from afar
  // the drifting stars twinkle. SetMinFilter(GL_LINEAR_MIPMAP_LINEAR) would
  // hold them steady.
  CREATE_ADD_GLASS(tunnel_image, ZImage, gallery, "Tunnel Texture", 0);
  tunnel_image->SetFile(tex);
  tunnel_image->Load();
  tunnel_image->SetEnvMode(GL_MODULATE);
  tunnel_image->SetLoadAdEnlight(true);

  // The texture repeats a whole number of times along the closed tube, 16,
  // and 6 times around it, about 9.5 units each way, so the seam where the
  // loop closes does not show.
  CREATE_ADD_GLASS(tunnel, WSSeed, loop, "Tunnel", 0);
  tunnel->SetTexture(tunnel_image);
  tunnel->MakeLissajou(0, TMath::TwoPi(), n_loop,
                       B, 1, TMath::PiOver2(),   A, 1, 0,   0, 0, 0,
                       -R);
  tunnel->SetColor(1, 1, 1);
  tunnel->SetTLevel(6);
  tunnel->SetPLevel(48);
  tunnel->SetTexUScale(16.0 / (n_loop - 1));
  tunnel->SetTexVScale(6);
  tunnel->SetDtexU(-0.05);
  tunnel->SetDtexV(0.01);
  tunnel->SetAnimSleepMS(anim_ms);
  // A negative width turns each ring by half a turn but keeps its winding, so
  // the faces seen from inside are back faces, which the pupil draws as lines.
  // Clockwise front faces make them the front.
  CREATE_ATT_GLASS(inside, ZGlLightModel, tunnel, SetRnrMod, "Inside Faces", 0);
  inside->SetShadeModelOp(ZRnrModBase::O_On);
  inside->SetFrontFace(GL_CW);

  // The floor is a tube along the same loop, wider than the tunnel, its height
  // scaled down to a slab whose top is the floor. Its texture repeats about
  // every 8 units along the loop and 9.5 across, with dots about 1 unit apart.
  CREATE_ADD_GLASS(floor_image, ZImage, gallery, "Floor Texture", 0);
  floor_image->SetFile("floor-dots.png");
  floor_image->Load();
  floor_image->SetEnvMode(GL_MODULATE);
  floor_image->SetLoadAdEnlight(true);

  CREATE_ADD_GLASS(floor, WSSeed, loop, "Floor", 0);
  floor->SetPos(0, 0, -H);
  floor->SetUseScale(true);
  floor->SetScales(1, 1, 0.02);
  floor->SetTexture(floor_image);
  floor->MakeLissajou(0, TMath::TwoPi(), n_loop,
                      B, 1, TMath::PiOver2(),   A, 1, 0,   0, 0, 0,
                      R + 0.5);
  floor->SetColor(1, 1, 1);
  floor->SetTLevel(6);
  floor->SetPLevel(48);
  floor->SetTexUScale(19.0 / (n_loop - 1));
  floor->SetTexVScale(4);

  // Four lamps above the centre line, between the quarters of the loop.
  const Float_t lamp_c[4][3] = { { 1, 0.95, 0.85 }, { 0.85, 0.9, 1 }, { 0.95, 0.9, 1 }, { 0.9, 1, 0.95 } };
  for (int i = 0; i < 4; ++i)
  {
    const HVectorD c = centre(TMath::PiOver4() * (2*i + 1));
    CREATE_ADD_GLASS(lamp, Lamp, loop, GForm("Lamp %d", i + 1), 0);
    lamp->SetPos(c.x, c.y, c.z + 4);
    lamp->SetDiffuse(lamp_c[i][0], lamp_c[i][1], lamp_c[i][2]);
    gallery->GetGlobLamps()->Add(lamp);
  }

  CREATE_ADD_GLASS(image, ZImage, gallery, "Photon", 0);
  image->SetFile("photon-blurred-white.png");   // White, so each symbol shows its own colour.
  image->Load();
  image->SetEnvMode(GL_MODULATE);
  image->SetLoadAdEnlight(true);

  // Lissajou curves x(t) = ax sin(wx t + dx), and so for y and z. Twelve
  // ratios of the frequencies in the facing plane come twice: deep, with x
  // reaching 0.8 to either side, and normal, with 0.4. The phases and the
  // depth's frequencies are chosen so that no curve stops and turns back on
  // itself, where the tube's frame would flip.
  struct Symbol { Int_t wy, wz; Double_t dz; Int_t wx; Double_t dx; };
  const Double_t P = TMath::Pi();
  const Symbol deep[12] = {
    { 1, 2, 3*P/8, 3, P/2 }, { 2, 3, P/2, 1, P/2 }, { 3, 4, 2*P/3, 1, P/2 }, { 1, 3, 3*P/8, 2, P/2 },
    { 3, 5, P/2, 2, P/2 },   { 2, 5, P/2, 3, P/2 }, { 4, 5, P/4, 2, P/2 },   { 1, 4, P/8, 2, 0 },
    { 3, 7, P/2, 2, P/2 },   { 5, 6, P/8, 3, P/2 }, { 1, 5, P/2, 3, 0 },     { 4, 7, 3*P/4, 2, 0 }
  };
  const Symbol normal[12] = {
    { 1, 2, P/2, 4, 0 }, { 2, 3, P/4, 4, 0 }, { 3, 4, 3*P/8, 2, 0 }, { 1, 3, P/6, 4, 0 },
    { 3, 5, P/8, 4, 0 }, { 2, 5, P/8, 4, 0 }, { 4, 5, P/3, 3, 0 },   { 1, 4, P/6, 3, 0 },
    { 3, 7, P/8, 4, 0 }, { 5, 6, P/2, 4, 0 }, { 1, 5, P/8, 4, 0 },   { 4, 7, P/6, 3, 0 }
  };
  for (int k = 0; k < n_symbols; ++k)
  {
    const Symbol &s  = (k < 12) ? deep[k] : normal[k - 12];
    const Double_t ax = (k < 12) ? 0.8 : 0.4;
    const Int_t    n  = 8 * std::max(s.wy, s.wz) + 16;

    // Colours around the hue circle.
    const Float_t h = 6.0f * k / n_symbols, f = h - std::floor(h), q = 1 - 0.75f * f, p = 1 - 0.75f * (1 - f);
    const Float_t rgb[6][3] = { { 1, p, 0.25 }, { q, 1, 0.25 }, { 0.25, 1, p },
                                { 0.25, q, 1 }, { p, 0.25, 1 }, { 1, 0.25, q } };
    const Float_t *c = rgb[(int) h % 6];

    // Upright and facing the centre line: y along it, x across it to the
    // right of the heading.
    const Double_t t    = TMath::TwoPi() * (k + 0.5) / n_symbols;
    const HVectorD d    = heading(t);
    const Double_t side = (k % 2) ? -1 : 1;
    HVectorD out(d.y, -d.x, 0); out.Normalize();
    HTransD frame;
    frame.SetBaseVec(1, out);
    frame.SetBaseVec(2, HVectorD(-out.y, out.x, 0));
    frame.SetBaseVec(3, HVectorD(0, 0, 1));
    frame.SetBaseVec(4, centre(t) + (5.5 * side) * out);

    CREATE_ADD_GLASS(seed, WSSeed, loop, GForm("Lissajou %d:%d %s", s.wy, s.wz, k < 12 ? "deep" : "normal"), 0);
    seed->SetTrans(frame);
    seed->SetTexture(image);
    seed->MakeLissajou(0, TMath::TwoPi(), n,
                       ax, s.wx, s.dx,   1, s.wy, 0,   1, s.wz, s.dz,
                       0.11);
    seed->SetColor(c[0], c[1], c[2]);
    seed->SetRenormLen(true);
    seed->SetDtexU(0.5);
    seed->SetAnimSleepMS(anim_ms);

    // The marker one unit before the symbol, its sphere below the eyes and
    // its region reaching down to the floor. Its x along the tunnel is the
    // heading that holding A returns to.
    const Double_t tm = t - 1 / d.Mag();
    HVectorD mx = heading(tm); mx.Normalize();
    HTransD mframe;
    mframe.SetBaseVec(1, mx);
    mframe.SetBaseVec(2, HVectorD(-mx.y, mx.x, 0));
    mframe.SetBaseVec(3, HVectorD(0, 0, 1));
    mframe.SetBaseVec(4, centre(tm) + HVectorD(0, 0, -1.1));
    CREATE_ADD_GLASS(marker, WGlMarker, loop, GForm("Station %d", k + 1), 0);
    marker->SetTrans(mframe);
    marker->SetColor(c[0], c[1], c[2]);
    marker->SetRegion(2.6);
    marker->SetRegionBelow(H - 1.1);
    marker->SetRegionAbove(3.1);
    marker->SetCbackAlpha(seed);
    marker->SetCbackMethodName("StartAnimation");
    marker->SetLeaveMethodName("StopAnimation");
  }

  eye();
  setup_pupil_up_reference();
  if (g_pupil)
  {
    g_pupil->SetXrPick(PupilInfo::XP_Press);
    xr_tools();
  }

  // The tunnel's texture drifts from the start; its animation runs in its own thread.
  g_gled->AfterSetup(tunnel->S_StartAnimation());
}
