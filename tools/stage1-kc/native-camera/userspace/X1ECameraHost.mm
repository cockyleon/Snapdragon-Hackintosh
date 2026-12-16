/* SPDX-License-Identifier: MIT */
/*
 * X1ECameraHost.mm — Minimal macOS host application for activating and
 * managing the X1ECamera CoreMediaIO System Extension (com.x1e.camera.extension)
 * via OSSystemExtensionManager so Photo Booth, FaceTime, Safari, Chrome, and
 * AVFoundation clients can enumerate "Yoga Slim 7x Camera".
 *
 * Usage:
 *   /Applications/X1ECameraHost.app/Contents/MacOS/X1ECameraHost --activate
 *   /Applications/X1ECameraHost.app/Contents/MacOS/X1ECameraHost --deactivate
 *   /Applications/X1ECameraHost.app/Contents/MacOS/X1ECameraHost --status
 *   open /Applications/X1ECameraHost.app
 */

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreMediaIO/CoreMediaIO.h>
#import <Foundation/Foundation.h>
#import <SystemExtensions/SystemExtensions.h>

#include <cstdio>
#include <cstring>

static NSString *const kX1ECamExtensionBundleID = @"com.x1e.camera.extension";

static void printCaptureDevices(void) {
    // Allow DAL/CMIO extensions to be visible in this process as well.
    CMIOObjectPropertyAddress prop = {
        kCMIOHardwarePropertyAllowScreenCaptureDevices,
        kCMIOObjectPropertyScopeGlobal,
        kCMIOObjectPropertyElementMain
    };
    UInt32 allow = 1;
    CMIOObjectSetPropertyData(kCMIOObjectSystemObject, &prop, 0, nullptr, sizeof(allow), &allow);

    NSArray<AVCaptureDeviceType> *types = @[
        AVCaptureDeviceTypeBuiltInWideAngleCamera,
        AVCaptureDeviceTypeExternal
    ];
    AVCaptureDeviceDiscoverySession *session =
        [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types
                                                               mediaType:AVMediaTypeVideo
                                                                position:AVCaptureDevicePositionUnspecified];
    printf("[x1e-cam-host] AVFoundation video devices (%lu):\n",
           static_cast<unsigned long>(session.devices.count));
    for (AVCaptureDevice *dev in session.devices) {
        printf("  - %s (uniqueID=%s, model=%s, manufacturer=%s)\n",
               dev.localizedName.UTF8String,
               dev.uniqueID.UTF8String,
               dev.modelID.UTF8String,
               dev.manufacturer.UTF8String);
    }
    fflush(stdout);
}

@interface X1ECameraHostDelegate : NSObject <NSApplicationDelegate, OSSystemExtensionRequestDelegate>
@property (nonatomic, assign) BOOL deactivateMode;
@property (nonatomic, assign) BOOL cliMode;
@property (nonatomic, assign) int exitCode;
@end

@implementation X1ECameraHostDelegate

- (void)submitExtensionRequest {
    OSSystemExtensionRequest *req = nil;
    if (self.deactivateMode) {
        printf("[x1e-cam-host] Submitting deactivation request for %s...\n",
               kX1ECamExtensionBundleID.UTF8String);
        req = [OSSystemExtensionRequest deactivationRequestForExtension:kX1ECamExtensionBundleID
                                                                  queue:dispatch_get_main_queue()];
    } else {
        printf("[x1e-cam-host] Submitting activation request for %s...\n",
               kX1ECamExtensionBundleID.UTF8String);
        req = [OSSystemExtensionRequest activationRequestForExtension:kX1ECamExtensionBundleID
                                                                queue:dispatch_get_main_queue()];
    }
    fflush(stdout);
    req.delegate = self;
    [[OSSystemExtensionManager sharedManager] submitRequest:req];
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    [self submitExtensionRequest];
}

- (OSSystemExtensionReplacementAction)request:(OSSystemExtensionRequest *)request
                  actionForReplacingExtension:(OSSystemExtensionProperties *)existing
                                withExtension:(OSSystemExtensionProperties *)ext {
    (void)request;
    printf("[x1e-cam-host] Replacing existing extension %s (%s) with %s (%s)\n",
           existing.bundleIdentifier.UTF8String,
           existing.bundleVersion.UTF8String,
           ext.bundleIdentifier.UTF8String,
           ext.bundleVersion.UTF8String);
    fflush(stdout);
    return OSSystemExtensionReplacementActionReplace;
}

- (void)requestNeedsUserApproval:(OSSystemExtensionRequest *)request {
    (void)request;
    printf("[x1e-cam-host] System extension requires user approval!\n");
    printf("  Open System Settings -> General -> Login Items & Extensions -> Camera Extensions\n");
    printf("  (or Privacy & Security) and allow \"Yoga Slim 7x Camera\" / \"X1ECameraHost\".\n");
    printf("  Waiting for approval (press Ctrl-C to stop waiting)...\n");
    fflush(stdout);
    if (!self.cliMode) {
        NSURL *url = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.LoginItems-Settings.extension"];
        if (url) [[NSWorkspace sharedWorkspace] openURL:url];
    }
}

- (void)finishWithExitCode:(int)code {
    fflush(stdout);
    fflush(stderr);
    self.exitCode = code;
    [NSApp stop:nil];
    // Post a dummy event so -[NSApplication run] wakes up and returns to main().
    NSEvent *wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                       location:NSZeroPoint
                                  modifierFlags:0
                                      timestamp:0
                                   windowNumber:0
                                        context:nil
                                        subtype:0
                                          data1:0
                                          data2:0];
    if (wake) [NSApp postEvent:wake atStart:YES];
}

- (void)request:(OSSystemExtensionRequest *)request didFinishWithResult:(OSSystemExtensionRequestResult)result {
    (void)request;
    const char *resStr = "unknown";
    if (result == OSSystemExtensionRequestCompleted) {
        resStr = "completed";
    } else if (result == OSSystemExtensionRequestWillCompleteAfterReboot) {
        resStr = "will-complete-after-reboot";
    }
    printf("[x1e-cam-host] Request finished: %s\n", resStr);
    if (!self.deactivateMode && result == OSSystemExtensionRequestCompleted) {
        // Give registerassistantservice a moment to publish the CMIO device.
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1 * NSEC_PER_SEC)),
                       dispatch_get_main_queue(), ^{
            printCaptureDevices();
            [self finishWithExitCode:0];
        });
        return;
    }
    [self finishWithExitCode:0];
}

- (void)request:(OSSystemExtensionRequest *)request didFailWithError:(NSError *)error {
    (void)request;
    fprintf(stderr, "[x1e-cam-host] Request FAILED: domain=%s code=%ld (%s)\n",
            error.domain.UTF8String,
            static_cast<long>(error.code),
            error.localizedDescription.UTF8String);
    if (error.code == 8 || error.code == 4 || error.code == 3) {
        fprintf(stderr, "  Hint: Ensure `sudo systemextensionsctl developer on` is enabled (requires lp-sip0 bit 0 / 0x803)\n");
        fprintf(stderr, "        and X1ECameraHost.app is located in /Applications.\n");
    } else if (error.code == 9) {
        fprintf(stderr, "  Hint: Extension validation failed in registerassistantservice.\n");
        fprintf(stderr, "        Verify Info.plist CMIOExtensionMachServiceName has a matching prefix in\n");
        fprintf(stderr, "        com.apple.security.application-groups entitlement and rebuild/reinstall.\n");
    }
    [self finishWithExitCode:1];
}

@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        BOOL deactivate = NO;
        BOOL statusOnly = NO;
        BOOL cliMode = NO;

        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--deactivate") == 0) {
                deactivate = YES;
                cliMode = YES;
            } else if (strcmp(argv[i], "--activate") == 0) {
                deactivate = NO;
                cliMode = YES;
            } else if (strcmp(argv[i], "--status") == 0) {
                statusOnly = YES;
            } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
                printf("Usage: X1ECameraHost [--activate | --deactivate | --status]\n");
                return 0;
            }
        }

        if (statusOnly) {
            printCaptureDevices();
            printf("Run `systemextensionsctl list` to inspect sysextd state.\n");
            return 0;
        }

        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:cliMode ? NSApplicationActivationPolicyAccessory
                                         : NSApplicationActivationPolicyRegular];
        X1ECameraHostDelegate *delegate = [[X1ECameraHostDelegate alloc] init];
        delegate.deactivateMode = deactivate;
        delegate.cliMode = cliMode;
        delegate.exitCode = 0;
        app.delegate = delegate;
        [app run];
        return delegate.exitCode;
    }
}
