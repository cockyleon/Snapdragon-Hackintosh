/* SPDX-License-Identifier: MIT */
/*
 * X1ECameraExtension.mm — macOS CoreMediaIO Camera Extension (CMIOExtension)
 * for Lenovo Yoga Slim 7x (X1E80100 CAMSS + OmniVision OV02C10).
 *
 * Connects to kernel IOService "X1ECamera" via IOKit shared memory, runs the
 * clean-room X1ESoftIsp pipeline (1928x1092 MIPI RAW10 -> 1920x1080 NV12),
 * and publishes a native macOS video capture device ("Yoga Slim 7x Camera")
 * to Photo Booth, FaceTime, Safari, Chrome, Zoom, and AVFoundation.
 */

#import <CoreAudio/AudioHardwareBase.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreMediaIO/CoreMediaIO.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <mach/mach_time.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../X1ECameraAbi.h"
#include "X1ESoftIsp.h"

static NSString *const kX1ECamDeviceUUID = @"58314543-414D-4F56-3032-433130595337";
static NSString *const kX1ECamStreamUUID = @"58314543-414D-5354-5245-414D30303031";

/* ---- IOKit client wrapper for kernel IOService "X1ECamera" ---- */
class X1ECameraIokitClient {
public:
    ~X1ECameraIokitClient() { close(); }

    bool open() {
        close();
        CFMutableDictionaryRef match = IOServiceMatching(X1E_CAMERA_CLASS);
        if (!match) return false;
        io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, match);
        if (!svc) return false;

        kern_return_t kr = IOServiceOpen(svc, mach_task_self(), 0, &conn_);
        IOObjectRelease(svc);
        if (kr != KERN_SUCCESS || !conn_) {
            conn_ = IO_OBJECT_NULL;
            return false;
        }

        mach_vm_address_t ctlAddr = 0;
        mach_vm_size_t ctlSize = 0;
        kr = IOConnectMapMemory64(conn_, X1ECameraMemoryControl, mach_task_self(),
                                  &ctlAddr, &ctlSize, kIOMapAnywhere);
        if (kr != KERN_SUCCESS || ctlSize < sizeof(X1ECameraControl)) {
            close();
            return false;
        }
        ctl_ = reinterpret_cast<X1ECameraControl *>(static_cast<uintptr_t>(ctlAddr));
        if (ctl_->magic != X1E_CAMERA_MAGIC || ctl_->version != X1E_CAMERA_VERSION) {
            close();
            return false;
        }

        mach_vm_address_t ringAddr = 0;
        mach_vm_size_t ringSize = 0;
        kr = IOConnectMapMemory64(conn_, X1ECameraMemoryRing, mach_task_self(),
                                  &ringAddr, &ringSize, kIOMapAnywhere);
        if (kr != KERN_SUCCESS || ringSize < X1E_CAMERA_RING_TOTAL_BYTES) {
            close();
            return false;
        }
        ring_ = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(ringAddr));
        return true;
    }

    void close() {
        if (conn_ != IO_OBJECT_NULL) {
            (void)stop();
            IOServiceClose(conn_);
            conn_ = IO_OBJECT_NULL;
        }
        ctl_ = nullptr;
        ring_ = nullptr;
    }

    bool isOpen() const { return conn_ != IO_OBJECT_NULL && ctl_ != nullptr && ring_ != nullptr; }

    bool start(uint32_t testPattern = 0u) {
        if (!isOpen()) return false;
        uint64_t inVal = testPattern;
        return IOConnectCallScalarMethod(conn_, X1ECameraMethodStart, &inVal, 1, nullptr, nullptr) == KERN_SUCCESS;
    }

    bool stop() {
        if (conn_ == IO_OBJECT_NULL) return false;
        return IOConnectCallScalarMethod(conn_, X1ECameraMethodStop, nullptr, 0, nullptr, nullptr) == KERN_SUCCESS;
    }

    void setControls(uint32_t exp, uint32_t ag, uint32_t dg, uint32_t pat) {
        if (!isOpen()) return;
        uint64_t inVals[4] = { exp, ag, dg, pat };
        (void)IOConnectCallScalarMethod(conn_, X1ECameraMethodSetControls, inVals, 4, nullptr, nullptr);
    }

    const X1ECameraControl *control() const { return ctl_; }
    const uint8_t *slotPtr(uint32_t slot) const {
        if (!ring_ || slot >= X1E_CAMERA_RING_SLOTS) return nullptr;
        return ring_ + static_cast<size_t>(slot) * X1E_CAMERA_SLOT_BYTES;
    }

private:
    io_connect_t conn_ = IO_OBJECT_NULL;
    X1ECameraControl *ctl_ = nullptr;
    const uint8_t *ring_ = nullptr;
};

/* ---- Forward declarations ---- */
@class X1ECamStreamSource;
@class X1ECamDeviceSource;
@class X1ECamProviderSource;

@interface X1ECamStreamSource : NSObject <CMIOExtensionStreamSource>
@property (nonatomic, strong, readonly) CMIOExtensionStream *stream;
@property (atomic, strong, readonly) NSArray<CMIOExtensionStreamFormat *> *formats;
- (instancetype)initWithDeviceSource:(X1ECamDeviceSource *)deviceSource
                      allowTestMode:(BOOL)allowTestMode;
@end

@interface X1ECamDeviceSource : NSObject <CMIOExtensionDeviceSource>
@property (nonatomic, strong, readonly) CMIOExtensionDevice *device;
@property (nonatomic, strong, readonly) X1ECamStreamSource *streamSource;
- (instancetype)initWithAllowTestMode:(BOOL)allowTestMode;
@end

@interface X1ECamProviderSource : NSObject <CMIOExtensionProviderSource>
@property (nonatomic, strong, readonly) CMIOExtensionProvider *provider;
@property (nonatomic, strong, readonly) X1ECamDeviceSource *deviceSource;
- (instancetype)initWithClientQueue:(dispatch_queue_t)queue allowTestMode:(BOOL)allowTestMode;
@end

/* ---- Stream Source implementation ---- */
@implementation X1ECamStreamSource {
    __weak X1ECamDeviceSource *_deviceSource;
    CMVideoFormatDescriptionRef _formatDesc;
    CVPixelBufferPoolRef _pixelBufferPool;
    dispatch_queue_t _captureQueue;
    dispatch_source_t _timer;
    X1ECameraIokitClient _iokit;
    x1e_soft_isp::SoftIsp _isp;
    std::vector<uint8_t> _fallbackRaw;
    uint64_t _lastSeq;
    uint32_t _frameCount;
    BOOL _allowTestMode;
    BOOL _usingTestMode;
    BOOL _running;
}

- (instancetype)initWithDeviceSource:(X1ECamDeviceSource *)deviceSource
                      allowTestMode:(BOOL)allowTestMode {
    self = [super init];
    if (!self) return nil;

    _deviceSource = deviceSource;
    _allowTestMode = allowTestMode;
    _captureQueue = dispatch_queue_create("com.x1e.camera.capture", DISPATCH_QUEUE_SERIAL);

    OSStatus st = CMVideoFormatDescriptionCreate(
        kCFAllocatorDefault,
        kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
        X1E_CAMERA_OUT_WIDTH,
        X1E_CAMERA_OUT_HEIGHT,
        NULL,
        &_formatDesc);
    if (st != noErr || !_formatDesc) return nil;

    CMTime frameDur = CMTimeMake(1, X1E_CAMERA_TARGET_FPS);
    CMIOExtensionStreamFormat *fmt = [[CMIOExtensionStreamFormat alloc]
        initWithFormatDescription:_formatDesc
                 maxFrameDuration:frameDur
                 minFrameDuration:frameDur
              validFrameDurations:nil];
    _formats = @[ fmt ];

    NSDictionary *poolAttrs = @{
        (id)kCVPixelBufferPoolMinimumBufferCountKey: @6
    };
    NSDictionary *bufAttrs = @{
        (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
        (id)kCVPixelBufferWidthKey: @(X1E_CAMERA_OUT_WIDTH),
        (id)kCVPixelBufferHeightKey: @(X1E_CAMERA_OUT_HEIGHT),
        (id)kCVPixelBufferIOSurfacePropertiesKey: @{}
    };
    CVReturn cr = CVPixelBufferPoolCreate(kCFAllocatorDefault,
                                          (__bridge CFDictionaryRef)poolAttrs,
                                          (__bridge CFDictionaryRef)bufAttrs,
                                          &_pixelBufferPool);
    if (cr != kCVReturnSuccess) return nil;

    NSUUID *streamID = [[NSUUID alloc] initWithUUIDString:kX1ECamStreamUUID];
    _stream = [[CMIOExtensionStream alloc] initWithLocalizedName:@"Yoga Slim 7x OV02C10 Stream"
                                                        streamID:streamID
                                                       direction:CMIOExtensionStreamDirectionSource
                                                       clockType:CMIOExtensionStreamClockTypeHostTime
                                                          source:self];
    return self;
}

- (void)dealloc {
    [self stopCaptureInternal];
    if (_pixelBufferPool) CFRelease(_pixelBufferPool);
    if (_formatDesc) CFRelease(_formatDesc);
}

- (NSSet<CMIOExtensionProperty> *)availableProperties {
    return [NSSet setWithObjects:
            CMIOExtensionPropertyStreamActiveFormatIndex,
            CMIOExtensionPropertyStreamFrameDuration,
            nil];
}

- (nullable CMIOExtensionStreamProperties *)streamPropertiesForProperties:(NSSet<CMIOExtensionProperty> *)properties
                                                                    error:(NSError * _Nullable *)outError {
    (void)outError;
    CMIOExtensionStreamProperties *props = [CMIOExtensionStreamProperties streamPropertiesWithDictionary:@{}];
    if ([properties containsObject:CMIOExtensionPropertyStreamActiveFormatIndex]) {
        props.activeFormatIndex = @0;
    }
    if ([properties containsObject:CMIOExtensionPropertyStreamFrameDuration]) {
        CMTime dur = CMTimeMake(1, X1E_CAMERA_TARGET_FPS);
        props.frameDuration = CFBridgingRelease(CMTimeCopyAsDictionary(dur, kCFAllocatorDefault));
    }
    return props;
}

- (BOOL)setStreamProperties:(CMIOExtensionStreamProperties *)streamProperties
                      error:(NSError * _Nullable *)outError {
    (void)streamProperties;
    (void)outError;
    return YES;
}

- (BOOL)authorizedToStartStreamForClient:(CMIOExtensionClient *)client {
    (void)client;
    return YES;
}

- (BOOL)startStreamAndReturnError:(NSError * _Nullable *)outError {
    __block BOOL ok = YES;
    dispatch_sync(_captureQueue, ^{
        if (self->_running) return;
        self->_isp.reset();
        self->_lastSeq = 0;
        self->_frameCount = 0;
        self->_usingTestMode = NO;

        if (self->_iokit.open() && self->_iokit.start(0u)) {
            NSLog(@"[x1e-cam-ext] Connected to kernel X1ECamera IOService (OV02C10 live RAW10)");
        } else if (self->_allowTestMode) {
            self->_iokit.close();
            self->_usingTestMode = YES;
            self->_fallbackRaw.resize(X1E_CAMERA_SLOT_BYTES, 0);
            NSLog(@"[x1e-cam-ext] X1ECamera IOService unavailable; running synthetic RAW10 SoftISP test pattern");
        } else {
            self->_iokit.close();
            ok = NO;
            return;
        }

        self->_running = YES;
        self->_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, self->_captureQueue);
        const uint64_t intervalNs = 1000000000ULL / X1E_CAMERA_TARGET_FPS;
        dispatch_source_set_timer(self->_timer, DISPATCH_TIME_NOW, intervalNs, 2000000ULL);
        __weak X1ECamStreamSource *weakSelf = self;
        dispatch_source_set_event_handler(self->_timer, ^{
            [weakSelf pumpOneFrame];
        });
        dispatch_resume(self->_timer);
    });

    if (!ok && outError) {
        *outError = [NSError errorWithDomain:NSOSStatusErrorDomain
                                        code:kIOReturnNotReady
                                    userInfo:@{ NSLocalizedDescriptionKey:
                                                @"X1ECamera kernel service unavailable or OV02C10 failed to start" }];
    }
    return ok;
}

- (void)stopCaptureInternal {
    if (_timer) {
        dispatch_source_cancel(_timer);
        _timer = nil;
    }
    _running = NO;
    _iokit.close();
}

- (BOOL)stopStreamAndReturnError:(NSError * _Nullable *)outError {
    (void)outError;
    dispatch_sync(_captureQueue, ^{
        [self stopCaptureInternal];
    });
    return YES;
}

- (void)pumpOneFrame {
    if (!_running) return;

    const uint8_t *rawPtr = nullptr;
    if (_usingTestMode) {
        x1e_soft_isp::SoftIsp::generateTestRaw10(_fallbackRaw.data(), _frameCount);
        rawPtr = _fallbackRaw.data();
    } else if (_iokit.isOpen()) {
        const X1ECameraControl *ctl = _iokit.control();
        const uint64_t seq = __atomic_load_n(&ctl->frame_seq, __ATOMIC_ACQUIRE);
        if (seq == 0ULL || seq == _lastSeq) return;
        const uint32_t slot = __atomic_load_n(&ctl->latest_slot, __ATOMIC_ACQUIRE);
        rawPtr = _iokit.slotPtr(slot);
        _lastSeq = seq;
    }
    if (!rawPtr) return;

    CVPixelBufferRef pxBuf = NULL;
    if (CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, _pixelBufferPool, &pxBuf) != kCVReturnSuccess || !pxBuf)
        return;

    CVPixelBufferLockBaseAddress(pxBuf, 0);
    uint8_t *yDst  = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(pxBuf, 0));
    uint8_t *uvDst = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(pxBuf, 1));
    uint32_t yStr  = static_cast<uint32_t>(CVPixelBufferGetBytesPerRowOfPlane(pxBuf, 0));
    uint32_t uvStr = static_cast<uint32_t>(CVPixelBufferGetBytesPerRowOfPlane(pxBuf, 1));

    const auto ae = _isp.processToNv12(rawPtr, X1E_CAMERA_RAW_STRIDE, yDst, yStr, uvDst, uvStr, true);
    CVPixelBufferUnlockBaseAddress(pxBuf, 0);

    if (!_usingTestMode && ae.changed && (_frameCount % 3u) == 0u) {
        _iokit.setControls(ae.exposureLines, ae.analogGain, ae.digitalGain, 0u);
    }

    CMTime now = CMClockGetTime(CMClockGetHostTimeClock());
    CMSampleTimingInfo timing = {
        .duration = CMTimeMake(1, X1E_CAMERA_TARGET_FPS),
        .presentationTimeStamp = now,
        .decodeTimeStamp = kCMTimeInvalid
    };

    CMSampleBufferRef sbuf = NULL;
    OSStatus st = CMSampleBufferCreateForImageBuffer(kCFAllocatorDefault, pxBuf, true, NULL, NULL,
                                                     _formatDesc, &timing, &sbuf);
    CVPixelBufferRelease(pxBuf);
    if (st == noErr && sbuf) {
        const uint64_t hostNs = static_cast<uint64_t>(CMTimeGetSeconds(now) * 1e9);
        [_stream sendSampleBuffer:sbuf
                    discontinuity:CMIOExtensionStreamDiscontinuityFlagNone
              hostTimeInNanoseconds:hostNs];
        CFRelease(sbuf);
        _frameCount++;
    }
}

@end

/* ---- Device Source implementation ---- */
@implementation X1ECamDeviceSource

- (instancetype)initWithAllowTestMode:(BOOL)allowTestMode {
    self = [super init];
    if (!self) return nil;

    NSUUID *devID = [[NSUUID alloc] initWithUUIDString:kX1ECamDeviceUUID];
    _device = [[CMIOExtensionDevice alloc] initWithLocalizedName:@"Yoga Slim 7x Camera"
                                                        deviceID:devID
                                                  legacyDeviceID:@"com.x1e.camera.ov02c10"
                                                          source:self];
    _streamSource = [[X1ECamStreamSource alloc] initWithDeviceSource:self allowTestMode:allowTestMode];
    if (!_streamSource) return nil;

    NSError *err = nil;
    if (![_device addStream:_streamSource.stream error:&err]) {
        NSLog(@"[x1e-cam-ext] addStream failed: %@", err);
        return nil;
    }
    return self;
}

- (NSSet<CMIOExtensionProperty> *)availableProperties {
    return [NSSet setWithObjects:
            CMIOExtensionPropertyDeviceModel,
            CMIOExtensionPropertyDeviceTransportType,
            nil];
}

- (nullable CMIOExtensionDeviceProperties *)devicePropertiesForProperties:(NSSet<CMIOExtensionProperty> *)properties
                                                                    error:(NSError * _Nullable *)outError {
    (void)outError;
    CMIOExtensionDeviceProperties *props = [CMIOExtensionDeviceProperties devicePropertiesWithDictionary:@{}];
    if ([properties containsObject:CMIOExtensionPropertyDeviceModel]) {
        props.model = @"Lenovo Yoga Slim 7x OV02C10";
    }
    if ([properties containsObject:CMIOExtensionPropertyDeviceTransportType]) {
        props.transportType = @(kAudioDeviceTransportTypeBuiltIn);
    }
    return props;
}

- (BOOL)setDeviceProperties:(CMIOExtensionDeviceProperties *)deviceProperties
                      error:(NSError * _Nullable *)outError {
    (void)deviceProperties;
    (void)outError;
    return YES;
}

@end

/* ---- Provider Source implementation ---- */
@implementation X1ECamProviderSource

- (instancetype)initWithClientQueue:(dispatch_queue_t)queue allowTestMode:(BOOL)allowTestMode {
    self = [super init];
    if (!self) return nil;

    _provider = [[CMIOExtensionProvider alloc] initWithSource:self clientQueue:queue];
    _deviceSource = [[X1ECamDeviceSource alloc] initWithAllowTestMode:allowTestMode];
    if (!_deviceSource) return nil;

    NSError *err = nil;
    if (![_provider addDevice:_deviceSource.device error:&err]) {
        NSLog(@"[x1e-cam-ext] addDevice failed: %@", err);
        return nil;
    }
    return self;
}

- (BOOL)connectClient:(CMIOExtensionClient *)client error:(NSError * _Nullable *)outError {
    (void)client; (void)outError;
    return YES;
}

- (void)disconnectClient:(CMIOExtensionClient *)client {
    (void)client;
}

- (NSSet<CMIOExtensionProperty> *)availableProperties {
    return [NSSet setWithObjects:
            CMIOExtensionPropertyProviderName,
            CMIOExtensionPropertyProviderManufacturer,
            nil];
}

- (nullable CMIOExtensionProviderProperties *)providerPropertiesForProperties:(NSSet<CMIOExtensionProperty> *)properties
                                                                        error:(NSError * _Nullable *)outError {
    (void)outError;
    CMIOExtensionProviderProperties *props = [CMIOExtensionProviderProperties providerPropertiesWithDictionary:@{}];
    if ([properties containsObject:CMIOExtensionPropertyProviderName]) {
        props.name = @"X1E CAMSS Camera Provider";
    }
    if ([properties containsObject:CMIOExtensionPropertyProviderManufacturer]) {
        props.manufacturer = @"Snapdragon-Hackintosh";
    }
    return props;
}

- (BOOL)setProviderProperties:(CMIOExtensionProviderProperties *)providerProperties
                        error:(NSError * _Nullable *)outError {
    (void)providerProperties;
    (void)outError;
    return YES;
}

@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        BOOL allowTestMode = NO;
        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--test-pattern") == 0) allowTestMode = YES;
        }
        const char *envTest = getenv("X1E_CAMERA_ALLOW_TEST_PATTERN");
        if (envTest && strcmp(envTest, "1") == 0) allowTestMode = YES;

        dispatch_queue_t q = dispatch_queue_create("com.x1e.camera.provider", DISPATCH_QUEUE_SERIAL);
        X1ECamProviderSource *src = [[X1ECamProviderSource alloc] initWithClientQueue:q
                                                                        allowTestMode:allowTestMode];
        if (!src) {
            fprintf(stderr, "[x1e-cam-ext] Failed to initialize CMIOExtensionProvider\n");
            return 1;
        }
        [CMIOExtensionProvider startServiceWithProvider:src.provider];
        CFRunLoopRun();
    }
    return 0;
}
