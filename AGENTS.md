# Development instructions

Keep this a small backend-neutral helper library. Preserve source-specific
behaviour: explicit application FDM is authoritative even at full rate.
Keep shader compilation, pass selection, GPU conversions and synchronization in
rendering backends. Preserve file-level licensing and notices.

Run the portable source-precedence tests and relevant Metal tests. A GPU-less
Metal test is skipped (exit 77), never reported as a rendering pass. Keep test
assertions enabled in Release builds. Verify the installed C ABI, library paths
and both arm64/x86_64 slices when changing packaging.

Do not add game-specific policy or integration patches here. End-to-end harnesses
and driver adapters belong in their integration repositories.

Owner-requested exception: `integrations/threshold-runtime/` is a review snapshot
of the existing runtime integration work. Keep it outside the library build and
install, preserve upstream ownership/licensing, and distinguish historical desktop
measurements from headset acceptance. This exception does not move driver or
game policy into the shared library API.
