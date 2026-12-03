// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
#ifndef THRESHOLD_FOVEATION_H
#define THRESHOLD_FOVEATION_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Binary compatibility level of the shared library. Additions keep it at 1;
// an incompatible change would bump it together with the library SOVERSION.
#define TF_ABI_VERSION 1u
// Feature level. 1: source precedence and Metal map helpers. 2: portable
// geometry, angular profiles, rate-map descriptions and their Metal adapters.
#define TF_API_LEVEL 6u

enum tf_source { TF_SOURCE_NONE, TF_SOURCE_EXPLICIT_FDM, TF_SOURCE_RUNTIME, TF_SOURCE_IMPLICIT };
// Presence, not whether the map happens to reduce rate, determines precedence.
enum tf_source tf_select_source(int explicit_fdm_present, int runtime_present, int implicit_present);
uint32_t tf_abi_version(void);
// API level 2. The feature level the loaded library implements. A consumer
// built against level 2 that may load an older library should resolve this
// symbol dynamically before calling level-2 functions.
uint32_t tf_api_level(void);

/*
 * Portable core (API level 2). Pure functions: no allocation, no global state,
 * no graphics API, safe to call from any thread. Pointers are borrowed for the
 * duration of the call; output arrays are caller-owned. Extensible input
 * structures start with struct_size, which callers set to the sizeof of the
 * structure they were compiled with. Functions returning int return 0 on
 * success and nonzero on invalid input, in which case outputs are unchanged.
 */

// One view inside a target image: its rectangle in target pixels (top-left
// origin) and its projection in radians, in the OpenXR XrFovf convention
// (left/down negative, right/up positive).
struct tf_view {
    int32_t x, y, width, height;
    float angle_left, angle_right, angle_up, angle_down;
};
// Nonzero if the rectangle lies inside the target and every angle is finite,
// strictly inside (-pi/2, pi/2), with left < right and down < up.
int tf_view_valid(const struct tf_view *view, uint32_t target_width, uint32_t target_height);
// Angles in degrees through a view's projection for normalized view
// coordinates x, y in [-1, 1] (y up), for example a gaze centre.
void tf_view_angles(const struct tf_view *view, float x, float y, float *out_yaw_degrees,
                    float *out_pitch_degrees);

enum tf_angular_shape {
    // Full rate within core degrees, smoothstep to outer_rate at edge degrees.
    TF_ANGULAR_SMOOTHSTEP = 0,
    // max(outer, exp(-0.5 (d/sigma)^2))
    TF_ANGULAR_GAUSSIAN_CLAMPED = 1,
    // outer + (1 - outer) exp(-0.5 (d/sigma)^2)
    TF_ANGULAR_GAUSSIAN_FLOOR = 2,
    // max(outer, exp(-0.5 (max(d - core, 0)/sigma)^2))
    TF_ANGULAR_GAUSSIAN_CORE = 3,
};
// A per-axis linear sampling-rate profile over angular displacement d, in
// degrees, from the foveal centre. Area density is the product of both axes.
struct tf_angular_profile {
    uint32_t struct_size;
    uint32_t shape; // enum tf_angular_shape
    float outer_rate; // (0, 1]
    float core_degrees, edge_degrees; // smoothstep core and edge; the Gaussian core uses core
    float sigma_degrees; // Gaussian width; ignored by smoothstep
};
// Mathematical validity only: finite values, outer in (0, 1], core >= 0,
// edge > core and, for Gaussian shapes, sigma > 0. Runtime policy bounds (for
// example Monado's accepted ranges and gaze step) belong to callers.
int tf_angular_profile_valid(const struct tf_angular_profile *profile);
// Rate in [outer, 1] for a signed angular displacement. The profile must be valid.
float tf_angular_axis_rate(const struct tf_angular_profile *profile, float delta_degrees);

#define TF_MAX_ANGULAR_VIEWS 8u
#define TF_MAX_RATE_SAMPLES 1024u
// Store vertical samples bottom-up rather than top-down (for example OpenGL).
#define TF_ANGULAR_FLIP_Y 0x1u
struct tf_angular_request {
    uint32_t struct_size;
    uint32_t flags; // TF_ANGULAR_*
    uint32_t target_width, target_height; // 1..16384
    uint32_t view_count; // 1..TF_MAX_ANGULAR_VIEWS
    const struct tf_view *views;
    // Foveal centre in degrees, applied to every view (0, 0 is straight ahead).
    float centre_yaw_degrees, centre_pitch_degrees;
    uint32_t horizontal_count, vertical_count; // 1..TF_MAX_RATE_SAMPLES
};
// Fills horizontal_count and vertical_count separable rates spanning the whole
// target. Each sample is evaluated at the centre of its equal-width zone. A
// zone covered by several views takes the maximum rate; one outside every view
// takes outer_rate. Views may be packed (stereo side by side) or one view may
// fill the target. With 64x32 samples over a packed stereo target this is the
// legacy DXMT/Monado recipe.
int tf_angular_build(const struct tf_angular_profile *profile, const struct tf_angular_request *request,
                     float *out_horizontal, float *out_vertical);

// A separable rate map: per layer, independent horizontal and vertical rates
// in (0, 1]. It describes a request; a graphics API may quantize it.
struct tf_rate_map_layer {
    uint32_t horizontal_count, vertical_count; // 1..TF_MAX_RATE_SAMPLES
    const float *horizontal, *vertical;
};
struct tf_rate_map_desc {
    uint32_t struct_size;
    uint32_t logical_width, logical_height; // 1..16384
    uint32_t layer_count; // >= 1
    const struct tf_rate_map_layer *layers;
};
// Nonzero if every field is in range and every rate is finite and in (0, 1].
int tf_rate_map_desc_valid(const struct tf_rate_map_desc *desc);

// Float offsets in the coordinate table produced by tf_metal_copy_coordinate_buffer
// and tf_metal_decode_coordinates (the existing DXMT layout): a header of
// physical width/height and logical width/height; inverse X/Y at physical pixel
// centres; forward X/Y at logical pixel boundaries, including the final one;
// integer-load X/Y at logical pixel centres, clamped to physical texels.
struct tf_coordinate_table_layout {
    uint32_t float_count;
    uint32_t inverse_x, inverse_y, forward_x, forward_y, load_x, load_y;
};
int tf_coordinate_table_layout(uint32_t logical_width, uint32_t logical_height, uint32_t physical_width,
                               uint32_t physical_height, struct tf_coordinate_table_layout *out_layout);

/*
 * Metal adapters (macOS only). Object arguments are process-local Metal
 * objects. There are no device or queue globals. Metal may quantize or
 * otherwise alter requested rates: rendering coordinates must come from the
 * native map (tf_metal_decode_coordinates, tf_metal_copy_coordinate_buffer),
 * never be recomputed from a tf_rate_map_desc.
 */
struct tf_metal_map_info {
    uint32_t logical_width, logical_height;
    uint32_t physical_width, physical_height;
    uint32_t layer_count;
};
// Zero is success. On failure out_info is cleared. This function borrows map.
int tf_metal_get_map_info(void *map, uint32_t layer, struct tf_metal_map_info *out_info);
// Binds an immutable map to the root texture, retaining it until replaced,
// cleared with NULL, or the root texture is destroyed. Views share the binding.
// A failed bind leaves the previous selection intact.
int tf_metal_set_texture_map(void *texture, void *map);
// Returns a +1 retained map; the caller releases it with tf_metal_release.
void *tf_metal_copy_texture_map(void *texture);
void tf_metal_release(void *object);
// Returns a +1 retained, cached, immutable MTLBuffer holding one layer's
// coordinate table (see tf_coordinate_table_layout). GPU shader bindings
// remain driver-owned.
void *tf_metal_copy_coordinate_buffer(void *map, uint32_t layer);
// API level 2. Returns a +1 retained MTLRasterizationRateMap for desc, or NULL
// if desc is invalid or the device cannot create it. Release it with
// tf_metal_release. Each call creates a new map; caching is the caller's.
void *tf_metal_new_rate_map(void *device, const struct tf_rate_map_desc *desc);
// API level 2. Decodes one layer's coordinate table from the native map into
// caller memory holding at least tf_coordinate_table_layout().float_count
// floats. Values equal tf_metal_copy_coordinate_buffer's. Nothing is cached.
int tf_metal_decode_coordinates(void *map, uint32_t layer, float *out_table, size_t float_capacity);

/*
 * API level 3: per-view profiles published on images.
 *
 * A runtime that publishes a map on an image (tf_metal_set_texture_map) may
 * also publish the profile it was built from, per view. A driver that foveates
 * the application's own targets (another size, one eye, half size) builds its
 * maps from these rates instead of reinterpreting the image's native map,
 * whose rates cannot be read back and which does not say where each view lies.
 *
 * Rates are per-axis linear rates in (0, 1], sampled at the centres of
 * sample_count equal steps across the view: horizontal left to right, vertical
 * top to bottom in texture space. revision increases with every publication
 * by one publisher (a monotonic timestamp will do), so a driver can take the
 * newest profile among the images it renders for, and treat a new revision as
 * the start of a frame. Like map bindings, profiles are stored on the root
 * texture, shared by its views and by every copy of the library in the process.
 */
#define TF_IMAGE_PROFILE_SAMPLES 64u
struct tf_image_profile_view {
    int32_t x, y;
    uint32_t width, height;
    float horizontal[TF_IMAGE_PROFILE_SAMPLES];
    float vertical[TF_IMAGE_PROFILE_SAMPLES];
};
struct tf_image_profile {
    uint32_t struct_size; // sizeof(struct tf_image_profile) of the caller
    uint32_t sample_count; // 1..TF_IMAGE_PROFILE_SAMPLES, per axis and view
    uint32_t view_count; // 1 or 2
    uint32_t flags; // reserved, zero
    uint64_t revision;
    struct tf_image_profile_view views[2];
};
// Zero if the profile is well formed for an image of that size: views inside it,
// rates finite in (0, 1], flags zero.
int tf_image_profile_valid(const struct tf_image_profile *profile, uint32_t image_width, uint32_t image_height);
// Stores a copy of profile on the root texture, replacing any previous one; NULL
// clears it. A failed call leaves the previous profile intact.
int tf_metal_set_texture_profile(void *texture, const struct tf_image_profile *profile);
// Copies the texture's profile into out (out->struct_size set by the caller):
// 0 when found, 1 when the texture has none (out unchanged), -1 on bad arguments.
int tf_metal_copy_texture_profile(void *texture, struct tf_image_profile *out);

/*
 * API level 4: the process's current profile.
 *
 * Some renderers never touch the runtime's images: a layer may copy the frame there
 * through another graphics API (an OpenVR layer copying OpenGL output through D3D11, for
 * example). A runtime therefore also publishes its latest per-view profile for the whole
 * process, and a driver with no runtime image carrying one uses that. View rectangles
 * keep their meaning in the runtime's image, though a driver needs only their sizes and
 * the rates. Like texture profiles, it is shared by every copy of the library.
 *
 * The process's profile should describe every view the runtime composites (both eyes for
 * stereo), even when each eye has its own swapchain and so each image's profile only one.
 * Revisions order publications but do not identify content: a new revision may carry the
 * same rates, and may arrive in the middle of an application's frame. Drivers compare
 * rates before rebuilding maps and switch maps only at their own frame boundaries.
 */
// Stores a copy as the process's current profile; NULL clears it. Views must be well
// formed (tf_image_profile_valid within their own bounds).
int tf_set_process_profile(const struct tf_image_profile *profile);
// 0 when there is one (copied into out, out->struct_size set by the caller), 1 when none,
// -1 on bad arguments.
int tf_copy_process_profile(struct tf_image_profile *out);

/*
 * API level 5: the application's frames.
 *
 * A driver may change maps only between an application's frames, or passes drawn
 * earlier in a frame are read through a map they were not drawn with. A driver sees only
 * its own command stream, which does not say where a frame ends; its own presents (a
 * desktop mirror) need not line up with the frames the runtime composites. The runtime
 * knows: the application has finished a frame when it ends it (xrEndFrame), after its
 * last image of the frame is released. It counts those frames for the process, and a
 * driver takes a new profile only at its first frame-starting pass after the count
 * changes. Shared by every copy of the library, like the process's profile.
 */
// Records that the application finished a frame. Returns the new count.
uint64_t tf_end_process_frame(void);
// Frames the application has finished; 0 while no runtime counts them, when a driver
// keeps its own frame boundaries. Cheap enough to read at every render pass.
uint64_t tf_process_frame_count(void);

/*
 * API level 6: the process's profile shared with other processes.
 *
 * Some applications run their OpenXR session in another process than the one that
 * renders: a game whose VR mod submits the eyes from a helper process, for example. The
 * runtime publishes its profile in the helper, and the renderer's driver finds none.
 * With TF_PROCESS_PROFILE_SHARE=<name> (1-64 of [A-Za-z0-9._-]) in the environment of
 * both processes, tf_set_process_profile also writes the profile into a shared-memory
 * object named for the user and <name>, and tf_copy_process_profile in a process with
 * no profile of its own returns the shared one. No functions are added; drivers and
 * runtimes need no change.
 *
 * A shared profile is returned only while its publisher is alive and has published in
 * the last two seconds, and never to the publisher itself. The frame count (level 5)
 * stays per process: a renderer in another process keeps its own frame boundaries.
 */
#ifdef __cplusplus
}
#endif
#endif
