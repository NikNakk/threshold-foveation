// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// Profile-generation benchmark: the shared generator against the frozen
// pre-extraction loop, same compiler and flags. Not a test; prints timings.
#include "threshold_foveation.h"
#include "reference/legacy_angular.h"
// Defined in bench_legacy.c so neither side is inlined into the timing loop.
void bench_legacy_build(int shape, float outer, float sigma, float core, float edge, float yaw, float pitch,
                        uint32_t width, uint32_t height, const struct legacy_view *views, unsigned view_count,
                        unsigned columns, unsigned rows, float *horizontal, float *vertical);
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
    const unsigned iterations = argc > 1 ? (unsigned)atoi(argv[1]) : 200000;
    const float R = .017453292519943295f;
    const struct tf_view views[2] = {{0, 0, 2800, 2856, -61.5f * R, 43.5f * R, 53.f * R, -53.f * R},
                                     {2800, 0, 2800, 2856, -43.5f * R, 61.5f * R, 53.f * R, -53.f * R}};
    const struct legacy_view lviews[2] = {{0, 0, 2800, 2856, -61.5f * R, 43.5f * R, 53.f * R, -53.f * R},
                                          {2800, 0, 2800, 2856, -43.5f * R, 61.5f * R, 53.f * R, -53.f * R}};
    const char *names[4] = {"smoothstep", "gaussian-clamped", "gaussian-floor", "gaussian-core"};
    const float sigma[4] = {0, 28.863f, 20.898f, 8.264f};
    volatile float sink = 0;
    printf("shape,iterations,shared_ns_per_recipe,legacy_ns_per_recipe,ratio\n");
    for (uint32_t shape = 0; shape < 4; ++shape) {
        struct tf_angular_profile p = {sizeof p, shape, .3f, 20, 35, sigma[shape]};
        double best_shared = 1e30, best_legacy = 1e30;
        for (int round = 0; round < 5; ++round) {
            float h[64], v[32];
            double t0 = now();
            for (unsigned i = 0; i < iterations; ++i) {
                // Vary the centre so the work cannot be hoisted out of the loop.
                struct tf_angular_request q = {sizeof q, 0, 5600, 2856, 2, views, (float)(i & 15), -(float)(i & 7),
                                               64, 32};
                tf_angular_build(&p, &q, h, v);
                sink += h[i & 63];
            }
            double t1 = now();
            for (unsigned i = 0; i < iterations; ++i) {
                bench_legacy_build((int)shape, .3f, sigma[shape], 20, 35, (float)(i & 15), -(float)(i & 7), 5600, 2856,
                             lviews, 2, 64, 32, h, v);
                sink += h[i & 63];
            }
            double t2 = now();
            if (t1 - t0 < best_shared) best_shared = t1 - t0;
            if (t2 - t1 < best_legacy) best_legacy = t2 - t1;
        }
        printf("%s,%u,%.1f,%.1f,%.3f\n", names[shape], iterations, best_shared / iterations * 1e9,
               best_legacy / iterations * 1e9, best_shared / best_legacy);
    }
    return sink == 12345.f;
}
