// port/sdk/online (macOS host): the virtual keyboard's dialog (keyboard_ui_host.h) as an NSAlert with an NSTextField
// accessory view (NSSecureTextField for passwords). The game runs on a secondary thread while the main thread runs
// NSApplication, so the alert is shown with dispatch_sync on the main queue, from a detached thread of its own (so the
// caller returns at once and request->done follows from that thread, as on the other hosts).
// Links: Cocoa (AppKit, Foundation).
#include "keyboard_ui_host.h"
#include "../runtime/port_runtime.h"
#include "../runtime/port_window.h"

#import <Cocoa/Cocoa.h>

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned short utf16;

static NSString *kbd_string(const utf16 *text)
{
    NSUInteger n = 0;
    while (text[n] != 0)
        n++;
    return [NSString stringWithCharacters:(const unichar *)text length:n];
}

// Runs on the main thread. Returns 1 and fills request->text when accepted.
static int kbd_run_alert(keyboard_ui_host_request *request)
{
    @autoreleasepool {
        NSAlert *alert = [[NSAlert alloc] init];
        NSString *title = kbd_string(request->title);
        alert.messageText = title.length > 0 ? title : @"Enter text";
        alert.informativeText = kbd_string(request->description);
        [alert addButtonWithTitle:@"OK"];
        [alert addButtonWithTitle:@"Cancel"];
        NSTextField *field = request->password ? [[NSSecureTextField alloc] initWithFrame:NSMakeRect(0, 0, 320, 24)]
                                               : [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 320, 24)];
        field.stringValue = kbd_string(request->default_text);
        alert.accessoryView = field;
        alert.window.initialFirstResponder = field;
        [NSApp activateIgnoringOtherApps:YES];
        if (!request->highlight) {
            // Caret at the end instead of the whole text selected.
            dispatch_async(dispatch_get_main_queue(), ^{
                NSText *editor = [field currentEditor];
                if (editor != nil)
                    editor.selectedRange = NSMakeRange(editor.string.length, 0);
            });
        }
        if ([alert runModal] != NSAlertFirstButtonReturn)
            return 0;
        NSString *value = field.stringValue;
        unsigned max = request->max_length;
        if (max > KEYBOARD_UI_HOST_TEXT_MAX)
            max = KEYBOARD_UI_HOST_TEXT_MAX;
        NSUInteger length = value.length;
        if (length > max) {
            length = max;
            // Do not cut a surrogate pair in half.
            if (length > 0 && CFStringIsSurrogateHighCharacter([value characterAtIndex:length - 1]))
                length--;
        }
        [value getCharacters:(unichar *)request->text range:NSMakeRange(0, length)];
        request->text[length] = 0;
        return 1;
    }
}

static void *kbd_thread_main(void *argument)
{
    keyboard_ui_host_request *request = (keyboard_ui_host_request *)argument;
    __block int accepted = 0;
    dispatch_sync(dispatch_get_main_queue(), ^{
        accepted = kbd_run_alert(request);
    });
    if (request->done != 0)
        request->done(request, accepted);
    return 0;
}

PORT_MS_ABI int keyboard_ui_host_show(keyboard_ui_host_request *request)
{
    if (port_window_native_window() == 0)
        return 0; // no game window (HALO3_WINDOW=0): nobody would see the dialog
    if (NSApp == nil || [NSThread isMainThread])
        return 0; // no running application, or the caller is the thread that would block itself
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    const int started = pthread_create(&thread, &attributes, kbd_thread_main, request) == 0;
    pthread_attr_destroy(&attributes);
    if (!started) {
        port_write_error("keyboard ui: cannot start the dialog's thread\n");
        return 0;
    }
    return 1;
}

PORT_MS_ABI int keyboard_ui_host_scripted_text(char *utf8, unsigned int capacity)
{
    const char *text = getenv("HALO3_KBD_TEXT");
    if (text == 0 || capacity == 0)
        return 0;
    unsigned long n = 0;
    for (; text[n] != 0 && n + 1 < capacity; n++)
        utf8[n] = text[n];
    utf8[n] = 0;
    return 1;
}
