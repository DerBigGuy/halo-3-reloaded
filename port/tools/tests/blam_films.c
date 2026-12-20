// Offline test. Compile this file with port/sdk/kernel/forge_blf.c using Clang.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../../sdk/online/blam_files.h"
#include "../../sdk/kernel/forge_blf.h"

typedef unsigned char u8;
typedef unsigned int u32;
static u32 blam_be(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static blam_payload source;
static void *lan_host_pages_alloc(u32 n) { return calloc(1, n); }
static void lan_host_pages_free(void *p, u32 n) { (void)n; free(p); }
void blam_release(blam_payload *p) { free(p->data); p->data = NULL; }
static int blam_query(unsigned category, unsigned page, const char *query, const char *id, blam_page *out)
{
    (void)category; (void)page; (void)query; (void)id;
    memset(out, 0, sizeof(*out));
    out->count = 1;
    out->files[0].type = 11;
    return 1;
}
int blam_download(const blam_file *file, blam_payload *out)
{
    assert(file->type == 11);
    *out = source;
    out->data = malloc(source.size);
    memcpy(out->data, source.data, source.size);
    return 1;
}

#include "../../sdk/online/blam_films.inl"

static blam_payload recording(int clip, u32 first, u32 ticks)
{
    u32 size = film_data + (clip ? 65556 : 0) + ticks * 20 + 17;
    blam_payload result = { calloc(1, size), size, size };
    u8 *b = result.data, *h = b + film_header, *o = b + film_options;
    blam_put_be(b + 320, 0x30001);
    blam_put_be(h + 8, 0xa0001);
    blam_put_be(h + 48, 5);
    h[145] = h[146] = (u8)clip;
    blam_put_be(h + 0xf92c, ticks);
    blam_put_be(h + 0xf930, clip ? 1 : 0xffffffffu);
    blam_put_be(o, 2);
    blam_put_be(o + 0x490 + 0xb8, 10);
    o[0x490 + 0xf9] = 12;
    blam_put_be(b + 65532, 0x10001);
    u8 *p = b + film_data;
    if (clip) {
        blam_put_be(p, 0x4000000c);
        blam_put_be(p + 4, 65540);
        blam_put_be(p + 12, first);
        p += 65556;
    }
    for (u32 i = 0; i < ticks; ++i, p += 20) {
        blam_put_be(p, 16);
        blam_put_be(p + 4, first + i);
        p[8] = clip ? 42 : 17;
    }
    return result;
}

static u32 native(const u8 *p)
{
    u32 v;
    memcpy(&v, p, sizeof(v));
    return v;
}

int main(void)
{
    blam_file file = {0};
    file.type = 12;
    source = recording(0, 0, 8);
    blam_payload clip = recording(1, 4, 3);
    source.data[film_options + 8] = 1;
    assert(!blam_prepare_film(&file, &clip)); // unrelated match
    source.data[film_options + 8] = 0;
    assert(blam_prepare_film(&file, &clip));
    assert(native(clip.data + film_header + 0xf92c) == 7);
    assert(native(clip.data + film_header + 0xf930) == 5);
    assert(!clip.data[film_header + 145] && !clip.data[film_header + 146]);
    for (u32 i = 0; i < 7; ++i) {
        u8 *p = clip.data + film_data + i * 20;
        assert(native(p) == 16 && blam_be(p + 4) == i);
        assert(p[8] == (i < 4 ? 17 : 42));
    }
    blam_release(&clip);
    file.type = 11;
    blam_put_be(source.data + film_data, 0xffffffffu);
    assert(!blam_prepare_film(&file, &source));
    blam_put_be(source.data + film_data, 16);
    assert(blam_prepare_film(&file, &source));
    assert(native(source.data + film_header + 0xf92c) == 8);
    blam_release(&source);
    return 0;
}
