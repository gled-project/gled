// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_Memoria_H
#define GledCore_Memoria_H

#include <Stones/Impressio.h>

#include <deque>
#include <memory>

namespace gled {

// The last impressios, the newest at the back. They are shared, never changed,
// and forgotten once older than the span.
class Memoria
{
public:
  typedef std::shared_ptr<const Impressio> Ptr;

private:
  std::deque<Ptr> mImpressios;
  Double_t        mSpan;

public:
  Memoria(Double_t span=6) : mSpan(span) {}

  void Remember(const Ptr& imp)
  {
    mImpressios.push_back(imp);
    while (mImpressios.front()->fTime < imp->fTime - mSpan) mImpressios.pop_front();
  }

  const std::deque<Ptr>& Impressios() const { return mImpressios; }
  Ptr      Now()  const { return mImpressios.empty() ? Ptr() : mImpressios.back(); }
  Double_t Span() const { return mSpan; }
};

} // endnamespace gled

#endif
