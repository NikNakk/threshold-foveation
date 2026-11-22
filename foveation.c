// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
#include "threshold_foveation.h"
uint32_t tf_abi_version(void) { return TF_ABI_VERSION; }
uint32_t tf_api_level(void) { return TF_API_LEVEL; }
enum tf_source tf_select_source(int explicit_fdm_present, int runtime_present, int implicit_present) {
    if (explicit_fdm_present) return TF_SOURCE_EXPLICIT_FDM;
    if (runtime_present) return TF_SOURCE_RUNTIME;
    return implicit_present ? TF_SOURCE_IMPLICIT : TF_SOURCE_NONE;
}
