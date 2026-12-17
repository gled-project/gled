// $#Header$
#include "Board_GL_Rnr.h"
#include "ZImage_GL_Rnr.h"
#include <Rnr/GL/GLRnrDriver.h>
#include <RnrBase/Renderable.h>

#include <bit>
#include <map>
#include <mutex>

using namespace gled;

namespace gled
{
  // The triangles of one shape of board, for the boards of that shape in all Eyes.
  struct BoardMesh
  {
    std::array<UInt_t, 9> fKey;
    REveRenderData        fMesh { "Board" };
    TimeStamp_t           fStamp = 0;
  };
}

namespace
{
  typedef std::array<UInt_t, 9> Key_t;

  // Never destroyed: renderers that outlive the statics at exit still release their meshes.
  std::mutex&                                   meshes_mutex() { static auto *m = new std::mutex; return *m; }
  std::map<Key_t, std::weak_ptr<BoardMesh>>& meshes()
  { static auto *m = new std::map<Key_t, std::weak_ptr<BoardMesh>>; return *m; }

  // The members of a board that its mesh is made from.
  struct Shape { Int_t mUDivs, mVDivs; Float_t mULen, mVLen, mTexX0, mTexY0, mTexX1, mTexY1; };

  // Render's vertices in its floats. A single quad splits as Mesa's, smooth from its first vertex, flat so that both
  // triangles end on its last; quads of a strip split as GL's quad strips, ending on their last vertex.
  void board_mesh(REveRenderData& rd, const Shape& B, bool flat)
  {
    typedef REveRenderData RD;
    RD::Entry &pos = rd.NewEntry("pos", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &nrm = rd.NewEntry("nrm", RD::EType::kF32, 3).Role(RD::ERole::kVertex);
    RD::Entry &uv  = rd.NewEntry("uv",  RD::EType::kF32, 2).Role(RD::ERole::kVertex);
    RD::Entry &idx = rd.NewEntry("idx", RD::EType::kU32, 3).Role(RD::ERole::kIndex).Prim(RD::EPrim::kTriangles);
    auto vertex = [&](GLfloat s, GLfloat t, GLfloat x, GLfloat y)
    {
      pos.Push(x, y, 0.0f);
      nrm.Push(0.0f, 0.0f, 1.0f);
      uv.Push(s, t);
    };
    if (B.mUDivs == 0 && B.mVDivs == 0)
    {
      const GLfloat u = B.mULen/2, v = B.mVLen/2;
      vertex(B.mTexX0, B.mTexY0, -u, -v);
      vertex(B.mTexX1, B.mTexY0,  u, -v);
      vertex(B.mTexX1, B.mTexY1,  u,  v);
      vertex(B.mTexX0, B.mTexY1, -u,  v);
      if (flat)
        idx.Push(0u, 1u, 3u, 1u, 2u, 3u);
      else
        idx.Push(0u, 1u, 2u, 0u, 2u, 3u);
      return;
    }
    const GLfloat ustep = B.mULen/(B.mUDivs + 1);
    const GLfloat vstep = B.mVLen/(B.mVDivs + 1);
    const GLfloat txstep = (B.mTexX1 - B.mTexX0)/(B.mUDivs + 1);
    const GLfloat tystep = (B.mTexY1 - B.mTexY0)/(B.mVDivs + 1);
    GLfloat u  = -B.mULen/2, tx  = B.mTexX0;
    const GLfloat v0 = -B.mVLen/2, ty0 = B.mTexY0;
    UInt_t first = 0;
    for (int i = 0; i <= B.mUDivs; ++i)
    {
      const GLfloat un = u + ustep, txn = tx + txstep;
      GLfloat v = v0, ty = ty0;
      for (int j = 0; j <= B.mVDivs; ++j)
      {
        vertex(tx, ty, u, v);
        vertex(txn, ty, un, v);
        v += vstep; ty += tystep;
      }
      v = -v0; ty = B.mTexY1;
      vertex(tx, ty, u, v);
      vertex(txn, ty, un, v);
      for (UInt_t j = 0; j <= (UInt_t) B.mVDivs; ++j)
      {
        const UInt_t a = first + 2 * j;
        idx.Push(a + 2, a, a + 3);
        idx.Push(a, a + 1, a + 3);
      }
      first += 2 * (B.mVDivs + 2);
      u = un; tx = txn;
    }
  }

  // The entry of the key, made from the board when there is none. The key goes with the last board that holds it.
  std::shared_ptr<BoardMesh> shared_mesh(const Key_t& key, const Shape& B, bool flat)
  {
    std::lock_guard<std::mutex>    lock(meshes_mutex());
    std::weak_ptr<BoardMesh>      &w = meshes()[key];
    std::shared_ptr<BoardMesh>     m = w.lock();
    if (m) return m;
    m.reset(new BoardMesh, [](BoardMesh* x)
    {
      {
        std::lock_guard<std::mutex> lock(meshes_mutex());
        auto i = meshes().find(x->fKey);
        if (i != meshes().end() && i->second.expired()) meshes().erase(i);
      }
      delete x;
    });
    m->fKey = key;
    board_mesh(m->fMesh, B, flat);
    m->fStamp = NewMeshStamp();
    w = m;
    return m;
  }
}

/**************************************************************************/

void Board_GL_Rnr::_init()
{
  // ZNode_GL_Rnr's PreDraw and PostDraw draw nothing, but the node markup, which flushes first.
  bBatchSafe = true;
  mMeshKey[0].fill(0);
  mMeshKey[1].fill(0);
}

bool Board_GL_Rnr::Fabricate(RnrDriver* rd)
{
  Board &B = *mBoard;
  if (B.mUDivs < 0 || B.mVDivs < 0) return false;
  // A single quad splits by the shading, as Mesa splits it; the strips' split serves both.
  const bool flat = B.mUDivs == 0 && B.mVDivs == 0 && rd->ShadesFlat();
  auto bits = [](Float_t f) { return std::bit_cast<UInt_t>(f); };
  std::shared_ptr<BoardMesh> &mesh = mMesh[flat];
  if (mMeshMark[flat].First(rd))
  {
    const Key_t key { (UInt_t) B.mUDivs, (UInt_t) B.mVDivs, bits(B.mULen), bits(B.mVLen), bits(B.mTexX0),
                      bits(B.mTexY0), bits(B.mTexX1), bits(B.mTexY1), (UInt_t) flat };
    if ( ! mesh || key != mMeshKey[flat])
    {
      // An open instanced draw may name the mesh, which can go with this board.
      rd->FlushBatch();
      const Shape shape { B.mUDivs, B.mVDivs, B.mULen, B.mVLen, B.mTexX0, B.mTexY0, B.mTexX1, B.mTexY1 };
      mesh          = shared_mesh(key, shape, flat);
      mMeshKey[flat] = key;
    }
  }
  Renderable rable(&mesh->fMesh, Renderable::K_LitTriangles, this);
  rable.fMeshStamp = mesh->fStamp;
  rable.fColor   = B.mColor;
  rable.bOpen    = true;
  if (B.mTexture.is_set()) rable.fTex[Renderable::TR_Color] = ZImage_GL_Rnr::TextureOf(rd, B.mTexture.get());
  return rd->SubmitRenderable(rable);
}


/**************************************************************************/

void Board_GL_Rnr::Render(RnrDriver* rd)
{
  Board& B = *mBoard;

  rd->GL()->Color(B.mColor);
  glNormal3f(0, 0, 1);

  if(B.mUDivs == 0 && B.mVDivs == 0) {
    const GLfloat u = B.mULen/2, v = B.mVLen/2;
    glBegin(GL_QUADS);
    glTexCoord2f(B.mTexX0, B.mTexY0);   glVertex3f(-u, -v, 0);
    glTexCoord2f(B.mTexX1, B.mTexY0);   glVertex3f( u, -v, 0);
    glTexCoord2f(B.mTexX1, B.mTexY1);   glVertex3f( u,  v, 0);
    glTexCoord2f(B.mTexX0, B.mTexY1);   glVertex3f(-u,  v, 0);
    glEnd();
  } else {
    const GLfloat ustep = B.mULen/(B.mUDivs + 1);
    const GLfloat vstep = B.mVLen/(B.mVDivs + 1);
    const GLfloat txstep = (B.mTexX1 - B.mTexX0)/(B.mUDivs + 1);
    const GLfloat tystep = (B.mTexY1 - B.mTexY0)/(B.mVDivs + 1);
    GLfloat u  = -B.mULen/2, tx  = B.mTexX0;
    const GLfloat v0 = -B.mVLen/2, ty0 = B.mTexY0;
    for(int i=0; i<=B.mUDivs; ++i) {
      const GLfloat un = u + ustep, txn = tx + txstep;
      GLfloat v = v0, ty = ty0;
      glBegin(GL_QUAD_STRIP);
      for(int j=0; j<=B.mVDivs; ++j) {
        glTexCoord2f(tx,  ty); glVertex3f(u,  v, 0);
        glTexCoord2f(txn, ty); glVertex3f(un, v, 0);
        v += vstep; ty += tystep;
      }
      v = -v0; ty = B.mTexY1;
      glTexCoord2f(tx,  ty); glVertex3f(u,  v, 0);
      glTexCoord2f(txn, ty); glVertex3f(un, v, 0);
      glEnd();
      u = un; tx = txn;
    }
  }

}

/**************************************************************************/
