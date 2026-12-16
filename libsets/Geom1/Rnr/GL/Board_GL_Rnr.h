// $#Header$
#ifndef Geom1_Board_GL_Rnr_H
#define Geom1_Board_GL_Rnr_H

#include <Glasses/Board.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>

#include <GL/glew.h>

#include <array>
#include <memory>

namespace gled {

struct BoardRexMesh;

class Board_GL_Rnr : public ZNode_GL_Rnr
{
private:
  void _init();

protected:
  Board*        mBoard;
  // The shared meshes of the board's shape split as for smooth and for flat shading, which differ for a single quad,
  // and their keys: divisions, sizes, texture coordinates, a flat split.
  std::array<UInt_t, 9>         mRexKey[2];
  std::shared_ptr<BoardRexMesh> mRexMesh[2];
  RnrRenderMark                 mRexMark[2];

public:
  Board_GL_Rnr(Board* b) : ZNode_GL_Rnr(b), mBoard(b) { _init(); }
  virtual ~Board_GL_Rnr() {}

  virtual void Render(RnrDriver* rd);
  // The board as lit triangles, textured or not.
  virtual bool Fabricate(RnrDriver* rd);
}; // endclass Board_GL_Rnr

} // endnamespace gled

#endif
