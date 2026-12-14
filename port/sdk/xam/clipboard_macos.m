// port/sdk/xam (macOS host): the host's clipboard (clipboard.h) through NSPasteboard's general pasteboard, UTF-8 text.
// Links: AppKit, Foundation.
#include "clipboard.h"

#import <AppKit/AppKit.h>

#include <string.h>

int port_clipboard_host_set(const char *text)
{
    if (text == 0)
        return 0;
    @autoreleasepool {
        NSString *string = [NSString stringWithUTF8String:text];
        if (string == nil)
            return 0;
        NSPasteboard *board = [NSPasteboard generalPasteboard];
        [board clearContents];
        return [board setString:string forType:NSPasteboardTypeString] ? 1 : 0;
    }
}

int port_clipboard_host_get(char *text, unsigned long capacity)
{
    if (text == 0 || capacity == 0)
        return 0;
    @autoreleasepool {
        NSString *string = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        if (string == nil)
            return 0;
        const char *utf8 = [string UTF8String];
        if (utf8 == 0 || utf8[0] == 0)
            return 0;
        unsigned long n = strlen(utf8);
        if (n > capacity - 1)
            n = capacity - 1;
        while (n > 0 && ((unsigned char)utf8[n] & 0xC0) == 0x80) // cut at a whole character
            n--;
        memcpy(text, utf8, n);
        text[n] = 0;
        return 1;
    }
}
