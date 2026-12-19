#ifndef RENDER_REFLECTION_CAPTURE_H
#define RENDER_REFLECTION_CAPTURE_H

// PC, the Reflections setting: the stored reflection pictures (cubemaps) a frame used, which
// c_player_view::create_frame_textures takes again, one side a frame, at the chosen size.
#if !defined(_XBOX) || defined(__clang__)
#include "math/real_math_types.h"

struct s_reflection_note
{
    void *texture; // D3DBaseTexture
    long structure_bsp_index, bitmap_index;
    real_point3d position; // where Bungie took it
    long frames;           // in a row it has been noted
};
enum { k_maximum_reflection_notes = 64 };
extern s_reflection_note g_reflection_notes[k_maximum_reflection_notes];
extern long g_reflection_note_count;
// while a side is drawn: only the level itself, not players, vehicles or weapons
extern bool g_reflection_capturing;
#endif

#endif // RENDER_REFLECTION_CAPTURE_H
