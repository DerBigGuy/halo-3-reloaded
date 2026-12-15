// port/sdk/xhv/bot_voice.c: the bots' ears (interface: bot_voice.h).
//
// Setup, for players: turn on Settings > Audio > Microphone and Bot Voice Commands, and put two things from the Vosk
// project (https://alphacephei.com/vosk, Apache-2.0) beside halo3.ini (or name them with the variables below):
//   - the Vosk library for this system and architecture: libvosk.dll (Windows), libvosk.so (Linux),
//     libvosk.dylib (macOS; x86_64 for the default build, arm64 for --arm64)
//   - an English model folder, named voice-model (vosk-model-small-en-us-0.15, about 40 MB, is plenty)
// HALO3_VOSK_LIBRARY=<file> and HALO3_BOT_VOICE_MODEL=<folder> name them elsewhere; HALO3_BOT_VOICE_TRACE=1 logs
// each thing heard ("bot-voice: heard ..."). Missing either, the bots take no spoken orders and the log says why, once.
//
// No language model and no network. Vosk decodes against a grammar of the squad commands' own phrases
// (port_bot_command_grammar), so anything else said comes out as "[unk]", and bot_commands.c reads the words by rule.
//
// Threads, and what each owns:
//   - the capture thread (xhv_voice.c) hands each 20 ms frame here. While the game is listening (bot_voice_listen in
//     the last two seconds) and the recognizer is ready, the frames of each talk spurt the voice activity detector
//     finds go into `g_ring`, with the 200 ms before it (so the first syllable is whole), and an end mark after it.
//     Otherwise it keeps only those last 200 ms.
//   - the worker (xhv_host_worker_start) loads Vosk and the model once, then decodes what is in the ring, and puts
//     what each spurt said into `g_heard`.
//   - the game's thread calls bot_voice_listen and takes from `g_heard` (bot_voice_take).
// Both queues have one producer and one consumer and are lock-free; a full one drops the newest, as stale orders are
// worth nothing. A spurt longer than MAX_SPURT_FRAMES is talk, not a command: the rest of it is not decoded.
#include "bot_voice.h"
#include "xhv_host.h"
#include "xhv_voice.h"
#include "../online/bot_commands.h"
#include "../runtime/port_config.h"

#define FRAME XHV_VOICE_FRAME_SAMPLES
#define RING_FRAMES 256       // 5.1 s
#define PREROLL_FRAMES 10     // 200 ms
#define MAX_SPURT_FRAMES 300  // 6 s
#define HEARD_SLOTS 8
#define HEARD_BYTES 160
#define LISTEN_MS 2000u
#define PATH_BYTES 1024
#define MIN_CONFIDENCE 0.55f

// ---- Vosk's C API (vosk_api.h), loaded at run time ----

typedef struct VoskModel VoskModel;
typedef struct VoskRecognizer VoskRecognizer;

static struct {
    VoskModel *(*model_new)(const char *model_path);
    VoskRecognizer *(*recognizer_new_grm)(VoskModel *model, float sample_rate, const char *grammar);
    void (*recognizer_set_words)(VoskRecognizer *recognizer, int words);
    int (*accept_waveform_s)(VoskRecognizer *recognizer, const short *data, int length); // length in samples
    const char *(*result)(VoskRecognizer *recognizer);
    const char *(*final_result)(VoskRecognizer *recognizer);
    void (*reset)(VoskRecognizer *recognizer);
    void (*set_log_level)(int level);
} g_vosk;

static unsigned load_u(const volatile unsigned *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void store_u(volatile unsigned *p, unsigned v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

static volatile unsigned g_state;       // bot_voice_state
static volatile unsigned g_listen_until; // xhv_host_time_ms() until which the game is listening (0: never)
static volatile unsigned g_started;
static int g_trace;

// ---- the capture thread -> the worker ----

enum { k_frame_audio = 0, k_frame_end = 1 };
static short g_ring[RING_FRAMES][FRAME];
static unsigned char g_ring_kind[RING_FRAMES];
static volatile unsigned g_ring_write, g_ring_read;

static struct {
    short preroll[PREROLL_FRAMES][FRAME];
    unsigned preroll_next, preroll_count;
    int in_spurt, spurt_frames, overlong;
} g_cap; // the capture thread's own

static void copy_frame(short *to, const short *from)
{
    for (int i = 0; i < FRAME; i++)
        to[i] = from[i];
}

// 0 when the ring is full (the worker is far behind): the frame is lost.
static int ring_push(const short *pcm, unsigned char kind)
{
    unsigned write = g_ring_write, read = load_u(&g_ring_read);
    if (write - read >= RING_FRAMES)
        return 0;
    if (pcm)
        copy_frame(g_ring[write % RING_FRAMES], pcm);
    g_ring_kind[write % RING_FRAMES] = kind;
    store_u(&g_ring_write, write + 1u);
    return 1;
}

static int listening(void)
{
    unsigned until = load_u(&g_listen_until);
    return until != 0 && (int)(until - xhv_host_time_ms()) > 0 && load_u(&g_state) == BOT_VOICE_READY;
}

void bot_voice_capture_frame(const short *pcm, int talking)
{
    if (pcm == 0 || !load_u(&g_started))
        return;
    if (!listening()) {
        if (g_cap.in_spurt)
            ring_push(0, k_frame_end); // the game stopped listening mid-spurt: whatever it was, it ends here
        g_cap.in_spurt = 0;
        g_cap.overlong = 0;
    } else if (talking) {
        if (!g_cap.in_spurt) {
            // the 200 ms before the detector was sure, oldest first
            unsigned first = g_cap.preroll_next + PREROLL_FRAMES - g_cap.preroll_count;
            for (unsigned i = 0; i < g_cap.preroll_count; i++)
                ring_push(g_cap.preroll[(first + i) % PREROLL_FRAMES], k_frame_audio);
            g_cap.in_spurt = 1;
            g_cap.spurt_frames = 0;
            g_cap.overlong = 0;
        }
        if (!g_cap.overlong) {
            ring_push(pcm, k_frame_audio);
            if (++g_cap.spurt_frames >= MAX_SPURT_FRAMES) {
                g_cap.overlong = 1;
                ring_push(0, k_frame_end);
            }
        }
    } else if (g_cap.in_spurt) {
        if (!g_cap.overlong)
            ring_push(0, k_frame_end);
        g_cap.in_spurt = 0;
        g_cap.overlong = 0;
    }
    copy_frame(g_cap.preroll[g_cap.preroll_next], pcm);
    g_cap.preroll_next = (g_cap.preroll_next + 1u) % PREROLL_FRAMES;
    if (g_cap.preroll_count < PREROLL_FRAMES)
        g_cap.preroll_count++;
}

// ---- the worker -> the game ----

static char g_heard[HEARD_SLOTS][HEARD_BYTES];
static volatile unsigned g_heard_write, g_heard_read;

static void heard_push(const char *text)
{
    unsigned write = g_heard_write, read = load_u(&g_heard_read);
    if (write - read >= HEARD_SLOTS)
        return;
    char *slot = g_heard[write % HEARD_SLOTS];
    unsigned n = 0;
    for (; text[n] && n + 1 < HEARD_BYTES; n++)
        slot[n] = text[n];
    slot[n] = 0;
    store_u(&g_heard_write, write + 1u);
}

PORT_MS_ABI int bot_voice_take(char *out, unsigned capacity)
{
    unsigned read = g_heard_read, write = load_u(&g_heard_write);
    if (read == write || out == 0 || capacity == 0)
        return 0;
    const char *slot = g_heard[read % HEARD_SLOTS];
    unsigned n = 0;
    for (; slot[n] && n + 1 < capacity; n++)
        out[n] = slot[n];
    out[n] = 0;
    store_u(&g_heard_read, read + 1u);
    return 1;
}

// ---- text ----

static unsigned length_of(const char *s)
{
    unsigned n = 0;
    while (s && s[n])
        n++;
    return n;
}

static void append(char *out, unsigned capacity, const char *text)
{
    unsigned n = length_of(out);
    for (unsigned i = 0; text && text[i] && n + 1 < capacity; i++)
        out[n++] = text[i];
    out[n] = 0;
}

static void log_line(const char *a, const char *b, const char *c)
{
    char line[PATH_BYTES + 160];
    line[0] = 0;
    append(line, sizeof(line), "bot-voice: ");
    append(line, sizeof(line), a);
    append(line, sizeof(line), b);
    append(line, sizeof(line), c);
    append(line, sizeof(line), "\n");
    xhv_host_log(line);
}

// The string value of `key` in Vosk's JSON ({"result": [...], "text": "follow me"}), into `out`.
static int json_text(const char *json, const char *key, char *out, unsigned capacity)
{
    out[0] = 0;
    unsigned key_length = length_of(key);
    for (const char *p = json; p && *p; p++) {
        if (*p != '"')
            continue;
        unsigned i = 0;
        while (i < key_length && p[1 + i] == key[i])
            i++;
        if (i != key_length || p[1 + i] != '"')
            continue;
        const char *v = p + 2 + key_length;
        while (*v == ' ' || *v == ':' || *v == '\t' || *v == '\n' || *v == '\r')
            v++;
        if (*v != '"')
            return 0;
        v++;
        unsigned n = 0;
        while (*v && *v != '"' && n + 1 < capacity) {
            if (*v == '\\' && v[1])
                v++;
            out[n++] = *v++;
        }
        out[n] = 0;
        return 1;
    }
    return 0;
}

// The mean of the words' "conf" values (Vosk's per-word confidence, with words on), or 1 when there are none.
static float json_confidence(const char *json)
{
    float sum = 0.0f;
    int count = 0;
    for (const char *p = json; p && *p; p++) {
        if (p[0] != '"' || p[1] != 'c' || p[2] != 'o' || p[3] != 'n' || p[4] != 'f' || p[5] != '"')
            continue;
        const char *v = p + 6;
        while (*v == ' ' || *v == ':')
            v++;
        float value = 0.0f, scale = 0.0f;
        for (; (*v >= '0' && *v <= '9') || *v == '.'; v++) {
            if (*v == '.') {
                scale = 0.1f;
            } else if (scale > 0.0f) {
                value += (float)(*v - '0') * scale;
                scale *= 0.1f;
            } else {
                value = value * 10.0f + (float)(*v - '0');
            }
        }
        sum += value;
        count++;
    }
    return count ? sum / (float)count : 1.0f;
}

static void take_result(const char *json)
{
    char text[HEARD_BYTES];
    if (json == 0 || !json_text(json, "text", text, sizeof(text)) || text[0] == 0)
        return;
    float confidence = json_confidence(json);
    if (g_trace)
        log_line("heard \"", text, confidence >= MIN_CONFIDENCE ? "\"" : "\" (unsure: left alone)");
    if (confidence < MIN_CONFIDENCE)
        return;
    port_bot_command command;
    if (port_bot_command_parse(text, &command))
        heard_push(text);
}

// ---- the worker ----

// The folder halo3.ini is in (the game's own folder, or its data folder), with its separator; "" when none.
static void game_folder(char *out, unsigned capacity)
{
    out[0] = 0;
    const char *ini = port_config_path();
    unsigned end = 0;
    for (unsigned i = 0; ini && ini[i]; i++) {
        if (ini[i] == '/' || ini[i] == '\\')
            end = i + 1;
    }
    for (unsigned i = 0; i < end && i + 1 < capacity; i++)
        out[i] = ini[i];
    out[end < capacity ? end : capacity - 1] = 0;
}

static int load_library(const char *folder)
{
#if defined(_WIN32)
    static const char k_file[] = "libvosk.dll";
    static const char *const k_system[] = { "libvosk.dll", "vosk.dll" };
#elif defined(__APPLE__)
    static const char k_file[] = "libvosk.dylib";
    static const char *const k_system[] = { "@executable_path/lib/libvosk.dylib",
        "@executable_path/../Frameworks/libvosk.dylib", "/opt/homebrew/lib/libvosk.dylib", "/usr/local/lib/libvosk.dylib",
        "libvosk.dylib" };
#else
    static const char k_file[] = "libvosk.so";
    static const char *const k_system[] = { "libvosk.so" };
#endif
    char beside[PATH_BYTES];
    beside[0] = 0;
    if (folder[0]) {
        append(beside, sizeof(beside), folder);
        append(beside, sizeof(beside), k_file);
    }
    const char *named = xhv_host_getenv("HALO3_VOSK_LIBRARY");
    const char *names[8];
    unsigned count = 0;
    if (named && named[0])
        names[count++] = named;
    if (beside[0])
        names[count++] = beside;
    for (unsigned i = 0; i < sizeof(k_system) / sizeof(k_system[0]) && count < 8; i++)
        names[count++] = k_system[i];
    void *library = xhv_host_library_open(names, count);
    if (library == 0) {
        log_line("no Vosk library (", k_file, " beside halo3.ini, or HALO3_VOSK_LIBRARY): the bots take no spoken orders");
        return 0;
    }
    *(void **)&g_vosk.model_new = xhv_host_library_symbol(library, "vosk_model_new");
    *(void **)&g_vosk.recognizer_new_grm = xhv_host_library_symbol(library, "vosk_recognizer_new_grm");
    *(void **)&g_vosk.recognizer_set_words = xhv_host_library_symbol(library, "vosk_recognizer_set_words");
    *(void **)&g_vosk.accept_waveform_s = xhv_host_library_symbol(library, "vosk_recognizer_accept_waveform_s");
    *(void **)&g_vosk.result = xhv_host_library_symbol(library, "vosk_recognizer_result");
    *(void **)&g_vosk.final_result = xhv_host_library_symbol(library, "vosk_recognizer_final_result");
    *(void **)&g_vosk.reset = xhv_host_library_symbol(library, "vosk_recognizer_reset");
    *(void **)&g_vosk.set_log_level = xhv_host_library_symbol(library, "vosk_set_log_level");
    if (!g_vosk.model_new || !g_vosk.recognizer_new_grm || !g_vosk.accept_waveform_s || !g_vosk.result ||
        !g_vosk.final_result || !g_vosk.reset)
    {
        log_line("the Vosk library is missing functions this needs (an old version?): ", "",
            "the bots take no spoken orders");
        return 0;
    }
    return 1;
}

static VoskModel *load_model(const char *folder)
{
    const char *named = xhv_host_getenv("HALO3_BOT_VOICE_MODEL");
    char paths[3][PATH_BYTES];
    unsigned count = 0;
    if (named && named[0]) {
        paths[count][0] = 0;
        append(paths[count++], PATH_BYTES, named);
    }
    if (folder[0]) {
        paths[count][0] = 0;
        append(paths[count], PATH_BYTES, folder);
        append(paths[count++], PATH_BYTES, "voice-model");
        paths[count][0] = 0;
        append(paths[count], PATH_BYTES, folder);
        append(paths[count++], PATH_BYTES, "vosk-model-small-en-us-0.15");
    }
    for (unsigned i = 0; i < count; i++) {
        VoskModel *model = g_vosk.model_new(paths[i]);
        if (model) {
            log_line("speech model ", paths[i], "");
            return model;
        }
    }
    log_line("no speech model (a Vosk model folder named voice-model beside halo3.ini, or HALO3_BOT_VOICE_MODEL)", "",
        ": the bots take no spoken orders");
    return 0;
}

static void worker_main(void)
{
    char folder[PATH_BYTES];
    game_folder(folder, sizeof(folder));
    if (!load_library(folder)) {
        store_u(&g_state, BOT_VOICE_UNAVAILABLE);
        return;
    }
    if (g_vosk.set_log_level)
        g_vosk.set_log_level(-1); // Kaldi's progress lines off; errors still show
    VoskModel *model = load_model(folder);
    VoskRecognizer *recognizer = model ? g_vosk.recognizer_new_grm(model, (float)XHV_VOICE_RATE,
        port_bot_command_grammar()) : 0;
    if (recognizer == 0) {
        if (model)
            log_line("Vosk could not make a recognizer for the commands (the model needs to be one that takes a ",
                "grammar, such as a small model)", ": the bots take no spoken orders");
        store_u(&g_state, BOT_VOICE_UNAVAILABLE);
        return;
    }
    if (g_vosk.recognizer_set_words)
        g_vosk.recognizer_set_words(recognizer, 1); // per-word confidence
    log_line("listening for squad commands", "", "");
    store_u(&g_state, BOT_VOICE_READY);

    int in_spurt = 0;
    for (;;) {
        unsigned read = g_ring_read, write = load_u(&g_ring_write);
        if (read == write) {
            xhv_host_sleep_ms(10);
            continue;
        }
        unsigned slot = read % RING_FRAMES;
        if (g_ring_kind[slot] == k_frame_audio) {
            in_spurt = 1;
            // 1: Vosk heard the speaker stop (a pause inside the spurt): what came before it is one utterance
            if (g_vosk.accept_waveform_s(recognizer, g_ring[slot], FRAME) == 1)
                take_result(g_vosk.result(recognizer));
        } else if (in_spurt) {
            take_result(g_vosk.final_result(recognizer));
            g_vosk.reset(recognizer);
            in_spurt = 0;
        }
        store_u(&g_ring_read, read + 1u);
    }
}

PORT_MS_ABI void bot_voice_listen(void)
{
    unsigned now = xhv_host_time_ms();
    unsigned until = now + LISTEN_MS;
    store_u(&g_listen_until, until ? until : 1u);
    if (load_u(&g_started))
        return;
    store_u(&g_started, 1u);
    g_trace = xhv_host_getenv("HALO3_BOT_VOICE_TRACE") && xhv_host_getenv("HALO3_BOT_VOICE_TRACE")[0] == '1';
    if (xhv_voice_headset_mask() == 0)
        log_line("Bot Voice Commands is on but no microphone is open (Settings > Audio > Microphone)", "", "");
    store_u(&g_state, BOT_VOICE_LOADING);
    if (!xhv_host_worker_start(worker_main)) {
        log_line("no thread for the speech recognizer", "", ": the bots take no spoken orders");
        store_u(&g_state, BOT_VOICE_UNAVAILABLE);
    }
}

PORT_MS_ABI int bot_voice_state(void) { return (int)load_u(&g_state); }
