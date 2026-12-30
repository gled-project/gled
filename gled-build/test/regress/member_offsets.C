// Checks the member offsets in the glass catalog against ROOT's, and reads members at those offsets after
// setting them directly and through MIRs. See test/README.md.
#include <Gled/GledNS.h>

#include "sun_demos.C"

#include <TClass.h>
#include <TClassEdit.h>
#include <TDataMember.h>
#include <TDataType.h>
#include <TRealData.h>

#include <chrono>
#include <functional>
#include <limits>

using namespace gled;

namespace
{
  int n_failed = 0;

  void check(const char* what, bool ok)
  {
    printf("member_offsets: %-72s %s\n", what, ok ? "ok" : "FAILED");
    if ( ! ok) ++n_failed;
  }

  bool wait_for(std::function<bool()> cond, Double_t secs = 10)
  {
    for (int i = 0; i < 100 * secs; ++i)
    {
      if (cond()) return true;
      gSystem->Sleep(10);
    }
    return cond();
  }

  ZGlass* add_lens(ZGlass* g)
  {
    g_queen->CheckIn(g);
    g_queen->Add(g);
    return g;
  }

  GledNS::DataMemberInfo* member(const char* cls, const char* name)
  {
    GledNS::ClassInfo *ci = GledNS::FindClassInfo(cls);
    return ci ? ci->FindDataMemberInfo(name, true, false) : 0;
  }

  // Strips const and & from a type name, resolves typedefs, writes class names as ROOT does and drops scopes,
  // so that fType compares with ROOT's type name: Float_t with float, TVector with TVectorT<float>.
  TString bare_type(TString t)
  {
    if (t.BeginsWith("const ")) t.Remove(0, 6);
    if (t.EndsWith("&")) t.Chop();
    t = TClassEdit::ResolveTypedef(t.Strip(TString::kBoth).Data(), true);
    if (TClass *c = TClass::GetClass(t)) t = c->GetName();
    Ssiz_t i = t.Last(':');
    if (i != kNPOS) t.Remove(0, i + 1);
    return t;
  }

  // Tells whether the set method takes one argument, and fType and the member's type have the same bare_type.
  bool fType_is_member_type(GledNS::DataMemberInfo* dmi, TDataMember* dm)
  {
    return dmi->fSetMethod && dmi->fSetMethod->fArgs.size() == 1 &&
           bare_type(dmi->fType) == bare_type(dm->GetTrueTypeName());
  }

  Double_t peek(ZGlass* g, GledNS::DataMemberInfo* dmi)
  {
    GLensReadHolder _lck(g);
    return GledNS::peek_value(dmi->Address(g), GledNS::numeric_type(dmi->fType));
  }

  // Shoots the set MIR for x through the Saturn and waits until the member reads want.
  bool shoot(ZGlass* g, GledNS::DataMemberInfo* dmi, Double_t x, Double_t want)
  {
    ZMIR *mir = new ZMIR(g);
    dmi->fSetMethod->ImprintMir(*mir);
    GledNS::stream_value(*mir, GledNS::numeric_type(dmi->fType), x);
    g_saturn->ShootMIR(mir);
    return wait_for([&]{ return peek(g, dmi) == want; });
  }

  // Checks a member's type code and range, a read after set() under the write lock, a read after
  // a set MIR for shot, and, when over differs from shot, that a MIR for over reads max.
  void check_member(ZGlass* g, const char* name, Int_t code, Double_t min, Double_t max,
                    std::function<void()> set, Double_t direct, Double_t shot, Double_t over)
  {
    TString what = TString::Format("%s %s", g->VGlassInfo()->fName.Data(), name);
    GledNS::DataMemberInfo *dmi = g->VGlassInfo()->FindDataMemberInfo(name, true, false);
    check(what + TString::Format(": type code %d, range [%g, %g]", code, min, max),
          dmi && dmi->fOffset >= 0 && GledNS::numeric_type(dmi->fType) == code &&
          dmi->fMin == min && dmi->fMax == max);
    if ( ! dmi || dmi->fOffset < 0) return;
    {
      GLensWriteHolder _lck(g);
      set();
    }
    check(what + TString::Format(": reads %g after a direct set", direct), peek(g, dmi) == direct);
    check(what + TString::Format(": a MIR for %g, shot, reads %g", shot, shot), shoot(g, dmi, shot, shot));
    if (over != shot)
      check(what + TString::Format(": a MIR for %g, shot, reads %g", over, max), shoot(g, dmi, over, max));
  }

  // Loads every libset built in this tree, as the manifests in $GLEDSYS/lib show.
  int assert_all_libsets()
  {
    TString dir("$GLEDSYS/lib");
    gSystem->ExpandPathName(dir);
    void *d = gSystem->OpenDirectory(dir);
    int n = 0;
    while (const char *e = gSystem->GetDirEntry(d))
    {
      TString f(e);
      if ( ! f.EndsWith(".manifest")) continue;
      f.Remove(f.Length() - 9);
      Gled::theOne->AssertLibSet(f);
      ++n;
    }
    gSystem->FreeDirectory(d);
    return n;
  }

  // Compares every offset in the catalog with ROOT's TDataMember::GetOffset, which is relative to the class that
  // declares the member. Checks with TClass::GetBaseClassOffset that ZGlass starts every glass, as Address assumes.
  void check_all_offsets()
  {
    int n_cls = 0, n_off = 0, n_none = 0, n_other_type = 0, n_links = 0, n_bad = 0;
    GledNS::lpLSI_t lsis;
    GledNS::ProduceLibSetInfoList(lsis);
    for (GledNS::LibSetInfo *lsi : lsis)
    {
      for (auto &cc : lsi->Cid2CInfo)
      {
        GledNS::ClassInfo *ci  = cc.second;
        TClass            *cls = ci->GetTClass();
        ++n_cls;
        if ( ! cls)
        {
          printf("member_offsets: %s has no TClass\n", ci->fName.Data());
          ++n_bad;
          continue;
        }
        const Long_t glass_off = cls->GetBaseClassOffset(ZGlass::Class());
        if (glass_off != 0)
        {
          printf("member_offsets: %s has ZGlass at %ld, not at its start\n", ci->fName.Data(), glass_off);
          ++n_bad;
        }
        for (GledNS::DataMemberInfo *dmi : ci->fDataMemberList)
        {
          if (dmi->fOffset >= 0)
          {
            ++n_off;
            TDataMember *dm = dmi->GetTDataMember();
            if ( ! dm || dm->GetOffset() != dmi->fOffset)
            {
              printf("member_offsets: %s offset %ld, ROOT's %ld\n", dmi->FullName().Data(), dmi->fOffset,
                     dm ? (Long_t) dm->GetOffset() : -2l);
              ++n_bad;
            }
            else if ( ! fType_is_member_type(dmi, dm))
            {
              printf("member_offsets: %s has an offset, but fType %s is not its type %s\n", dmi->FullName().Data(),
                     dmi->fType.Data(), dm->GetTrueTypeName());
              ++n_bad;
            }
          }
          else
          {
            // A reference, a static member and a member whose set method does not take its type have no offset.
            ++n_none;
            TDataMember *dm = cls->GetDataMember(dmi->CName());
            if (dm && ! (dm->Property() & (kIsReference | kIsStatic)) && ! fType_is_member_type(dmi, dm))
            {
              ++n_other_type;
            }
            else if ( ! dm || ! (dm->Property() & (kIsReference | kIsStatic)))
            {
              printf("member_offsets: %s has no offset\n", dmi->FullName().Data());
              ++n_bad;
            }
          }
        }
        for (GledNS::LinkMemberInfo *lmi : ci->fLinkMemberList)
        {
          ++n_links;
          if (lmi->fOffset != -1)
          {
            printf("member_offsets: link %s has offset %ld\n", lmi->FullName().Data(), lmi->fOffset);
            ++n_bad;
          }
        }
      }
    }
    printf("member_offsets: %d glasses; %d data members with an offset, %d without, %d of them as their set "
           "method takes another type; %d links; %d mismatches\n", n_cls, n_off, n_none, n_other_type, n_links, n_bad);
    check("every offset equals ROOT's", n_cls > 0 && n_off > 0 && n_bad == 0);
  }
}

void member_offsets()
{
  ASSERT_MACRO(sun_demos);
  int n_libsets = assert_all_libsets();
  printf("member_offsets: %d libsets loaded\n", n_libsets);

  WSPoint *p = (WSPoint*) add_lens(new WSPoint("Point"));

  // Times a first lookup and read of OM, then the average of 100000 more. OM is ZNode's, so
  // FindDataMemberInfo searches WSPoint's list first.
  {
    GLensReadHolder _lck(p);
    auto t0 = std::chrono::steady_clock::now();
    GledNS::DataMemberInfo *dmi = p->VGlassInfo()->FindDataMemberInfo("OM", true, false);
    Double_t v = GledNS::peek_value(dmi->Address(p), GledNS::numeric_type(dmi->fType));
    auto t1 = std::chrono::steady_clock::now();
    const int N = 100000;
    for (int i = 0; i < N; ++i)
    {
      GledNS::DataMemberInfo *d = p->VGlassInfo()->FindDataMemberInfo("OM", true, false);
      v += GledNS::peek_value(d->Address(p), GledNS::numeric_type(d->fType));
    }
    auto t2 = std::chrono::steady_clock::now();
    printf("member_offsets: first lookup and read of WSPoint OM %.2f us, then %.0f ns on average over %d\n",
           std::chrono::duration<double, std::micro>(t1 - t0).count(),
           std::chrono::duration<double, std::nano>(t2 - t1).count() / N, N);
  }

  check_all_offsets();

  // ROOT's TDataMember::GetOffset is relative to the declaring class. ZHisto, GledMonitor's second base, sits
  // away from GledMonitor's start, and ZHisto's mManager sits that much further on in GledMonitor.
  {
    TClass *zh = TClass::GetClass("gled::ZHisto"), *gm = TClass::GetClass("gled::GledMonitor");
    Long_t base = gm->GetBaseClassOffset(zh);
    Long_t own  = zh->GetDataMember("mManager")->GetOffset();
    Long_t in_gm = gm->GetRealData("mManager")->GetThisOffset();
    printf("member_offsets: ZHisto in GledMonitor at %ld, mManager at %ld in ZHisto and %ld in GledMonitor\n",
           base, own, in_gm);
    check("GetOffset is relative to the declaring class", base > 0 && in_gm == base + own);
  }

  // Reads chosen members at their offsets after a direct set and after set MIRs shot through the Saturn.
  check_member(p, "W", kFloat_t, -1000, 1000, [&]{ p->SetW(12.5); }, 12.5, 7.25, 5000);
  check_member(p, "OM", kFloat_t, -32, 32, [&]{ p->SetOM(3); }, 3, -2.5, 40);
  {
    Cylinder *c = (Cylinder*) add_lens(new Cylinder("Cylinder"));
    check_member(c, "LodH", kInt_t, 1, 100, [&]{ c->SetLodH(7); }, 7, 41, 1000);
    CameraInfo *cam = (CameraInfo*) add_lens(new CameraInfo("Camera"));
    check_member(cam, "UpRefAxis", kUChar_t, 1, 3, [&]{ cam->SetUpRefAxis(3); }, 3, 1, 200);
    MetaWeedInfo *mw = (MetaWeedInfo*) add_lens(new MetaWeedInfo("Weed"));
    check_member(mw, "ALtRt", kChar_t, -1, 1, [&]{ mw->SetALtRt(1); }, 1, -1, 100);
    MonopodialTree *t = (MonopodialTree*) add_lens(new MonopodialTree("Tree"));
    check_member(t, "TrunkAngle", kFloat_t, 0, 360, [&]{ t->SetTrunkAngle(45); }, 45, 90.5, 400);
    // EventID has no range, so fMin and fMax are both 0.
    Eventor *e = (Eventor*) add_lens(new Eventor("Eventor"));
    check_member(e, "EventID", kInt_t, 0, 0, [&]{ e->SetEventID(17); }, 17, 123456, 123456);
  }

  // Checks the special cases of the ranges and offsets that project7 writes.
  {
    GledNS::DataMemberInfo *seed = member("WarmAmoeba", "Seed"), *thr = member("Crawler", "Throttle");
    GledNS::DataMemberInfo *v = member("Dynamico", "V"), *vl = member("ZImage", "VerboseLoad");
    check("WarmAmoeba Seed: range [0, MAX_ID], MAX_ID = 4294967295",
          seed && seed->fMin == 0 && seed->fMax == 4294967295.);
    check("Crawler Throttle: no offset, as SetThrottle takes a Float_t; no range, as its ends name members",
          thr && thr->fOffset == -1 && thr->fMin == 0 && thr->fMax == 0);
    // Spheror's Color has one member info, for SetColor(const ZColor&). SetColor(r, g, b, a) has none.
    GledNS::DataMemberInfo *color = 0;
    int n_color = 0;
    for (GledNS::DataMemberInfo *dmi : GledNS::FindClassInfo("Spheror")->fDataMemberList)
    {
      if (dmi->fName != "Color") continue;
      color = dmi;
      ++n_color;
    }
    check("Spheror Color: one member info, with an offset and fType const ZColor&",
          n_color == 1 && color->fOffset >= 0 && color->fType == "const ZColor&" &&
          GledNS::numeric_type(color->fType) == 0);
    GledNS::DataMemberInfo *veca = member("WSTube", "VecA");
    check("WSTube VecA: an offset and fType HVector4D", veca && veca->fOffset >= 0 && veca->fType == "HVector4D");
    check("Dynamico V, a reference: no offset, range [-100, 100]",
          v && v->fOffset == -1 && v->fMin == -100 && v->fMax == 100);
    check("ZImage VerboseLoad, a static member: no offset", vl && vl->fOffset == -1);
  }

  // Checks that numeric_type gives peek_value's type codes and numeric_type_limits gives the limits of each.
  {
    struct T { const char* fName; Int_t fCode; Double_t fMin, fMax; bool bIntegral; };
    const Double_t fmax = std::numeric_limits<Float_t>::max(), dmax = std::numeric_limits<Double_t>::max();
    const T types[] = {
      { "Char_t",   kChar_t,   -128, 127, true },     { "UChar_t",    kUChar_t,    0, 255, true },
      { "Short_t",  kShort_t,  -32768, 32767, true }, { "UShort_t",   kUShort_t,   0, 65535, true },
      { "Int_t",    kInt_t,    -2147483648., 2147483647, true }, { "int", kInt_t, -2147483648., 2147483647, true },
      { "UInt_t",   kUInt_t,   0, 4294967295., true },
      { "Float_t",  kFloat_t,  -fmax, fmax, false },  { "float",      kFloat_t,    -fmax, fmax, false },
      { "Double_t", kDouble_t, -dmax, dmax, false },  { "Double32_t", kDouble32_t, -dmax, dmax, false },
      { "double",   kDouble_t, -dmax, dmax, false }
    };
    int n_bad = 0;
    for (const T &t : types)
    {
      Double_t min, max;
      bool integral;
      Int_t code = GledNS::numeric_type(t.fName);
      GledNS::numeric_type_limits(code, min, max, integral);
      if (code != t.fCode || min != t.fMin || max != t.fMax || integral != t.bIntegral)
      {
        printf("member_offsets: %s gives %d, [%g, %g], %d\n", t.fName, code, min, max, integral);
        ++n_bad;
      }
    }
    check("numeric_type and numeric_type_limits for the 12 numeric types", n_bad == 0);
    check("numeric_type: 0 for const ZColor&, Bool_t, Long64_t, Long_t",
          GledNS::numeric_type("const ZColor&") == 0 && GledNS::numeric_type("Bool_t") == 0 &&
          GledNS::numeric_type("Long64_t") == 0 && GledNS::numeric_type("Long_t") == 0);
  }

  printf("member_offsets: %s\n", n_failed ? "FAILED" : "all passed");
}
