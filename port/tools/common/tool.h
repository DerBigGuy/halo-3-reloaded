// port/tools/common/tool.h: the small runtime the port's offline tools share (xiso, xex2pe, png2ico, datagen, stubgen,
// shaderpack, xenos_spirv). C++17 without the C++ standard library or exceptions: the Windows tools are built against
// the MinGW-w64 C runtime alone (port/build/container/build.sh), and every tool builds the same on Windows, Linux and
// macOS. What it provides:
//   - Str (a byte string that need not be NUL-terminated) and its operations, Buf (a growing byte buffer / string
//     builder), Array<T> and Map<K, V> for trivially copyable types, all bounds-checked (an out-of-range index stops the
//     tool with a message instead of reading past the end);
//   - fmt: printf-style formatting with type-checked arguments (%d %u %x %X %c %s %v %f %%, flags 0 and -, a width and
//     a precision);
//   - tool_sort: the sort the tools' outputs were defined with (a smoothsort: equal elements keep the order it gives
//     them, which a pack's tables can depend on);
//   - files, directories, UTF-8 arguments and paths on Windows, threads, atomics, child processes, time, hashes
//     (FNV-1a, CRC-32, XXH3-128).
// Memory: the tools are short-lived; what outlives a step is allocated with mem_alloc and mostly never freed. Each
// thread also has a temporary arena (temp_alloc, temp_reset) for the many short strings a step formats.
//
// The order of evaluation of a call's arguments is unspecified in C++ (clang targeting the Microsoft ABI and GCC
// evaluate them right to left, clang elsewhere left to right). Code whose output depends on the order of its side
// effects (the shader translators allocate ids as they emit) evaluates such arguments into locals first: at most one
// argument of a call may have a side effect another argument's value depends on.
#ifndef PORT_TOOLS_COMMON_TOOL_H
#define PORT_TOOLS_COMMON_TOOL_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
extern char **environ;
#endif

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef ptrdiff_t isize;

template <typename T> static inline T tmin(T a, T b) { return b < a ? b : a; }
template <typename T> static inline T tmax(T a, T b) { return a < b ? b : a; }
template <typename T> static inline void tswap(T &a, T &b) { T t = a; a = b; b = t; }

#if defined(__GNUC__) || defined(__clang__)
#define TOOL_NORETURN __attribute__((noreturn))
#else
#define TOOL_NORETURN
#endif

TOOL_NORETURN static inline void tool_panic(const char *what) {
    fputs("tool: internal error: ", stderr);
    fputs(what, stderr);
    fputc('\n', stderr);
    fflush(stderr);
    abort();
}

#define TOOL_CHECK(cond, what) do { if (!(cond)) tool_panic(what); } while (0)

// ---- memory ----

static inline void *mem_alloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) tool_panic("out of memory");
    return p;
}
static inline void *mem_zalloc(size_t n) {
    void *p = calloc(1, n ? n : 1);
    if (!p) tool_panic("out of memory");
    return p;
}
static inline void *mem_realloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) tool_panic("out of memory");
    return q;
}

// The temporary arena of this thread: blocks that temp_reset releases all at once.
struct Temp_Block {
    Temp_Block *next;
    size_t size, used;
};
// one arena per thread for the whole program (an inline variable: every translation unit shares it, so one
// temp_reset releases what any of them allocated)
inline thread_local Temp_Block *g_temp_head;

static inline void *temp_alloc(size_t n) {
    n = (n + 15) & ~(size_t)15;
    Temp_Block *b = g_temp_head;
    if (!b || b->size - b->used < n) {
        size_t size = n > (1u << 20) ? n : (1u << 20);
        Temp_Block *nb = (Temp_Block *)mem_alloc(sizeof(Temp_Block) + 16 + size);
        nb->next = b;
        nb->size = size;
        nb->used = 0;
        g_temp_head = nb;
        b = nb;
    }
    u8 *base = (u8 *)(((uintptr_t)(b + 1) + 15) & ~(uintptr_t)15);
    void *p = base + b->used;
    b->used += n;
    return p;
}
static inline void temp_reset() {
    Temp_Block *b = g_temp_head;
    while (b) {
        Temp_Block *next = b->next;
        free(b);
        b = next;
    }
    g_temp_head = nullptr;
}

// ---- strings ----

struct Str {
    const char *p;
    isize n;
};

static inline Str S(const char *c) { return Str{c, c ? (isize)strlen(c) : 0}; }
static inline Str str_of(const void *p, isize n) { return Str{(const char *)p, n}; }
static inline bool str_eq(Str a, Str b) { return a.n == b.n && (a.n == 0 || memcmp(a.p, b.p, (size_t)a.n) == 0); }
static inline bool str_eq(Str a, const char *b) { return str_eq(a, S(b)); }
// byte order, then length (Odin's string comparison)
static inline int str_cmp(Str a, Str b) {
    isize n = a.n < b.n ? a.n : b.n;
    int c = n ? memcmp(a.p, b.p, (size_t)n) : 0;
    if (c != 0) return c < 0 ? -1 : 1;
    return a.n < b.n ? -1 : (a.n > b.n ? 1 : 0);
}
static inline bool str_lt(Str a, Str b) { return str_cmp(a, b) < 0; }
static inline char str_at(Str s, isize i) {
    TOOL_CHECK(i >= 0 && i < s.n, "string index out of range");
    return s.p[i];
}
static inline u8 str_byte(Str s, isize i) { return (u8)str_at(s, i); }
static inline Str str_sub(Str s, isize lo, isize hi) {
    TOOL_CHECK(lo >= 0 && lo <= hi && hi <= s.n, "string slice out of range");
    return Str{s.p + lo, hi - lo};
}
static inline Str str_from(Str s, isize lo) { return str_sub(s, lo, s.n); }
static inline Str str_to(Str s, isize hi) { return str_sub(s, 0, hi); }
static inline bool str_has_prefix(Str s, Str p) { return s.n >= p.n && memcmp(s.p, p.p, (size_t)p.n) == 0; }
static inline bool str_has_prefix(Str s, const char *p) { return str_has_prefix(s, S(p)); }
static inline bool str_has_suffix(Str s, Str p) { return s.n >= p.n && memcmp(s.p + s.n - p.n, p.p, (size_t)p.n) == 0; }
static inline bool str_has_suffix(Str s, const char *p) { return str_has_suffix(s, S(p)); }
static inline isize str_index(Str s, Str sub) {
    if (sub.n == 0) return 0;
    for (isize i = 0; i + sub.n <= s.n; i++)
        if (s.p[i] == sub.p[0] && memcmp(s.p + i, sub.p, (size_t)sub.n) == 0) return i;
    return -1;
}
static inline isize str_index(Str s, const char *sub) { return str_index(s, S(sub)); }
static inline isize str_last_index(Str s, Str sub) {
    if (sub.n == 0) return s.n;
    for (isize i = s.n - sub.n; i >= 0; i--)
        if (memcmp(s.p + i, sub.p, (size_t)sub.n) == 0) return i;
    return -1;
}
static inline isize str_last_index(Str s, const char *sub) { return str_last_index(s, S(sub)); }
static inline isize str_index_byte(Str s, char c) {
    for (isize i = 0; i < s.n; i++) if (s.p[i] == c) return i;
    return -1;
}
static inline isize str_last_index_byte(Str s, char c) {
    for (isize i = s.n - 1; i >= 0; i--) if (s.p[i] == c) return i;
    return -1;
}
static inline isize str_last_index_any(Str s, const char *chars) {
    for (isize i = s.n - 1; i >= 0; i--) if (strchr(chars, s.p[i]) && s.p[i]) return i;
    return -1;
}
static inline bool str_contains(Str s, Str sub) { return str_index(s, sub) >= 0; }
static inline bool str_contains(Str s, const char *sub) { return str_index(s, sub) >= 0; }
static inline bool str_contains_any(Str s, const char *chars) {
    for (isize i = 0; i < s.n; i++) if (s.p[i] && strchr(chars, s.p[i])) return true;
    return false;
}
// Unicode white space as Odin's strings.is_space: \t \n \v \f \r, space, U+0085, U+00A0
static inline isize str_space_at(Str s, isize i) {
    u8 c = (u8)s.p[i];
    if (c == ' ' || (c >= '\t' && c <= '\r')) return 1;
    if (c == 0xc2 && i + 1 < s.n && ((u8)s.p[i + 1] == 0x85 || (u8)s.p[i + 1] == 0xa0)) return 2;
    return 0;
}
static inline isize str_space_before(Str s, isize end) {
    u8 c = (u8)s.p[end - 1];
    if (c == ' ' || (c >= '\t' && c <= '\r')) return 1;
    if (end >= 2 && (u8)s.p[end - 2] == 0xc2 && (c == 0x85 || c == 0xa0)) return 2;
    return 0;
}
static inline Str str_trim_left_space(Str s) {
    isize i = 0, k;
    while (i < s.n && (k = str_space_at(s, i)) != 0) i += k;
    return Str{s.p + i, s.n - i};
}
static inline Str str_trim_right_space(Str s) {
    isize e = s.n, k;
    while (e > 0 && (k = str_space_before(s, e)) != 0) e -= k;
    return Str{s.p, e};
}
static inline Str str_trim_space(Str s) { return str_trim_right_space(str_trim_left_space(s)); }
// strip any of `chars` (ASCII) from the right / both ends
static inline Str str_trim_right(Str s, const char *chars) {
    isize e = s.n;
    while (e > 0 && s.p[e - 1] && strchr(chars, s.p[e - 1])) e--;
    return Str{s.p, e};
}
static inline Str str_trim(Str s, const char *chars) {
    isize i = 0;
    while (i < s.n && s.p[i] && strchr(chars, s.p[i])) i++;
    return str_trim_right(Str{s.p + i, s.n - i}, chars);
}
static inline Str str_trim_prefix(Str s, Str p) { return str_has_prefix(s, p) ? Str{s.p + p.n, s.n - p.n} : s; }
static inline Str str_trim_prefix(Str s, const char *p) { return str_trim_prefix(s, S(p)); }
static inline Str str_trim_suffix(Str s, Str p) { return str_has_suffix(s, p) ? Str{s.p, s.n - p.n} : s; }
static inline Str str_trim_suffix(Str s, const char *p) { return str_trim_suffix(s, S(p)); }

// a heap copy, NUL-terminated (the terminator is not part of the string)
static inline Str str_clone(Str s) {
    char *p = (char *)mem_alloc((size_t)s.n + 1);
    if (s.n) memcpy(p, s.p, (size_t)s.n);
    p[s.n] = 0;
    return Str{p, s.n};
}
static inline Str str_temp_clone(Str s) {
    char *p = (char *)temp_alloc((size_t)s.n + 1);
    if (s.n) memcpy(p, s.p, (size_t)s.n);
    p[s.n] = 0;
    return Str{p, s.n};
}
// a NUL-terminated copy for C APIs (temporary)
static inline const char *str_cstr(Str s) { return str_temp_clone(s).p; }
// the text up to the first NUL of a byte range (a C string inside a buffer)
static inline Str str_until_nul(const void *p, isize max) {
    const char *c = (const char *)p;
    isize n = 0;
    while (n < max && c[n]) n++;
    return Str{c, n};
}

// ---- arrays ----

template <typename T> struct Slice {
    T *data;
    isize len;
    T &operator[](isize i) const {
        TOOL_CHECK(i >= 0 && i < len, "slice index out of range");
        return data[i];
    }
    T *begin() const { return data; }
    T *end() const { return data + len; }
};

template <typename T> struct Array {
    T *data;
    isize len, cap;

    T &operator[](isize i) const {
        TOOL_CHECK(i >= 0 && i < len, "array index out of range");
        return data[i];
    }
    T *begin() const { return data; }
    T *end() const { return data + len; }
    Slice<T> slice() const { return Slice<T>{data, len}; }
    void reserve(isize n) {
        static_assert(__is_trivially_copyable(T), "Array holds trivially copyable types");
        if (n <= cap) return;
        isize c = cap ? cap : 8;
        while (c < n) c *= 2;
        data = (T *)mem_realloc(data, (size_t)c * sizeof(T));
        cap = c;
    }
    T &push(const T &v) {
        if (len == cap) {
            T copy = v; // v may live in this array
            reserve(len + 1);
            data[len] = copy;
        } else {
            data[len] = v;
        }
        return data[len++];
    }
    void append(const T *v, isize n) {
        if (n <= 0) return;
        reserve(len + n);
        memmove(data + len, v, (size_t)n * sizeof(T));
        len += n;
    }
    void append(Slice<T> s) { append(s.data, s.len); }
    void append(const Array<T> &a) { append(a.data, a.len); }
    // grows with zeroed elements or shrinks
    void resize(isize n) {
        reserve(n);
        if (n > len) memset((void *)(data + len), 0, (size_t)(n - len) * sizeof(T));
        len = n;
    }
    void clear() { len = 0; }
    T pop() {
        TOOL_CHECK(len > 0, "pop of an empty array");
        return data[--len];
    }
    T &last() const { return (*this)[len - 1]; }
    void free_all() {
        free(data);
        data = nullptr;
        len = cap = 0;
    }
};

template <typename T> static inline bool slice_equal(const T *a, isize an, const T *b, isize bn) {
    return an == bn && (an == 0 || memcmp(a, b, (size_t)an * sizeof(T)) == 0);
}
template <typename T> static inline bool array_contains(const Array<T> &a, const T &v) {
    for (isize i = 0; i < a.len; i++) if (memcmp(&a.data[i], &v, sizeof(T)) == 0) return true;
    return false;
}

// ---- byte buffer / string builder ----

struct Buf {
    Array<u8> b;
    void byte(u8 c) { b.push(c); }
    void bytes(const void *p, isize n) { b.append((const u8 *)p, n); }
    void str(Str s) { bytes(s.p, s.n); }
    void str(const char *s) { str(S(s)); }
    void put16(u16 v) {
        u8 x[2] = {(u8)v, (u8)(v >> 8)};
        bytes(x, 2);
    }
    void put32(u32 v) {
        u8 x[4] = {(u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
        bytes(x, 4);
    }
    void align4() { while (b.len % 4 != 0) byte(0); }
    isize len() const { return b.len; }
    Str view() const { return Str{(const char *)b.data, b.len}; }
    // a heap copy of the contents, NUL-terminated
    Str to_str() const { return str_clone(view()); }
};

// ---- maps ----

static inline u64 hash_bytes(const void *p, size_t n) {
    // FNV-1a 64 with a final mix (the map's own hash, not part of any output)
    u64 h = 0xcbf29ce484222325ull;
    const u8 *b = (const u8 *)p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    h ^= h >> 31;
    h *= 0x7fb5d329728ea185ull;
    h ^= h >> 27;
    return h;
}
template <typename K> struct Map_Key {
    static u64 hash(const K &k) { return hash_bytes(&k, sizeof(K)); }
    static bool eq(const K &a, const K &b) { return memcmp(&a, &b, sizeof(K)) == 0; }
};
template <> struct Map_Key<Str> {
    static u64 hash(const Str &k) { return hash_bytes(k.p, (size_t)k.n); }
    static bool eq(const Str &a, const Str &b) { return str_eq(a, b); }
};

// Open addressing with linear probing. Keys must have no padding bytes (they are hashed and compared as bytes), except
// Str (by content). Iteration order is the slot order: nothing that iterates a map may depend on it.
template <typename K, typename V> struct Map {
    struct Slot {
        K key;
        V value;
        u8 used;
    };
    Slot *slots;
    isize cap, count;

    void grow() {
        isize nc = cap ? cap * 2 : 16;
        Slot *old = slots;
        isize oc = cap;
        slots = (Slot *)mem_zalloc((size_t)nc * sizeof(Slot));
        cap = nc;
        count = 0;
        for (isize i = 0; i < oc; i++)
            if (old[i].used) *insert_slot(old[i].key) = old[i].value;
        free(old);
    }
    V *insert_slot(const K &k) {
        if ((count + 1) * 4 > cap * 3) grow();
        isize m = cap - 1, i = (isize)(Map_Key<K>::hash(k) & (u64)m);
        while (slots[i].used) {
            if (Map_Key<K>::eq(slots[i].key, k)) return &slots[i].value;
            i = (i + 1) & m;
        }
        slots[i].used = 1;
        slots[i].key = k;
        memset((void *)&slots[i].value, 0, sizeof(V));
        count++;
        return &slots[i].value;
    }
    V *find(const K &k) const {
        if (!cap) return nullptr;
        isize m = cap - 1, i = (isize)(Map_Key<K>::hash(k) & (u64)m);
        while (slots[i].used) {
            if (Map_Key<K>::eq(slots[i].key, k)) return &slots[i].value;
            i = (i + 1) & m;
        }
        return nullptr;
    }
    bool has(const K &k) const { return find(k) != nullptr; }
    // the value of k, inserted zeroed when absent
    V &operator[](const K &k) { return *insert_slot(k); }
    void set(const K &k, const V &v) { *insert_slot(k) = v; }
    // the value or `fallback`
    V get(const K &k, V fallback = V()) const {
        V *v = find(k);
        return v ? *v : fallback;
    }
    isize len() const { return count; }
    template <typename F> void each(F f) const {
        for (isize i = 0; i < cap; i++) if (slots[i].used) f(slots[i].key, slots[i].value);
    }
    void free_all() {
        free(slots);
        slots = nullptr;
        cap = count = 0;
    }
};

// ---- formatting ----

struct Fmt_Arg {
    enum Kind : u8 { Int, Uint, Float, String, Bool, Char } kind;
    union {
        i64 i;
        u64 u;
        double f;
        Str s;
        bool b;
    };
};
static inline Fmt_Arg fmt_arg(int v) { Fmt_Arg a; a.kind = Fmt_Arg::Int; a.i = v; return a; }
static inline Fmt_Arg fmt_arg(long v) { Fmt_Arg a; a.kind = Fmt_Arg::Int; a.i = v; return a; }
static inline Fmt_Arg fmt_arg(long long v) { Fmt_Arg a; a.kind = Fmt_Arg::Int; a.i = v; return a; }
static inline Fmt_Arg fmt_arg(short v) { Fmt_Arg a; a.kind = Fmt_Arg::Int; a.i = v; return a; }
static inline Fmt_Arg fmt_arg(signed char v) { Fmt_Arg a; a.kind = Fmt_Arg::Int; a.i = v; return a; }
static inline Fmt_Arg fmt_arg(unsigned v) { Fmt_Arg a; a.kind = Fmt_Arg::Uint; a.u = v; return a; }
static inline Fmt_Arg fmt_arg(unsigned long v) { Fmt_Arg a; a.kind = Fmt_Arg::Uint; a.u = v; return a; }
static inline Fmt_Arg fmt_arg(unsigned long long v) { Fmt_Arg a; a.kind = Fmt_Arg::Uint; a.u = v; return a; }
static inline Fmt_Arg fmt_arg(unsigned short v) { Fmt_Arg a; a.kind = Fmt_Arg::Uint; a.u = v; return a; }
static inline Fmt_Arg fmt_arg(unsigned char v) { Fmt_Arg a; a.kind = Fmt_Arg::Uint; a.u = v; return a; }
static inline Fmt_Arg fmt_arg(char v) { Fmt_Arg a; a.kind = Fmt_Arg::Char; a.u = (u8)v; return a; }
static inline Fmt_Arg fmt_arg(bool v) { Fmt_Arg a; a.kind = Fmt_Arg::Bool; a.b = v; return a; }
static inline Fmt_Arg fmt_arg(double v) { Fmt_Arg a; a.kind = Fmt_Arg::Float; a.f = v; return a; }
static inline Fmt_Arg fmt_arg(float v) { Fmt_Arg a; a.kind = Fmt_Arg::Float; a.f = v; return a; }
static inline Fmt_Arg fmt_arg(Str v) { Fmt_Arg a; a.kind = Fmt_Arg::String; a.s = v; return a; }
static inline Fmt_Arg fmt_arg(const char *v) { Fmt_Arg a; a.kind = Fmt_Arg::String; a.s = S(v); return a; }
static inline Fmt_Arg fmt_arg(char *v) { Fmt_Arg a; a.kind = Fmt_Arg::String; a.s = S(v); return a; }

static inline void fmt_pad(Buf *out, isize n, char c) { while (n-- > 0) out->byte((u8)c); }

static inline void fmt_emit(Buf *out, const char *body, isize n, int width, bool left, bool zero, bool sign_first) {
    isize pad = width > n ? width - n : 0;
    if (left) {
        out->bytes(body, n);
        fmt_pad(out, pad, ' ');
    } else if (zero) {
        if (sign_first && n > 0 && (body[0] == '-' || body[0] == '+')) {
            out->byte((u8)body[0]);
            fmt_pad(out, pad, '0');
            out->bytes(body + 1, n - 1);
        } else {
            fmt_pad(out, pad, '0');
            out->bytes(body, n);
        }
    } else {
        fmt_pad(out, pad, ' ');
        out->bytes(body, n);
    }
}

// The formatter behind fmt / sb_fmt. Verbs: %d %i (signed / unsigned decimal), %u, %x / %X (hex, as the value's
// unsigned bits), %c (a byte), %s / %v (a string; %v of a number is %d, of a bool true / false), %f (with %.Nf), %%.
static inline void fmt_v(Buf *out, const char *f, const Fmt_Arg *args, int nargs) {
    int ai = 0;
    for (const char *c = f; *c; c++) {
        if (*c != '%') {
            out->byte((u8)*c);
            continue;
        }
        c++;
        if (*c == '%') {
            out->byte('%');
            continue;
        }
        bool left = false, zero = false;
        for (;; c++) {
            if (*c == '-') left = true;
            else if (*c == '0') zero = true;
            else break;
        }
        int width = 0, prec = -1;
        while (*c >= '0' && *c <= '9') width = width * 10 + (*c++ - '0');
        if (*c == '.') {
            prec = 0;
            c++;
            while (*c >= '0' && *c <= '9') prec = prec * 10 + (*c++ - '0');
        }
        char verb = *c;
        if (!verb) tool_panic("format string ends in a verb");
        if (ai >= nargs) tool_panic("format string has more verbs than arguments");
        const Fmt_Arg &a = args[ai++];
        char tmp[128];
        int n = 0;
        switch (verb) {
        case 'd': case 'i': case 'u': case 'v':
            if (a.kind == Fmt_Arg::String) {
                Str s = a.s;
                if (prec >= 0 && s.n > prec) s.n = prec;
                fmt_emit(out, s.p, s.n, width, left, false, false);
                continue;
            }
            if (a.kind == Fmt_Arg::Bool) {
                const char *t = a.b ? "true" : "false";
                fmt_emit(out, t, (isize)strlen(t), width, left, false, false);
                continue;
            }
            if (a.kind == Fmt_Arg::Float) {
                n = snprintf(tmp, sizeof tmp, "%.*f", prec >= 0 ? prec : 6, a.f);
                fmt_emit(out, tmp, n, width, left, zero, true);
                continue;
            }
            if (a.kind == Fmt_Arg::Int) n = snprintf(tmp, sizeof tmp, "%lld", (long long)a.i);
            else n = snprintf(tmp, sizeof tmp, "%llu", (unsigned long long)a.u);
            fmt_emit(out, tmp, n, width, left, zero, true);
            continue;
        case 'x': case 'X': {
            u64 v = a.kind == Fmt_Arg::Int ? (u64)a.i : a.u;
            if (a.kind == Fmt_Arg::Int && a.i < 0) {
                // Odin prints a negative value as -hex of its magnitude
                n = snprintf(tmp, sizeof tmp, verb == 'x' ? "-%llx" : "-%llX", (unsigned long long)(0 - v));
            } else {
                n = snprintf(tmp, sizeof tmp, verb == 'x' ? "%llx" : "%llX", (unsigned long long)v);
            }
            fmt_emit(out, tmp, n, width, left, zero, true);
            continue;
        }
        case 'c':
            tmp[0] = (char)(a.kind == Fmt_Arg::Int ? (u8)a.i : (u8)a.u);
            fmt_emit(out, tmp, 1, width, left, false, false);
            continue;
        case 's':
            if (a.kind != Fmt_Arg::String) tool_panic("%s of a value that is not a string");
            {
                Str s = a.s;
                if (prec >= 0 && s.n > prec) s.n = prec;
                fmt_emit(out, s.p, s.n, width, left, false, false);
            }
            continue;
        case 'f':
            n = snprintf(tmp, sizeof tmp, "%.*f", prec >= 0 ? prec : 6,
                         a.kind == Fmt_Arg::Float ? a.f : a.kind == Fmt_Arg::Int ? (double)a.i : (double)a.u);
            fmt_emit(out, tmp, n, width, left, zero, true);
            continue;
        default:
            tool_panic("unknown format verb");
        }
    }
    if (ai != nargs) tool_panic("format string has fewer verbs than arguments");
}

template <typename... A> static inline void sb_fmt(Buf *out, const char *f, const A &...a) {
    Fmt_Arg args[sizeof...(A) + 1] = {fmt_arg(a)...};
    fmt_v(out, f, args, (int)sizeof...(A));
}
// a temporary string (this thread's arena)
template <typename... A> static inline Str tfmt(const char *f, const A &...a) {
    Buf b = {};
    sb_fmt(&b, f, a...);
    Str s = str_temp_clone(b.view());
    b.b.free_all();
    return s;
}
// a heap string
template <typename... A> static inline Str afmt(const char *f, const A &...a) {
    Buf b = {};
    sb_fmt(&b, f, a...);
    Str s = str_clone(b.view());
    b.b.free_all();
    return s;
}

static inline void out_write(FILE *f, Str s) {
    if (s.n) fwrite(s.p, 1, (size_t)s.n, f);
}
template <typename... A> static inline void printf_to(FILE *f, const char *fmt, const A &...a) {
    Buf b = {};
    sb_fmt(&b, fmt, a...);
    out_write(f, b.view());
    b.b.free_all();
}
// stdout / stderr; the *ln forms add a newline
template <typename... A> static inline void outf(const char *f, const A &...a) { printf_to(stdout, f, a...); }
template <typename... A> static inline void outfln(const char *f, const A &...a) {
    printf_to(stdout, f, a...);
    fputc('\n', stdout);
}
template <typename... A> static inline void errf(const char *f, const A &...a) { printf_to(stderr, f, a...); }
template <typename... A> static inline void errfln(const char *f, const A &...a) {
    printf_to(stderr, f, a...);
    fputc('\n', stderr);
}
static inline void out_flush() { fflush(stdout); }

static inline Str str_concat(Str a, Str b) {
    char *p = (char *)mem_alloc((size_t)(a.n + b.n) + 1);
    if (a.n) memcpy(p, a.p, (size_t)a.n);
    if (b.n) memcpy(p + a.n, b.p, (size_t)b.n);
    p[a.n + b.n] = 0;
    return Str{p, a.n + b.n};
}
static inline Str str_concat(Str a, Str b, Str c) {
    Buf x = {};
    x.str(a);
    x.str(b);
    x.str(c);
    Str s = x.to_str();
    x.b.free_all();
    return s;
}
static inline Str str_upper(Str s) {
    char *p = (char *)mem_alloc((size_t)s.n + 1);
    for (isize i = 0; i < s.n; i++) p[i] = (s.p[i] >= 'a' && s.p[i] <= 'z') ? (char)(s.p[i] - 32) : s.p[i];
    p[s.n] = 0;
    return Str{p, s.n};
}
static inline Str str_replace_all(Str s, Str old, Str with) {
    if (old.n == 0) return str_clone(s);
    Buf b = {};
    isize i = 0;
    while (i < s.n) {
        if (i + old.n <= s.n && memcmp(s.p + i, old.p, (size_t)old.n) == 0) {
            b.str(with);
            i += old.n;
        } else {
            b.byte((u8)s.p[i++]);
        }
    }
    Str r = b.to_str();
    b.b.free_all();
    return r;
}
// Odin's strings.split: every piece between separators (an empty input gives one empty piece)
static inline Array<Str> str_split(Str s, Str sep) {
    Array<Str> out = {};
    if (sep.n == 0) tool_panic("split with an empty separator");
    isize start = 0;
    for (isize i = 0; i + sep.n <= s.n;) {
        if (memcmp(s.p + i, sep.p, (size_t)sep.n) == 0) {
            out.push(Str{s.p + start, i - start});
            i += sep.n;
            start = i;
        } else {
            i++;
        }
    }
    out.push(Str{s.p + start, s.n - start});
    return out;
}
static inline Array<Str> str_split(Str s, const char *sep) { return str_split(s, S(sep)); }
// strings.split_lines: split on \n, each line without a trailing \r
static inline Array<Str> str_split_lines(Str s) {
    Array<Str> out = str_split(s, "\n");
    for (Str &l : out) if (l.n > 0 && l.p[l.n - 1] == '\r') l.n--;
    return out;
}
// strings.fields: the runs of non-white-space (ASCII white space)
static inline Array<Str> str_fields(Str s) {
    Array<Str> out = {};
    isize i = 0;
    while (i < s.n) {
        while (i < s.n && str_space_at(s, i)) i += str_space_at(s, i);
        if (i >= s.n) break;
        isize start = i;
        while (i < s.n && !str_space_at(s, i)) i++;
        out.push(Str{s.p + start, i - start});
    }
    return out;
}
static inline Str str_join(Slice<Str> parts, Str sep) {
    Buf b = {};
    for (isize i = 0; i < parts.len; i++) {
        if (i) b.str(sep);
        b.str(parts.data[i]);
    }
    Str r = b.to_str();
    b.b.free_all();
    return r;
}

// ---- integer parsing (Odin core:strconv) ----

static inline int parse_digit(char r) {
    if (r >= '0' && r <= '9') return r - '0';
    if (r >= 'a' && r <= 'z') return r - 'a' + 10;
    if (r >= 'A' && r <= 'Z') return r - 'A' + 10;
    return 16;
}
// strconv.parse_u64_of_base: an optional '+', digits of `base` with '_' separators, nothing else
static inline bool parse_u64_base(Str s, int base, u64 *value) {
    *value = 0;
    if (s.n == 0) return false;
    isize i = 0;
    if (s.n > 1 && s.p[0] == '+') i = 1;
    u64 cut = UINT64_MAX / (u64)base, lim = UINT64_MAX % (u64)base, v = 0;
    int digits = 0;
    for (; i < s.n; i++) {
        if (s.p[i] == '_') continue;
        if ((u8)s.p[i] >= 0x80) break;
        u64 d = (u64)parse_digit(s.p[i]);
        if (d >= (u64)base) break;
        if (v > cut || (v == cut && d > lim)) break;
        v = v * (u64)base + d;
        digits++;
    }
    *value = v;
    return i == s.n && digits > 0;
}
// strconv.parse_i64_maybe_prefixed / parse_int: a sign, a 0b / 0o / 0d / 0z / 0x prefix, digits with '_' separators
static inline bool parse_i64(Str s, i64 *value) {
    *value = 0;
    if (s.n == 0) return false;
    isize i = 0;
    bool neg = false;
    if (s.n > 1) {
        if (s.p[0] == '-') { neg = true; i = 1; }
        else if (s.p[0] == '+') i = 1;
    }
    i64 base = 10;
    if (s.n - i > 2 && s.p[i] == '0') {
        switch (s.p[i + 1]) {
        case 'b': base = 2; i += 2; break;
        case 'o': base = 8; i += 2; break;
        case 'd': base = 10; i += 2; break;
        case 'z': base = 12; i += 2; break;
        case 'x': base = 16; i += 2; break;
        }
    }
    // overflow_limits: accumulate negatively for negative numbers so that INT64_MIN parses
    i64 cut, lim;
    if (neg) {
        cut = INT64_MIN / base;
        lim = -(INT64_MIN % base);
    } else {
        cut = INT64_MAX / base;
        lim = INT64_MAX % base;
    }
    i64 v = 0;
    int digits = 0;
    for (; i < s.n; i++) {
        if (s.p[i] == '_') continue;
        if ((u8)s.p[i] >= 0x80) break;
        i64 d = parse_digit(s.p[i]);
        if (d >= base) break;
        if (neg) {
            if (v < cut || (v == cut && d > lim)) break;
            v = v * base - d;
        } else {
            if (v > cut || (v == cut && d > lim)) break;
            v = v * base + d;
        }
        digits++;
    }
    *value = v;
    return i == s.n && digits > 0;
}
static inline bool parse_int(Str s, isize *value) {
    i64 v;
    bool ok = parse_i64(s, &v);
    *value = (isize)v;
    return ok;
}

// ---- Odin's sort (core:slice _smoothsort): the same element order for the same input and comparison ----

struct Tool_Sort {
    typedef int (*Cmp)(const void *, const void *, void *);
    static int ctz(size_t v) {
        if (v == 0) return (int)(8 * sizeof(size_t));
        return __builtin_ctzll((unsigned long long)v);
    }
    // shifts of 8 * sizeof(size_t) bits or more give 0 (Odin's shift semantics)
    static size_t lsl(size_t v, int n) { return n >= (int)(8 * sizeof(size_t)) ? 0 : v << n; }
    static size_t lsr(size_t v, int n) { return n >= (int)(8 * sizeof(size_t)) ? 0 : v >> n; }
    static int pntz(const size_t p[2]) {
        int r = ctz(p[0] - 1);
        if (r != 0) return r;
        r = (int)(8 * sizeof(size_t)) + ctz(p[1]);
        if (r != (int)(8 * sizeof(size_t))) return r;
        return 0;
    }
    static void shl(size_t p[2], int n) {
        const int W = (int)(8 * sizeof(size_t));
        if (n >= W) {
            n -= W;
            p[1] = p[0];
            p[0] = 0;
        }
        p[1] = lsl(p[1], n);
        p[1] |= lsr(p[0], W - n);
        p[0] = lsl(p[0], n);
    }
    static void shr(size_t p[2], int n) {
        const int W = (int)(8 * sizeof(size_t));
        if (n >= W) {
            n -= W;
            p[0] = p[1];
            p[1] = 0;
        }
        p[0] = lsr(p[0], n);
        p[0] |= lsl(p[1], W - n);
        p[1] = lsr(p[1], n);
    }
    static void cycle(size_t width, u8 **ar, int n) {
        if (n < 2) return;
        u8 buf[256];
        while (width != 0) {
            size_t l = width < sizeof buf ? width : sizeof buf;
            memcpy(buf, ar[0], l);
            for (int i = 0; i < n - 1; i++) {
                memcpy(ar[i], ar[i + 1], l);
                ar[i] += l;
            }
            memcpy(ar[n - 1], buf, l);
            ar[n - 1] += l;
            width -= l;
        }
    }
    static void sift(u8 *head, size_t width, Cmp cmp, void *arg, int pshift, size_t *lp) {
        u8 *ar[14 * sizeof(size_t) + 1];
        int i = 1;
        ar[0] = head;
        while (pshift > 1) {
            u8 *rt = head - width;
            u8 *lf = head - width - lp[pshift - 2];
            if (cmp(ar[0], lf, arg) >= 0 && cmp(ar[0], rt, arg) >= 0) break;
            if (cmp(lf, rt, arg) >= 0) {
                ar[i++] = head = lf;
                pshift -= 1;
            } else {
                ar[i++] = head = rt;
                pshift -= 2;
            }
        }
        cycle(width, ar, i);
    }
    static void trinkle(u8 *head, size_t width, Cmp cmp, void *arg, const size_t pp[2], int pshift, bool trusty, size_t *lp) {
        u8 *ar[14 * sizeof(size_t) + 1];
        size_t p[2] = {pp[0], pp[1]};
        int i = 1, trail;
        ar[0] = head;
        while (p[0] != 1 || p[1] != 0) {
            u8 *stepson = head - lp[pshift];
            if (cmp(stepson, ar[0], arg) <= 0) break;
            if (!trusty && pshift > 1) {
                u8 *rt = head - width;
                u8 *lf = head - width - lp[pshift - 2];
                if (cmp(rt, stepson, arg) >= 0 || cmp(lf, stepson, arg) >= 0) break;
            }
            ar[i++] = stepson;
            head = stepson;
            trail = pntz(p);
            shr(p, trail);
            pshift += trail;
            trusty = false;
        }
        if (trusty) return;
        cycle(width, ar, i);
        sift(head, width, cmp, arg, pshift, lp);
    }
    static void sort(void *base_v, size_t nel, size_t width, Cmp cmp, void *arg) {
        u8 *base = (u8 *)base_v;
        size_t size = nel * width;
        if (size == 0) return;
        size_t lp[12 * sizeof(size_t)];
        lp[0] = lp[1] = width;
        for (int i = 2; true; i++) {
            lp[i] = lp[i - 2] + lp[i - 1] + width;
            if (lp[i] >= size) break;
        }
        u8 *head = base, *high = head + size - width;
        size_t p[2] = {1, 0};
        int pshift = 1, trail;
        while (head < high) {
            if ((p[0] & 3) == 3) {
                sift(head, width, cmp, arg, pshift, lp);
                shr(p, 2);
                pshift += 2;
            } else {
                if (lp[pshift - 1] >= (size_t)(high - head)) trinkle(head, width, cmp, arg, p, pshift, false, lp);
                else sift(head, width, cmp, arg, pshift, lp);
                if (pshift == 1) {
                    shl(p, 1);
                    pshift = 0;
                } else {
                    shl(p, pshift - 1);
                    pshift = 1;
                }
            }
            p[0] |= 1;
            head += width;
        }
        trinkle(head, width, cmp, arg, p, pshift, false, lp);
        while (pshift != 1 || p[0] != 1 || p[1] != 0) {
            if (pshift <= 1) {
                trail = pntz(p);
                shr(p, trail);
                pshift += trail;
            } else {
                shl(p, 2);
                pshift -= 2;
                p[0] ^= 7;
                shr(p, 1);
                trinkle(head - lp[pshift] - width, width, cmp, arg, p, pshift + 1, true, lp);
                shl(p, 1);
                p[0] |= 1;
                trinkle(head - width, width, cmp, arg, p, pshift, true, lp);
            }
            head -= width;
        }
    }
};

// slice.sort_by: `less(a, b)` orders; the comparison is less(x, y) ? -1 : less(y, x) ? 1 : 0, as Odin's
template <typename T, typename Less> static inline void tool_sort(T *data, isize n, Less less) {
    if (n <= 1) return;
    struct Ctx {
        Less *less;
    } ctx = {&less};
    Tool_Sort::sort(data, (size_t)n, sizeof(T), [](const void *a, const void *b, void *u) -> int {
        Ctx *c = (Ctx *)u;
        const T &x = *(const T *)a, &y = *(const T *)b;
        if ((*c->less)(x, y)) return -1;
        if ((*c->less)(y, x)) return 1;
        return 0;
    }, &ctx);
}
template <typename T, typename Less> static inline void tool_sort(Array<T> &a, Less less) { tool_sort(a.data, a.len, less); }
// slice.sort of ordered values (x < y)
template <typename T> static inline void tool_sort(Array<T> &a) {
    tool_sort(a.data, a.len, [](const T &x, const T &y) { return x < y; });
}
static inline void tool_sort(Array<Str> &a) { tool_sort(a.data, a.len, [](const Str &x, const Str &y) { return str_lt(x, y); }); }

// ---- hashes ----

static inline u64 fnv64a(const void *p, size_t n, u64 seed = 0xcbf29ce484222325ull) {
    const u8 *b = (const u8 *)p;
    u64 h = seed;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}
static inline u32 crc32(const void *p, size_t n) {
    static u32 table[256];
    static volatile int ready;
    if (!ready) {
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    const u8 *b = (const u8 *)p;
    u32 c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ b[i]) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

// XXH3-128 (xxHash 0.8, the default secret and seed 0), as Odin's core:hash/xxhash XXH3_128: the compile cache keys.
struct Xxh128 {
    u64 lo, hi;
};
namespace xxh {
static const u8 k_secret[192] = {
    0xb8, 0xfe, 0x6c, 0x39, 0x23, 0xa4, 0x4b, 0xbe, 0x7c, 0x01, 0x81, 0x2c, 0xf7, 0x21, 0xad, 0x1c,
    0xde, 0xd4, 0x6d, 0xe9, 0x83, 0x90, 0x97, 0xdb, 0x72, 0x40, 0xa4, 0xa4, 0xb7, 0xb3, 0x67, 0x1f,
    0xcb, 0x79, 0xe6, 0x4e, 0xcc, 0xc0, 0xe5, 0x78, 0x82, 0x5a, 0xd0, 0x7d, 0xcc, 0xff, 0x72, 0x21,
    0xb8, 0x08, 0x46, 0x74, 0xf7, 0x43, 0x24, 0x8e, 0xe0, 0x35, 0x90, 0xe6, 0x81, 0x3a, 0x26, 0x4c,
    0x3c, 0x28, 0x52, 0xbb, 0x91, 0xc3, 0x00, 0xcb, 0x88, 0xd0, 0x65, 0x8b, 0x1b, 0x53, 0x2e, 0xa3,
    0x71, 0x64, 0x48, 0x97, 0xa2, 0x0d, 0xf9, 0x4e, 0x38, 0x19, 0xef, 0x46, 0xa9, 0xde, 0xac, 0xd8,
    0xa8, 0xfa, 0x76, 0x3f, 0xe3, 0x9c, 0x34, 0x3f, 0xf9, 0xdc, 0xbb, 0xc7, 0xc7, 0x0b, 0x4f, 0x1d,
    0x8a, 0x51, 0xe0, 0x4b, 0xcd, 0xb4, 0x59, 0x31, 0xc8, 0x9f, 0x7e, 0xc9, 0xd9, 0x78, 0x73, 0x64,
    0xea, 0xc5, 0xac, 0x83, 0x34, 0xd3, 0xeb, 0xc3, 0xc5, 0x81, 0xa0, 0xff, 0xfa, 0x13, 0x63, 0xeb,
    0x17, 0x0d, 0xdd, 0x51, 0xb7, 0xf0, 0xda, 0x49, 0xd3, 0x16, 0x55, 0x26, 0x29, 0xd4, 0x68, 0x9e,
    0x2b, 0x16, 0xbe, 0x58, 0x7d, 0x47, 0xa1, 0xfc, 0x8f, 0xf8, 0xb8, 0xd1, 0x7a, 0xd0, 0x31, 0xce,
    0x45, 0xcb, 0x3a, 0x8f, 0x95, 0x16, 0x04, 0x28, 0xaf, 0xd7, 0xfb, 0xca, 0xbb, 0x4b, 0x40, 0x7e,
};
static const u64 P32_1 = 0x9E3779B1u, P32_2 = 0x85EBCA77u, P32_3 = 0xC2B2AE3Du;
static const u64 P64_1 = 0x9E3779B185EBCA87ull, P64_2 = 0xC2B2AE3D27D4EB4Full, P64_3 = 0x165667B19E3779F9ull,
                 P64_4 = 0x85EBCA77C2B2AE63ull, P64_5 = 0x27D4EB2F165667C5ull;
static inline u64 r64(const u8 *p) { u64 v; memcpy(&v, p, 8); return v; }
static inline u32 r32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline u64 rotl64(u64 x, int r) { return (x << r) | (x >> (64 - r)); }
static inline u32 rotl32(u32 x, int r) { return (x << r) | (x >> (32 - r)); }
static inline u64 swap64(u64 x) { return __builtin_bswap64(x); }
static inline u32 swap32(u32 x) { return __builtin_bswap32(x); }
static inline Xxh128 mult64to128(u64 a, u64 b) {
    unsigned __int128 p = (unsigned __int128)a * b;
    return Xxh128{(u64)p, (u64)(p >> 64)};
}
static inline u64 mul128_fold64(u64 a, u64 b) {
    Xxh128 p = mult64to128(a, b);
    return p.lo ^ p.hi;
}
static inline u64 xorshift64(u64 v, int s) { return v ^ (v >> s); }
static inline u64 avalanche(u64 h) {
    h = xorshift64(h, 37);
    h *= 0x165667919E3779F9ull;
    return xorshift64(h, 32);
}
static inline u64 xxh64_avalanche(u64 h) {
    h ^= h >> 33;
    h *= P64_2;
    h ^= h >> 29;
    h *= P64_3;
    h ^= h >> 32;
    return h;
}
static inline Xxh128 len_1to3(const u8 *in, size_t len, const u8 *secret, u64 seed) {
    u8 c1 = in[0], c2 = in[len >> 1], c3 = in[len - 1];
    u32 combinedl = ((u32)c1 << 16) | ((u32)c2 << 24) | ((u32)c3 << 0) | ((u32)len << 8);
    u32 combinedh = rotl32(swap32(combinedl), 13);
    u64 bitflipl = (r32(secret) ^ r32(secret + 4)) + seed;
    u64 bitfliph = (r32(secret + 8) ^ r32(secret + 12)) - seed;
    u64 keyed_lo = (u64)combinedl ^ bitflipl;
    u64 keyed_hi = (u64)combinedh ^ bitfliph;
    return Xxh128{xxh64_avalanche(keyed_lo), xxh64_avalanche(keyed_hi)};
}
static inline Xxh128 len_4to8(const u8 *in, size_t len, const u8 *secret, u64 seed) {
    seed ^= (u64)swap32((u32)seed) << 32;
    u32 input_lo = r32(in), input_hi = r32(in + len - 4);
    u64 input_64 = input_lo + ((u64)input_hi << 32);
    u64 bitflip = (r64(secret + 16) ^ r64(secret + 24)) + seed;
    u64 keyed = input_64 ^ bitflip;
    Xxh128 m = mult64to128(keyed, P64_1 + (len << 2));
    m.hi += (m.lo << 1);
    m.lo ^= (m.hi >> 3);
    m.lo = xorshift64(m.lo, 35);
    m.lo *= 0x9FB21C651E98DF25ull;
    m.lo = xorshift64(m.lo, 28);
    m.hi = avalanche(m.hi);
    return m;
}
static inline Xxh128 len_9to16(const u8 *in, size_t len, const u8 *secret, u64 seed) {
    u64 bitflipl = (r64(secret + 32) ^ r64(secret + 40)) - seed;
    u64 bitfliph = (r64(secret + 48) ^ r64(secret + 56)) + seed;
    u64 input_lo = r64(in);
    u64 input_hi = r64(in + len - 8);
    Xxh128 m = mult64to128(input_lo ^ input_hi ^ bitflipl, P64_1);
    m.lo += (u64)(len - 1) << 54;
    input_hi ^= bitfliph;
    m.hi += input_hi + (u64)(u32)input_hi * (P32_2 - 1);
    m.lo ^= swap64(m.hi);
    Xxh128 h = mult64to128(m.lo, P64_2);
    h.hi += m.hi * P64_2;
    h.lo = avalanche(h.lo);
    h.hi = avalanche(h.hi);
    return h;
}
static inline Xxh128 len_0to16(const u8 *in, size_t len, const u8 *secret, u64 seed) {
    if (len > 8) return len_9to16(in, len, secret, seed);
    if (len >= 4) return len_4to8(in, len, secret, seed);
    if (len) return len_1to3(in, len, secret, seed);
    u64 bitflipl = r64(secret + 64) ^ r64(secret + 72);
    u64 bitfliph = r64(secret + 80) ^ r64(secret + 88);
    return Xxh128{xxh64_avalanche(seed ^ bitflipl), xxh64_avalanche(seed ^ bitfliph)};
}
static inline u64 mix16b(const u8 *in, const u8 *secret, u64 seed) {
    u64 lo = r64(in), hi = r64(in + 8);
    return mul128_fold64(lo ^ (r64(secret) + seed), hi ^ (r64(secret + 8) - seed));
}
static inline Xxh128 mix32b(Xxh128 acc, const u8 *a, const u8 *b, const u8 *secret, u64 seed) {
    acc.lo += mix16b(a, secret, seed);
    acc.lo ^= r64(b) + r64(b + 8);
    acc.hi += mix16b(b, secret + 16, seed);
    acc.hi ^= r64(a) + r64(a + 8);
    return acc;
}
static inline Xxh128 len_17to128(const u8 *in, size_t len, const u8 *secret, u64 seed) {
    Xxh128 acc = {len * P64_1, 0};
    if (len > 32) {
        if (len > 64) {
            if (len > 96) acc = mix32b(acc, in + 48, in + len - 64, secret + 96, seed);
            acc = mix32b(acc, in + 32, in + len - 48, secret + 64, seed);
        }
        acc = mix32b(acc, in + 16, in + len - 32, secret + 32, seed);
    }
    acc = mix32b(acc, in, in + len - 16, secret, seed);
    Xxh128 h;
    h.lo = acc.lo + acc.hi;
    h.hi = (acc.lo * P64_1) + (acc.hi * P64_4) + ((len - seed) * P64_2);
    h.lo = avalanche(h.lo);
    h.hi = (u64)0 - avalanche(h.hi);
    return h;
}
static inline Xxh128 len_129to240(const u8 *in, size_t len, const u8 *secret, u64 seed) {
    int nb_rounds = (int)len / 32;
    Xxh128 acc = {len * P64_1, 0};
    int i;
    for (i = 0; i < 4; i++) acc = mix32b(acc, in + 32 * i, in + 32 * i + 16, secret + 32 * i, seed);
    acc.lo = avalanche(acc.lo);
    acc.hi = avalanche(acc.hi);
    for (i = 4; i < nb_rounds; i++) acc = mix32b(acc, in + 32 * i, in + 32 * i + 16, secret + 3 + 32 * (i - 4), seed);
    acc = mix32b(acc, in + len - 16, in + len - 32, secret + 136 - 17 - 16, (u64)0 - seed);
    Xxh128 h;
    h.lo = acc.lo + acc.hi;
    h.hi = (acc.lo * P64_1) + (acc.hi * P64_4) + ((len - seed) * P64_2);
    h.lo = avalanche(h.lo);
    h.hi = (u64)0 - avalanche(h.hi);
    return h;
}
static inline void accumulate_512(u64 *acc, const u8 *in, const u8 *secret) {
    for (int i = 0; i < 8; i++) {
        u64 data_val = r64(in + 8 * i);
        u64 data_key = data_val ^ r64(secret + 8 * i);
        acc[i ^ 1] += data_val;
        acc[i] += (u64)(u32)data_key * (data_key >> 32);
    }
}
static inline void scramble(u64 *acc, const u8 *secret) {
    for (int i = 0; i < 8; i++) {
        u64 key64 = r64(secret + 8 * i);
        u64 a = acc[i];
        a = xorshift64(a, 47);
        a ^= key64;
        a *= P32_1;
        acc[i] = a;
    }
}
static inline u64 mix2accs(const u64 *acc, const u8 *secret) { return mul128_fold64(acc[0] ^ r64(secret), acc[1] ^ r64(secret + 8)); }
static inline u64 merge_accs(const u64 *acc, const u8 *secret, u64 start) {
    u64 result = start;
    for (int i = 0; i < 4; i++) result += mix2accs(acc + 2 * i, secret + 16 * i);
    return avalanche(result);
}
static inline Xxh128 hash_long(const u8 *in, size_t len, const u8 *secret, size_t secret_size) {
    u64 acc[8] = {P32_3, P64_1, P64_2, P64_3, P64_4, P32_2, P64_5, P32_1};
    const size_t stripe_len = 64, secret_consume_rate = 8;
    size_t nb_stripes_per_block = (secret_size - stripe_len) / secret_consume_rate;
    size_t block_len = stripe_len * nb_stripes_per_block;
    size_t nb_blocks = (len - 1) / block_len;
    for (size_t n = 0; n < nb_blocks; n++) {
        for (size_t s = 0; s < nb_stripes_per_block; s++)
            accumulate_512(acc, in + n * block_len + s * stripe_len, secret + s * secret_consume_rate);
        scramble(acc, secret + secret_size - stripe_len);
    }
    size_t nb_stripes = ((len - 1) - (block_len * nb_blocks)) / stripe_len;
    for (size_t s = 0; s < nb_stripes; s++)
        accumulate_512(acc, in + nb_blocks * block_len + s * stripe_len, secret + s * secret_consume_rate);
    accumulate_512(acc, in + len - stripe_len, secret + secret_size - stripe_len - 7);
    Xxh128 h;
    h.lo = merge_accs(acc, secret + 11, (u64)len * P64_1);
    h.hi = merge_accs(acc, secret + secret_size - 64 - 11, ~((u64)len * P64_2));
    return h;
}
} // namespace xxh

static inline Xxh128 xxh3_128(const void *p, size_t len) {
    const u8 *in = (const u8 *)p;
    static const u8 zero[1] = {0};
    if (!in) in = zero;
    if (len <= 16) return xxh::len_0to16(in, len, xxh::k_secret, 0);
    if (len <= 128) return xxh::len_17to128(in, len, xxh::k_secret, 0);
    if (len <= 240) return xxh::len_129to240(in, len, xxh::k_secret, 0);
    return xxh::hash_long(in, len, xxh::k_secret, sizeof xxh::k_secret);
}

// ---- atomics and threads ----

template <typename T> static inline T atomic_add(T *p, T v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
template <typename T> static inline T atomic_load(T *p) { return __atomic_load_n(p, __ATOMIC_SEQ_CST); }
template <typename T> static inline bool atomic_cas(T *p, T expected, T desired) {
    return __atomic_compare_exchange_n(p, &expected, desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

struct Thread {
#if defined(_WIN32)
    HANDLE h;
#else
    pthread_t t;
#endif
};
struct Thread_Start {
    void (*fn)(void *);
    void *arg;
};
#if defined(_WIN32)
static DWORD WINAPI thread_trampoline(LPVOID p) {
    Thread_Start s = *(Thread_Start *)p;
    free(p);
    s.fn(s.arg);
    temp_reset();
    return 0;
}
#else
static void *thread_trampoline(void *p) {
    Thread_Start s = *(Thread_Start *)p;
    free(p);
    s.fn(s.arg);
    temp_reset();
    return nullptr;
}
#endif
static inline Thread thread_start(void (*fn)(void *), void *arg) {
    Thread_Start *s = (Thread_Start *)mem_alloc(sizeof(Thread_Start));
    s->fn = fn;
    s->arg = arg;
    Thread t;
#if defined(_WIN32)
    t.h = CreateThread(nullptr, 8u << 20, thread_trampoline, s, 0, nullptr);
    if (!t.h) tool_panic("cannot start a thread");
#else
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u << 20);
    if (pthread_create(&t.t, &attr, thread_trampoline, s) != 0) tool_panic("cannot start a thread");
    pthread_attr_destroy(&attr);
#endif
    return t;
}
static inline void thread_join(Thread t) {
#if defined(_WIN32)
    WaitForSingleObject(t.h, INFINITE);
    CloseHandle(t.h);
#else
    pthread_join(t.t, nullptr);
#endif
}
// runs fn(arg) on n threads and waits for all of them
template <typename P> static inline void run_threads(int n, void (*fn)(P *), P *arg) {
    if (n < 1) n = 1;
    Array<Thread> ts = {};
    for (int i = 0; i < n; i++) ts.push(thread_start((void (*)(void *))fn, arg));
    for (Thread t : ts) thread_join(t);
    ts.free_all();
}

// ---- time ----

// a monotonic clock in nanoseconds
static inline i64 time_tick() {
#if defined(_WIN32)
    static LARGE_INTEGER freq;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (i64)((double)c.QuadPart * 1e9 / (double)freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (i64)ts.tv_sec * 1000000000 + ts.tv_nsec;
#endif
}
// a duration as Odin's %v of time.Duration prints it ("1.5s", "350.2ms", "1m2.5s")
static inline Str duration_str(i64 d) {
    char buf[40];
    int w = (int)sizeof buf;
    u64 u = (u64)d;
    bool neg = d < 0;
    if (neg) u = (u64)0 - u;
    auto ffrac = [&](u64 v, int prec, u64 *nv) {
        bool print = false;
        for (int i = 0; i < prec; i++) {
            u64 digit = v % 10;
            print = print || digit != 0;
            if (print) buf[--w] = (char)('0' + digit);
            v /= 10;
        }
        if (print) buf[--w] = '.';
        *nv = v;
    };
    auto fint = [&](u64 v) {
        if (v == 0) buf[--w] = '0';
        else
            while (v > 0) {
                buf[--w] = (char)('0' + v % 10);
                v /= 10;
            }
    };
    if (u < 1000000000ull) {
        int prec;
        buf[--w] = 's';
        if (u == 0) return S("0s");
        if (u < 1000ull) {
            prec = 0;
            buf[--w] = 'n';
        } else if (u < 1000000ull) {
            prec = 3;
            buf[--w] = (char)0xb5; // U+00B5 micro sign, UTF-8 C2 B5
            buf[--w] = (char)0xc2;
        } else {
            prec = 6;
            buf[--w] = 'm';
        }
        ffrac(u, prec, &u);
        fint(u);
    } else {
        buf[--w] = 's';
        ffrac(u, 9, &u);
        fint(u % 60);
        u /= 60;
        if (u > 0) {
            buf[--w] = 'm';
            fint(u % 60);
            u /= 60;
            if (u > 0) {
                buf[--w] = 'h';
                fint(u);
            }
        }
    }
    if (neg) buf[--w] = '-';
    return str_temp_clone(Str{buf + w, (isize)sizeof buf - w});
}

// ---- paths and files (UTF-8 paths everywhere; wide-character APIs on Windows) ----

#if defined(_WIN32)
// UTF-8 -> UTF-16, NUL-terminated (temporary)
static inline wchar_t *utf8_to_wide(Str s) {
    int n = s.n ? MultiByteToWideChar(CP_UTF8, 0, s.p, (int)s.n, nullptr, 0) : 0;
    wchar_t *w = (wchar_t *)temp_alloc(((size_t)n + 1) * sizeof(wchar_t));
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.p, (int)s.n, w, n);
    w[n] = 0;
    return w;
}
static inline Str wide_to_utf8(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    char *p = (char *)mem_alloc((size_t)(n > 0 ? n : 1));
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, -1, p, n, nullptr, nullptr);
    else p[0] = 0;
    return Str{p, n > 0 ? n - 1 : 0};
}
#endif

static inline FILE *file_open(Str path, const char *mode) {
#if defined(_WIN32)
    wchar_t wmode[8];
    int i = 0;
    for (; mode[i] && i < 7; i++) wmode[i] = (wchar_t)mode[i];
    wmode[i] = 0;
    return _wfopen(utf8_to_wide(path), wmode);
#else
    return fopen(str_cstr(path), mode);
#endif
}

// the whole file into a heap buffer; false when it cannot be read
static inline bool read_entire_file(Str path, Array<u8> *out) {
    *out = Array<u8>{};
    FILE *f = file_open(path, "rb");
    if (!f) return false;
#if defined(_WIN32)
    if (_fseeki64(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    i64 size = _ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
#else
    if (fseeko(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    i64 size = (i64)ftello(f);
    fseeko(f, 0, SEEK_SET);
#endif
    if (size < 0) {
        fclose(f);
        return false;
    }
    out->resize((isize)size);
    size_t got = size ? fread(out->data, 1, (size_t)size, f) : 0;
    bool err = ferror(f) != 0;
    fclose(f);
    if (err || got != (size_t)size) {
        out->free_all();
        return false;
    }
    return true;
}
static inline bool write_entire_file(Str path, const void *data, isize n) {
    FILE *f = file_open(path, "wb");
    if (!f) return false;
    bool ok = n == 0 || fwrite(data, 1, (size_t)n, f) == (size_t)n;
    if (fclose(f) != 0) ok = false;
    return ok;
}
static inline bool write_entire_file(Str path, Str text) { return write_entire_file(path, text.p, text.n); }

static inline bool path_exists(Str path) {
#if defined(_WIN32)
    return GetFileAttributesW(utf8_to_wide(path)) != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(str_cstr(path), &st) == 0;
#endif
}
static inline bool path_is_dir(Str path) {
#if defined(_WIN32)
    DWORD a = GetFileAttributesW(utf8_to_wide(path));
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(str_cstr(path), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}
static inline bool make_directory(Str path) {
#if defined(_WIN32)
    return CreateDirectoryW(utf8_to_wide(path), nullptr) != 0;
#else
    return mkdir(str_cstr(path), 0755) == 0;
#endif
}
// every missing directory of the path ('/' or '\' separators)
static inline bool make_directory_all(Str path) {
    if (path.n == 0) return false;
    if (path_is_dir(path)) return true;
    for (isize i = 1; i < path.n; i++) {
        if (path.p[i] != '/' && path.p[i] != '\\') continue;
        Str part = Str{path.p, i};
        if (part.n == 2 && part.p[1] == ':') continue; // a drive
        if (!path_is_dir(part)) make_directory(part);
    }
    make_directory(path);
    return path_is_dir(path);
}
static inline bool remove_file(Str path) {
#if defined(_WIN32)
    wchar_t *w = utf8_to_wide(path);
    if (DeleteFileW(w)) return true;
    return RemoveDirectoryW(w) != 0;
#else
    return remove(str_cstr(path)) == 0;
#endif
}
static inline bool rename_file(Str from, Str to) {
#if defined(_WIN32)
    return MoveFileExW(utf8_to_wide(from), utf8_to_wide(to), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(str_cstr(from), str_cstr(to)) == 0;
#endif
}

struct Dir_Entry {
    Str name;     // the entry's name
    Str fullpath; // dir + "/" + name
    bool is_dir;
};
// the entries of a directory in the order the system lists them, without "." and ".."; false when it cannot be read
static inline bool read_directory(Str dir, Array<Dir_Entry> *out) {
    *out = Array<Dir_Entry>{};
#if defined(_WIN32)
    Str pattern = tfmt("%s\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(utf8_to_wide(pattern), &fd);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    do {
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        Dir_Entry e;
        e.name = wide_to_utf8(fd.cFileName);
        e.fullpath = afmt("%s/%s", dir, e.name);
        e.is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out->push(e);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
#else
    DIR *d = opendir(str_cstr(dir));
    if (!d) return false;
    struct dirent *de;
    while ((de = readdir(d)) != nullptr) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        Dir_Entry e;
        e.name = str_clone(S(de->d_name));
        e.fullpath = afmt("%s/%s", dir, e.name);
        struct stat st;
        e.is_dir = stat(str_cstr(e.fullpath), &st) == 0 && S_ISDIR(st.st_mode);
        out->push(e);
    }
    closedir(d);
    return true;
#endif
}

// the directory part of a path (filepath.dir: "." when there is none)
static inline Str path_dir(Str p) {
    isize i = p.n - 1;
    while (i >= 0 && p.p[i] != '/' && p.p[i] != '\\') i--;
    if (i < 0) return S(".");
    if (i == 0) return Str{p.p, 1};
    return Str{p.p, i};
}

static inline Str env_get(const char *name) {
#if defined(_WIN32)
    wchar_t wname[128];
    int i = 0;
    for (; name[i] && i < 127; i++) wname[i] = (wchar_t)name[i];
    wname[i] = 0;
    DWORD n = GetEnvironmentVariableW(wname, nullptr, 0);
    if (n == 0) return Str{"", 0};
    wchar_t *w = (wchar_t *)temp_alloc((size_t)n * sizeof(wchar_t));
    GetEnvironmentVariableW(wname, w, n);
    return wide_to_utf8(w);
#else
    const char *v = getenv(name);
    return v ? str_clone(S(v)) : Str{"", 0};
#endif
}

// ---- child processes ----

struct Process_Result {
    bool started;  // false: it could not be run (err says why)
    bool exited;   // it ended by exiting (not by a signal or a kill)
    int exit_code;
    bool timed_out; // still running after the time limit: killed and reaped
    Str out, err_text; // captured stdout / stderr (process_exec)
    Str err;       // why it could not be run or waited for
};

#if defined(_WIN32)
// one argument quoted for CommandLineToArgvW / the C runtime
static inline void win_quote_arg(Buf *b, Str a) {
    bool needs = a.n == 0;
    for (isize i = 0; i < a.n; i++) if (a.p[i] == ' ' || a.p[i] == '\t' || a.p[i] == '"' || a.p[i] == '\n' || a.p[i] == '\v') needs = true;
    if (!needs) {
        b->str(a);
        return;
    }
    b->byte('"');
    for (isize i = 0; i < a.n; i++) {
        isize slashes = 0;
        while (i < a.n && a.p[i] == '\\') { slashes++; i++; }
        if (i == a.n) {
            for (isize k = 0; k < 2 * slashes; k++) b->byte('\\');
            break;
        }
        if (a.p[i] == '"') {
            for (isize k = 0; k < 2 * slashes + 1; k++) b->byte('\\');
            b->byte('"');
        } else {
            for (isize k = 0; k < slashes; k++) b->byte('\\');
            b->byte((u8)a.p[i]);
        }
    }
    b->byte('"');
}
struct Pipe_Reader {
    HANDLE h;
    Buf buf;
};
static DWORD WINAPI pipe_reader_thread(LPVOID p) {
    Pipe_Reader *r = (Pipe_Reader *)p;
    char tmp[4096];
    DWORD n;
    while (ReadFile(r->h, tmp, sizeof tmp, &n, nullptr) && n > 0) r->buf.bytes(tmp, n);
    return 0;
}
#endif

// Runs cmd (cmd[0] searched in PATH) and waits for it; capture: collect its stdout and stderr; timeout_ms < 0: no
// limit (a run still going after it is killed and reaped, timed_out).
static inline Process_Result process_run(Slice<Str> cmd, bool capture, i64 timeout_ms) {
    Process_Result r = {};
#if defined(_WIN32)
    Buf line = {};
    for (isize i = 0; i < cmd.len; i++) {
        if (i) line.byte(' ');
        win_quote_arg(&line, cmd[i]);
    }
    wchar_t *wline = utf8_to_wide(line.view());
    line.b.free_all();
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr, in_null = INVALID_HANDLE_VALUE;
    STARTUPINFOEXW si = {};
    si.StartupInfo.cb = sizeof si;
    // The child inherits its three standard handles and nothing else: every other inheritable handle of this process
    // (the C runtime opens files inheritable) would otherwise stay open in it, so a file another thread has just
    // written could not be opened by that thread's own child until this child exits (a sharing violation).
    u8 attr_buf[128];
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = nullptr;
    HANDLE inherit[3];
    if (capture) {
        if (!CreatePipe(&out_r, &out_w, &sa, 0) || !CreatePipe(&err_r, &err_w, &sa, 0)) {
            r.err = afmt("cannot run %s: no pipe", cmd[0]);
            return r;
        }
        SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);
        in_null = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = in_null;
        si.StartupInfo.hStdOutput = out_w;
        si.StartupInfo.hStdError = err_w;
        SIZE_T attr_size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
        attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)attr_buf;
        inherit[0] = out_w;
        inherit[1] = err_w;
        inherit[2] = in_null;
        if (attr_size > sizeof attr_buf || !InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size) ||
            !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                       (in_null != INVALID_HANDLE_VALUE ? 3 : 2) * sizeof(HANDLE), nullptr, nullptr))
            tool_panic("cannot set up a child process's handles");
        si.lpAttributeList = attrs;
    }
    PROCESS_INFORMATION pi = {};
    BOOL created = CreateProcessW(nullptr, wline, nullptr, nullptr, capture ? TRUE : FALSE, capture ? EXTENDED_STARTUPINFO_PRESENT : 0,
                                  nullptr, nullptr, &si.StartupInfo, &pi);
    DWORD create_error = GetLastError();
    if (attrs) DeleteProcThreadAttributeList(attrs);
    if (in_null != INVALID_HANDLE_VALUE) CloseHandle(in_null);
    if (!created) {
        if (capture) {
            CloseHandle(out_r); CloseHandle(out_w); CloseHandle(err_r); CloseHandle(err_w);
        }
        r.err = afmt("cannot run %s: error %u", cmd[0], (unsigned)create_error);
        return r;
    }
    r.started = true;
    Pipe_Reader ro = {out_r, {}}, re = {err_r, {}};
    HANDLE threads[2] = {};
    if (capture) {
        CloseHandle(out_w);
        CloseHandle(err_w);
        threads[0] = CreateThread(nullptr, 0, pipe_reader_thread, &ro, 0, nullptr);
        threads[1] = CreateThread(nullptr, 0, pipe_reader_thread, &re, 0, nullptr);
    }
    DWORD w = WaitForSingleObject(pi.hProcess, timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms);
    if (w == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, INFINITE);
        r.timed_out = true;
    } else {
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        r.exited = true;
        r.exit_code = (int)code;
    }
    if (capture) {
        WaitForMultipleObjects(2, threads, TRUE, INFINITE);
        CloseHandle(threads[0]);
        CloseHandle(threads[1]);
        CloseHandle(out_r);
        CloseHandle(err_r);
        r.out = ro.buf.to_str();
        r.err_text = re.buf.to_str();
        ro.buf.b.free_all();
        re.buf.b.free_all();
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return r;
#else
    // posix_spawnp: clone(CLONE_VM | CLONE_VFORK) + exec in glibc, a cost independent of the size of this process
    // (fork would copy the page tables of every map the tool has read, once per run)
    Array<char *> argv = {};
    for (Str a : cmd) argv.push((char *)str_clone(a).p);
    argv.push(nullptr);
    int out_p[2] = {-1, -1}, err_p[2] = {-1, -1};
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (capture) {
        if (pipe(out_p) != 0 || pipe(err_p) != 0) {
            r.err = afmt("cannot run %s: no pipe", cmd[0]);
            return r;
        }
        posix_spawn_file_actions_adddup2(&fa, out_p[1], 1);
        posix_spawn_file_actions_adddup2(&fa, err_p[1], 2);
        posix_spawn_file_actions_addclose(&fa, out_p[0]);
        posix_spawn_file_actions_addclose(&fa, err_p[0]);
        posix_spawn_file_actions_addclose(&fa, out_p[1]);
        posix_spawn_file_actions_addclose(&fa, err_p[1]);
    }
    pid_t pid;
    int e = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data, environ);
    posix_spawn_file_actions_destroy(&fa);
    for (isize i = 0; i + 1 < argv.len; i++) free(argv[i]);
    argv.free_all();
    if (e != 0) {
        if (capture) { close(out_p[0]); close(out_p[1]); close(err_p[0]); close(err_p[1]); }
        r.err = afmt("cannot run %s: %s", cmd[0], strerror(e));
        return r;
    }
    r.started = true;
    Buf ob = {}, eb = {};
    if (capture) {
        close(out_p[1]);
        close(err_p[1]);
        fcntl(out_p[0], F_SETFL, fcntl(out_p[0], F_GETFL) | O_NONBLOCK);
        fcntl(err_p[0], F_SETFL, fcntl(err_p[0], F_GETFL) | O_NONBLOCK);
    }
    int status = 0;
    i64 start = time_tick();
    i64 nap_us = 1000;
    for (;;) {
        if (capture) {
            char tmp[4096];
            ssize_t n;
            while ((n = read(out_p[0], tmp, sizeof tmp)) > 0) ob.bytes(tmp, n);
            while ((n = read(err_p[0], tmp, sizeof tmp)) > 0) eb.bytes(tmp, n);
        }
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) break;
        if (w == -1 && errno != EINTR) {
            r.err = afmt("waiting for %s: %s", cmd[0], strerror(errno));
            break;
        }
        if (timeout_ms >= 0 && time_tick() - start >= timeout_ms * 1000000) {
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) != pid && errno == EINTR) {}
            r.timed_out = true;
            break;
        }
        usleep((useconds_t)nap_us);
        nap_us = nap_us * 2 < 20000 ? nap_us * 2 : 20000;
    }
    if (capture) {
        char tmp[4096];
        ssize_t n;
        fcntl(out_p[0], F_SETFL, fcntl(out_p[0], F_GETFL) & ~O_NONBLOCK);
        fcntl(err_p[0], F_SETFL, fcntl(err_p[0], F_GETFL) & ~O_NONBLOCK);
        while ((n = read(out_p[0], tmp, sizeof tmp)) > 0) ob.bytes(tmp, n);
        while ((n = read(err_p[0], tmp, sizeof tmp)) > 0) eb.bytes(tmp, n);
        close(out_p[0]);
        close(err_p[0]);
        r.out = ob.to_str();
        r.err_text = eb.to_str();
        ob.b.free_all();
        eb.b.free_all();
    }
    if (!r.timed_out && r.err.n == 0 && WIFEXITED(status)) {
        r.exited = true;
        r.exit_code = WEXITSTATUS(status);
    }
    return r;
#endif
}

// ---- the entry point: UTF-8 arguments on every host ----

// The entry point, in the one translation unit of a tool that does not define TOOL_LIBRARY (a tool built from several
// files defines it in every other one).
#ifndef TOOL_LIBRARY
static Array<Str> g_args;
int tool_main(Slice<Str> args);

#if defined(_WIN32)
#if defined(__GNUC__) && !defined(__clang__)
extern "C"
#endif
int wmain(int argc, wchar_t **argv) {
    // raw bytes on stdout / stderr, as on every other host (no CR before each LF)
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    for (int i = 0; i < argc; i++) g_args.push(wide_to_utf8(argv[i]));
    int rc = tool_main(g_args.slice());
    fflush(stdout);
    fflush(stderr);
    return rc;
}
#else
int main(int argc, char **argv) {
    for (int i = 0; i < argc; i++) g_args.push(S(argv[i]));
    int rc = tool_main(g_args.slice());
    fflush(stdout);
    fflush(stderr);
    return rc;
}
#endif
#endif // TOOL_LIBRARY

TOOL_NORETURN static inline void tool_exit(int code) {
    fflush(stdout);
    fflush(stderr);
    exit(code);
}

// big-endian / little-endian reads of a byte range
static inline u32 be32_at(const u8 *b) { return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | (u32)b[3]; }
static inline u16 be16_at(const u8 *b) { return (u16)((u32)b[0] << 8 | b[1]); }
static inline u32 le32_at(const u8 *b) { return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24; }
static inline u16 le16_at(const u8 *b) { return (u16)(b[0] | (u32)b[1] << 8); }

#endif
