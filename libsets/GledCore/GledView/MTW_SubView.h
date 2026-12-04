// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_MTW_SubView_H
#define GledCore_MTW_SubView_H

#include <Gled/GledTypes.h>
#include <Gled/GledNS.h>
#include <GledView/GledViewNS.h>

#include <FL/Fl_Group.H>

class Fl_Widget;

namespace gled {

class Eye;
class MTW_SubView; class MTW_View;

namespace OptoStructs {
  class ZLinkDatum;
}

struct MTW_Widths
{
  int   full, weed, label;
  MTW_Widths(int i=0, int j=0, int k=0) : full(i), weed(j), label(k) {}
  MTW_Widths& operator+=(MTW_Widths& r);
};

struct MTW_Vertical_Stats {
  int           fMaxFullW, fMaxGreedyJoinW;
  int           fMaxOutsideLabeledW, fMaxLabelW;
  bool          bRightLabelPair;
  MTW_Widths    fUse;

  MTW_Vertical_Stats();
  void Consolidate(float max_align_grow, float max_join_grow);
  void Dump();
};

struct MTW_Weed {
  Fl_Widget*                    fWeed;
  GledViewNS::WeedInfo*         fWeedInfo;

  MTW_Weed(Fl_Widget* wee, GledViewNS::WeedInfo* wi) :
    fWeed(wee), fWeedInfo(wi) {}
  MTW_Widths GetWidths(int cell_w);
};

typedef std::list<MTW_Weed>                     lMTW_Weed_t;
typedef std::list<MTW_Weed>::iterator   lMTW_Weed_i;

/**************************************************************************/
// MTW_SubView
/**************************************************************************/

class MTW_SubView : public Fl_Group
{
protected:
  GledNS::ClassInfo*    mClassInfo; // X{g}
  MTW_View*             mView;      // Access to ZGlassImg, Eye
  lMTW_Weed_t           mWeeds;     // X{r}
  lMTW_Weed_t           mDataWeeds; // X{r}
  lMTW_Weed_t           mLinkWeeds; // X{r}

  static const Text_t* sTextorTooltip;

public:
  MTW_SubView(GledNS::ClassInfo* ci, MTW_View* v);
  virtual ~MTW_SubView();

  Fl_Widget* CreateWeed(GledViewNS::WeedInfo* wi);

  void Update();
  void UpdateDataWeeds();
  void UpdateLinkWeeds();

  void SetUpdateTimer();
  void RemoveUpdateTimer();
  static void UpdateFromTimer_s(MTW_SubView* v);

  void BuildFromList(GledViewNS::lpWeedInfo_t& l, bool show_links);
  void UpdateVerticalStats(MTW_Vertical_Stats& vs, int cell_w);
  int  ResizeByVerticalStats(MTW_Vertical_Stats& vs, int cell_w);

  OptoStructs::ZLinkDatum* GrepLinkDatum(const TString& link_fqn);
  MTW_View* GetView() { return mView; }

  static const int MinLabelWidth;

#include "MTW_SubView.h7"
}; // endclass MTW_SubView

} // endnamespace gled

#endif
