# Threshold Foveation

A small shared library for foveated rendering backends. It provides an
experimental, versioned C ABI for source precedence, portable foveation-profile
mathematics and separable rate-map descriptions, plus optional process-local
Metal adapters. The current consumers are Monado's angular map provider and the
Threshold integrations of DXMT and KosmicKrisp.

The library owns no gaze device, OpenXR session, render pass or command queue.
It is not a runtime, a graphics driver or a GPU submission layer. Explicit
application FDM remains authoritative, including when it renders at full rate.

## Division of responsibilities

| Layer | Owns |
| --- | --- |
| Monado | OpenXR FB/META semantics, runtime policy, gaze acquisition and prediction, gaze quantization/hysteresis/hold, fallback decisions, view information, map caching, selection and per-image association, compositor reconstruction |
| threshold-foveation | Profile mathematics, map descriptions, source precedence, view/angle transformations, validation, retained Metal bindings and coordinate decoding |
| DXMT / KosmicKrisp | Render-pass selection, shader translation, resource-layout tracking, synchronization, map application and GPU reconstruction |
| Applications | Explicit FDM, including full-rate fallback |

## API and ownership

`include/threshold_foveation.h` is the public C ABI. `TF_ABI_VERSION` (1) is the
binary compatibility level and matches the library's SOVERSION; `TF_API_LEVEL`
(2) is the feature level, reported at run time by `tf_api_level()`. Level 2 is
purely additive: every level-1 function, structure and table layout is
unchanged, and drivers built against 0.1 run unmodified on 0.2. A consumer
built against level 2 needs a level-2 library at load time; one that must also
accept 0.1 should resolve level-2 symbols dynamically.

**Level 1**

- Source precedence: explicit FDM, runtime-supplied map, optional implicit policy.
- Metal map dimensions/layer validation.
- Retained map bindings on root Metal textures, shared by their texture views and,
  from 0.3.0, by every copy of the library loaded into the process (a runtime
  client and a driver often bring their own), so one can bind and another find.
- Independently retained map snapshots that survive a later frame's selection.
- Cached inverse/forward/integer-load float tables in the DXMT layout.

**Level 2: portable core** (no Metal, Objective-C or OpenXR dependency)

- `tf_view`, `tf_view_valid`, `tf_view_angles`: a view's rectangle in a target and
  its projection, in the OpenXR `XrFovf` sign convention.
- `tf_angular_profile`, `tf_angular_axis_rate`, `tf_angular_build`: per-axis
  angular rate profiles (smoothstep, clamped Gaussian, Gaussian with floor,
  core plus Gaussian) evaluated over packed or separate views, asymmetric FOVs,
  a foveal centre, any sample counts up to 1024 and an optional bottom-up flip.
  The legacy DXMT/Monado recipe is 64×32 samples over a packed stereo target.
- `tf_rate_map_desc`: a graphics-API-neutral separable rate map (per layer,
  horizontal and vertical rates in (0, 1]).
- `tf_coordinate_table_layout`: the float offsets of the coordinate table, so
  consumers can read it without Metal.

Portable functions are pure: no allocation, no global state, thread-safe. Inputs
are borrowed for the call; outputs are caller-owned arrays. Extensible inputs
begin with `struct_size`. On invalid input a function returns nonzero and leaves
its outputs unchanged. Validation is mathematical only; runtime policy bounds,
such as Monado's accepted angle ranges and gaze step, stay with the caller.

**Level 2: Metal adapters**

- `tf_metal_new_rate_map`: a +1 retained `MTLRasterizationRateMap` for a
  `tf_rate_map_desc`. Each call creates a new map; caching is the caller's.
- `tf_metal_decode_coordinates`: one layer's coordinate table decoded from the
  native map into caller memory, equal to `tf_metal_copy_coordinate_buffer`'s
  values but uncached and without an `MTLBuffer`.

**Level 3: per-view image profiles** (additive; ABI 1 unchanged)

- `tf_image_profile`: per view, its rectangle in an image and per-axis rates at
  up to 64 sample centres, with a publisher revision.
- `tf_image_profile_valid` (portable), `tf_metal_set_texture_profile` and
  `tf_metal_copy_texture_profile`: a runtime publishes the profile beside the map
  it binds on an image; a driver that foveates the application's own targets
  (one eye, half size, both eyes side by side) builds its maps from the rates,
  and treats a newer revision as a new frame. A native map's rates cannot be read
  back, and it does not say where each view lies.

**Level 4: the process's current profile** (additive; ABI 1 unchanged)

- `tf_set_process_profile` and `tf_copy_process_profile`: the runtime's latest per-view
  profile for the whole process, for a driver whose output reaches the runtime's images
  only through another API (an OpenVR layer copying OpenGL frames through D3D11), so no
  runtime image of its own carries a profile. It should describe every view the runtime
  composites, both eyes for stereo, even when each eye has its own swapchain: an image's
  profile describes only the views in that image.
- Revisions order publications; they do not identify content. A runtime may publish a
  new revision with unchanged rates at every acquire, in the middle of an application's
  frame, so a driver compares rates before rebuilding maps, and switches maps only at a
  frame boundary of its own.

**Level 5: the application's frames** (additive; ABI 1 unchanged)

- `tf_end_process_frame` and `tf_process_frame_count`: the runtime counts the frames the
  application finishes (at xrEndFrame), and a driver takes a new profile only at its
  first frame-starting pass after the count changes, so passes of one frame never mix
  maps. A driver's own presents need not line up with the runtime's frames. A count of 0
  means no runtime counts them; a driver then keeps its own boundaries.

**Level 6: the process's profile shared with other processes** (additive; ABI 1 unchanged)

- With `TF_PROCESS_PROFILE_SHARE=<name>` set for both processes, `tf_set_process_profile`
  also writes the profile to a shared-memory object named for the user and `<name>`, and
  `tf_copy_process_profile` in a process with no profile of its own returns it. For an
  application whose OpenXR session runs in a helper process while another process
  renders (a VR mod's helper, for example): the runtime publishes in the helper, the
  renderer's driver reads it there. No functions are added.
- A shared profile counts only while its publisher is alive and has published in the
  last two seconds, and is never returned to the publisher. Frame counts stay per
  process, so the renderer's driver keeps its own frame boundaries.

Metal may quantize or otherwise alter requested rates. A `tf_rate_map_desc` is a
request, not a description of the mapping actually used: rendering coordinates
must always come from the native map.

Objects returned by `tf_metal_copy_*` and `tf_metal_new_*` are retained and must
be released with `tf_metal_release`. Replacing or clearing a texture binding does
not invalidate already-retained snapshots. A profile revision or matching image
dimensions is not a map identity. Backends must record the map used to write
image contents, independently of the newest gaze selection; a newer selection
must never reinterpret an older image.

Metal coordinates remain in texture space; providers resolve vertical flips and
packed views. The library performs no GPU image conversions or submissions.

## What remains platform-specific, and why

- **Map objects, bindings and coordinate decoding** are Metal adapters. The
  mapping a GPU actually uses is defined by the native object, which may quantize
  requested rates, so exact rendering needs native decoding.
- **Gaze filtering, fallback and caching** stay in Monado: they are runtime policy
  and depend on OpenXR session, eye-tracking and swapchain lifetimes.
- **Standard FB foveation levels** stay in Monado's in-tree `u_foveation.c`. Their
  zone mathematics is already graphics-API-neutral, and the standards-facing
  path must build without external dependencies for upstream review.
- **DXMT's fixed PS VR2 profile** stays in DXMT, whose library dependency is
  optional. Its 64×32 maps are proven Metal-identical to `tf_angular_build`
  (tests below), so it can switch whenever that dependency becomes mandatory.
- **Shader formats, pass selection, layout tracking and reconstruction** stay in
  DXMT (D3D11, DXBC/AIR) and KosmicKrisp (Vulkan, NIR/MSL), whose render-pass and
  synchronization models a small C library cannot replace.

## Build, test and install

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PWD/install"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build
```

For a universal macOS library usable by both arm64 hosts and x86_64 Wine:

```sh
cmake -S . -B build-universal -DCMAKE_BUILD_TYPE=Release \
  '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64' -DCMAKE_INSTALL_PREFIX="$PWD/install-universal"
cmake --build build-universal --parallel
ctest --test-dir build-universal --output-on-failure
for t in test_core test_profiles test_metal test_metal_profiles; do arch -x86_64 build-universal/$t; done
cmake --install build-universal
```

`-DTF_ENABLE_METAL=OFF` builds only the portable core, which is what Linux and
Windows build; on macOS it checks that the core has no Metal dependency.

The Metal tests exit 77 when no Metal device is available; CTest reports that as
skipped. A skip is not GPU validation. Test assertions stay enabled in Release.
Headset hardware is not needed for the local tests.

The install prefix has `include/`, `lib/`, CMake package files, a pkg-config file
and licence notices. On macOS, ABI 1 installs as
`lib/libthreshold_foveation.1.dylib` with an `@rpath` install name.

```cmake
find_package(ThresholdFoveation 0.2 CONFIG REQUIRED)
target_link_libraries(my_backend PRIVATE ThresholdFoveation::threshold_foveation)
```

## Validation

Reference outputs were captured from the pre-extraction generators before the
move: Monado full-stack `f2b8c8733` `u_foveation_angular.c`, DXMT `3f03b52`
`winemetal_fixed_psvr2_profile.h` and the macOS-wine-xr `6f83c58` KosmicKrisp
push loop (`tests/reference/`, regenerated by `capture_reference.c`).

- `portable_profiles` (all platforms): 80 Monado recipes (4 targets including
  packed, separate-eye and gapped layouts with asymmetric FOVs; 5 shape/parameter
  sets; 4 gaze states) are bitwise equal to a frozen copy of the original code,
  and to the captured arm64 bits on Apple arm64. Other libm builds differ from
  the capture by at most 6e-7. 4,000 randomised geometries, centres, view counts
  and sample counts are bitwise equal to the frozen original. DXMT's fixed
  profile and the KosmicKrisp per-eye push (both orientations) agree within
  float rounding (2e-6). Flips, validation failures and table layout are checked.
- `metal_profile_equivalence` (macOS): maps from the shared generator decode
  bitwise like the maps Monado builds from its own recipes (20 PS VR2 cases) and
  like DXMT's fixed maps at 5600×2856, 4000×2040 and 2000×1020. Caller-memory
  decoding equals the cached buffer for layered maps.
- Binaries built against 0.1 (`test_core`, `test_metal`, threshold-runtime's DXMT
  coordinate-parity check and KosmicKrisp's explicit-FDM precedence probe,
  including a conflicting external map on an explicit target) pass unmodified
  against the 0.2 library on arm64 and, where built, x86_64/Rosetta.

`bench_profiles` times `tf_angular_build` against the frozen original compiled in
its own translation unit, as Monado compiled it (Apple M5, best of five, 64×32
packed PS VR2 recipe):

| Shape | arm64 shared / original (ns) | x86_64 Rosetta shared / original (ns) |
| --- | ---: | ---: |
| smoothstep | 466 / 832 | 882 / 2262 |
| gaussian-clamped | 583 / 1026 | 1784 / 2682 |
| gaussian-floor | 585 / 1028 | 1778 / 2666 |
| gaussian-core | 609 / 1034 | 1667 / 2783 |

The speed-up comes from computing each view's tangents once per recipe rather
than per sample; the values, and therefore the outputs, are unchanged. Recipes
are built only on a map-cache miss. No GPU timing is attributed to this change.

## Scope and integration

Driver patches, OpenXR adapters, game profiles and end-to-end fixtures remain in
Threshold Runtime and the driver repositories. Consumers should pin an exact
release commit; these are experimental helper releases, not a claim of complete
game or headset support. Hardware acceptance is a separate gate.

The library does not choose when an image must be reconstructed. An image
submitted to a compositor must be either ordinary, or paired with exactly the
map used to render it. Backends must not reconstruct an image and also request
compositor reconstruction. Monado map-query/selection semantics are a separate
transport contract.

## Licensing

Licences follow the code's origin, file by file:

- MIT: the public header, the whole portable core (source precedence in
  `foveation.c`, angular profiles in `profile_angular.c`, rate-map descriptions
  and table layout in `rate_map.c`), build scaffolding and all tests and
  reference data. The profile code was extracted from LGPL Monado and
  macOS-wine-xr files, but its author wrote all of it and relicenses it here.
- LGPL-2.1-or-later: the Metal adapters (`metal.m`), whose coordinate-table
  construction is adapted from DXMT.

A build with `-DTF_ENABLE_METAL=OFF` (Linux, Windows) is therefore MIT only;
the macOS dylib also includes the LGPL Metal adapters. See file headers, `NOTICE`,
`COPYING.LIB` and `LICENSE.MIT`.
