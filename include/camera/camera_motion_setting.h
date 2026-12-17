#ifndef CAMERA_CAMERA_MOTION_SETTING_H
#define CAMERA_CAMERA_MOTION_SETTING_H

#if !defined(_XBOX) || defined(__clang__)
extern "C" int __cdecl port_config_current_multiplayer_motion(void);

// Use one time for the view, players, attachments and world in the render mirror.
// Do not feed a display preference into player input, projectile or damage code.
static inline bool camera_show_current_multiplayer_tick(long mode, short playback)
{
    return mode == 2 && playback == 0 && port_config_current_multiplayer_motion() != 0;
}
#endif

#endif
