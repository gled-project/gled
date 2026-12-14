// Plays an Ogg Vorbis file at the listener, looping, as music beside a scene:
// an AlContext, an AlListener at the camera and an AlSource at the listener,
// in a node "Music" of g_scene. Silent, with one line, without a sound device
// or when the file does not load. coaster.C calls it.
//
// vars: ZQueen* g_queen, Scene* g_scene
// libs: Audio1

#include <glass_defines.h>
#include "gled_globals.C"

using namespace gled;

bool play_music(const char* file)
{
  Gled::AssertLibSet("Audio1");

  CREATE_ADD_GLASS(music, ZNode, g_scene, "Music", 0);
  CREATE_ADD_GLASS(ctx, AlContext, music, "AlContext", 0);
  try
  {
    ctx->Open();
  }
  catch (Exc_t& exc)
  {
    printf("play_music: %s Silent.\n", exc.Data());
    return false;
  }
  CREATE_ADD_GLASS(listener, AlListener, music, "AlListener", 0);
  CREATE_ADD_GLASS(buf, AlBuffer, music, "Track", 0);
  buf->SetFile(file);
  buf->Load();
  if (buf->GetAlBuf() == 0)
  {
    printf("play_music: '%s' did not load; silent.\n", file);
    return false;
  }
  // Placed from the camera by a unit transform, so at the listener.
  CREATE_ADD_GLASS(src, AlSource, music, "Player", 0);
  src->SetLocationType(AlSource::LT_CamDelta);
  src->SetDefaultBuffer(buf);
  src->QueueBuffer();
  src->Loop();
  printf("play_music: '%s', looping.\n", file);
  return true;
}
