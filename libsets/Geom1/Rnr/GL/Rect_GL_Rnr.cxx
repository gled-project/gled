// $#Header$
#include "Rect_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/ResExtensa.h>
#include "GL/glew.h"

#include <bit>
#include <map>
#include <mutex>

using namespace gled;

namespace gled
{
  // The lines of one rect shape, shared by all rects of that shape in all Eyes.
  struct RectRexMesh
  {
    std::array<UInt_t, 4> fKey;
    REveRenderData        fMesh { "Rect" };
    TimeStamp_t           fStamp = 0;
  };
}

namespace
{
  typedef std::array<UInt_t, 4> Key_t;

  // Never destroyed: renderers that outlive the statics at exit still release their meshes.
  std::mutex&                                  meshes_mutex() { static auto *m = new std::mutex; return *m; }
  std::map<Key_t, std::weak_ptr<RectRexMesh>>& meshes()
  { static auto *m = new std::map<Key_t, std::weak_ptr<RectRexMesh>>; return *m; }

  // Builds the vertices Draw emits, computed in the same floats, as GL_LINES with the normal (0, 0, 1).
  void rect_mesh(REveRenderData& rd, Short_t us, Short_t vs, Float_t ulen, Float_t vlen)
  {
    typedef REveRenderData RD;
    RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex).Prim(RD::EPrim::kLines);
    RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    auto vertex = [&](Float_t x, Float_t y) { pos.Push(x, y, 0.0f); nrm.Push(0.0f, 0.0f, 1.0f); };
    const Float_t mX = 0.5*ulen, mY = 0.5*vlen;
    if (us) {
      Float_t step = ulen/us, u = -mX;
      for (Short_t i = 0; i <= us; ++i) { vertex(u, -mY); vertex(u, mY); u += step; }
    }
    if (vs) {
      Float_t step = vlen/vs, v = -mY;
      for (Short_t i = 0; i <= vs; ++i) { vertex(-mX, v); vertex(mX, v); v += step; }
    }
  }

  // Returns the shared mesh of the key and builds it when no rect holds one. The map entry is erased when the last
  // rect that holds the mesh lets it go.
  std::shared_ptr<RectRexMesh> rex_mesh(const Key_t& key, Short_t us, Short_t vs, Float_t ulen, Float_t vlen)
  {
    std::lock_guard<std::mutex>   lock(meshes_mutex());
    std::weak_ptr<RectRexMesh>   &w = meshes()[key];
    std::shared_ptr<RectRexMesh>  m = w.lock();
    if (m) return m;
    m.reset(new RectRexMesh, [](RectRexMesh* x)
    {
      {
        std::lock_guard<std::mutex> lock(meshes_mutex());
        auto i = meshes().find(x->fKey);
        if (i != meshes().end() && i->second.expired()) meshes().erase(i);
      }
      delete x;
    });
    m->fKey = key;
    rect_mesh(m->fMesh, us, vs, ulen, vlen);
    m->fStamp = NewMeshStamp();
    w = m;
    return m;
  }
}

void Rect_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which lets go first.
  bRexSafe = true;
  mRexKey.fill(0);
}


void Rect_GL_Rnr::Draw(RnrDriver* rd)
{
  if(mRect->mWidth <= 0) return;

  glPushAttrib(GL_LINE_BIT | GL_COLOR_BUFFER_BIT);
  glPushMatrix();

  // Strips
  rd->GL()->LineWidth(mRect->mWidth);
  rd->GL()->Color(mRect->mColor);
  // Lit lines take the plane's normal, not whatever the draw before left current.
  glNormal3f(0, 0, 1);
  glBegin(GL_LINES);
  const Float_t mX = 0.5*mRect->mULen, mY = 0.5*mRect->mVLen;
  if(mRect->mUStrips) {
    Float_t step=mRect->mULen/mRect->mUStrips, u=-mX;
    for(Short_t i=0; i<=mRect->mUStrips; ++i) {
      glVertex3f(u, -mY, 0); glVertex3f(u, mY, 0);
      u += step;
    }
  }
  if(mRect->mVStrips) {
    Float_t step=mRect->mVLen/mRect->mVStrips, v=-mY;
    for(Short_t i=0; i<=mRect->mVStrips; ++i) {
      glVertex3f(-mX, v, 0); glVertex3f(mX, v, 0);
      v += step;
    }
  }
  glEnd();

  glPopMatrix();
  glPopAttrib();
}

bool Rect_GL_Rnr::Fabricate(RnrDriver* rd)
{
  Rect &R = *mRect;
  // Draw draws nothing for a width of 0 or less, and neither does this.
  if (R.mWidth <= 0) return true;
  auto bits = [](Float_t f) { return std::bit_cast<UInt_t>(f); };
  const Key_t key { (UInt_t) R.mUStrips, (UInt_t) R.mVStrips, bits(R.mULen), bits(R.mVLen) };
  if ( ! mRexMesh || key != mRexKey)
  {
    // Let go first: an open row may still point at the old mesh, which is freed when this rect held it last.
    rd->ReleaseRex();
    mRexMesh = rex_mesh(key, R.mUStrips, R.mVStrips, R.mULen, R.mVLen);
    mRexKey  = key;
  }
  if (mRexMesh->fMesh.Find("pos")->Count() == 0) return true;
  ResExtensa rex(&mRexMesh->fMesh, ResExtensa::K_LitTriangles, this);
  rex.fMeshStamp = mRexMesh->fStamp;
  rex.fColor     = R.mColor;
  rex.fLineWidth = R.mWidth;
  return rd->DrawResExtensa(rex);
}
