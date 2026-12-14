// port/sdk/runtime (macOS host): hardware gamepads through Apple's GameController framework (GCController /
// GCExtendedGamepad: Xbox, DualShock 4, DualSense, MFi and Switch pads) and their rumble through GCController.haptics
// (CoreHaptics). Interface: port/sdk/input/port_input.h. Link with -framework GameController -framework CoreHaptics.
//
// Controllers take user slots 0..3 in connection order and keep them while connected. GameController handlers run on
// a private serial queue and report the changes of each pad: the buttons that went down and the strongest trigger
// pull that started from rest since the last poll are kept for the poll (port_input.h: taps between two polls, as
// input_linux.c). The live state is read from the pad itself on each call. Background events are enabled, so a pad
// works while the window is not frontmost.
//
// Rumble: one CHHapticEngine per handle (GCHapticsLocalityLeftHandle for the low-frequency motor, RightHandle for the
// high-frequency one), each with one continuous event player whose intensity follows the speed (0..65535 -> 0..1)
// through a dynamic parameter. The event lasts 30 s (CoreHaptics' longest) and is started again before it ends while
// the speed holds; a zero speed stops it. A pad without haptics, or without a handle locality, plays without rumble.
#include "../input/port_input.h"

#import <CoreHaptics/CoreHaptics.h>
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>

#include <time.h>

#define PORT_HAPTIC_RESTART_MS 25000

typedef struct pad_state {
    unsigned short buttons;
    float lt, rt;
    float lx, ly, rx, ry;
} pad_state;

@interface PortMotor : NSObject {
@public
    CHHapticEngine *engine;
    id<CHHapticPatternPlayer> player;
    float intensity; // playing; 0: stopped
    long long started;
    BOOL failed;
}
@end
@implementation PortMotor
@end

typedef struct pad_slot {
    unsigned short pressed;
    float pulled[2]; // strongest pull since the last poll that began at rest; -1: none
    float prev_trigger[2];
    long long last_poll;
} pad_slot;

static NSObject *g_lock;
static GCController *g_controllers[PORT_INPUT_USER_COUNT];
static PortMotor *g_motors[PORT_INPUT_USER_COUNT][2];
static pad_slot g_slots[PORT_INPUT_USER_COUNT];
static dispatch_queue_t g_queue;
static int g_initialized;

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static pad_state read_pad(GCExtendedGamepad *pad)
{
    pad_state s;
    __builtin_memset(&s, 0, sizeof(s));
    unsigned short b = 0;
    if (pad.buttonA.pressed) b |= PORT_XINPUT_A;
    if (pad.buttonB.pressed) b |= PORT_XINPUT_B;
    if (pad.buttonX.pressed) b |= PORT_XINPUT_X;
    if (pad.buttonY.pressed) b |= PORT_XINPUT_Y;
    if (pad.leftShoulder.pressed) b |= PORT_XINPUT_LEFT_SHOULDER;
    if (pad.rightShoulder.pressed) b |= PORT_XINPUT_RIGHT_SHOULDER;
    if (pad.buttonMenu.pressed) b |= PORT_XINPUT_START;
    if (pad.buttonOptions.pressed) b |= PORT_XINPUT_BACK;
    if (pad.buttonHome.pressed) b |= PORT_XINPUT_GUIDE;
    if (pad.leftThumbstickButton.pressed) b |= PORT_XINPUT_LEFT_THUMB;
    if (pad.rightThumbstickButton.pressed) b |= PORT_XINPUT_RIGHT_THUMB;
    if (pad.dpad.up.pressed) b |= PORT_XINPUT_DPAD_UP;
    if (pad.dpad.down.pressed) b |= PORT_XINPUT_DPAD_DOWN;
    if (pad.dpad.left.pressed) b |= PORT_XINPUT_DPAD_LEFT;
    if (pad.dpad.right.pressed) b |= PORT_XINPUT_DPAD_RIGHT;
    s.buttons = b;
    s.lt = pad.leftTrigger.value;
    s.rt = pad.rightTrigger.value;
    s.lx = pad.leftThumbstick.xAxis.value;
    s.ly = pad.leftThumbstick.yAxis.value;
    s.rx = pad.rightThumbstick.xAxis.value;
    s.ry = pad.rightThumbstick.yAxis.value;
    return s;
}

static void clear_slot(unsigned long user)
{
    g_slots[user].pressed = 0;
    g_slots[user].pulled[0] = g_slots[user].pulled[1] = -1.0f;
    g_slots[user].prev_trigger[0] = g_slots[user].prev_trigger[1] = 0.0f;
}

// A change of a pad's state (on the handler queue): record what went down since the last poll.
static void pad_changed(unsigned long user, GCExtendedGamepad *pad)
{
    const pad_state s = read_pad(pad);
    @synchronized (g_lock) {
        if (g_controllers[user].extendedGamepad != pad)
            return;
        pad_slot *slot = &g_slots[user];
        const float t[2] = { s.lt, s.rt };
        slot->pressed |= s.buttons;
        for (int i = 0; i < 2; i++) {
            // a pull that started from rest keeps its strongest value for the poll (as input_linux.c)
            if (t[i] > slot->pulled[i] && (slot->prev_trigger[i] < 0.01f || slot->pulled[i] > 0.0f))
                slot->pulled[i] = t[i];
            slot->prev_trigger[i] = t[i];
        }
    }
}

static void motor_stop(PortMotor *m)
{
    if (m->player) {
        [m->player stopAtTime:CHHapticTimeImmediate error:nil];
        m->player = nil;
    }
    m->intensity = 0.0f;
}

static void motors_release(unsigned long user)
{
    for (int i = 0; i < 2; i++) {
        PortMotor *m = g_motors[user][i];
        if (!m)
            continue;
        motor_stop(m);
        [m->engine stopWithCompletionHandler:nil];
        g_motors[user][i] = nil;
    }
}

static void attach_controller(GCController *controller)
{
    unsigned long user = 0;
    @synchronized (g_lock) {
        for (user = 0; user < PORT_INPUT_USER_COUNT; user++) {
            if (g_controllers[user] == controller)
                return;
        }
        for (user = 0; user < PORT_INPUT_USER_COUNT && g_controllers[user]; user++) {
        }
        if (user >= PORT_INPUT_USER_COUNT || !controller.extendedGamepad)
            return;
        g_controllers[user] = controller;
        clear_slot(user);
        g_slots[user].last_poll = 0;
    }
    const unsigned long slot = user;
    controller.handlerQueue = g_queue; // not the main queue: the game's thread polls
    controller.extendedGamepad.valueChangedHandler = ^(GCExtendedGamepad *pad, GCControllerElement *element) {
        (void)element;
        pad_changed(slot, pad);
    };
}

static void detach_controller(GCController *controller)
{
    @synchronized (g_lock) {
        for (unsigned long user = 0; user < PORT_INPUT_USER_COUNT; user++) {
            if (g_controllers[user] != controller)
                continue;
            motors_release(user);
            g_controllers[user] = nil;
            clear_slot(user);
        }
    }
    controller.extendedGamepad.valueChangedHandler = nil;
}

static void init_pads(void)
{
    g_lock = [NSObject new];
    g_queue = dispatch_queue_create("halo3.input.gamecontroller", DISPATCH_QUEUE_SERIAL);
    for (unsigned long user = 0; user < PORT_INPUT_USER_COUNT; user++)
        clear_slot(user);
    GCController.shouldMonitorBackgroundEvents = YES;
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:nil
                    usingBlock:^(NSNotification *note) {
        if ([note.object isKindOfClass:GCController.class])
            attach_controller(note.object);
    }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:nil
                    usingBlock:^(NSNotification *note) {
        if ([note.object isKindOfClass:GCController.class])
            detach_controller(note.object);
    }];
    for (GCController *controller in GCController.controllers)
        attach_controller(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
}

static short stick(float v)
{
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    return (short)(v * 32767.0f);
}

static unsigned char trigger(float v)
{
    if (v > 1.0f) v = 1.0f;
    if (v < 0.0f) v = 0.0f;
    return (unsigned char)(v * 255.0f + 0.5f);
}

int port_input_hardware_state(unsigned long user, port_input_gamepad *out, int poll)
{
    __builtin_memset(out, 0, sizeof(*out));
    if (user >= PORT_INPUT_USER_COUNT)
        return 0;
    @autoreleasepool {
        if (!g_initialized) {
            init_pads();
            g_initialized = 1;
        }
        unsigned short pressed = 0;
        float pulled[2] = { -1.0f, -1.0f };
        GCExtendedGamepad *pad;
        @synchronized (g_lock) {
            pad = g_controllers[user].extendedGamepad;
            if (!pad)
                return 0;
            if (poll) {
                const long long now = now_ms();
                const int taps = g_slots[user].last_poll != 0 && now - g_slots[user].last_poll <= PORT_INPUT_TAP_WINDOW_MS;
                g_slots[user].last_poll = now;
                if (taps) {
                    pressed = g_slots[user].pressed;
                    pulled[0] = g_slots[user].pulled[0];
                    pulled[1] = g_slots[user].pulled[1];
                }
                g_slots[user].pressed = 0;
                g_slots[user].pulled[0] = g_slots[user].pulled[1] = -1.0f;
            }
        }
        pad_state s = read_pad(pad);
        out->buttons = (unsigned short)(s.buttons | pressed);
        if (pulled[0] > s.lt) s.lt = pulled[0];
        if (pulled[1] > s.rt) s.rt = pulled[1];
        out->thumb_lx = stick(s.lx);
        out->thumb_ly = stick(s.ly); // GameController's +Y is up, as XInput's
        out->thumb_rx = stick(s.rx);
        out->thumb_ry = stick(s.ry);
        out->left_trigger = trigger(s.lt);
        out->right_trigger = trigger(s.rt);
    }
    return 1;
}

static PortMotor *make_motor(GCController *controller, GCHapticsLocality locality)
{
    GCDeviceHaptics *haptics = controller.haptics;
    if (!haptics || ![haptics.supportedLocalities containsObject:locality])
        return nil;
    CHHapticEngine *engine = [haptics createEngineWithLocality:locality];
    if (!engine)
        return nil;
    NSError *error = nil;
    if (![engine startAndReturnError:&error])
        return nil;
    PortMotor *m = [PortMotor new];
    m->engine = engine;
    return m;
}

static BOOL motor_play(PortMotor *m, float intensity, long long now)
{
    NSError *error = nil;
    if (m->player && intensity > 0.0f && now - m->started < PORT_HAPTIC_RESTART_MS) {
        CHHapticDynamicParameter *p = [[CHHapticDynamicParameter alloc]
            initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl value:intensity relativeTime:0];
        return [m->player sendParameters:@[p] atTime:CHHapticTimeImmediate error:&error];
    }
    motor_stop(m);
    if (intensity <= 0.0f)
        return YES;
    CHHapticEventParameter *level = [[CHHapticEventParameter alloc]
        initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1.0f];
    CHHapticEvent *event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
        parameters:@[level] relativeTime:0 duration:30.0];
    CHHapticPattern *pattern = [[CHHapticPattern alloc] initWithEvents:@[event] parameters:@[] error:&error];
    if (!pattern)
        return NO;
    id<CHHapticPatternPlayer> player = [m->engine createPlayerWithPattern:pattern error:&error];
    if (!player)
        return NO;
    CHHapticDynamicParameter *p = [[CHHapticDynamicParameter alloc]
        initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl value:intensity relativeTime:0];
    if (![player sendParameters:@[p] atTime:CHHapticTimeImmediate error:&error]
        || ![player startAtTime:CHHapticTimeImmediate error:&error])
        return NO;
    m->player = player;
    m->started = now;
    return YES;
}

int port_input_hardware_vibration(unsigned long user, unsigned short left, unsigned short right)
{
    if (user >= PORT_INPUT_USER_COUNT || !g_initialized)
        return 0;
    @autoreleasepool {
        @synchronized (g_lock) {
            GCController *controller = g_controllers[user];
            if (!controller)
                return 0;
            const float level[2] = { (float)left / 65535.0f, (float)right / 65535.0f };
            GCHapticsLocality const localities[2] = { GCHapticsLocalityLeftHandle, GCHapticsLocalityRightHandle };
            const long long now = now_ms();
            for (int i = 0; i < 2; i++) {
                PortMotor *m = g_motors[user][i];
                if (!m) {
                    if (level[i] <= 0.0f)
                        continue;
                    m = make_motor(controller, localities[i]);
                    if (!m)
                        continue;
                    g_motors[user][i] = m;
                }
                if (level[i] == m->intensity && (level[i] <= 0.0f || now - m->started < PORT_HAPTIC_RESTART_MS))
                    continue;
                if (!motor_play(m, level[i], now)) {
                    // the engine stopped (device reset): drop it, the next change makes a new one
                    motor_stop(m);
                    [m->engine stopWithCompletionHandler:nil];
                    g_motors[user][i] = nil;
                    continue;
                }
                m->intensity = level[i];
            }
        }
    }
    return 1;
}

void port_input_hardware_shutdown(void)
{
    if (!g_initialized)
        return;
    @autoreleasepool {
        @synchronized (g_lock) {
            for (unsigned long user = 0; user < PORT_INPUT_USER_COUNT; user++)
                motors_release(user);
        }
    }
}
