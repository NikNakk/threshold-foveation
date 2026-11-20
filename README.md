# Threshold Foveation

A small shared helper library for foveated rendering backends. It provides an
experimental C ABI for source precedence and process-local Metal map utilities.
The current consumers are the Threshold integrations of DXMT and KosmicKrisp.

The library owns no gaze device, OpenXR session, render pass or command queue.
Explicit application FDM remains authoritative, including when it renders at
full rate. Rendering backends retain their shader translation, pass selection,
image-layout tracking, barriers, resolves and reconstruction.

## API and ownership

`include/threshold_foveation.h` is the public ABI (version 1). It provides:

- Source precedence: explicit FDM, runtime-supplied map, optional implicit policy.
- Metal map dimensions/layer validation.
- Retained map bindings on root Metal textures, shared by their texture views.
- Independently retained map snapshots that survive a later frame's selection.
- Cached inverse/forward/integer-load float tables matching the DXMT adapter ABI.

Objects returned by `tf_metal_copy_*` are retained and must be released with
`tf_metal_release`. Replacing or clearing a texture binding does not invalidate
already-retained snapshots. A profile revision or matching image dimensions is
not a map identity. Backends must record the map used to write image contents,
independently of the newest gaze selection.

Metal coordinates remain in texture space; providers resolve vertical flips and
packed views. The library performs no GPU image conversions or submissions.
Metal helpers are available on macOS; the source-precedence core is portable C.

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
arch -x86_64 build-universal/test_metal
cmake --install build-universal
```

The Metal test exits 77 when no Metal device is available; CTest reports that as
skipped. A skip is not GPU validation. Test assertions stay enabled in Release.
Headset hardware is not needed for the local Metal tests.

The install prefix has `include/`, `lib/`, CMake package files, a pkg-config file
and licence notices. On macOS, ABI 1 installs as
`lib/libthreshold_foveation.1.dylib` with an `@rpath` install name.

```cmake
find_package(ThresholdFoveation CONFIG REQUIRED)
target_link_libraries(my_backend PRIVATE ThresholdFoveation::threshold_foveation)
```

## Scope and integration

Driver patches, OpenXR adapters, game profiles and end-to-end fixtures remain in
Threshold Runtime and the driver repositories. Consumers should pin an exact
release commit; the initial `v0.1.0` is an experimental helper release, not a
claim of complete game or headset support.

The library does not choose when an image must be reconstructed. An image
submitted to a compositor must be either ordinary, or paired with exactly the
map used to render it. Backends must not reconstruct an image and also request
compositor reconstruction. Monado map-query/selection semantics are a separate
transport contract.

## Licensing

The Metal implementation and resulting combined macOS dylib are
LGPL-2.1-or-later, with coordinate-table construction adapted from DXMT. The
standalone C header, source-precedence core and build/test scaffolding are MIT.
See file headers, `NOTICE`, `COPYING.LIB` and `LICENSE.MIT`.

## Integration review snapshot

The [PSVR2 foveation review bundle](integrations/threshold-runtime/README.md)
collects the current integration patches, profile study, benchmark evidence and
headset launcher. It is separate from the library build and installed ABI.
