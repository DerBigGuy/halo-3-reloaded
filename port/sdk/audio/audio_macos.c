// port/sdk/audio (macOS host): audio devices for audio_output.c (interface: audio_host.h).
//
// One backend: CoreAudio's default output unit. The drain thread's blocking write() feeds a ring buffer that the
// render callback empties; write blocks while the ring is full, which is the pacing the other hosts get from the
// device. The game mixes interleaved float frames at 48 kHz in 2 or 6 channels, which is what the unit is asked for.
#include "port_audio.h"
#include "audio_host.h"
#include "../runtime/port_runtime.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../runtime/macos_compat.h"

extern char **environ;

int PORT_MS_ABI port_audio_getenv(const char *name, char *value, unsigned capacity)
{
    const char *v = getenv(name);
    if (v == 0 || capacity == 0)
        return 0;
    unsigned i = 0;
    for (; v[i] != 0 && i + 1 < capacity; i++)
        value[i] = v[i];
    value[i] = 0;
    return 1;
}

void PORT_MS_ABI port_audio_log(const char *text) { port_write_error(text); }

// ---- threads, time, files ----

static pthread_t g_drain_thread;
static void (*g_drain_main)(void);

void * PORT_MS_ABI port_audio_thread_boost(void)
{
    if (setpriority(PRIO_PROCESS, 0, -10) != 0) {
        // Best-effort: unprivileged processes without CAP_SYS_NICE / RLIMIT_NICE ignore this safely.
    }
    return 0;
}

void PORT_MS_ABI port_audio_thread_unboost(void *token) { (void)token; }

static pthread_mutex_t g_wake_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_wake_cv;
static pthread_once_t g_wake_once = PTHREAD_ONCE_INIT;
static unsigned g_wake_seq;

static void wake_init_once(void)
{
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    (void)attr;
    pthread_cond_init(&g_wake_cv, &attr);
    pthread_condattr_destroy(&attr);
}

void port_audio_host_wake_init(void)
{
    pthread_once(&g_wake_once, wake_init_once);
    pthread_mutex_lock(&g_wake_mu);
    __atomic_store_n(&g_wake_seq, 0u, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_wake_mu);
}

void port_audio_host_wake_close(void) {}

unsigned port_audio_host_wake_seq(void) { return __atomic_load_n(&g_wake_seq, __ATOMIC_ACQUIRE); }

void port_audio_host_wake_signal(void)
{
    pthread_once(&g_wake_once, wake_init_once);
    pthread_mutex_lock(&g_wake_mu);
    __atomic_add_fetch(&g_wake_seq, 1u, __ATOMIC_SEQ_CST);
    pthread_cond_broadcast(&g_wake_cv);
    pthread_mutex_unlock(&g_wake_mu);
}

void port_audio_host_wake_wait(unsigned seq, unsigned timeout_ms)
{
    pthread_once(&g_wake_once, wake_init_once);
    struct timespec ts;
    clock_gettime(PORT_COND_CLOCK, &ts);
    ts.tv_sec += (time_t)(timeout_ms / 1000u);
    ts.tv_nsec += (long)(timeout_ms % 1000u) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&g_wake_mu);
    while (__atomic_load_n(&g_wake_seq, __ATOMIC_ACQUIRE) == seq) {
        if (pthread_cond_timedwait(&g_wake_cv, &g_wake_mu, &ts) == ETIMEDOUT)
            break;
    }
    pthread_mutex_unlock(&g_wake_mu);
}

static void *drain_entry(void *parameter)
{
    (void)parameter;
    // writes to a pipe whose reader died fail with EPIPE instead of a process-wide SIGPIPE
    sigset_t pipe_signal;
    sigemptyset(&pipe_signal);
    sigaddset(&pipe_signal, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_signal, 0);
    g_drain_main();
    return 0;
}

void port_audio_host_thread_start(void (*main)(void))
{
    g_drain_main = main;
    pthread_create(&g_drain_thread, 0, drain_entry, 0);
}

void port_audio_host_thread_join(void) { pthread_join(g_drain_thread, 0); }

void port_audio_host_sleep_us(unsigned microseconds)
{
    struct timespec t = {(time_t)(microseconds / 1000000u), (long)(microseconds % 1000000u) * 1000L};
    while (nanosleep(&t, &t) != 0 && errno == EINTR)
        ;
}

unsigned long long port_audio_host_time_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned long long)t.tv_sec * 1000000ull + (unsigned long long)t.tv_nsec / 1000ull;
}

void *port_audio_host_file_create(const char *path) { return fopen(path, "wb"); }

int port_audio_host_file_write(void *file, const void *data, unsigned bytes)
{
    return fwrite(data, 1, bytes, (FILE *)file) == bytes;
}

void port_audio_host_file_update_header(void *file, const void *header, unsigned bytes)
{
    fseek((FILE *)file, 0, SEEK_SET);
    fwrite(header, 1, bytes, (FILE *)file);
    fseek((FILE *)file, 0, SEEK_END);
    fflush((FILE *)file);
}

void port_audio_host_file_close(void *file) { fclose((FILE *)file); }

// ---- CoreAudio default output ----

#define PORT_RING_FRAMES 8192u // about 170 ms at 48 kHz: the drain thread stays ahead of the device

static struct {
    AudioComponentInstance unit;
    float *ring;
    unsigned channels;
    unsigned head, tail; // frames; written by the drain thread (head) and the render callback (tail), free-running
    pthread_mutex_t lock;
    pthread_cond_t room;
} g_ca;

static OSStatus ca_render(void *refcon, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *stamp,
                          UInt32 bus, UInt32 frames, AudioBufferList *buffers)
{
    (void)refcon; (void)flags; (void)stamp; (void)bus;
    float *out = (float *)buffers->mBuffers[0].mData;
    const unsigned channels = g_ca.channels;
    unsigned available = __atomic_load_n(&g_ca.head, __ATOMIC_ACQUIRE) - g_ca.tail;
    unsigned take = available < frames ? available : frames;
    for (unsigned i = 0; i < take; i++) {
        const float *source = g_ca.ring + (size_t)((g_ca.tail + i) % PORT_RING_FRAMES) * channels;
        for (unsigned c = 0; c < channels; c++)
            out[(size_t)i * channels + c] = source[c];
    }
    if (take < frames)
        memset(out + (size_t)take * channels, 0, (size_t)(frames - take) * channels * sizeof(float)); // underrun: silence
    __atomic_store_n(&g_ca.tail, g_ca.tail + take, __ATOMIC_RELEASE);
    if (pthread_mutex_trylock(&g_ca.lock) == 0) {
        pthread_cond_signal(&g_ca.room);
        pthread_mutex_unlock(&g_ca.lock);
    }
    return noErr;
}

static int ca_write(const float *frames, unsigned count)
{
    const unsigned channels = g_ca.channels;
    unsigned done = 0;
    while (done < count) {
        if (port_audio_stop_requested())
            return 0;
        unsigned used = g_ca.head - __atomic_load_n(&g_ca.tail, __ATOMIC_ACQUIRE);
        unsigned room = PORT_RING_FRAMES - used;
        if (room == 0) {
            pthread_mutex_lock(&g_ca.lock);
            // The callback only try-locks. Recheck room and shutdown every 5 ms even without a signal.
            const struct timespec timeout = {0, 5000000L};
            pthread_cond_timedwait_relative_np(&g_ca.room, &g_ca.lock, &timeout);
            pthread_mutex_unlock(&g_ca.lock);
            continue;
        }
        unsigned n = count - done < room ? count - done : room;
        for (unsigned i = 0; i < n; i++)
            memcpy(g_ca.ring + (size_t)((g_ca.head + i) % PORT_RING_FRAMES) * channels,
                   frames + (size_t)(done + i) * channels, (size_t)channels * sizeof(float));
        __atomic_store_n(&g_ca.head, g_ca.head + n, __ATOMIC_RELEASE);
        done += n;
    }
    return 1;
}

static void ca_close(void)
{
    if (g_ca.unit != 0) {
        AudioOutputUnitStop(g_ca.unit);
        AudioUnitUninitialize(g_ca.unit);
        AudioComponentInstanceDispose(g_ca.unit);
        g_ca.unit = 0;
    }
    free(g_ca.ring);
    g_ca.ring = 0;
    pthread_cond_destroy(&g_ca.room);
    pthread_mutex_destroy(&g_ca.lock);
}

static int open_coreaudio(unsigned channels, port_audio_sink *sink)
{
    AudioComponentDescription description = {
        kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, 0, 0
    };
    AudioComponent component = AudioComponentFindNext(0, &description);
    if (component == 0 || AudioComponentInstanceNew(component, &g_ca.unit) != noErr) {
        port_audio_log("port: audio: no CoreAudio output\n");
        return 0;
    }
    AudioStreamBasicDescription format;
    memset(&format, 0, sizeof(format));
    format.mSampleRate = 48000.0;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    format.mFramesPerPacket = 1;
    format.mChannelsPerFrame = channels;
    format.mBitsPerChannel = 32;
    format.mBytesPerFrame = channels * 4;
    format.mBytesPerPacket = channels * 4;
    AURenderCallbackStruct callback = {ca_render, 0};
    if (AudioUnitSetProperty(g_ca.unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof(format)) != noErr
        || AudioUnitSetProperty(g_ca.unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &callback, sizeof(callback)) != noErr
        || AudioUnitInitialize(g_ca.unit) != noErr) {
        port_audio_log("port: audio: CoreAudio refused the format\n");
        AudioComponentInstanceDispose(g_ca.unit);
        g_ca.unit = 0;
        return 0;
    }
    g_ca.channels = channels;
    g_ca.head = g_ca.tail = 0;
    g_ca.ring = (float *)calloc((size_t)PORT_RING_FRAMES * channels, sizeof(float));
    pthread_mutex_init(&g_ca.lock, 0);
    pthread_cond_init(&g_ca.room, 0);
    if (g_ca.ring == 0 || AudioOutputUnitStart(g_ca.unit) != noErr) {
        ca_close();
        return 0;
    }
    sink->name = "coreaudio";
    sink->channels = channels;
    sink->exact = 0;
    sink->write = ca_write;
    sink->close = ca_close;
    return 1;
}

int port_audio_host_open(const char *forced, unsigned channels, port_audio_sink *sink)
{
    if (forced != 0 && strcmp(forced, "coreaudio") != 0)
        port_audio_log("port: audio: unknown HALO3_AUDIO_BACKEND; using coreaudio\n");
    return open_coreaudio(channels, sink);
}
