// Small native contract test. Uses only synthetic release and library data.
#import "update.m"
#import "reloaded.h"
#include <assert.h>

static void test_finder_profile(void)
{
    NSFileManager *files = NSFileManager.defaultManager;
    NSString *root = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSString *dir = [root stringByAppendingPathComponent:@"Halo Reloaded"];
    NSString *path = [dir stringByAppendingPathComponent:@"library.json"];
    NSString *entry = [root stringByAppendingPathComponent:@"Halo 3.app/Contents/MacOS/Halo3Launcher"];
    assert(!reloaded_library(root, @{}, nil));
    assert([files createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]);
    NSDictionary *fixture = @{@"Profile": @"Flying Cat 7", @"Halo3": @{@"Install": @{@"Entry": entry}}};
    assert([[NSJSONSerialization dataWithJSONObject:fixture options:0 error:nil] writeToFile:path atomically:YES]);
    NSDictionary *library = reloaded_library(root, @{}, nil);
    assert([reloaded_name(library) isEqual:@"Flying Cat 7"]);
    assert(reloaded_owns_updates(library, entry));
    assert(!reloaded_owns_updates(library, [root stringByAppendingPathComponent:@"Other"]));
    assert(!reloaded_library(root, @{}, @"review"));
    assert(!reloaded_library(root, @{@"HALO3_DATA": root}, nil));
    assert(!reloaded_library(root, @{@"HALO3_PROFILE_NAME": @"Chosen"}, nil));
    for (id bad in @[@"player 1", @"", @"A  B", @"123", @"A\n", @"SixteenLettersXY", @42, NSNull.null])
        assert(!reloaded_name(@{@"Profile": bad}));
    assert([@"{\"Profile\":\"Pilot\"}" writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    assert([reloaded_name(reloaded_library(root, @{}, nil)) isEqual:@"Pilot"]);
    assert([@"{" writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    assert(!reloaded_library(root, @{}, nil));
    assert([[NSMutableData dataWithLength:256 * 1024 + 1] writeToFile:path atomically:YES]);
    assert(!reloaded_library(root, @{}, nil));
    assert([files removeItemAtPath:root error:nil]);
}

static NSDictionary *row(NSString *version, NSString *arch)
{
    NSString *file = [NSString stringWithFormat:@"Halo3-macos-%@.dmg", arch];
    NSString *url = [NSString stringWithFormat:@"https://github.com/owner/game/releases/download/%@/%@", version, file];
    NSString *digest = [@"sha256:" stringByPaddingToLength:71 withString:@"a" startingAtIndex:0];
    return @{@"tag_name": version, @"draft": @NO, @"prerelease": @([version containsString:@"-beta."]),
             @"assets": @[@{@"name": file, @"digest": digest, @"browser_download_url": url}]};
}

int main(void)
{
    @autoreleasepool {
        test_finder_profile();
        NSString *file = @"Halo3-macos-arm64.dmg";
        NSDictionary *b9 = row(@"v0.21.0-beta.9", @"arm64");
        NSDictionary *b10 = row(@"v0.21.0-beta.10", @"arm64");
        NSDictionary *intel = row(@"v0.21.0-beta.12", @"x86_64");
        NSDictionary *stable = row(@"v0.21.0", @"arm64");
        assert(!valid_version(@"v1.2.3-beta.x"));
        assert(!valid_version(@"v1.2.3-rc.1"));
        assert([valid_version(@"v1.2.3-beta.10") isEqual:@"1.2.3-beta.10"]);
        assert([bundle_version(@{@"CFBundleShortVersionString": @"0.21.0",
                                 @"Halo3ReleaseVersion": @"v0.21.0-beta.9"}) isEqual:@"0.21.0-beta.9"]);
        NSDictionary *bad = @{@"CFBundleShortVersionString": @"0.20.0", @"Halo3ReleaseVersion": @"v0.21.0-beta.9"};
        assert(!bundle_version(bad));
        assert(!find_update(b10, @"owner/game", @"0.20.0", file));
        assert(!find_update(b10, @"owner/game", @"0.21.0-beta.10", file));
        assert(!find_update(b9, @"owner/game", @"0.21.0-beta.10", file));
        assert(!find_update(intel, @"owner/game", @"0.21.0-beta.9", file));
        assert(!find_update(stable, @"another/repo", @"0.20.0", file));
        NSArray *versions = @[b10, intel, b9, NSNull.null];
        assert([find_update(versions, @"owner/game", @"0.21.0-beta.8", file)[@"version"] isEqual:@"0.21.0-beta.10"]);
        NSArray *promoted = @[stable, b10];
        assert([find_update(promoted, @"owner/game", @"0.21.0-beta.10", file)[@"version"] isEqual:@"0.21.0"]);
        assert(!find_update(promoted, @"owner/game", @"0.21.0", file));
        NSMutableDictionary *hidden = [b10 mutableCopy];
        hidden[@"draft"] = @YES;
        assert(!find_update(hidden, @"owner/game", @"0.21.0-beta.9", file));
        hidden[@"draft"] = @NO;
        hidden[@"prerelease"] = @NO;
        assert(!find_update(hidden, @"owner/game", @"0.21.0-beta.9", file));
        puts("Mac game channel and update metadata checks passed.");
    }
    return 0;
}
