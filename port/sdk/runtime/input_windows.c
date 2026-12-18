// port/sdk/runtime (Windows host): XInput plus native DualSense input from the window's Raw Input messages.
// XInput is loaded at run time (xinput1_4.dll,
// else xinput1_3.dll, else xinput9_1_0.dll), so the port still starts where none is installed. XINPUT_GAMEPAD has the
// Xbox 360 layout already; the Guide button comes from XInputGetStateEx (ordinal 100 of xinput1_3 / 1_4, the one
// export that reports it) where the host has it. Interface: port/sdk/input/port_input.h.
//
// Rumble: each vibrating controller gets a lazily-started background worker thread that coalesces updates through
// rumble_filter.h so slow Bluetooth XInputSetState calls never block the game loop, XInputGetState, or other
// controllers in 4-player play.
#include "../input/port_input.h"
#include "../input/dualsense.h"
#include "../input/rumble_filter.h"
#include "../kernel/win32_host.h"
#include "port_runtime.h"

PORT_HOST_IMPORT(void *, LoadLibraryA, 4, (const char *name));
PORT_HOST_IMPORT(int, FreeLibrary, 4, (void *module));
PORT_HOST_IMPORT(void *, GetProcAddress, 8, (void *module, const char *name));
PORT_HOST_IMPORT(unsigned long long, GetTickCount64, 0, (void));
PORT_HOST_IMPORT(int, InitOnceExecuteOnce, 16, (void **once, int (__stdcall *callback)(void **, void *, void **),
    void *parameter, void **context));
PORT_HOST_IMPORT(void, AcquireSRWLockExclusive, 4, (void **lock));
PORT_HOST_IMPORT(void, ReleaseSRWLockExclusive, 4, (void **lock));
PORT_HOST_IMPORT(void *, CreateThread, 24,
    (void *security, __SIZE_TYPE__ stack, unsigned long(__stdcall *start)(void *), void *parameter, unsigned long flags,
        unsigned long *id));
PORT_HOST_IMPORT(int, CloseHandle, 4, (void *handle));
PORT_HOST_IMPORT(void *, CreateEventA, 16, (void *security, int manual_reset, int initial_state, const char *name));
PORT_HOST_IMPORT(int, SetEvent, 4, (void *event));
PORT_HOST_IMPORT(unsigned long, WaitForSingleObject, 8, (void *handle, unsigned long milliseconds));

// XINPUT_STATE (xinput.h), with room for the reserved DWORD XInputGetStateEx writes after it, and XINPUT_VIBRATION
typedef struct {
    unsigned long packet_number;
    port_input_gamepad gamepad;
    unsigned long reserved;
} x_state;
typedef struct {
    unsigned short left, right;
} x_vibration;

static struct {
    int loaded; // 0: not tried, 1: loaded, -1: no XInput on this host
    unsigned long(__stdcall *XInputGetState)(unsigned long, x_state *); // XInputGetStateEx when the host has it
    unsigned long(__stdcall *XInputSetState)(unsigned long, x_vibration *);
} g_xinput;

typedef struct {
    __declspec(align(8)) unsigned long long next_probe;
    void *lock;         // protects XInputGetState probing
    void *rumble_lock;  // protects rumble state and worker setup (never held during XInput calls)
    void *rumble_event; // auto-reset event waking this slot's rumble worker
    int rumble_started;
    int connected;      // atomic: 1 when connected, 0 when disconnected
    unsigned int gen;   // incremented on disconnect so stale completions are ignored
    port_rumble_slot rumble;
} x_slot;
static x_slot g_slots[PORT_INPUT_USER_COUNT];
static int g_shutdown;

// The window owns the HID stream. Keep the latest state and rising edges
// between game polls, without doing any device I/O on the polling thread.
typedef struct {
    void *device;
    port_input_gamepad current;
    unsigned short pressed;
    unsigned char lt, rt;
    unsigned long long last_poll;
} dualsense_slot;
static dualsense_slot g_sony[PORT_INPUT_USER_COUNT];
static void *g_sony_lock;

void port_input_dualsense_report(void *device, const unsigned char *report, unsigned size)
{
    port_input_gamepad pad;
    if (!device || !port_dualsense_decode(report, size, &pad)) return;
    host_AcquireSRWLockExclusive(&g_sony_lock);
    dualsense_slot *slot = 0;
    for (unsigned i = 0; i < PORT_INPUT_USER_COUNT; ++i) {
        if (g_sony[i].device == device) {
            slot = &g_sony[i];
            break;
        }
        if (!slot && !g_sony[i].device) slot = &g_sony[i];
    }
    const int added = slot && !slot->device;
    if (slot) {
        slot->device = device;
        slot->pressed |= pad.buttons & ~slot->current.buttons;
        if (pad.left_trigger > slot->current.left_trigger && pad.left_trigger > slot->lt)
            slot->lt = pad.left_trigger;
        if (pad.right_trigger > slot->current.right_trigger && pad.right_trigger > slot->rt)
            slot->rt = pad.right_trigger;
        slot->current = pad;
    }
    host_ReleaseSRWLockExclusive(&g_sony_lock);
    if (added)
        port_write_error(size == 64 ? "port: input: DualSense USB (Raw Input)\n" :
                                     "port: input: DualSense Bluetooth (Raw Input)\n");
}

void port_input_dualsense_remove(void *device)
{
    host_AcquireSRWLockExclusive(&g_sony_lock);
    for (unsigned i = 0; i < PORT_INPUT_USER_COUNT; ++i)
        if (!device || g_sony[i].device == device)
            __builtin_memset(&g_sony[i], 0, sizeof(g_sony[i]));
    host_ReleaseSRWLockExclusive(&g_sony_lock);
}

void port_input_dualsense_blur(void)
{
    host_AcquireSRWLockExclusive(&g_sony_lock);
    for (unsigned i = 0; i < PORT_INPUT_USER_COUNT; ++i) {
        void *device = g_sony[i].device;
        __builtin_memset(&g_sony[i], 0, sizeof(g_sony[i]));
        g_sony[i].device = device;
    }
    host_ReleaseSRWLockExclusive(&g_sony_lock);
}

static int dualsense_state(unsigned long user, port_input_gamepad *out, int poll)
{
    host_AcquireSRWLockExclusive(&g_sony_lock);
    dualsense_slot *slot = &g_sony[user];
    const int connected = slot->device != 0;
    if (connected && out) {
        *out = slot->current;
        if (poll) {
            const unsigned long long now = host_GetTickCount64();
            if (slot->last_poll && now - slot->last_poll <= PORT_INPUT_TAP_WINDOW_MS) {
                out->buttons |= slot->pressed;
                if (slot->lt > out->left_trigger) out->left_trigger = slot->lt;
                if (slot->rt > out->right_trigger) out->right_trigger = slot->rt;
            }
            slot->last_poll = now;
            slot->pressed = slot->lt = slot->rt = 0;
        }
    }
    host_ReleaseSRWLockExclusive(&g_sony_lock);
    return connected;
}

static int __stdcall init_xinput(void **once, void *parameter, void **context)
{
    (void)once;
    (void)parameter;
    (void)context;
    static const char *const k_names[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
    for (unsigned i = 0; i < sizeof(k_names) / sizeof(k_names[0]); i++) {
        void *module = host_LoadLibraryA(k_names[i]);
        if (module == 0)
            continue;
        g_xinput.XInputGetState = (unsigned long(__stdcall *)(unsigned long, x_state *))
            host_GetProcAddress(module, (const char *)100);
        if (g_xinput.XInputGetState == 0)
            g_xinput.XInputGetState = (unsigned long(__stdcall *)(unsigned long, x_state *))
                host_GetProcAddress(module, "XInputGetState");
        if (g_xinput.XInputGetState != 0) {
            g_xinput.XInputSetState = (unsigned long(__stdcall *)(unsigned long, x_vibration *))
                host_GetProcAddress(module, "XInputSetState");
            __atomic_store_n(&g_xinput.loaded, 1, __ATOMIC_RELEASE);
            return 1;
        }
        host_FreeLibrary(module);
    }
    __atomic_store_n(&g_xinput.loaded, -1, __ATOMIC_RELEASE);
    return 1;
}

static int load(void)
{
    static void *once;
    int loaded = __atomic_load_n(&g_xinput.loaded, __ATOMIC_ACQUIRE);
    if (loaded == 0) {
        host_InitOnceExecuteOnce(&once, init_xinput, 0, 0);
        loaded = __atomic_load_n(&g_xinput.loaded, __ATOMIC_ACQUIRE);
    }
    return loaded > 0;
}

static int probe_delayed(const x_slot *slot)
{
    unsigned long long next = __atomic_load_n(&slot->next_probe, __ATOMIC_RELAXED);
    return next != 0 && host_GetTickCount64() < next;
}

static int lock_slot(x_slot *slot)
{
    if (probe_delayed(slot))
        return 0;
    host_AcquireSRWLockExclusive(&slot->lock);
    if (!probe_delayed(slot))
        return 1;
    host_ReleaseSRWLockExclusive(&slot->lock);
    return 0;
}

static void note_disconnected(x_slot *slot)
{
    __atomic_store_n(&slot->connected, 0, __ATOMIC_RELEASE);
    // Disconnected slots can trigger host HID enumeration. Retry after one second.
    __atomic_store_n(&slot->next_probe, host_GetTickCount64() + 1000ull, __ATOMIC_RELAXED);
    host_AcquireSRWLockExclusive(&slot->rumble_lock);
    slot->gen++;
    port_rumble_reset(&slot->rumble);
    host_ReleaseSRWLockExclusive(&slot->rumble_lock);
}

#define PORT_XINPUT_DISCONNECTED 1167ul // ERROR_DEVICE_NOT_CONNECTED

static unsigned long __stdcall rumble_worker_main(void *parameter)
{
    const unsigned long user = (unsigned long)(__SIZE_TYPE__)parameter;
    x_slot *slot = &g_slots[user];
    for (;;) {
        if (__atomic_load_n(&g_shutdown, __ATOMIC_ACQUIRE))
            return 0;
        int do_send = 0;
        unsigned short left = 0, right = 0;
        unsigned int gen = 0;
        long long wait_ms = -1;
        void *ev = 0;

        host_AcquireSRWLockExclusive(&slot->rumble_lock);
        ev = slot->rumble_event;
        if (__atomic_load_n(&slot->connected, __ATOMIC_ACQUIRE)) {
            const long long now = (long long)host_GetTickCount64();
            if (port_rumble_next_action(&slot->rumble, now, 0, &wait_ms)) {
                do_send = 1;
                left = slot->rumble.target_left;
                right = slot->rumble.target_right;
                gen = slot->gen;
            }
        }
        host_ReleaseSRWLockExclusive(&slot->rumble_lock);

        if (do_send) {
            x_vibration vibration = { left, right };
            const unsigned long result = g_xinput.XInputSetState(user, &vibration);
            if (result == 0) {
                const long long sent_at = (long long)host_GetTickCount64();
                host_AcquireSRWLockExclusive(&slot->rumble_lock);
                if (slot->gen == gen)
                    port_rumble_mark_sent(&slot->rumble, left, right, sent_at);
                host_ReleaseSRWLockExclusive(&slot->rumble_lock);
            } else if (result == PORT_XINPUT_DISCONNECTED) {
                note_disconnected(slot);
            } else {
                const long long failed_at = (long long)host_GetTickCount64();
                host_AcquireSRWLockExclusive(&slot->rumble_lock);
                if (slot->gen == gen)
                    port_rumble_mark_failed(&slot->rumble, failed_at);
                host_ReleaseSRWLockExclusive(&slot->rumble_lock);
            }
        } else if (ev != 0) {
            const unsigned long timeout = wait_ms < 0 ? 0xfffffffful : (unsigned long)wait_ms;
            host_WaitForSingleObject(ev, timeout);
        } else {
            return 0;
        }
    }
}

static int xinput_state(unsigned long user, port_input_gamepad *out)
{
    if (!load())
        return 0;
    x_slot *slot = &g_slots[user];
    if (!lock_slot(slot))
        return 0;
    x_state state;
    unsigned long result = g_xinput.XInputGetState(user, &state);
    if (result == 0) {
        __atomic_store_n(&slot->next_probe, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&slot->connected, 1, __ATOMIC_RELEASE);
        *out = state.gamepad;
    } else if (result == PORT_XINPUT_DISCONNECTED) {
        note_disconnected(slot);
    }
    host_ReleaseSRWLockExclusive(&slot->lock);
    return result == 0;
}

int port_input_hardware_state(unsigned long user, port_input_gamepad *out, int poll)
{
    __builtin_memset(out, 0, sizeof(*out));
    if (user >= PORT_INPUT_USER_COUNT) return 0;
    // Steam Input and DS4Windows can already expose this pad through XInput.
    // Use one source per slot. XInput's disconnected retry timer must never
    // delay native reports, including the first one after a hot plug.
    return xinput_state(user, out) || dualsense_state(user, out, poll);
}

int port_input_hardware_vibration(unsigned long user, unsigned short left, unsigned short right)
{
    if (user >= PORT_INPUT_USER_COUNT) return 0;
    x_slot *slot = &g_slots[user];
    if (!__atomic_load_n(&slot->connected, __ATOMIC_ACQUIRE) || !load() || g_xinput.XInputSetState == 0)
        return dualsense_state(user, 0, 0); // input only, no Sony output reports
    void *wake = 0;
    host_AcquireSRWLockExclusive(&slot->rumble_lock);
    int changed = port_rumble_set_target(&slot->rumble, left, right);
    if (!slot->rumble_started && (left != 0 || right != 0) && !__atomic_load_n(&g_shutdown, __ATOMIC_ACQUIRE)) {
        if (slot->rumble_event == 0)
            slot->rumble_event = host_CreateEventA(0, 0, 0, 0);
        if (slot->rumble_event != 0) {
            void *thread = host_CreateThread(0, 0, rumble_worker_main, (void *)(__SIZE_TYPE__)user, 0, 0);
            if (thread != 0) {
                host_CloseHandle(thread);
                slot->rumble_started = 1;
                changed = 1;
            }
        }
    }
    if (changed)
        wake = slot->rumble_event;
    host_ReleaseSRWLockExclusive(&slot->rumble_lock);
    if (wake != 0)
        host_SetEvent(wake);
    return 1;
}

void port_input_hardware_shutdown(void)
{
    __atomic_store_n(&g_shutdown, 1, __ATOMIC_RELEASE);
    if (__atomic_load_n(&g_xinput.loaded, __ATOMIC_ACQUIRE) != 1)
        return;
    x_vibration still = { 0, 0 };
    for (unsigned long user = 0; user < PORT_INPUT_USER_COUNT; user++) {
        x_slot *slot = &g_slots[user];
        // The crash and watchdog exit paths also run this while another call may hold the slot.
        if (!port_try_acquire_srw_exclusive(&slot->rumble_lock))
            continue;
        const int was_vibrating = slot->rumble.sent_valid
            && (slot->rumble.sent_left != 0 || slot->rumble.sent_right != 0);
        void *ev = slot->rumble_event;
        slot->gen++;
        port_rumble_reset(&slot->rumble);
        host_ReleaseSRWLockExclusive(&slot->rumble_lock);
        if (ev != 0)
            host_SetEvent(ev);
        if (was_vibrating && g_xinput.XInputSetState != 0)
            g_xinput.XInputSetState(user, &still);
    }
}
