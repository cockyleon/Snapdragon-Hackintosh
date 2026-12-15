// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// x1e-airdrop-hook.m: Non-destructive userspace ObjC runtime probe & Case-A
// workaround for macOS sharingd AirDrop `SameAccount` stalls on systems without
// Apple SEP BAA (e.g., Snapdragon X1E80100 running macOS via UniXNU).
//
// Background:
//   On ARM64 without an Apple Secure Enclave, Apple's IDS servers reject device
//   attestation with FTErrorDomain 6001 / ServerRegistrationUnsupported.
//   Because identityservicesd cannot obtain an Apple-signed ValidationRecord or
//   RPIdentity-sameaccount record, sharingd can get stuck in SameAccount checks
//   when discovering or connecting to the user's own nearby Apple devices.
//
// Design & Safety:
//   - Never modifies /System (loaded strictly via user LaunchAgent wrapper).
//   - Guards on getprogname() == "sharingd" / "sharingd-shadow".
//   - Built-in crash-loop circuit breaker (>= 4 launches within 20 s -> passive).
//   - Strictly checks ObjC type encoding ("B@:" / "c@:", 2 args: self, _cmd)
//     before swizzling; uses imp_implementationWithBlock() for arm64e PAC safety.
//   - Supports 3 modes via X1E_AIRDROP_HOOK_MODE:
//       observe : Discover & log SameAccount/isMe classes/selectors & return values
//                 without altering behavior.
//       bypass  : Force 0-arg BOOL SameAccount/isMe getters on AirDrop/Sharing
//                 classes to return NO so sharingd falls back to standard
//                 Everyone/peer flow instead of stalling on missing IDS certs.
//       custom  : Apply only explicit X1E_AIRDROP_FORCE_NO / X1E_AIRDROP_FORCE_YES
//                 rules ("ClassName:selector" or "*:selector", comma-separated).

#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef BOOL (*X1EBoolGetterIMP)(id, SEL);

static NSString *gLogDir = nil;
static NSString *gMode = @"observe";
static NSMutableSet<NSString *> *gSwizzled = nil;
static NSMutableSet<NSString *> *gForceNo = nil;
static NSMutableSet<NSString *> *gForceYes = nil;
static NSMutableDictionary<NSString *, NSNumber *> *gCallCounts = nil;
static dispatch_queue_t gHookQueue = nil;
static BOOL gSafeMode = NO;

static void x1eEnsureDir(NSString *dir) {
    if (!dir.length) return;
    [[NSFileManager defaultManager] createDirectoryAtPath:dir
                              withIntermediateDirectories:YES
                                               attributes:nil
                                                    error:nil];
}

static void x1eAppendFile(NSString *path, NSString *line, unsigned long long maxBytes) {
    if (!path.length || !line.length) return;
    const char *cpath = [path fileSystemRepresentation];
    struct stat st;
    if (stat(cpath, &st) == 0 && (unsigned long long)st.st_size > maxBytes) {
        NSString *bak = [path stringByAppendingString:@".prev"];
        rename(cpath, [bak fileSystemRepresentation]);
    }
    FILE *fp = fopen(cpath, "a");
    if (!fp) return;
    fputs([line UTF8String], fp);
    fclose(fp);
}

static void x1eLog(NSString *fmt, ...) NS_FORMAT_FUNCTION(1, 2);
static void x1eLog(NSString *fmt, ...) {
    if (!gLogDir.length) return;
    va_list ap;
    va_start(ap, fmt);
    NSString *msg = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tmv);

    NSString *line = [NSString stringWithFormat:@"[%s pid=%d] %@\n", ts, (int)getpid(), msg];
    NSString *logPath = [gLogDir stringByAppendingPathComponent:@"hook.log"];
    x1eAppendFile(logPath, line, 1024ULL * 1024ULL);
}

static BOOL x1eCheckCircuitBreaker(void) {
    NSString *stampPath = [gLogDir stringByAppendingPathComponent:@"hook-restarts.txt"];
    time_t now = time(NULL);
    NSMutableArray<NSNumber *> *recent = [NSMutableArray array];

    NSString *existing = [NSString stringWithContentsOfFile:stampPath
                                                   encoding:NSUTF8StringEncoding
                                                      error:nil];
    if (existing.length) {
        for (NSString *tok in [existing componentsSeparatedByCharactersInSet:
                                            [NSCharacterSet newlineCharacterSet]]) {
            long long t = [tok longLongValue];
            if (t > 0 && (now - (time_t)t) <= 20) {
                [recent addObject:@(t)];
            }
        }
    }
    [recent addObject:@((long long)now)];

    NSMutableString *out = [NSMutableString string];
    for (NSNumber *n in recent) {
        [out appendFormat:@"%lld\n", [n longLongValue]];
    }
    [out writeToFile:stampPath atomically:YES encoding:NSUTF8StringEncoding error:nil];

    return (recent.count >= 4);
}

static NSMutableSet<NSString *> *x1eParseRuleEnv(const char *envName) {
    NSMutableSet<NSString *> *set = [NSMutableSet set];
    const char *raw = getenv(envName);
    if (!raw || !raw[0]) return set;
    NSString *s = [NSString stringWithUTF8String:raw];
    for (NSString *item in [s componentsSeparatedByString:@","]) {
        NSString *trimmed = [item stringByTrimmingCharactersInSet:
                                      [NSCharacterSet whitespaceAndNewlineCharacterSet]];
        if (trimmed.length) [set addObject:trimmed];
    }
    return set;
}

static BOOL x1eRuleMatches(NSSet<NSString *> *rules, NSString *clsName, NSString *selName) {
    if (!rules.count) return NO;
    NSString *exact = [NSString stringWithFormat:@"%@:%@", clsName, selName];
    if ([rules containsObject:exact]) return YES;
    NSString *wild = [NSString stringWithFormat:@"*:%@", selName];
    if ([rules containsObject:wild]) return YES;
    return NO;
}

static BOOL x1eIsInterestingClass(const char *cname) {
    if (!cname || !cname[0]) return NO;
    // Never touch core Foundation / ObjC / OS runtime classes.
    if (strncmp(cname, "NS", 2) == 0 || strncmp(cname, "CF", 2) == 0 ||
        strncmp(cname, "OS_", 3) == 0 || strncmp(cname, "__", 2) == 0) {
        return NO;
    }
    // Focus on Sharing / AirDrop / Rapport / Identity classes (including Swift @objc names).
    if (strcasestr(cname, "AirDrop") != NULL ||
        strcasestr(cname, "AppleID") != NULL ||
        strcasestr(cname, "StatusMonitor") != NULL ||
        strcasestr(cname, "SFNode") != NULL ||
        strcasestr(cname, "SDNode") != NULL ||
        strcasestr(cname, "RPIdentity") != NULL ||
        strcasestr(cname, "RPCompanion") != NULL ||
        strcasestr(cname, "Sharing") != NULL ||
        (strncmp(cname, "SD", 2) == 0 &&
         (strcasestr(cname, "Discovery") != NULL ||
          strcasestr(cname, "Transfer") != NULL ||
          strcasestr(cname, "Browser") != NULL ||
          strcasestr(cname, "Session") != NULL ||
          strcasestr(cname, "Account") != NULL ||
          strcasestr(cname, "Contact") != NULL ||
          strcasestr(cname, "Identity") != NULL))) {
        return YES;
    }
    return NO;
}

static BOOL x1eIsInterestingSelectorForDump(const char *sname) {
    if (!sname || !sname[0]) return NO;
    return (strcasestr(sname, "sameaccount") != NULL ||
            strcasestr(sname, "isme") != NULL ||
            strcmp(sname, "me") == 0 ||
            strcasestr(sname, "discoverablemode") != NULL ||
            strcasestr(sname, "contactsonly") != NULL ||
            strcasestr(sname, "validationrecord") != NULL ||
            strcasestr(sname, "appleid") != NULL ||
            strcasestr(sname, "mydevice") != NULL ||
            strcasestr(sname, "sameappleid") != NULL);
}

static BOOL x1eIsDefaultBypassSelector(const char *sname) {
    if (!sname || !sname[0]) return NO;
    // Exclude setters or mutators.
    if (strncmp(sname, "set", 3) == 0 || strchr(sname, ':') != NULL) return NO;
    if (strcasecmp(sname, "isMe") == 0 ||
        strcasecmp(sname, "me") == 0 ||
        strcasecmp(sname, "isSameAccount") == 0 ||
        strcasecmp(sname, "sameAccount") == 0 ||
        strcasecmp(sname, "isSameAccountDevice") == 0 ||
        strcasecmp(sname, "sameAccountDevice") == 0 ||
        strcasecmp(sname, "isSameAppleID") == 0 ||
        strcasecmp(sname, "sameAppleID") == 0 ||
        strcasecmp(sname, "isMyDevice") == 0) {
        return YES;
    }
    return NO;
}

static BOOL x1eIsZeroArgBoolGetter(Method m) {
    if (method_getNumberOfArguments(m) != 2) return NO;
    const char *enc = method_getTypeEncoding(m);
    if (!enc || !enc[0]) return NO;
    // 'B' = C99 _Bool / arm64 BOOL; 'c' = signed char BOOL.
    return (enc[0] == 'B' || enc[0] == 'c');
}

typedef enum {
    X1EActionNone = 0,
    X1EActionObserve = 1,
    X1EActionForceNo = 2,
    X1EActionForceYes = 3
} X1EHookAction;

static X1EHookAction x1eDecideAction(NSString *clsName, NSString *selName, const char *sname) {
    if (x1eRuleMatches(gForceNo, clsName, selName)) return X1EActionForceNo;
    if (x1eRuleMatches(gForceYes, clsName, selName)) return X1EActionForceYes;

    if ([gMode isEqualToString:@"custom"]) {
        return X1EActionNone;
    }
    if (x1eIsDefaultBypassSelector(sname)) {
        if ([gMode isEqualToString:@"bypass"]) return X1EActionForceNo;
        if ([gMode isEqualToString:@"observe"]) return X1EActionObserve;
    }
    // In observe mode, also log contactsOnly / discoverableMode BOOL getters for visibility.
    if ([gMode isEqualToString:@"observe"] &&
        (strcasestr(sname, "contactsonly") != NULL || strcasestr(sname, "sameaccount") != NULL)) {
        return X1EActionObserve;
    }
    return X1EActionNone;
}

static void x1eScanAndInstall(const char *phase) {
    if (gSafeMode) return;

    unsigned int clsCount = 0;
    Class *classes = objc_copyClassList(&clsCount);
    if (!classes) return;

    NSMutableString *dump = [NSMutableString string];
    [dump appendFormat:@"# x1e-airdrop-hook selector scan (%s, pid=%d, mode=%@)\n",
                       phase, (int)getpid(), gMode];

    unsigned int matchedClasses = 0;
    unsigned int matchedMethods = 0;
    unsigned int hookedNow = 0;

    for (unsigned int i = 0; i < clsCount; i++) {
        Class cls = classes[i];
        const char *cname = class_getName(cls);
        if (!x1eIsInterestingClass(cname)) continue;

        unsigned int mCount = 0;
        Method *methods = class_copyMethodList(cls, &mCount);
        if (!methods) continue;

        BOOL classHadMatch = NO;
        NSString *clsName = [NSString stringWithUTF8String:cname];

        for (unsigned int j = 0; j < mCount; j++) {
            Method m = methods[j];
            SEL sel = method_getName(m);
            const char *sname = sel_getName(sel);
            if (!sname) continue;

            BOOL dumpMatch = x1eIsInterestingSelectorForDump(sname);
            NSString *selName = [NSString stringWithUTF8String:sname];
            BOOL explicitRule = x1eRuleMatches(gForceNo, clsName, selName) ||
                                x1eRuleMatches(gForceYes, clsName, selName);
            if (!dumpMatch && !explicitRule) continue;

            const char *enc = method_getTypeEncoding(m) ?: "?";
            BOOL isBoolGetter = x1eIsZeroArgBoolGetter(m);
            if (!classHadMatch) {
                matchedClasses++;
                classHadMatch = YES;
            }
            matchedMethods++;

            X1EHookAction action = isBoolGetter ? x1eDecideAction(clsName, selName, sname)
                                                : X1EActionNone;
            const char *actStr = (action == X1EActionForceNo)  ? "FORCE_NO" :
                                 (action == X1EActionForceYes) ? "FORCE_YES" :
                                 (action == X1EActionObserve)  ? "OBSERVE" : "dump-only";
            [dump appendFormat:@"%@:%@  enc=%s  args=%u  action=%s\n",
                               clsName, selName, enc, method_getNumberOfArguments(m), actStr];

            if (action == X1EActionNone) continue;

            NSString *key = [NSString stringWithFormat:@"%@:%@", clsName, selName];
            if ([gSwizzled containsObject:key]) continue;
            [gSwizzled addObject:key];

            IMP origImp = method_getImplementation(m);
            if (!origImp) continue;

            IMP newImp = imp_implementationWithBlock(^BOOL(id selfObj) {
                BOOL origVal = ((X1EBoolGetterIMP)origImp)(selfObj, sel);
                BOOL retVal = (action == X1EActionForceNo)  ? NO :
                              (action == X1EActionForceYes) ? YES : origVal;

                // Rate-limit noisy getters: log first 15 calls, then every 100th.
                __block NSUInteger count = 0;
                dispatch_sync(gHookQueue, ^{
                    count = [gCallCounts[key] unsignedIntegerValue] + 1;
                    gCallCounts[key] = @(count);
                });
                if (count <= 15 || (count % 100) == 0) {
                    x1eLog(@"[%s #%lu] -[%@ %@] orig=%s -> ret=%s",
                           actStr, (unsigned long)count, clsName, selName,
                           origVal ? "YES" : "NO", retVal ? "YES" : "NO");
                }
                return retVal;
            });

            if (newImp) {
                method_setImplementation(m, newImp);
                hookedNow++;
            }
        }
        free(methods);
    }
    free(classes);

    NSString *dumpPath = [gLogDir stringByAppendingPathComponent:@"discovered-selectors.txt"];
    [dump writeToFile:dumpPath atomically:YES encoding:NSUTF8StringEncoding error:nil];

    x1eLog(@"scan(%s): classes=%u methods=%u newlyHooked=%u totalHooked=%lu",
           phase, matchedClasses, matchedMethods, hookedNow, (unsigned long)gSwizzled.count);
}

__attribute__((constructor))
static void x1eAirdropHookInit(void) {
    const char *prog = getprogname();
    if (!prog || (strcmp(prog, "sharingd") != 0 && strcmp(prog, "sharingd-shadow") != 0)) {
        return;
    }

    @autoreleasepool {
        const char *logDirEnv = getenv("X1E_AIRDROP_LOG_DIR");
        if (logDirEnv && logDirEnv[0]) {
            gLogDir = [NSString stringWithUTF8String:logDirEnv];
        } else {
            gLogDir = [NSHomeDirectory()
                stringByAppendingPathComponent:@"Library/Application Support/x1e-airdrop"];
        }
        x1eEnsureDir(gLogDir);

        const char *modeEnv = getenv("X1E_AIRDROP_HOOK_MODE");
        if (modeEnv && modeEnv[0]) {
            gMode = [[NSString stringWithUTF8String:modeEnv] lowercaseString];
        } else {
            gMode = @"observe";
        }

        gSwizzled = [NSMutableSet set];
        gCallCounts = [NSMutableDictionary dictionary];
        gHookQueue = dispatch_queue_create("org.x1e.airdrop-hook.log", DISPATCH_QUEUE_SERIAL);
        gForceNo = x1eParseRuleEnv("X1E_AIRDROP_FORCE_NO");
        gForceYes = x1eParseRuleEnv("X1E_AIRDROP_FORCE_YES");

        if (x1eCheckCircuitBreaker()) {
            gSafeMode = YES;
            x1eLog(@"CIRCUIT BREAKER TRIGGERED (>=4 starts in 20s); hook disabled in SAFE MODE");
            return;
        }

        x1eLog(@"LOADED into %s (mode=%@, forceNo=%lu, forceYes=%lu)",
               prog, gMode, (unsigned long)gForceNo.count, (unsigned long)gForceYes.count);

        x1eScanAndInstall("init");

        // Re-scan after lazy framework/bundle loading completes.
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.5 * NSEC_PER_SEC)),
                       dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                           @autoreleasepool {
                               x1eScanAndInstall("delayed-2.5s");
                           }
                       });
    }
}
