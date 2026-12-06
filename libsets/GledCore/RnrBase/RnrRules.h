// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_RnrRules_H
#define GledCore_RnrRules_H

#include <Gled/GledNS.h>

#include <unordered_map>
#include <vector>

namespace gled {

// Render rules of one backend: what a glass class draws, where its links draw
// and which mod classes it and every draw read, from the rules file of each
// libset, Rnr/<Backend>/rules.
class RnrRules
{
public:
  enum SelfKind_e { SK_Default, SK_ChildrenFirst, SK_Mod, SK_None, SK_FrameOnly };
  enum LinkKind_e { LK_None, LK_WrapSelf, LK_WrapAll, LK_DrawHere, LK_DrawElements, LK_Instance };

  // One rule as written: <Glass>.self, <Glass>.<Link> or <Glass>.uses, and its value.
  struct Entry
  {
    TString              fGlass, fMember, fKind;
    std::vector<TString> fUses; // The glasses of a uses rule, which has no kind.
    Int_t                fLine;
    TString              fText;
  };
  typedef std::vector<Entry> vEntry_t;

  // The syntax of the rules file; throws an Exc_t naming the line.
  static void Parse(const char* text, vEntry_t& entries);

  static void      Register(const TString& libset, const TString& rnr, const char* text);
  static RnrRules* Find(const TString& rnr);

  // The kind of the nearest class up the parent chain that has a rule.
  SelfKind_e GetSelfKind(GledNS::ClassInfo* ci);
  LinkKind_e GetLinkKind(GledNS::LinkMemberInfo* lmi);
  // The mod classes of the uses rules of the class and of its parents.
  std::vector<GledNS::ClassInfo*> GetUses(GledNS::ClassInfo* ci);
  // The mod classes every draw is made under, from backend.uses.
  std::vector<GledNS::ClassInfo*> GetBackendUses();
  Int_t                           GetNBackendUses(); // Grows when a libset adds to backend.uses.
  bool                            InBackendUses(GledNS::ClassInfo* ci);

private:
  std::unordered_map<GledNS::ClassInfo*, SelfKind_e>      mSelfRules;
  std::unordered_map<GledNS::ClassInfo*, SelfKind_e>      mSelfCache;
  std::unordered_map<GledNS::LinkMemberInfo*, LinkKind_e> mLinkRules;
  std::unordered_map<GledNS::ClassInfo*, std::vector<GledNS::ClassInfo*>> mUses, mUsesCache;
  std::vector<GledNS::ClassInfo*>                         mBackendUses;
  std::vector<TString>                                    mLibSets;
};

namespace GledNS
{
  // Called by the init of a libset's renderer library with its rules file.
  void RegisterRnrRules(const TString& libset, const TString& rnr, const char* text);
}

} // endnamespace gled

#endif
