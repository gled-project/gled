#ifndef GLED_XR_TOOLS_C
#define GLED_XR_TOOLS_C

// Buttons for a headset, on the pupil's overlay, which the panel above the
// left hand shows: ride a node or leave it, start and stop an eventor, the
// tilt, recenter, and what the lasers and grips pick (PupilInfo::XrPick),
// shown on its widget. Y starts and stops the eventor, the left stick's click
// rides, the right stick's click toggles the tilt. See docs/headset.md.
//
// Call after eye(); rider and etor may be 0.

#include "gled_view_globals.C"

gled::Scene* xr_tools(gled::ZNode* rider=0, gled::Eventor* etor=0,
                      gled::PupilInfo* pupil=0)
{
  using namespace gled;

  if (pupil == 0) pupil = g_pupil;
  if (pupil == 0) return 0;

  Scene* ovl = new Scene("XrTools");
  g_queen->CheckIn(ovl);
  g_queen->Add(ovl);

  ZGlLightModel* lm = new ZGlLightModel("LightOff");
  lm->SetLightModelOp(ZRnrModBase::O_Off);
  g_queen->CheckIn(lm);
  ovl->Add(lm);

  ZGlPerspective* pp = new ZGlPerspective("Perspective");
  pp->StandardFixed();
  g_queen->CheckIn(pp);
  ovl->Add(pp);

  WGlFrameStyle* fs = new WGlFrameStyle("Button Style");
  fs->SetHAlign(WGlFrameStyle::HA_Center);
  fs->SetTextFadeW(1);
  fs->SetTileColor(0.3, 0.5, 0.5, 0.6);
  fs->SetBelowMColor(0.5, 0.7, 0.7, 0.8);
  g_queen->CheckIn(fs);
  ovl->Add(fs);

  // A column of buttons from the top left, in the overlay's 10 x 10 units.
  Int_t row = 0;
  auto button = [&](const char* label, ZGlass* alpha, const char* method,
                    ZGlass* beta, Int_t value) -> WGlButton*
  {
    WGlButton* b = new WGlButton(label);
    b->SetPos(0.2, 9.2 - 0.8*row++, 0);
    b->SetDx(2.6);
    b->SetCbackAlpha(alpha);
    b->SetCbackMethodName(method);
    b->SetCbackBeta(beta);
    b->SetCbackValue(value);
    g_queen->CheckIn(b);
    ovl->Add(b);
    return b;
  };

  WGlButton *ride = 0, *start_stop = 0;
  if (rider)
  {
    ride = button("[LS] Ride", pupil, "SetCameraBase", rider, 0);
    button("Leave", pupil, "SetCameraBase", 0, 0);
  }
  if (etor)
  {
    start_stop = button("[Y] Start/Stop", etor, "StartOrStop", 0, 0);
  }
  WGlButton *tilt = button("[RS] Ride/Level", pupil, "ToggleXrTilt", 0, 0);
  button("Recenter", pupil, "XrRecenter", 0, 0);

  // What the lasers and grips pick, shown; a press steps it.
  WGlValuator* pick = new WGlValuator("Pick");
  pick->SetPos(0.2, 9.2 - 0.8*row++, 0);
  pick->SetDx(2.6);
  pick->SetCbackAlpha(pupil);
  pick->SetCbackMemberName("XrPick");
  pick->SetFormat("Pick: %s");
  g_queen->CheckIn(pick);
  ovl->Add(pick);

  pupil->SetOverlay(ovl);
  pupil->SetXrBindY(start_stop);
  pupil->SetXrBindLStick(ride);
  pupil->SetXrBindRStick(tilt);

  return ovl;
}

#endif
