#ifndef INTERFACE_CUSTOM_MAP_IMAGE_PORT_H
#define INTERFACE_CUSTOM_MAP_IMAGE_PORT_H

// PC: PNG and JPEG custom map image helpers for Modded Maps mode (implemented in port/sdk/runtime/custom_map_image.c).

#if !defined(_XBOX) || defined(__clang__)
extern "C" {
int __cdecl port_config_modded_maps(void);
int __cdecl port_custom_map_image_has_raw_extension(const char *path);
int __cdecl port_custom_map_image_candidate_path(
    const char *orig_path, int attempt, char *out_path, unsigned int out_capacity,
    int *out_suppress_errors, int *out_is_raw);
int __cdecl port_custom_map_image_check_raw_image(
    const void *data, unsigned int size, unsigned int *out_width, unsigned int *out_height);
void __cdecl port_custom_map_image_log_failure(
    const char *path, const char *reason, unsigned int detail_a, unsigned int detail_b);
}
#endif

#endif // INTERFACE_CUSTOM_MAP_IMAGE_PORT_H
