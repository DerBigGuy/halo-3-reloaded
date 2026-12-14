// CPU-only. clang++ -std=c++17 port/tools/tests/controls_mouse.cpp -o controls_mouse_test
#include <cmath>
#include <cstdio>
#include "../../probe/extra/controls_map.h"
#include "../../probe/extra/controls_mouse.inl"

using namespace controls_mouse;
static mesh shape;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static part target(float x, float y)
{
    for (const hit &h : shape.hits)
        if (x >= h.x0 && y >= h.y0 && x < h.x1 && y < h.y1)
            return h.region;
    return outline; // no binding here
}

static float area(point a, point b, point c)
{
    return (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
}

// Sample the same triangular coverage ramp as the screen shader.
static float coverage(part region, float x, float y)
{
    float best = 0;
    for (int i = 0; i < shape.count; i += 3) {
        const vertex *v = shape.vertices + i;
        if (v->region != region) continue;
        const point a = v[0].p, b = v[1].p, c = v[2].p, p = {x,y};
        const float total = area(a,b,c);
        if (std::fabs(total) < 0.00001f) continue;
        float u = area(p,b,c)/total, w = area(a,b,p)/total, t = 1-u-w;
        if (u < -0.0001f || t < -0.0001f || w < -0.0001f) continue;
        float alpha = u*!v[0].transparent + t*!v[1].transparent + w*!v[2].transparent;
        if (alpha > best) best = alpha;
    }
    return best;
}

int main()
{
    controls_binding_dialog d = {};
    CHECK(!d.step(1));
    d.mode = k_bind_pick;
    for (int a = 0; a < k_controls_map_actions; ++a)
        if (a != PORT_KBM_PAUSE) d.entries[d.count++] = a;
    d.edit.before.codes[0][0] = k_port_key_w;
    CHECK(d.step(0) && d.slot == 1);
    CHECK(d.select(k_bind_cell + 1) && d.slot == 0);
    CHECK(d.select(k_bind_cell) && d.slot == 1);
    CHECK(d.select(k_bind_cell + 3) && d.slot == 0 && d.cursor == 1);
    CHECK(d.select(k_bind_cell + 5) && d.slot == 1);
    CHECK(!d.select(k_bind_apply) && d.select(k_bind_assign));
    d.page(-1);
    CHECK(d.first() == 2 * k_bind_rows && d.last() == d.count);
    CHECK(!d.select(k_bind_cell) && !d.select(k_bind_cell + 3 * d.count));
    d.page(1);
    CHECK(d.first() == 0 && d.cursor == 0);
    CHECK(d.step(-1) && d.cursor == d.count - 1);
    CHECK(d.step(1) && d.cursor == 0);
    d.edit.after.codes[1][1] = k_port_key_w;
    d.review();
    CHECK(d.count == 2 && d.entries[0] == 0 && d.entries[1] == 3);
    CHECK(!d.select(k_bind_cell) && !d.select(k_bind_assign));

    CHECK(ink == 0xff768ca9);
    const float scales[] = {0.35f, 147.5f/358, 0.69f, 1.0f, 1.38f, 2.06f};
    for (float scale : scales) {
        shape.build(scale);
        CHECK(shape.count > 0 && shape.count <= mesh::capacity && shape.count % 3 == 0);
        for (int i = 0; i < shape.count; ++i) {
            const vertex &v = shape.vertices[i];
            CHECK(v.region < part_count && v.region == shape.vertices[i-i%3].region);
            CHECK(std::isfinite(v.p.x) && std::isfinite(v.p.y));
            CHECK(v.p.x >= -2 && v.p.x <= width+2 && v.p.y >= -2 && v.p.y <= height+2);
        }
        for (const hit &h : shape.hits)
            CHECK(h.x0 < h.x1 && h.y0 < h.y1);
        CHECK(target(50,68) == left && target(178,68) == right);
        CHECK(target(117,46) == wheel_up && target(117,68) == middle && target(117,90) == wheel_down);
        CHECK(target(10,170) == forward && target(7,195) == back);
        CHECK(target(4,4) == outline && target(117,210) == outline);
        CHECK(coverage(left,50,68) > 0.99f && coverage(right,178,68) > 0.99f);
        CHECK(coverage(wheel_up,117,46) > 0.99f && coverage(middle,117,68) > 0.99f);
        CHECK(coverage(wheel_down,117,90) > 0.99f && coverage(wheel_up,102,35) == 0);
        CHECK(coverage(outline,117,25) > 0.99f && coverage(outline,117,121) > 0.99f);
        CHECK(coverage(outline,78,143) > 0.99f && coverage(outline,78,148) == 0);
        CHECK(coverage(outline,116.5f,356.499f) > 0.99f && coverage(outline,117,210) == 0);
        CHECK(coverage(forward,9.89057f,162.095f) > 0.99f && coverage(back,3.97695f,202.817f) > 0.99f);
    }
    return 0;
}
