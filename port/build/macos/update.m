#import <AppKit/AppKit.h>
#import <Security/Security.h>
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <mach/machine.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#import "update.h"

static BOOL run_command(NSString *path, NSArray<NSString *> *arguments, double timeout)
{
    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:path];
    task.arguments = arguments;
    task.standardInput = NSFileHandle.fileHandleWithNullDevice;
    task.standardOutput = NSFileHandle.fileHandleWithNullDevice;
    task.standardError = NSFileHandle.fileHandleWithNullDevice;
    if (![task launchAndReturnError:nil])
        return NO;
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:timeout];
    while (task.running && deadline.timeIntervalSinceNow > 0)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    if (task.running) {
        kill(task.processIdentifier, SIGKILL);
        [task waitUntilExit];
        return NO;
    }
    return task.terminationStatus == 0;
}

static BOOL fetch(NSURL *url, NSString *path, unsigned int seconds, unsigned int maximum)
{
    return run_command(@"/usr/bin/curl",
                       @[@"-q", @"-fsSL", @"--proto", @"=https", @"--proto-redir", @"=https",
                         @"--connect-timeout", @"3", @"--max-time", @(seconds).stringValue,
                         @"--max-filesize", @(maximum).stringValue, @"--user-agent", @"Halo3-macOS",
                         @"--output", path, @"--", url.absoluteString], seconds + 2);
}

static NSString *valid_version(id value)
{
    if (![value isKindOfClass:NSString.class])
        return nil;
    NSRange match = [value rangeOfString:@"\\Av?[0-9]{1,4}\\.[0-9]{1,4}\\.[0-9]{1,4}(-beta\\.[0-9]{1,5})?\\z"
                                  options:NSRegularExpressionSearch];
    if (match.location == NSNotFound)
        return nil;
    return [value hasPrefix:@"v"] ? [value substringFromIndex:1] : value;
}

// CFBundleShortVersionString is numeric even for a beta. Keep the actual tag
// when comparing two revisions of the same game version.
static NSString *bundle_version(NSDictionary *info)
{
    NSString *base = valid_version(info[@"CFBundleShortVersionString"]);
    NSString *release = valid_version(info[@"Halo3ReleaseVersion"] ?: base);
    if (![base isEqual:[release componentsSeparatedByString:@"-"].firstObject])
        return nil;
    return release;
}

static BOOL newer(NSString *version, NSString *current)
{
    NSArray<NSString *> *a = [version componentsSeparatedByString:@"-beta."];
    NSArray<NSString *> *b = [current componentsSeparatedByString:@"-beta."];
    NSComparisonResult result = [a[0] compare:b[0] options:NSNumericSearch];
    if (result != NSOrderedSame)
        return result == NSOrderedDescending;
    return b.count == 2 && (a.count == 1 || a[1].integerValue > b[1].integerValue);
}

static NSDictionary *matching_asset(id json, NSString *repo, NSString *current, NSString *filename)
{
    if (![json isKindOfClass:NSDictionary.class])
        return nil;
    NSString *tag = json[@"tag_name"];
    NSString *version = valid_version(tag);
    BOOL beta = [version containsString:@"-beta."];
    if (version == nil || !newer(version, current) || (beta && ![current containsString:@"-beta."]) ||
        ![json[@"draft"] isEqual:@NO] || ![json[@"prerelease"] isEqual:@(beta)])
        return nil;
    NSArray *assets = json[@"assets"];
    if (![assets isKindOfClass:NSArray.class])
        return nil;
    NSString *expected_url = [NSString stringWithFormat:@"https://github.com/%@/releases/download/%@/%@", repo, tag, filename];
    for (id asset in assets) {
        if (![asset isKindOfClass:NSDictionary.class] || ![filename isEqual:asset[@"name"]] ||
            ![expected_url isEqual:asset[@"browser_download_url"]])
            continue;
        NSString *digest = asset[@"digest"];
        if ([digest isKindOfClass:NSString.class] &&
            [digest rangeOfString:@"\\Asha256:[0-9a-fA-F]{64}\\z" options:NSRegularExpressionSearch].location != NSNotFound)
            return @{@"url": [NSURL URLWithString:expected_url], @"version": version,
                     @"sha256": [[digest substringFromIndex:7] lowercaseString]};
    }
    return nil;
}

static NSDictionary *find_update(id json, NSString *repo, NSString *current, NSString *filename)
{
    if (![json isKindOfClass:NSArray.class])
        return matching_asset(json, repo, current, filename);
    NSDictionary *best = nil;
    for (id row in json) {
        NSDictionary *asset = matching_asset(row, repo, current, filename);
        if (asset && (!best || newer(asset[@"version"], best[@"version"])))
            best = asset;
    }
    return best;
}

static NSString *sha256(NSString *path)
{
    FILE *file = fopen(path.fileSystemRepresentation, "rb");
    if (file == NULL)
        return nil;
    CC_SHA256_CTX context;
    CC_SHA256_Init(&context);
    unsigned char buffer[65536];
    size_t count;
    while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0)
        CC_SHA256_Update(&context, buffer, (CC_LONG)count);
    BOOL valid = !ferror(file);
    fclose(file);
    if (!valid)
        return nil;
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(hash, &context);
    NSMutableString *hex = [NSMutableString stringWithCapacity:sizeof(hash) * 2];
    for (size_t index = 0; index < sizeof(hash); index++)
        [hex appendFormat:@"%02x", hash[index]];
    return hex;
}

static BOOL verify_signature(NSURL *current, NSURL *candidate)
{
    SecStaticCodeRef installed = NULL, incoming = NULL;
    SecRequirementRef requirement = NULL;
    CFDictionaryRef signing = NULL;
    BOOL valid = NO;
    if (SecStaticCodeCreateWithPath((__bridge CFURLRef)current, kSecCSDefaultFlags, &installed) == errSecSuccess &&
        SecCodeCopySigningInformation(installed, kSecCSSigningInformation, &signing) == errSecSuccess) {
        // A Developer ID installation keeps its existing designated requirement. For an ad hoc
        // build the official HTTPS release and its asset digest authenticate the package.
        id team = ((__bridge NSDictionary *)signing)[(__bridge NSString *)kSecCodeInfoTeamIdentifier];
        BOOL expected_signer = ![team isKindOfClass:NSString.class] ||
                               SecCodeCopyDesignatedRequirement(installed, kSecCSDefaultFlags, &requirement) == errSecSuccess;
        if (expected_signer &&
            SecStaticCodeCreateWithPath((__bridge CFURLRef)candidate, kSecCSDefaultFlags, &incoming) == errSecSuccess)
            valid = SecStaticCodeCheckValidity(incoming, kSecCSStrictValidate | kSecCSCheckAllArchitectures |
                                              kSecCSCheckNestedCode, requirement) == errSecSuccess;
    }
    if (incoming) CFRelease(incoming);
    if (requirement) CFRelease(requirement);
    if (signing) CFRelease(signing);
    if (installed) CFRelease(installed);
    return valid;
}

static BOOL valid_replacement(NSBundle *installed, NSString *candidate, NSString *version)
{
    // Read the replacement's metadata directly. NSBundle can reuse the already loaded bundle identifier.
    NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:
                          [candidate stringByAppendingPathComponent:@"Contents/Info.plist"]];
    if (![installed.bundleIdentifier isEqual:info[@"CFBundleIdentifier"]] ||
        ![version isEqual:bundle_version(info)] || info[@"Halo3PlaytestProfile"] ||
        ![[installed objectForInfoDictionaryKey:@"Halo3Architecture"] isEqual:info[@"Halo3Architecture"]] ||
        ![@"Halo3Launcher" isEqual:info[@"CFBundleExecutable"]])
        return NO;
    struct stat metadata;
    if (lstat(candidate.fileSystemRepresentation, &metadata) != 0 || !S_ISDIR(metadata.st_mode))
        return NO;
    NSURL *url = [NSURL fileURLWithPath:candidate];
    NSArray *architectures = CFBridgingRelease(CFBundleCopyExecutableArchitecturesForURL((__bridge CFURLRef)url));
    NSNumber *expected = [info[@"Halo3Architecture"] isEqual:@"arm64"] ? @(CPU_TYPE_ARM64) : @(CPU_TYPE_X86_64);
    return [architectures containsObject:expected] && verify_signature(installed.bundleURL, url);
}

static void update_message(NSString *title, NSString *detail)
{
    [NSApp activateIgnoringOtherApps:YES];
    NSAlert *alert = [[NSAlert alloc] init];
    alert.messageText = title;
    alert.informativeText = detail;
    [alert runModal];
}

static BOOL replace_from_image(NSBundle *bundle, NSString *image, NSString *digest,
                               NSString *version, int profile_lock)
{
    NSFileManager *files = NSFileManager.defaultManager;
    NSString *app = bundle.bundlePath;
    NSString *parent = app.stringByDeletingLastPathComponent;
    if (![files isWritableFileAtPath:app] || ![files isWritableFileAtPath:parent]) {
        update_message(@"Install Halo 3 before updating", @"Copy Halo 3 to a writable folder such as Applications, then open that copy.");
        return NO;
    }
    int app_lock = open(app.fileSystemRepresentation, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (app_lock < 0)
        return NO;
    BOOL installed = NO;
    NSString *staging = nil;
    @try {
        if (flock(app_lock, LOCK_EX | LOCK_NB) != 0)
            return NO;
        staging = [parent stringByAppendingPathComponent:[@".Halo3-update-" stringByAppendingString:NSUUID.UUID.UUIDString]];
        if (![files createDirectoryAtPath:staging withIntermediateDirectories:NO
                              attributes:@{NSFilePosixPermissions: @0700} error:nil]) {
            staging = nil;
            return NO;
        }
        NSString *mount = [staging stringByAppendingPathComponent:@"mounted"];
        NSString *candidate = [staging stringByAppendingPathComponent:@"Halo 3.app"];
        if (![digest isEqual:sha256(image)] ||
            ![files createDirectoryAtPath:mount withIntermediateDirectories:NO attributes:nil error:nil])
            return NO;
        if (!run_command(@"/usr/bin/hdiutil", @[@"attach", @"-quiet", @"-readonly", @"-nobrowse", @"-mountpoint", mount, image], 20)) {
            if (rmdir(mount.fileSystemRepresentation) != 0)
                staging = nil; // The disk service may still have the mount open.
            return NO;
        }
        NSString *mounted_app = [mount stringByAppendingPathComponent:@"Halo 3.app"];
        BOOL copied = valid_replacement(bundle, mounted_app, version) &&
                      run_command(@"/usr/bin/ditto", @[mounted_app, candidate], 25);
        if (!run_command(@"/usr/bin/hdiutil", @[@"detach", @"-quiet", mount], 15)) {
            // Leave a mounted image intact if the system could not detach it.
            staging = nil;
            return NO;
        }
        struct stat held, actual;
        if (!copied || !valid_replacement(bundle, candidate, version) ||
            fstat(app_lock, &held) != 0 || lstat(app.fileSystemRepresentation, &actual) != 0 ||
            held.st_dev != actual.st_dev || held.st_ino != actual.st_ino ||
            renameatx_np(AT_FDCWD, app.fileSystemRepresentation, AT_FDCWD, candidate.fileSystemRepresentation, RENAME_SWAP) != 0)
            return NO;

        NSTask *replacement = [[NSTask alloc] init];
        replacement.executableURL = [NSURL fileURLWithPath:
                                     [app stringByAppendingPathComponent:@"Contents/MacOS/Halo3Launcher"]];
        NSMutableDictionary *environment = [NSProcessInfo.processInfo.environment mutableCopy];
        environment[@"HALO3_NO_UPDATE"] = @"1";
        replacement.environment = environment;
        flock(profile_lock, LOCK_UN);
        installed = [replacement launchAndReturnError:nil];
        if (!installed) {
            if (renameatx_np(AT_FDCWD, app.fileSystemRepresentation,
                             AT_FDCWD, candidate.fileSystemRepresentation, RENAME_SWAP) != 0) {
                staging = nil; // Preserve the previous app for recovery.
                update_message(@"Could not restore the previous app",
                               [NSString stringWithFormat:@"The previous copy is at %@.", candidate]);
                return YES;
            }
            flock(profile_lock, LOCK_EX);
        }
        return installed;
    } @finally {
        if (staging)
            [files removeItemAtPath:staging error:nil];
        close(app_lock);
    }
}

static NSString *temporary_file(NSString *kind)
{
    NSString *name = [NSString stringWithFormat:@".halo3-%@-%@", kind, NSUUID.UUID.UUIDString];
    return [NSTemporaryDirectory() stringByAppendingPathComponent:name];
}

BOOL halo3_check_for_update(NSBundle *bundle, NSString *profile, int profile_lock, BOOL requested)
{
    NSDictionary *env = NSProcessInfo.processInfo.environment;
    // Finder launches may discover a managed install after NSProcessInfo cached its environment.
    const char *managed = getenv("HALO3_MANAGED");
    if (managed && !strcmp(managed, "1")) {
        if (requested)
            update_message(@"Managed by Halo Reloaded", @"Check for game updates in Halo Reloaded.");
        return NO;
    }
    if (!requested && ([env[@"HALO3_NO_UPDATE"] isEqual:@"1"] || [env[@"HALO3_HEADLESS"] isEqual:@"1"] ||
                       [env[@"HALO3_WINDOW"] isEqual:@"0"]))
        return NO;
    NSString *repo = [bundle objectForInfoDictionaryKey:@"Halo3UpdateRepository"];
    NSString *architecture = [bundle objectForInfoDictionaryKey:@"Halo3Architecture"];
    NSString *current = bundle_version(bundle.infoDictionary);
    if (current == nil || !([architecture isEqual:@"arm64"] || [architecture isEqual:@"x86_64"]) || repo.length == 0 ||
        [repo rangeOfString:@"\\A[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+\\z" options:NSRegularExpressionSearch].location == NSNotFound)
        return NO;
    BOOL beta = [current containsString:@"-beta."];
    NSString *last_check = [profile stringByAppendingPathComponent:
                            [NSString stringWithFormat:@".last-update-check-%@%@", architecture, beta ? @"-beta" : @""]];
    NSFileManager *files = NSFileManager.defaultManager;
    NSDate *last = [files attributesOfItemAtPath:last_check error:nil].fileModificationDate;
    if (!requested && last && -last.timeIntervalSinceNow < 86400)
        return NO;
    [@"checked\n" writeToFile:last_check atomically:YES encoding:NSUTF8StringEncoding error:nil];
    NSString *metadata = temporary_file(@"release");
    NSURL *api = [NSURL URLWithString:[NSString stringWithFormat:@"https://api.github.com/repos/%@/releases%@",
                                       repo, beta ? @"?per_page=30" : @"/latest"]];
    BOOL reached = fetch(api, metadata, 10, (beta ? 4 : 1) * 1024 * 1024);
    NSData *json = reached ? [NSData dataWithContentsOfFile:metadata] : nil;
    [files removeItemAtPath:metadata error:nil];
    NSString *filename = [NSString stringWithFormat:@"Halo3-macos-%@.dmg", architecture];
    NSDictionary *release = json ? find_update([NSJSONSerialization JSONObjectWithData:json options:0 error:nil],
                                               repo, current, filename) : nil;
    if (release == nil) {
        if (requested)
            update_message(reached ? @"No Mac update available" : @"Could not check for updates",
                           reached ? @"The release channel has no newer installer for this architecture." :
                                     @"You can start Halo 3 and check again later.");
        return NO;
    }
    [NSApp activateIgnoringOtherApps:YES];
    NSAlert *alert = [[NSAlert alloc] init];
    alert.messageText = [NSString stringWithFormat:@"Halo 3 %@ is available", release[@"version"]];
    alert.informativeText = @"Install the update and relaunch Halo 3. Your game data and saves stay in Application Support.";
    [alert addButtonWithTitle:@"Install and Relaunch"];
    [alert addButtonWithTitle:@"Later"];
    if ([alert runModal] != NSAlertFirstButtonReturn)
        return NO;
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 340, 88)
                                               styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    panel.title = @"Updating Halo 3";
    NSTextField *label = [NSTextField labelWithString:@"Downloading and verifying the update…"];
    label.frame = NSMakeRect(20, 48, 300, 22);
    [panel.contentView addSubview:label];
    NSProgressIndicator *progress = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, 20, 300, 16)];
    progress.indeterminate = YES;
    [panel.contentView addSubview:progress];
    [progress startAnimation:nil];
    [panel center];
    [panel orderFront:nil];
    NSString *image = [temporary_file(@"update") stringByAppendingPathExtension:@"dmg"];
    BOOL installed = fetch(release[@"url"], image, 120, 512 * 1024 * 1024) &&
                     replace_from_image(bundle, image, release[@"sha256"], release[@"version"], profile_lock);
    [panel orderOut:nil];
    [files removeItemAtPath:image error:nil];
    if (!installed)
        update_message(@"Could not install the update", @"Halo 3 will continue with the current version.");
    return installed;
}
