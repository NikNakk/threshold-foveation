// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
// Two copies of the library in one process share texture bindings.
#include "threshold_foveation.h"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <unistd.h>

typedef int (*set_fn)(void *, void *);
typedef void *(*copy_fn)(void *);

int main(int argc, char **argv) {
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device || ![device supportsRasterizationRateMapWithLayerCount:1] || argc < 2) {
            puts("SKIP shared bindings: Metal rate-map device or library path missing");
            return 77;
        }
        // A second file, so the loader cannot hand back the copy already linked.
        char dir[] = "/tmp/tf-shared-XXXXXX";
        assert(mkdtemp(dir));
        char path[1024];
        snprintf(path, sizeof path, "%s/libthreshold_foveation.1.dylib", dir);
        char source[PATH_MAX];
        assert(realpath(argv[1], source)); // the library itself, not a version symlink
        NSError *error = nil;
        assert([[NSFileManager defaultManager] copyItemAtPath:@(source) toPath:@(path) error:&error]);
        void *other = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        assert(other);
        set_fn other_set = (set_fn)dlsym(other, "tf_metal_set_texture_map");
        copy_fn other_copy = (copy_fn)dlsym(other, "tf_metal_copy_texture_map");
        assert(other_set && other_copy);
        if ((void *)other_set == (void *)tf_metal_set_texture_map) {
            puts("SKIP shared bindings: the loader reused the linked copy");
            return 77;
        }

        MTLRasterizationRateMapDescriptor *desc = [MTLRasterizationRateMapDescriptor
            rasterizationRateMapDescriptorWithScreenSize:MTLSizeMake(256, 256, 1)];
        MTLRasterizationRateLayerDescriptor *layer =
            [[MTLRasterizationRateLayerDescriptor alloc] initWithSampleCount:MTLSizeMake(2, 2, 1)];
        layer.horizontal[0] = @1.f; layer.horizontal[1] = @.5f;
        layer.vertical[0] = @1.f; layer.vertical[1] = @.5f;
        [desc setLayer:layer atIndex:0];
        [layer release];
        id<MTLRasterizationRateMap> map = [device newRasterizationRateMapWithDescriptor:desc];
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                     width:256 height:256 mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsagePixelFormatView;
        id<MTLTexture> texture = [device newTextureWithDescriptor:td];
        id<MTLTexture> view = [texture newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm_sRGB];

        // Bound by one copy (as Monado's client does), found by the other (as a driver does).
        assert(!tf_metal_set_texture_map((__bridge void *)texture, (__bridge void *)map));
        void *found = other_copy((__bridge void *)view);
        assert(found == (__bridge void *)map);
        tf_metal_release(found);
        // And the other way round, including clearing.
        assert(!other_set((__bridge void *)texture, NULL));
        assert(tf_metal_copy_texture_map((__bridge void *)texture) == NULL);
        assert(!other_set((__bridge void *)view, (__bridge void *)map));
        found = tf_metal_copy_texture_map((__bridge void *)texture);
        assert(found == (__bridge void *)map);
        tf_metal_release(found);

        // Level 3: a per-view profile published by one copy is found by the other.
        typedef int (*copy_profile_fn)(void *, struct tf_image_profile *);
        copy_profile_fn other_copy_profile = (copy_profile_fn)dlsym(other, "tf_metal_copy_texture_profile");
        assert(other_copy_profile);
        struct tf_image_profile profile = {sizeof(profile), 4, 2, 0, 42};
        for (unsigned v = 0; v < 2; v++) {
            profile.views[v] = (struct tf_image_profile_view){(int32_t)(v * 128), 0, 128, 256};
            for (unsigned i = 0; i < 4; i++) {
                profile.views[v].horizontal[i] = i == 1 + v ? 1.f : .25f;
                profile.views[v].vertical[i] = i == 2 ? 1.f : .5f;
            }
        }
        struct tf_image_profile got = {sizeof(got)};
        assert(other_copy_profile((__bridge void *)view, &got) == 1); // none yet
        assert(!tf_metal_set_texture_profile((__bridge void *)texture, &profile));
        assert(other_copy_profile((__bridge void *)view, &got) == 0);
        assert(got.revision == 42 && got.view_count == 2 && got.sample_count == 4 &&
               got.views[1].x == 128 && got.views[1].horizontal[2] == 1.f && got.views[0].vertical[3] == .5f);
        // Malformed profiles are refused and leave the stored one alone.
        struct tf_image_profile bad = profile;
        bad.views[1].x = 200; // outside the 256-wide image
        assert(tf_metal_set_texture_profile((__bridge void *)texture, &bad) == -1);
        bad = profile;
        bad.views[0].horizontal[0] = 0.f;
        assert(tf_metal_set_texture_profile((__bridge void *)texture, &bad) == -1);
        got.revision = 0;
        assert(other_copy_profile((__bridge void *)texture, &got) == 0 && got.revision == 42);
        assert(!tf_metal_set_texture_profile((__bridge void *)view, NULL));
        assert(tf_metal_copy_texture_profile((__bridge void *)texture, &got) == 1);
        struct tf_image_profile small = {sizeof(small) - 4};
        assert(tf_metal_copy_texture_profile((__bridge void *)texture, &small) == -1);

        // Level 4: the process's profile, set by one copy, found by the other.
        copy_profile_fn other_copy_process = (copy_profile_fn)dlsym(other, "tf_copy_process_profile");
        typedef int (*process_copy_fn)(struct tf_image_profile *);
        process_copy_fn other_process = (process_copy_fn)other_copy_process;
        assert(other_process);
        struct tf_image_profile process = {sizeof(process)};
        assert(other_process(&process) == 1);
        profile.revision = 77;
        assert(!tf_set_process_profile(&profile));
        assert(other_process(&process) == 0 && process.revision == 77 && process.views[1].width == 128);
        struct tf_image_profile broken = profile;
        broken.views[0].vertical[0] = 2.f;
        assert(tf_set_process_profile(&broken) == -1);
        assert(other_process(&process) == 0 && process.revision == 77);
        assert(!tf_set_process_profile(NULL));
        assert(other_process(&process) == 1);

        // Level 5: frames ended through one copy are counted by the other.
        typedef uint64_t (*count_fn)(void);
        count_fn other_count = (count_fn)dlsym(other, "tf_process_frame_count");
        count_fn other_end = (count_fn)dlsym(other, "tf_end_process_frame");
        assert(other_count && other_end);
        assert(other_count() == 0 && tf_process_frame_count() == 0);
        assert(tf_end_process_frame() == 1);
        assert(other_count() == 1);
        assert(other_end() == 2);
        assert(tf_process_frame_count() == 2);

        [view release]; [texture release]; [map release]; [device release];
        unlink(path); rmdir(dir);
        puts("PASS texture maps, texture profiles, the process profile and its frame count shared by two library copies");
    }
    return 0;
}
