#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

// The Reflections setting: where a reflected ray really lands. Halo 3 looks its reflection pictures up by direction
// alone, as if all they show were infinitely far, so near things look too large and slide along with the viewer.
// The pictures the game retakes come with how far everything in them is; the ray is followed through that, and the
// direction from the picture's place to where it lands is looked up instead.
//
// vulkan_spirv_patch_reflections (reflection_trace.h) adds reflection_trace to the pack's pixel shaders.
// Rebuild reflection_trace_spirv.h with port/tools/reflection_trace.py.
//
// The cube's space is the world's with y negated, as the environment mapping shaders look it up.

const int k_size = 256; // k_reflection_depth_size
const int k_steps = 64; // fewer miss what is close by, and leave a mesh of wrong pixels
const int k_again = 4;  // after passing behind something nearer, the next step is this much shorter

// 1 / distance along the side's axis, half floats: linear over a flat wall, 0 for the sky. Each texel comes with the
// ones to its right, below, and below right, so that a look between them is one read.
layout(buffer_reference, std430, buffer_reference_align = 8) readonly buffer Depths { uvec2 four[]; };

layout(set = 0, binding = 0, std140) uniform XeReflection {
    layout(offset = 288) vec4 ray_x; // xe_system.reflection_*; w of this and the next: the last level for reflection_blur, a picture each
    vec4 ray_y;
    vec4 ray_0;
    vec4 eye[2];   // from the picture's place to the camera; w: 0 without distances, else 1 + the levels down to 128 wide
    uvec4 depths;  // the two pictures' addresses; 0: taken somewhere else than what is drawn, nothing to follow
};

// How far behind what the picture shows p / scale is: > 0 hidden, < 0 in the open (times scale)
float behind(const in uvec2 address, const in vec3 p, const in float scale)
{
    const vec3 a = abs(p);
    float major;
    vec2 st;
    int face;
    if (a.x >= a.y && a.x >= a.z) {
        major = a.x, face = p.x < 0.0 ? 1 : 0, st = vec2(p.x < 0.0 ? p.z : -p.z, -p.y);
    } else if (a.y >= a.z) {
        major = a.y, face = p.y < 0.0 ? 3 : 2, st = vec2(p.x, p.y < 0.0 ? -p.z : p.z);
    } else {
        major = a.z, face = p.z < 0.0 ? 5 : 4, st = vec2(p.z < 0.0 ? -p.x : p.x, -p.y);
    }
    // between the texels: a surface seen at a slant would stop the rays that leave it, and be missed by some that land
    const vec2 texel = clamp((st / max(major, 1e-6) * 0.5 + 0.5) * float(k_size) - 0.5, 0.0, float(k_size - 1));
    const ivec2 c = min(ivec2(texel), ivec2(k_size - 2));
    const vec2 f = texel - vec2(c);
    const uvec2 four = Depths(address).four[(face * k_size + c.y) * k_size + c.x];
    const vec2 left_right = mix(unpackHalf2x16(four.x), unpackHalf2x16(four.y), f.y);
    const float inverse = mix(left_right.x, left_right.y, f.x);
    return major * inverse - scale;
}

// How much to trust where a ray landed. A level's area has one picture for all of it, which cannot see some of its
// surfaces (Narrows outside: taken above the roof). Their rays come out into the picture somewhere unrelated, so those
// keep the direction alone. Just behind something is fine.
const float k_open_trusted = 0.15, k_open_lost = 0.4;    // where along the ray (s) the picture first sees it
const float k_hidden_trusted = 1.0, k_hidden_lost = 2.0; // how much further the surface is than what hides it, less 1

vec3 reflection_found(const in vec3 direction, const in vec3 found, const in float open, const in float hidden)
{
    const float trust = (1.0 - smoothstep(k_open_trusted, k_open_lost, open)) *
                        (1.0 - smoothstep(k_hidden_trusted, k_hidden_lost, hidden));
    return mix(normalize(direction), normalize(found), trust);
}

vec3 reflection_trace(const in vec3 direction, const in uint slot, const in vec4 fragment)
{
    const uvec2 address = slot == 0u ? depths.xy : depths.zw;
    if (eye[slot].w == 0.0 || address == uvec2(0))
        return direction;
    const vec3 start = eye[slot].xyz + (ray_0.xyz + ray_x.xyz * fragment.x + ray_y.xyz * fragment.y) / fragment.w;
    // the ray as start * (1 - s) + toward * s, over (1 - s): s = 1 is infinitely far, the direction alone
    const vec3 toward = normalize(direction) * max(length(start), 0.25);
    vec3 found = direction;
    const float fast = 1.0 / float(k_steps), slow = fast / float(k_again);
    float before = 0.0, g_before = 0.0, width = fast; // only a ray that was in the open (< 0) can land
    float open = -1.0, hidden = 0.0;
    for (int i = 0; i < k_steps * k_again && before < 0.9999; i++) {
        const float s = min(before + width, 1.0);
        const float g = behind(address, mix(start, toward, s), 1.0 - s);
        if (i == 0) {
            hidden = g;
            if (hidden >= k_hidden_lost)
                return direction;
        }
        if (open < 0.0) {
            if (g < 0.0)
                open = mix(before, s, g_before / (g_before - g));
            else if (s >= k_open_lost)
                return direction;
        }
        if (g > 0.0 && g_before < 0.0) {
            float low = before, high = s, g_low = g_before, g_high = g;
            for (int j = 0; j < 4; j++) {
                const float m = (low + high) * 0.5, g_m = behind(address, mix(start, toward, m), 1.0 - m);
                if (g_m > 0.0)
                    high = m, g_high = g_m;
                else
                    low = m, g_low = g_m;
            }
            found = mix(start, toward, mix(low, high, g_low / (g_low - g_high)));
            // far behind at once: the ray passed behind something nearer the picture's place. What comes after it
            // counts, if the picture saw it.
            if (g_high < (1.0 - high) * 0.2 + 0.02)
                return reflection_found(direction, found, open, hidden);
            if (width > slow) { // and it may come within this very step
                width = slow;
                continue;
            }
        }
        before = s;
        g_before = g;
        width = fast;
    }
    return reflection_found(direction, found, open, hidden);
}

// The blur a material asks for (environment_mapping.fx: its roughness, or how fast the direction changes) is a level of
// the stored picture: the same softness is further down the larger one. Most stored ones are 128, 64 or 32 wide, for
// the room they take (a few 256); the small ones count as 128 here, or the surfaces near a small one would show
// nothing but haze. Only what asks for next to none is sharper than 128.
float reflection_blur(const in float level, const in uint slot)
{
    if (eye[slot].w == 0.0)
        return level;
    return min(level + (eye[slot].w - 1.0) * clamp(level * 2.0, 0.0, 1.0), slot == 0u ? ray_x.w : ray_y.w);
}

layout(location = 0) in vec3 in_direction;
layout(location = 0) out vec4 out_color;
void main()
{
    const vec3 traced = reflection_trace(in_direction, 0u, gl_FragCoord); // reflection_trace.py: this one first
    out_color = vec4(traced, reflection_blur(in_direction.x, 0u));
}
