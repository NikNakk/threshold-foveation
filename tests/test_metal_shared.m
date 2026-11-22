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

        [view release]; [texture release]; [map release]; [device release];
        unlink(path); rmdir(dir);
        puts("PASS texture bindings shared by two library copies");
    }
    return 0;
}
