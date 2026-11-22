// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
#include "threshold_foveation.h"
uint32_t tf_abi_version(void) { return TF_ABI_VERSION; }
uint32_t tf_api_level(void) { return TF_API_LEVEL; }
enum tf_source tf_select_source(int explicit_fdm_present, int runtime_present, int implicit_present) {
    if (explicit_fdm_present) return TF_SOURCE_EXPLICIT_FDM;
    if (runtime_present) return TF_SOURCE_RUNTIME;
    return implicit_present ? TF_SOURCE_IMPLICIT : TF_SOURCE_NONE;
}

int tf_image_profile_valid(const struct tf_image_profile *p, uint32_t image_width, uint32_t image_height) {
    if (!p || p->struct_size < sizeof(*p) || p->flags || !p->sample_count ||
        p->sample_count > TF_IMAGE_PROFILE_SAMPLES || !p->view_count || p->view_count > 2 ||
        !image_width || !image_height) return -1;
    for (uint32_t v = 0; v < p->view_count; v++) {
        const struct tf_image_profile_view *view = &p->views[v];
        if (view->x < 0 || view->y < 0 || !view->width || !view->height ||
            (uint64_t)view->x + view->width > image_width || (uint64_t)view->y + view->height > image_height)
            return -1;
        for (uint32_t i = 0; i < p->sample_count; i++) {
            float h = view->horizontal[i], w = view->vertical[i];
            if (!(h > 0.f && h <= 1.f) || !(w > 0.f && w <= 1.f)) return -1;
        }
    }
    return 0;
}
