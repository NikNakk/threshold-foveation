// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// Metal equivalence: maps built from shared descriptions decode exactly like
// the maps the existing consumers build themselves.
#include "threshold_foveation.h"
#include "reference/captured_arm64.inc"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); abort(); } } while (0)
static const float R = .017453292519943295f;

// As Monado's m_metal_foveation_angular.m and DXMT's newStereoRateMap build theirs.
static id<MTLRasterizationRateMap> consumer_map(id<MTLDevice> device, uint32_t w, uint32_t h, const float *hz,
                                                unsigned columns, const float *vt, unsigned rows) {
    MTLRasterizationRateLayerDescriptor *layer =
        [[MTLRasterizationRateLayerDescriptor alloc] initWithSampleCount:MTLSizeMake(columns, rows, 1)];
    for (unsigned i = 0; i < columns; ++i) layer.horizontal[i] = @(hz[i]);
    for (unsigned j = 0; j < rows; ++j) layer.vertical[j] = @(vt[j]);
    MTLRasterizationRateMapDescriptor *desc =
        [MTLRasterizationRateMapDescriptor rasterizationRateMapDescriptorWithScreenSize:MTLSizeMake(w, h, 1)
                                                                                  layer:layer];
    id<MTLRasterizationRateMap> map = [device newRasterizationRateMapWithDescriptor:desc];
    [layer release];
    return map;
}

static id<MTLRasterizationRateMap> shared_map(id<MTLDevice> device, uint32_t w, uint32_t h, const float *hz,
                                              unsigned columns, const float *vt, unsigned rows) {
    struct tf_rate_map_layer layer = {columns, rows, hz, vt};
    struct tf_rate_map_desc desc = {sizeof desc, w, h, 1, &layer};
    return tf_metal_new_rate_map(device, &desc);
}

static float *decode(id<MTLRasterizationRateMap> map, uint32_t layer, size_t *out_count) {
    struct tf_metal_map_info info;
    struct tf_coordinate_table_layout t;
    CHECK(!tf_metal_get_map_info(map, layer, &info));
    CHECK(!tf_coordinate_table_layout(info.logical_width, info.logical_height, info.physical_width,
                                      info.physical_height, &t));
    float *values = malloc(t.float_count * sizeof *values);
    CHECK(values);
    CHECK(tf_metal_decode_coordinates(map, layer, values, t.float_count - 1) != 0); // too small
    CHECK(!tf_metal_decode_coordinates(map, layer, values, t.float_count));
    *out_count = t.float_count;
    return values;
}

static void check_same_decoding(id<MTLRasterizationRateMap> a, id<MTLRasterizationRateMap> b) {
    size_t na, nb;
    float *ta = decode(a, 0, &na), *tb = decode(b, 0, &nb);
    CHECK(na == nb && !memcmp(ta, tb, na * sizeof *ta));
    free(ta);
    free(tb);
}

int main(void) { @autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device || ![device supportsRasterizationRateMapWithLayerCount:2]) {
        puts("SKIP: Metal device with layered rasterization-rate maps unavailable");
        return 77;
    }
    // 1. Every captured Monado recipe: a map from the shared generator decodes
    //    bitwise like the map Monado built from its own recipe.
    const struct tf_view psvr2[2] = {{0, 0, 2800, 2856, -61.5f * R, 43.5f * R, 53.f * R, -53.f * R},
                                     {2800, 0, 2800, 2856, -43.5f * R, 61.5f * R, 53.f * R, -53.f * R}};
    unsigned compared = 0;
    for (unsigned n = 0; n < sizeof ref_cases / sizeof ref_cases[0]; ++n) {
        const struct ref_case *rc = &ref_cases[n];
        if (rc->target != 0) continue; // the PS VR2 packed target; others share the code path
        const float sigma[5] = {0, 28.863f, 20.898f, 8.264f, 15.f};
        const uint32_t shape[5] = {0, 1, 2, 3, 1};
        const float outer = rc->config == 4 ? .45f : .3f;
        const float yaw[4] = {0, 0, 12, -30}, pitch[4] = {0, 0, -6, 20};
        const int have = rc->history != 0;
        uint32_t s = shape[rc->config];
        if (rc->config != 4 && !have) s = TF_ANGULAR_SMOOTHSTEP; // tracked-gaze loss fallback
        const float core = have ? (rc->config == 4 ? 12.f : 20.f) : 20.f;
        const float edge = have ? (rc->config == 4 ? 27.f : 35.f) : 35.f;
        struct tf_angular_profile p = {sizeof p, s, outer, core, edge, sigma[rc->config]};
        struct tf_angular_request q = {sizeof q, 0, 5600, 2856, 2, psvr2, yaw[rc->history], pitch[rc->history], 64, 32};
        float hz[64], vt[32];
        CHECK(!tf_angular_build(&p, &q, hz, vt));
        id<MTLRasterizationRateMap> before = consumer_map(device, 5600, 2856, rc->h, 64, rc->v, 32);
        id<MTLRasterizationRateMap> after = shared_map(device, 5600, 2856, hz, 64, vt, 32);
        CHECK(before && after);
        CHECK([before physicalSizeForLayer:0].width == [after physicalSizeForLayer:0].width);
        CHECK([before physicalSizeForLayer:0].height == [after physicalSizeForLayer:0].height);
        check_same_decoding(before, after);
        [before release];
        [after release];
        compared++;
    }
    printf("PASS: %u Monado PS VR2 maps decode identically from the shared generator\n", compared);

    // 2. DXMT_STAY_WARPED_FIXED_PROFILE=psvr2. Its own constants differ in the
    //    last float bits; the Metal maps must still be indistinguishable.
    const float outers[2] = {.3f, .5f};
    const float *rh[2] = {ref_dxmt_h_0, ref_dxmt_h_1}, *rv[2] = {ref_dxmt_v_0, ref_dxmt_v_1};
    for (unsigned o = 0; o < 2; ++o) {
        struct tf_angular_profile p = {sizeof p, TF_ANGULAR_SMOOTHSTEP, outers[o], 20, 35, 0};
        struct tf_angular_request q = {sizeof q, 0, 5600, 2856, 2, psvr2, 0, 0, 64, 32};
        float hz[64], vt[32];
        CHECK(!tf_angular_build(&p, &q, hz, vt));
        const uint32_t sizes[3][2] = {{5600, 2856}, {4000, 2040}, {2000, 1020}};
        for (unsigned z = 0; z < 3; ++z) {
            id<MTLRasterizationRateMap> before = consumer_map(device, sizes[z][0], sizes[z][1], rh[o], 64, rv[o], 32);
            id<MTLRasterizationRateMap> after = shared_map(device, sizes[z][0], sizes[z][1], hz, 64, vt, 32);
            CHECK(before && after);
            check_same_decoding(before, after);
            [before release];
            [after release];
        }
    }
    puts("PASS: DXMT fixed PS VR2 maps decode identically at three resolutions");

    // 3. Decoding into caller memory equals the cached v1 buffer; layered maps.
    float h0[16], v0[16], h1[16], v1[16];
    for (unsigned i = 0; i < 16; ++i) {
        h0[i] = i == 5 ? 1.f : .3f;
        v0[i] = i == 9 ? 1.f : .4f;
        h1[i] = i == 11 ? 1.f : .25f;
        v1[i] = i == 2 ? 1.f : .5f;
    }
    struct tf_rate_map_layer layers[2] = {{16, 16, h0, v0}, {16, 16, h1, v1}};
    struct tf_rate_map_desc desc = {sizeof desc, 1920, 1080, 2, layers};
    id<MTLRasterizationRateMap> layered = tf_metal_new_rate_map(device, &desc);
    CHECK(layered && layered.layerCount == 2);
    for (uint32_t l = 0; l < 2; ++l) {
        size_t count;
        float *values = decode(layered, l, &count);
        id<MTLBuffer> buffer = tf_metal_copy_coordinate_buffer(layered, l);
        CHECK(buffer && buffer.length == count * sizeof(float) && !memcmp(buffer.contents, values, buffer.length));
        tf_metal_release(buffer);
        free(values);
    }
    tf_metal_release(layered);
    // Invalid descriptions create nothing.
    desc.layers = NULL;
    CHECK(!tf_metal_new_rate_map(device, &desc));
    desc.layers = layers;
    h0[0] = 0;
    CHECK(!tf_metal_new_rate_map(device, &desc));
    h0[0] = .3f;
    CHECK(!tf_metal_new_rate_map(NULL, &desc));
    CHECK(!tf_metal_new_rate_map(device, NULL));
    float scratch[8];
    CHECK(tf_metal_decode_coordinates(@"invalid", 0, scratch, 8) != 0);
    puts("PASS: caller-memory decoding equals cached buffers; invalid descriptions are refused");
    [device release];
    return 0;
} }
