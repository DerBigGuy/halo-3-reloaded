#ifndef PORT_D3D_REFLECTION_TRACE_H
#define PORT_D3D_REFLECTION_TRACE_H

// Adds reflection_trace.glsl to a translated pixel shader (the Reflections setting): every lookup in the environment
// maps at fetch constants 1 and 2 (environment_mapping.fx) takes the direction reflection_trace gives for it. The
// shader pack itself stays as it is. The level of the picture it asks for goes through reflection_blur.
#include "reflection_trace_spirv.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The new code (malloc'd, *out_size bytes), or NULL when the module has no such lookup (it is then used as it is).
static inline uint32_t *vulkan_spirv_patch_reflections(const uint32_t *code, size_t size_bytes, size_t *out_size)
{
    enum {
        op_memory_model = 14, op_entry_point = 15, op_capability = 17, op_import = 11, op_pointer = 32, op_struct = 30,
        op_function = 54, op_variable = 59, op_load = 61, op_decorate = 71, op_construct = 80, op_sampled_image = 86,
        op_sample_explicit = 88, op_call = 57, op_constant = 43,
        physical_addresses = 5347, physical_addressing = 5348, first_binding = 65, /* XE_BINDING_TEX_CUBE + 1 */
    };
    const size_t words = size_bytes / 4;
    if (code == 0 || words < 5 || code[0] != 0x07230203u || code[3] == 0 || code[3] > (1u << 20))
        return 0;
    const uint32_t bound = code[3];
    struct s_id {
        uint32_t source; // a load's pointer, a sampled image's image
        uint8_t slot;    // an environment map variable: 1 + its slot
        uint8_t traced;  // a direction to replace: 1 + its slot
    };
    s_id *ids = (s_id *)calloc(bound, sizeof(s_id));
    uint32_t *map = (uint32_t *)calloc(k_reflection_trace_bound, sizeof(uint32_t));
    uint32_t imported = 0, fragment = 0, fragment_type = 0, calls = 0, samples = 0;
    size_t notes_end = 0, functions = 0, capabilities_end = 0;
    bool ok = ids != 0 && map != 0, addresses = false;
    const auto length_at = [&](size_t i) -> uint32_t { return code[i] >> 16; };
    for (size_t i = 5; ok && i < words; i += length_at(i)) {
        const uint32_t *w = code + i, n = length_at(i), op = w[0] & 0xffffu;
        if (n == 0 || i + n > words) {
            ok = false;
            break;
        }
        if (op == op_capability) {
            capabilities_end = i + n;
            addresses |= w[1] == physical_addresses;
        } else if (op == op_import) {
            imported = n >= 3 && memcmp(w + 2, "GLSL.std.450", 13) == 0 ? w[1] : imported;
        } else if (op >= 71 && op <= 72) {
            notes_end = i + n;
            if (op == op_decorate && n >= 4 && w[2] == 33u && w[3] >= first_binding && w[3] < first_binding + 2u && w[1] < bound)
                ids[w[1]].slot = (uint8_t)(1u + w[3] - first_binding);
            else if (op == op_decorate && n >= 4 && w[2] == 11u && w[3] == 15u)
                fragment = w[1];
        } else if (op == op_variable && w[2] == fragment) {
            fragment_type = w[1];
        } else if (op == op_pointer && n >= 4) {
            if (w[1] < bound)
                ids[w[1]].source = w[3];
        } else if (op == op_function) {
            functions = functions != 0 ? functions : i;
        } else if ((op == op_load || op == op_sampled_image) && n >= 4 && w[2] < bound) {
            ids[w[2]].source = w[3];
        } else if (op == op_sample_explicit && n >= 5 && w[3] < bound && w[4] < bound) {
            const uint32_t image = ids[w[3]].source, variable = image < bound ? ids[image].source : 0u;
            samples += variable < bound && ids[variable].slot != 0;
            if (variable < bound && ids[variable].slot != 0 && ids[w[4]].traced == 0) {
                ids[w[4]].traced = ids[variable].slot;
                calls++;
            }
        }
    }
    const size_t notes = sizeof(k_reflection_trace_notes) / 4, types = sizeof(k_reflection_trace_types) / 4,
                 body = sizeof(k_reflection_trace_body) / 4;
    uint32_t *out = 0;
    if (ok && calls != 0 && imported != 0 && fragment != 0 && fragment_type != 0 && fragment_type < bound &&
        notes_end != 0 && functions > notes_end && capabilities_end != 0)
        out = (uint32_t *)malloc((words + notes + types + body + 32u + calls * 16u + samples * 8u) * 4u);
    if (out == 0) {
        free(ids);
        free(map);
        return 0;
    }
    uint32_t next = bound, constant[2] = {};
    size_t at = 0;
    const auto put = [&](const uint32_t *w, size_t n) {
        memcpy(out + at, w, n * 4u);
        at += n;
    };
    // One of the added instructions in this module's ids (new ones as they are first named)
    const auto add = [&](const uint32_t *w, const uint32_t *marks, size_t first) {
        for (uint32_t k = 0, n = w[0] >> 16; k < n; k++) {
            uint32_t v = w[k];
            if ((marks[(first + k) >> 5] >> ((first + k) & 31u) & 1u) != 0) {
                if (map[v] == 0)
                    map[v] = next++;
                v = map[v];
            }
            out[at++] = v;
        }
    };
    map[k_reflection_trace_import] = imported;
    const uint32_t vector4 = ids[fragment_type].source;
    // Types and constants the module already has may not be declared again (structures and arrays may)
    for (size_t i = 0; i < types; i += k_reflection_trace_types[i] >> 16) {
        const uint32_t *w = k_reflection_trace_types + i, n = w[0] >> 16, op = w[0] & 0xffffu;
        if (op >= 28 && op <= 30)
            continue;
        const uint32_t result = op >= 41 ? 2u : 1u;
        if (op == op_variable)
            continue;
        for (size_t j = notes_end; j < functions && map[w[result]] == 0; j += length_at(j)) {
            if (code[j] != w[0])
                continue;
            bool same = true;
            for (uint32_t k = 1; k < n && same; k++) {
                const bool id = (k_reflection_trace_types_ids[(i + k) >> 5] >> ((i + k) & 31u) & 1u) != 0;
                same = k == result || code[j + k] == (id ? map[w[k]] : w[k]);
            }
            if (same)
                map[w[result]] = code[j + result];
        }
        if (map[w[result]] == 0)
            map[w[result]] = next++;
    }
    const uint32_t *f = k_reflection_trace_body;
    while ((f[0] & 0xffffu) != op_function || f[2] != k_reflection_trace_function)
        f += f[0] >> 16;
    const uint32_t vector3 = map[f[1]], *parameter = f + (f[0] >> 16);
    const uint32_t unsigned_int = map[parameter[(parameter[0] >> 16) + 1u]];
    map[k_reflection_trace_function] = next++;
    map[k_reflection_blur_function] = next++;
    f = k_reflection_trace_body;
    while ((f[0] & 0xffffu) != op_function || f[2] != k_reflection_blur_function)
        f += f[0] >> 16;
    const uint32_t scalar = map[f[1]];
    constant[0] = next++;
    constant[1] = next++;
    for (size_t i = 0; i < words; i += i == 0 ? 5u : length_at(i)) {
        if (i == 0) {
            put(code, 5);
            continue;
        }
        const uint32_t *w = code + i, n = length_at(i), op = w[0] & 0xffffu;
        if (i == functions) {
            for (size_t k = 0; k < types; k += k_reflection_trace_types[k] >> 16) {
                const uint32_t *t = k_reflection_trace_types + k, kind = t[0] & 0xffffu;
                const uint32_t mapped = map[t[kind >= 41 ? 2 : 1]];
                if (mapped == 0 || mapped >= bound)
                    add(t, k_reflection_trace_types_ids, k);
            }
            for (uint32_t s = 0; s < 2; s++) {
                const uint32_t c[4] = { 4u << 16 | op_constant, unsigned_int, constant[s], s };
                put(c, 4);
            }
        }
        if (op == op_construct && n == 6 && w[2] < bound && ids[w[2]].traced != 0 && w[1] == vector3) {
            const uint32_t plain = next++, loaded = next++;
            const uint32_t made[6] = { w[0], w[1], plain, w[3], w[4], w[5] };
            const uint32_t load[4] = { 4u << 16 | op_load, vector4, loaded, fragment };
            const uint32_t call[7] = { 7u << 16 | op_call, w[1], w[2], map[k_reflection_trace_function], plain,
                                       constant[ids[w[2]].traced - 1u], loaded };
            put(made, 6);
            put(load, 4);
            put(call, 7);
            calls--;
            continue;
        }
        if (op == op_sample_explicit && n >= 7 && (w[5] & 3u) == 2u && w[3] < bound) { // its level is the first operand
            const uint32_t image = ids[w[3]].source, variable = image < bound ? ids[image].source : 0u;
            if (variable < bound && ids[variable].slot != 0) {
                const uint32_t level = next++;
                const uint32_t call[6] = { 6u << 16 | op_call, scalar, level, map[k_reflection_blur_function], w[6],
                                           constant[ids[variable].slot - 1u] };
                put(call, 6);
                put(w, n);
                out[at - n + 6u] = level;
                continue;
            }
        }
        put(w, n);
        if (op == op_entry_point) {
            out[at - n] += 1u << 16;
            if (map[k_reflection_trace_block] == 0)
                map[k_reflection_trace_block] = next++;
            out[at++] = map[k_reflection_trace_block];
        } else if (op == op_memory_model) {
            out[at - 2] = physical_addressing;
        }
        if (i + n == capabilities_end && !addresses) {
            const uint32_t c[2] = { 2u << 16 | op_capability, physical_addresses };
            put(c, 2);
        }
        if (i + n == notes_end)
            for (size_t k = 0; k < notes; k += k_reflection_trace_notes[k] >> 16)
                add(k_reflection_trace_notes + k, k_reflection_trace_notes_ids, k);
    }
    for (size_t k = 0; k < body; k += k_reflection_trace_body[k] >> 16)
        add(k_reflection_trace_body + k, k_reflection_trace_body_ids, k);
    out[3] = next;
    free(ids);
    free(map);
    if (calls != 0) { // a direction made some other way than the translator does
        free(out);
        return 0;
    }
    *out_size = at * 4u;
    return out;
}

#endif
