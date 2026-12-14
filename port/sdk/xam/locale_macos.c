// port/sdk/xam (macOS host): the user's language, from the system's preferred languages (CFLocaleCopyPreferredLanguages,
// first entry), whose values read `language[-Script][-REGION]` ("en-US", "zh-Hans-CN", "pt-BR"). The region is the
// entry's own when it has one, else the one of the user's regional settings (CFLocaleCopyCurrent).
// Links: CoreFoundation.
#include "xam_host.h"

#include <CoreFoundation/CoreFoundation.h>
#include <string.h>

static int port_lower(char c) { return c >= 'a' && c <= 'z'; }
static int port_upper(char c) { return c >= 'A' && c <= 'Z'; }

void port_host_language(char language[3], char region[3])
{
    language[0] = region[0] = 0;
    CFArrayRef languages = CFLocaleCopyPreferredLanguages();
    if (languages == 0)
        return;
    char value[64] = {0};
    if (CFArrayGetCount(languages) > 0) {
        CFStringRef first = (CFStringRef)CFArrayGetValueAtIndex(languages, 0);
        if (first == 0 || !CFStringGetCString(first, value, sizeof(value), kCFStringEncodingUTF8))
            value[0] = 0;
    }
    CFRelease(languages);
    if (!(port_lower(value[0]) && port_lower(value[1]) && (value[2] == 0 || value[2] == '-' || value[2] == '_')))
        return;
    language[0] = value[0];
    language[1] = value[1];
    language[2] = 0;
    // The last subtag of two capitals is the region.
    for (const char *p = value + 2; *p != 0; p++) {
        if ((*p == '-' || *p == '_') && port_upper(p[1]) && port_upper(p[2]) && (p[3] == 0 || p[3] == '-' || p[3] == '_')) {
            region[0] = p[1];
            region[1] = p[2];
            region[2] = 0;
        }
    }
    if (region[0] == 0) {
        CFLocaleRef locale = CFLocaleCopyCurrent();
        if (locale != 0) {
            CFStringRef code = (CFStringRef)CFLocaleGetValue(locale, kCFLocaleCountryCode);
            char country[8] = {0};
            if (code != 0 && CFStringGetCString(code, country, sizeof(country), kCFStringEncodingUTF8) &&
                port_upper(country[0]) && port_upper(country[1]) && country[2] == 0) {
                region[0] = country[0];
                region[1] = country[1];
                region[2] = 0;
            }
            CFRelease(locale);
        }
    }
}
