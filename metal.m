// Copyright (c) 2023-2026 Feifan He for CodeWeavers
// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// Coordinate-table construction is adapted from the experimental DXMT path.
#include "threshold_foveation.h"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <math.h>
#include <string.h>

static char texture_map_key, coordinate_buffers_key;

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
        objc_setAssociatedObject(texture, &texture_map_key, (id)map, OBJC_ASSOCIATION_RETAIN);
    }
    return 0;
}

void *tf_metal_copy_texture_map(void *object) {
    if (!object) return NULL;
    id<MTLTexture> texture = root_texture((id<MTLTexture>)object);
    @synchronized((id)texture) {
        return [objc_getAssociatedObject(texture, &texture_map_key) retain];
    }
}

void tf_metal_release(void *object) { [(id)object release]; }

void *tf_metal_copy_coordinate_buffer(void *object, uint32_t layer) { @autoreleasepool {
    struct tf_metal_map_info info;
    if (tf_metal_get_map_info(object, layer, &info)) return NULL;
    id<MTLRasterizationRateMap> map = (id<MTLRasterizationRateMap>)object;
    @synchronized((id)map) {
        NSMutableDictionary *cache = objc_getAssociatedObject(map, &coordinate_buffers_key);
        NSNumber *key = @(layer);
        id<MTLBuffer> buffer = cache[key];
        if (buffer) return [buffer retain];
        const uint32_t pw = info.physical_width, ph = info.physical_height;
        const uint32_t lw = info.logical_width, lh = info.logical_height;
        size_t count = 4 + pw + ph + 2 * (lw + lh) + 2;
        buffer = [map.device newBufferWithLength:count * sizeof(float) options:MTLResourceStorageModeShared];
        if (!buffer) return NULL;
        float *values = buffer.contents;
        values[0] = pw; values[1] = ph; values[2] = lw; values[3] = lh;
        float *inverse_x = values + 4, *inverse_y = inverse_x + pw;
        float *forward_x = inverse_y + ph, *forward_y = forward_x + lw + 1;
        float *texel_x = forward_y + lh + 1, *texel_y = texel_x + lw;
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
        if (!cache) {
            cache = [NSMutableDictionary new];
            objc_setAssociatedObject(map, &coordinate_buffers_key, cache, OBJC_ASSOCIATION_RETAIN);
            [cache release];
        }
        cache[key] = buffer;
        return buffer;
    }
} }
