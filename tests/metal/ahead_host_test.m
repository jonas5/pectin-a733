// WindowServer's render encoders record their calls and another thread repeats them on the real encoder.
// Make the same calls on both kinds of encoder and compare what arrives: state, draws, order, object lifetimes.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <pthread.h>

#pragma clang diagnostic ignored "-Wdeprecated-declarations"   // QuartzCore still makes these calls
#pragma clang diagnostic ignored "-Wnonnull"

static int fails = 0;
#define CHECK(c, ...) do { if (c) printf("ok   " __VA_ARGS__); else { printf("FAIL " __VA_ARGS__); ++fails; } printf("\n"); } while (0)

struct pass_start { void *target; NSUInteger level, load; MTLClearColor clear; uint32_t tileW, tileH; };
typedef struct { size_t length, capacity; uint8_t *large; uint8_t local[512]; } InlineData;

@protocol Draws
- (void)setFragmentTexture:(id)t atTextureIndex:(NSUInteger)ti samplerState:(id)s atSamplerIndex:(NSUInteger)si;
@end

static id make(const char *cls) { return class_createInstance(objc_getClass(cls), 0); }

static NSMutableArray<NSString *> *calls;
static void log_call(NSString *s) { @synchronized (calls) { [calls addObject:s]; } }
static void draw(id e, SEL s, NSUInteger pt, NSUInteger vs, NSUInteger vc) {
    log_call([NSString stringWithFormat:@"draw %lu %lu %lu", pt, vs, vc]);
}
static void indexed(id e, SEL s, NSUInteger pt, NSUInteger ic, NSUInteger it, id ib, NSUInteger off) {
    log_call([NSString stringWithFormat:@"indexed %lu %lu %lu %p %lu", pt, ic, it, ib, off]);
}
static void instanced(id e, SEL s, NSUInteger pt, NSUInteger ic, NSUInteger it, id ib, NSUInteger off, NSUInteger n,
                      NSInteger bv, NSUInteger bi) {
    log_call([NSString stringWithFormat:@"base %lu %lu %lu %p %lu %ld", pt, ic, it, ib, off, bv]);
}
static void (*real_end)(id, SEL);
static void end(id e, SEL s) { log_call(@"end"); real_end(e, s); }
static void (*real_scissor)(id, SEL, MTLScissorRect);
static void scissor(id e, SEL s, MTLScissorRect r) {
    if (r.x == 5) log_call(@"scissor");   // the plain encoder takes a list of them without this call
    real_scissor(e, s, r);
}

struct objects { id pso, dss, buf[3], tex[5], samp[3]; void *large; NSUInteger largeSize; };

// Every call the real encoder knows, several of them repeated with other values.
static void encode(id<MTLRenderCommandEncoder> e, const struct objects *o) {
    id x = e;
    [e setRenderPipelineState:o->pso];
    [e setDepthStencilState:o->dss];
    [e setCullMode:MTLCullModeBack];
    [e setFrontFacingWinding:MTLWindingClockwise];
    const MTLViewport vp[2] = {{1, 2, 300, 200, 0, 1}, {9, 9, 9, 9, 0, 1}};
    [e setViewport:vp[1]];
    [e setViewports:vp count:2];
    const MTLScissorRect rc[2] = {{3, 4, 50, 60}, {7, 7, 7, 7}};
    [e setScissorRect:rc[1]];
    [e setScissorRects:rc count:2];
    const float small[4] = {1, 2, 3, 4};
    uint8_t medium[900];
    for (unsigned i = 0; i < sizeof(medium); i++) medium[i] = (uint8_t)(i * 3);
    [e setVertexBytes:small length:sizeof(small) atIndex:0];
    [e setVertexBytes:medium length:sizeof(medium) atIndex:1];
    memset(medium, 0xee, sizeof(medium));   // the caller reuses its memory at once
    [e setVertexBytes:NULL length:0 atIndex:0];
    [e setVertexBytes:small length:4 atIndex:40];
    [e setFragmentBytes:small length:8 atIndex:11];
    [e setFragmentBytes:o->large length:o->largeSize atIndex:2];
    [e setVertexBuffer:o->buf[0] offset:16 atIndex:3];
    [e setVertexBufferOffset:32 atIndex:3];
    const NSUInteger offs[2] = {64, 128};
    [e setVertexBuffers:o->buf offsets:offs withRange:NSMakeRange(5, 2)];
    [e setVertexBuffer:nil offset:0 atIndex:6];
    [e setFragmentBuffer:o->buf[2] offset:4 atIndex:1];
    [e setFragmentBufferOffset:12 atIndex:1];
    [e setFragmentBuffers:o->buf offsets:offs withRange:NSMakeRange(14, 2)];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:1 vertexCount:6];
    [e setFragmentTexture:o->tex[0] atIndex:0];
    [e setFragmentTextures:o->tex withRange:NSMakeRange(30, 3)];
    [e setFragmentTextures:o->tex withRange:NSMakeRange(NSUIntegerMax, 2)];
    [e setVertexTexture:o->tex[1] atIndex:2];
    [e setVertexTextures:o->tex withRange:NSMakeRange(14, 3)];
    [e setFragmentTexture:nil atIndex:30];
    [e useResource:o->tex[3] usage:MTLResourceUsageRead];
    [e useResource:o->tex[3] usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
    [e useResources:(const id<MTLResource> *)(void *)o->tex count:5 usage:MTLResourceUsageRead];
    [e setFragmentSamplerState:o->samp[0] atIndex:1];
    [e setFragmentSamplerState:o->samp[1] lodMinClamp:0 lodMaxClamp:4 atIndex:2];
    [e setFragmentSamplerStates:o->samp withRange:NSMakeRange(5, 3)];
    [x setFragmentTexture:o->tex[4] atTextureIndex:8 samplerState:o->samp[2] atSamplerIndex:9];
    [e setBlendColorRed:1 green:1 blue:1 alpha:1];
    [e setDepthBias:1 slopeScale:1 clamp:1];
    [e setStencilReferenceValue:3];
    [e pushDebugGroup:@"group"];
    [e popDebugGroup];
    [e drawPrimitives:MTLPrimitiveTypeLine vertexStart:2 vertexCount:8 instanceCount:3];
    [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:12 indexType:MTLIndexTypeUInt32 indexBuffer:o->buf[1] indexBufferOffset:24];
    [e setScissorRect:(MTLScissorRect){5, 6, 70, 80}];
    [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:18 indexType:MTLIndexTypeUInt16 indexBuffer:o->buf[2]
           indexBufferOffset:48 instanceCount:1 baseVertex:-7 baseInstance:0];
    [e drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:1 instanceCount:1 baseInstance:2];
}

static BOOL same_inline(const InlineData *a, const InlineData *b) {
    if (a->length != b->length) return NO;
    const uint8_t *pa = a->length <= sizeof(a->local) ? a->local : a->large, *pb = b->length <= sizeof(b->local) ? b->local : b->large;
    return !memcmp(pa, pb, a->length);
}

static void compare_state(id a, id b) {
    unsigned n = 0, bad = 0;
    Ivar *v = class_copyIvarList(objc_getClass("PectinV3DRenderCommandEncoder"), &n);
    const size_t size = class_getInstanceSize(objc_getClass("PectinV3DRenderCommandEncoder"));
    for (unsigned i = 0; i < n; i++) {
        const char *name = ivar_getName(v[i]);
        const ptrdiff_t at = ivar_getOffset(v[i]);
        size_t end = size;
        for (unsigned k = 0; k < n; k++) if (ivar_getOffset(v[k]) > at && (size_t)ivar_getOffset(v[k]) < end) end = (size_t)ivar_getOffset(v[k]);
        const uint8_t *pa = (const uint8_t *)(__bridge void *)a + at, *pb = (const uint8_t *)(__bridge void *)b + at;
        BOOL same = YES;
        if (!strcmp(name, "_cb")) continue;
        if (!strcmp(name, "_vertexData") || !strcmp(name, "_fragmentData")) {
            const unsigned slots = (unsigned)((end - (size_t)at) / sizeof(InlineData));
            for (unsigned k = 0; k < slots; k++) same &= same_inline((const InlineData *)pa + k, (const InlineData *)pb + k);
        } else {
            same = !memcmp(pa, pb, end - (size_t)at);
        }
        if (!same) { ++bad; printf("differs: %s\n", name); }
    }
    free(v);
    CHECK(n > 20 && !bad, "%u variables of the encoder agree", n);
}

int main(int argc, char **argv) {
    setbuf(stdout, NULL);
    if (argc < 2 || !dlopen(argv[1], RTLD_NOW)) { printf("dlopen failed: %s\n", dlerror()); return 2; }
    calls = [NSMutableArray new];
    Class cls = objc_getClass("PectinV3DRenderCommandEncoder"), aheadCls = objc_getClass("PectinV3DAheadEncoder");
    SEL initSel = NSSelectorFromString(@"initWithCommandBuffer:start:"), realSel = NSSelectorFromString(@"rvReal");
    method_setImplementation(class_getInstanceMethod(cls, @selector(drawPrimitives:vertexStart:vertexCount:)), (IMP)draw);
    method_setImplementation(class_getInstanceMethod(cls, @selector(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:)), (IMP)indexed);
    method_setImplementation(class_getInstanceMethod(cls, @selector(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:baseVertex:baseInstance:)), (IMP)instanced);
    real_end = (void *)method_setImplementation(class_getInstanceMethod(cls, @selector(endEncoding)), (IMP)end);
    real_scissor = (void *)method_setImplementation(class_getInstanceMethod(cls, @selector(setScissorRect:)), (IMP)scissor);
    const struct pass_start start = { .load = 1 };
    __weak id weakTexture, weakBuffer;
    @autoreleasepool {
        struct objects o = {.pso = make("PectinV3DRenderPipelineState"), .dss = make("PectinV3DDepthStencilState")};
        for (int i = 0; i < 3; i++) { o.buf[i] = make("PectinV3DBuffer"); o.samp[i] = make("PectinV3DSamplerState"); }
        for (int i = 0; i < 5; i++) o.tex[i] = make("PectinV3DTexture");
        o.largeSize = 3 << 20;   // more than the stream takes
        o.large = malloc(o.largeSize);
        memset(o.large, 0x5a, o.largeSize);
        weakTexture = o.tex[0];
        weakBuffer = o.buf[0];
        id<MTLRenderCommandEncoder> plain = make("PectinV3DRenderCommandEncoder");
        encode(plain, &o);
        NSArray *expected = [calls copy];
        [calls removeAllObjects];
        id cb = make("PectinV3DCommandBuffer");
        id<MTLRenderCommandEncoder> ahead = ((id (*)(id, SEL, id, const void *))objc_msgSend)([aheadCls alloc], initSel, cb, &start);
        CHECK(ahead != nil && object_getClass(ahead) == aheadCls, "recording encoder");
        encode(ahead, &o);
        id real = ((id (*)(id, SEL))objc_msgSend)(ahead, realSel);
        CHECK([calls isEqual:expected] && expected.count == 6, "the same %lu calls in the same order", expected.count);
        if (![calls isEqual:expected]) NSLog(@"%@\n%@", expected, calls);
        compare_state(plain, real);
        CHECK([(id<MTLRenderCommandEncoder>)ahead tileWidth] == 32, "a call without a recorded form answers");
        CHECK([ahead respondsToSelector:@selector(dispatchThreadsPerTile:)] && ![ahead respondsToSelector:@selector(characterAtIndex:)] &&
              [ahead conformsToProtocol:@protocol(MTLRenderCommandEncoder)], "it answers for the real encoder");
        // the bindings of both encoders must not keep the test's objects alive
        [calls removeAllObjects];
        [ahead endEncoding];
        ((id (*)(id, SEL))objc_msgSend)(ahead, realSel);
        CHECK([calls isEqual:@[@"end"]], "endEncoding arrives");
        free(o.large);
    }
    @autoreleasepool {
        // the last encoder is gone once its release has been repeated
        id cb = make("PectinV3DCommandBuffer");
        id e = ((id (*)(id, SEL, id, const void *))objc_msgSend)([aheadCls alloc], initSel, cb, &start);
        ((id (*)(id, SEL))objc_msgSend)(e, realSel);
    }
    CHECK(!weakTexture && !weakBuffer, "recorded objects are released");

    // a recorded commit: after its encoders, handlers in order, not on the stream's thread
    @autoreleasepool {
        [calls removeAllObjects];
        id<MTLCommandBuffer> cb = make("PectinV3DCommandBuffer");
        id<MTLRenderCommandEncoder> e = ((id (*)(id, SEL, id, const void *))objc_msgSend)([aheadCls alloc], initSel, cb, &start);
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e endEncoding];
        __block BOOL main = NO;
        void (^note)(NSString *) = ^(NSString *s) {
            char name[64] = "";
            pthread_getname_np(pthread_self(), name, sizeof(name));
            main |= pthread_main_np() || strstr(name, "stream");
            log_call(s);
        };
        [cb addScheduledHandler:^(id b) { note(@"scheduled"); }];
        [cb addCompletedHandler:^(id b) { note(@"completed 1"); }];
        [cb addCompletedHandler:^(id b) { note(@"completed 2"); }];
        [cb commit];
        [cb waitUntilCompleted];
        for (int i = 0; i < 200 && calls.count < 5; i++) usleep(5000);
        NSArray *want = @[@"draw 3 0 3", @"end", @"scheduled", @"completed 1", @"completed 2"];
        CHECK([calls isEqual:want] && !main, "commit after the draws, handlers on another thread");
        if (![calls isEqual:want]) NSLog(@"%@", calls);
        CHECK(cb.status == MTLCommandBufferStatusCompleted && !cb.error, "completed");
    }

    // an IOSurface that recorded work samples stays in use until that work has completed, as IOGPU's fences keep it
    @autoreleasepool {
        IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)@{
            (id)kIOSurfaceWidth: @64, (id)kIOSurfaceHeight: @64, (id)kIOSurfaceBytesPerElement: @4,
            (id)kIOSurfacePixelFormat: @((uint32_t)'BGRA')});
        CHECK(surface && !IOSurfaceIsInUse(surface), "a new surface is not in use");
        id tex = make("PectinV3DTexture");
        void **field = (void **)((uint8_t *)(__bridge void *)tex +
                                 ivar_getOffset(class_getInstanceVariable(objc_getClass("PectinV3DTexture"), "_iosurface")));
        *field = surface;
        id<MTLCommandBuffer> cb = make("PectinV3DCommandBuffer");
        id<MTLRenderCommandEncoder> e = ((id (*)(id, SEL, id, const void *))objc_msgSend)([aheadCls alloc], initSel, cb, &start);
        [e setFragmentTexture:tex atIndex:0];
        [e setFragmentTexture:tex atIndex:1];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e endEncoding];
        CHECK(IOSurfaceIsInUse(surface), "bound to recorded work: in use");
        __block BOOL inUseWhenDone = YES;
        [cb addCompletedHandler:^(id b) { inUseWhenDone = IOSurfaceIsInUse(surface); }];
        [cb commit];
        [cb waitUntilCompleted];
        for (int i = 0; i < 200 && inUseWhenDone; i++) usleep(5000);
        CHECK(!inUseWhenDone && !IOSurfaceIsInUse(surface), "given back once the work has completed");
        *field = NULL;
        CFRelease(surface);
    }
    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}
