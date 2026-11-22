// Copyright 2026 Nick Kennedy
// SPDX-License-Identifier: LGPL-2.1-or-later
// The frozen original in its own translation unit, as Monado compiled it.
#include "reference/legacy_angular.h"
void bench_legacy_build(int shape, float outer, float sigma, float core, float edge, float yaw, float pitch,
                        uint32_t width, uint32_t height, const struct legacy_view *views, unsigned view_count,
                        unsigned columns, unsigned rows, float *horizontal, float *vertical) {
    legacy_build(shape, outer, sigma, core, edge, yaw, pitch, width, height, views, view_count, columns, rows,
                 horizontal, vertical);
}
