// SkyLight wraps a window's memory with newBufferWithBytesNoCopy, draws with a texture of it and may unmap the memory
// before the driver has read it. Run as "WindowServer" and as an application.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <sys/mman.h>
static int fails = 0;
#define CHECK(c, ...) do { if (c) printf("ok   " __VA_ARGS__); else { printf("FAIL " __VA_ARGS__); ++fails; } printf("\n"); } while (0)
static void *map(size_t n, int flags) { return mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_ANON | flags, -1, 0); }
static const uint8_t *pixels(id texture) {
    return *(const uint8_t **)((uint8_t *)(__bridge void *)texture + ivar_getOffset(class_getInstanceVariable(object_getClass(texture), "_contents")));
}
int main(int argc, char **argv) { setbuf(stdout, NULL); @autoreleasepool {
    if (argc < 2 || !dlopen(argv[1], RTLD_NOW)) { printf("dlopen failed: %s\n", dlerror()); return 2; }
    const BOOL ws = !strcmp(getprogname(), "WindowServer");
    Class cls = objc_getClass(PECTIN_DEVICE_CLASS);
    SEL start = NSSelectorFromString(@"initWithAcceleratorPort:");
    // Without V3D this fails and releases the object, after the driver has looked at the name of the process.
    ((void *(*)(const void *, SEL, mach_port_t))class_getMethodImplementation(cls, start))(CFBridgingRetain(class_createInstance(cls, 0)), start, 0);
    id dev = (__bridge id)CFBridgingRetain(class_createInstance(cls, 0));   // never initialized, so never released
    const size_t page = 16384, size = 8 * page;
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:64 height:64 mipmapped:NO];
    for (int shared = 0; shared < 2; shared++) @autoreleasepool {
        uint8_t *client = map(size, shared ? MAP_SHARED : MAP_PRIVATE);
        memset(client, 0x11, size);
        id<MTLBuffer> b = [dev newBufferWithBytesNoCopy:client length:size options:0 deallocator:nil];
        id<MTLTexture> t = [b newTextureWithDescriptor:td offset:page + 256 bytesPerRow:256];
        CHECK(b && b.contents == client && b.length == size, "contents is the caller's address");
        const uint8_t *seen = pixels(t);
        CHECK((seen != client + page + 256) == ws, "%s", ws ? "own mapping" : "the caller's mapping");
        client[page + 256] = 0x22;   // drawn after the buffer was made
        CHECK(seen[0] == 0x22 && seen[1] == 0x11, "the same memory, not a copy");
        if (ws) {
            munmap(client, size);
            uint8_t *next = mmap(client, size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0);
            memset(next, 0x33, size);
            BOOL same = seen[0] == 0x22;
            for (size_t i = 1; i < 64 * 256; i++) same &= seen[i] == 0x11;
            CHECK(same, "still there after the caller unmapped it and used the address again");
        }
        munmap(client, size);
    }
    __block void *freed = NULL;
    __block NSUInteger length = 0;
    uint8_t *client = map(size, MAP_PRIVATE);
    @autoreleasepool {
        id<MTLBuffer> b = [dev newBufferWithBytesNoCopy:client + 100 length:page options:0 deallocator:^(void *p, NSUInteger n) { freed = p; length = n; }];
        CHECK(b.contents == client + 100 && !freed, "memory that starts inside a page");
    }
    CHECK(freed == client + 100 && length == page, "the deallocator gets the caller's address");
    munmap(client, size);
    if (ws) {
        freed = NULL;
        @autoreleasepool {
            id<MTLBuffer> b = [dev newBufferWithBytesNoCopy:client length:size options:0 deallocator:^(void *p, NSUInteger n) { freed = p; }];
            CHECK(!b, "no buffer for memory that is not there");
        }
        CHECK(!freed, "which stays the caller's");
    }
    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
} }
