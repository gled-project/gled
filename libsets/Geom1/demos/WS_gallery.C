// A gallery of Weaver Symbols along a corridor, a marker before each.
// In a headset, walking or flying into a marker's region starts its
// symbol's flow, and leaving it stops the flow. Holding A returns to the
// last marker entered, facing along the corridor.
//
// The corridor runs along +y from the default camera at (0, -5, 2); the
// markers are 5 units apart, 1 m at the headset's 0.2 m per unit, their
// spheres below the eyes. Each region is a column standing on the floor,
// 4.6 units across, so the regions cover the corridor with small gaps
// between them; the symbols stand 3.5 units to the sides.
//
// vars: ZQueen* g_queen
// libs: Geom1

#include <glass_defines.h>
#include <gl_defines.h>

#include "sun_demos.C"
#include "eye.C"
#include "xr_tools.C"

using namespace gled;

void WS_gallery()
{
  ASSERT_MACRO(sun_demos);
  Gled::theOne->AssertLibSet("Geom1");

  Scene* gallery = new Scene("Gallery");
  g_queen->CheckIn(gallery);
  g_queen->Add(gallery);
  g_scene = gallery;

  CREATE_ADD_GLASS(floor, Rect, gallery, "Floor", 0);
  floor->SetUV(12, 36);
  floor->SetUStrips(12); floor->SetVStrips(36);
  floor->SetPos(0, 11, 0);

  CREATE_ADD_GLASS(lamp_base, ZNode, gallery, "LampBase", 0);
  lamp_base->SetPos(0, 11, 6);
  CREATE_ADD_GLASS(lamp1, Lamp, lamp_base, "Lamp1", 0);
  lamp1->MoveLF(1, 7);
  lamp1->RotateLF(1, 2, TMath::Pi());
  lamp1->SetDiffuse(1, 0.8, 0.7);
  gallery->GetGlobLamps()->Add(lamp1);
  CREATE_ADD_GLASS(lamp2, Lamp, lamp_base, "Lamp2", 0);
  lamp2->MoveLF(1, -7);
  lamp2->SetDiffuse(0.6, 0.7, 1);
  gallery->GetGlobLamps()->Add(lamp2);

  CREATE_ADD_GLASS(image, ZImage, gallery, "Photon", 0);
  image->SetFile("photon-blurred-white.png");   // White, so each seed shows its own colour.
  image->Load();
  image->SetEnvMode(GL_MODULATE);
  image->SetLoadAdEnlight(true);

  // Each station: a symbol beside the corridor, right and left in turn,
  // drawn in the plane facing it, and a marker over the corridor before it.
  // Lissajou curves: x(t) = ax sin(wx t + dx), and so for y and z.
  // Points along each curve: 24, more for the faster frequencies.
  struct Station { const char* name; Double_t a[9]; Float_t c[3]; Int_t n; };
  const Station st[6] = {
    { "Circle", { 0,   1, 0,   1, 1, 0,   1, 1, TMath::PiOver2() }, { 1.0,  0.75, 0.2  }, 24 },
    { "Eight",  { 0,   1, 0,   1, 1, 0, 0.6, 2, 0 },                { 0.3,  0.8,  1.0  }, 24 },
    { "Knot",   { 0.4, 2, 0,   1, 3, 0,   1, 2, TMath::PiOver2() }, { 0.5,  1.0,  0.4  }, 24 },
    { "Bow",    { 0.4, 3, 0,   1, 2, 0,   1, 3, TMath::PiOver2() }, { 1.0,  0.4,  0.6  }, 24 },
    { "Weave",  { 0.4, 1, 0,   1, 3, 0,   1, 4, TMath::PiOver4() }, { 0.7,  0.5,  1.0  }, 40 },
    { "Wave",   { 0.4, 2, 0,   1, 1, 0,   1, 3, TMath::PiOver2() }, { 0.95, 0.95, 0.9  }, 24 }
  };
  for (int k = 0; k < 6; ++k)
  {
    const Station &s = st[k];
    const Double_t y = -1 + 5*k, side = (k % 2) ? -1 : 1;

    CREATE_ADD_GLASS(seed, WSSeed, gallery, s.name, 0);
    seed->SetPos(3.5*side, y + 1, 2);
    seed->SetTexture(image);
    seed->MakeLissajou(0, TMath::TwoPi(), s.n,
                       s.a[0], s.a[1], s.a[2], s.a[3], s.a[4], s.a[5], s.a[6], s.a[7], s.a[8],
                       0.12);
    seed->SetColor(s.c[0], s.c[1], s.c[2]);
    seed->SetRenormLen(true);
    seed->SetDtexU(0.5);

    // The marker's x along the corridor is the heading that holding A returns to.
    HTransD mframe;
    mframe.SetBaseVec(1, HVectorD(0, 1, 0));
    mframe.SetBaseVec(2, HVectorD(-1, 0, 0));
    mframe.SetBaseVec(3, HVectorD(0, 0, 1));
    mframe.SetBaseVec(4, HVectorD(0, y, 0.9));
    CREATE_ADD_GLASS(marker, WGlMarker, gallery, GForm("Station %d", k + 1), 0);
    marker->SetTrans(mframe);
    marker->SetColor(s.c[0], s.c[1], s.c[2]);
    marker->SetRegion(2.3);
    marker->SetRegionBelow(0.9);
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
}
