// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
#include "threshold_foveation.h"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>

static id<MTLRasterizationRateMap> make_map(id<MTLDevice> device, unsigned layers, unsigned peak) {
    MTLRasterizationRateMapDescriptor *desc = [MTLRasterizationRateMapDescriptor
        rasterizationRateMapDescriptorWithScreenSize:MTLSizeMake(256, 256, 1)];
    for (unsigned l = 0; l < layers; l++) {
        MTLRasterizationRateLayerDescriptor *layer = [[MTLRasterizationRateLayerDescriptor alloc]
            initWithSampleCount:MTLSizeMake(4, 4, 1)];
        for (unsigned i = 0; i < 4; i++) {
            layer.horizontal[i] = @(i == ((peak + l) % 4) ? 1.f : .3f);
            layer.vertical[i] = @(i == ((peak + l + 1) % 4) ? 1.f : .4f);
        }
        [desc setLayer:layer atIndex:l];
        [layer release];
    }
    return [device newRasterizationRateMapWithDescriptor:desc];
}

static void check_tables(id<MTLRasterizationRateMap> map, unsigned layer) {
    struct tf_metal_map_info info;
    assert(!tf_metal_get_map_info(map, layer, &info));
    id<MTLBuffer> buffer = tf_metal_copy_coordinate_buffer(map, layer);
    id<MTLBuffer> again = tf_metal_copy_coordinate_buffer(map, layer);
    assert(buffer && buffer == again);
    const float *v = buffer.contents;
    unsigned pw = info.physical_width, ph = info.physical_height;
    assert(v[0] == pw && v[1] == ph && v[2] == 256 && v[3] == 256);
    assert(buffer.length == (4 + pw + ph + 2 * (256 + 256) + 2) * sizeof(float));
    // Offsets are the existing DXMT inverse/forward/integer-load ABI.
    const float *ix = v + 4, *iy = v + 4 + pw;
    const float *fx = v + 4 + pw + ph, *fy = fx + 257;
    const float *tx = fy + 257, *ty = tx + 256;
    assert(fx[0] == 0 && fy[0] == 0);
    for (unsigned x = 0; x < pw; x++) {
        MTLCoordinate2D logical = {ix[x], .5f};
        MTLCoordinate2D physical = [map mapScreenToPhysicalCoordinates:logical forLayer:layer];
        assert(fabsf(physical.x - (x + .5f)) < .05f);
        if (x) assert(ix[x] > ix[x - 1]);
    }
    for (unsigned y = 0; y < ph; y++) {
        MTLCoordinate2D physical = [map mapScreenToPhysicalCoordinates:MTLCoordinate2DMake(.5f, iy[y]) forLayer:layer];
        assert(fabsf(physical.y - (y + .5f)) < .05f);
    }
    for (unsigned i = 0; i < 256; i++) {
        assert(fx[i + 1] >= fx[i] && fy[i + 1] >= fy[i]);
        assert(tx[i] >= floorf(fx[i]) && tx[i] <= ceilf(fx[i + 1]));
        assert(ty[i] >= floorf(fy[i]) && ty[i] <= ceilf(fy[i + 1]));
        assert(tx[i] >= 0 && tx[i] < pw && ty[i] >= 0 && ty[i] < ph);
    }
    tf_metal_release(again); tf_metal_release(buffer);
}

int main(void) { @autoreleasepool {
    assert(tf_abi_version() == TF_ABI_VERSION);
    for (unsigned mask = 0; mask < 8; mask++) {
        enum tf_source expected = mask & 1 ? TF_SOURCE_EXPLICIT_FDM :
                                  mask & 2 ? TF_SOURCE_RUNTIME : mask & 4 ? TF_SOURCE_IMPLICIT : TF_SOURCE_NONE;
        assert(tf_select_source(mask & 1, mask & 2, mask & 4) == expected);
    }
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device || ![device supportsRasterizationRateMapWithLayerCount:2]) {
        puts("SKIP: Metal device with layered rasterization-rate maps unavailable"); return 77;
    }
    id<MTLRasterizationRateMap> map = make_map(device, 1, 1); assert(map);
    check_tables(map, 0);
    struct tf_metal_map_info info = {1, 1, 1, 1, 1};
    assert(tf_metal_get_map_info(map, 1, &info) && info.layer_count == 0);
    assert(tf_metal_get_map_info(@"invalid", 0, &info));
    assert(!tf_metal_copy_coordinate_buffer(map, 1));
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
        width:256 height:256 mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
    id<MTLTexture> texture = [device newTextureWithDescriptor:td]; assert(texture);
    id<MTLTexture> view = [texture newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm]; assert(view);
    assert(!tf_metal_set_texture_map(view, map));
    void *snapshot = tf_metal_copy_texture_map(texture); assert(snapshot == (void *)map);
    [map release];
    id<MTLRasterizationRateMap> next = make_map(device, 1, 2); assert(next);
    assert(!tf_metal_set_texture_map(texture, next));
    void *current = tf_metal_copy_texture_map(view); assert(current == (void *)next);
    tf_metal_release(current);
    // Invalid replacement must not discard an already selected map.
    assert(tf_metal_set_texture_map(texture, @"invalid"));
    current = tf_metal_copy_texture_map(view); assert(current == (void *)next); tf_metal_release(current);
    assert(!tf_metal_set_texture_map(view, NULL));
    assert(!tf_metal_copy_texture_map(texture));
    assert(!tf_metal_get_map_info(snapshot, 0, &info)); // old encoded frame still owns its map
    check_tables((id<MTLRasterizationRateMap>)snapshot, 0);
    tf_metal_release(snapshot);
    id<MTLRasterizationRateMap> stereo = make_map(device, 2, 1); assert(stereo);
    check_tables(stereo, 0); check_tables(stereo, 1);
    assert(tf_metal_set_texture_map(texture, stereo)); // cannot silently select one array layer
    [stereo release]; [next release]; [view release]; [texture release]; [device release];
    puts("PASS: source precedence, DXMT table ABI, layered maps, texture views and retained frame snapshots");
    return 0;
} }
