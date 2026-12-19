#ifndef PORT_D3D_REFLECTIONS_H
#define PORT_D3D_REFLECTIONS_H

// Reflections (port_config_reflections: 0 original, 512, 1024). Included once, by vulkan_device.cpp, in its namespace.
//
// Halo 3's shiny surfaces reflect cube pictures taken at fixed places in each map, 16 to 256 texels a side. The game
// takes each one again from the same place at the chosen size the first time a surface uses it
// (render_player_view.cpp, create_frame_textures), and this file turns the six sides into a texture:
// - the stored picture stays the truth for brightness and colour: each side is scaled so that, blurred to the stored
//   picture's size, it gives what the stored one does. Only detail finer than the stored texels comes from the retake;
// - every level no larger than the stored picture is the stored picture's own, so rough surfaces look as they did.
// With it goes how far everything it shows is (the sides' depth buffers), which reflection_trace.glsl follows a reflected
// ray through: the shader pack's environment mapping takes a picture for infinitely far.
// The result is kept in <user data>/reflections, named by the stored picture's contents, and is never distributed.
// The folder holds at most k_reflection_folder_limit; the pictures unused for the most runs of the game go first.

enum e_reflection_state {
    k_reflection_free,
    k_reflection_queued,    // the worker looks for the file
    k_reflection_wanted,    // no file: the game may take it
    k_reflection_capturing, // the game is drawing its sides
    k_reflection_building,  // the worker makes the texture
    k_reflection_ready,     // blob holds the texels; the texture is converted again
    k_reflection_done,      // in use; the file holds it
    k_reflection_failed,
};

struct s_reflection {
    uint64_t hash;
    const void *key;       // the texture header it was last seen under (atomic)
    uint32_t state;        // atomic
    uint32_t size;         // texels a side
    uint32_t stored, stored_levels, gamma;
    uint8_t *source;       // the stored picture's BC3 levels, as info describes
    s_pc_texture_info info;
    uint16_t *faces;       // the retake: 6 sides of size x size linear rgb, 1.0 = 32768
    uint16_t *depths;      // and its 1 / distance along each side's axis, half floats
    float position[3];     // where it is taken from
    uint8_t *blob;         // levels, each its six sides, BC3; then depths
    uint32_t blob_size;
    uint32_t touched;      // converted again once since it became ready (the draw thread's)
    s_gpu_buffer *distances; // depths for the shaders (the draw thread's), and its address
    uint32_t address[2];
};

struct s_reflection_header {
    uint32_t magic, version, size, levels, bytes;
    uint32_t run; // the last run of the game that used it (reflection_folder_scan numbers them)
    float position[3];
    uint32_t reserved[3];
};

const uint32_t k_reflection_capacity = 1024;
const uint32_t k_reflection_magic = 0x46523348u, k_reflection_version = 2;
const uint32_t k_reflection_depth_size = 256; // reflection_trace.glsl's k_size
const uint32_t k_reflection_depth_bytes = k_reflection_depth_size * k_reflection_depth_size * 12u;
s_reflection g_reflections[k_reflection_capacity];
uint32_t g_reflection_count; // atomic; only the draw thread adds

// The one side on its way back from the GPU (the draw thread's, until `reading` hands it to the worker)
struct s_reflection_transfer {
    s_gpu_buffer *buffer;
    uint32_t buffer_size;
    uint32_t serial; // the frame that copied it (0: none)
    uint32_t index, face, pixels, scale, format, linear;
    uint32_t depth_offset, depth_format; // the side's depth buffer behind it (0: none)
    float depth_to_inverse[2];
    uint32_t reading; // atomic: 1 the worker reads the mapping
    const uint8_t *mapped;
} g_reflection_transfer;
uint32_t g_reflection_busy; // atomic: a side is in flight

s_port_gpu_monitor *g_reflection_monitor;
void *g_reflection_thread;
uint32_t g_reflection_stop; // atomic
char g_reflection_folder[480];
const char *g_reflection_dump; // HALO3_REFLECTIONS_DUMP=<folder>: the retakes and the stored pictures, raw
bool g_reflection_log;         // and how well each matches, which is all that HALO3_REFLECTIONS_DUMP=log gives

// The saved files, the worker's alone
struct s_reflection_file {
    char name[40];
    uint32_t bytes, run;
};
const uint32_t k_reflection_file_capacity = 4096;
s_reflection_file *g_reflection_files;
uint32_t g_reflection_file_count, g_reflection_run = 1;
uint64_t g_reflection_folder_bytes, g_reflection_folder_limit = 2048ull << 20;

uint32_t reflection_levels(uint32_t size, uint32_t lowest)
{
    uint32_t n = 1;
    while ((size >> n) >= lowest && (size >> n) != 0)
        n++;
    return n;
}

// Xenos PWL gamma code (0..255) to linear, as the fetch does it (pwl_convert.hlsl)
float reflection_pwl_to_linear(float code)
{
    const float v = code < 64.0f    ? code
                    : code < 96.0f  ? (code - 32.0f) * 2.0f
                    : code < 192.0f ? (code - 64.0f) * 4.0f
                                    : (code - 128.0f) * 8.0f;
    return v > 1023.0f ? 1.0f : v / 1023.0f;
}

float reflection_linear_to_pwl(float linear)
{
    const float v = linear * 1023.0f;
    const float code = v < 64.0f ? v : v < 128.0f ? v * 0.5f + 32.0f : v < 512.0f ? v * 0.25f + 64.0f : v * 0.125f + 128.0f;
    return code < 0.0f ? 0.0f : code > 255.0f ? 255.0f : code;
}

// One BC3 block as light: rgb * alpha * 256 (Halo 3's environment mapping)
void reflection_decode(const uint8_t *b, bool gamma, float out[16][3])
{
    float alpha[8], color[4][3];
    alpha[0] = b[0], alpha[1] = b[1];
    for (int i = 2; i < 8; i++)
        alpha[i] = b[0] > b[1] ? ((float)(8 - i) * alpha[0] + (float)(i - 1) * alpha[1]) / 7.0f
                   : i < 6     ? ((float)(6 - i) * alpha[0] + (float)(i - 1) * alpha[1]) / 5.0f
                   : i == 6    ? 0.0f
                               : 255.0f;
    for (int e = 0; e < 2; e++) {
        const uint32_t c = b[8 + e * 2] | (uint32_t)b[9 + e * 2] << 8;
        color[e][0] = (float)(c >> 11) * (255.0f / 31.0f);
        color[e][1] = (float)(c >> 5 & 63u) * (255.0f / 63.0f);
        color[e][2] = (float)(c & 31u) * (255.0f / 31.0f);
    }
    for (int c = 0; c < 3; c++) {
        color[2][c] = (2.0f * color[0][c] + color[1][c]) / 3.0f;
        color[3][c] = (color[0][c] + 2.0f * color[1][c]) / 3.0f;
    }
    uint64_t ai = 0;
    for (int i = 0; i < 6; i++)
        ai |= (uint64_t)b[2 + i] << (8 * i);
    const uint32_t ci = b[12] | (uint32_t)b[13] << 8 | (uint32_t)b[14] << 16 | (uint32_t)b[15] << 24;
    for (int t = 0; t < 16; t++) {
        const float m = alpha[ai >> (3 * t) & 7u] * (256.0f / 255.0f);
        for (int c = 0; c < 3; c++) {
            const float code = color[ci >> (2 * t) & 3u][c];
            out[t][c] = (gamma ? reflection_pwl_to_linear(code) : code / 255.0f) * m;
        }
    }
}

uint32_t reflection_pack565(const float c[3])
{
    uint32_t v[3];
    for (int i = 0; i < 3; i++) {
        const float top = i == 1 ? 63.0f : 31.0f, x = c[i] * top / 255.0f + 0.5f;
        v[i] = (uint32_t)(x < 0.0f ? 0.0f : x > top ? top : x);
    }
    return v[0] << 11 | v[1] << 5 | v[2];
}

void reflection_unpack565(uint32_t v, float c[3])
{
    c[0] = (float)(v >> 11) * (255.0f / 31.0f);
    c[1] = (float)(v >> 5 & 63u) * (255.0f / 63.0f);
    c[2] = (float)(v & 31u) * (255.0f / 31.0f);
}

void reflection_encode(const float in[16][3], bool gamma, uint8_t *b)
{
    // the multiplier: the smallest alpha code that holds each texel
    float need[16], low = 255.0f, high = 1.0f;
    for (int t = 0; t < 16; t++) {
        float m = in[t][0] > in[t][1] ? in[t][0] : in[t][1];
        m = (m > in[t][2] ? m : in[t][2]) * (255.0f / 256.0f);
        m = m <= 1.0f ? 1.0f : m >= 255.0f ? 255.0f : (float)((int)m + ((float)(int)m < m ? 1 : 0));
        need[t] = m;
        low = m < low ? m : low;
        high = m > high ? m : high;
    }
    b[0] = (uint8_t)high, b[1] = (uint8_t)low;
    float used[16];
    uint64_t ai = 0;
    for (int t = 0; t < 16; t++) {
        uint32_t pick = 0;
        float best = high;
        if (high > low)
            for (uint32_t i = 1; i < 8; i++) {
                const float a = i == 1 ? low : ((float)(8 - i) * high + (float)(i - 1) * low) / 7.0f;
                if (a >= need[t] - 0.01f && a < best)
                    best = a, pick = i;
            }
        used[t] = best * (256.0f / 255.0f);
        ai |= (uint64_t)pick << (3 * t);
    }
    for (int i = 0; i < 6; i++)
        b[2 + i] = (uint8_t)(ai >> (8 * i));

    // the colour: a line through the texels, refined by least squares
    float p[16][3], mean[3] = {};
    for (int t = 0; t < 16; t++)
        for (int c = 0; c < 3; c++) {
            float v = in[t][c] / used[t];
            v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
            p[t][c] = gamma ? reflection_linear_to_pwl(v) : v * 255.0f;
            mean[c] += p[t][c] / 16.0f;
        }
    float cov[6] = {};
    for (int t = 0; t < 16; t++) {
        const float r = p[t][0] - mean[0], g = p[t][1] - mean[1], l = p[t][2] - mean[2];
        cov[0] += r * r, cov[1] += r * g, cov[2] += r * l, cov[3] += g * g, cov[4] += g * l, cov[5] += l * l;
    }
    float axis[3] = { 0.9f, 1.0f, 0.7f };
    for (int i = 0; i < 4; i++) {
        const float x = axis[0] * cov[0] + axis[1] * cov[1] + axis[2] * cov[2];
        const float y = axis[0] * cov[1] + axis[1] * cov[3] + axis[2] * cov[4];
        const float z = axis[0] * cov[2] + axis[1] * cov[4] + axis[2] * cov[5];
        float top = __builtin_fabsf(x);
        top = __builtin_fabsf(y) > top ? __builtin_fabsf(y) : top;
        top = __builtin_fabsf(z) > top ? __builtin_fabsf(z) : top;
        if (top < 1e-6f)
            break;
        axis[0] = x / top, axis[1] = y / top, axis[2] = z / top;
    }
    const float length = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
    float lo = 1e9f, hi = -1e9f;
    for (int t = 0; t < 16; t++) {
        const float d =
            ((p[t][0] - mean[0]) * axis[0] + (p[t][1] - mean[1]) * axis[1] + (p[t][2] - mean[2]) * axis[2]) / length;
        lo = d < lo ? d : lo;
        hi = d > hi ? d : hi;
    }
    float ends[2][3];
    for (int c = 0; c < 3; c++)
        ends[0][c] = mean[c] + axis[c] * hi, ends[1][c] = mean[c] + axis[c] * lo;
    float best_error = 1e30f;
    uint32_t best_ends[2] = {}, best_index = 0;
    for (int round = 0; round < 3; round++) {
        static const float k_weight[4] = { 1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f };
        const uint32_t e0 = reflection_pack565(ends[0]), e1 = reflection_pack565(ends[1]);
        float q[4][3];
        reflection_unpack565(e0, q[0]);
        reflection_unpack565(e1, q[1]);
        for (int c = 0; c < 3; c++)
            q[2][c] = (2.0f * q[0][c] + q[1][c]) / 3.0f, q[3][c] = (q[0][c] + 2.0f * q[1][c]) / 3.0f;
        float error = 0.0f, aa = 0.0f, ab = 0.0f, bb = 0.0f, ax[3] = {}, bx[3] = {};
        uint32_t index = 0;
        for (int t = 0; t < 16; t++) {
            float nearest = 1e30f;
            uint32_t pick = 0;
            for (uint32_t i = 0; i < 4; i++) {
                const float r = p[t][0] - q[i][0], g = p[t][1] - q[i][1], l = p[t][2] - q[i][2];
                const float d = r * r + g * g + l * l;
                if (d < nearest)
                    nearest = d, pick = i;
            }
            error += nearest;
            index |= pick << (2 * t);
            const float w = k_weight[pick], v = 1.0f - w;
            aa += w * w, ab += w * v, bb += v * v;
            for (int c = 0; c < 3; c++)
                ax[c] += w * p[t][c], bx[c] += v * p[t][c];
        }
        if (error < best_error)
            best_error = error, best_ends[0] = e0, best_ends[1] = e1, best_index = index;
        const float det = aa * bb - ab * ab;
        if (__builtin_fabsf(det) < 1e-4f)
            break;
        for (int c = 0; c < 3; c++)
            ends[0][c] = (ax[c] * bb - bx[c] * ab) / det, ends[1][c] = (bx[c] * aa - ax[c] * ab) / det;
    }
    for (int e = 0; e < 2; e++)
        b[8 + e * 2] = (uint8_t)best_ends[e], b[9 + e * 2] = (uint8_t)(best_ends[e] >> 8);
    for (int i = 0; i < 4; i++)
        b[12 + i] = (uint8_t)(best_index >> (8 * i));
}

// 3x3 tent blur of an n x n rgb picture, its edges held
void reflection_blur(const float *in, float *out, uint32_t n)
{
    const int top = (int)n - 1;
    for (int y = 0; y <= top; y++)
        for (int x = 0; x <= top; x++)
            for (int c = 0; c < 3; c++) {
                float sum = 0.0f;
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++) {
                        const int px = x + i < 0 ? 0 : x + i > top ? top : x + i;
                        const int py = y + j < 0 ? 0 : y + j > top ? top : y + j;
                        sum += in[(py * (int)n + px) * 3 + c] * (float)((i ? 1 : 2) * (j ? 1 : 2));
                    }
                out[(y * (int)n + x) * 3 + c] = sum / 16.0f;
            }
}

void reflection_write_raw(const s_reflection &r, const char *kind, const void *data, size_t size)
{
    char path[600];
    snprintf(path, sizeof(path), "%s/%08x%08x_%u_%u_%u_%s.raw", g_reflection_dump, (uint32_t)(r.hash >> 32),
             (uint32_t)r.hash, r.stored, r.size, r.gamma, kind);
    if (FILE *f = fopen(path, "wb")) {
        fwrite(data, 1, size, f);
        fclose(f);
    }
}

void reflection_path(const s_reflection &r, char *path, size_t capacity)
{
    snprintf(path, capacity, "%s%c%08x%08x_%u.h3r", g_reflection_folder, PORT_HOST_SEPARATOR, (uint32_t)(r.hash >> 32),
             (uint32_t)r.hash, r.size);
}

int reflection_folder_visit(void *, const char *name, int is_directory)
{
    const size_t length = strlen(name);
    if (is_directory || length < 5 || length >= sizeof(g_reflection_files->name) || strcmp(name + length - 4, ".h3r") != 0)
        return 1;
    char path[560];
    snprintf(path, sizeof(path), "%s%c%s", g_reflection_folder, PORT_HOST_SEPARATOR, name);
    s_reflection_header header = {};
    FILE *f = fopen(path, "rb");
    if (f == 0)
        return 1;
    const bool whole = fread(&header, 1, sizeof(header), f) == sizeof(header) && header.magic == k_reflection_magic;
    fclose(f);
    s_reflection_file &file = g_reflection_files[g_reflection_file_count++];
    memcpy(file.name, name, length + 1);
    file.bytes = whole ? header.bytes + (uint32_t)sizeof(header) : 0u;
    file.run = whole ? header.run : 0u;
    g_reflection_folder_bytes += file.bytes;
    if (file.run >= g_reflection_run)
        g_reflection_run = file.run + 1u;
    return g_reflection_file_count < k_reflection_file_capacity;
}

void reflection_folder_scan()
{
    g_reflection_files = (s_reflection_file *)calloc(k_reflection_file_capacity, sizeof(s_reflection_file));
    if (const char *limit = getenv("HALO3_REFLECTIONS_LIMIT_MB"))
        g_reflection_folder_limit = (uint64_t)strtoul(limit, 0, 10) << 20;
    if (g_reflection_files != 0)
        port_host_list_directory(g_reflection_folder, reflection_folder_visit, 0);
}

// Room for a new file of `bytes`: false when what this run uses already fills the folder.
bool reflection_folder_reserve(const char *path, uint32_t bytes)
{
    if (g_reflection_files == 0)
        return false;
    while (g_reflection_folder_bytes + bytes > g_reflection_folder_limit ||
           g_reflection_file_count == k_reflection_file_capacity) {
        uint32_t oldest = 0;
        for (uint32_t i = 1; i < g_reflection_file_count; i++)
            if (g_reflection_files[i].run < g_reflection_files[oldest].run)
                oldest = i;
        if (g_reflection_file_count == 0 || g_reflection_files[oldest].run == g_reflection_run)
            return false;
        char old[560];
        snprintf(old, sizeof(old), "%s%c%s", g_reflection_folder, PORT_HOST_SEPARATOR, g_reflection_files[oldest].name);
        port_host_remove_file(old);
        g_reflection_folder_bytes -= g_reflection_files[oldest].bytes;
        g_reflection_files[oldest] = g_reflection_files[--g_reflection_file_count];
    }
    const char *name = path + strlen(g_reflection_folder) + 1;
    for (uint32_t i = 0; i < g_reflection_file_count; i++)
        if (strcmp(g_reflection_files[i].name, name) == 0) { // an older version's, about to be replaced
            g_reflection_folder_bytes -= g_reflection_files[i].bytes;
            g_reflection_files[i--] = g_reflection_files[--g_reflection_file_count];
        }
    s_reflection_file &file = g_reflection_files[g_reflection_file_count++];
    snprintf(file.name, sizeof(file.name), "%s", name);
    file.bytes = bytes;
    file.run = g_reflection_run;
    g_reflection_folder_bytes += bytes;
    return true;
}

// A saved picture in use: marked with this run, in its header too
void reflection_folder_used(const char *path, s_reflection_header header)
{
    const char *name = path + strlen(g_reflection_folder) + 1;
    for (uint32_t i = 0; i < g_reflection_file_count; i++)
        if (strcmp(g_reflection_files[i].name, name) == 0 && g_reflection_files[i].run != g_reflection_run) {
            g_reflection_files[i].run = header.run = g_reflection_run;
            if (FILE *f = fopen(path, "r+b")) {
                fwrite(&header, 1, sizeof(header), f);
                fclose(f);
            }
        }
}

// The levels of the finished texture, and their bytes: down to the stored picture's smallest
uint32_t reflection_layout(const s_reflection &r, uint32_t offset[16], uint32_t *bytes)
{
    const uint32_t levels = reflection_levels(r.size, r.stored >> (r.stored_levels - 1u));
    *bytes = 0;
    for (uint32_t l = 0; l < levels && l < 16; l++) {
        const uint32_t blocks = ((r.size >> l) + 3u) / 4u;
        offset[l] = *bytes;
        *bytes += blocks * blocks * 96u;
    }
    return levels;
}

// How alike the retake and the stored picture are, for the log: brightness, squashed to 0..1 by each one's mean,
// correlated over the cube (the square of it). It cannot tell a wrong place from a right one: on Last Resort
// (zanzibar) many concrete walls are black in Bungie's pictures, and retakes from the right place correlate at -0.45
// to 0.54. The place is right by construction instead (render_player_view_next_reflection_side).
// *blank: the retake shows nothing.
double reflection_match(const s_reflection &r, bool *blank)
{
    const uint32_t n = r.stored, ratio = r.size / n, count = n * n * 6u;
    float *light = (float *)calloc((size_t)count * 2u, sizeof(float));
    *blank = light == 0;
    if (light == 0)
        return 0.0;
    float *taken = light + count, mean[2] = {};
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t f = i / (n * n), y = i / n % n, x = i % n;
        if ((x & 3u) == 0 && (y & 3u) == 0) {
            const s_pc_texture_level &top = r.info.level[0];
            float texels[16][3];
            reflection_decode(r.source + top.offset + (size_t)f * top.layer_pitch + y / 4u * top.row_pitch + x / 4u * 16u,
                              r.gamma != 0, texels);
            for (uint32_t t = 0; t < 16; t++)
                light[i + t / 4u * n + t % 4u] = texels[t][0] + texels[t][1] + texels[t][2];
        }
        for (uint32_t j = 0; j < ratio * ratio; j++) {
            const uint16_t *s = r.faces + (((size_t)f * r.size + y * ratio + j / ratio) * r.size + x * ratio + j % ratio) * 3u;
            taken[i] += (float)(s[0] + s[1] + s[2]);
        }
    }
    for (uint32_t i = 0; i < count * 2u; i++)
        mean[i / count] += light[i] / (float)count;
    double a = 0.0, b = 0.0, aa = 0.0, bb = 0.0, ab = 0.0;
    for (uint32_t i = 0; i < count; i++) {
        const double u = light[i] / (light[i] + mean[0] + 1e-6f), v = taken[i] / (taken[i] + mean[1] + 1e-6f);
        a += u, b += v, aa += u * u, bb += v * v, ab += u * v;
    }
    free(light);
    const double cov = ab - a * b / count, var = (aa - a * a / count) * (bb - b * b / count);
    *blank = mean[1] < 1.0f || bb - b * b / count < 1e-4 * count;
    return cov > 0.0 && var > 0.0 ? cov * cov / var : 0.0;
}

bool reflection_build(s_reflection &r)
{
    const uint32_t n = r.stored, big = r.size, ratio = big / n;
    uint32_t bytes, offset[16];
    const uint32_t levels = reflection_layout(r, offset, &bytes);
    bool blank;
    const double match = reflection_match(r, &blank);
    if (g_reflection_log) {
        char line[120];
        snprintf(line, sizeof(line), "reflections: retake %08x%08x stored %u match squared 0.%03u\n", (uint32_t)(r.hash >> 32),
                 (uint32_t)r.hash, n, (uint32_t)(match * 999.0));
        device_log_text(line);
    }
    if (g_reflection_dump != 0) {
        reflection_write_raw(r, "taken", r.faces, (size_t)36u * big * big);
        reflection_write_raw(r, "stored", r.source, r.info.total_size);
    }
    if (blank) {
        device_log_text("reflections: a retake came out blank (the stored picture is kept)\n");
        return false;
    }
    const uint32_t values = n * n * 3u;
    const uint32_t whole_bytes = bytes + k_reflection_depth_bytes;
    uint8_t *blob = (uint8_t *)malloc(whole_bytes);
    float *stored = (float *)malloc(values * 5u * sizeof(float));
    float *side = (float *)malloc((size_t)big * big * 3u * sizeof(float));
    if (blob == 0 || stored == 0 || side == 0) {
        free(blob);
        free(stored);
        free(side);
        return false;
    }
    float *taken = stored + values, *stored_soft = taken + values, *taken_soft = stored_soft + values,
          *gain = taken_soft + values;
    // The whole cube's brightness and colour first (the texture camera's exposure is far below the stored pictures'),
    // then, per side, what differs from place to place.
    float whole[3] = {}, level = 0.0f;
    for (uint32_t f = 0; f < 6; f++) {
        const s_pc_texture_level &top = r.info.level[0];
        const uint8_t *blocks = r.source + top.offset + (size_t)f * top.layer_pitch;
        for (uint32_t b = 0; b < n * n / 16u; b++) {
            float texels[16][3];
            reflection_decode(blocks + b / (n / 4u) * top.row_pitch + b % (n / 4u) * 16u, r.gamma != 0, texels);
            for (uint32_t t = 0; t < 48; t++)
                whole[t % 3u] += texels[t / 3u][t % 3u] / (float)(n * n * 6u);
        }
    }
    for (uint32_t c = 0; c < 3; c++) {
        double sum = 0.0;
        for (size_t i = c; i < (size_t)big * big * 18u; i += 3)
            sum += r.faces[i];
        level += whole[c] / 3.0f;
        whole[c] /= (float)(sum / (32768.0 * 6.0 * big * big)) + 1e-5f;
    }
    const float floor = level * 0.02f + 1e-4f;
    for (uint32_t f = 0; f < 6; f++) {
        const s_pc_texture_level &top = r.info.level[0];
        const uint8_t *blocks = r.source + top.offset + (size_t)f * top.layer_pitch;
        for (uint32_t by = 0; by < n / 4u; by++)
            for (uint32_t bx = 0; bx < n / 4u; bx++) {
                float texels[16][3];
                reflection_decode(blocks + by * top.row_pitch + bx * 16u, r.gamma != 0, texels);
                for (uint32_t t = 0; t < 16; t++)
                    memcpy(stored + ((by * 4u + t / 4u) * n + bx * 4u + t % 4u) * 3u, texels[t], 12);
            }
        const uint16_t *raw = r.faces + (size_t)f * big * big * 3u;
        memset(taken, 0, values * sizeof(float));
        for (uint32_t y = 0; y < big; y++)
            for (uint32_t x = 0; x < big; x++)
                for (uint32_t c = 0; c < 3; c++)
                    taken[((y / ratio) * n + x / ratio) * 3u + c] += (float)raw[(y * big + x) * 3u + c];
        for (uint32_t i = 0; i < values; i++)
            taken[i] *= whole[i % 3u] / (32768.0f * (float)(ratio * ratio));
        reflection_blur(stored, stored_soft, n);
        reflection_blur(taken, taken_soft, n);
        for (uint32_t i = 0; i < values; i++) {
            const float g = (stored_soft[i] + floor) / (taken_soft[i] + floor);
            gain[i] = (g < 0.05f ? 0.05f : g > 20.0f ? 20.0f : g) * whole[i % 3u];
        }
        for (uint32_t y = 0; y < big; y++) {
            const float fy = ((float)y + 0.5f) / (float)ratio - 0.5f;
            const uint32_t y0 = fy < 0.0f ? 0u : (uint32_t)fy, y1 = y0 + 1u < n ? y0 + 1u : n - 1u;
            const float wy = fy < 0.0f ? 0.0f : fy - (float)y0;
            for (uint32_t x = 0; x < big; x++) {
                const float fx = ((float)x + 0.5f) / (float)ratio - 0.5f;
                const uint32_t x0 = fx < 0.0f ? 0u : (uint32_t)fx, x1 = x0 + 1u < n ? x0 + 1u : n - 1u;
                const float wx = fx < 0.0f ? 0.0f : fx - (float)x0;
                const float *a = gain + (y0 * n + x0) * 3u, *b = gain + (y0 * n + x1) * 3u;
                const float *d = gain + (y1 * n + x0) * 3u, *e = gain + (y1 * n + x1) * 3u;
                const size_t at = ((size_t)y * big + x) * 3u;
                for (uint32_t c = 0; c < 3; c++) {
                    const float g = (a[c] + (b[c] - a[c]) * wx) * (1.0f - wy) + (d[c] + (e[c] - d[c]) * wx) * wy;
                    side[at + c] = (float)raw[at + c] * (1.0f / 32768.0f) * g;
                }
            }
        }
        for (uint32_t l = 0; l < levels; l++) {
            const uint32_t w = big >> l, count = (w + 3u) / 4u;
            uint8_t *out = blob + offset[l] + (size_t)f * count * count * 16u;
            if (w <= n) { // the stored picture's own level
                const s_pc_texture_level &own = r.info.level[reflection_levels(n, w) - 1u];
                for (uint32_t by = 0; by < count; by++)
                    memcpy(out + by * count * 16u,
                           r.source + own.offset + (size_t)f * own.layer_pitch + by * own.row_pitch, count * 16u);
                continue;
            }
            if (l > 0) // half of the level before it, in place
                for (uint32_t y = 0; y < w; y++)
                    for (uint32_t x = 0; x < w; x++)
                        for (uint32_t c = 0; c < 3; c++) {
                            const float *s = side + ((size_t)y * 4u * w + x * 2u) * 3u + c;
                            side[((size_t)y * w + x) * 3u + c] = (s[0] + s[3] + s[w * 6u] + s[w * 6u + 3u]) * 0.25f;
                        }
            for (uint32_t by = 0; by < count; by++)
                for (uint32_t bx = 0; bx < count; bx++) {
                    float texels[16][3];
                    for (uint32_t t = 0; t < 16; t++)
                        memcpy(texels[t], side + ((size_t)(by * 4u + t / 4u) * w + bx * 4u + t % 4u) * 3u, 12);
                    reflection_encode(texels, r.gamma != 0, out + ((size_t)by * count + bx) * 16u);
                }
        }
    }
    free(stored);
    free(side);
    memcpy(blob + bytes, r.depths, k_reflection_depth_bytes);
    bytes = whole_bytes;
    char path[560];
    reflection_path(r, path, sizeof(path));
    uint8_t *file = reflection_folder_reserve(path, (uint32_t)sizeof(s_reflection_header) + bytes)
                        ? (uint8_t *)malloc(sizeof(s_reflection_header) + bytes)
                        : 0;
    if (file != 0) {
        const s_reflection_header header = { k_reflection_magic, k_reflection_version, big, levels, bytes, g_reflection_run,
                                             { r.position[0], r.position[1], r.position[2] }, {} };
        memcpy(file, &header, sizeof(header));
        memcpy(file + sizeof(header), blob, bytes);
        port_host_write_file_atomic(path, file, (unsigned long)(sizeof(header) + bytes));
        free(file);
    }
    r.blob = blob;
    r.blob_size = bytes;
    return true;
}

bool reflection_load(s_reflection &r)
{
    char path[560];
    reflection_path(r, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (f == 0)
        return false;
    uint32_t bytes, offset[16];
    const uint32_t levels = reflection_layout(r, offset, &bytes);
    bytes += k_reflection_depth_bytes;
    s_reflection_header header;
    uint8_t *blob = 0;
    if (fread(&header, 1, sizeof(header), f) == sizeof(header) && header.magic == k_reflection_magic &&
        header.version == k_reflection_version && header.size == r.size && header.levels == levels &&
        header.bytes == bytes && (blob = (uint8_t *)malloc(bytes)) != 0 && fread(blob, 1, bytes, f) != bytes) {
        free(blob);
        blob = 0;
    }
    fclose(f);
    if (blob != 0) {
        memcpy(r.position, header.position, sizeof(r.position));
        reflection_folder_used(path, header);
    }
    r.blob = blob;
    r.blob_size = blob != 0 ? bytes : 0u;
    return blob != 0;
}

uint16_t reflection_half(float v)
{
    uint32_t bits;
    memcpy(&bits, &v, 4);
    const int exponent = (int)(bits >> 23 & 255u) - 112;
    if ((bits >> 31) != 0 || exponent <= 0) // the sky, at most a little past the far plane
        return 0;
    return exponent >= 31 ? (uint16_t)0x7bffu : (uint16_t)((uint32_t)exponent << 10 | (bits >> 13 & 0x3ffu));
}

// A side's distances: the middle of each texel. 1 / distance is linear over a flat wall, so between texels it still is.
void reflection_take_depth(const s_reflection_transfer &t, s_reflection &r)
{
    const uint32_t n = k_reflection_depth_size, step = t.pixels / n;
    uint16_t *out = r.depths + (size_t)t.face * n * n;
    const uint8_t *raw = t.mapped + t.depth_offset;
    float nearest = 0.0f, furthest = 1e30f;
    for (uint32_t i = 0; t.depth_format != 0 && step >= 2u && i < n * n; i++) {
        float sum = 0.0f;
        for (uint32_t s = 0; s < 4; s++) {
            const size_t x = i % n * step + step / 2u - (s & 1u), y = i / n * step + step / 2u - (s >> 1);
            uint32_t bits;
            float depth;
            memcpy(&bits, raw + (y * t.pixels + x) * 4u, 4);
            memcpy(&depth, &bits, 4);
            if (t.depth_format == k_gpu_format_d24_unorm_s8_uint)
                depth = (float)(bits & 0xffffffu) / 16777215.0f;
            sum += (depth * t.depth_to_inverse[0] + t.depth_to_inverse[1]) * 0.25f;
        }
        out[i] = reflection_half(sum);
        nearest = sum > nearest ? sum : nearest;
        furthest = sum < furthest ? sum : furthest;
    }
    if (g_reflection_log) {
        char line[160];
        snprintf(line, sizeof(line), "reflections: side %u depth format %u, 1 / distance %d to %d thousandths\n", t.face,
                 t.depth_format, (int)(furthest * 1000.0f), (int)(nearest * 1000.0f));
        device_log_text(line);
    }
}

// The worker's part of a side: scaled down to the picture's size in linear light
void reflection_take_side(const s_reflection_transfer &t, s_reflection &r)
{
    if (r.depths == 0 && (r.depths = (uint16_t *)calloc(k_reflection_depth_bytes, 1)) == 0)
        return;
    if (r.faces == 0 && (r.faces = (uint16_t *)calloc((size_t)r.size * r.size * 18u, 2)) == 0)
        return;
    reflection_take_depth(t, r);
    uint16_t *out = r.faces + (size_t)t.face * r.size * r.size * 3u;
    const bool bgra = t.format == k_gpu_format_b8g8r8a8_unorm;
    const bool wide = t.format == k_gpu_format_r16g16b16a16_unorm;
    float table[256];
    for (int i = 0; i < 256; i++)
        table[i] = t.linear ? (float)i / 255.0f : reflection_pwl_to_linear((float)i);
    const float share = 32768.0f / (float)(t.scale * t.scale);
    for (uint32_t y = 0; y < r.size; y++)
        for (uint32_t x = 0; x < r.size; x++) {
            float sum[3] = {};
            for (uint32_t j = 0; j < t.scale; j++)
                for (uint32_t i = 0; i < t.scale; i++) {
                    const size_t at = ((size_t)(y * t.scale + j) * t.pixels + x * t.scale + i) * (wide ? 8u : 4u);
                    if (wide) {
                        const uint16_t *s = (const uint16_t *)(t.mapped + at);
                        for (int c = 0; c < 3; c++)
                            sum[c] += (float)s[c] / 65535.0f;
                    } else {
                        const uint8_t *s = t.mapped + at;
                        sum[0] += table[s[bgra ? 2 : 0]];
                        sum[1] += table[s[1]];
                        sum[2] += table[s[bgra ? 0 : 2]];
                    }
                }
            for (uint32_t c = 0; c < 3; c++)
                out[((size_t)y * r.size + x) * 3u + c] = (uint16_t)(sum[c] * share + 0.5f);
        }
}

void reflection_worker(void *)
{
    port_gpu_thread_set_low_priority();
    reflection_folder_scan();
    port_gpu_monitor_lock(g_reflection_monitor);
    while (!__atomic_load_n(&g_reflection_stop, __ATOMIC_ACQUIRE)) {
        s_reflection *job = 0;
        uint32_t state = 0;
        const uint32_t count = __atomic_load_n(&g_reflection_count, __ATOMIC_ACQUIRE);
        const bool side = __atomic_load_n(&g_reflection_transfer.reading, __ATOMIC_ACQUIRE) == 1u;
        for (uint32_t i = 0; !side && i < count && job == 0; i++) {
            state = __atomic_load_n(&g_reflections[i].state, __ATOMIC_ACQUIRE);
            if (state == k_reflection_queued || state == k_reflection_building)
                job = &g_reflections[i];
        }
        if (!side && job == 0) {
            port_gpu_monitor_wait(g_reflection_monitor);
            continue;
        }
        port_gpu_monitor_unlock(g_reflection_monitor);
        if (side) {
            s_reflection &r = g_reflections[g_reflection_transfer.index];
            reflection_take_side(g_reflection_transfer, r);
            if (g_reflection_transfer.face == 5u)
                __atomic_store_n(&r.state, (uint32_t)(r.faces != 0 ? k_reflection_building : k_reflection_failed),
                                 __ATOMIC_RELEASE);
            __atomic_store_n(&g_reflection_transfer.reading, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&g_reflection_busy, 0u, __ATOMIC_RELEASE);
        } else if (state == k_reflection_queued) {
            __atomic_store_n(&job->state, (uint32_t)(reflection_load(*job) ? k_reflection_ready : k_reflection_wanted),
                             __ATOMIC_RELEASE);
        } else {
            const bool ok = reflection_build(*job);
            free(job->faces);
            free(job->depths);
            job->faces = job->depths = 0;
            __atomic_store_n(&job->state, (uint32_t)(ok ? k_reflection_ready : k_reflection_failed), __ATOMIC_RELEASE);
        }
        port_gpu_monitor_lock(g_reflection_monitor);
    }
    port_gpu_monitor_unlock(g_reflection_monitor);
}

void reflection_wake()
{
    port_gpu_monitor_lock(g_reflection_monitor);
    port_gpu_monitor_broadcast(g_reflection_monitor);
    port_gpu_monitor_unlock(g_reflection_monitor);
}

bool reflections_start()
{
    static int started;
    if (started != 0)
        return started > 0;
    started = -1;
    char root[400] = {};
    const char *data = getenv("HALO3_DATA");
    if (data != 0 && data[0] != 0)
        snprintf(root, sizeof(root), "%s", data);
    else if (!port_host_user_data_directory(root, sizeof(root)))
        return false;
    snprintf(g_reflection_folder, sizeof(g_reflection_folder), "%s%creflections", root, PORT_HOST_SEPARATOR);
    if (port_host_make_directories(g_reflection_folder) != 0)
        return false;
    g_reflection_dump = getenv("HALO3_REFLECTIONS_DUMP");
    g_reflection_log = g_reflection_dump != 0;
    if (g_reflection_dump != 0 && strcmp(g_reflection_dump, "log") == 0)
        g_reflection_dump = 0;
    g_reflection_monitor = port_gpu_monitor_create();
    if (g_reflection_monitor != 0)
        g_reflection_thread = port_gpu_thread_start(reflection_worker, 0);
    started = g_reflection_thread != 0 ? 1 : -1;
    return started > 0;
}

void reflections_stop()
{
    if (g_reflection_thread != 0) {
        __atomic_store_n(&g_reflection_stop, 1u, __ATOMIC_RELEASE);
        reflection_wake();
        port_gpu_thread_join(g_reflection_thread);
        g_reflection_thread = 0;
    }
    for (uint32_t i = 0; i < g_reflection_count; i++) {
        if (g_reflections[i].distances != 0)
            gpu_buffer_destroy(g_gpu, g_reflections[i].distances);
        g_reflections[i].distances = 0;
    }
    if (g_reflection_transfer.buffer != 0)
        gpu_buffer_destroy(g_gpu, g_reflection_transfer.buffer);
    g_reflection_transfer.buffer = 0;
}

// A cube texture just converted from the game's memory (`pixels`, `info`): the sharper picture to upload instead, or
// NULL (there is none yet; it is then loaded or asked for, and the texture converted again once it is there).
// Release with reflection_uploaded.
s_reflection *reflection_for(const s_port_vk_texture *texture, const void *pixels, const s_pc_texture_info &info)
{
    const uint32_t size = port_config_reflections();
    const s_xenos_texture_desc &desc = texture->source.desc;
    if (size == 0 || !g_xenos || desc.dimension != k_xenos_dimension_cube || info.pc_format != k_pc_format_bc3_unorm ||
        texture->source.base == 0 || desc.width != desc.height || desc.width < 16u || desc.width >= size ||
        info.layers != 6 || info.levels == 0 || (desc.width & (desc.width - 1u)) != 0 || !reflections_start())
        return 0;
    uint64_t hash = 0xcbf29ce484222325ull ^ desc.width;
    for (uint32_t i = 0; i + 8u <= info.total_size; i += 8) {
        uint64_t word;
        memcpy(&word, (const uint8_t *)pixels + i, 8);
        hash = (hash ^ word) * 0x100000001b3ull;
        hash ^= hash >> 29;
    }
    const uint32_t count = g_reflection_count;
    s_reflection *r = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (g_reflections[i].hash == hash && g_reflections[i].size == size)
            r = &g_reflections[i];
        else if (g_reflections[i].key == texture->key)
            __atomic_store_n(&g_reflections[i].key, (const void *)0, __ATOMIC_RELEASE);
    }
    if (r == 0) {
        if (count >= k_reflection_capacity)
            return 0;
        r = &g_reflections[count];
        r->source = (uint8_t *)malloc(info.total_size);
        if (r->source == 0)
            return 0;
        memcpy(r->source, pixels, info.total_size);
        r->hash = hash;
        r->size = size;
        r->stored = desc.width;
        r->stored_levels = info.levels;
        r->gamma = xenos_d3dformat_sign(desc.d3d_format, 0) == 3u;
        r->info = info;
        r->key = texture->key;
        r->state = k_reflection_queued;
        __atomic_store_n(&g_reflection_count, count + 1u, __ATOMIC_RELEASE);
        reflection_wake();
        return 0;
    }
    __atomic_store_n(&r->key, texture->key, __ATOMIC_RELEASE);
    const uint32_t state = __atomic_load_n(&r->state, __ATOMIC_ACQUIRE);
    if (state == k_reflection_done) { // evicted and bound again
        __atomic_store_n(&r->state, (uint32_t)k_reflection_queued, __ATOMIC_RELEASE);
        reflection_wake();
    }
    return state == k_reflection_ready && r->blob != 0 ? r : 0;
}

void reflection_uploaded(s_reflection *r)
{
    if (r->distances == 0 && g_gpu->caps.buffer_device_address) {
        // each texel with the ones to its right, below, and below right: a look between them is one read
        const uint32_t n = k_reflection_depth_size;
        uint16_t *four = (uint16_t *)calloc(k_reflection_depth_bytes, 4);
        if (four != 0) {
            const uint8_t *depths = r->blob + r->blob_size - k_reflection_depth_bytes;
            for (uint32_t y = 0; y < n * 6u; y++)
                if (y % n != n - 1u) // never asked for in the last row and column
                    for (uint32_t x = 0; x + 1u < n; x++) {
                        memcpy(four + (y * n + x) * 4u, depths + (y * n + x) * 2u, 4);
                        memcpy(four + (y * n + x) * 4u + 2u, depths + ((y + 1u) * n + x) * 2u, 4);
                    }
            r->distances = gpu_buffer_create(g_gpu, k_reflection_depth_bytes * 4u,
                                             k_gpu_buffer_storage | k_gpu_buffer_transfer_dst, k_gpu_memory_gpu);
            if (r->distances != 0 &&
                gpu_buffer_upload(g_gpu, r->distances, 0, four, k_reflection_depth_bytes * 4u) != k_gpu_ok) {
                gpu_buffer_destroy(g_gpu, r->distances);
                r->distances = 0;
            }
            free(four);
        }
        if (r->distances != 0)
            gpu_buffer_device_address(g_gpu, r->distances, &r->address[0], &r->address[1]);
    }
    free(r->blob);
    r->blob = 0;
    r->touched = 0;
    __atomic_store_n(&r->state, (uint32_t)k_reflection_done, __ATOMIC_RELEASE);
}

// Once a frame on the draw thread: the side the GPU finished goes to the worker, and textures whose sharper picture
// arrived are converted again.
void reflections_frame()
{
    static uint32_t s_size;
    const uint32_t size = port_config_reflections();
    const uint32_t count = g_reflection_count;
    if (size != s_size) { // the setting changed: every reflection is asked for again at its size
        s_size = size;
        for (uint32_t i = 0; i < g_textures.count; i++)
            if (g_textures.items[i].image != 0 && !g_textures.items[i].resolved &&
                g_textures.items[i].dimension == k_xenos_dimension_cube)
                port_vk_resource_touched(g_textures.items[i].key);
    }
    if (count == 0)
        return;
    s_reflection_transfer &t = g_reflection_transfer;
    if (t.serial != 0 && g_frame_serial - t.serial > g_gpu->caps.frames_in_flight) {
        t.serial = 0;
        gpu_buffer_invalidate(g_gpu, t.buffer);
        t.mapped = (const uint8_t *)gpu_buffer_mapped(g_gpu, t.buffer);
        __atomic_store_n(&t.reading, 1u, __ATOMIC_RELEASE);
        reflection_wake();
    }
    for (uint32_t i = 0; i < count; i++)
        if (g_reflections[i].key != 0 && g_reflections[i].size == size && !g_reflections[i].touched &&
            __atomic_load_n(&g_reflections[i].state, __ATOMIC_ACQUIRE) == k_reflection_ready) {
            g_reflections[i].touched = 1;
            port_vk_resource_touched(g_reflections[i].key);
            return; // one a frame: each is an upload of 2 MB (512) or 8 MB (1024)
        }
}

// A side the game has just drawn into `key` (a resolve): copied back
void reflection_side(uint32_t index, uint32_t face, const void *key, const s_port_d3d_texture_source &source,
                     const float depth_to_inverse[2])
{
    s_reflection_transfer &t = g_reflection_transfer;
    s_reflection &r = g_reflections[index];
    s_texture_entry *entry = begin_frame() ? resolved_entry(key, source) : 0;
    const uint32_t scale = entry != 0 && entry->resolved_scale != 0 ? entry->resolved_scale : g_res_scale;
    const uint32_t format = entry != 0 ? entry->host_format : 0u;
    const uint32_t bytes = format == k_gpu_format_r16g16b16a16_unorm ? 8u
                           : format == k_gpu_format_b8g8r8a8_unorm || format == k_gpu_format_r8g8b8a8_unorm ? 4u
                                                                                                           : 0u;
    const uint32_t pixels = r.size * scale, picture = pixels * pixels * bytes, size = picture + pixels * pixels * 4u;
    s_target_entry *depth = g_bound_depth;
    if (bytes != 0 && entry->width == r.size && entry->height == r.size && t.serial == 0) {
        if (t.buffer != 0 && t.buffer_size < size) {
            gpu_buffer_retire(g_gpu, t.buffer);
            t.buffer = 0;
        }
        if (t.buffer == 0) {
            t.buffer = gpu_buffer_create(g_gpu, size, k_gpu_buffer_transfer_dst, k_gpu_memory_readback);
            t.buffer_size = size;
        }
        if (t.buffer != 0) {
            t.depth_format = 0;
            if (depth != 0 && depth->image != 0 && depth->width == r.size && depth->height == r.size &&
                (depth->scale != 0 ? depth->scale : g_res_scale) == scale &&
                (depth->host_format == k_gpu_format_d32_sfloat_s8_uint || depth->host_format == k_gpu_format_d24_unorm_s8_uint)) {
                logical_sync(depth);
                materialize_target_contents(depth);
                gpu_cmd_copy_image_to_buffer(g_gpu, depth->image, 0, 0, 0, 0, pixels, pixels, t.buffer, picture);
                t.depth_format = depth->host_format;
            }
            t.depth_offset = picture;
            memcpy(t.depth_to_inverse, depth_to_inverse, sizeof(t.depth_to_inverse));
            gpu_cmd_copy_image_to_buffer(g_gpu, entry->image, 0, 0, 0, 0, pixels, pixels, t.buffer, 0);
            if (!gpu_rendering(g_gpu, 0, 0))
                clear_pass_attachments();
            t.index = index, t.face = face, t.pixels = pixels, t.scale = scale;
            t.format = format, t.linear = entry->linear_storage;
            t.serial = g_frame_serial;
            return;
        }
    }
    static bool reported;
    if (!reported) {
        reported = true;
        char line[160];
        snprintf(line, sizeof(line), "reflections: a side could not be read (host format %u, %ux%u, scale %u)\n", format,
                 entry != 0 ? entry->width : 0u, entry != 0 ? entry->height : 0u, scale);
        device_log_text(line);
    }
    __atomic_store_n(&r.state, (uint32_t)k_reflection_failed, __ATOMIC_RELEASE);
    __atomic_store_n(&g_reflection_busy, 0u, __ATOMIC_RELEASE);
}

#endif
