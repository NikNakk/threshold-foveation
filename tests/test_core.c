// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
#include "threshold_foveation.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    assert(tf_abi_version() == TF_ABI_VERSION);
    for (unsigned mask = 0; mask < 8; mask++) {
        enum tf_source expected = mask & 1 ? TF_SOURCE_EXPLICIT_FDM :
            mask & 2 ? TF_SOURCE_RUNTIME : mask & 4 ? TF_SOURCE_IMPLICIT : TF_SOURCE_NONE;
        assert(tf_select_source(mask & 1, mask & 2, mask & 4) == expected);
    }
    puts("PASS: explicit FDM remains authoritative, including full-rate fallback");
    return 0;
}
