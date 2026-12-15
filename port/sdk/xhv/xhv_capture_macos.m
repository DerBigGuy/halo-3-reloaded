// port/sdk/xhv (macOS host): the voice runtime's host services (xhv_host.h): the microphone (AudioQueue input at 16 kHz
// mono 16-bit, the queue converting from the device's format), a thread, the clock. Microphone access is requested
// lazily on the first open (AVCaptureDevice); denied or unavailable behaves as "no capture device".
// Links: AudioToolbox, CoreAudio, CoreFoundation, AVFoundation, Foundation.
#include "xhv_host.h"
#include "../runtime/port_config.h"
#include "../runtime/port_runtime.h"

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>
#import <Foundation/Foundation.h>

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

const char *xhv_host_getenv(const char *name) { return getenv(name); }

void xhv_host_log(const char *text) { port_write_error(text); }

unsigned xhv_host_mic_device(char *out, unsigned capacity)
{
    return (unsigned)port_config_mic_device(out, (unsigned long)capacity);
}

unsigned xhv_host_time_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned)((unsigned long long)t.tv_sec * 1000ull + (unsigned long long)t.tv_nsec / 1000000ull);
}

void xhv_host_sleep_ms(unsigned milliseconds)
{
    struct timespec t = {(time_t)(milliseconds / 1000u), (long)(milliseconds % 1000u) * 1000000L};
    while (nanosleep(&t, &t) != 0 && errno == EINTR)
        ;
}

// ---- the thread ----

static pthread_t g_thread;
static void (*g_thread_main)(void);

static void *thread_entry(void *parameter)
{
    (void)parameter;
    g_thread_main();
    return 0;
}

int xhv_host_thread_start(void (*main)(void))
{
    g_thread_main = main;
    return pthread_create(&g_thread, 0, thread_entry, 0) == 0;
}

void xhv_host_thread_join(void) { pthread_join(g_thread, 0); }

static void (*g_worker_main)(void);

static void *worker_entry(void *parameter)
{
    (void)parameter;
    g_worker_main();
    return 0;
}

int xhv_host_worker_start(void (*main)(void))
{
    g_worker_main = main;
    pthread_t thread;
    if (pthread_create(&thread, 0, worker_entry, 0) != 0)
        return 0;
    pthread_detach(thread);
    return 1;
}

void *xhv_host_library_open(const char *const *names, unsigned count)
{
    // RTLD_LOCAL keeps the library's names out of the global namespace, where the game's own live.
    for (unsigned i = 0; i < count; i++) {
        void *library = names[i] && names[i][0] ? dlopen(names[i], RTLD_NOW | RTLD_LOCAL) : 0;
        if (library != 0)
            return library;
    }
    return 0;
}

void *xhv_host_library_symbol(void *library, const char *name)
{
    return library != 0 ? dlsym(library, name) : 0;
}

// ---- permission ----

static int mic_permitted(void)
{
    @autoreleasepool {
        AVAuthorizationStatus status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
        if (status == AVAuthorizationStatusAuthorized)
            return 1;
        if (status != AVAuthorizationStatusNotDetermined)
            return 0;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block BOOL granted = NO;
        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL ok) {
            granted = ok;
            dispatch_semaphore_signal(done);
        }];
        if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 60ll * NSEC_PER_SEC)) != 0)
            return 0;
        return granted ? 1 : 0;
    }
}

// ---- devices ----

static int device_has_input(AudioObjectID device)
{
    AudioObjectPropertyAddress address = {kAudioDevicePropertyStreamConfiguration, kAudioDevicePropertyScopeInput,
                                          kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(device, &address, 0, 0, &size) != noErr || size == 0)
        return 0;
    AudioBufferList *list = (AudioBufferList *)malloc(size);
    if (list == 0)
        return 0;
    int channels = 0;
    if (AudioObjectGetPropertyData(device, &address, 0, 0, &size, list) == noErr) {
        for (UInt32 i = 0; i < list->mNumberBuffers; i++)
            channels += (int)list->mBuffers[i].mNumberChannels;
    }
    free(list);
    return channels > 0;
}

static int device_string(AudioObjectID device, AudioObjectPropertySelector selector, char *out, unsigned capacity)
{
    AudioObjectPropertyAddress address = {selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef string = 0;
    UInt32 size = sizeof(string);
    if (AudioObjectGetPropertyData(device, &address, 0, 0, &size, &string) != noErr || string == 0)
        return 0;
    int ok = CFStringGetCString(string, out, (CFIndex)capacity, kCFStringEncodingUTF8) ? 1 : 0;
    CFRelease(string);
    return ok;
}

unsigned xhv_host_capture_devices(xhv_capture_device *out, unsigned capacity)
{
    if (out == 0 || capacity == 0)
        return 0;
    if (capacity > XHV_MAX_DEVICES)
        capacity = XHV_MAX_DEVICES;
    AudioObjectPropertyAddress address = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                          kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &address, 0, 0, &size) != noErr || size == 0)
        return 0;
    AudioObjectID *ids = (AudioObjectID *)malloc(size);
    if (ids == 0)
        return 0;
    unsigned count = 0;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, 0, &size, ids) == noErr) {
        UInt32 n = size / (UInt32)sizeof(AudioObjectID);
        for (UInt32 i = 0; i < n && count < capacity; i++) {
            if (!device_has_input(ids[i]))
                continue;
            xhv_capture_device *d = &out[count];
            if (!device_string(ids[i], kAudioDevicePropertyDeviceUID, d->id, sizeof(d->id)))
                continue;
            if (!device_string(ids[i], kAudioObjectPropertyName, d->name, sizeof(d->name)))
                strncpy(d->name, d->id, sizeof(d->name) - 1), d->name[sizeof(d->name) - 1] = 0;
            count++;
        }
    }
    free(ids);
    return count;
}

// ---- capture: AudioQueue input into a ring the capture thread reads ----

#define RING_BYTES (16000u * 2u * 2u) // two seconds
#define QUEUE_BUFFERS 4
#define QUEUE_BUFFER_BYTES 1280u      // 40 ms

static struct {
    AudioQueueRef queue;
    AudioQueueBufferRef buffers[QUEUE_BUFFERS];
    pthread_mutex_t lock;
    pthread_cond_t cond;
    unsigned char ring[RING_BYTES];
    size_t head, count; // read position, bytes held
    int failed;
    int open;
} g_cap = {.lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER};

static void capture_callback(void *user, AudioQueueRef queue, AudioQueueBufferRef buffer, const AudioTimeStamp *time,
                             UInt32 packets, const AudioStreamPacketDescription *descriptions)
{
    (void)user; (void)time; (void)packets; (void)descriptions;
    const unsigned char *src = (const unsigned char *)buffer->mAudioData;
    size_t bytes = buffer->mAudioDataByteSize;
    pthread_mutex_lock(&g_cap.lock);
    for (size_t i = 0; i < bytes; i++) {
        if (g_cap.count == RING_BYTES) { // overrun: drop the oldest
            g_cap.head = (g_cap.head + 1) % RING_BYTES;
            g_cap.count--;
        }
        g_cap.ring[(g_cap.head + g_cap.count) % RING_BYTES] = src[i];
        g_cap.count++;
    }
    pthread_cond_signal(&g_cap.cond);
    pthread_mutex_unlock(&g_cap.lock);
    if (g_cap.open)
        AudioQueueEnqueueBuffer(queue, buffer, 0, 0);
}

static int open_queue(const char *uid)
{
    AudioStreamBasicDescription format;
    memset(&format, 0, sizeof(format));
    format.mSampleRate = 16000.0;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    format.mBytesPerPacket = 2;
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = 2;
    format.mChannelsPerFrame = 1;
    format.mBitsPerChannel = 16;
    AudioQueueRef queue = 0;
    if (AudioQueueNewInput(&format, capture_callback, 0, 0, 0, 0, &queue) != noErr || queue == 0)
        return 0;
    if (uid != 0) {
        CFStringRef string = CFStringCreateWithCString(0, uid, kCFStringEncodingUTF8);
        if (string != 0) {
            OSStatus status = AudioQueueSetProperty(queue, kAudioQueueProperty_CurrentDevice, &string, sizeof(string));
            CFRelease(string);
            if (status != noErr) {
                AudioQueueDispose(queue, true);
                return 0;
            }
        }
    }
    g_cap.queue = queue;
    g_cap.head = g_cap.count = 0;
    g_cap.failed = 0;
    g_cap.open = 1;
    for (int i = 0; i < QUEUE_BUFFERS; i++) {
        if (AudioQueueAllocateBuffer(queue, QUEUE_BUFFER_BYTES, &g_cap.buffers[i]) != noErr ||
            AudioQueueEnqueueBuffer(queue, g_cap.buffers[i], 0, 0) != noErr)
            goto fail;
    }
    if (AudioQueueStart(queue, 0) != noErr)
        goto fail;
    return 1;
fail:
    g_cap.open = 0;
    AudioQueueDispose(queue, true);
    g_cap.queue = 0;
    return 0;
}

int xhv_host_capture_open(const char *device_id, const char **backend)
{
    if (!mic_permitted()) {
        xhv_host_log("xhv: no microphone (access denied or not granted)\n");
        return 0;
    }
    int explicit_dev = !(device_id == 0 || device_id[0] == 0 || strcmp(device_id, "default") == 0);
    if (explicit_dev) {
        if (open_queue(device_id)) {
            *backend = "coreaudio";
            return 1;
        }
        xhv_host_log("xhv: selected microphone unavailable; falling back to default\n");
    }
    if (open_queue(0)) {
        *backend = "coreaudio";
        return 1;
    }
    xhv_host_log("xhv: no microphone (Core Audio opened no capture queue)\n");
    return 0;
}

int xhv_host_capture_read(short *pcm, unsigned samples)
{
    if (!g_cap.open)
        return -1;
    size_t total = (size_t)samples * 2u, done = 0;
    unsigned char *dst = (unsigned char *)pcm;
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_nsec += 100 * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&g_cap.lock);
    while (done < total) {
        if (g_cap.count > 0) {
            size_t take = total - done < g_cap.count ? total - done : g_cap.count;
            for (size_t i = 0; i < take; i++)
                dst[done + i] = g_cap.ring[(g_cap.head + i) % RING_BYTES];
            g_cap.head = (g_cap.head + take) % RING_BYTES;
            g_cap.count -= take;
            done += take;
            continue;
        }
        if (pthread_cond_timedwait(&g_cap.cond, &g_cap.lock, &deadline) != 0) {
            if (done == 0) {
                pthread_mutex_unlock(&g_cap.lock);
                return 0;
            }
            memset(dst + done, 0, total - done);
            done = total;
        }
    }
    pthread_mutex_unlock(&g_cap.lock);
    return 1;
}

void xhv_host_capture_close(void)
{
    if (!g_cap.open)
        return;
    g_cap.open = 0;
    AudioQueueStop(g_cap.queue, true);
    AudioQueueDispose(g_cap.queue, true);
    g_cap.queue = 0;
}
