// The HD fonts (port/data/fonts), rasterized by stb_truetype on every platform: the outlines unhinted at any size and
// sub-pixel position, with the fonts' own advances and kerning, so text lays out and draws the same on Windows and Linux.
#include "hd_font.h"
#include <stddef.h>

extern void *malloc(size_t size);
extern void free(void *pointer);
extern double floor(double x);
extern double ceil(double x);
extern double sqrt(double x);
extern double pow(double x, double y);
extern double fmod(double x, double y);
extern double cos(double x);
extern double acos(double x);
extern double fabs(double x);

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#define STBTT_ifloor(x) ((int)floor(x))
#define STBTT_iceil(x) ((int)ceil(x))
#define STBTT_sqrt(x) sqrt(x)
#define STBTT_pow(x, y) pow(x, y)
#define STBTT_fmod(x, y) fmod(x, y)
#define STBTT_cos(x) cos(x)
#define STBTT_acos(x) acos(x)
#define STBTT_fabs(x) fabs(x)
#define STBTT_malloc(x, u) ((void)(u), malloc(x))
#define STBTT_free(x, u) ((void)(u), free(x))
#define STBTT_assert(x) ((void)0)
#define STBTT_strlen(x) __builtin_strlen(x)
#define STBTT_memcpy __builtin_memcpy
#define STBTT_memset __builtin_memset
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "stb_truetype.h"
#pragma clang diagnostic pop

// The game can be launched directly, including from network shares on Windows.
static const uint8_t conduit[] = {
#embed "../../data/fonts/halo3.otf"
};
static const uint8_t tvnord[] = {
#embed "../../data/fonts/halo3_tvnord.otf"
};

static struct {
    stbtt_fontinfo faces[PORT_HD_FONT_FAMILY_COUNT];
    float units_to_em[PORT_HD_FONT_FAMILY_COUNT]; // 0 for a font that did not load
    int initialized, available;
} g_fonts;

PORT_MS_ABI int port_hd_font_available(void)
{
    // Layout and render threads can both be the first to request a face.
    if (__atomic_load_n(&g_fonts.initialized, __ATOMIC_ACQUIRE) == 2)
        return g_fonts.available;
    int idle = 0;
    if (__atomic_compare_exchange_n(&g_fonts.initialized, &idle, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        static const uint8_t *const data[PORT_HD_FONT_FAMILY_COUNT] = { conduit, tvnord };
        for (int i = 0; i < PORT_HD_FONT_FAMILY_COUNT; i++) {
            stbtt_fontinfo *face = &g_fonts.faces[i];
            if (stbtt_InitFont(face, data[i], 0)) {
                g_fonts.units_to_em[i] = stbtt_ScaleForMappingEmToPixels(face, 1.0f);
                g_fonts.available = 1;
            }
        }
        __atomic_store_n(&g_fonts.initialized, 2, __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&g_fonts.initialized, __ATOMIC_ACQUIRE) != 2)
            port_spin_wait_hint();
    }
    return g_fonts.available;
}

static const stbtt_fontinfo *face_of(e_port_hd_font_family family, float *units_to_em)
{
    if ((unsigned)family >= PORT_HD_FONT_FAMILY_COUNT || !port_hd_font_available() || !g_fonts.units_to_em[family])
        return NULL;
    *units_to_em = g_fonts.units_to_em[family];
    return &g_fonts.faces[family];
}

static float glyph_advance(const stbtt_fontinfo *face, int glyph, float units_to_em)
{
    int advance, left_bearing;
    stbtt_GetGlyphHMetrics(face, glyph, &advance, &left_bearing);
    return advance * units_to_em;
}

PORT_MS_ABI int port_hd_font_advance(e_port_hd_font_family family, uint32_t codepoint, float *out_advance)
{
    float units_to_em;
    const stbtt_fontinfo *face = face_of(family, &units_to_em);
    const int glyph = face ? stbtt_FindGlyphIndex(face, (int)codepoint) : 0;
    if (!glyph)
        return 0;
    *out_advance = glyph_advance(face, glyph, units_to_em);
    return 1;
}

PORT_MS_ABI float port_hd_font_kerning(e_port_hd_font_family family, uint32_t first, uint32_t second)
{
    float units_to_em;
    const stbtt_fontinfo *face = face_of(family, &units_to_em);
    if (!face || !first || !second || (!face->kern && !face->gpos))
        return 0.0f;
    // Measurement and drawing visit the same pairs at multiple sizes. Cache the
    // unscaled result (including zero) per thread, independently of the atlas.
    if (first > 0xffffu || second > 0xffffu)
        return stbtt_GetCodepointKernAdvance(face, (int)first, (int)second) * units_to_em;
    struct pair_entry {
        uint32_t pair;
        e_port_hd_font_family family;
        float adjustment;
    };
    static _Thread_local struct pair_entry pairs[256];
    const uint32_t pair = (first << 16) | second;
    struct pair_entry *entry = &pairs[((pair * 0x9e3779b9u) >> 24) ^ (unsigned)family];
    if (entry->pair != pair || entry->family != family) {
        entry->pair = pair;
        entry->family = family;
        entry->adjustment = stbtt_GetCodepointKernAdvance(face, (int)first, (int)second) * units_to_em;
    }
    return entry->adjustment;
}

static void glyph_bounds(const stbtt_fontinfo *face, int glyph, float scale_x, float scale_y, float shift_x,
                         s_port_hd_glyph *out)
{
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel(face, glyph, scale_x, scale_y, shift_x, 0.0f, &x0, &y0, &x1, &y1);
    if (x1 <= x0 || y1 <= y0)
        x0 = y0 = x1 = y1 = 0;
    out->width = x1 - x0;
    out->height = y1 - y0;
    out->bearing_x = x0;
    out->bearing_y = -y0;
}

PORT_MS_ABI int port_hd_font_measure(e_port_hd_font_family family, uint32_t codepoint, float ppem,
                                    s_port_hd_glyph *out, float *out_advance)
{
    float units_to_em;
    const stbtt_fontinfo *face = face_of(family, &units_to_em);
    const int glyph = face && ppem > 0.0f ? stbtt_FindGlyphIndex(face, (int)codepoint) : 0;
    if (!glyph)
        return 0;
    const float scale = ppem * units_to_em;
    glyph_bounds(face, glyph, scale, scale, 0.0f, out);
    *out_advance = glyph_advance(face, glyph, units_to_em);
    return 1;
}

PORT_MS_ABI int port_hd_font_render(e_port_hd_font_family family, float ppem_x, float ppem_y, float shift_x,
                                    uint32_t codepoint, s_port_hd_glyph *out, uint8_t *alpha, uint32_t alpha_size)
{
    float units_to_em;
    const stbtt_fontinfo *face = face_of(family, &units_to_em);
    const int glyph = face && ppem_x > 0.0f && ppem_y > 0.0f ? stbtt_FindGlyphIndex(face, (int)codepoint) : 0;
    if (!glyph)
        return 0;
    const float scale_x = ppem_x * units_to_em, scale_y = ppem_y * units_to_em;
    glyph_bounds(face, glyph, scale_x, scale_y, shift_x, out);
    if (alpha && out->width && out->height) {
        if ((uint64_t)out->width * (uint64_t)out->height > alpha_size)
            return 0;
        stbtt_MakeGlyphBitmapSubpixel(face, alpha, out->width, out->height, out->width, scale_x, scale_y,
                                      shift_x, 0.0f, glyph);
    }
    return 1;
}
