// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// Frozen copy of the pre-extraction generator: Monado full-stack f2b8c8733
// u_foveation_angular.c rate(), axis_rate() and the build_recipe() loops,
// with the gaze/fallback policy resolved by the caller. Test-only; keep it
// independent of the implementation under test.
#ifndef TF_LEGACY_ANGULAR_H
#define TF_LEGACY_ANGULAR_H
#include <math.h>
#include <stdint.h>
struct legacy_view { int32_t x, y, width, height; float left, right, up, down; };
static const float legacy_deg = 57.29577951308232f;
static float legacy_rate(float delta, float core, float edge, float outer) {
    float t = (fabsf(delta) - core) / fmaxf(edge - core, .01f);
    t = fminf(1.f, fmaxf(0.f, t));
    t = t * t * (3.f - 2.f * t);
    return 1.f + (outer - 1.f) * t;
}
static float legacy_axis_rate(int shape, float outer, float sigma, float delta, float core, float edge) {
    if (shape == 0) return legacy_rate(delta, core, edge, outer);
    float d = fabsf(delta);
    if (shape == 3) d = fmaxf(0.f, d - core);
    float z = d / sigma;
    float g = expf(-.5f * z * z);
    if (shape == 2) return outer + (1.f - outer) * g;
    return fmaxf(outer, g);
}
// The original hard-codes 64x32 and two views; counts are parameters here.
static void legacy_build(int shape, float outer, float sigma, float core, float edge, float yaw, float pitch,
                         uint32_t width, uint32_t height, const struct legacy_view *views, unsigned view_count,
                         unsigned columns, unsigned rows, float *horizontal, float *vertical) {
    for (unsigned i = 0; i < columns; ++i) {
        float x = (i + .5f) / columns * width, rr = outer;
        for (unsigned k = 0; k < view_count; ++k) {
            const struct legacy_view *v = &views[k];
            if (x < v->x || x >= v->x + v->width) continue;
            float l = tanf(v->left), r = tanf(v->right);
            float angle = atanf(l + (x - v->x) / v->width * (r - l)) * legacy_deg;
            rr = fmaxf(rr, legacy_axis_rate(shape, outer, sigma, angle - yaw, core, edge));
        }
        horizontal[i] = rr;
    }
    for (unsigned j = 0; j < rows; ++j) {
        float y = (j + .5f) / rows * height, rr = outer;
        for (unsigned k = 0; k < view_count; ++k) {
            const struct legacy_view *v = &views[k];
            if (y < v->y || y >= v->y + v->height) continue;
            float u = tanf(v->up), d = tanf(v->down);
            float angle = atanf(u - (y - v->y) / v->height * (u - d)) * legacy_deg;
            rr = fmaxf(rr, legacy_axis_rate(shape, outer, sigma, angle - pitch, core, edge));
        }
        vertical[j] = rr;
    }
}
#endif
