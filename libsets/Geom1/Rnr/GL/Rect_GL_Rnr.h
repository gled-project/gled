// $#Header$
#ifndef Geom1_Rect_GL_Rnr_H
#define Geom1_Rect_GL_Rnr_H

#include <Glasses/Rect.h>
#include <Rnr/GL/ZNode_GL_Rnr.h>

#include <array>
#include <memory>

namespace gled {

struct RectRexMesh;

class Rect_GL_Rnr : public ZNode_GL_Rnr {
private:
  void _init();

protected:
  Rect*         mRect;
  // The shared mesh of the rect's shape, and its key of strips and lengths.
  std::array<UInt_t, 4>        mRexKey;
  std::shared_ptr<RectRexMesh> mRexMesh;

public:
  Rect_GL_Rnr(Rect* r) : ZNode_GL_Rnr(r), mRect(r) { _init(); }

  virtual void Draw(RnrDriver* rd);
  // Hands the grid as lines lit with the plane's normal (0, 0, 1).
  virtual bool Fabricate(RnrDriver* rd);

}; // endclass Rect_GL_Rnr

} // endnamespace gled

#endif
