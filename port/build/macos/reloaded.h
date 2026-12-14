// Finder and Halo Reloaded share ~/Library/Application Support/Halo 3 macOS.
// Look up the selection at launch, never write a second copy into a game profile.
#import <Foundation/Foundation.h>

static NSDictionary *reloaded_library(NSString *support, NSDictionary *env, NSString *review)
{
    // Reloaded sets HALO3_DATA even for the built-in profile, where the absence
    // of a name is significant. Keep explicit launches and review apps isolated.
    if (review.length || env[@"HALO3_DATA"] || env[@"HALO3_MANAGED"] || env[@"HALO3_PROFILE_NAME"] ||
        env[@"HALO3_NO_PROFILE"] || env[@"HALO3_GAMERTAG"] || env[@"RECOMPLAUNCHER"])
        return nil;
    NSString *path = [support stringByAppendingPathComponent:@"Halo Reloaded/library.json"];
    NSDictionary *attributes = [NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if (![attributes.fileType isEqual:NSFileTypeRegular] || attributes.fileSize > 256 * 1024)
        return nil;
    NSData *bytes = [NSData dataWithContentsOfFile:path];
    if (!bytes.length || bytes.length > 256 * 1024)
        return nil;
    id json = [NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
    return [json isKindOfClass:NSDictionary.class] ? json : nil;
}

static NSString *reloaded_name(NSDictionary *library)
{
    NSString *name = library[@"Profile"];
    if (![name isKindOfClass:NSString.class] || ![name length] || [name length] > 15 ||
        [name caseInsensitiveCompare:@"Player 1"] == NSOrderedSame)
        return nil; // The literal "Player 1" would hash to a different offline ID.
    NSRange match = [name rangeOfString:@"[A-Za-z][A-Za-z0-9]*(?: [A-Za-z0-9]+)*"
                                options:NSRegularExpressionSearch | NSAnchoredSearch];
    return match.location == 0 && match.length == [name length] ? name : nil;
}

static BOOL reloaded_owns_updates(NSDictionary *library, NSString *entry)
{
    id slot = library[@"Halo3"];
    id install = [slot isKindOfClass:NSDictionary.class] ? slot[@"Install"] : nil;
    if (![install isKindOfClass:NSDictionary.class] || ![install[@"Entry"] isKindOfClass:NSString.class])
        return NO;
    return [entry.stringByResolvingSymlinksInPath isEqual:[install[@"Entry"] stringByResolvingSymlinksInPath]];
}
