#pragma once

// BC5_SNORM stores two independent signed BC4 blocks. Strengthen small
// slopes, tapering the gain to zero at the extremes. Never change the
// endpoint ordering that selects the decoder's interpolation mode.
static inline int material_detail_endpoint(int v, unsigned mip)
{
    const int a = v < 0 ? -v : v;
    if (a >= 127 || mip >= 4)
        return v;
    // A smooth shoulder leaves steep slopes alone. Round to nearest so
    // small normal variations survive quantisation at the closest mip.
    static const int strength[] = { 85, 55, 28, 10 };
    const int base = (a * (127 - a) * strength[mip] + 6350) / 12700;
    // Give shallow relief more contrast without further boosting steep
    // normals. With t = a / 127 the curve t + k*t*(1-t)^2 stays increasing
    // for k < 3. Keep the previous response where the curves cross.
    static const int shallow[] = { 240, 170, 100, 35 };
    const int fine = (a * (127 - a) * (127 - a) * shallow[mip] + 806450) / 1612900;
    const int gain = fine > base ? fine : base;
    return v < 0 ? v - gain : v + gain;
}

static inline void material_detail_bc5(unsigned char *data, unsigned width, unsigned height,
                                       unsigned pitch, unsigned mip)
{
    if (mip >= 4)
        return;
    for (unsigned y = 0; y < height; y += 4) {
        unsigned char *block = data + (y / 4) * pitch;
        for (unsigned x = 0; x < width; x += 4, block += 16) {
            for (unsigned c = 0; c < 16; c += 8) {
                const int a = static_cast<signed char>(block[c]);
                const int b = static_cast<signed char>(block[c + 1]);
                int u = material_detail_endpoint(a, mip);
                int v = material_detail_endpoint(b, mip);
                // Rounding can merge adjacent endpoints. Keep their order
                // with a one-code adjustment instead of dropping the gain
                // for the entire block (visible seams on smooth slopes).
                if (a > b && u == v) {
                    if (u > 0)
                        --v;
                    else
                        ++u;
                }
                block[c] = static_cast<unsigned char>(u);
                block[c + 1] = static_cast<unsigned char>(v);
            }
        }
    }
}

// Biased CTX1 has already been expanded to signed XY pairs by texture_convert.
// Use the same scale for both components to preserve the direction of the
// normal. Bound the gain by the remaining distance to the unit circle.
static inline void material_detail_ctx1(unsigned char *data, unsigned width, unsigned height,
                                        unsigned pitch, unsigned mip)
{
    if (mip >= 4)
        return;
    for (unsigned y = 0; y < height; ++y) {
        unsigned char *p = data + y * pitch;
        for (unsigned x = 0; x < width; ++x, p += 2) {
            const int u = static_cast<signed char>(p[0]);
            const int v = static_cast<signed char>(p[1]);
            const int au = u < 0 ? -u : u;
            const int av = v < 0 ? -v : v;
            // Conservative integer upper bound for length: max + min/2.
            const int radius = au > av ? au + (av + 1) / 2 : av + (au + 1) / 2;
            if (!radius || radius >= 127)
                continue;
            const int scale = material_detail_endpoint(radius, mip);
            const int a = (au * scale + radius / 2) / radius;
            const int b = (av * scale + radius / 2) / radius;
            if (a * a + b * b <= 127 * 127) {
                p[0] = static_cast<unsigned char>(u < 0 ? -a : a);
                p[1] = static_cast<unsigned char>(v < 0 ? -b : b);
            }
        }
    }
}
