// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
#ifndef THRESHOLD_FOVEATION_H
#define THRESHOLD_FOVEATION_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define TF_ABI_VERSION 1u

enum tf_source { TF_SOURCE_NONE, TF_SOURCE_EXPLICIT_FDM, TF_SOURCE_RUNTIME, TF_SOURCE_IMPLICIT };
// Presence, not whether the map happens to reduce rate, determines precedence.
enum tf_source tf_select_source(int explicit_fdm_present, int runtime_present, int implicit_present);
uint32_t tf_abi_version(void);

struct tf_metal_map_info {
    uint32_t logical_width, logical_height;
    uint32_t physical_width, physical_height;
    uint32_t layer_count;
};
// All object arguments are process-local Metal objects. No device/queue globals.
// Zero is success. On failure out_info is cleared. This function borrows map.
int tf_metal_get_map_info(void *map, uint32_t layer, struct tf_metal_map_info *out_info);
// Binds an immutable map to the root texture, retaining it until replaced,
// cleared with NULL, or the root texture is destroyed. Views share the binding.
// A failed bind leaves the previous selection intact.
int tf_metal_set_texture_map(void *texture, void *map);
// Returns a +1 retained map; the caller releases it with tf_metal_release.
void *tf_metal_copy_texture_map(void *texture);
void tf_metal_release(void *object);
// Returns a +1 retained, cached, immutable MTLBuffer of float tables for one
// layer. Header: physical width/height, logical width/height. Then inverse X/Y
// at physical pixel centres, forward X/Y at logical pixel boundaries, and
// integer-load X/Y at logical pixel centres. This matches the existing DXMT
// inverse-position buffer layout. GPU shader bindings remain driver-owned.
void *tf_metal_copy_coordinate_buffer(void *map, uint32_t layer);
#ifdef __cplusplus
}
#endif
#endif
