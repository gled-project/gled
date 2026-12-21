// @(#)root/eve7:$Id$
// Authors: Matevz Tadel & Alja Mrak-Tadel: 2006, 2007, 2018

/*************************************************************************
 * Copyright (C) 1995-2019, Rene Brun and Fons Rademakers.               *
 * All rights reserved.                                                  *
 *                                                                       *
 * For the licensing terms see $ROOTSYS/LICENSE.                         *
 * For the list of contributors see $ROOTSYS/README/CREDITS.             *
 *************************************************************************/
// Copied from ROOT 8eb33269931, graf3d/eve7, without the JSON and blob writers (WriteJson, GetBinarySize, Write).

#include "REveRenderData.h"
#include <Gled/GledTypes.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace gled;

/** \class REveRenderData
\ingroup REve
Render data of an element: `rnr_func`, the name under which the client
registers the maker class that draws it, and a list of tagged entries.

An entry is a typed array of `count` items of `item_size` elements each, with
a role saying what the client does with it: a vertex attribute, a per-instance
array, an index buffer or opaque data. An entry may be held in a texture,
AsTexture().
*/

namespace {

const Exc_t &RDException()
{
   static const Exc_t eh("REveRenderData ");
   return eh;
}

} // namespace

////////////////////////////////////////////////////////////////////////////////
/// Size in bytes of one element of type t.

int REveRenderData::SizeOf(EType t)
{
   switch (t) {
   case EType::kF32:
   case EType::kU32:
   case EType::kI32: return 4;
   case EType::kU16:
   case EType::kI16: return 2;
   case EType::kU8:
   case EType::kI8: return 1;
   }
   return 0;
}

const char *REveRenderData::Name(EType t)
{
   switch (t) {
   case EType::kF32: return "f32";
   case EType::kU32: return "u32";
   case EType::kI32: return "i32";
   case EType::kU16: return "u16";
   case EType::kI16: return "i16";
   case EType::kU8: return "u8";
   case EType::kI8: return "i8";
   }
   return "";
}

const char *REveRenderData::Name(ERole r)
{
   switch (r) {
   case ERole::kVertex: return "vertex";
   case ERole::kInstance: return "instance";
   case ERole::kIndex: return "index";
   case ERole::kData: return "data";
   }
   return "";
}

const char *REveRenderData::Name(EPrim p)
{
   switch (p) {
   case EPrim::kNone: return "";
   case EPrim::kPoints: return "points";
   case EPrim::kLines: return "lines";
   case EPrim::kLineStrip: return "line_strip";
   case EPrim::kLineLoop: return "line_loop";
   case EPrim::kTriangles: return "triangles";
   }
   return "";
}

const char *REveRenderData::Name(ETexFormat f)
{
   switch (f) {
   case ETexFormat::kNone: return "";
   case ETexFormat::kR32F: return "r32f";
   case ETexFormat::kRGBA32F: return "rgba32f";
   case ETexFormat::kRGBA16F: return "rgba16f";
   case ETexFormat::kR32UI: return "r32ui";
   case ETexFormat::kRGBA32I: return "rgba32i";
   case ETexFormat::kRGBA8: return "rgba8";
   case ETexFormat::kR8: return "r8";
   }
   return "";
}

////////////////////////////////////////////////////////////////////////////////
/// Number of components of one texel of format f.

int REveRenderData::TexelComps(ETexFormat f)
{
   switch (f) {
   case ETexFormat::kR32F:
   case ETexFormat::kR32UI:
   case ETexFormat::kR8: return 1;
   case ETexFormat::kRGBA32F:
   case ETexFormat::kRGBA16F:
   case ETexFormat::kRGBA32I:
   case ETexFormat::kRGBA8: return 4;
   case ETexFormat::kNone: return 0;
   }
   return 0;
}

//==============================================================================
// REveRenderData::Entry
//==============================================================================

void REveRenderData::Entry::CheckType(EType t) const
{
   if (t != fType)
      throw RDException() + "entry '" + fTag + "' holds " + Name(fType) + ", not " + Name(t);
}

void REveRenderData::Entry::CheckAppend() const
{
   if (fTexFormat != ETexFormat::kNone)
      throw RDException() + "entry '" + fTag + "' is already a texture, it takes no more data";
}

////////////////////////////////////////////////////////////////////////////////
/// Append n_bytes of storage and return where they start.

std::byte *REveRenderData::Entry::Grow(size_t n_bytes)
{
   CheckAppend();
   const size_t old = fData.size();
   fData.resize(old + n_bytes);
   fNElements += n_bytes / SizeOf(fType);
   return fData.data() + old;
}

////////////////////////////////////////////////////////////////////////////////
/// Reserve storage for n_items items of the item size.

REveRenderData::Entry &REveRenderData::Entry::Reserve(size_t n_items)
{
   fData.reserve(n_items * fItemSize * SizeOf(fType));
   return *this;
}

////////////////////////////////////////////////////////////////////////////////
/// Add a draw range of count items from start.

REveRenderData::Entry &REveRenderData::Entry::Range(UInt_t start, UInt_t count)
{
   fRanges.emplace_back(start, count);
   return *this;
}

////////////////////////////////////////////////////////////////////////////////
/// Resize to n elements; new elements are zero.

REveRenderData::Entry &REveRenderData::Entry::ResizeElements(size_t n)
{
   CheckAppend();
   fData.resize(n * SizeOf(fType));
   fNElements = n;
   return *this;
}

////////////////////////////////////////////////////////////////////////////////
/// Hold the entry in a texture of format f. The texture is w x h texels from
/// CalcTextureSize(), the width a multiple of texels_per_item, and the data is
/// zero-padded to fill it. The role becomes kInstance.

REveRenderData::Entry &REveRenderData::Entry::AsTexture(ETexFormat f, int texels_per_item)
{
   const int tc = TexelComps(f);
   if (tc == 0)
      throw RDException() + "entry '" + fTag + "': AsTexture() needs a texture format";

   bool ok = false;
   switch (f) {
   case ETexFormat::kR32F:
   case ETexFormat::kRGBA32F: ok = fType == EType::kF32; break;
   case ETexFormat::kRGBA16F: ok = fType == EType::kF32; break;
   case ETexFormat::kR32UI: ok = fType == EType::kU32; break;
   case ETexFormat::kRGBA32I: ok = fType == EType::kI32; break;
   case ETexFormat::kRGBA8:
   case ETexFormat::kR8: ok = fType == EType::kU8; break;
   case ETexFormat::kNone: break;
   }
   if (!ok)
      throw RDException() + "entry '" + fTag + "': texture format " + Name(f) + " does not take " + Name(fType);
   if (texels_per_item < 1)
      texels_per_item = 1;

   const int n_texels = (int)((fNElements + tc - 1) / tc);
   CalcTextureSize(n_texels, texels_per_item, fTexW, fTexH);
   fTexFormat = f;
   fData.resize((size_t)fTexW * fTexH * tc * SizeOf(fType));
   fRole = ERole::kInstance;
   return *this;
}

//==============================================================================
// REveRenderData
//==============================================================================

////////////////////////////////////////////////////////////////////////////////
/// Create an entry. Tags are unique per element.

REveRenderData::Entry &REveRenderData::NewEntry(std::string_view tag, EType type, int item_size)
{
   if (Find(tag))
      throw RDException() + "entry '" + std::string(tag) + "' exists already";
   if (item_size < 1)
      throw RDException() + "entry '" + std::string(tag) + "' needs an item size of at least one";
   return fEntries.emplace_back(tag, type, item_size);
}

REveRenderData::Entry *REveRenderData::Find(std::string_view tag)
{
   for (auto &e : fEntries)
      if (e.fTag == tag)
         return &e;
   return nullptr;
}

const REveRenderData::Entry *REveRenderData::Find(std::string_view tag) const
{
   for (auto &e : fEntries)
      if (e.fTag == tag)
         return &e;
   return nullptr;
}

/////////////////////////////////////////////////////////////////////////////////////////
/// Calculate texture dimensions to hold nel elements with given alignment on x axis.
/// Static function.
///
/// Implementation could be improved -- now it simply goes for near-square-root(size)
/// dimensions that satisfy the alignment requirement.

void REveRenderData::CalcTextureSize(int nel, int align, int &sx, int &sy)
{
   if (nel <= 0) { sx = sy = 0; return; }

   sx = (int) std::ceil(std::sqrt(nel));
   int rx = sx % align;
   if (rx > 0) sx += align - rx;
   sy = nel / sx;
   if (nel % sx > 0) sy += 1;
}

////////////////////////////////////////////////////////////////////////////////
/// The box of the positions, found again when stamp differs from the last.

bool REveRenderData::CtrExtBox(ULong64_t stamp, Float_t ctr_ext[6]) const
{
   if (fCtrExtFound < 0 || stamp != fCtrExtStamp) {
      fCtrExtStamp = stamp;
      fCtrExtFound = 0;
      const Entry *pos = Find("pos");
      if (pos && pos->GetType() == EType::kF32 && pos->GetItemSize() == 3 && pos->Count() > 0) {
         const Float_t *p = reinterpret_cast<const Float_t *>(pos->RawData());
         Float_t lo[3], hi[3];
         for (int k = 0; k < 3; ++k)
            lo[k] = hi[k] = p[k];
         for (size_t i = 1; i < pos->Count(); ++i) {
            for (int k = 0; k < 3; ++k) {
               lo[k] = std::min(lo[k], p[3 * i + k]);
               hi[k] = std::max(hi[k], p[3 * i + k]);
            }
         }
         for (int k = 0; k < 3; ++k) {
            fCtrExt[k] = 0.5f * (lo[k] + hi[k]);
            fCtrExt[3 + k] = 0.5f * (hi[k] - lo[k]);
         }
         fCtrExtFound = 1;
      }
   }
   std::copy(fCtrExt, fCtrExt + 6, ctr_ext);
   return fCtrExtFound == 1;
}
