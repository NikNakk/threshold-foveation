# Foveation integration review bundle

This owner-requested snapshot collects the Threshold Runtime foveation work for
review alongside the shared library. It is not a complete runtime checkout, and
is not built or installed by the library. Driver adapters and Monado policy keep
their existing ownership; no library ABI, rendering default or stay-warped path
is changed by publishing this bundle. Explicit application FDM remains authoritative.

Start with [the integration guide](foveation/README.md),
[the profile study and headset instructions](foveation/profiles/README.md),
[desktop validation](foveation/desktop-validation.md) and
[performance evidence](foveation/performance.md).
The plots and curated results are included under `foveation/profiles/results`.
GPU timings are historical desktop measurements, not headset results or promises
of Gaussian performance savings. The headset launcher has only been preflighted.

## Applying the snapshot

Use a Threshold Runtime checkout at the `runtime_base` in `snapshot.json`.
Overlay `foveation/`, `android/zink/` and `docs/` from this directory, then run:

```sh
git apply /absolute/path/to/this/bundle/patches/runtime-host-foveation.patch
```

Run the documented commands from that runtime checkout. The host patch contains
only foveation changes; unrelated APK and launcher work is excluded. Existing
runtime files supply the rest of the host and build infrastructure. Alternatively,
analysis tools accept explicit source/build paths as documented in their help.

`foveation/integration.json` pins the library, Monado, Wine and DXMT sources.
The maintained Monado patch captures the new work against its maintained base;
the full composed GLES stack still requires the documented local unified-buffer
prerequisite. This bundle does not publish that unrelated prerequisite or claim
a fully standalone, remotely reproducible GLES stack. See integration recipes
for prerequisites before building. Historical manifests retain original local
paths as provenance; those paths are not portable installation defaults.

`snapshot.json` records input file hashes and the runtime base. File-level licence
headers and notices apply independently, including the bundled LGPL material.
This is a review branch, not a new library release or headset acceptance.

## Publication checks (20 November 2026)

- Universal arm64/x86_64 Release build succeeded.
- Native source-precedence and Metal map tests passed; Rosetta Metal tests passed.
- Host patch passes `git apply --check` against the recorded runtime base.
- All 12 Python scripts parse; the headset launcher dry run succeeds with explicit
  prepared local paths, without launching hardware.
- Descriptor geometry validation passes for 75 fixed maps at each of 100% and
  140% scale, and 75 tracked maps at 140% scale.
- Library sources, ABI and build/install definitions are unchanged.

Patch context, generated SVG/CSV and upstream licence text retain their original
bytes, including whitespace conventions; these are excluded from prose/source
whitespace checks. Existing result manifests describe earlier validation runs.
