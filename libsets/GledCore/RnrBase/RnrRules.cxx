// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "RnrRules.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <tuple>

using namespace gled;

// Reads the rules file of a libset (syntax in docs/render-rules.md) and
// resolves its names against the glass catalog, once, at libset setup.

namespace
{
  // Registration runs at libset setup while a driver may be assembling programs.
  std::mutex& rules_mutex() { static std::mutex m; return m; }

  std::map<TString, RnrRules*>& registry() { static std::map<TString, RnrRules*> r; return r; }

  // Indexed by SelfKind_e and LinkKind_e; the empty link entry is LK_None.
  const char* const s_self_kinds[] = { "default", "children-first", "mod", "none", "frame-only", 0 };
  const char* const s_link_kinds[] = { "", "wrap-self", "wrap-all", "draw-here", "draw-elements", "instance", 0 };

  int kind_index(const char* const* names, const TString& kind)
  {
    for (int i = 0; names[i]; ++i)
      if (kind == names[i]) return i;
    return -1;
  }

  bool is_ident(const std::string& s)
  {
    if (s.empty() || ! (isalpha(s[0]) || s[0] == '_')) return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return isalnum(c) || c == '_'; });
  }

  std::string trim(const std::string& s)
  {
    size_t b = s.find_first_not_of(" \t\r"), e = s.find_last_not_of(" \t\r");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
  }

  typedef std::map<std::string, std::vector<std::string>> mVars_t;

  // One logical line: 'name = words' defines a variable, '<lhs> = <value>' gives
  // a rule for each expansion of the {name} in lhs.
  void parse_line(const std::string& line, int lno, mVars_t& vars, RnrRules::vEntry_t& entries)
  {
    const std::string s = trim(line.substr(0, line.find('#')));
    if (s.empty()) return;

    auto fail = [&](const std::string& why)
    { return Exc_t(TString::Format("line %d: %s: '%s'", lno, why.c_str(), s.c_str())); };

    const size_t eq = s.find('=');
    if (eq == std::string::npos) throw fail("expected '<lhs> = <value>'");
    const std::string lhs = trim(s.substr(0, eq)), rhs = s.substr(eq + 1);
    if (lhs.empty() || lhs.find_first_of(" \t") != std::string::npos)
      throw fail("expected one word left of '='");

    // Words; one starting with '(' runs to its matching ')'.
    std::vector<std::string> words;
    for (size_t i = 0; i < rhs.size(); )
    {
      if (isspace(rhs[i])) { ++i; continue; }
      size_t j = i;
      if (rhs[i] == '(')
      {
        int depth = 0;
        for ( ; j < rhs.size(); ++j)
        {
          if (rhs[j] == '(')
          {
            ++depth;
          }
          else if (rhs[j] == ')' && --depth == 0)
          {
            ++j;
            break;
          }
        }
        if (depth) throw fail("unbalanced '('");
      }
      else
      {
        while (j < rhs.size() && ! isspace(rhs[j])) ++j;
      }
      words.push_back(rhs.substr(i, j - i));
      i = j;
    }

    if (lhs.find_first_of(".{") == std::string::npos)
    {
      if ( ! is_ident(lhs)) throw fail("bad variable name '" + lhs + "'");
      vars[lhs] = words;
      return;
    }

    // Expands every {name} in lhs; several give the cross product.
    std::vector<std::string> out(1);
    for (size_t p = 0; p < lhs.size(); )
    {
      const size_t b = lhs.find('{', p);
      const std::string lit = lhs.substr(p, b == std::string::npos ? std::string::npos : b - p);
      for (auto &o : out) o += lit;
      if (b == std::string::npos) break;
      const size_t c = lhs.find('}', b);
      if (c == std::string::npos) throw fail("unbalanced '{'");
      const std::string name = lhs.substr(b + 1, c - b - 1);
      auto v = vars.find(name);
      if (v == vars.end()) throw fail("undefined variable '" + name + "'");
      std::vector<std::string> next;
      for (auto &o : out)
        for (auto &w : v->second) next.push_back(o + w);
      out.swap(next);
      p = c + 1;
    }

    for (auto &r : out)
    {
      const size_t d = r.find('.');
      const std::string glass  = r.substr(0, d);
      const std::string member = d == std::string::npos ? std::string() : r.substr(d + 1);
      if ( ! is_ident(glass) || ! is_ident(member))
        throw fail("expected <Glass>.self, <Glass>.uses or <Glass>.<Link>, got '" + r + "'");
      RnrRules::Entry e { glass.c_str(), member.c_str(), "", {}, lno, s.c_str() };
      if (member == "uses")
      {
        if (words.empty()) throw fail("expected one or more glasses right of '='");
        for (auto &w : words) e.fUses.push_back(w.c_str());
      }
      else
      {
        if (words.size() != 1) throw fail("expected one kind right of '='");
        e.fKind = words[0].c_str();
      }
      entries.push_back(e);
    }
  }
}

//==============================================================================

void RnrRules::Parse(const char* text, vEntry_t& entries)
{
  std::istringstream in(text ? text : "");
  mVars_t     vars;
  std::string phys, line;
  int         lno = 0, first = 0;
  bool        cont = false;
  // Joins '\'-continued lines; an error names the first physical line.
  while (std::getline(in, phys))
  {
    ++lno;
    if (cont)
    {
      line += ' ';
    }
    else
    {
      line.clear();
      first = lno;
    }
    const size_t e = phys.find_last_not_of(" \t\r");
    cont = e != std::string::npos && phys[e] == '\\';
    line += cont ? phys.substr(0, e) : phys;
    if ( ! cont) parse_line(line, first, vars, entries);
  }
  if (cont) parse_line(line, first, vars, entries);
}

void RnrRules::Register(const TString& libset, const TString& rnr, const char* text)
{
  static const Exc_t _eh("GledNS::RegisterRnrRules ");

  const TString where = libset + "/" + rnr + " rules, ";

  vEntry_t entries;
  try
  {
    Parse(text, entries);
  }
  catch (Exc_t& exc)
  {
    throw _eh + where + exc;
  }

  std::vector<std::tuple<GledNS::ClassInfo*, SelfKind_e, const Entry*>>      selfs;
  std::vector<std::tuple<GledNS::LinkMemberInfo*, LinkKind_e, const Entry*>> links;
  std::vector<std::pair<GledNS::ClassInfo*, GledNS::ClassInfo*>>              uses;
  std::vector<GledNS::ClassInfo*>                                             backend_uses;
  for (const Entry &e : entries)
  {
    auto fail = [&](const TString& why)
    { return _eh + where + TString::Format("line %d: %s: '%s'", e.fLine, why.Data(), e.fText.Data()); };

    if (e.fKind.BeginsWith("("))
      throw fail("no rule takes arguments");

    auto resolve_uses = [&]()
    {
      std::vector<GledNS::ClassInfo*> v;
      for (const TString &u : e.fUses)
      {
        if (u.BeginsWith("("))
          throw fail("no rule takes arguments");
        GledNS::ClassInfo *mci = GledNS::FindClassInfo(u);
        if (mci == 0)
          throw fail("unknown glass '" + u + "' in '" + e.fGlass + ".uses'");
        v.push_back(mci);
      }
      return v;
    };

    // 'backend' is reserved in the place of the glass, as glasses are capitalised.
    if (e.fGlass == "backend")
    {
      if (e.fMember != "uses")
        throw fail("backend takes only uses, got 'backend." + e.fMember + "'");
      for (GledNS::ClassInfo *mci : resolve_uses()) backend_uses.push_back(mci);
      continue;
    }

    GledNS::ClassInfo *ci = GledNS::FindClassInfo(e.fGlass);
    if (ci == 0)
      throw fail("unknown glass '" + e.fGlass + "'");

    if (e.fMember == "uses")
    {
      for (GledNS::ClassInfo *mci : resolve_uses()) uses.emplace_back(ci, mci);
      continue;
    }

    const int sk = kind_index(s_self_kinds, e.fKind);
    const int lk = kind_index(s_link_kinds, e.fKind);
    if (e.fMember == "self")
    {
      if (sk < 0)
        throw fail((lk > 0 ? "link kind '" : "unknown kind '") + e.fKind + "' in '" + e.fGlass + ".self'");
      selfs.emplace_back(ci, SelfKind_e(sk), &e);
    }
    else
    {
      // Also the links a parent declares, so a rule may name them through the subclass.
      GledNS::LinkMemberInfo *lmi = ci->FindLinkMemberInfo(e.fMember, true, false);
      if (lmi == 0)
        throw fail("glass '" + e.fGlass + "' has no link '" + e.fMember + "'");
      if (lk <= 0)
        throw fail((sk >= 0 ? "self kind '" : "unknown kind '") + e.fKind + "' in '" + e.fGlass + "." + e.fMember + "'");
      links.emplace_back(lmi, LinkKind_e(lk), &e);
    }
  }

  std::lock_guard<std::mutex> lock(rules_mutex());

  RnrRules *&rr = registry()[rnr];
  if (rr == 0) rr = new RnrRules;
  if (std::find(rr->mLibSets.begin(), rr->mLibSets.end(), libset) != rr->mLibSets.end())
  {
    ISwarn(_eh + where + "already registered.");
    return;
  }

  // One table per backend: the files of all libsets must agree on a class or a link.
  auto conflict = [&](const Entry* e)
  {
    return _eh + where + TString::Format("line %d: conflicts with an earlier rule on '%s.%s': '%s'",
                                         e->fLine, e->fGlass.Data(), e->fMember.Data(), e->fText.Data());
  };
  std::unordered_map<GledNS::ClassInfo*, SelfKind_e>      new_selfs;
  std::unordered_map<GledNS::LinkMemberInfo*, LinkKind_e> new_links;
  for (auto &[ci, k, e] : selfs)
  {
    auto o = rr->mSelfRules.find(ci);
    auto n = new_selfs.find(ci);
    if ((o != rr->mSelfRules.end() && o->second != k) || (n != new_selfs.end() && n->second != k))
      throw conflict(e);
    new_selfs[ci] = k;
  }
  for (auto &[lmi, k, e] : links)
  {
    auto o = rr->mLinkRules.find(lmi);
    auto n = new_links.find(lmi);
    if ((o != rr->mLinkRules.end() && o->second != k) || (n != new_links.end() && n->second != k))
      throw conflict(e);
    new_links[lmi] = k;
  }

  rr->mSelfRules.insert(new_selfs.begin(), new_selfs.end());
  rr->mLinkRules.insert(new_links.begin(), new_links.end());
  // Uses add up, over the lines and the files.
  for (auto &[ci, mci] : uses)
  {
    std::vector<GledNS::ClassInfo*> &v = rr->mUses[ci];
    if (std::find(v.begin(), v.end(), mci) == v.end()) v.push_back(mci);
  }
  for (GledNS::ClassInfo *mci : backend_uses)
  {
    if (std::find(rr->mBackendUses.begin(), rr->mBackendUses.end(), mci) == rr->mBackendUses.end())
      rr->mBackendUses.push_back(mci);
  }
  rr->mSelfCache.clear(); // A new rule may change what a subclass inherits.
  rr->mUsesCache.clear();
  rr->mLibSets.push_back(libset);
}

RnrRules* RnrRules::Find(const TString& rnr)
{
  std::lock_guard<std::mutex> lock(rules_mutex());

  auto i = registry().find(rnr);
  return i != registry().end() ? i->second : 0;
}

RnrRules::SelfKind_e RnrRules::GetSelfKind(GledNS::ClassInfo* ci)
{
  std::lock_guard<std::mutex> lock(rules_mutex());

  auto c = mSelfCache.find(ci);
  if (c != mSelfCache.end()) return c->second;

  SelfKind_e kind = SK_Default;
  for (GledNS::ClassInfo *p = ci; p != 0; p = p->GetParentCI())
  {
    auto r = mSelfRules.find(p);
    if (r != mSelfRules.end()) { kind = r->second; break; }
  }
  mSelfCache[ci] = kind;
  return kind;
}

RnrRules::LinkKind_e RnrRules::GetLinkKind(GledNS::LinkMemberInfo* lmi)
{
  std::lock_guard<std::mutex> lock(rules_mutex());

  auto r = mLinkRules.find(lmi);
  return r != mLinkRules.end() ? r->second : LK_None;
}

std::vector<GledNS::ClassInfo*> RnrRules::GetUses(GledNS::ClassInfo* ci)
{
  // By value: a libset registered later clears the cache.
  std::lock_guard<std::mutex> lock(rules_mutex());

  auto c = mUsesCache.find(ci);
  if (c != mUsesCache.end()) return c->second;

  std::vector<GledNS::ClassInfo*> &u = mUsesCache[ci];
  for (GledNS::ClassInfo *p = ci; p != 0; p = p->GetParentCI())
  {
    auto r = mUses.find(p);
    if (r == mUses.end()) continue;
    for (GledNS::ClassInfo *m : r->second)
      if (std::find(u.begin(), u.end(), m) == u.end()) u.push_back(m);
  }
  return u;
}

std::vector<GledNS::ClassInfo*> RnrRules::GetBackendUses()
{
  std::lock_guard<std::mutex> lock(rules_mutex());

  return mBackendUses;
}

Int_t RnrRules::GetNBackendUses()
{
  std::lock_guard<std::mutex> lock(rules_mutex());

  return mBackendUses.size();
}

bool RnrRules::InBackendUses(GledNS::ClassInfo* ci)
{
  std::lock_guard<std::mutex> lock(rules_mutex());

  return std::find(mBackendUses.begin(), mBackendUses.end(), ci) != mBackendUses.end();
}

//==============================================================================

void GledNS::RegisterRnrRules(const TString& libset, const TString& rnr, const char* text)
{
  RnrRules::Register(libset, rnr, text);
}
