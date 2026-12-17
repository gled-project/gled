// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "TringuRep_GL_Rnr.h"
#include <Glasses/Extendio.h>
#include "Glasses/ExtendioSpiritio.h"
#include <Glasses/ExtendioExplosion.h>
#include <Glasses/TSPupilInfo.h>
#include <Glasses/Tringula.h>
#include <Glasses/TriMesh.h>
#include <RnrBase/RnrDriver.h>
#include <RnrBase/Renderable.h>
#include <Rnr/GL/TringTvor_GL_Rnr.h>

#include <Eye/Eye.h>

#include <Glasses/AlBuffer.h>
#include <Glasses/AlSource.h>
#include <Glasses/ZQueen.h>
#include <Glasses/ZHashList.h>

#include <GL/glew.h>

#include <cstdlib>

using namespace gled;

#define PARENT ZNode_GL_Rnr

//==============================================================================

TringuRep_GL_Rnr::TringuRep_GL_Rnr(TringuRep* idol) :
  ZNode_GL_Rnr(idol),
  mTringuRep(idol),
  mTringulaSpy(0),
  mTTvorRnr(0),
  mTTvor(0),
  mPatchStamp(0),
  mTringulaStamp(0),
  mMeshTvor(0), mMeshNVerts(0), mMeshNTrings(0), mMeshPatchStamp(0), mMeshStampTring(0), mMeshTringulaStampTring(0),
  mMeshTriMeshStampTring(0),
  mMeshStamp(0), bMeshSmooth(false),
  mSoundDir(0)
{}

TringuRep_GL_Rnr::~TringuRep_GL_Rnr()
{
  delete mTTvorRnr;
  delete mTringulaSpy;
}

void TringuRep_GL_Rnr::SetImg(OptoStructs::ZGlassImg* newimg)
{
  PARENT::SetImg(newimg);
  mTringulaSpy = new TringulaSpy(fImg->fEye->DemanglePtr(mTringuRep->GetTringula()), this); 
  mSoundDir = dynamic_cast<AList*>(mTringuRep->GetQueen()->FindLensByPath("var/sounds"));
}

// In principle also need AbsorbRay() to check if Tringula link changes.
// This should not really happen, but then again, it might.
// Then also check for null tringula link.


AlBuffer* TringuRep_GL_Rnr::find_sound(const TString& effect)
{
  return (AlBuffer*) mSoundDir->GetElementByName(effect);
}

//==============================================================================

void TringuRep_GL_Rnr::CreateRnrScheme(RnrDriver* rd, RnrScheme* sch)
{
  PARENT::CreateRnrScheme(rd, sch);

  // Tringula's lists are called after the terrain's draw op, also at level 4,
  // and only when the terrain is drawn.
  OptoStructs::ZLinkDatum *ld   = fImg->GetLinkDatum("Tringula");
  OptoStructs::ZGlassImg  *timg = ld && ld->GetToGlass() ? ld->GetToImg() : 0;
  if (timg == 0 || ! mTringuRep->GetRnrSelf())
    return;

  sch->AddDep(timg);
  static const char* const lists[] =
    { "Statos", "Dynos", "Flyers", "LandMarks", "Tubes", "Explosions" };
  for (const char* name : lists)
  {
    OptoStructs::ZLinkDatum *l = timg->GetLinkDatum(name);
    if (l && l->GetToGlass())
      sch->Add(4, rd->GetRnr(l->GetToImg()), RnrOp::K_Call);
  }
}

//void TringuRep_GL_Rnr::PreDraw(RnrDriver* rd) {}

void TringuRep_GL_Rnr::Draw(RnrDriver* rd)
{
  TringuRep &TR = * mTringuRep;
  Tringula  &T  = * TR.GetTringula();
  TringTvor *TT = T.GetMesh()->GetTTvor();

  if (TT != mTTvor || TT->mPatchStamp != mPatchStamp || T.GetStampReqTring() != mTringulaStamp)
  {
    Triangulate(rd);
    bRebuildDL = true;
  }

  {
    GL_Capability_Switch light(GL_LIGHTING, *TR.mLightField == 0);
    GL_Enum_Holder       shade(GL_SHADE_MODEL, TR.bSmoothShading ? GL_SMOOTH : GL_FLAT, glShadeModel);

    // Culled patches change every frame, so no display list.
    if (TT->HasPatches())
      Render(rd);
    else
      PARENT::Draw(rd);
  }

  // Tringula's extendios, tubes and explosions are call ops of the program,
  // after this draw; see CreateRnrScheme().

  // Render selected Extendios.
  TSPupilInfo &PI = * TR.GetPupilInfo();
  ZList *sel = PI.GetSelection();
  if (sel && ! sel->IsEmpty())
  {
    GL_Capability_Switch ligt_off(GL_LIGHTING, false);
    GL_Float_Holder      fat_line(GL_LINE_WIDTH, 2, glLineWidth);
    glColor3fv(PI.PtrSelectionColor()->array());

    AList::Stepper<> stepper(sel);
    while (stepper.step())
    {
      Extendio* ext = (Extendio*) *stepper;
      glPushMatrix();
      glMultMatrixf(ext->RefLastTrans().Array());
      TringTvor_GL_Rnr::RenderCEBBox(ext->GetMesh()->GetTTvor()->mCtrExtBox, 1.01f, false);
      glPopMatrix();
    }
  }

  move_sounds(rd);
}

bool TringuRep_GL_Rnr::Fabricate(RnrDriver* rd)
{
  TringuRep   &TR = * mTringuRep;
  Tringula    *T  = TR.GetTringula();
  TringTvor   *TT = T && T->GetMesh() ? T->GetMesh()->GetTTvor() : 0;
  TSPupilInfo *PI = TR.GetPupilInfo();
  ZList       *sel = PI ? PI->GetSelection() : 0;
  // The selection's boxes and triangle strips are drawn the old way.
  if ( ! TT || ! PI || (sel && ! sel->IsEmpty()) || (TR.bTringStrips && TT->HasTrianlgeStrips()))
    return false;
  // Without a light field Draw lights the terrain, whatever the render state says.
  if (*TR.mLightField == 0 && ! rd->LightingOn()) return false;

  if (TT != mMeshTvor || TT->mNVerts != mMeshNVerts || TT->mNTrings != mMeshNTrings ||
      TT->mPatchStamp != mMeshPatchStamp || TR.GetStampReqTring() != mMeshStampTring ||
      T->GetStampReqTring() != mMeshTringulaStampTring ||
      T->GetMesh()->GetStampReqTring() != mMeshTriMeshStampTring || TR.bSmoothShading != bMeshSmooth)
  {
    // The mesh is refilled in place, where an open instanced draw may name it.
    if (mMesh) rd->FlushBatch();
    make_mesh(TT);
  }
  if (mMeshStamp == 0) return false;

  Renderable rable(mMesh.get(), Renderable::K_LitTriangles, this);
  rable.fMeshStamp = mMeshStamp;
  rable.fShade   = TR.bSmoothShading ? Renderable::S_Smooth : Renderable::S_Flat;
  rable.bUnlit   = *TR.mLightField != 0;
  Int_t n_culled = 0;
  if (TT->HasPatches())
  {
    static const UInt_t s_none[2] = { 0, 0 };
    n_culled = mMeshTvorRnr->SelectPatches(rd, mVisPatches, TR.Identify(), rd->BackFacesCulled());
    mMeshTvorRnr->PatchRuns(mVisPatches, mMeshRuns, false);
    mMeshRanges.clear();
    for (const std::array<Int_t, 4> &r : mMeshRuns)
    {
      if (r[1] <= 0) continue;
      mMeshRanges.push_back(3 * r[0]);
      mMeshRanges.push_back(3 * r[1]);
    }
    rable.fRanges = mMeshRanges.empty() ? s_none : mMeshRanges.data();
    rable.fNRanges = mMeshRanges.size() / 2;
  }
  if ( ! rd->SubmitRenderable(rable)) return false;
  rd->AddCulledParts(n_culled);

  move_sounds(rd);
  return true;
}

void TringuRep_GL_Rnr::make_mesh(TringTvor* TT)
{
  TringuRep &TR = * mTringuRep;
  mMeshTvor          = TT;
  mMeshNVerts        = TT->mNVerts;
  mMeshNTrings       = TT->mNTrings;
  mMeshPatchStamp    = TT->mPatchStamp;
  mMeshStampTring    = TR.GetStampReqTring();
  mMeshTringulaStampTring = TR.GetTringula()->GetStampReqTring();
  mMeshTriMeshStampTring = TR.GetTringula()->GetMesh()->GetStampReqTring();
  bMeshSmooth        = TR.bSmoothShading;
  mMeshStamp         = 0;

  mMeshTvorRnr.reset(new TringTvor_GL_Rnr(TT));
  TringTvor_GL_Rnr::Arrays a;
  try
  {
    setup_tvor_rnr(*mMeshTvorRnr);
  }
  catch (Exc_t&)
  {
    return;
  }
  if ( ! mMeshTvorRnr->MakeArrays(a, false) || a.fCol.empty()) return;
  if ( ! mMesh) mMesh.reset(new REveRenderData("TringuRep"));
  TringTvor_GL_Rnr::FillMesh(*mMesh, a);
  mMeshStamp = NewMeshStamp();
}

void TringuRep_GL_Rnr::move_sounds(RnrDriver* rd)
{
  TSPupilInfo &PI = * mTringuRep->GetPupilInfo();

  // Handle Extendio sound-effects.
  {
    hExt2AlSrc_i i = mExtendioSounds.begin();
    while (i != mExtendioSounds.end())
    {
      if (i->second->IsPlaying())
      {
        i->second->ref_trans().SetFromArray(i->first->RefLastTrans());
        i->second->MarkStampReqTrans();
        rd->Render(rd->GetLensRnr(i->second));
        ++i;
      }
      else
      {
        hExt2AlSrc_i j = i;
        ++i;
        PI.RelinquishAlSource(j->second);
        mExtendioSounds.erase(j);
      }
    }
  }
}

//void TringuRep_GL_Rnr::PostDraw(RnrDriver* rd) {}

void TringuRep_GL_Rnr::Triangulate(RnrDriver* rd)
{
  // called when tring-stamp changes
  // setup tvor rnr here

  TringuRep &TR = * mTringuRep;
  Tringula  &T  = * TR.GetTringula();

  delete mTTvorRnr;
  mTTvorRnr = new TringTvor_GL_Rnr(T.GetMesh()->GetTTvor());
  mTTvor      = T.GetMesh()->GetTTvor();
  mPatchStamp = mTTvor->mPatchStamp;
  mTringulaStamp = T.GetStampReqTring();

  const TringTvor &TT = * T.GetMesh()->GetTTvor();
  const char *stats = getenv("GLED_RNR_STATS");
  if (TT.HasPatches() && stats && atoi(stats) > 0)
  {
    Double_t sum = 0;
    for (auto &p : TT.mPatches) sum += p.fConeSin;
    printf("TringuRep_GL_Rnr::Triangulate %d patches, mean %.0f faces, mean cone sine %.2f\n",
           (Int_t) TT.mPatches.size(), (Double_t) TT.mNTrings / TT.mPatches.size(),
           sum / TT.mPatches.size());
  }
  setup_tvor_rnr(*mTTvorRnr);
  mTTvorRnr->BuildBuffers();
}

void TringuRep_GL_Rnr::setup_tvor_rnr(TringTvor_GL_Rnr& r)
{
  TringuRep &TR = * mTringuRep;

  r.BeginSetup();

  if (TR.bSmoothShading)
  {
    r.SetupStandardSmooth();
    r.SetColorArray(TringTvor::M_PerVertex, TR.GetVertexColorArray());
  }
  else
  {
    r.SetupStandardFlat();
    r.SetColorArray(TringTvor::M_PerTriangle, TR.GetTriangleColorArray());
  }

  if (TR.bTringStrips)
  {
    r.RequestTriangleStrips();
  }

  r.EndSetup();
}

void TringuRep_GL_Rnr::Render(RnrDriver* rd)
{
  mTTvorRnr->BeginRender();
  if (mTringuRep->GetTringula()->GetMesh()->GetTTvor()->HasPatches())
  {
    mTTvorRnr->SelectVisiblePatches(rd, mVisPatches, mTringuRep->Identify());
    mTTvorRnr->RenderPatches(mVisPatches);
  }
  else
  {
    mTTvorRnr->Render();
  }
  mTTvorRnr->EndRender();
}

//==============================================================================

void TringuRep_GL_Rnr::ExtendioExploding(Extendio* ext, ExtendioExplosion* exp)
{
  static const Exc_t _eh("TringuRep_GL_Rnr::ExtendioExploding ");

  // printf("%sextendio %s, explosion %s.\n", _eh.Data(), ext->Identify().Data(), exp->Identify().Data());

  // Need to do better:
  AlBuffer *buf = find_sound("BigExplosion");
  if (!buf)
    throw _eh + "explode buffer not found.";

  // Check if pupil is visible / has focus !!!

  TSPupilInfo &PI  = * mTringuRep->GetPupilInfo();
  AlSource    *src = PI.AcquireAlSource();
  if (src)
  {
    src->ref_trans().SetFromArray(ext->RefLastTrans());
    src->QueueBuffer(buf);
    src->SetPitch(buf->GetDuration() / exp->GetExplodeDuration());
    src->Play();
    mExtendioSounds.insert(std::make_pair(ext, src));
  }

  // This should really go somewhere else -- in TringuRep and in TSPupilInfo.
  // Tringula needs to do direct notification about Extendio destruction
  // to TringuRep -> which can then pass stuf to TSPupilInfo.
  //
  // Normal camera should probably switch to somewhere above the dying extendio.
  {
    GLensWriteHolder lck(&PI);
    ExtendioSpiritio *es = dynamic_cast<ExtendioSpiritio*>(PI.GetCurrentSpiritio());
    if (es && es->GetExtendio() == ext)
      PI.SetCurrentSpiritio(0);

    if (PI.GetSelection()->Has(ext))
    {
      PI.SelectTopMenuByName("MainMenu");
      PI.GetSelection()->Remove(ext);
    }
  }
}

void TringuRep_GL_Rnr::ExtendioDying(Extendio* ext)
{
  // printf("TringuRep_GL_Rnr::ExtendioDying %s.\n", ext->Identify().Data());

  TSPupilInfo  &PI = * mTringuRep->GetPupilInfo();
  hExt2AlSrc_ip ip = mExtendioSounds.equal_range(ext);
  for (hExt2AlSrc_i i = ip.first; i != ip.second; ++i)
  {
    PI.RelinquishAlSource(i->second);
  }
  mExtendioSounds.erase(ip.first, ip.second);
}

void TringuRep_GL_Rnr::ExtendioSound(Extendio* ext, const TString& effect)
{
  static const Exc_t _eh("TringuRep_GL_Rnr::ExtendioSound ");

  // printf("%sNew sound for %s, %s\n", _eh.Data(), ext->Identify().Data(), effect.Data());

  AlBuffer *buf = find_sound(effect);
  if (!buf)
    throw _eh + "explode buffer not found.";

  // Check if pupil is visible / has focus !!!

  TSPupilInfo &PI  = * mTringuRep->GetPupilInfo();
  AlSource    *src = PI.AcquireAlSource();
  if (src)
  {
    src->ref_trans().SetFromArray(ext->RefLastTrans());
    src->QueueBuffer(buf);
    // src->SetPitch(buf->GetDuration() / exp->GetExplodeDuration());
    src->Play();
    mExtendioSounds.insert(std::make_pair(ext, src));
  }
}


//==============================================================================
// TringulaSpy
//==============================================================================

TringuRep_GL_Rnr::TringulaSpy::TringulaSpy(OptoStructs::ZGlassImg* i, TringuRep_GL_Rnr* m) :
  OptoStructs::A_View(i), mMaster(m)
{}

TringuRep_GL_Rnr::TringulaSpy::~TringulaSpy()
{
  mMaster->mTringulaSpy = 0;
}

void TringuRep_GL_Rnr::TringulaSpy::AbsorbRay(Ray& ray)
{
  if (ray.fRQN < RayNS::RQN_user_0)
    return;

  // The handlers lock the pupil info and its lists, so they run right after this ray, outside the Tringula's lock.
  Eye              *eye = fImg->fEye;
  TringuRep_GL_Rnr *m   = mMaster;
  switch (ray.fRQN)
  {
    case Tringula::PRQN_extendio_exploding:
    {
      TBuffer &b = ray.LockCustomBuffer();
      ID_t extid = GledNS::ReadLensID(b);
      ID_t expid = GledNS::ReadLensID(b);
      ray.UnlockCustomBuffer();

      eye->AfterRay([=]()
      {
        Extendio *ext = dynamic_cast<Extendio*>(eye->DemangleID2Lens(extid));
        ExtendioExplosion *exp = dynamic_cast<ExtendioExplosion*>(eye->DemangleID2Lens(expid));
        m->ExtendioExploding(ext, exp);
      });
      break;
    }
    case Tringula::PRQN_extendio_dying:
    {
      TBuffer &b = ray.LockCustomBuffer();
      ID_t extid = GledNS::ReadLensID(b);
      ray.UnlockCustomBuffer();

      eye->AfterRay([=]()
      {
        Extendio *ext = dynamic_cast<Extendio*>(eye->DemangleID2Lens(extid));
        m->ExtendioDying(ext);
      });
      break;
    }
    case Tringula::PRQN_extendio_sound:
    {
      TString effect;
      TBuffer &b = ray.LockCustomBuffer();
      ID_t extid = GledNS::ReadLensID(b);
      b >> effect;
      ray.UnlockCustomBuffer();

      eye->AfterRay([=]()
      {
        Extendio *ext = dynamic_cast<Extendio*>(eye->DemangleID2Lens(extid));
        m->ExtendioSound(ext, effect);
      });
      break;
    }
    default:
      break;
  }
}
