// SPDX-License-Identifier: GPL-3.0-or-later
// Compiles .metal files with the Metal framework, the way the game does at run time, and
// prints "ok NAME" or "fail NAME: first error line" for each.
//
//   clang -fobjc-arc -framework Metal -framework Foundation mtlcheck.m -o mtlcheck
//   mtlcheck FILE.metal...
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

int main(int argc, const char** argv) {
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        MTLCompileOptions* opts = [MTLCompileOptions new];
        opts.languageVersion = MTLLanguageVersion3_0;
        int ok = 0, failed = 0;
        for (int i = 1; i < argc; i++) {
            @autoreleasepool {
                NSString* path = [NSString stringWithUTF8String:argv[i]];
                NSString* src = [NSString stringWithContentsOfFile:path
                                                          encoding:NSUTF8StringEncoding
                                                             error:nil];
                NSString* name = path.lastPathComponent.stringByDeletingPathExtension;
                NSError* err = nil;
                id<MTLLibrary> lib = src ? [dev newLibraryWithSource:src options:opts error:&err]
                                         : nil;
                if (lib) {
                    printf("ok %s\n", name.UTF8String);
                    ok++;
                } else {
                    NSString* msg = err ? err.localizedDescription : @"unreadable";
                    NSString* first = @"";
                    for (NSString* line in [msg componentsSeparatedByString:@"\n"]) {
                        if ([line containsString:@"error:"]) {
                            first = line;
                            break;
                        }
                    }
                    printf("fail %s: %s\n", name.UTF8String,
                           (first.length ? first : msg).UTF8String);
                    failed++;
                }
            }
        }
        fprintf(stderr, "%d ok, %d failed\n", ok, failed);
    }
    return 0;
}
