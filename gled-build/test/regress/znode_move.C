// Checks ZNode's Move and Move3 along a sibling's and a cousin's axes, Move
// along the parent's, Rotate about a sibling's z, and that a node in no tree
// throws; see test/README.md.
#include <Gled/GledNS.h>
#include "sun_demos.C"
#include <cmath>

using namespace gled;

namespace
{
  int n_failed = 0;
  void check(const char* what, bool ok, const char* got)
  {
    printf("znode_move: %-48s %s (%s)\n", what, ok ? "ok" : "FAILED", got);
    if ( ! ok) ++n_failed;
  }
  // Moves n back to the origin, calls f, and reports where n went or what f threw.
  template <typename F> void try_it(const char* what, ZNode* n, HVectorD want, F f)
  {
    n->SetPos(0, 0, 0);
    try
    {
      f();
      HVectorD p = n->RefTrans().GetPos();
      check(what, (p - want).Mag() < 1e-9, GForm("at %.3f %.3f %.3f", p.x, p.y, p.z));
    }
    catch (Exc_t& e) { check(what, false, e.Data()); }
  }
}

void znode_move()
{
  ASSERT_MACRO(sun_demos);
  ZNode *root  = new ZNode("Root");  g_queen->CheckIn(root);
  ZNode *top   = new ZNode("Top");   g_queen->CheckIn(top);   root->Add(top);
  ZNode *n     = new ZNode("Moved"); g_queen->CheckIn(n);     top->Add(n);
  ZNode *sib   = new ZNode("Sib");   g_queen->CheckIn(sib);   top->Add(sib);
  ZNode *cous  = new ZNode("Cousin");g_queen->CheckIn(cous);  root->Add(cous);
  ZNode *lone  = new ZNode("Lone");  g_queen->CheckIn(lone);
  // Both references are turned a quarter about z, so their x is their parents' y.
  HTransD t; t.SetBaseVec(1, HVectorD(0, 1, 0)); t.SetBaseVec(2, HVectorD(-1, 0, 0)); t.SetBaseVec(4, HVectorD(5, 0, 0));
  sib->SetTrans(t); cous->SetTrans(t);
  printf("znode_move: parents: Moved %s, Sib %s, Cousin %s\n", n->GetParent() ? n->GetParent()->GetName() : "-",
         sib->GetParent() ? sib->GetParent()->GetName() : "-", cous->GetParent() ? cous->GetParent()->GetName() : "-");

  try_it("Move along the cousin's x",     n, HVectorD(0, 2, 0), [&]{ n->Move(cous, 1, 2); });
  try_it("Move3 along the cousin's x",    n, HVectorD(0, 1, 0), [&]{ n->Move3(cous, 1, 0, 0); });
  try_it("Move along the sibling's x",    n, HVectorD(0, 2, 0), [&]{ n->Move(sib, 1, 2); });
  try_it("Move3 along the sibling's x",   n, HVectorD(0, 1, 0), [&]{ n->Move3(sib, 1, 0, 0); });
  // Rotate turns about the reference's origin, at x 5: the moved node stays 5 from it, in the plane z 0.
  n->SetPos(0, 0, 0);
  try
  {
    n->Rotate(sib, 1, 2, 0.3);
    HVectorD p = n->RefTrans().GetPos();
    const Double_t r = (p - HVectorD(5, 0, 0)).Mag(), d = p.Mag();
    check("Rotate about the sibling's z", std::abs(r - 5) < 1e-9 && std::abs(p.z) < 1e-9 && std::abs(d - 10 * std::sin(0.15)) < 1e-9,
          GForm("at %.4f %.4f %.4f", p.x, p.y, p.z));
  }
  catch (Exc_t& e) { check("Rotate about the sibling's z", false, e.Data()); }
  try_it("Move along the parent's x",     n, HVectorD(2, 0, 0), [&]{ n->Move(top, 1, 2); });
  bool threw = false;
  try { n->Move(lone, 1, 1); } catch (Exc_t&) { threw = true; }
  check("Move with a reference in no tree throws", threw, threw ? "threw" : "did not throw");
  printf("znode_move: %s\n", n_failed ? "FAILED" : "all passed");
}
