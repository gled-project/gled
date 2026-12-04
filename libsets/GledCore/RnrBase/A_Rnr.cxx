// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "A_Rnr.h"
#include "RnrDriver.h"
#include "RnrRules.h"

#include <Eye/Ray.h>
#include <Glasses/ZNode.h>

#include <algorithm>

using namespace gled;


namespace GNS  = GledNS;
namespace GVNS = GledViewNS;
namespace OS = OptoStructs;

const int A_Rnr::sMaxRnrLevel = 7;

/**************************************************************************/

A_Rnr::~A_Rnr()
{
  delete mProgram;
}

void A_Rnr::AbsorbRay(Ray& ray)
{
  if (ray.fEyeBits & Ray::EB_StructuralChange)
    MarkProgramDirty();
}

void A_Rnr::MarkProgramDirty()
{
  if (mProgram) mProgram->bDirty = true;
}

bool A_Rnr::HasOutsideEffects()
{
  // Draw-only classes are rnr-mods; as list elements they set state with no restore.
  const GNS::RnrBits& rb = fImg->GetCI()->fDefRnrCtrl.fRnrBits;
  return rb.fSelf[1] && ! rb.fSelf[0] && ! rb.fSelf[2];
}

bool A_Rnr::IsBlended(RnrDriver* rd)
{
  return rd->BlendingOn();
}

/**************************************************************************/

void A_Rnr::crs_links(RnrDriver* rd, RnrScheme* sch)
{
  // Fill links and links as lists.
  OS::lZLinkDatum_i ldatum = fImg->fLinkData.begin();
  OS::lZLinkDatum_i ldend  = fImg->fLinkData.end();
  for (; ldatum != ldend; ++ldatum)
  {
    if (ldatum->fToGlass == 0) continue;
    OS::ZGlassImg* limg = ldatum->GetToImg();
    const GNS::RnrBits& rb = ldatum->GetLinkInfo()->fDefRnrBits;

    if (rb.SelfOn())
    {
      rd->FillRnrScheme(sch, rd->GetRnr(limg), rb);
    }

    if (rb.ListOn() && limg->IsList())
    {
      sch->AddDep(limg);
      rd->FillRnrScheme(sch, limg->GetElementImgs(), rb);
    }
  }
}

void A_Rnr::crs_self(RnrDriver* rd, RnrScheme* sch)
{
  // Fill self.
  GNS::RnrBits& rb(fImg->GetCI()->fDefRnrCtrl.fRnrBits);
  if (rb.SelfOn())
  {
    rd->FillRnrScheme(sch, this, rb);
  }
}

void A_Rnr::crs_elements(RnrDriver* rd, RnrScheme* sch)
{
  // Fill self as list.
  GNS::RnrBits& rb(fImg->GetCI()->fDefRnrCtrl.fRnrBits);
  if (rb.ListOn() && fImg->IsList())
  {
    rd->FillRnrScheme(sch, fImg->GetElementImgs(), rb);
  }
}

void A_Rnr::CreateRnrScheme(RnrDriver* rd, RnrScheme* sch)
{
  if (sch->bFromRules)
  {
    CreateRnrSchemeFromRules(rd, sch);
    return;
  }
  crs_links(rd, sch);
  crs_self(rd, sch);
  crs_elements(rd, sch);
}

//------------------------------------------------------------------------------

namespace
{
  // Levels of a lens's own pre, draw and post ops and of its elements.
  struct SelfLevels { int fPre, fDraw, fPost, fElements; };

  SelfLevels self_levels(RnrRules::SelfKind_e kind)
  {
    switch (kind)
    {
      case RnrRules::SK_ChildrenFirst: return { 2, 4, 6, 3 };
      case RnrRules::SK_Mod:           return { 0, 4, 0, 0 };
      case RnrRules::SK_None:          return { 0, 0, 0, 0 };
      case RnrRules::SK_FrameOnly:     return { 2, 0, 6, 5 };
      default:                         return { 2, 4, 6, 5 };
    }
  }

  void add_elements(RnrDriver* rd, RnrScheme* sch, OS::ZGlassImg* img, int level)
  {
    for (OS::ZGlassImg *e : *img->GetElementImgs())
      sch->Add(level, rd->GetRnr(e), RnrOp::K_Call);
  }

  void add_link(RnrDriver* rd, RnrScheme* sch, RnrRules* rules, OS::ZLinkDatum& ld, int children)
  {
    if (rules == 0 || ld.GetToGlass() == 0) return;
    const RnrRules::LinkKind_e kind = rules->GetLinkKind(ld.GetLinkInfo());
    if (kind == RnrRules::LK_None) return;

    OS::ZGlassImg *limg = ld.GetToImg();
    switch (kind)
    {
      case RnrRules::LK_WrapSelf:
        sch->Add(4, rd->GetRnr(limg), RnrOp::K_PreDraw);
        sch->Add(5, rd->GetRnr(limg), RnrOp::K_PostDraw);
        break;
      case RnrRules::LK_WrapAll:
        sch->Add(3, rd->GetRnr(limg), RnrOp::K_PreDraw);
        sch->Add(6, rd->GetRnr(limg), RnrOp::K_PostDraw);
        break;
      case RnrRules::LK_DrawHere:
        sch->Add(children, rd->GetRnr(limg), RnrOp::K_Call);
        break;
      case RnrRules::LK_Instance:
        sch->Add(4, rd->GetRnr(limg), RnrOp::K_Draw);
        [[fallthrough]];
      case RnrRules::LK_DrawElements:
        if (limg->IsList())
        {
          sch->AddDep(limg);
          add_elements(rd, sch, limg, children);
        }
        break;
      default:
        break;
    }
  }
}

void A_Rnr::CreateRnrSchemeFromRules(RnrDriver* rd, RnrScheme* sch)
{
  RnrRules *rules = RnrRules::Find(rd->RefRnrName());

  const SelfLevels sl = self_levels(rules ? rules->GetSelfKind(fImg->GetCI()) : RnrRules::SK_Default);
  const int  children = sl.fElements == 3 ? 3 : 5;
  ZNode     *node     = dynamic_cast<ZNode*>(fImg->fLens);

  // The links of an instanced lens act as this lens's own.
  if (rules)
  {
    for (OS::ZLinkDatum &ld : fImg->fLinkData)
    {
      if (ld.GetToGlass() == 0 || rules->GetLinkKind(ld.GetLinkInfo()) != RnrRules::LK_Instance)
        continue;
      OS::ZGlassImg *timg = ld.GetToImg();
      sch->AddDep(timg);
      for (OS::ZLinkDatum &tld : timg->fLinkData)
        add_link(rd, sch, rules, tld, children);
    }
  }

  // A ZNode's rnr-mod around its draw, its elements or both.
  if (node)
  {
    static GNS::LinkMemberInfo *s_rnr_mod = ZNode::GlassInfo()->FindLinkMemberInfo("RnrMod", false);
    for (OS::ZLinkDatum &ld : fImg->fLinkData)
    {
      if (ld.GetLinkInfo() != s_rnr_mod || ld.GetToGlass() == 0) continue;
      int pre = 0, post = 0;
      if (node->GetModSelf())
      {
        pre  = sl.fDraw ? sl.fDraw : 4;
        post = pre + 1;
      }
      if (node->GetModElements())
      {
        if (pre)
        {
          pre  = std::min(pre,  sl.fElements);
          post = std::max(post, sl.fElements + 1);
        }
        else
        {
          pre  = sl.fElements;
          post = pre + 1;
        }
      }
      if (pre)
      {
        A_Rnr *rm_rnr = rd->GetRnr(ld.GetToImg());
        sch->Add(pre,  rm_rnr, RnrOp::K_PreDraw);
        sch->Add(post, rm_rnr, RnrOp::K_PostDraw);
      }
    }
  }

  for (OS::ZLinkDatum &ld : fImg->fLinkData)
    add_link(rd, sch, rules, ld, children);

  sch->Add(sl.fPre, this, RnrOp::K_PreDraw);
  if (node == 0 || node->GetRnrSelf())
    sch->Add(sl.fDraw, this, RnrOp::K_Draw);
  sch->Add(sl.fPost, this, RnrOp::K_PostDraw);

  if (sl.fElements && (node == 0 || node->GetRnrElements()) && fImg->IsList())
    add_elements(rd, sch, fImg, sl.fElements);
}

/**************************************************************************/
// A_Rnr::Fl_Event

namespace
{
  const char* fl_event_names[] =
  {
    "NO_EVENT",
    "PUSH",
    "RELEASE",
    "ENTER",
    "LEAVE",
    "DRAG",
    "FOCUS",
    "UNFOCUS",
    "KEYDOWN",
    "KEYUP",
    "CLOSE",
    "MOVE",
    "SHORTCUT",
    "DEACTIVATE",
    "ACTIVATE",
    "HIDE",
    "SHOW",
    "PASTE",
    "SELECTIONCLEAR",
    "MOUSEWHEEL",
    "DND_ENTER",
    "DND_DRAG",
    "DND_LEAVE",
    "DND_RELEASE"
  };
}

void A_Rnr::Fl_Event::dump()
{
  printf("%s: key=%d but=%d state=0x%x text='%s' len=%d\n",
	 fl_event_names[fEvent], fKey, fButton, fState,
	 fText.Data(), fText.Length());
}

/**************************************************************************/
// RnrScheme
/**************************************************************************/

void RnrScheme::AddDep(OS::ZGlassImg* img)
{
  if (std::find(fDeps.begin(), fDeps.end(), img) == fDeps.end())
    fDeps.push_back(img);
}

void RnrScheme::Flatten(vRnrOp_t& ops) const
{
  ops.clear();
  for (int l = 1; l <= A_Rnr::sMaxRnrLevel; ++l)
    ops.insert(ops.end(), fLevels[l].begin(), fLevels[l].end());

  const Int_t n = ops.size();
  for (Int_t i = 0; i < n; ++i)
  {
    if (ops[i].fKind != RnrOp::K_PreDraw) continue;
    for (Int_t j = i + 1; j < n; ++j)
    {
      if (ops[j].fKind == RnrOp::K_PostDraw && ops[j].fRnr == ops[i].fRnr && ops[j].fPair < 0)
      {
        ops[i].fPair = j;
        ops[j].fPair = i;
        break;
      }
    }
  }
}

/**************************************************************************/
// RnrProgram
/**************************************************************************/

RnrProgram::DepObserver::~DepObserver()
{
  // The image is dying and takes its views along.
  if (fProg)
  {
    fProg->mDeps.erase(std::find(fProg->mDeps.begin(), fProg->mDeps.end(), this));
    fProg->bDirty = true;
  }
}

void RnrProgram::DepObserver::AbsorbRay(Ray& ray)
{
  if (fProg && (ray.fEyeBits & Ray::EB_StructuralChange))
    fProg->bDirty = true;
}

RnrProgram::~RnrProgram()
{
  for (auto d : mDeps)
  {
    d->fProg = 0;
    delete d;
  }
}

void RnrProgram::Set(RnrDriver* rd, const RnrScheme& sch)
{
  sch.Flatten(fOps);

  bUnpaired = false;
  for (const RnrOp &op : fOps)
  {
    if ((op.fKind != RnrOp::K_PreDraw && op.fKind != RnrOp::K_PostDraw) || op.fPair >= 0)
      continue;
    bUnpaired = true;
    if (rd->CheckMode())
      printf("RnrProgram::Set unpaired %s of %s.\n", op.fKind == RnrOp::K_PreDraw ? "pre" : "post",
             op.fRnr->fImg->fLens->Identify().Data());
  }

  for (auto i = mDeps.begin(); i != mDeps.end(); )
  {
    if (std::find(sch.fDeps.begin(), sch.fDeps.end(), (*i)->fImg) == sch.fDeps.end())
    {
      (*i)->fProg = 0;
      rd->RetireView(*i);
      i = mDeps.erase(i);
    }
    else ++i;
  }
  for (auto img : sch.fDeps)
  {
    if (std::find_if(mDeps.begin(), mDeps.end(),
                     [img](DepObserver* d) { return d->fImg == img; }) == mDeps.end())
      mDeps.push_back(new DepObserver(img, this));
  }

  bDirty = false;
}

bool RnrProgram::Matches(const RnrScheme& sch) const
{
  vRnrOp_t ops;
  sch.Flatten(ops);
  if (ops != fOps || sch.fDeps.size() != mDeps.size())
    return false;
  for (auto img : sch.fDeps)
  {
    if (std::find_if(mDeps.begin(), mDeps.end(),
                     [img](DepObserver* d) { return d->fImg == img; }) == mDeps.end())
      return false;
  }
  return true;
}
