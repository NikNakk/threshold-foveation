// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
#include "threshold_foveation.h"
#include <math.h>

static int rates_valid(const float *rates, uint32_t count) {
    if (!rates || !count || count > TF_MAX_RATE_SAMPLES) return 0;
    for (uint32_t i = 0; i < count; ++i)
        if (!isfinite(rates[i]) || !(rates[i] > 0.f) || rates[i] > 1.f) return 0;
    return 1;
}

int tf_rate_map_desc_valid(const struct tf_rate_map_desc *d) {
    if (!d || d->struct_size < sizeof *d || !d->logical_width || !d->logical_height || d->logical_width > 16384 ||
        d->logical_height > 16384 || !d->layer_count || !d->layers)
        return 0;
    for (uint32_t i = 0; i < d->layer_count; ++i) {
        const struct tf_rate_map_layer *l = &d->layers[i];
        if (!rates_valid(l->horizontal, l->horizontal_count) || !rates_valid(l->vertical, l->vertical_count))
            return 0;
    }
    return 1;
}

int tf_coordinate_table_layout(uint32_t lw, uint32_t lh, uint32_t pw, uint32_t ph,
                               struct tf_coordinate_table_layout *out) {
    if (!out || !lw || !lh || lw > 16384 || lh > 16384 || !pw || !ph || pw > lw || ph > lh) return -1;
    struct tf_coordinate_table_layout l;
    l.inverse_x = 4;
    l.inverse_y = l.inverse_x + pw;
    l.forward_x = l.inverse_y + ph;
    l.forward_y = l.forward_x + lw + 1;
    l.load_x = l.forward_y + lh + 1;
    l.load_y = l.load_x + lw;
    l.float_count = l.load_y + lh;
    *out = l;
    return 0;
}
