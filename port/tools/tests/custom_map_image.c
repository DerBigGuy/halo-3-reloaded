// Synthetic tests for custom PNG/JPEG map image candidate resolution, long paths, terminal exclusions and
// header/dimension validation. No game or disc files are opened.
// Build with clang -Wall -Wextra -Werror custom_map_image.c
#include <string.h>
#include "../../sdk/runtime/custom_map_image.c"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

static char g_logged[1024];
static unsigned int g_logged_len;

void PORT_MS_ABI port_write_error(const char *text)
{
    if (!text)
        return;
    while (*text && g_logged_len + 1u < sizeof(g_logged))
        g_logged[g_logged_len++] = *text++;
    g_logged[g_logged_len] = '\0';
}

static void make_png_header(unsigned char out[33], unsigned int width, unsigned int height)
{
    static const unsigned char sig[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
    memset(out, 0, 33);
    memcpy(out, sig, 8);
    out[11] = 13;
    out[12] = 'I'; out[13] = 'H'; out[14] = 'D'; out[15] = 'R';
    out[16] = (unsigned char)(width >> 24);
    out[17] = (unsigned char)(width >> 16);
    out[18] = (unsigned char)(width >> 8);
    out[19] = (unsigned char)(width);
    out[20] = (unsigned char)(height >> 24);
    out[21] = (unsigned char)(height >> 16);
    out[22] = (unsigned char)(height >> 8);
    out[23] = (unsigned char)(height);
    out[24] = 8;
    out[25] = 6;
}

static unsigned int make_jpeg_header(unsigned char out[64], unsigned char sof_marker,
                                     unsigned int width, unsigned int height)
{
    unsigned int p = 0;
    // SOI
    out[p++] = 0xFF; out[p++] = 0xD8;
    // APP0 (JFIF) dummy segment, length 8
    out[p++] = 0xFF; out[p++] = 0xE0;
    out[p++] = 0x00; out[p++] = 0x08;
    out[p++] = 'J'; out[p++] = 'F'; out[p++] = 'I'; out[p++] = 'F'; out[p++] = 0; out[p++] = 1;
    // APP1 (EXIF) dummy segment with fill FF prefix, length 4
    out[p++] = 0xFF; out[p++] = 0xFF; out[p++] = 0xE1;
    out[p++] = 0x00; out[p++] = 0x04;
    out[p++] = 0x00; out[p++] = 0x00;
    // SOFn segment, length 11
    out[p++] = 0xFF; out[p++] = sof_marker;
    out[p++] = 0x00; out[p++] = 0x0B;
    out[p++] = 8; // precision
    out[p++] = (unsigned char)(height >> 8);
    out[p++] = (unsigned char)(height);
    out[p++] = (unsigned char)(width >> 8);
    out[p++] = (unsigned char)(width);
    out[p++] = 1; out[p++] = 1; out[p++] = 0x11; out[p++] = 0;
    return p;
}

int main(void)
{
    char out[256];
    int suppress = -1, is_raw = -1;

    // 1. Candidate order for normal map image (.blf -> .png, .jpg, .jpeg, .blf).
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor.blf", 0, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor.png") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor.blf", 1, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor.jpg") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor.blf", 2, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor.jpeg") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor.blf", 3, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor.blf") == 0 && suppress == 0 && is_raw == 0);
    CHECK(!port_custom_map_image_candidate_path("d:\\maps\\images\\harbor.blf", 4, out, sizeof(out), &suppress, &is_raw));

    // 2. Candidate order for suffixed map image (_sm -> exact .png/.jpg/.jpeg/.blf, then base .png/.jpg/.jpeg).
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 0, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor_sm.png") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 1, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor_sm.jpg") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 2, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor_sm.jpeg") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 3, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor_sm.blf") == 0 && suppress == 1 && is_raw == 0);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 4, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor.png") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 5, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor.jpg") == 0 && suppress == 1 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 6, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\harbor.jpeg") == 0 && suppress == 1 && is_raw == 1);
    CHECK(!port_custom_map_image_candidate_path("d:\\maps\\images\\harbor_sm.blf", 7, out, sizeof(out), &suppress, &is_raw));

    // 3. Retail terminal images (term_1..term_8) keep only their original .blf path.
    for (int t = 1; t <= 8; t++) {
        char term_path[64];
        memcpy(term_path, "d:\\maps\\images\\term_1.blf", 26);
        term_path[20] = (char)('0' + t);
        CHECK(port_custom_map_image_candidate_path(term_path, 0, out, sizeof(out), &suppress, &is_raw));
        CHECK(strcmp(out, term_path) == 0 && suppress == 0 && is_raw == 0);
        CHECK(!port_custom_map_image_candidate_path(term_path, 1, out, sizeof(out), &suppress, &is_raw));
    }
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\TERM_5.BLF", 0, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\TERM_5.BLF") == 0 && suppress == 0 && is_raw == 0);
    CHECK(!port_custom_map_image_candidate_path("d:\\maps\\images\\TERM_5.BLF", 1, out, sizeof(out), &suppress, &is_raw));
    // Non-terminal names that start with term_ still resolve normally.
    CHECK(port_custom_map_image_candidate_path("d:\\maps\\images\\term_9.blf", 0, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, "d:\\maps\\images\\term_9.png") == 0 && is_raw == 1);

    // 4. Long path case: 255-character .blf path makes .jpeg (256 chars) too long for a 256-byte buffer.
    // Must skip .jpeg instead of stopping before .blf is tried.
    char long_blf[256];
    const char *prefix = "d:\\maps\\images\\";
    unsigned int prefix_len = (unsigned int)strlen(prefix);
    memcpy(long_blf, prefix, prefix_len);
    for (unsigned int i = prefix_len; i < 251u; i++)
        long_blf[i] = 'a';
    memcpy(long_blf + 251u, ".blf", 5);
    CHECK(strlen(long_blf) == 255u);

    CHECK(port_custom_map_image_candidate_path(long_blf, 0, out, sizeof(out), &suppress, &is_raw));
    CHECK(strlen(out) == 255u && strcmp(out + 251u, ".png") == 0 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path(long_blf, 1, out, sizeof(out), &suppress, &is_raw));
    CHECK(strlen(out) == 255u && strcmp(out + 251u, ".jpg") == 0 && is_raw == 1);
    // .jpeg skipped; attempt 2 must reach .blf.
    CHECK(port_custom_map_image_candidate_path(long_blf, 2, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, long_blf) == 0 && suppress == 0 && is_raw == 0);
    CHECK(!port_custom_map_image_candidate_path(long_blf, 3, out, sizeof(out), &suppress, &is_raw));

    // Long suffixed path (255 chars ending in _sm.blf): skips _sm.jpeg, tries _sm.blf, then base .png/.jpg/.jpeg.
    memcpy(long_blf + 248u, "_sm.blf", 8);
    CHECK(strlen(long_blf) == 255u);
    CHECK(port_custom_map_image_candidate_path(long_blf, 2, out, sizeof(out), &suppress, &is_raw));
    CHECK(strcmp(out, long_blf) == 0 && suppress == 1 && is_raw == 0);
    CHECK(port_custom_map_image_candidate_path(long_blf, 3, out, sizeof(out), &suppress, &is_raw));
    CHECK(strlen(out) == 252u && strcmp(out + 248u, ".png") == 0 && is_raw == 1);
    CHECK(port_custom_map_image_candidate_path(long_blf, 5, out, sizeof(out), &suppress, &is_raw));
    CHECK(strlen(out) == 253u && strcmp(out + 248u, ".jpeg") == 0 && is_raw == 1);
    CHECK(!port_custom_map_image_candidate_path(long_blf, 6, out, sizeof(out), &suppress, &is_raw));

    // 5. Raw extension helper.
    CHECK(port_custom_map_image_has_raw_extension("d:\\maps\\images\\harbor.png"));
    CHECK(port_custom_map_image_has_raw_extension("d:\\maps\\images\\harbor.JPG"));
    CHECK(port_custom_map_image_has_raw_extension("d:\\maps\\images\\harbor.JpEg"));
    CHECK(!port_custom_map_image_has_raw_extension("d:\\maps\\images\\harbor.blf"));
    CHECK(!port_custom_map_image_has_raw_extension("d:\\maps\\images\\.png"));
    CHECK(!port_custom_map_image_has_raw_extension(0));

    // 6. Image detection and dimension limits (PNG and JPEG).
    unsigned char png[33];
    unsigned int w = 0, h = 0;
    make_png_header(png, 463, 152);
    CHECK(port_custom_map_image_check_raw_image(png, sizeof(png), &w, &h) == 1 && w == 463 && h == 152);
    make_png_header(png, 1920, 1080);
    CHECK(port_custom_map_image_check_raw_image(png, sizeof(png), &w, &h) == 1 && w == 1920 && h == 1080);
    make_png_header(png, 1921, 1080);
    CHECK(port_custom_map_image_check_raw_image(png, sizeof(png), &w, &h) == -1 && w == 1921 && h == 1080);
    make_png_header(png, 8192, 8192);
    CHECK(port_custom_map_image_check_raw_image(png, sizeof(png), &w, &h) == -1 && w == 8192 && h == 8192);
    make_png_header(png, 0, 152);
    CHECK(port_custom_map_image_check_raw_image(png, sizeof(png), &w, &h) == 0);
    CHECK(port_custom_map_image_check_raw_image(png, 16, &w, &h) == 0);

    unsigned char jpg[64];
    unsigned int jpg_len = make_jpeg_header(jpg, 0xC0, 463, 152);
    CHECK(port_custom_map_image_check_raw_image(jpg, jpg_len, &w, &h) == 1 && w == 463 && h == 152);
    jpg_len = make_jpeg_header(jpg, 0xC2, 1920, 1080); // progressive JPEG
    CHECK(port_custom_map_image_check_raw_image(jpg, jpg_len, &w, &h) == 1 && w == 1920 && h == 1080);
    jpg_len = make_jpeg_header(jpg, 0xC0, 3840, 2160);
    CHECK(port_custom_map_image_check_raw_image(jpg, jpg_len, &w, &h) == -1 && w == 3840 && h == 2160);
    jpg_len = make_jpeg_header(jpg, 0xC0, 0, 100);
    CHECK(port_custom_map_image_check_raw_image(jpg, jpg_len, &w, &h) == 0);
    CHECK(port_custom_map_image_check_raw_image("_blf\x00\x00\x00\x30", 8, &w, &h) == 0);
    CHECK(port_custom_map_image_check_raw_image(0, 0, &w, &h) == 0);

    // 7. Diagnostic log formatting.
    g_logged_len = 0;
    g_logged[0] = '\0';
    port_custom_map_image_log_failure("d:\\maps\\images\\big.png", "exceeds maximum dimensions", 8192, 8192);
    CHECK(strstr(g_logged, "8192x8192") != 0 && strstr(g_logged, "1920x1080") != 0 &&
          strstr(g_logged, "big.png") != 0);

    return 0;
}
