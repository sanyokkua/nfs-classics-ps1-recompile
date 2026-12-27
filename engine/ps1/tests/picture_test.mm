// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Where the picture goes in the window, and that every shader of host/picture compiles into its pipeline.
#include "../host/picture.h"
#include "../host/picture_shaders.h"
#include "check.h"

#import <Metal/Metal.h>

using namespace ps1;

static bool is(const Place &p, int x, int y, int w, int h) { return p.x == x && p.y == y && p.w == w && p.h == h; }

int main()
{
    CHECK(is(picture_place(1920, 1440, 240, 0, 0), 0, 0, 1920, 1440));
    CHECK(is(picture_place(1920, 1080, 240, 0, 0), 240, 0, 1440, 1080));         // bars at the sides
    CHECK(is(picture_place(1920, 1080, 960, 0, 1), 0, 0, 1920, 1080));           // made for 16:9
    CHECK(is(picture_place(1920, 1080, 960, 0, 2), 96, 0, 1728, 1080));
    CHECK(is(picture_place(1200, 1200, 240, 0, 0), 0, 150, 1200, 900));          // bars above and below
    CHECK(is(picture_place(1000, 700, 240, 1, 0), 0, 0, 1000, 700));             // stretched
    CHECK(is(picture_place(1920, 1080, 240, 2, 0), 320, 60, 1280, 960));         // 4 x 240 lines
    CHECK(is(picture_place(1920, 1080, 1920, 2, 0), 240, 0, 1440, 1080));        // more lines than the window: as large as it gets
    CHECK(picture_place(1, 1, 240, 0, 0).h >= 1);

    @autoreleasepool
    {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        NSError *why = nil;
        id<MTLLibrary> library = [device newLibraryWithSource:@(PICTURE_SHADERS) options:nil error:&why];
        if (why) fprintf(stderr, "%s\n", why.localizedDescription.UTF8String);
        CHECK(library != nil);
        for (NSString *name in @[@"whole", @"scale", @"down", @"up", @"soften", @"finish", @"box_corner", @"box_colour"]) CHECK([library newFunctionWithName:name] != nil);
    }
    return done("picture");
}
