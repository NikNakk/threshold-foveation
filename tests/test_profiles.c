// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// Portable profile tests. Built without Metal; runs on Linux, macOS and Windows.
#include "threshold_foveation.h"
#include "reference/legacy_angular.h"
#include "reference/captured_arm64.inc"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const float R = .017453292519943295f;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); abort(); } } while (0)

static struct tf_view view(int32_t x, int32_t y, int32_t w, int32_t h, float l, float r, float u, float d) {
    return (struct tf_view){x, y, w, h, l, r, u, d};
}
static struct legacy_view legacy(const struct tf_view *v) {
    return (struct legacy_view){v->x, v->y, v->width, v->height, v->angle_left, v->angle_right, v->angle_up,
                                v->angle_down};
}
static struct tf_angular_profile profile(uint32_t shape, float outer, float core, float edge, float sigma) {
    return (struct tf_angular_profile){sizeof(struct tf_angular_profile), shape, outer, core, edge, sigma};
}
static struct tf_angular_request request(uint32_t w, uint32_t h, const struct tf_view *views, uint32_t n,
                                         float yaw, float pitch, uint32_t columns, uint32_t rows) {
    return (struct tf_angular_request){sizeof(struct tf_angular_request), 0, w, h, n, views, yaw, pitch, columns,
                                       rows};
}
static int bits_equal(const float *a, const float *b, unsigned n) { return !memcmp(a, b, n * sizeof *a); }
static float max_difference(const float *a, const float *b, unsigned n) {
    float m = 0;
    for (unsigned i = 0; i < n; ++i) m = fmaxf(m, fabsf(a[i] - b[i]));
    return m;
}

// The targets, configs and gaze histories of reference/captured_arm64.inc.
static const struct tf_view psvr2_left = {0, 0, 2800, 2856, -61.5f * R, 43.5f * R, 53.f * R, -53.f * R};
static const struct tf_view psvr2_right = {2800, 0, 2800, 2856, -43.5f * R, 61.5f * R, 53.f * R, -53.f * R};
static struct { uint32_t width, height; struct tf_view views[2]; } targets[REF_TARGETS];
static const struct { float outer, core, edge; int eye_tracked; uint32_t shape; float sigma; } configs[REF_CONFIGS] = {
    {.3f, 20, 35, 1, TF_ANGULAR_SMOOTHSTEP, 0},          {.3f, 20, 35, 1, TF_ANGULAR_GAUSSIAN_CLAMPED, 28.863f},
    {.3f, 20, 35, 1, TF_ANGULAR_GAUSSIAN_FLOOR, 20.898f}, {.3f, 20, 35, 1, TF_ANGULAR_GAUSSIAN_CORE, 8.264f},
    {.45f, 12, 27, 0, TF_ANGULAR_GAUSSIAN_CLAMPED, 15.f}};
static const struct { float yaw, pitch; int have; } histories[REF_HISTORIES] = {
    {0, 0, 0}, {0, 0, 1}, {12, -6, 1}, {-30, 20, 1}};

static void setup_targets(void) {
    targets[0].width = 5600, targets[0].height = 2856, targets[0].views[0] = psvr2_left, targets[0].views[1] = psvr2_right;
    targets[1].width = 1024, targets[1].height = 512;
    targets[1].views[0] = view(0, 0, 512, 512, -.9f, .8f, .85f, -.8f);
    targets[1].views[1] = view(512, 0, 512, 512, -.8f, .9f, .85f, -.8f);
    targets[2].width = 2800, targets[2].height = 2856;
    targets[2].views[0] = targets[2].views[1] = view(0, 0, 2800, 2856, -61.5f * R, 43.5f * R, 53.f * R, -53.f * R);
    targets[3].width = 3000, targets[3].height = 1600;
    targets[3].views[0] = view(0, 0, 1400, 1500, -.95f, .7f, .9f, -.75f);
    targets[3].views[1] = view(1500, 100, 1400, 1500, -.7f, .95f, .9f, -.75f);
}

// Monado's runtime policy, reproduced as its wrapper applies it: without
// tracked gaze, a broad 20-35 degree smoothstep centred straight ahead.
static void resolve_monado_policy(unsigned c, unsigned h, struct tf_angular_profile *p, float *yaw, float *pitch) {
    int have = histories[h].have;
    uint32_t shape = configs[c].shape;
    if (configs[c].eye_tracked && !have && shape != TF_ANGULAR_SMOOTHSTEP) shape = TF_ANGULAR_SMOOTHSTEP;
    *p = profile(shape, configs[c].outer, have ? configs[c].core : 20.f, have ? configs[c].edge : 35.f,
                 configs[c].sigma);
    *yaw = have ? histories[h].yaw : 0.f;
    *pitch = have ? histories[h].pitch : 0.f;
}

static void test_captured_monado_recipes(void) {
    float worst = 0;
    unsigned exact = 0;
    for (unsigned n = 0; n < sizeof ref_cases / sizeof ref_cases[0]; ++n) {
        const struct ref_case *rc = &ref_cases[n];
        struct tf_angular_profile p;
        float yaw, pitch, hz[64], vt[32], lh[64], lv[32];
        resolve_monado_policy(rc->config, rc->history, &p, &yaw, &pitch);
        struct tf_angular_request q = request(targets[rc->target].width, targets[rc->target].height,
                                              targets[rc->target].views, 2, yaw, pitch, 64, 32);
        CHECK(tf_angular_build(&p, &q, hz, vt) == 0);
        // Bitwise against the frozen original compiled here, on every platform.
        struct legacy_view lviews[2] = {legacy(&targets[rc->target].views[0]), legacy(&targets[rc->target].views[1])};
        legacy_build(p.shape, p.outer_rate, p.sigma_degrees, p.core_degrees, p.edge_degrees, yaw, pitch, q.target_width,
                     q.target_height, lviews, 2, 64, 32, lh, lv);
        CHECK(bits_equal(hz, lh, 64) && bits_equal(vt, lv, 32));
        // Against outputs captured from the original build on macOS arm64.
        exact += bits_equal(hz, rc->h, 64) && bits_equal(vt, rc->v, 32);
        worst = fmaxf(worst, fmaxf(max_difference(hz, rc->h, 64), max_difference(vt, rc->v, 32)));
    }
    const unsigned total = sizeof ref_cases / sizeof ref_cases[0];
#if defined(__APPLE__) && defined(__aarch64__)
    CHECK(exact == total); // same libm as the capture: identical bits
#endif
    CHECK(worst <= 1e-5f); // other libm implementations may differ in the last bits
    printf("PASS: %u captured Monado recipes (%u bitwise, max |diff| %g)\n", total, exact, worst);
}

// DXMT_STAY_WARPED_FIXED_PROFILE=psvr2: the same smoothstep recipe evaluated
// with DXMT's own constants. Rates agree to float rounding.
static void test_dxmt_fixed_profile(void) {
    const float outers[2] = {.3f, .5f};
    const float *rh[2] = {ref_dxmt_h_0, ref_dxmt_h_1}, *rv[2] = {ref_dxmt_v_0, ref_dxmt_v_1};
    const struct tf_view views[2] = {psvr2_left, psvr2_right};
    for (unsigned o = 0; o < 2; ++o) {
        struct tf_angular_profile p = profile(TF_ANGULAR_SMOOTHSTEP, outers[o], 20, 35, 0);
        struct tf_angular_request q = request(5600, 2856, views, 2, 0, 0, 64, 32);
        float hz[64], vt[32];
        CHECK(tf_angular_build(&p, &q, hz, vt) == 0);
        CHECK(max_difference(hz, rh[o], 64) <= 2e-6f && max_difference(vt, rv[o], 32) <= 2e-6f);
    }
    puts("PASS: DXMT fixed PS VR2 profile within float rounding");
}

// The Wine bridge's KosmicKrisp push: per-eye horizontal rates over each eye's
// own target and one vertical axis, optionally bottom-up (OpenGL).
static void test_separate_eyes_and_flip(void) {
    const struct tf_view eyes[2] = {view(0, 0, 2800, 2856, -61.5f * R, 43.5f * R, 53.f * R, -53.f * R),
                                    view(0, 0, 2800, 2856, -43.5f * R, 61.5f * R, 53.f * R, -53.f * R)};
    struct tf_angular_profile p = profile(TF_ANGULAR_SMOOTHSTEP, .3f, 20, 35, 0);
    for (int mode = 1; mode <= 2; ++mode) {
        float h[2][64], v[2][64], vertical[64];
        for (unsigned e = 0; e < 2; ++e) {
            struct tf_angular_request q = request(2800, 2856, &eyes[e], 1, 10.f, -8.f, 64, 64);
            q.flags = mode == 2 ? TF_ANGULAR_FLIP_Y : 0;
            CHECK(tf_angular_build(&p, &q, h[e], v[e]) == 0);
        }
        for (unsigned i = 0; i < 64; ++i) vertical[i] = fmaxf(v[0][i], v[1][i]);
        const float *rh0 = mode == 1 ? ref_kk_h0_1 : ref_kk_h0_2, *rh1 = mode == 1 ? ref_kk_h1_1 : ref_kk_h1_2;
        const float *rv = mode == 1 ? ref_kk_v_1 : ref_kk_v_2;
        CHECK(max_difference(h[0], rh0, 64) <= 2e-6f && max_difference(h[1], rh1, 64) <= 2e-6f);
        CHECK(max_difference(vertical, rv, 64) <= 2e-6f);
    }
    // A flip reverses the vertical axis and leaves the horizontal axis alone.
    struct tf_angular_request q = request(2800, 2856, &eyes[0], 1, 3.f, 17.f, 48, 40);
    float h0[48], v0[40], h1[48], v1[40];
    CHECK(tf_angular_build(&p, &q, h0, v0) == 0);
    q.flags = TF_ANGULAR_FLIP_Y;
    CHECK(tf_angular_build(&p, &q, h1, v1) == 0);
    CHECK(bits_equal(h0, h1, 48));
    for (unsigned j = 0; j < 40; ++j) CHECK(v0[j] == v1[39 - j]);
    puts("PASS: separate-eye targets and vertical flips");
}

// Randomised geometry, gaze and sample counts against the frozen original.
static void test_sweep(void) {
    uint32_t seed = 12345;
#define RND() (seed = seed * 1664525u + 1013904223u, (seed >> 8) * (1.f / 16777216.f))
    unsigned cases = 0;
    for (unsigned n = 0; n < 4000; ++n) {
        uint32_t w = 64 + (uint32_t)(RND() * 6000), h = 64 + (uint32_t)(RND() * 3000);
        unsigned vc = 1 + (unsigned)(RND() * 3.99f);
        struct tf_view views[4];
        struct legacy_view lviews[4];
        for (unsigned k = 0; k < vc; ++k) {
            int32_t vw = 1 + (int32_t)(RND() * (w - 1)), vh = 1 + (int32_t)(RND() * (h - 1));
            int32_t vx = (int32_t)(RND() * (w - vw)), vy = (int32_t)(RND() * (h - vh));
            float l = -(.05f + RND() * 1.4f), r = .05f + RND() * 1.4f, u = .05f + RND() * 1.4f, d = -(.05f + RND() * 1.4f);
            views[k] = view(vx, vy, vw, vh, l, r, u, d);
            lviews[k] = legacy(&views[k]);
        }
        uint32_t shape = (uint32_t)(RND() * 3.99f);
        float core = RND() * 30.f, edge = core + 1.f + RND() * 40.f;
        float outer = .1f + RND() * .9f, sigma = .5f + RND() * 60.f;
        struct tf_angular_profile p = profile(shape, outer, core, edge, sigma);
        float yaw = (RND() - .5f) * 90.f, pitch = (RND() - .5f) * 90.f;
        uint32_t columns = 1 + (uint32_t)(RND() * 127), rows = 1 + (uint32_t)(RND() * 127);
        struct tf_angular_request q = request(w, h, views, vc, yaw, pitch, columns, rows);
        float hz[128], vt[128], lh[128], lv[128];
        CHECK(tf_angular_build(&p, &q, hz, vt) == 0);
        legacy_build(shape, p.outer_rate, p.sigma_degrees, core, edge, yaw, pitch, w, h, lviews, vc, columns, rows, lh,
                     lv);
        CHECK(bits_equal(hz, lh, columns) && bits_equal(vt, lv, rows));
        for (unsigned i = 0; i < columns; ++i) CHECK(hz[i] >= p.outer_rate && hz[i] <= 1.f);
        for (unsigned j = 0; j < rows; ++j) CHECK(vt[j] >= p.outer_rate && vt[j] <= 1.f);
        cases++;
    }
    printf("PASS: %u randomised geometries bitwise equal to the frozen original\n", cases);
}

static void test_angles_and_shapes(void) {
    // tf_view_angles matches Monado's u_foveation_angular_angles.
    struct tf_view v = psvr2_left;
    float yaw, pitch;
    tf_view_angles(&v, 0, 0, &yaw, &pitch);
    float l = tanf(v.angle_left), r = tanf(v.angle_right);
    CHECK(yaw == atanf(l + .5f * (r - l)) * legacy_deg);
    CHECK(fabsf(pitch) < 1e-5f);
    tf_view_angles(&v, -1, 1, &yaw, &pitch);
    CHECK(fabsf(yaw + 61.5f) < 1e-3f && fabsf(pitch - 53.f) < 1e-3f);
    // Shapes: symmetric, monotonic, bounded, and equal to the frozen formulas.
    for (uint32_t shape = 0; shape <= 3; ++shape) {
        struct tf_angular_profile p = profile(shape, .3f, 20, 35, 15);
        float last = 1;
        for (int a = 0; a <= 90; ++a) {
            float x = tf_angular_axis_rate(&p, (float)a);
            CHECK(x == tf_angular_axis_rate(&p, -(float)a));
            CHECK(x >= .3f && x <= 1.f && x <= last);
            CHECK(x == legacy_axis_rate((int)shape, .3f, 15, (float)a, 20, 35));
            last = x;
        }
        CHECK(tf_angular_axis_rate(&p, 0) == 1.f);
    }
    puts("PASS: view angles and profile shapes");
}

static void test_validation(void) {
    const struct tf_view views[2] = {psvr2_left, psvr2_right};
    struct tf_angular_profile p = profile(TF_ANGULAR_SMOOTHSTEP, .3f, 20, 35, 0);
    struct tf_angular_request q = request(5600, 2856, views, 2, 0, 0, 64, 32);
    float hz[64], vt[32], sentinel[64];
    for (unsigned i = 0; i < 64; ++i) sentinel[i] = hz[i] = vt[i % 32] = -1.f;
#define REJECT(mutation) do { struct tf_angular_profile pp = p; struct tf_angular_request qq = q; \
        struct tf_view vv[2] = {views[0], views[1]}; qq.views = vv; (void)pp; (void)vv; mutation; \
        CHECK(tf_angular_build(&pp, &qq, hz, vt) != 0); CHECK(bits_equal(hz, sentinel, 64)); } while (0)
    REJECT(pp.struct_size = 4);
    REJECT(pp.shape = 4);
    REJECT(pp.outer_rate = 0);
    REJECT(pp.outer_rate = 1.5f);
    REJECT(pp.outer_rate = NAN);
    REJECT(pp.edge_degrees = pp.core_degrees);
    REJECT(pp.core_degrees = -1);
    REJECT(pp.shape = TF_ANGULAR_GAUSSIAN_CLAMPED; pp.sigma_degrees = 0);
    REJECT(qq.struct_size = 8);
    REJECT(qq.flags = 2);
    REJECT(qq.view_count = 0);
    REJECT(qq.view_count = TF_MAX_ANGULAR_VIEWS + 1);
    REJECT(qq.views = NULL);
    REJECT(qq.horizontal_count = 0);
    REJECT(qq.vertical_count = TF_MAX_RATE_SAMPLES + 1);
    REJECT(qq.target_width = 0);
    REJECT(qq.centre_yaw_degrees = INFINITY);
    REJECT(vv[1].x = INT32_MAX);
    REJECT(vv[1].x = 2801);
    REJECT(vv[0].angle_up = 1.58f);
    REJECT(vv[0].angle_up = NAN);
    REJECT(vv[0].angle_left = vv[0].angle_right);
    CHECK(tf_angular_build(&p, &q, NULL, vt) != 0);
    CHECK(!tf_angular_profile_valid(NULL));
    // Smoothstep ignores sigma, so zero is valid there.
    CHECK(tf_angular_profile_valid(&p));
    puts("PASS: invalid profiles, requests and views are rejected without writing outputs");
}

static void test_rate_map_desc_and_layout(void) {
    float h[16], v[8];
    for (unsigned i = 0; i < 16; ++i) h[i] = .5f;
    for (unsigned i = 0; i < 8; ++i) v[i] = 1.f;
    struct tf_rate_map_layer layer = {16, 8, h, v};
    struct tf_rate_map_desc d = {sizeof d, 1920, 1080, 1, &layer};
    CHECK(tf_rate_map_desc_valid(&d));
    d.struct_size = 4; CHECK(!tf_rate_map_desc_valid(&d)); d.struct_size = sizeof d;
    d.logical_width = 16385; CHECK(!tf_rate_map_desc_valid(&d)); d.logical_width = 1920;
    d.layer_count = 0; CHECK(!tf_rate_map_desc_valid(&d)); d.layer_count = 1;
    h[3] = 0; CHECK(!tf_rate_map_desc_valid(&d)); h[3] = 1.01f; CHECK(!tf_rate_map_desc_valid(&d));
    h[3] = NAN; CHECK(!tf_rate_map_desc_valid(&d)); h[3] = .5f;
    layer.vertical = NULL; CHECK(!tf_rate_map_desc_valid(&d)); layer.vertical = v;
    CHECK(tf_rate_map_desc_valid(&d));
    struct tf_coordinate_table_layout t;
    CHECK(tf_coordinate_table_layout(1920, 1080, 1200, 900, &t) == 0);
    // The existing DXMT/v1 buffer size and order.
    CHECK(t.float_count == 4 + 1200 + 900 + 2 * (1920 + 1080) + 2);
    CHECK(t.inverse_x == 4 && t.inverse_y == 1204 && t.forward_x == 2104 && t.forward_y == 2104 + 1921);
    CHECK(t.load_x == t.forward_y + 1081 && t.load_y == t.load_x + 1920 && t.float_count == t.load_y + 1080);
    CHECK(tf_coordinate_table_layout(1920, 1080, 1921, 900, &t) != 0);
    CHECK(tf_coordinate_table_layout(0, 1080, 1, 1, &t) != 0);
    puts("PASS: rate-map descriptions and coordinate-table layout");
}

int main(void) {
    CHECK(tf_api_level() == TF_API_LEVEL && tf_abi_version() == TF_ABI_VERSION);
    setup_targets();
    test_captured_monado_recipes();
    test_dxmt_fixed_profile();
    test_separate_eyes_and_flip();
    test_sweep();
    test_angles_and_shapes();
    test_validation();
    test_rate_map_desc_and_layout();
    return 0;
}
