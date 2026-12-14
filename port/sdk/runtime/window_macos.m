// port/sdk/runtime (macOS host): the game window through Cocoa, with a CAMetalLayer for MoltenVK's
// VK_EXT_metal_surface. Interface: port_window.h.
//
// The game's code runs on a secondary thread; the process main thread runs the Cocoa event loop
// (port_macos_main_loop, called from main()). port_window_open / port_window_close hop to the main thread with
// dispatch_sync; the window modes and the pointer capture are applied there too (dispatch_async from the pump). The
// event handlers run on the main thread and feed port_input.h / the in-game guide under g_window_lock, as the Linux
// backend does from its pump.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

#include "port_window.h"
#include "port_config.h"
#include "port_runtime.h"
#include "../input/port_input.h"
#include "../xam/guide_host.h"
#include "../xam/guide_ingame.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// Serialize event dispatch and input sampling across the main, game and render threads.
// Recursive: port_window_poll_input (called with the lock held by keyboard_mouse.c) takes it again.
static pthread_mutex_t g_window_lock;
__attribute__((constructor(102))) static void window_lock_init(void)
{
    pthread_mutexattr_t attributes;
    pthread_mutexattr_init(&attributes);
    pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_window_lock, &attributes);
    pthread_mutexattr_destroy(&attributes);
}

void port_window_input_lock(void) { pthread_mutex_lock(&g_window_lock); }
void port_window_input_unlock(void) { pthread_mutex_unlock(&g_window_lock); }

#define X_SHIFT_MASK 0x1u
#define X_CONTROL_MASK 0x4u

// Device-dependent modifier bits (IOLLEvent.h NX_DEVICE*KEYMASK), left / right of each pair.
#define DEV_LSHIFT 0x00000002u
#define DEV_RSHIFT 0x00000004u
#define DEV_LCTRL 0x00000001u
#define DEV_RCTRL 0x00002000u
#define DEV_LALT 0x00000020u
#define DEV_RALT 0x00000040u

static struct {
    NSWindow *window;
    NSView *view;
    CAMetalLayer *layer;
    id delegate;
    id display_activity;
    IOPMAssertionID assertion;
    int assertion_held;
    unsigned int width, height; // client size in pixels (published)
    unsigned long extent_revision;
    int open;
    int focused;
    int close_requested;
    int guide;
    int mode;                    // the window mode applied (main thread)
    unsigned long mode_revision; // port_config_revision when it was asked for
    int grabbed;                 // the pointer is captured (main thread)
    int cursor_hidden;           // [NSCursor hide] balance
    int pointer_x, pointer_y, pointer_known;
    double wheel_residual;
    double motion_frac_x, motion_frac_y;
    unsigned char keys_down[32], keys_held_over[32]; // a bit per virtual key code
    unsigned int modifiers;                          // device-dependent modifier bits seen last
    NSRect windowed_frame;                           // the framed window's frame, kept while it is borderless
    int windowed_frame_valid;
} g_w;

static int key_bit(const unsigned char *bits, unsigned int key) { return (bits[(key & 0xff) >> 3] >> (key & 7)) & 1; }
static void key_bit_set(unsigned char *bits, unsigned int key, int on)
{
    const unsigned char mask = (unsigned char)(1u << (key & 7));
    unsigned char *byte = &bits[(key & 0xff) >> 3];
    *byte = (unsigned char)(on ? *byte | mask : *byte & ~mask);
}

// =====================================================================================================================
// Keys
// =====================================================================================================================

// A kVK_* virtual key code (HIToolbox/Events.h; ANSI layout positions) to the port's key.
static enum e_port_key key_of_vk(unsigned int vk)
{
    switch (vk) {
    case 0: return k_port_key_a;
    case 11: return k_port_key_b;
    case 8: return k_port_key_c;
    case 2: return k_port_key_d;
    case 14: return k_port_key_e;
    case 3: return k_port_key_f;
    case 5: return k_port_key_g;
    case 4: return k_port_key_h;
    case 34: return k_port_key_i;
    case 38: return k_port_key_j;
    case 40: return k_port_key_k;
    case 37: return k_port_key_l;
    case 46: return k_port_key_m;
    case 45: return k_port_key_n;
    case 31: return k_port_key_o;
    case 35: return k_port_key_p;
    case 12: return k_port_key_q;
    case 15: return k_port_key_r;
    case 1: return k_port_key_s;
    case 17: return k_port_key_t;
    case 32: return k_port_key_u;
    case 9: return k_port_key_v;
    case 13: return k_port_key_w;
    case 7: return k_port_key_x;
    case 16: return k_port_key_y;
    case 6: return k_port_key_z;
    case 29: return k_port_key_0;
    case 18: return k_port_key_1;
    case 19: return k_port_key_2;
    case 20: return k_port_key_3;
    case 21: return k_port_key_4;
    case 23: return k_port_key_5;
    case 22: return k_port_key_6;
    case 26: return k_port_key_7;
    case 28: return k_port_key_8;
    case 25: return k_port_key_9;
    case 122: return k_port_key_f1;
    case 120: return k_port_key_f2;
    case 99: return k_port_key_f3;
    case 118: return k_port_key_f4;
    case 96: return k_port_key_f5;
    case 97: return k_port_key_f6;
    case 98: return k_port_key_f7;
    case 100: return k_port_key_f8;
    case 101: return k_port_key_f9;
    case 109: return k_port_key_f10;
    case 103: return k_port_key_f11;
    case 111: return k_port_key_f12;
    case 53: return k_port_key_escape;
    case 48: return k_port_key_tab;
    case 49: return k_port_key_space;
    case 36: case 76: return k_port_key_return; // Return, keypad Enter
    case 51: return k_port_key_backspace;
    case 126: return k_port_key_up;
    case 125: return k_port_key_down;
    case 123: return k_port_key_left;
    case 124: return k_port_key_right;
    case 56: return k_port_key_lshift;
    case 60: return k_port_key_rshift;
    case 59: return k_port_key_lctrl;
    case 62: return k_port_key_rctrl;
    case 58: return k_port_key_lalt;
    case 61: return k_port_key_ralt;
    case 57: return k_port_key_capslock;
    case 115: return k_port_key_home; // the Guide button
    case 119: return k_port_key_end;
    case 114: return k_port_key_insert; // Help
    case 117: return k_port_key_delete; // forward delete
    case 116: return k_port_key_pageup;
    case 121: return k_port_key_pagedown;
    case 50: return k_port_key_grave;
    case 27: return k_port_key_minus;
    case 24: return k_port_key_equals;
    case 33: return k_port_key_lbracket;
    case 30: return k_port_key_rbracket;
    case 42: return k_port_key_backslash;
    case 41: return k_port_key_semicolon;
    case 39: return k_port_key_apostrophe;
    case 43: return k_port_key_comma;
    case 47: return k_port_key_period;
    case 44: return k_port_key_slash;
    default: return k_port_key_none;
    }
}

int port_window_key_code(__UINTPTR_TYPE__ host_key, __INTPTR_TYPE__ host_flags)
{
    (void)host_flags;
    return key_of_vk((unsigned int)host_key);
}

// The X11 keysym guide_host_x11_key (xam/guide_macos.c) expects for the keys the guide uses; 0 for the rest (their
// typed text decides).
static unsigned long guide_keysym_of_vk(unsigned int vk)
{
    switch (vk) {
    case 126: return 0xff52; // Up
    case 125: return 0xff54;
    case 123: return 0xff51;
    case 124: return 0xff53;
    case 116: return 0xff55; // Page Up
    case 121: return 0xff56;
    case 36: case 76: return 0xff0d;
    case 53: return 0xff1b;
    case 51: return 0xff08;
    case 48: return 0xff09;
    case 115: return 0xff50; // Home
    case 114: return 0xff63; // Help as Insert
    case 50: return 0x0060;
    case 9: return 0x0076; // v
    default: return 0;
    }
}

// =====================================================================================================================
// Sizes, modes and the pointer (main thread)
// =====================================================================================================================

static int g_desired_grab(void)
{
    return g_w.open && g_w.focused && !g_w.guide && port_input_mouse_capture();
}

static void apply_grab(void)
{
    const int want = g_desired_grab();
    if (want == g_w.grabbed)
        return;
    if (want) {
        // keep the pointer where the window is: centre it, then detach it from the mouse
        NSWindow *window = g_w.window;
        const NSRect content = [window contentRectForFrameRect:[window frame]];
        NSScreen *primary = [[NSScreen screens] firstObject];
        const CGFloat primary_height = primary != nil ? [primary frame].size.height : 0.0;
        CGWarpMouseCursorPosition(CGPointMake(NSMidX(content), primary_height - NSMidY(content)));
        CGAssociateMouseAndMouseCursorPosition(false);
        if (!g_w.cursor_hidden) {
            [NSCursor hide];
            g_w.cursor_hidden = 1;
        }
    } else {
        CGAssociateMouseAndMouseCursorPosition(true);
        if (g_w.cursor_hidden) {
            [NSCursor unhide];
            g_w.cursor_hidden = 0;
        }
    }
    g_w.grabbed = want;
    g_w.pointer_known = 0;
    g_w.motion_frac_x = g_w.motion_frac_y = 0.0;
}

// The client size in pixels changed (or may have): publish it and size the layer's drawable. Main thread.
static void update_extent(void)
{
    if (!g_w.open || g_w.view == nil)
        return;
    NSView *view = g_w.view;
    const NSSize points = [view bounds].size;
    const CGFloat scale = [g_w.window backingScaleFactor];
    const unsigned int width = (unsigned int)(points.width * scale + 0.5), height = (unsigned int)(points.height * scale + 0.5);
    if (width == 0 || height == 0)
        return;
    g_w.layer.contentsScale = scale;
    if (width == __atomic_load_n(&g_w.width, __ATOMIC_ACQUIRE) &&
        height == __atomic_load_n(&g_w.height, __ATOMIC_ACQUIRE))
        return;
    g_w.layer.drawableSize = CGSizeMake((CGFloat)width, (CGFloat)height);
    __atomic_store_n(&g_w.width, width, __ATOMIC_RELEASE);
    __atomic_store_n(&g_w.height, height, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_w.extent_revision, 1ul, __ATOMIC_RELEASE);
}

static NSScreen *window_screen(void)
{
    NSScreen *screen = [g_w.window screen];
    return screen != nil ? screen : [NSScreen mainScreen];
}

// Puts the window in `mode` (windowed, borderless: the screen's work area, fullscreen: the whole screen with the menu
// bar and Dock hidden). Main thread.
static void window_mode_apply(int mode, int initial)
{
    NSWindow *window = g_w.window;
    if (window == nil)
        return;
    if (g_w.mode == PORT_WINDOW_MODE_WINDOWED && mode != PORT_WINDOW_MODE_WINDOWED) {
        g_w.windowed_frame = [window frame];
        g_w.windowed_frame_valid = 1;
    }
    if (mode == PORT_WINDOW_MODE_WINDOWED) {
        [NSApp setPresentationOptions:NSApplicationPresentationDefault];
        [window setStyleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
                             NSWindowStyleMaskResizable];
        [window setLevel:NSNormalWindowLevel];
        if (g_w.windowed_frame_valid && !initial)
            [window setFrame:g_w.windowed_frame display:YES];
    } else {
        NSScreen *screen = window_screen();
        const int full = mode == PORT_WINDOW_MODE_FULLSCREEN;
        [window setStyleMask:NSWindowStyleMaskBorderless];
        [NSApp setPresentationOptions:full ? (NSApplicationPresentationHideDock | NSApplicationPresentationHideMenuBar)
                                           : NSApplicationPresentationDefault];
        [window setLevel:full ? NSMainMenuWindowLevel + 1 : NSNormalWindowLevel];
        [window setFrame:full ? [screen frame] : [screen visibleFrame] display:YES];
    }
    [window makeFirstResponder:g_w.view];
    g_w.mode = mode;
    update_extent();
    __atomic_add_fetch(&g_w.extent_revision, 1ul, __ATOMIC_RELEASE);
}

// =====================================================================================================================
// Input (main thread; the window lock is taken by the callers)
// =====================================================================================================================

// The in-game guide (guide_ingame.h) opened or closed: while it shows, the game's keys and buttons are all up and the
// pointer is released.
static void guide_follow_locked(void)
{
    const int guide = guide_ingame_input();
    if (guide == g_w.guide)
        return;
    g_w.guide = guide;
    if (!guide)
        memcpy(g_w.keys_held_over, g_w.keys_down, sizeof(g_w.keys_held_over));
    port_input_release_all();
    g_w.pointer_known = 0;
}

static void release_everything_locked(void)
{
    g_w.pointer_known = 0;
    g_w.wheel_residual = 0.0;
    g_w.motion_frac_x = g_w.motion_frac_y = 0.0;
    port_input_release_all();
    memset(g_w.keys_down, 0, sizeof(g_w.keys_down));
    memset(g_w.keys_held_over, 0, sizeof(g_w.keys_held_over));
    guide_keys_released();
}

static void guide_key_event_locked(NSEvent *event, unsigned int vk, int action)
{
    char typed[8] = { 0 };
    int count = 0;
    NSString *characters = [event type] == NSEventTypeFlagsChanged ? nil : [event characters];
    if (characters != nil) {
        const char *text = [characters UTF8String];
        if (text != 0 && strlen(text) < sizeof(typed)) {
            strcpy(typed, text);
            count = (int)strlen(typed);
        }
    }
    const NSEventModifierFlags flags = [event modifierFlags];
    unsigned int state = 0;
    if (flags & NSEventModifierFlagShift)
        state |= X_SHIFT_MASK;
    if (flags & (NSEventModifierFlagControl | NSEventModifierFlagCommand)) // (Cmd+V pastes too)
        state |= X_CONTROL_MASK;
    unsigned long character = 0;
    const int key = guide_host_x11_key(guide_keysym_of_vk(vk), state, typed, count, &character);
    if (key >= 0)
        guide_ingame_key_action(key, character, action);
}

static void handle_key_locked(NSEvent *event, unsigned int vk, int press, int auto_repeat)
{
    guide_follow_locked();
    const int repeat = press && (auto_repeat || key_bit(g_w.keys_down, vk));
    key_bit_set(g_w.keys_down, vk, press);
    if (!press)
        key_bit_set(g_w.keys_held_over, vk, 0);
    const enum e_port_key key = key_of_vk(vk);
    if (g_w.guide)
        guide_key_event_locked(event, vk, !press ? GUIDE_KEY_RELEASED : repeat ? GUIDE_KEY_REPEATED : GUIDE_KEY_PRESSED);
    if (!g_w.guide || !press) {
        if (press && key_bit(g_w.keys_held_over, vk))
            return; // held since the guide closed: not the game's until let go
        if (key != k_port_key_none)
            port_input_key(key, press);
    }
}

// Modifier keys: the device-dependent bits say which side changed.
static void handle_modifiers_locked(NSEvent *event)
{
    const unsigned int vk = (unsigned int)[event keyCode];
    const NSEventModifierFlags flags = [event modifierFlags];
    unsigned int device_bit = 0;
    switch (vk) {
    case 56: device_bit = DEV_LSHIFT; break;
    case 60: device_bit = DEV_RSHIFT; break;
    case 59: device_bit = DEV_LCTRL; break;
    case 62: device_bit = DEV_RCTRL; break;
    case 58: device_bit = DEV_LALT; break;
    case 61: device_bit = DEV_RALT; break;
    case 57: { // Caps Lock reports its toggle: a press and a release
        guide_follow_locked();
        handle_key_locked(event, vk, 1, 0);
        handle_key_locked(event, vk, 0, 0);
        return;
    }
    case 54: case 55: // Command: the system's; nothing it was held over stays down
        if (flags & NSEventModifierFlagCommand)
            release_everything_locked();
        return;
    default:
        return;
    }
    const int press = ((unsigned int)flags & device_bit) != 0;
    handle_key_locked(event, vk, press, 0);
}

static NSPoint pixel_position(NSEvent *event)
{
    NSView *view = g_w.view;
    const NSPoint point = [view convertPoint:[event locationInWindow] fromView:nil];
    const CGFloat scale = [g_w.window backingScaleFactor];
    return NSMakePoint(point.x * scale, point.y * scale); // (the view is flipped: the origin is the top left)
}

static void pointer_position_locked(NSEvent *event, int *x, int *y)
{
    const NSPoint p = pixel_position(event);
    *x = (int)p.x;
    *y = (int)p.y;
    port_input_mouse_position(*x, *y, (int)g_w.width, (int)g_w.height);
}

static void handle_button_locked(NSEvent *event, enum e_port_mouse_button button, int guide_button, int press)
{
    guide_follow_locked();
    int x, y;
    pointer_position_locked(event, &x, &y);
    if (press && g_w.guide) {
        if (guide_button != 0)
            guide_ingame_pointer(GUIDE_POINTER_PRESS, guide_button, x, y, (int)g_w.width, (int)g_w.height);
        return;
    }
    port_input_mouse_button(button, press);
}

static void handle_motion_locked(NSEvent *event)
{
    guide_follow_locked();
    int x, y;
    pointer_position_locked(event, &x, &y);
    if (g_w.guide) { // the pointer is the guide's: no look
        guide_ingame_pointer(GUIDE_POINTER_MOVE, 0, x, y, (int)g_w.width, (int)g_w.height);
        return;
    }
    const CGFloat scale = [g_w.window backingScaleFactor];
    const double dx = [event deltaX], dy = [event deltaY];
    if (g_w.grabbed && port_input_mouse_raw()) {
        if (dx != 0.0 || dy != 0.0)
            port_input_mouse_raw_motion(dx, dy);
        return;
    }
    if (g_w.grabbed || g_w.pointer_known) {
        // pixel deltas, with the fraction kept for the next
        g_w.motion_frac_x += dx * scale;
        g_w.motion_frac_y += dy * scale;
        const int ix = (int)g_w.motion_frac_x, iy = (int)g_w.motion_frac_y;
        g_w.motion_frac_x -= ix;
        g_w.motion_frac_y -= iy;
        if (ix != 0 || iy != 0)
            port_input_mouse_motion(ix, iy);
    }
    g_w.pointer_known = 1;
    g_w.pointer_x = x;
    g_w.pointer_y = y;
}

static void handle_scroll_locked(NSEvent *event)
{
    guide_follow_locked();
    int x, y;
    pointer_position_locked(event, &x, &y);
    double delta = [event scrollingDeltaY];
    if ([event isDirectionInvertedFromDevice])
        delta = -delta; // a wheel rolled away is up whatever the "natural scrolling" setting says
    g_w.wheel_residual += [event hasPreciseScrollingDeltas] ? delta / 12.0 : delta;
    const int notches = (int)g_w.wheel_residual;
    g_w.wheel_residual -= notches;
    if (notches == 0)
        return;
    if (!g_w.guide) {
        port_input_mouse_wheel(notches);
        return;
    }
    const int up = notches > 0;
    for (int i = 0; i < (up ? notches : -notches); i++)
        guide_ingame_pointer(GUIDE_POINTER_WHEEL, up ? -1 : 1, x, y, (int)g_w.width, (int)g_w.height);
}

// =====================================================================================================================
// Cocoa classes
// =====================================================================================================================

@interface H3Window : NSWindow
@end
@implementation H3Window
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

@interface H3View : NSView
@end
@implementation H3View
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)isFlipped { return YES; }
- (BOOL)wantsUpdateLayer { return YES; }
- (BOOL)isOpaque { return YES; }
- (CALayer *)makeBackingLayer
{
    CAMetalLayer *layer = [CAMetalLayer layer];
    layer.opaque = YES;
    return layer;
}
- (void)viewDidChangeBackingProperties
{
    [super viewDidChangeBackingProperties];
    update_extent();
}
- (void)setFrameSize:(NSSize)size
{
    [super setFrameSize:size];
    update_extent();
}
- (void)updateTrackingAreas
{
    [super updateTrackingAreas];
    for (NSTrackingArea *area in [self trackingAreas])
        [self removeTrackingArea:area];
    [self addTrackingArea:[[NSTrackingArea alloc]
                              initWithRect:NSZeroRect
                                   options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                                     owner:self
                                  userInfo:nil]];
}

- (void)keyDown:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_key_locked(event, (unsigned int)[event keyCode], 1, [event isARepeat] ? 1 : 0);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)keyUp:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_key_locked(event, (unsigned int)[event keyCode], 0, 0);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)flagsChanged:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_modifiers_locked(event);
    pthread_mutex_unlock(&g_window_lock);
}
- (BOOL)performKeyEquivalent:(NSEvent *)event
{
    // Command shortcuts (Cmd+Q, Cmd+M) stay the system's; the rest of the keys are the game's
    return [super performKeyEquivalent:event];
}

- (void)mouseDown:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_button_locked(event, k_port_mouse_left, 1, 1);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)mouseUp:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_button_locked(event, k_port_mouse_left, 1, 0);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)rightMouseDown:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_button_locked(event, k_port_mouse_right, 3, 1);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)rightMouseUp:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_button_locked(event, k_port_mouse_right, 3, 0);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)otherMouseDown:(NSEvent *)event
{
    const NSInteger number = [event buttonNumber]; // 2 middle, 3 and 4 the side buttons
    pthread_mutex_lock(&g_window_lock);
    handle_button_locked(event, number == 2 ? k_port_mouse_middle : number == 3 ? k_port_mouse_4 : k_port_mouse_5,
                         number == 2 ? 2 : 0, 1);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)otherMouseUp:(NSEvent *)event
{
    const NSInteger number = [event buttonNumber];
    pthread_mutex_lock(&g_window_lock);
    handle_button_locked(event, number == 2 ? k_port_mouse_middle : number == 3 ? k_port_mouse_4 : k_port_mouse_5,
                         number == 2 ? 2 : 0, 0);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)mouseMoved:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_motion_locked(event);
    pthread_mutex_unlock(&g_window_lock);
}
- (void)mouseDragged:(NSEvent *)event { [self mouseMoved:event]; }
- (void)rightMouseDragged:(NSEvent *)event { [self mouseMoved:event]; }
- (void)otherMouseDragged:(NSEvent *)event { [self mouseMoved:event]; }
- (void)scrollWheel:(NSEvent *)event
{
    pthread_mutex_lock(&g_window_lock);
    handle_scroll_locked(event);
    pthread_mutex_unlock(&g_window_lock);
}
@end

// Precise timers and a lit display are useful while the game is visible.
// Cocoa calls this on the main thread as the window appears or is covered.
static void update_display_activity(void)
{
    const BOOL visible = g_w.open && !g_w.window.isMiniaturized &&
                         (g_w.window.occlusionState & NSWindowOcclusionStateVisible) != 0;
    if (visible) {
        if (g_w.display_activity == nil)
            g_w.display_activity = [[NSProcessInfo processInfo]
                beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical
                                  reason:@"Pacing the visible Halo 3 game window"];
        if (!g_w.assertion_held &&
            IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
                                        CFSTR("Halo 3 is visible"), &g_w.assertion) == kIOReturnSuccess)
            g_w.assertion_held = 1;
        return;
    }
    if (g_w.display_activity != nil) {
        [[NSProcessInfo processInfo] endActivity:g_w.display_activity];
        g_w.display_activity = nil;
    }
    if (g_w.assertion_held) {
        IOPMAssertionRelease(g_w.assertion);
        g_w.assertion_held = 0;
    }
}

@interface H3WindowDelegate : NSObject <NSWindowDelegate>
@end
@implementation H3WindowDelegate
- (BOOL)windowShouldClose:(NSWindow *)sender
{
    (void)sender;
    __atomic_store_n(&g_w.close_requested, 1, __ATOMIC_RELEASE);
    return NO; // the game closes it (port_window_close)
}
- (void)windowDidBecomeKey:(NSNotification *)notification
{
    (void)notification;
    pthread_mutex_lock(&g_window_lock);
    __atomic_store_n(&g_w.focused, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_window_lock);
    apply_grab();
}
- (void)windowDidResignKey:(NSNotification *)notification
{
    (void)notification;
    pthread_mutex_lock(&g_window_lock);
    __atomic_store_n(&g_w.focused, 0, __ATOMIC_RELEASE);
    release_everything_locked();
    pthread_mutex_unlock(&g_window_lock);
    apply_grab();
}
- (void)windowDidResize:(NSNotification *)notification
{
    (void)notification;
    update_extent();
}
- (void)windowDidChangeBackingProperties:(NSNotification *)notification
{
    (void)notification;
    update_extent();
}
- (void)windowDidChangeScreen:(NSNotification *)notification
{
    (void)notification;
    update_extent();
}
- (void)windowDidChangeOcclusionState:(NSNotification *)notification
{
    (void)notification;
    update_display_activity();
}
@end

@interface H3AppDelegate : NSObject <NSApplicationDelegate>
@end
@implementation H3AppDelegate
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender
{
    (void)sender;
    return NO;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender
{
    (void)sender;
    if (__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_w.close_requested, 1, __ATOMIC_RELEASE); // Cmd+Q: the game shuts down and closes the window
        return NSTerminateCancel;
    }
    return NSTerminateNow;
}

- (void)openGameSetup:(id)sender
{
    (void)sender;
    NSAlert *alert = [[NSAlert alloc] init];
    alert.messageText = @"Quit to open Halo 3 Setup?";
    alert.informativeText = @"Save your progress before changing your disc, adding maps, or checking for updates.";
    [alert addButtonWithTitle:@"Quit and Open Setup"];
    [alert addButtonWithTitle:@"Cancel"];
    if ([alert runModal] != NSAlertFirstButtonReturn)
        return;
    NSTask *launcher = [[NSTask alloc] init];
    launcher.executableURL = [NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/MacOS/Halo3Launcher"];
    launcher.arguments = @[@"--game-setup", @"--wait-for-setup"];
    NSMutableDictionary *environment = [NSProcessInfo.processInfo.environment mutableCopy];
    [environment removeObjectsForKeys:@[@"HALO3_DISC", @"HALO3_ODST_DISC", @"HALO3_SHADER_PACK"]];
    launcher.environment = environment;
    NSError *error = nil;
    if ([launcher launchAndReturnError:&error]) {
        [NSApp terminate:nil];
    } else {
        [[NSAlert alertWithError:error] runModal];
    }
}
@end

// =====================================================================================================================
// The main thread's event loop
// =====================================================================================================================

static H3AppDelegate *g_app_delegate;

static void build_menu(void)
{
    NSString *name = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleName"] ?: NSProcessInfo.processInfo.processName;
    NSMenu *bar = [[NSMenu alloc] init];
    NSMenuItem *app_item = [[NSMenuItem alloc] init];
    [bar addItem:app_item];
    NSMenu *app_menu = [[NSMenu alloc] initWithTitle:name];
    NSURL *launcher = [NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/MacOS/Halo3Launcher"];
    if (launcher.isFileURL && [NSFileManager.defaultManager isExecutableFileAtPath:launcher.path]) {
        NSMenuItem *setup = [[NSMenuItem alloc] initWithTitle:@"Game Setup…" action:@selector(openGameSetup:) keyEquivalent:@""];
        setup.target = g_app_delegate;
        [app_menu addItem:setup];
        [app_menu addItem:[NSMenuItem separatorItem]];
    }
    [app_menu addItem:[[NSMenuItem alloc] initWithTitle:[@"Hide " stringByAppendingString:name]
                                                 action:@selector(hide:)
                                          keyEquivalent:@"h"]];
    [app_menu addItem:[NSMenuItem separatorItem]];
    [app_menu addItem:[[NSMenuItem alloc] initWithTitle:[@"Quit " stringByAppendingString:name]
                                                 action:@selector(terminate:)
                                          keyEquivalent:@"q"]];
    [app_item setSubmenu:app_menu];
    [NSApp setMainMenu:bar];
}

// Runs the Cocoa event loop on the calling (main) thread; never returns. The game runs on another thread.
void port_macos_main_loop(void);
void port_macos_main_loop(void)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        g_app_delegate = [[H3AppDelegate alloc] init];
        [NSApp setDelegate:g_app_delegate];
        build_menu();
        [NSApp activateIgnoringOtherApps:YES];
        [NSApp run];
    }
    exit(0);
}

// =====================================================================================================================
// port_window.h
// =====================================================================================================================

int port_window_system(void) { return PORT_WINDOW_SYSTEM_METAL; }

void port_macos_show_renderer_error(const char *what, const char *why)
{
    void (^show_error)(void) = ^{
        @autoreleasepool {
            NSAlert *alert = [[NSAlert alloc] init];
            alert.alertStyle = NSAlertStyleCritical;
            alert.messageText = @"Halo 3 could not start the renderer";
            alert.informativeText = [NSString stringWithFormat:@"%s: %s", what, why];
            [alert addButtonWithTitle:@"Quit"];
            [NSApp activateIgnoringOtherApps:YES];
            [alert runModal];
        }
    };
    if ([NSThread isMainThread])
        show_error();
    else
        dispatch_sync(dispatch_get_main_queue(), show_error);
}

static void window_open_main(const char *title, unsigned int width, unsigned int height)
{
    [NSApplication sharedApplication];
    const NSRect content = NSMakeRect(0, 0, width, height);
    H3Window *window = [[H3Window alloc] initWithContentRect:content
                                                   styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                             NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                                     backing:NSBackingStoreBuffered
                                                       defer:NO];
    H3View *view = [[H3View alloc] initWithFrame:content];
    [view setWantsLayer:YES];
    [view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [window setContentView:view];
    [window setReleasedWhenClosed:NO];
    [window setAcceptsMouseMovedEvents:YES];
    [window setTitle:title != 0 ? [NSString stringWithUTF8String:title] : @"halo3"];
    [window setBackgroundColor:[NSColor blackColor]];
    H3WindowDelegate *delegate = [[H3WindowDelegate alloc] init];
    [window setDelegate:delegate];
    [window center];

    g_w.window = window;
    g_w.view = view;
    g_w.layer = (CAMetalLayer *)[view layer];
    g_w.delegate = delegate;
    g_w.mode = PORT_WINDOW_MODE_WINDOWED;
    g_w.mode_revision = port_config_revision();
    g_w.windowed_frame_valid = 0;
    g_w.grabbed = 0;
    g_w.cursor_hidden = 0;
    g_w.pointer_known = 0;
    g_w.wheel_residual = 0.0;
    g_w.close_requested = 0;
    g_w.guide = 0;
    g_w.focused = 0;
    memset(g_w.keys_down, 0, sizeof(g_w.keys_down));
    memset(g_w.keys_held_over, 0, sizeof(g_w.keys_held_over));
    __atomic_store_n(&g_w.width, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_w.height, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_w.open, 1, __ATOMIC_RELEASE); // (update_extent and the handlers need it)

    [window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    update_extent();
    const int mode = port_config_window_mode();
    if (mode != PORT_WINDOW_MODE_WINDOWED)
        window_mode_apply(mode, 1);
    __atomic_store_n(&g_w.focused, [window isKeyWindow] ? 1 : 0, __ATOMIC_RELEASE);
    update_display_activity();
}

int port_window_open(const char *title, unsigned int width, unsigned int height)
{
    if (__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE))
        return 1;
    if (width == 0 || height == 0) {
        port_write_error("window: bad window size\n");
        return 0;
    }
    // (a copy: the block may run after the caller's string is gone only if it were async; it is not)
    if ([NSThread isMainThread])
        window_open_main(title, width, height);
    else
        dispatch_sync(dispatch_get_main_queue(), ^{
            window_open_main(title, width, height);
        });
    port_input_keyboard_attach(1);
    return __atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE);
}

void *port_window_native_display(void) { return 0; }

__UINTPTR_TYPE__ port_window_native_window(void)
{
    return (__UINTPTR_TYPE__)(__bridge void *)g_w.layer;
}

void port_window_extent(unsigned int *width, unsigned int *height, unsigned long *revision)
{
    if (width != 0)
        *width = __atomic_load_n(&g_w.width, __ATOMIC_ACQUIRE);
    if (height != 0)
        *height = __atomic_load_n(&g_w.height, __ATOMIC_ACQUIRE);
    if (revision != 0)
        *revision = __atomic_load_n(&g_w.extent_revision, __ATOMIC_ACQUIRE);
}

int port_window_has_viewporter(void) { return 0; }

// A pointer capture the settings or the guide changed: applied on the main thread.
static void request_grab_follow(void)
{
    if (!__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE))
        return;
    dispatch_async(dispatch_get_main_queue(), ^{
        apply_grab();
    });
}

void port_window_cursor_mode_changed(void)
{
    if (!__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE))
        return;
    g_w.pointer_known = 0;
    request_grab_follow();
}

void port_window_poll_input(void)
{
    if (!__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE))
        return;
    pthread_mutex_lock(&g_window_lock);
    guide_follow_locked();
    pthread_mutex_unlock(&g_window_lock);
    // (the main thread delivers the events themselves; whether the pointer is captured follows the settings and the guide)
    const int want = g_desired_grab();
    if (want != __atomic_load_n(&g_w.grabbed, __ATOMIC_ACQUIRE))
        request_grab_follow();
}

int port_window_pump(void)
{
    if (!__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE))
        return 0;
    const unsigned long revision = port_config_revision();
    if (revision != g_w.mode_revision) {
        g_w.mode_revision = revision;
        const int mode = port_config_window_mode();
        dispatch_async(dispatch_get_main_queue(), ^{
            if (__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE) && mode != g_w.mode)
                window_mode_apply(mode, 0);
        });
    }
    port_window_poll_input();
    return !__atomic_load_n(&g_w.close_requested, __ATOMIC_ACQUIRE);
}

int port_window_is_focused(void)
{
    return !__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE) || __atomic_load_n(&g_w.focused, __ATOMIC_ACQUIRE);
}

static void window_close_main(void)
{
    pthread_mutex_lock(&g_window_lock);
    __atomic_store_n(&g_w.open, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_w.focused, 0, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_window_lock);
    g_w.grabbed = 1; // (force the release below)
    CGAssociateMouseAndMouseCursorPosition(true);
    if (g_w.cursor_hidden) {
        [NSCursor unhide];
        g_w.cursor_hidden = 0;
    }
    g_w.grabbed = 0;
    [NSApp setPresentationOptions:NSApplicationPresentationDefault];
    update_display_activity();
    NSWindow *window = g_w.window;
    [window setDelegate:nil];
    [window orderOut:nil];
    [window close];
    g_w.window = nil;
    g_w.view = nil;
    g_w.layer = nil;
    g_w.delegate = nil;
}

void port_window_close(void)
{
    if (!__atomic_load_n(&g_w.open, __ATOMIC_ACQUIRE))
        return;
    port_input_keyboard_attach(0);
    if ([NSThread isMainThread])
        window_close_main();
    else
        dispatch_sync(dispatch_get_main_queue(), ^{
            window_close_main();
        });
}
