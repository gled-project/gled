// Checks the Cortex, the perceptos and intentios of a headset's hands,
// without a headset: scripted frames of data go in, the impressios and what
// the intentios did through a test effector come out; see test/README.md.
#include <Gled/GledNS.h>
#include <RnrBase/Cortex.h>
#include <Glasses/PupilInfo.h>
#include <Glasses/ZNode.h>
#include <Glasses/ZRlHandleStyle.h>
#include <Glasses/WGlMarker.h>
#include <Glasses/Sphere.h>

#include "sun_demos.C"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace gled;

namespace
{
  int n_failed = 0;

  void check(const char* what, bool ok)
  {
    printf("cortex: %-60s %s\n", what, ok ? "ok" : "FAILED");
    if ( ! ok) ++n_failed;
  }

  // The intentios' places in the Cortex's order, as the Tabula records them.
  enum { Rig = 1, Panel, Laser, HoldL, HoldR, Bind };

  // FLTK's event numbers.
  enum { Push = 1, Release = 2 };

  HTransD at(Double_t x, Double_t y, Double_t z)
  { HTransD t; t.SetBaseVec(4, HVectorD(x, y, z)); return t; }

  // A pose at o whose -z points at p.
  HTransD aim_at(const HVectorD& o, const HVectorD& p)
  {
    HVectorD z(o); z -= p; z.Normalize();
    HVectorD x = HVectorD(0, 1, 0).Cross(z); x.Normalize();
    HVectorD y = z.Cross(x);
    HTransD t;
    t.SetBaseVec(1, x); t.SetBaseVec(2, y); t.SetBaseVec(3, z); t.SetBaseVec(4, o);
    return t;
  }

  // The pupil, as the intentios act through it: it records what they do.
  struct TestFx : public Intentio::Effector
  {
    PupilInfo *fInfo = 0;
    ZNode     *fPick = 0, *fSkipped = 0;   // What a pick finds, and skips as ridden,
    Double_t   fDist = 2.5;                // and how far along the laser it hits.
    bool       bTaken = false;             // Whether the scene's handlers take a laser event.
    bool       bOverlay = false;
    HTransD    fLook;
    int        nSend = 0, nTrans = 0, nPick = 0, nBuzz[2] = { 0, 0 }, nRefuse[2] = { 0, 0 }, nMarkers = 0;
    std::vector<std::string> fEvents;
    std::vector<Marker>      fMarkers;   // What the pupil's scenes have.
    std::set<ID_t>           fTransTo;   // The nodes sent a transform since the headset's step cleared it.

    PupilInfo* Info() override  { return fInfo; }
    bool Spirit() override      { return false; }
    ZGlass* Lens(ID_t id) override { return Gled::theOne->GetSaturn()->DemangleID(id); }
    // A transform sent to a node, and a Sphere's LOD set by a knob, are
    // applied at once through Saturn; the transforms are counted. With
    // bTransLate the transforms are kept and applied by ApplyLate, at the next
    // frame's start, as the lenses lag the sent transforms by about a frame.
    bool bTransLate = false;
    std::vector<std::pair<ID_t, HTransD>> fTransLate;
    void Send(ZMIR& mir) override
    {
      ++nSend;
      static const MID_t set_trans = GledNS::FindClassInfo(ZNode::FID())->FindMethodInfo("SetTrans", false)->fMid;
      static const MID_t set_lod = GledNS::FindClassInfo(Sphere::FID())->FindMethodInfo("SetLOD", false)->fMid;
      if (mir.IsMatching(Sphere::FID(), set_lod)) { g_saturn->PostMIR(&mir); return; }
      if ( ! mir.IsMatching(ZNode::FID(), set_trans)) return;
      ++nTrans;
      fTransTo.insert(mir.fAlphaID);
      if ( ! bTransLate)
      {
        g_saturn->PostMIR(&mir);
        return;
      }
      mir.WriteHeader();   // As Saturn does before it reads the arguments.
      mir.RewindToData();
      std::unique_ptr<HTransD> t(mir.ReadArg<HTransD>(false));
      fTransLate.emplace_back(mir.fAlphaID, *t);
    }
    void ApplyLate()
    {
      for (auto &[id, t] : fTransLate)
        if (ZNode *n = dynamic_cast<ZNode*>(Lens(id))) n->SetTrans(t);
      fTransLate.clear();
    }
    ZNode* Pick(const HTransD&, bool, ZNode** refused, Double_t* dist) override
    { ++nPick; if (refused) *refused = fSkipped; if (dist) *dist = fDist; return fPick; }

    // AskPick answers at once, or nLate frames later, before that frame's
    // Perceive. It delivers only to asks whose handle is still held. With
    // bCheap its answers did not walk the scene, as the eye's queue answers.
    int      nLate = 0, nAsk = 0;
    bool     bCheap = false;
    Long64_t fFrame = 0;                     // The frame being stepped,
    Long64_t fAskFrame = -1;                 // and the one of the last ask.
    struct Late { Long64_t fDue; PickAnswer fAnswer; PickDelivery_t fDeliver; std::weak_ptr<void> fHandle; };
    std::vector<Late> fLate;
    PickHandle AskPick(const HTransD& pose, PickDelivery_t deliver) override
    {
      ++nAsk;
      fAskFrame = fFrame;
      if (nLate == 0 && ! bCheap) return Intentio::Effector::AskPick(pose, deliver);
      PickAnswer a;
      a.bWalked = ! bCheap;
      ZNode *refused = 0;
      if (ZNode *n = Pick(pose, false, &refused, &a.fDist)) { a.fNode = n->GetSaturnID(); a.fName = n->GetName(); }
      else if (refused) a.fRefused = refused->GetSaturnID();
      PickHandle h = std::make_shared<char>(0);
      if (nLate == 0) deliver(a);
      else fLate.push_back({ fFrame + nLate, a, deliver, h });
      return h;
    }
    void Deliver()
    {
      for (auto i = fLate.begin(); i != fLate.end(); )
      {
        if (i->fDue > fFrame) { ++i; continue; }
        if ( ! i->fHandle.expired()) i->fDeliver(i->fAnswer);
        i = fLate.erase(i);
      }
    }
    void Buzz(int h, float, Long64_t) override { ++nBuzz[h]; }
    void Refuse(int h) override { ++nRefuse[h]; }
    const HTransD& Look() override { return fLook; }
    bool Overlay(Int_t box[4], Int_t& win_h) override
    { box[0] = box[1] = 0; box[2] = 400; box[3] = 300; win_h = 600; return bOverlay; }
    void OverlayEvent(int ev, int, int) override { fEvents.push_back(GForm("overlay %d", ev)); }
    bool LaserEvent(int ev, int button, const HTransD&) override
    { fEvents.push_back(GForm("laser %d %d", ev, button)); return bTaken; }
    void Markers(std::vector<Marker>& m) override { m = fMarkers; ++nMarkers; }

    bool Saw(const char* e) const
    { for (auto &s : fEvents) if (s == e) return true; return false; }
  };

  // The headset: the head and two hands, in metres, y up, facing -z.
  struct Headset
  {
    Cortex   fCx;
    TestFx   fFx;
    Long64_t fFrame = 0, fTime = 1000000000;
    bool     bFocused = true;
    HTransD  fHead = at(0, 1.6, 0);
    HTransD  fGrip[2] = { at(-0.2, 1.2, -0.3), at(0.2, 1.2, -0.3) };
    HTransD  fAim[2]  = { at(-0.2, 1.2, -0.3), at(0.2, 1.2, -0.3) };
    Float_t  fTrigger[2] = { 0, 0 }, fSqueeze[2] = { 0, 0 };
    UInt_t   fButtons[2] = { 0, 0 };
    std::shared_ptr<Impressio> fImp;
    // Frames with a transform sent, and how often the holds disagreed with the effector or the node.
    int      nSentFrames = 0, nSentWrong = 0;

    Headset() { fCx.SetEffector(&fFx); }

    // One frame of 1/90 s, or n of them; returns the last impressio.
    const Impressio& Step(int n=1)
    {
      for (int i = 0; i < n; ++i)
      {
        fImp = std::make_shared<Impressio>();
        Impressio &imp = *fImp;
        imp.fFrame   = fFrame++;
        imp.bFocused = bFocused;
        for (int h = 0; h < 2 && bFocused; ++h)
        {
          Datum &d = imp.fData[h];
          d.fTime   = fTime;
          d.fSensor = h;
          d.SetPose(0, fGrip[h], true);
          d.SetPose(1, fAim[h], true);
          d.fButtons = fButtons[h];
          d.fAxis[2] = fTrigger[h];
          d.fAxis[3] = fSqueeze[h];
        }
        imp.fData[Datum::S_Head].SetPose(0, fHead, true);
        fFx.fFrame = imp.fFrame;
        fFx.ApplyLate();
        fFx.Deliver();
        fCx.Perceive(imp);
        fFx.fTransTo.clear();
        fCx.Intend(imp, 1 / 90.0);
        // Each hold says whether it sent its node a transform in this frame, and gives the transform as it set it.
        // The nodes the holds flag must be the nodes sent a transform.
        std::set<ID_t> flagged;
        for (const Impressio::Hand &h : imp.fHand)
        {
          if (h.bHeldSent) flagged.insert(h.fHeld);
          if (ZNode *n = h.fHeld && ! fFx.bTransLate ? dynamic_cast<ZNode*>(fFx.Lens(h.fHeld)) : 0)
            if ( ! std::equal(h.fHeldLocal.Array(), h.fHeldLocal.Array() + 16, n->RefTrans().Array())) ++nSentWrong;
        }
        if (flagged != fFx.fTransTo) ++nSentWrong;
        nSentFrames += ! flagged.empty();
        fCx.AfterHandOver();   // As PupilXr does after handing the frame over.
        fTime += 1000000000 / 90;
      }
      return *fImp;
    }
    const Impressio::Hand& H(int h) const { return fImp->fHand[h]; }
    // The frame's page of the Cortex's Tabula.
    const Possessio& Pos(int h, Impressio::Part_e p) const { return fImp->fHand[h].fPossessio[p]; }
    int Holder(int h, Impressio::Part_e p) const { return Pos(h, p).fHolder; }
    int Standing(int h, Impressio::Kind_e k) const { return fImp->fHand[h].fStanding[k]; }
  };
}

void cortex()
{
  ASSERT_MACRO(sun_demos);

  // A scene with a node to take, listed in a pupil.
  ZNode *scene = new ZNode("Scene");
  g_queen->CheckIn(scene);
  g_queen->Add(scene);
  ZNode *node = new ZNode("Node");
  g_queen->CheckIn(node);
  scene->Add(node);
  ZNode *other = new ZNode("Other");
  g_queen->CheckIn(other);
  scene->Add(other);
  PupilInfo *pupil = new PupilInfo("Pupil");
  g_queen->CheckIn(pupil);
  pupil->Add(scene);
  const ID_t id = node->GetSaturnID();

  Headset hs;
  TestFx &fx = hs.fFx;
  fx.fInfo = pupil;
  const int L = 0, R = 1;

  // Idle: nothing claimed, the lasers at full length.
  hs.Step(3);
  check("idle: nothing possessed", ! hs.Holder(L, Impressio::P_Squeeze) && ! hs.Holder(R, Impressio::P_Trigger) &&
                           ! hs.Holder(R, Impressio::P_Aim));
  check("idle: free lasers 30 m long", hs.H(R).fLaserLen == 30 && hs.fImp->fTime > 0);
  check("attention: buttons normal, hover suppressed without XrPick at hover",
        hs.Standing(R, Impressio::K_Trigger) == Impressio::S_Normal &&
        hs.Standing(L, Impressio::K_Hover) == Impressio::S_Suppressed &&
        hs.Standing(L, Impressio::K_Panel) == Impressio::S_Normal &&
        hs.Standing(R, Impressio::K_Panel) == Impressio::S_None);

  // A grip closing next to a node takes it; the rig does not carry with it.
  fx.fPick = node;
  hs.fSqueeze[R] = 1;
  hs.Step();
  check("grip: the right hold takes the node", hs.H(R).fHeld == id && ! hs.H(R).bLaser);
  check("grip: the hold possesses the squeeze, trigger and aim",
        hs.Holder(R, Impressio::P_Squeeze) == HoldR && hs.Holder(R, Impressio::P_Trigger) == HoldR &&
        hs.Holder(R, Impressio::P_Aim) == HoldR);
  check("grip: the hold is moving", hs.H(R).fState == ZRlHandleStyle::S_Move);
  const int      sent = fx.nSend;
  const Long64_t took = hs.fFrame - 1;
  hs.fGrip[R] = at(0.3, 1.2, -0.3);
  hs.Step(3);
  check("grip: the node follows the hand, a MIR per frame", fx.nSend == sent + 3 && hs.H(R).fHeld == id);
  check("grip: the possession lasts from the take", hs.Pos(R, Impressio::P_Squeeze).fSince == took &&
                                                    hs.Pos(R, Impressio::P_Aim).fSince == took);
  check("grip: the readout has the node's position", hs.H(R).fValue[0] != 0 || hs.H(R).fValue[1] != 0);

  // The readout goes beside the held point, on its side toward the head's
  // line of sight, and changes side past 5 degrees; with both hands holding,
  // outward.
  auto side = [&](int h, int x, int y) { return hs.H(h).fReadoutSide[0] == x && hs.H(h).fReadoutSide[1] == y; };
  check("readout: the point right of and below the line of sight, it goes up and left",
        side(R, -1, 1) && hs.H(R).fHeldAt.Distance(HVectorD(0.3, 1.2, -0.3)) < 1e-9);
  hs.fGrip[R] = at(-0.02, 1.2, -0.3);
  hs.Step();
  check("readout: the point 4 degrees across the line, it stays", side(R, -1, 1));
  hs.fGrip[R] = at(-0.1, 1.2, -0.3);
  hs.Step();
  check("readout: further across, it goes right", side(R, 1, 1));
  hs.fGrip[R] = at(0.3, 1.2, -0.3);
  hs.Step();
  check("readout: back right of the line, it goes left", side(R, -1, 1));
  fx.fPick = other;
  hs.fSqueeze[L] = 1;
  hs.Step(2);
  check("readout: both hands hold, each goes outward",
        hs.H(L).fHeld == other->GetSaturnID() && side(L, -1, 1) && side(R, 1, 1));
  hs.fSqueeze[L] = 0;
  hs.Step(2);
  fx.fPick = node;

  // The trigger pressed too adjusts; with both up the hold lets go.
  hs.fTrigger[R] = 1;
  hs.Step();
  check("adjust: the trigger is the hold's, the scene gets nothing",
        hs.H(R).fState == ZRlHandleStyle::S_Adjust && hs.Holder(R, Impressio::P_Trigger) == HoldR &&
        fx.fEvents.empty());
  check("adjust: no transform sent", ! hs.H(R).bHeldSent);
  hs.fTrigger[R] = 0; hs.fSqueeze[R] = 0;
  hs.Step();
  check("let go: given back, still the hold's in this frame",
        hs.H(R).fHeld == 0 && hs.Holder(R, Impressio::P_Squeeze) == HoldR && hs.Pos(R, Impressio::P_Squeeze).bGiven &&
        hs.Holder(R, Impressio::P_Trigger) == HoldR && hs.Pos(R, Impressio::P_Trigger).bGiven);
  check("let go: no release to the scene", fx.fEvents.empty());
  hs.Step();
  check("let go: free from the next frame", ! hs.Holder(R, Impressio::P_Squeeze) &&
        ! hs.Holder(R, Impressio::P_Trigger) && ! hs.Holder(R, Impressio::P_Aim));

  // Adjusting works the numeric members that XrKnobs names and the node can
  // set: here a Sphere's LOD, an integer from 1 to 100.
  {
    Sphere *ball = new Sphere("Ball");
    g_queen->CheckIn(ball);
    scene->Add(ball);
    ball->SetLOD(90);
    pupil->SetXrKnobs("LOD Nothing");
    fx.fPick = ball;
    hs.fSqueeze[R] = 1;
    hs.Step();
    check("knobs: the member's name and value at the take, none for a member it lacks",
          hs.H(R).fHeld == ball->GetSaturnID() && hs.H(R).fName[0] == "LOD" && hs.H(R).fValue[3] == 90 &&
          hs.H(R).fName[1].IsNull());
    hs.fTrigger[R] = 1;
    hs.Step();
    bool whole = true;
    for (int n = 1; n <= 30; ++n)
    {
      hs.fAim[R] = at(0.2, 1.2 + 0.02 * n, -0.3);
      hs.Step();
      whole = whole && hs.H(R).fValue[3] == std::round(hs.H(R).fValue[3]);
    }
    check("knobs: raising the hand raises LOD in whole steps, up to its range's 100",
          whole && hs.H(R).fValue[3] == 100 && ball->GetLOD() == 100);
    // The dial turns round within a few frames; a value run past the range's
    // top would keep LOD at 100 for many more.
    for (int n = 1; n <= 6; ++n)
    {
      hs.fAim[R] = at(0.2, 1.8 - 0.02 * n, -0.3);
      hs.Step();
    }
    check("knobs: lowering the hand after the top lowers LOD at once",
          hs.H(R).fValue[3] < 100 && ball->GetLOD() == hs.H(R).fValue[3]);
    hs.fTrigger[R] = 0; hs.fSqueeze[R] = 0;
    hs.Step(2);
    hs.fAim[R] = at(0.2, 1.2, -0.3);
    pupil->SetXrKnobs("");
    fx.fPick = node;
  }

  // A node held on one laser stays at it while the other hand's grip moves
  // the node's parent.
  {
    ZNode *kid = new ZNode("Kid");
    g_queen->CheckIn(kid);
    other->Add(kid);
    fx.fPick = kid;
    hs.fTrigger[R] = 1;
    hs.Step();
    fx.fPick = other;
    hs.fSqueeze[L] = 1;
    hs.Step();
    const bool both = hs.H(R).fHeld == kid->GetSaturnID() && hs.H(L).fHeld == other->GetSaturnID();
    std::unique_ptr<HTransD> kid0(pupil->ToPupilFrame(kid)), other0(pupil->ToPupilFrame(other));
    for (int n = 1; n <= 10; ++n)
    {
      hs.fGrip[L] = at(-0.2 + 0.01 * n, 1.2 + 0.005 * n, -0.3);
      hs.Step();
    }
    std::unique_ptr<HTransD> kid1(pupil->ToPupilFrame(kid)), other1(pupil->ToPupilFrame(other));
    check("two hands: the grip moves the parent, the node stays on the other laser",
          both && other1->GetPos().Distance(other0->GetPos()) > 1e-3 &&
          kid1->GetPos().Distance(kid0->GetPos()) < 1e-6);
    hs.fTrigger[R] = 0;
    hs.fSqueeze[L] = 0;
    hs.Step(2);
    hs.fGrip[L] = at(-0.2, 1.2, -0.3);
    fx.fPick = node;
  }

  // The same with the lenses a frame behind the sent transforms, as Saturn has
  // them: once a frame's transforms are in, the node has not moved in the
  // world. The parent in either hand, so that the node's hold acts before the
  // parent's or after it.
  {
    ZNode *kid = new ZNode("Kid2");
    g_queen->CheckIn(kid);
    other->Add(kid);
    for (int c = 0; c < 2; ++c)
    {
      const int pa = 1 - c;
      const HTransD grip = hs.fGrip[pa];
      fx.bTransLate = true;
      fx.fPick = kid;
      hs.fTrigger[c] = 1;
      hs.Step();
      fx.fPick = other;
      hs.fSqueeze[pa] = 1;
      hs.Step();
      fx.ApplyLate();
      const bool both = hs.H(c).fHeld == kid->GetSaturnID() && hs.H(pa).fHeld == other->GetSaturnID();
      std::unique_ptr<HTransD> kid0(pupil->ToPupilFrame(kid)), other0(pupil->ToPupilFrame(other));
      Double_t off = 0;
      for (int n = 1; n <= 10; ++n)
      {
        hs.fGrip[pa] = at(grip.CM(0, 3) + 0.01 * n, grip.CM(1, 3) + 0.005 * n, grip.CM(2, 3));
        hs.Step();
        fx.ApplyLate();
        std::unique_ptr<HTransD> kid1(pupil->ToPupilFrame(kid));
        off = std::max(off, kid1->GetPos().Distance(kid0->GetPos()));
      }
      std::unique_ptr<HTransD> other1(pupil->ToPupilFrame(other));
      check(c == R ? "two hands, lenses a frame late: the left grip moves the parent, the right laser's node stays"
                   : "two hands, lenses a frame late: the right grip moves the parent, the left laser's node stays",
            both && other1->GetPos().Distance(other0->GetPos()) > 1e-3 && off < 1e-9);
      hs.fTrigger[c] = 0;
      hs.fSqueeze[pa] = 0;
      hs.Step(2);
      fx.ApplyLate();
      fx.bTransLate = false;
      hs.fGrip[pa] = grip;
    }
    fx.fPick = node;
  }

  // A grip with nothing to take carries the scene.
  fx.fPick = 0;
  hs.fSqueeze[L] = 1;
  hs.Step();
  check("carry: the rig takes a grip that took nothing",
        hs.H(L).fHeld == 0 && hs.Holder(L, Impressio::P_Squeeze) == Rig);

  // A laser take on that hand leaves the grip to the rig until it opens;
  // then the hold takes it, and closing it again adjusts.
  fx.fPick = node;
  hs.fTrigger[L] = 1;
  hs.Step();
  check("carry, laser take: the grip stays the rig's",
        hs.H(L).fHeld == id && hs.H(L).bLaser && hs.H(L).fState == ZRlHandleStyle::S_Move &&
        hs.Holder(L, Impressio::P_Squeeze) == Rig && hs.Holder(L, Impressio::P_Trigger) == HoldL);
  hs.fSqueeze[L] = 0;
  hs.Step(2);
  check("carry, laser take: opened, the grip is the hold's", hs.Holder(L, Impressio::P_Squeeze) == HoldL);
  hs.fSqueeze[L] = 1;
  hs.Step();
  check("carry, laser take: closing it adjusts", hs.H(L).fState == ZRlHandleStyle::S_Adjust);
  hs.fSqueeze[L] = 0; hs.fTrigger[L] = 0;
  hs.Step(2);
  fx.fPick = 0;

  // The right trigger goes to the scene's handlers first.
  fx.bTaken = true;
  fx.fPick  = node;
  hs.fTrigger[R] = 1;
  hs.Step();
  check("scene: a handler takes the press, no hold",
        fx.Saw("laser 1 1") && hs.Holder(R, Impressio::P_Trigger) == Laser && hs.H(R).fHeld == 0);
  hs.fTrigger[R] = 0;
  hs.Step();
  check("scene: the release follows", fx.Saw("laser 2 1"));

  // When no handler takes it, the laser takes the node; no release then.
  fx.fEvents.clear();
  fx.bTaken = false;
  hs.fTrigger[R] = 1;
  hs.Step();
  check("laser: the hold takes what the scene left",
        fx.Saw("laser 1 1") && hs.H(R).fHeld == id && hs.H(R).bLaser &&
        hs.Holder(R, Impressio::P_Trigger) == HoldR);
  hs.Step(2);
  check("laser: held, the laser is the hold's", hs.H(R).fLaserLen != 30 && hs.Holder(R, Impressio::P_Aim) == HoldR);

  // B while holding toggles carrying, and is not shot into the scene.
  hs.fButtons[R] = Datum::B_Upper;
  hs.Step(2);
  hs.fButtons[R] = 0;
  hs.Step();
  check("B on a hold: carrying", hs.H(R).fState == ZRlHandleStyle::S_CarryMove &&
                                 hs.Holder(R, Impressio::P_Upper) == HoldR && ! fx.Saw("laser 1 3"));
  // A long B puts it back as taken.
  const int sent_b = fx.nSend, buzz_b = fx.nBuzz[R];
  hs.fGrip[R] = at(0.1, 1.3, -0.4);
  hs.fAim[R]  = at(0.1, 1.3, -0.4);
  hs.Step(3);
  hs.fButtons[R] = Datum::B_Upper;
  hs.Step(60);
  check("long B: back as taken, felt", fx.nSend > sent_b + 3 && fx.nBuzz[R] > buzz_b && hs.H(R).bBack);
  hs.fButtons[R] = 0;
  hs.fTrigger[R] = 0;
  hs.Step();
  check("laser: the release lets go, and is not the scene's", hs.H(R).fHeld == 0 && ! fx.Saw("laser 2 1"));

  // When nothing is taken either, the release goes to the scene.
  fx.fEvents.clear();
  fx.fPick = 0;
  hs.fTrigger[R] = 1;
  hs.Step();
  hs.fTrigger[R] = 0;
  hs.Step();
  check("nothing taken: the scene gets the release", fx.Saw("laser 1 1") && fx.Saw("laser 2 1"));

  // B with nothing held shoots, as mouse button 3.
  hs.fButtons[R] = Datum::B_Upper;
  hs.Step();
  check("B: to the scene", fx.Saw("laser 1 3") && hs.Holder(R, Impressio::P_Upper) == Laser);
  hs.fButtons[R] = 0;
  hs.Step();
  check("B: released in the scene", fx.Saw("laser 2 3"));

  // Y with nothing held goes to its binding.
  hs.fButtons[L] = Datum::B_Upper;
  hs.Step();
  check("Y: the binding's", hs.Holder(L, Impressio::P_Upper) == Bind);
  hs.fButtons[L] = 0;
  hs.Step();

  // A node one hand holds, the other is refused, with pulses.
  fx.fPick = node;
  hs.fTrigger[L] = 1;
  hs.Step();
  check("left laser: takes", hs.H(L).fHeld == id && hs.H(L).bLaser);
  hs.fTrigger[R] = 1;
  hs.Step();
  check("right laser: refused, the other hand holds it", hs.H(R).fHeld == 0 && fx.nRefuse[R] == 1);
  hs.fTrigger[L] = hs.fTrigger[R] = 0;
  hs.Step();

  // A node the headset rides is refused too.
  fx.fPick = 0; fx.fSkipped = node;
  hs.fSqueeze[R] = 1;
  hs.Step();
  check("ridden: the grip is refused", hs.H(R).fHeld == 0 && fx.nRefuse[R] == 2);
  hs.fSqueeze[R] = 0;
  fx.fSkipped = 0;
  hs.Step();

  // The panel above the left hand; the right laser on it works the overlay.
  fx.fEvents.clear();
  fx.bOverlay = true;
  const HVectorD c(-0.2, 1.2 + 0.08 + 0.075, -0.3);
  hs.fAim[R] = aim_at(HVectorD(0.2, 1.2, 0), c);
  hs.Step();
  check("panel: shown, the right laser on it", hs.fImp->bPanel && hs.Holder(R, Impressio::P_Aim) == Panel &&
                                               hs.H(R).fLaserLen < 1);
  hs.fTrigger[R] = 1;
  hs.Step();
  check("panel: the press is the overlay's", fx.Saw("overlay 1") && ! fx.Saw("laser 1 1") &&
                                             hs.Holder(R, Impressio::P_Trigger) == Panel);
  hs.fTrigger[R] = 0;
  hs.Step();
  check("panel: and the release", fx.Saw("overlay 2"));
  hs.fButtons[L] = Datum::B_Lower;
  hs.Step();
  hs.fButtons[L] = 0;
  hs.Step();
  check("panel: X hides it", ! hs.fImp->bPanel);
  check("attention: hidden, the panel is not perceived",
        hs.Standing(L, Impressio::K_Panel) == Impressio::S_Suppressed && ! hs.fImp->bPanelPlaced);
  hs.fAim[R] = at(0.2, 1.2, -0.3);

  // Hovering: a free laser names what it points at.
  pupil->SetXrPick(PupilInfo::XP_Hover);
  fx.fPick = node;
  hs.Step(5);   // Each hand's slot comes within 4 frames, its answer in the frame after.
  check("hover: both free lasers", hs.H(L).fHover == id && hs.H(R).fHover == id);
  check("hover: the lasers end at the hit", hs.H(L).fLaserLen == fx.fDist && hs.H(R).fLaserLen == fx.fDist);
  check("hover: the node's name", hs.H(L).fHoverName == node->GetName() && hs.H(R).fHoverName == node->GetName());
  hs.fSqueeze[R] = 1;
  hs.Step(2);
  check("attention: a hold suppresses its laser's hover",
        hs.Standing(R, Impressio::K_Hover) == Impressio::S_Suppressed &&
        hs.Standing(L, Impressio::K_Hover) == Impressio::S_Normal && hs.H(R).fHover == 0);
  check("hover: the held laser is the hold's stub, the other ends at the hit",
        hs.H(R).fLaserLen == 0.1 && hs.H(L).fLaserLen == fx.fDist);
  hs.fSqueeze[R] = 0;
  hs.Step(2);
  hs.Step(4);
  check("attention: let go, it hovers again",
        hs.Standing(R, Impressio::K_Hover) == Impressio::S_Normal && hs.H(R).fHover == id);
  // The hover pick runs after the frame is handed over: the frame that asked
  // still shows the old hover, and the next one shows what the pick found.
  fx.fPick = 0;
  {
    const int picks = fx.nPick;
    int n = 0;
    while (fx.nPick == picks && n < 40) { hs.Step(); ++n; }
    const int h = (hs.fFrame - 1) % 4 == 0 ? L : R;
    const bool asked_old = hs.H(h).fHover == id;
    hs.Step();
    check("hover: picked after the hand-over, shown the next frame",
          fx.nPick == picks + 1 && asked_old && hs.H(h).fHover == 0);
  }
  hs.Step(40);
  check("hover: nothing hit, re-picked within 40 frames, the lasers are 30 m long and unnamed",
        hs.H(L).fHover == 0 && hs.H(R).fHover == 0 && hs.H(L).fLaserLen == 30 && hs.H(R).fLaserLen == 30 &&
        hs.H(L).fHoverName.IsNull() && hs.H(R).fHoverName.IsNull());
  // Answers that come frames after the ask: shown from the frame they come
  // in, unless the hover has let go of the ask.
  {
    const ID_t other_id = other->GetSaturnID();
    // Steps, moving the right laser a centimetre or more between its slots,
    // until the right hover asks; true when it did within 40 frames.
    auto ask_right = [&]() {
      const int asks = fx.nAsk;
      for (int n = 0; n < 40; ++n)
      {
        hs.fAim[R] = at(0.2 + 0.01 * (hs.fFrame % 7), 1.2, -0.3);
        hs.Step();
        if (fx.nAsk > asks && fx.fAskFrame % 4 == 2) return true;
      }
      return false;
    };
    fx.nLate = 1;
    fx.fPick = node;
    bool asked = ask_right();
    const bool before = hs.H(R).fHover == 0;
    hs.Step();
    check("hover, answered before the next Perceive: shown in that frame",
          asked && before && hs.H(R).fHover == id);

    fx.nLate = 2;
    fx.fPick = 0;
    asked = ask_right();
    hs.Step();
    const bool kept = hs.H(R).fHover == id;
    hs.Step();
    check("hover, answered a frame later: the old hover until it comes", asked && kept && hs.H(R).fHover == 0);

    // The second ask comes 4 frames after the first, before its answer.
    fx.nLate = 6;
    fx.fPick = node;
    asked = ask_right();
    fx.fPick = other;
    asked = ask_right() && asked;
    bool shown = false;
    for (int n = 0; n < 6; ++n) { hs.Step(); shown |= hs.H(R).fHover == id; }
    check("hover: the answer to an ask replaced by a newer one is not shown",
          asked && ! shown && hs.H(R).fHover == other_id);

    // A grip takes the node a frame after the ask, and its hold suppresses the
    // hover. The answer comes while it is suppressed, or after it resumes.
    fx.nLate = 2;
    fx.fPick = node;
    asked = ask_right();
    hs.fSqueeze[R] = 1;
    hs.Step();
    const bool took = hs.H(R).fHeld == id;
    hs.Step();   // The answer comes; the frame's standings show the suppression.
    const bool held = took && hs.Standing(R, Impressio::K_Hover) == Impressio::S_Suppressed;
    fx.fPick = 0;
    hs.fSqueeze[R] = 0;
    shown = false;
    for (int n = 0; n < 4; ++n) { hs.Step(); shown |= hs.H(R).fHover == id; }
    check("hover: an answer that came while a hold had the laser is not shown",
          asked && held && hs.Standing(R, Impressio::K_Hover) == Impressio::S_Normal && ! shown);

    // Taken and let go at once: the hover resumes 3 frames after the ask, and
    // the answer is due in the next frame, before the hover asks again.
    fx.nLate = 4;
    fx.fPick = node;
    asked = ask_right();
    hs.fSqueeze[R] = 1;
    hs.Step();
    hs.fSqueeze[R] = 0;
    hs.Step();
    fx.fPick = 0;
    shown = false;
    for (int n = 0; n < 8; ++n) { hs.Step(); shown |= hs.H(R).fHover == id; }
    check("hover: an answer due after a hold had the laser is not shown",
          asked && hs.Standing(R, Impressio::K_Hover) == Impressio::S_Normal && ! shown);

    fx.nLate = 2;
    fx.fPick = node;
    asked = ask_right();
    hs.bFocused = false;
    hs.Step();
    hs.bFocused = true;
    fx.fPick = 0;
    shown = false;
    for (int n = 0; n < 4; ++n) { hs.Step(); shown |= hs.H(R).fHover == id; }
    check("hover: an answer due after focus was lost is not shown", asked && ! shown);

    fx.nLate = 0;
    hs.fAim[R] = at(0.2, 1.2, -0.3);
  }

  // Cheap answers, as from the eye's queue: a moving laser asks in every
  // frame, a still one after 8 frames, and an answer still to come is waited
  // for. Moving lasers get their first cheap answers within 5 frames, after
  // asks in their slots.
  {
    auto move = [&](int n) { hs.fAim[L] = at(-0.2 + 0.01 * n, 1.2, -0.3); hs.fAim[R] = at(0.2 + 0.01 * n, 1.2, -0.3); };
    fx.bCheap = true;
    fx.nLate = 1;
    fx.fPick = node;
    for (int n = -6; n < 0; ++n) { move(n); hs.Step(); }
    int asks = fx.nAsk;
    for (int n = 1; n <= 8; ++n) { move(n); hs.Step(); }
    check("hover, cheap answers: moving lasers ask in every frame", fx.nAsk - asks == 16);
    asks = fx.nAsk;
    hs.Step(16);
    check("hover, cheap answers: still lasers ask again after 8 frames", fx.nAsk - asks == 4);
    fx.nLate = 2;
    asks = fx.nAsk;
    for (int n = 9; n <= 20; ++n) { move(n); hs.Step(); }
    check("hover, answers 2 frames late: a moving laser asks again once its answer came", fx.nAsk - asks == 12);
    fx.nLate = 1;
    hs.fAim[L] = at(-0.2, 1.2, -0.3);
    hs.fAim[R] = at(0.2, 1.2, -0.3);
    hs.Step(3);

    // A trigger take takes what the hover shows when the hover stands for the
    // laser's aim, without a pick of its own.
    fx.fPick = other;
    int picks = fx.nPick;
    asks = fx.nAsk;
    hs.fTrigger[R] = 1;
    hs.Step();
    check("take: the trigger takes the node the hover shows, without a pick",
          hs.H(R).fHeld == id && fx.nPick - picks == fx.nAsk - asks);
    hs.fTrigger[R] = 0;
    hs.Step(2);

    // The laser moved and the hover's answer for it is still to come: the
    // trigger picks.
    fx.fPick = node;
    fx.nLate = 3;
    hs.fAim[R] = at(0.25, 1.2, -0.3);
    hs.Step();
    fx.fPick = other;
    picks = fx.nPick;
    asks = fx.nAsk;
    hs.fTrigger[R] = 1;
    hs.Step();
    check("take: with the hover's answer for a moved laser to come, the trigger picks",
          hs.H(R).fHeld == other->GetSaturnID() && fx.nPick - picks == fx.nAsk - asks + 1);
    hs.fTrigger[R] = 0;
    hs.Step(5);

    // What the hover skipped as ridden is refused without a pick.
    fx.nLate = 1;
    fx.fPick = 0;
    fx.fSkipped = node;
    hs.fAim[R] = at(0.2, 1.2, -0.3);
    hs.Step(3);
    picks = fx.nPick;
    asks = fx.nAsk;
    const int refusals = fx.nRefuse[R];
    hs.fTrigger[R] = 1;
    hs.Step();
    check("take: the trigger refuses what the hover skipped as ridden, without a pick",
          hs.H(R).fHeld == 0 && fx.nRefuse[R] == refusals + 1 && fx.nPick - picks == fx.nAsk - asks);
    hs.fTrigger[R] = 0;
    hs.Step(2);
    fx.fSkipped = 0;
    fx.bCheap = false;
    fx.nLate = 0;
  }
  fx.fPick = node;
  pupil->SetXrPick(PupilInfo::XP_Press);

  // A suppressed percepto reports nothing, and gives no false press when it
  // runs again while its button is still down.
  Percepto *upper = hs.fCx.Find(Impressio::K_Upper, R);
  upper->SetBase(Impressio::S_Suppressed);
  fx.fEvents.clear();
  hs.fButtons[R] = Datum::B_Upper;
  hs.Step(2);
  check("suppressed: B is not perceived", ! hs.H(R).fUpper.bDown && fx.fEvents.empty() &&
        hs.Standing(R, Impressio::K_Upper) == Impressio::S_Suppressed);
  upper->SetBase(Impressio::S_Normal);
  hs.Step();
  check("resumed: B still down is no new press", ! hs.H(R).fUpper.bDown && ! hs.H(R).fUpper.bLong);
  hs.fButtons[R] = 0;
  hs.Step();
  check("resumed: its release is no short press", hs.H(R).fUpper.bUp && ! hs.H(R).fUpper.bShort &&
        fx.fEvents.empty());

  // A marker 1 m ahead of the head, its z up: a column of radius 0.3 m,
  // reaching 1 m below and above it. Walking in pushes it once, walking out
  // calls its leave method.
  WGlMarker *marker = new WGlMarker("Marker");
  marker->SetCbackAlpha(node);
  marker->SetCbackMethodName("SetName");
  marker->SetLeaveMethodName("SetTitle");
  g_queen->CheckIn(marker);
  scene->Add(marker);
  const ID_t mid = marker->GetSaturnID();
  {
    HTransD wfr = hs.fCx.fRig.RefFromWorld();
    wfr.Invert();
    HTransD up = at(0, 1.6, -1);
    up.SetBaseVec(2, HVectorD(0, 0, -1));
    up.SetBaseVec(3, HVectorD(0, 1, 0));
    fx.fMarkers.push_back({ mid, wfr * up, 0.3, 1, 1 });
  }
  auto has = [](const std::vector<ID_t>& v, ID_t id) { return v.size() == 1 && v[0] == id; };
  auto in      = [&]() { return has(hs.fImp->fMarkersIn, mid); };
  auto entered = [&]() { return has(hs.fImp->fMarkersEntered, mid) && hs.fImp->fMarkersLeft.empty(); };
  auto left    = [&]() { return has(hs.fImp->fMarkersLeft, mid) && hs.fImp->fMarkersEntered.empty(); };
  auto quiet   = [&]() { return hs.fImp->fMarkersEntered.empty() && hs.fImp->fMarkersLeft.empty(); };
  const int listed = fx.nMarkers;
  hs.Step(30);
  check("place: the markers are listed every 30 frames", fx.nMarkers == listed + 1);
  check("place: 1 m away, not in", ! in() && quiet());
  int sends = fx.nSend, buzz_l = fx.nBuzz[L], buzz_r = fx.nBuzz[R];
  hs.fHead = at(0, 1.6, -0.8);
  hs.Step();
  check("place: walked in, entered", in() && entered());
  check("place: the marker sends its callback, both hands pulse",
        fx.nSend == sends + 1 && fx.nBuzz[L] == buzz_l + 1 && fx.nBuzz[R] == buzz_r + 1);
  hs.Step(3);
  check("place: staying in is no new entry", in() && quiet() && fx.nSend == sends + 1);
  hs.fHead = at(0, 2.5, -1);
  hs.Step();
  check("place: 0.9 m higher, in the column still", in() && quiet());
  hs.fHead = at(0, 1.6, -1.31);
  hs.Step();
  check("place: just past the edge, still in", in() && quiet());
  hs.fHead = at(0, 1.6, -1.35);
  hs.Step();
  check("place: further out, left", ! in() && left());
  check("place: leaving calls the leave method, both hands pulse",
        fx.nSend == sends + 2 && fx.nBuzz[L] == buzz_l + 2 && fx.nBuzz[R] == buzz_r + 2);
  hs.fHead = at(0, 1.6, -0.9);
  hs.Step();
  check("place: back in, entered again", entered() && fx.nSend == sends + 3);
  hs.fHead = at(0, 2.7, -0.9);
  hs.Step();
  check("place: above the column, left", left());

  // What the head is in is kept while the percepto does not run, and the
  // difference is entered or left when it runs again.
  hs.fHead = at(0, 1.6, 0);
  hs.Step();
  Percepto *place = hs.fCx.Find(Impressio::K_Place, L);
  place->SetBase(Impressio::S_Suppressed);
  hs.fHead = at(0, 1.6, -0.9);
  hs.Step(2);
  check("place: suppressed, not perceived", ! in() && quiet() &&
        hs.Standing(L, Impressio::K_Place) == Impressio::S_Suppressed);
  place->SetBase(Impressio::S_Normal);
  hs.Step();
  check("place: resumed inside, entered", in() && entered());
  sends = fx.nSend;
  hs.bFocused = false;
  hs.Step();
  hs.bFocused = true;
  hs.Step();
  check("place: focus lost and back inside, nothing", in() && quiet() && fx.nSend == sends);
  hs.bFocused = false;
  hs.Step();
  hs.fHead = at(0, 1.6, 0);
  hs.Step();
  check("place: losing focus is not leaving", quiet() && fx.nSend == sends);
  hs.bFocused = true;
  hs.Step();
  check("place: focus back outside, left", ! in() && left() && fx.nSend == sends + 1);

  // Holding A returns to the last marker entered: its place under the head,
  // its x along the gaze.
  check("place: the last marker entered is where A returns", hs.fCx.fJumpBack == mid);
  hs.fHead = at(1.5, 1.6, 2);
  hs.fButtons[R] = Datum::B_Lower;
  hs.Step(60);
  hs.fButtons[R] = 0;
  hs.Step();
  {
    const HTransD &mf  = fx.fMarkers[0].fFrame;
    const HTransD rfw = hs.fCx.fRig.RefFromWorld();
    HVectorD p(mf.CM(0, 3), mf.CM(1, 3), mf.CM(2, 3)), x(mf.CM(0, 0), mf.CM(1, 0), mf.CM(2, 0));
    rfw.MultiplyIP(p);
    rfw.RotateIP(x);
    x.y = 0;
    x.Normalize();
    check("place: A held, the marker's place under the head", std::hypot(p.x - 1.5, p.z - 2) < 1e-6);
    check("place: A held, the marker's x along the gaze", x.Distance(HVectorD(0, 0, -1)) < 1e-6);
  }

  // Losing focus lets go of everything.
  hs.fSqueeze[R] = 1;
  hs.Step();
  check("focus: holding before", hs.H(R).fHeld == id);
  hs.bFocused = false;
  hs.Step();
  check("focus: let go when lost", hs.H(R).fHeld == 0 && ! hs.Holder(R, Impressio::P_Squeeze));
  hs.bFocused = true;
  hs.fSqueeze[R] = 0;
  hs.Step();
  check("focus: nothing held when back", hs.H(R).fHeld == 0);

  check("sent: flagged in the frames with a transform sent; the held transform is the node's",
        hs.nSentFrames > 0 && hs.nSentWrong == 0);
  printf("cortex: %s\n", n_failed ? "FAILED" : "all passed");
}
