// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
// Internal: the process profile shared between processes (API level 6).
#ifndef THRESHOLD_FOVEATION_PROCESS_SHARE_H
#define THRESHOLD_FOVEATION_PROCESS_SHARE_H
#include "threshold_foveation.h"

// Mirrors this process's profile (NULL: clears it) into the share named by
// TF_PROCESS_PROFILE_SHARE. Does nothing when the variable is unset.
__attribute__((visibility("hidden"))) void tf_share_publish(const struct tf_image_profile *profile);
// Copies another live process's shared profile: 0 when found, 1 when none.
__attribute__((visibility("hidden"))) int tf_share_copy(struct tf_image_profile *out);

#endif
