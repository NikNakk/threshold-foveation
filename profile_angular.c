// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// Angular rate profiles, extracted from Monado's u_foveation_angular.c (itself
// ported from macOS-wine-xr graphics_native.m). Gaze filtering and fallback
// policy stay in the runtime; this file only evaluates a resolved profile.
// Arithmetic order is kept identical to the original so outputs match bitwise.
#include "threshold_foveation.h"
#include <math.h>

static const float deg = 57.29577951308232f;
static const float half_pi = 1.5707963f;

int tf_view_valid(const struct tf_view *v, uint32_t target_width, uint32_t target_height) {
    return v && v->x >= 0 && v->y >= 0 && v->width > 0 && v->height > 0 &&
           (int64_t)v->x + v->width <= target_width && (int64_t)v->y + v->height <= target_height &&
           isfinite(v->angle_left) && isfinite(v->angle_right) && isfinite(v->angle_up) &&
           isfinite(v->angle_down) && v->angle_left > -half_pi && v->angle_right < half_pi &&
           v->angle_down > -half_pi && v->angle_up < half_pi && v->angle_left < v->angle_right &&
           v->angle_down < v->angle_up;
}

void tf_view_angles(const struct tf_view *v, float x, float y, float *yaw, float *pitch) {
    float l = tanf(v->angle_left), r = tanf(v->angle_right), d = tanf(v->angle_down), u = tanf(v->angle_up);
    *yaw = atanf(l + (x + 1.f) * .5f * (r - l)) * deg;
    *pitch = atanf(d + (y + 1.f) * .5f * (u - d)) * deg;
}

int tf_angular_profile_valid(const struct tf_angular_profile *p) {
    if (!p || p->struct_size < sizeof *p || p->shape > TF_ANGULAR_GAUSSIAN_CORE) return 0;
    if (!isfinite(p->outer_rate) || !(p->outer_rate > 0.f) || p->outer_rate > 1.f) return 0;
    if (!isfinite(p->core_degrees) || p->core_degrees < 0.f || !isfinite(p->edge_degrees) ||
        !(p->edge_degrees > p->core_degrees))
        return 0;
    return p->shape == TF_ANGULAR_SMOOTHSTEP || (isfinite(p->sigma_degrees) && p->sigma_degrees > 0.f);
}

static float smoothstep_rate(float delta, float core, float edge, float outer) {
    float t = (fabsf(delta) - core) / fmaxf(edge - core, .01f);
    t = fminf(1.f, fmaxf(0.f, t));
    t = t * t * (3.f - 2.f * t);
    return 1.f + (outer - 1.f) * t;
}

static inline float axis_rate(const struct tf_angular_profile *p, float delta) {
    if (p->shape == TF_ANGULAR_SMOOTHSTEP) return smoothstep_rate(delta, p->core_degrees, p->edge_degrees, p->outer_rate);
    float d = fabsf(delta);
    if (p->shape == TF_ANGULAR_GAUSSIAN_CORE) d = fmaxf(0.f, d - p->core_degrees);
    float z = d / p->sigma_degrees;
    float g = expf(-.5f * z * z);
    if (p->shape == TF_ANGULAR_GAUSSIAN_FLOOR) return p->outer_rate + (1.f - p->outer_rate) * g;
    return fmaxf(p->outer_rate, g);
}

float tf_angular_axis_rate(const struct tf_angular_profile *p, float delta) { return axis_rate(p, delta); }

static int request_valid(const struct tf_angular_request *r) {
    if (!r || r->struct_size < sizeof *r || (r->flags & ~TF_ANGULAR_FLIP_Y) || !r->views || !r->view_count ||
        r->view_count > TF_MAX_ANGULAR_VIEWS || !r->target_width || !r->target_height ||
        r->target_width > 16384 || r->target_height > 16384 || !r->horizontal_count || !r->vertical_count ||
        r->horizontal_count > TF_MAX_RATE_SAMPLES || r->vertical_count > TF_MAX_RATE_SAMPLES ||
        !isfinite(r->centre_yaw_degrees) || !isfinite(r->centre_pitch_degrees))
        return 0;
    for (uint32_t k = 0; k < r->view_count; ++k)
        if (!tf_view_valid(&r->views[k], r->target_width, r->target_height)) return 0;
    return 1;
}

int tf_angular_build(const struct tf_angular_profile *p, const struct tf_angular_request *t, float *out_h,
                     float *out_v) {
    if (!tf_angular_profile_valid(p) || !request_valid(t) || !out_h || !out_v) return -1;
    const float yaw = t->centre_yaw_degrees, pitch = t->centre_pitch_degrees;
    // Per-view tangents are loop-invariant; the values are those the original
    // computed per sample, so outputs are unchanged.
    float tl[TF_MAX_ANGULAR_VIEWS], tr[TF_MAX_ANGULAR_VIEWS], tu[TF_MAX_ANGULAR_VIEWS], td[TF_MAX_ANGULAR_VIEWS];
    for (uint32_t k = 0; k < t->view_count; ++k) {
        tl[k] = tanf(t->views[k].angle_left), tr[k] = tanf(t->views[k].angle_right);
        tu[k] = tanf(t->views[k].angle_up), td[k] = tanf(t->views[k].angle_down);
    }
    for (uint32_t i = 0; i < t->horizontal_count; ++i) {
        float x = (i + .5f) / t->horizontal_count * t->target_width, rr = p->outer_rate;
        for (uint32_t k = 0; k < t->view_count; ++k) {
            const struct tf_view *v = &t->views[k];
            if (x < v->x || x >= v->x + v->width) continue;
            float l = tl[k], r = tr[k];
            float angle = atanf(l + (x - v->x) / v->width * (r - l)) * deg;
            rr = fmaxf(rr, axis_rate(p, angle - yaw));
        }
        out_h[i] = rr;
    }
    const int flip = (t->flags & TF_ANGULAR_FLIP_Y) != 0;
    for (uint32_t j = 0; j < t->vertical_count; ++j) {
        float y = (j + .5f) / t->vertical_count * t->target_height, rr = p->outer_rate;
        for (uint32_t k = 0; k < t->view_count; ++k) {
            const struct tf_view *v = &t->views[k];
            if (y < v->y || y >= v->y + v->height) continue;
            float u = tu[k], d = td[k];
            float angle = atanf(u - (y - v->y) / v->height * (u - d)) * deg;
            rr = fmaxf(rr, axis_rate(p, angle - pitch));
        }
        out_v[flip ? t->vertical_count - 1 - j : j] = rr;
    }
    return 0;
}
