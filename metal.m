// Copyright (c) 2023-2026 Feifan He for CodeWeavers
// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// Coordinate-table construction is adapted from the experimental DXMT path.
#include "threshold_foveation.h"
#include "process_share.h"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <math.h>
#include <stdatomic.h>
#include <string.h>

static char coordinate_buffers_key;

// Texture bindings are process-wide, not per copy of this library: Monado's client,
// a Vulkan driver and DXMT may each load their own copy into one process, and a map
// bound by one must be found by the others. The key is an interned selector, which
// every copy resolves to the same pointer; the value is the native map itself.
// The name carries the ABI so an incompatible future binding never collides.
static const void *texture_map_key(void) {
    static SEL key;
    if (!key) key = sel_registerName("org.threshold-foveation.texture-map.abi1");
    return key;
}

int tf_metal_get_map_info(void *object, uint32_t layer, struct tf_metal_map_info *out) {
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    id map = (id)object;
    if (!map || ![map respondsToSelector:@selector(physicalSizeForLayer:)] ||
        ![map respondsToSelector:@selector(screenSize)] ||
        ![map respondsToSelector:@selector(layerCount)] ||
        ![map respondsToSelector:@selector(device)]) return -1;
    id<MTLRasterizationRateMap> rate = map;
    if (layer >= rate.layerCount || rate.layerCount > UINT32_MAX) return -1;
    MTLSize logical = rate.screenSize, physical = [rate physicalSizeForLayer:layer];
    // Bounds cover supported Metal textures and keep table sizes bounded.
    if (!logical.width || !logical.height || logical.width > 16384 || logical.height > 16384 ||
        !physical.width || !physical.height || physical.width > logical.width || physical.height > logical.height)
        return -1;
    *out = (struct tf_metal_map_info){(uint32_t)logical.width, (uint32_t)logical.height,
        (uint32_t)physical.width, (uint32_t)physical.height, (uint32_t)rate.layerCount};
    return 0;
}

static id<MTLTexture> root_texture(id<MTLTexture> texture) {
    while (texture.parentTexture) texture = texture.parentTexture;
    return texture;
}

int tf_metal_set_texture_map(void *object, void *map) {
    if (!object) return -1;
    id<MTLTexture> texture = root_texture((id<MTLTexture>)object);
    if (map) {
        struct tf_metal_map_info info;
        if (tf_metal_get_map_info(map, 0, &info)) return -1;
        id<MTLRasterizationRateMap> rate = (id<MTLRasterizationRateMap>)map;
        if (rate.device.registryID != texture.device.registryID ||
            info.logical_width != texture.width || info.logical_height != texture.height ||
            info.layer_count != texture.arrayLength) return -1;
    }
    @synchronized((id)texture) {
        objc_setAssociatedObject(texture, texture_map_key(), (id)map, OBJC_ASSOCIATION_RETAIN);
    }
    return 0;
}

void *tf_metal_copy_texture_map(void *object) {
    if (!object) return NULL;
    id<MTLTexture> texture = root_texture((id<MTLTexture>)object);
    @synchronized((id)texture) {
        return [objc_getAssociatedObject(texture, texture_map_key()) retain];
    }
}

void tf_metal_release(void *object) { [(id)object release]; }

// Stored as a byte copy of the level-3 struct, under a key shared by every copy of the
// library; a later level may store more and copy back what the caller's size holds.
static const void *texture_profile_key(void) {
    static SEL key;
    if (!key) key = sel_registerName("org.threshold-foveation.texture-profile.abi1");
    return key;
}

int tf_metal_set_texture_profile(void *object, const struct tf_image_profile *profile) {
    if (!object) return -1;
    id<MTLTexture> texture = root_texture((id<MTLTexture>)object);
    NSData *data = nil;
    if (profile) {
        if (tf_image_profile_valid(profile, (uint32_t)texture.width, (uint32_t)texture.height)) return -1;
        struct tf_image_profile copy = *profile;
        copy.struct_size = sizeof(copy);
        data = [NSData dataWithBytes:&copy length:sizeof(copy)];
    }
    @synchronized((id)texture) {
        objc_setAssociatedObject(texture, texture_profile_key(), data, OBJC_ASSOCIATION_RETAIN);
    }
    return 0;
}

// The process's profile hangs off the NSProcessInfo singleton, which every copy of the
// library shares, under a key named for the ABI.
static const void *process_profile_key(void) {
    static SEL key;
    if (!key) key = sel_registerName("org.threshold-foveation.process-profile.abi1");
    return key;
}

int tf_set_process_profile(const struct tf_image_profile *profile) {
    NSData *data = nil;
    if (profile) {
        uint32_t width = 0, height = 0;
        for (uint32_t v = 0; v < profile->view_count && v < 2; v++) {
            if (profile->views[v].x >= 0 && profile->views[v].y >= 0) {
                width = MAX(width, (uint32_t)profile->views[v].x + profile->views[v].width);
                height = MAX(height, (uint32_t)profile->views[v].y + profile->views[v].height);
            }
        }
        if (tf_image_profile_valid(profile, width, height)) return -1;
        struct tf_image_profile copy = *profile;
        copy.struct_size = sizeof(copy);
        data = [NSData dataWithBytes:&copy length:sizeof(copy)];
    }
    NSProcessInfo *process = [NSProcessInfo processInfo];
    @synchronized(process) {
        objc_setAssociatedObject(process, process_profile_key(), data, OBJC_ASSOCIATION_RETAIN);
    }
    tf_share_publish(profile); // level 6: TF_PROCESS_PROFILE_SHARE
    return 0;
}

// The frame count is one 64-bit counter in a buffer hung off NSProcessInfo like the
// process's profile. Each copy of the library looks it up once and then reads and
// increments it atomically.
static const void *process_frames_key(void) {
    static SEL key;
    if (!key) key = sel_registerName("org.threshold-foveation.process-frames.abi1");
    return key;
}

static _Atomic uint64_t *process_frames(void) {
    static _Atomic(_Atomic uint64_t *) counter;
    _Atomic uint64_t *found = atomic_load_explicit(&counter, memory_order_acquire);
    if (found) return found;
    NSProcessInfo *process = [NSProcessInfo processInfo];
    @synchronized(process) {
        NSMutableData *data = objc_getAssociatedObject(process, process_frames_key());
        if (!data) {
            data = [NSMutableData dataWithLength:sizeof(uint64_t)];
            objc_setAssociatedObject(process, process_frames_key(), data, OBJC_ASSOCIATION_RETAIN);
        }
        // Never resized or released, so the bytes stay where they are.
        found = (_Atomic uint64_t *)data.mutableBytes;
    }
    atomic_store_explicit(&counter, found, memory_order_release);
    return found;
}

uint64_t tf_end_process_frame(void) {
    return atomic_fetch_add_explicit(process_frames(), 1, memory_order_acq_rel) + 1;
}

uint64_t tf_process_frame_count(void) {
    return atomic_load_explicit(process_frames(), memory_order_acquire);
}

int tf_copy_process_profile(struct tf_image_profile *out) {
    if (!out || out->struct_size < sizeof(*out)) return -1;
    NSProcessInfo *process = [NSProcessInfo processInfo];
    NSData *data;
    @synchronized(process) {
        data = [objc_getAssociatedObject(process, process_profile_key()) retain];
    }
    int found = data && data.length >= sizeof(*out);
    if (found) {
        uint32_t size = out->struct_size;
        memcpy(out, data.bytes, sizeof(*out));
        out->struct_size = size;
    }
    [data release];
    // Level 6: with no profile of its own, the process takes the one another process of
    // the application shares (TF_PROCESS_PROFILE_SHARE).
    return found ? 0 : tf_share_copy(out);
}

int tf_metal_copy_texture_profile(void *object, struct tf_image_profile *out) {
    if (!object || !out || out->struct_size < sizeof(*out)) return -1;
    id<MTLTexture> texture = root_texture((id<MTLTexture>)object);
    NSData *data;
    // Retained rather than autoreleased: callers may be driver threads with no pool.
    @synchronized((id)texture) {
        data = [objc_getAssociatedObject(texture, texture_profile_key()) retain];
    }
    int found = data && data.length >= sizeof(*out);
    if (found) {
        uint32_t size = out->struct_size;
        memcpy(out, data.bytes, sizeof(*out));
        out->struct_size = size;
    }
    [data release];
    return found ? 0 : 1;
}

// Fills one layer's coordinate table. The caller checked the map and layer.
static void decode_table(id<MTLRasterizationRateMap> map, uint32_t layer, const struct tf_metal_map_info *info,
                         const struct tf_coordinate_table_layout *layout, float *values) {
    const uint32_t pw = info->physical_width, ph = info->physical_height;
    const uint32_t lw = info->logical_width, lh = info->logical_height;
    values[0] = pw; values[1] = ph; values[2] = lw; values[3] = lh;
    float *inverse_x = values + layout->inverse_x, *inverse_y = values + layout->inverse_y;
    float *forward_x = values + layout->forward_x, *forward_y = values + layout->forward_y;
    float *texel_x = values + layout->load_x, *texel_y = values + layout->load_y;
    for (uint32_t x = 0; x < pw; x++)
        inverse_x[x] = [map mapPhysicalToScreenCoordinates:MTLCoordinate2DMake(x + .5f, .5f) forLayer:layer].x;
    for (uint32_t y = 0; y < ph; y++)
        inverse_y[y] = [map mapPhysicalToScreenCoordinates:MTLCoordinate2DMake(.5f, y + .5f) forLayer:layer].y;
    for (uint32_t x = 0; x <= lw; x++)
        forward_x[x] = [map mapScreenToPhysicalCoordinates:MTLCoordinate2DMake(x, .5f) forLayer:layer].x;
    for (uint32_t y = 0; y <= lh; y++)
        forward_y[y] = [map mapScreenToPhysicalCoordinates:MTLCoordinate2DMake(.5f, y) forLayer:layer].y;
    for (uint32_t x = 0; x < lw; x++) {
        float p = [map mapScreenToPhysicalCoordinates:MTLCoordinate2DMake(x + .5f, .5f) forLayer:layer].x;
        texel_x[x] = fminf(fmaxf(floorf(p), 0), pw - 1);
    }
    for (uint32_t y = 0; y < lh; y++) {
        float p = [map mapScreenToPhysicalCoordinates:MTLCoordinate2DMake(.5f, y + .5f) forLayer:layer].y;
        texel_y[y] = fminf(fmaxf(floorf(p), 0), ph - 1);
    }
}

void *tf_metal_copy_coordinate_buffer(void *object, uint32_t layer) { @autoreleasepool {
    struct tf_metal_map_info info;
    struct tf_coordinate_table_layout layout;
    if (tf_metal_get_map_info(object, layer, &info) ||
        tf_coordinate_table_layout(info.logical_width, info.logical_height, info.physical_width,
                                   info.physical_height, &layout))
        return NULL;
    id<MTLRasterizationRateMap> map = (id<MTLRasterizationRateMap>)object;
    @synchronized((id)map) {
        NSMutableDictionary *cache = objc_getAssociatedObject(map, &coordinate_buffers_key);
        NSNumber *key = @(layer);
        id<MTLBuffer> buffer = cache[key];
        if (buffer) return [buffer retain];
        buffer = [map.device newBufferWithLength:layout.float_count * sizeof(float)
                                         options:MTLResourceStorageModeShared];
        if (!buffer) return NULL;
        decode_table(map, layer, &info, &layout, buffer.contents);
        if (!cache) {
            cache = [NSMutableDictionary new];
            objc_setAssociatedObject(map, &coordinate_buffers_key, cache, OBJC_ASSOCIATION_RETAIN);
            [cache release];
        }
        cache[key] = buffer;
        return buffer;
    }
} }

int tf_metal_decode_coordinates(void *object, uint32_t layer, float *out, size_t capacity) {
    struct tf_metal_map_info info;
    struct tf_coordinate_table_layout layout;
    if (!out || tf_metal_get_map_info(object, layer, &info) ||
        tf_coordinate_table_layout(info.logical_width, info.logical_height, info.physical_width,
                                   info.physical_height, &layout) ||
        capacity < layout.float_count)
        return -1;
    @autoreleasepool {
        decode_table((id<MTLRasterizationRateMap>)object, layer, &info, &layout, out);
    }
    return 0;
}

void *tf_metal_new_rate_map(void *object, const struct tf_rate_map_desc *desc) { @autoreleasepool {
    id<MTLDevice> device = (id<MTLDevice>)object;
    if (!device || !tf_rate_map_desc_valid(desc) ||
        ![device respondsToSelector:@selector(supportsRasterizationRateMapWithLayerCount:)] ||
        ![device supportsRasterizationRateMapWithLayerCount:desc->layer_count])
        return NULL;
    MTLRasterizationRateMapDescriptor *map_desc = [[MTLRasterizationRateMapDescriptor alloc] init];
    map_desc.screenSize = MTLSizeMake(desc->logical_width, desc->logical_height, 1);
    for (uint32_t i = 0; i < desc->layer_count; ++i) {
        const struct tf_rate_map_layer *l = &desc->layers[i];
        MTLRasterizationRateLayerDescriptor *layer = [[MTLRasterizationRateLayerDescriptor alloc]
            initWithSampleCount:MTLSizeMake(l->horizontal_count, l->vertical_count, 1)
                     horizontal:l->horizontal
                       vertical:l->vertical];
        if (!layer) { [map_desc release]; return NULL; }
        [map_desc setLayer:layer atIndex:i];
        [layer release];
    }
    id<MTLRasterizationRateMap> map = [device newRasterizationRateMapWithDescriptor:map_desc];
    [map_desc release];
    return map;
} }
