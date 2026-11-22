# Development instructions

Keep this a small backend-neutral helper library. Portable files must not depend
on Metal, Objective-C or OpenXR; gaze filtering and runtime policy stay in Monado. Preserve source-specific
behaviour: explicit application FDM is authoritative even at full rate.
Keep shader compilation, pass selection, GPU conversions and synchronization in
rendering backends. Preserve file-level licensing and notices.

Run the portable source-precedence and profile tests and the relevant Metal tests.
Profile changes must keep the frozen-original and captured-reference comparisons
passing; regenerate tests/reference only from the original sources. A GPU-less
Metal test is skipped (exit 77), never reported as a rendering pass. Keep test
assertions enabled in Release builds. Verify the installed C ABI, library paths
and both arm64/x86_64 slices when changing packaging.

Do not add game-specific policy or integration patches here. End-to-end harnesses
and driver adapters belong in their integration repositories.
