#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "shader_pack.h"
#include "xenos_spirv_abi.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#import "update.h"
#import "reloaded.h"

static NSString *environment(NSString *name)
{
    return NSProcessInfo.processInfo.environment[name];
}

static int show_error(NSString *detail)
{
    NSAlert *alert = [[NSAlert alloc] init];
    alert.alertStyle = NSAlertStyleCritical;
    alert.messageText = @"Halo 3 could not start";
    alert.informativeText = detail;
    [alert runModal];
    return 1;
}

static BOOL regular_file(NSString *path)
{
    BOOL is_directory = NO;
    return path.length > 0 && [NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&is_directory] &&
           !is_directory;
}

static BOOL disc_valid(NSString *path)
{
    return regular_file([path stringByAppendingPathComponent:@"default.xex"]) &&
           regular_file([path stringByAppendingPathComponent:@"maps/mainmenu.map"]);
}

static BOOL disc_image(NSString *path)
{
    return [path.pathExtension.lowercaseString isEqualToString:@"iso"] && regular_file(path);
}

static BOOL cached_image_valid(NSString *path)
{
    FILE *file = fopen(path.fileSystemRepresentation, "rb");
    if (file == NULL)
        return NO;
    unsigned char header[64];
    BOOL valid = fread(header, sizeof(header), 1, file) == 1 && header[0] == 'M' && header[1] == 'Z';
    fclose(file);
    return valid;
}

static BOOL cached_pack_valid(NSString *path)
{
    FILE *file = fopen(path.fileSystemRepresentation, "rb");
    if (file == NULL)
        return NO;
    struct s_shader_pack_file_header_v3_abi6 header;
    struct stat info;
    BOOL valid = fread(&header, sizeof(header), 1, file) == 1 && fstat(fileno(file), &info) == 0 &&
                 header.base.magic == SHADER_PACK_MAGIC && header.base.version == SHADER_PACK_VERSION_XENOS &&
                 header.base.abi_version == XE_ABI_VERSION_BINDLESS &&
                 header.base.header_size == sizeof(header) && header.base.file_size == info.st_size;
    fclose(file);
    return valid;
}

static BOOL choose_again(NSString *message, NSString *detail, NSString *log_path)
{
    NSAlert *alert = [[NSAlert alloc] init];
    alert.alertStyle = NSAlertStyleWarning;
    alert.messageText = message;
    alert.informativeText = detail;
    [alert addButtonWithTitle:@"Choose Again"];
    [alert addButtonWithTitle:@"Quit"];
    if (regular_file(log_path))
        [alert addButtonWithTitle:@"Show Setup Log"];
    NSModalResponse response;
    while ((response = [alert runModal]) == NSAlertThirdButtonReturn)
        [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:log_path]];
    return response == NSAlertFirstButtonReturn;
}

static NSString *choose_disc(void)
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = YES;
    panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"iso"]];
    panel.prompt = @"Use Disc";
    panel.message = @"Choose your retail Halo 3 ISO or the extracted folder containing default.xex and the maps folder.";
    while ([panel runModal] == NSModalResponseOK) {
        NSString *path = panel.URL.path;
        if (disc_valid(path) || disc_image(path))
            return path;
        if (!choose_again(@"Choose a Halo 3 disc",
                          @"Choose your retail Halo 3 ISO or an extracted folder containing default.xex and maps/mainmenu.map.",
                          nil))
            break;
    }
    return nil;
}

static NSString *choose_odst_disc(void)
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = YES;
    panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"iso"]];
    panel.prompt = @"Add Maps";
    panel.message = @"Choose your Halo 3: ODST Disc 2 ISO or its extracted folder.";
    return [panel runModal] == NSModalResponseOK ? panel.URL.path : nil;
}

static void add_map_stamps(NSMutableArray<NSString *> *stamps, NSString *root, NSString *destination, BOOL descend)
{
    NSFileManager *files = NSFileManager.defaultManager;
    for (NSString *name in [files contentsOfDirectoryAtPath:root error:nil]) {
        if ([name hasPrefix:@"."])
            continue;
        NSString *path = [root stringByAppendingPathComponent:name];
        BOOL directory = NO;
        if (![files fileExistsAtPath:path isDirectory:&directory])
            continue;
        if (directory && descend) {
            add_map_stamps(stamps, path, [destination stringByAppendingPathComponent:name], NO);
        } else if (!directory && [name.pathExtension isEqualToString:@"map"]) {
            NSDictionary *attributes = [files attributesOfItemAtPath:path error:nil];
            [stamps addObject:[NSString stringWithFormat:@"%@ %llu %.9f",
                               [destination stringByAppendingPathComponent:name], attributes.fileSize,
                               attributes.fileModificationDate.timeIntervalSince1970]];
        }
    }
}

static NSString *shader_preparation_stamp(NSString *disc, NSString *dlc, NSString *destination)
{
    NSMutableArray<NSString *> *stamps = [NSMutableArray array];
    add_map_stamps(stamps, dlc, destination, YES);
    [stamps sortUsingSelector:@selector(compare:)];
    NSString *tools = [NSBundle.mainBundle objectForInfoDictionaryKey:@"Halo3ShaderToolsID"];
    // Bump the recipe version when the arguments that affect the generated pack change.
    return [NSString stringWithFormat:@"2\n%@\n%@\n%@", tools, disc, [stamps componentsJoinedByString:@"\n"]];
}

static BOOL publish_directory(NSString *staged, NSString *destination)
{
    unsigned flags = [NSFileManager.defaultManager fileExistsAtPath:destination] ? RENAME_SWAP : 0;
    return renameatx_np(AT_FDCWD, staged.fileSystemRepresentation, AT_FDCWD, destination.fileSystemRepresentation, flags) == 0;
}

typedef NS_ENUM(NSInteger, SetupAction) {
    SetupActionClose = 1,
    SetupActionChooseDisc,
    SetupActionChooseODST,
    SetupActionClearODST,
    SetupActionCheckUpdates,
    SetupActionPlay,
};

@interface SetupWindow : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property (nonatomic, readonly) NSWindow *window;
@property (nonatomic, readonly) BOOL cancelled;
- (void)showDisc:(NSString *)disc odst:(NSString *)odst installed:(BOOL)installed ready:(BOOL)ready;
- (SetupAction)nextAction;
- (void)beginPreparation;
- (void)showProgress:(NSString *)message;
- (void)endPreparation;
@end

static NSTextField *setup_label(NSView *view, NSString *text, NSFont *font, NSRect frame)
{
    NSTextField *label = [NSTextField labelWithString:text];
    label.font = font;
    label.frame = frame;
    label.lineBreakMode = NSLineBreakByTruncatingMiddle;
    [view addSubview:label];
    return label;
}

static void setup_divider(NSView *view, CGFloat y)
{
    NSBox *divider = [[NSBox alloc] initWithFrame:NSMakeRect(24, y, 552, 1)];
    divider.boxType = NSBoxSeparator;
    [view addSubview:divider];
}

@implementation SetupWindow {
    NSTextField *_disc_status;
    NSTextField *_odst_status;
    NSTextField *_status;
    NSProgressIndicator *_progress;
    NSButton *_choose_disc;
    NSButton *_choose_odst;
    NSButton *_clear_odst;
    NSButton *_updates;
    NSButton *_close;
    NSButton *_play;
    SetupAction _action;
    BOOL _has_disc;
    BOOL _waiting_for_action;
    BOOL _preparing;
}

- (NSButton *)button:(NSString *)title action:(SetupAction)action frame:(NSRect)frame
{
    NSButton *button = [NSButton buttonWithTitle:title target:self action:@selector(press:)];
    button.frame = frame;
    button.tag = action;
    [_window.contentView addSubview:button];
    return button;
}

- (instancetype)init
{
    self = [super init];
    if (!self)
        return nil;

    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 600, 320)
                                         styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                           backing:NSBackingStoreBuffered defer:NO];
    _window.title = @"Halo 3";
    _window.delegate = self;
    NSApp.delegate = self;
    [_window center];

    NSView *view = _window.contentView;
    NSImageView *icon = [NSImageView imageViewWithImage:NSApp.applicationIconImage];
    icon.imageScaling = NSImageScaleProportionallyUpOrDown;
    icon.frame = NSMakeRect(22, 244, 62, 62);
    [view addSubview:icon];
    setup_label(view, @"Game Setup", [NSFont systemFontOfSize:24 weight:NSFontWeightSemibold],
                NSMakeRect(98, 270, 460, 30));
    NSString *version = [NSBundle.mainBundle objectForInfoDictionaryKey:@"Halo3ReleaseVersion"] ?:
                        [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
    NSTextField *version_label = setup_label(view, [NSString stringWithFormat:@"Version %@", version],
                                              [NSFont systemFontOfSize:13], NSMakeRect(99, 247, 460, 19));
    version_label.textColor = NSColor.secondaryLabelColor;

    NSFont *section = [NSFont systemFontOfSize:15 weight:NSFontWeightSemibold];
    NSFont *detail = [NSFont systemFontOfSize:13];
    setup_divider(view, 230);
    setup_label(view, @"Halo 3 Disc", section, NSMakeRect(24, 196, 340, 20));
    _disc_status = setup_label(view, @"", detail, NSMakeRect(24, 174, 340, 18));
    _disc_status.textColor = NSColor.secondaryLabelColor;
    _choose_disc = [self button:@"Choose Halo 3 Disc…" action:SetupActionChooseDisc
                          frame:NSMakeRect(387, 179, 189, 32)];

    setup_divider(view, 158);
    setup_label(view, @"ODST Disc 2", section, NSMakeRect(24, 124, 340, 20));
    _odst_status = setup_label(view, @"", detail, NSMakeRect(24, 102, 340, 18));
    _odst_status.textColor = NSColor.secondaryLabelColor;
    _choose_odst = [self button:@"Add ODST Disc 2…" action:SetupActionChooseODST
                          frame:NSMakeRect(387, 107, 189, 32)];
    _clear_odst = [self button:@"Clear" action:SetupActionClearODST frame:NSMakeRect(303, 107, 76, 32)];
    _clear_odst.accessibilityLabel = @"Clear ODST disc selection";

    setup_divider(view, 86);
    _progress = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(24, 57, 16, 16)];
    _progress.style = NSProgressIndicatorStyleSpinning;
    _progress.controlSize = NSControlSizeSmall;
    _progress.displayedWhenStopped = NO;
    [view addSubview:_progress];
    _status = setup_label(view, @"", detail, NSMakeRect(24, 55, 552, 20));
    _status.textColor = NSColor.secondaryLabelColor;
    _updates = [self button:@"Check for Updates…" action:SetupActionCheckUpdates
                      frame:NSMakeRect(24, 14, 165, 32)];
    _close = [self button:@"Close" action:SetupActionClose frame:NSMakeRect(335, 14, 86, 32)];
    _close.keyEquivalent = @"\e";
    _play = [self button:@"Play" action:SetupActionPlay frame:NSMakeRect(433, 14, 143, 32)];
    _window.defaultButtonCell = _play.cell;
    _window.initialFirstResponder = _choose_disc;
    return self;
}

- (void)showDisc:(NSString *)disc odst:(NSString *)odst installed:(BOOL)installed ready:(BOOL)ready
{
    _has_disc = disc != nil;
    _disc_status.stringValue = disc.lastPathComponent ?: @"Retail ISO or extracted disc folder required";
    _disc_status.toolTip = disc;
    _odst_status.stringValue = odst ? odst.lastPathComponent : (installed ? @"Maps installed" : @"Optional multiplayer maps");
    _odst_status.toolTip = odst;
    _odst_status.frame = NSMakeRect(24, 102, odst ? 269 : 340, 18);
    _clear_odst.hidden = odst == nil;
    _choose_disc.title = disc ? @"Change Halo 3 Disc…" : @"Choose Halo 3 Disc…";
    _choose_odst.title = (odst || installed) ? @"Change ODST Disc 2…" : @"Add ODST Disc 2…";
    _play.title = (ready || !disc) ? @"Play" : @"Set Up and Play";
    _status.stringValue = ready ? @"Ready to play" : (disc ? @"One-time setup required" : @"");
}

- (SetupAction)nextAction
{
    _waiting_for_action = YES;
    _choose_disc.enabled = _choose_odst.enabled = _updates.enabled = _close.enabled = YES;
    _clear_odst.enabled = !_clear_odst.hidden;
    _play.enabled = _has_disc;
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    _action = SetupActionClose;
    [NSApp run];
    _waiting_for_action = NO;
    _choose_disc.enabled = _choose_odst.enabled = _clear_odst.enabled = NO;
    _updates.enabled = _close.enabled = _play.enabled = NO;
    return _action;
}

- (void)finishAction:(SetupAction)action
{
    _action = action;
    [NSApp stop:nil];
    // Accessibility actions can arrive outside an event dispatch.
    [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
                                     modifierFlags:0 timestamp:0 windowNumber:_window.windowNumber
                                            context:nil subtype:0 data1:0 data2:0] atStart:YES];
}

- (BOOL)windowShouldClose:(NSWindow *)sender
{
    (void)sender;
    if (_waiting_for_action)
        [self finishAction:SetupActionClose];
    return NO;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender
{
    (void)sender;
    return _waiting_for_action ? NSTerminateNow : NSTerminateCancel;
}

- (void)press:(NSButton *)sender
{
    if (_waiting_for_action) {
        [self finishAction:sender.tag];
    } else if (_preparing && sender == _close) {
        _cancelled = YES;
        sender.enabled = NO;
        [self showProgress:@"Cancelling setup…"];
    }
}

- (void)beginPreparation
{
    _preparing = YES;
    _cancelled = NO;
    _choose_disc.enabled = _choose_odst.enabled = _clear_odst.enabled = _play.enabled = _updates.enabled = NO;
    _close.title = @"Cancel";
    _close.enabled = YES;
    _status.frame = NSMakeRect(48, 55, 528, 20);
    [_progress startAnimation:nil];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)showProgress:(NSString *)message
{
    _status.stringValue = message;
}

- (void)endPreparation
{
    _preparing = NO;
    [_progress stopAnimation:nil];
    _status.frame = NSMakeRect(24, 55, 552, 20);
    _close.title = @"Close";
    _close.enabled = NO;
}
@end

static BOOL run_tool(NSString *path, NSArray<NSString *> *arguments, NSFileHandle *log, SetupWindow *progress)
{
    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:path];
    task.arguments = arguments;
    task.standardOutput = progress ? log : NSFileHandle.fileHandleWithStandardOutput;
    task.standardError = progress ? log : NSFileHandle.fileHandleWithStandardError;
    NSError *error = nil;
    if (![task launchAndReturnError:&error]) {
        [log writeData:[[error.localizedDescription stringByAppendingString:@"\n"]
                        dataUsingEncoding:NSUTF8StringEncoding]];
        return NO;
    }
    while (task.running && !progress.cancelled)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    if (task.running) {
        [task terminate];
        [task waitUntilExit];
    }
    return !progress.cancelled && task.terminationStatus == 0;
}

// The shader tool reads the new maps and any other packages in the user's DLC folder.
static BOOL stage_dlc(NSString *root, NSString *staged, NSString *source, NSString *tool,
                      NSFileHandle *log, SetupWindow *setup)
{
    NSFileManager *files = NSFileManager.defaultManager;
    if (![files createDirectoryAtPath:staged withIntermediateDirectories:NO attributes:nil error:nil])
        return NO;
    for (NSString *name in [files contentsOfDirectoryAtPath:root error:nil]) {
        if ([name hasPrefix:@"."] || [name isEqualToString:@"odst_mythic"])
            continue;
        if (![files createSymbolicLinkAtPath:[staged stringByAppendingPathComponent:name]
                        withDestinationPath:[root stringByAppendingPathComponent:name] error:nil])
            return NO;
    }
    return run_tool(tool, @[source, [staged stringByAppendingPathComponent:@"odst_mythic"]], log, setup);
}

static NSString *prepare_assets(NSString *tools, NSString *source, NSString *data, NSString *pack,
                                NSString *selection, NSString *staging, NSString *dlc, NSString *odst,
                                NSString *stamp_path, SetupWindow *setup)
{
    NSFileManager *files = NSFileManager.defaultManager;
    if ([files fileExistsAtPath:staging] && ![files removeItemAtPath:staging error:nil])
        return nil;
    NSString *log_path = [data stringByAppendingPathComponent:@"setup.log"];
    if (![files createFileAtPath:log_path contents:nil attributes:nil])
        return nil;
    NSFileHandle *log = [NSFileHandle fileHandleForWritingAtPath:log_path];
    if (log == nil)
        return nil;
    if (![files createDirectoryAtPath:staging withIntermediateDirectories:NO attributes:nil error:nil])
        return nil;

    const BOOL importing = disc_image(source);
    [setup showProgress:importing ? @"Extracting your Halo 3 disc image…" : @"Preparing game data…"];

    NSString *disc = importing ? [staging stringByAppendingPathComponent:@"disc"] : source;
    BOOL ok = !importing || run_tool([tools stringByAppendingPathComponent:@"xiso"],
                                    @[@"extract", @"--progress", source, disc], log, setup);
    if (ok && !disc_valid(disc)) {
        [log writeData:[@"The disc is missing default.xex or maps/mainmenu.map.\n" dataUsingEncoding:NSUTF8StringEncoding]];
        ok = NO;
    }
    NSString *staged_dlc = [staging stringByAppendingPathComponent:@"dlc"];
    if (ok && odst) {
        [setup showProgress:@"Adding the ODST Disc 2 maps…"];
        ok = stage_dlc(dlc, staged_dlc, odst, [tools stringByAppendingPathComponent:@"extract-odst-dlc"], log, setup);
    }
    if (ok)
        [setup showProgress:pack ? @"Preparing game data and shaders…" : @"Preparing game data…"];
    NSString *image = [staging stringByAppendingPathComponent:@"default.pe"];
    NSString *shaders = [staging stringByAppendingPathComponent:@"shaders.pack"];
    NSString *jobs = setup ? [@(NSProcessInfo.processInfo.activeProcessorCount) stringValue] : @"1";
    ok = ok && run_tool([tools stringByAppendingPathComponent:@"xex2pe"],
                        @[[disc stringByAppendingPathComponent:@"default.xex"], image], log, setup);
    if (ok && pack) {
        NSString *game = [NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent
                          stringByAppendingPathComponent:@"halo3-game"];
        ok = run_tool([tools stringByAppendingPathComponent:@"shaderpack"],
                      @[@"--xenos", @"--xenos-abi", @(XE_ABI_VERSION_BINDLESS).stringValue, @"--rect-tess",
                        @"--all", @"--progress", @"--maps-dir", [disc stringByAppendingPathComponent:@"maps"],
                        @"--dlc-dir", odst ? staged_dlc : dlc,
                        @"--executable", image, @"--game", game, @"--out", shaders, @"-j", jobs], log, setup) &&
             [files createDirectoryAtPath:pack.stringByDeletingLastPathComponent
               withIntermediateDirectories:YES attributes:nil error:nil];
    }

    // With no SetupWindow the unified launcher owns the transaction. Read the
    // live DLC folder but only publish into its private preparation directory.
    NSString *output_dlc = setup ? dlc : [data stringByAppendingPathComponent:@"dlc"];
    NSString *prepared_stamp = ok && pack && odst && !setup
        ? shader_preparation_stamp(disc, staged_dlc, dlc) : nil;
    const BOOL publishing = ok;
    if (ok && importing) {
        NSString *managed = [data stringByAppendingPathComponent:@"Imported Disc"];
        ok = publish_directory(disc, managed);
        disc = managed;
    }
    if (ok && odst)
        ok = [files createDirectoryAtPath:output_dlc withIntermediateDirectories:YES attributes:nil error:nil] &&
             publish_directory([staged_dlc stringByAppendingPathComponent:@"odst_mythic"],
                               [output_dlc stringByAppendingPathComponent:@"odst_mythic"]);
    ok = ok && rename(image.fileSystemRepresentation,
                      [data stringByAppendingPathComponent:@"default.pe"].fileSystemRepresentation) == 0 &&
         (!pack || rename(shaders.fileSystemRepresentation, pack.fileSystemRepresentation) == 0) &&
         [disc writeToFile:selection atomically:YES encoding:NSUTF8StringEncoding error:nil];
    if (ok) {
        // Disc or DLC changes made with an override invalidate any previous managed pack.
        NSString *stamp = pack ? (prepared_stamp ?: shader_preparation_stamp(disc, dlc, dlc)) : @"";
        ok = [stamp writeToFile:stamp_path atomically:YES encoding:NSUTF8StringEncoding error:nil];
    }
    if (publishing && !ok)
        [log writeData:[@"Could not finish installing the prepared disc files.\n" dataUsingEncoding:NSUTF8StringEncoding]];
    [log closeFile];
    // An interrupted publish must invalidate the cached setup on the next launch.
    if (ok || !publishing)
        [files removeItemAtPath:staging error:nil];
    return ok ? disc : nil;
}

// Never start Cocoa, display a second setup window or launch the game from
// --prepare. The caller has already validated and, if needed, extracted the ISO.
static int prepare_only(void)
{
    NSString *disc = environment(@"HALO3_DISC");
    NSString *data = environment(@"HALO3_DATA");
    NSString *dlc = environment(@"HALO3_DLC");
    NSString *odst = environment(@"HALO3_ODST_DISC");
    NSFileManager *files = NSFileManager.defaultManager;
    NSArray *contents = [files contentsOfDirectoryAtPath:data ?: @"" error:nil];
    if (!disc.isAbsolutePath || !data.isAbsolutePath || !dlc.isAbsolutePath || !disc_valid(disc) ||
        !contents || contents.count || (odst && (!odst.isAbsolutePath || !disc_image(odst)))) {
        fprintf(stderr, "Choose a Halo 3 game disc and an empty setup folder.\n");
        return 78;
    }
    NSString *tools = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Tools"];
    NSString *pack = [data stringByAppendingPathComponent:@"shaders/halo3_shaders_macos.pack"];
    NSString *result = prepare_assets(tools, disc, data, pack, [data stringByAppendingPathComponent:@"disc-path"],
                                      [data stringByAppendingPathComponent:@".halo3-setup"], dlc, odst,
                                      [data stringByAppendingPathComponent:@"shader-preparation"], nil);
    if (!result || !cached_image_valid([data stringByAppendingPathComponent:@"default.pe"]) || !cached_pack_valid(pack)) {
        fprintf(stderr, "Unable to prepare Halo 3 game data and shaders. Check the selected disc and free space.\n");
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc >= 2 && !strcmp(argv[1], "--prepare"))
            return argc == 2 ? prepare_only() : 78;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
        NSFileManager *files = NSFileManager.defaultManager;
        NSString *support = [files URLsForDirectory:NSApplicationSupportDirectory
                                          inDomains:NSUserDomainMask].firstObject.path;
        NSString *installed = [support stringByAppendingPathComponent:@"Halo 3 macOS"];
        NSString *profile = [NSBundle.mainBundle objectForInfoDictionaryKey:@"Halo3PlaytestProfile"];
        NSString *default_data = profile.length
            ? [[support stringByAppendingPathComponent:@"Halo 3 PR Review"] stringByAppendingPathComponent:profile]
            : installed;
        NSString *data = environment(@"HALO3_DATA") ?: default_data;
        NSError *error = nil;
        if (![files createDirectoryAtPath:data withIntermediateDirectories:YES attributes:nil error:&error])
            return show_error(error.localizedDescription);
        NSArray<NSString *> *arguments = NSProcessInfo.processInfo.arguments;

        // Keep this descriptor open across exec so another launch cannot change the active profile or disc.
        NSString *lock_path = [data stringByAppendingPathComponent:@".halo3-app.lock"];
        int lock = open(lock_path.fileSystemRepresentation, O_CREAT | O_RDWR, 0600);
        if (lock < 0)
            return show_error([NSString stringWithUTF8String:strerror(errno)]);
        int locked = flock(lock, LOCK_EX | LOCK_NB);
        if (locked != 0 && [arguments containsObject:@"--wait-for-setup"]) {
            NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:12];
            while (locked != 0 && deadline.timeIntervalSinceNow > 0) {
                [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
                locked = flock(lock, LOCK_EX | LOCK_NB);
            }
        }
        if (locked != 0)
            return show_error(@"Halo 3 is already using this profile. Quit the other Halo 3 app and try again.");

        NSDictionary *library = reloaded_library(support, NSProcessInfo.processInfo.environment, profile);
        if (reloaded_owns_updates(library, NSBundle.mainBundle.executablePath))
            setenv("HALO3_MANAGED", "1", 1);
        NSString *selection = [data stringByAppendingPathComponent:@"disc-path"];
        NSString *saved = [NSString stringWithContentsOfFile:selection encoding:NSUTF8StringEncoding error:nil];
        NSString *disc = environment(@"HALO3_DISC") ?: saved;
        NSString *external_pack = environment(@"HALO3_SHADER_PACK");
        if (external_pack.length == 0)
            external_pack = nil;
        if (external_pack && !regular_file(external_pack))
            return show_error([NSString stringWithFormat:@"The shader pack could not be found at %@.", external_pack]);
        NSString *managed_pack = [data stringByAppendingPathComponent:@"shaders/halo3_shaders_macos.pack"];
        // Local playtests prepare a distinct pack from each architecture's game binary.
        if (!external_pack && profile.length && cached_pack_valid(managed_pack))
            external_pack = managed_pack;
        NSString *tools = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Tools"];
        NSString *staging = [data stringByAppendingPathComponent:@".halo3-setup"];
        NSString *dlc = environment(@"HALO3_DLC") ?: [data stringByAppendingPathComponent:@"dlc"];
        NSString *odst = environment(@"HALO3_ODST_DISC");
        NSString *stamp_path = [data stringByAppendingPathComponent:@"shader-preparation"];
        BOOL interactive = (NSEvent.modifierFlags & NSEventModifierFlagOption) != 0 ||
                           [arguments containsObject:@"--game-setup"];
        BOOL reselect = [arguments containsObject:@"--setup"];
        if ((!profile.length || [arguments containsObject:@"--check-updates"]) &&
            halo3_check_for_update(NSBundle.mainBundle, data, lock, [arguments containsObject:@"--check-updates"]))
            return 0;
        if (reselect) {
            [NSApp activateIgnoringOtherApps:YES];
            disc = choose_disc();
            if (!disc)
                return 0;
        }
        if ([arguments containsObject:@"--add-dlc"] && !odst) {
            [NSApp activateIgnoringOtherApps:YES];
            odst = choose_odst_disc();
            if (!odst)
                return 0;
        }
        SetupWindow *setup = nil;
        while (YES) {
            BOOL extracted = disc_valid(disc);
            BOOL usable = extracted || disc_image(disc);
            NSString *cached_stamp = [NSString stringWithContentsOfFile:stamp_path encoding:NSUTF8StringEncoding error:nil];
            BOOL ready = !reselect && !odst && extracted && [saved isEqualToString:disc] &&
                         ![files fileExistsAtPath:staging] &&
                         cached_image_valid([data stringByAppendingPathComponent:@"default.pe"]) &&
                         (external_pack || (cached_pack_valid(managed_pack) &&
                          [cached_stamp isEqualToString:shader_preparation_stamp(disc, dlc, dlc)]));
            interactive = interactive || !usable;
            if (!interactive && ready)
                break;
            if (!setup)
                setup = [[SetupWindow alloc] init];
            BOOL installed = regular_file([dlc stringByAppendingPathComponent:@"odst_mythic/docks.map"]);
            [setup showDisc:usable ? disc : nil odst:odst installed:installed ready:ready];
            if (interactive) {
                switch ([setup nextAction]) {
                    case SetupActionChooseDisc: {
                        NSString *chosen = choose_disc();
                        if (chosen) {
                            disc = chosen;
                            reselect = YES;
                        }
                        continue;
                    }
                    case SetupActionChooseODST: {
                        NSString *chosen = choose_odst_disc();
                        if (chosen)
                            odst = chosen;
                        continue;
                    }
                    case SetupActionClearODST:
                        odst = nil;
                        continue;
                    case SetupActionCheckUpdates:
                        [setup showProgress:@"Checking for updates…"];
                        if (halo3_check_for_update(NSBundle.mainBundle, data, lock, YES))
                            return 0;
                        continue;
                    case SetupActionPlay:
                        break;
                    default:
                        return 0;
                }
                if (ready)
                    break;
            }
            [setup beginPreparation];
            NSString *prepared = prepare_assets(tools, disc, data, external_pack ? nil : managed_pack,
                                                selection, staging, dlc, odst, stamp_path, setup);
            [setup endPreparation];
            if (prepared) {
                disc = prepared;
                break;
            }
            if (setup.cancelled) {
                if (!interactive)
                    return 0;
            } else {
                if (!choose_again(@"Halo 3 could not prepare your selected discs",
                                  @"Check your Halo 3 and ODST Disc 2 selections, or open the setup log for details.",
                                  [data stringByAppendingPathComponent:@"setup.log"]))
                    return 1;
                interactive = YES;
            }
        }
        [setup.window orderOut:nil];

        NSString *config = environment(@"HALO3_CONFIG") ?: [data stringByAppendingPathComponent:@"halo3.ini"];
        if (environment(@"HALO3_CONFIG") == nil && ![files fileExistsAtPath:config]) {
            NSString *defaults = @"[display]\nresolution = native\nfps_cap = 30\n"
                                  @"draw_distance = 1\nanisotropy = 0\nshadow_resolution = 512\n";
            if (![defaults writeToFile:config atomically:YES encoding:NSUTF8StringEncoding error:&error])
                return show_error(error.localizedDescription);
        }

        NSString *player = reloaded_name(library);
        if (player && setenv("HALO3_PROFILE_NAME", player.UTF8String, 1) != 0)
            return show_error(@"Could not select your profile. Open Halo Reloaded and try again.");
        setenv("HALO3_DISC", disc.fileSystemRepresentation, 1);
        setenv("HALO3_DATA", data.fileSystemRepresentation, 1);
        setenv("HALO3_SHADER_PACK", (external_pack ?: managed_pack).fileSystemRepresentation, 1);
        setenv("HALO3_CONFIG", config.fileSystemRepresentation, 1);
        NSString *release = [NSBundle.mainBundle objectForInfoDictionaryKey:@"Halo3ReleaseVersion"];
        if (release.length)
            setenv("HALO3_RELEASE_VERSION", release.UTF8String, 1);
        if (profile.length && ![files fileExistsAtPath:dlc]) {
            NSString *shared_dlc = [installed stringByAppendingPathComponent:@"dlc"];
            if ([files fileExistsAtPath:shared_dlc])
                setenv("HALO3_DLC", shared_dlc.fileSystemRepresentation, 0);
        }
        setenv("HALO3_MAC_APP", "1", 1);
        setenv("MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS", "1", 0);
        NSString *bin_dir = NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent;
        NSString *game = [bin_dir stringByAppendingPathComponent:@"halo3-game"];
        NSString *log_path = [data stringByAppendingPathComponent:@"halo3.log"];
        int log = open(log_path.fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
        if (log < 0 || dup2(log, STDOUT_FILENO) < 0 || dup2(log, STDERR_FILENO) < 0) {
            int error_number = errno;
            if (log > STDERR_FILENO)
                close(log);
            return show_error([NSString stringWithFormat:@"Could not write %@ (%s).", log_path,
                                                         strerror(error_number)]);
        }
        if (log > STDERR_FILENO)
            close(log);
        argv[0] = (char *)game.fileSystemRepresentation;
        execv(argv[0], argv);
        return show_error([NSString stringWithUTF8String:strerror(errno)]);
    }
}
