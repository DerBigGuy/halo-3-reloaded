// Mouse artwork in its original 230 x 358 SVG viewBox. The UI keeps one mesh
// per current scale and supplies the live binding colours when submitting it.
namespace controls_mouse {

enum part { outline, left, right, wheel_up, middle, wheel_down, forward, back, part_count };
const unsigned long ink = 0xff768ca9;
const float width = 230.0f, height = 358.0f;

struct point { float x, y; };
struct curve { point a, b, end; };

// Clockwise from the upper left shoulder.
const point start = {33.5361f, 29.4991f};
const curve body[] = {
    {{47.5361f,15.4991f}, {78.5f,1.50009f}, {116.5f,1.5f}},
    {{153,1.5f}, {185.464f,15.5f}, {199.464f,29.5f}},
    {{211,41.0362f}, {219.6f,68.8f}, {216,110}},
    {{211.5f,161.5f}, {227,223.5f}, {228.001f,241.5f}},
    {{228.614f,252.528f}, {228,346.499f}, {116.5f,356.499f}},
    {{5.00013f,346.499f}, {4.38663f,252.527f}, {4.99967f,241.499f}},
    {{6.00026f,223.499f}, {21.5002f,161.499f}, {17.0002f,109.999f}},
    {{13.4002f,68.7991f}, {22,41.0352f}, start}
};
const point side_start = {15.6691f,159.337f};
const curve side[] = {
    {{14.1597f,158.471f}, {10.891f,157.81f}, {9.89057f,162.095f}},
    {{8.64007f,167.451f}, {2.97096f,200.528f}, {3.97695f,202.817f}},
    {{4.78174f,204.648f}, {9.12699f,206.416f}, {11.199f,207.07f}}
};

template<int N>
void flatten(point p, const curve (&curves)[N], int steps, point *out)
{
    *out++ = p;
    for (const curve &c : curves) {
        for (int i = 1; i <= steps; ++i) {
            const float t = (float)i / steps, s = 1 - t;
            const float a = s*s*s, b = 3*s*s*t, d = 3*s*t*t, e = t*t*t;
            *out++ = {a*p.x + b*c.a.x + d*c.b.x + e*c.end.x, a*p.y + b*c.a.y + d*c.b.y + e*c.end.y};
        }
        p = c.end;
    }
}

struct vertex { point p; unsigned char region; bool transparent; };
struct hit { float x0, y0, x1, y1; part region; };

struct mesh {
    enum { body_steps = 16, side_steps = 6, cap_steps = 12, bands = 8,
           body_segments = 8 * body_steps, side_segments = 3 * side_steps,
           // Three strips per stroke, a triangle per button edge, two end
           // caps and three straight sections of the wheel.
           capacity = 18 * (body_segments + side_segments + 3) + 3 * body_segments +
                      2 * cap_steps * 9 + 3 * 18 };
    vertex vertices[capacity];
    hit hits[5 + 2 * bands];
    int count;
    float scale;

    void triangle(point a, point b, point c, part region, bool clear_a = false, bool clear_b = false)
    {
        vertices[count++] = {a, (unsigned char)region, clear_a};
        vertices[count++] = {b, (unsigned char)region, clear_b};
        vertices[count++] = {c, (unsigned char)region, false};
    }

    // The first edge may fade to transparent over one display pixel.
    void strip(point a, point b, point c, point d, part region, bool fade = false)
    {
        triangle(a, b, c, region, fade, fade);
        triangle(a, c, d, region, fade);
    }

    void stroke(const point *path, int segments, bool closed = false, bool side_button = false)
    {
        const float aa = 0.5f / scale;
        const float inner = 1.5f > aa ? 1.5f - aa : 0.0f, outer = 1.5f + aa;
        const float offsets[] = {-outer, -inner, inner, outer};
        point previous[4];
        for (int i = 0; i <= segments; ++i) {
            const point a = path[i ? i - 1 : closed ? segments - 1 : 0];
            const point b = path[i < segments ? i + 1 : closed ? 1 : segments];
            const float dx = b.x - a.x, dy = b.y - a.y;
            const float length = sqrtf(dx*dx + dy*dy);
            point edge[4];
            for (int j = 0; j < 4; ++j)
                edge[j] = {path[i].x - dy * offsets[j] / length, path[i].y + dx * offsets[j] / length};
            if (i) {
                const part region = side_button ? (i <= segments / 2 ? forward : back) : outline;
                strip(previous[0], edge[0], edge[1], previous[1], region, true);
                strip(previous[1], edge[1], edge[2], previous[2], region);
                strip(previous[3], edge[3], edge[2], previous[2], region, true);
            }
            for (int j = 0; j < 4; ++j) previous[j] = edge[j];
        }
    }

    // One solid rx=15 wheel. Each region can show its own binding and hover state.
    void wheel()
    {
        const float aa = 0.5f / scale;
        for (int sign = -1; sign <= 1; sign += 2) {
            const point center = {117, sign < 0 ? 50.0f : 86.0f};
            const part region = sign < 0 ? wheel_up : wheel_down;
            point last_inner = {}, last_outer = {};
            for (int i = 0; i <= cap_steps; ++i) {
                const float angle = 3.14159265f * i / cap_steps;
                const float x = cosf(angle), y = sign * sinf(angle);
                const point inner = {center.x + x*(15-aa), center.y + y*(15-aa)};
                const point outer = {center.x + x*(15+aa), center.y + y*(15+aa)};
                if (i) {
                    triangle(center, last_inner, inner, region);
                    strip(last_outer, outer, inner, last_inner, region, true);
                }
                last_inner = inner;
                last_outer = outer;
            }
        }
        const float edges[] = {50, 57, 79, 86};
        for (int i = 0; i < 3; ++i) {
            const float y = edges[i], z = edges[i + 1];
            const part region = (part)(wheel_up + i);
            strip({102+aa,y}, {132-aa,y}, {132-aa,z}, {102+aa,z}, region);
            strip({102-aa,y}, {102-aa,z}, {102+aa,z}, {102+aa,y}, region, true);
            strip({132+aa,y}, {132+aa,z}, {132-aa,z}, {132-aa,y}, region, true);
        }
    }

    void build(float pixels_per_unit)
    {
        scale = pixels_per_unit;
        count = 0;
        point path[body_segments + 1], thumb[side_segments + 1];
        flatten(start, body, body_steps, path);
        flatten(side_start, side, side_steps, thumb);
        // The earlier hits win. Pad the small thumb and wheel targets inward.
        hits[0] = {100,35,134,57,wheel_up};
        hits[1] = {100,57,134,79,middle};
        hits[2] = {100,79,134,101,wheel_down};
        hits[3] = {0,157,27,183,forward};
        hits[4] = {0,183,25,209,back};
        for (int j = 0; j < bands; ++j) {
            // Narrower bands near the crown where the width changes fastest.
            const float y = 143.0f * j*j / (bands*bands), z = 143.0f * (j+1)*(j+1) / (bands*bands);
            hits[5 + j*2] = {117,y,117,z,left};
            hits[6 + j*2] = {117,y,117,z,right};
        }
        // Walk out from the crown to each end of the button divider. Use
        // the same contour for hover fills and the rounded hit boundaries.
        for (int sign = -1; sign <= 1; sign += 2) {
            const part region = sign < 0 ? left : right;
            int i = body_steps, band = 0;
            point a = path[i];
            for (int step = 0; step < body_segments / 2 && band < bands; ++step) {
                i = (i + sign + body_segments) % body_segments;
                point b = path[i];
                while (band < bands) {
                    hit &h = hits[5 + band*2 + (sign > 0)];
                    if (b.y < h.y1) break;
                    const float x = a.x + (b.x - a.x) * (h.y1 - a.y) / (b.y - a.y);
                    if (sign < 0) h.x0 = x; else h.x1 = x;
                    if (++band == bands) b = {x,143};
                }
                triangle({117,143}, a, b, region);
                a = b;
            }
        }
        stroke(path, body_segments, true);
        stroke(thumb, side_segments, false, true);
        const point divider[] = {{17.5f,143}, {215,143}};
        const point upper[] = {{117,35}, {117,1}};
        const point lower[] = {{117,143}, {117,97}};
        stroke(divider, 1);
        stroke(upper, 1);
        stroke(lower, 1);
        wheel();
    }
};
} // namespace controls_mouse
