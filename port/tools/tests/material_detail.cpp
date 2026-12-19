// CPU only. Compile with clang++ -Wall -Wextra -Werror material_detail.cpp
#include "../../sdk/d3d/material_detail.h"
#include <cassert>
#include <cstring>

int main()
{
    for (unsigned mip = 0; mip <= 4; ++mip) {
        for (int a = -128; a <= 127; ++a) {
            for (int b = -128; b <= 127; ++b) {
                unsigned char bytes[16];
                memset(bytes, 0x55, sizeof(bytes));
                bytes[0] = bytes[8] = static_cast<unsigned char>(a);
                bytes[1] = bytes[9] = static_cast<unsigned char>(b);
                material_detail_bc5(bytes, 4, 4, 16, mip);
                const int u = static_cast<signed char>(bytes[0]);
                const int v = static_cast<signed char>(bytes[1]);
                assert((a > b) == (u > v));
                assert(mip < 4 || (u == a && v == b));
                unsigned char pair[4] = {static_cast<unsigned char>(a), static_cast<unsigned char>(b), 77, 88};
                material_detail_ctx1(pair, 1, 1, 4, mip);
                const int x = static_cast<signed char>(pair[0]);
                const int y = static_cast<signed char>(pair[1]);
                assert(pair[2] == 77 && pair[3] == 88);
                assert(mip < 4 || (x == a && y == b));
                assert(a * x >= a * a && b * y >= b * b);
                assert((x == a && y == b) || x * x + y * y <= 127 * 127);
                assert(!memcmp(bytes, bytes + 8, 8));
                for (int i = 2; i < 8; ++i)
                    assert(bytes[i] == 0x55);
            }
        }
    }
    for (int slope = 0; slope < 127; ++slope) {
        for (unsigned mip = 0; mip < 4; ++mip) {
            const int result = material_detail_endpoint(slope, mip);
            assert(result <= material_detail_endpoint(slope + 1, mip));
            assert(result >= material_detail_endpoint(slope, mip + 1));
            assert(result == -material_detail_endpoint(-slope, mip));
        }
    }
    assert(material_detail_endpoint(10, 0) == 30);
    assert(material_detail_endpoint(90, 0) == 112);
    unsigned char xy[6] = {1, 0, 11, 12, 0, 50};
    material_detail_ctx1(xy, 1, 2, 4, 0);
    assert(xy[0] == 3 && xy[1] == 0 && xy[2] == 11 && xy[3] == 12 && xy[4] == 0 && xy[5] == 94);
    unsigned char data[48] = {};
    data[0] = data[16] = data[32] = 50;
    material_detail_bc5(data, 4, 8, 32, 0);
    assert(data[0] == 94 && data[16] == 50 && data[32] == 94);
    assert(material_detail_endpoint(-50, 1) == -81);
    assert(material_detail_endpoint(0, 0) == 0);
    assert(material_detail_endpoint(127, 0) == 127);
}
