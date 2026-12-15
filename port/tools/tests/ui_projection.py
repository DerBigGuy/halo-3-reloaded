"""CPU regression for menu layout. Run python3 port/tools/tests/ui_projection.py."""
from pathlib import Path
import subprocess
import tempfile

UI = Path(__file__).resolve().parents[3] / "tu/interfacelibxbox"


def function(unit, signature):
    source = (UI / (unit + ".cpp")).read_text()
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]


# Compile the production transforms together without graphics or game data.
source = r"""
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "pointer_viewport.h"
#define __forceinline inline
using e_gui_widget_type = int;
using e_widget_anchoring = int;
struct real_rectangle2d { float x0, x1, y0, y1; };
struct rectangle2d { short x0, x1, y0, y1; };
struct real_point3d { float x, y, z; };
struct gui_real_rectangle2d {
    static void transform_real_point3d(real_point3d *, const rectangle2d *);
};
void user_interface_get_projection_plane_distances(float *, float *near, float *) { *near = 100; }
struct point2d { short x, y; };
point2d k_authored_ui_dimensions[] = {{1152,640}, {640,480}};
struct { int fIsWideScreen; } mode = {1};
auto rasterizer_main_get_video_mode() { return &mode; }
int interface_get_closest_authored_ui_aspect_ratio() { return !mode.fIsWideScreen; }
namespace c_rasterizer { struct { int width, height; } render_globals; }
int g_interface_authoring_target_width, g_interface_authoring_target_height;
struct { float i, j; } g_interface_authoring_to_target_dimensions_scaling;
"""
source += "\n".join([
    function("interface_constants", "void calculate_authoring_to_target_dimensions_scaling("),
    function("c_gui_widget", "static __forceinline void c_gui_widget_offset_real_rectangle2d("),
    function("c_gui_widget", "static __forceinline void c_gui_widget_scale_real_rectangle2d_for_xenon_scaler("),
    function("c_gui_widget", "void scale_and_position_rectangle_for_display_resolution("),
    function("gui_animation", "void gui_real_rectangle2d::transform_real_point3d("),
])
source += r"""
int main() {
    // Odd client sizes are supported even though custom render targets must
    // be even. A 1920x1080 frame fits a 1365x801 client at y=[16,784).
    float u, v;
    if (port_pointer_in_frame(682, 15, 1365, 801, 1920, 1080, &u, &v) ||
        port_pointer_in_frame(682, 784, 1365, 801, 1920, 1080, &u, &v) ||
        !port_pointer_in_frame(682, 400, 1365, 801, 1920, 1080, &u, &v) ||
        u != .5f || std::fabs(v - 384.5f / 768) > .00001f)
        return 1;

    // Exercise the scale cache across changes, including a return to native.
    for (point2d size : {point2d{1152,640}, {640,480}, {1024,768}, {1280,800},
                         {1920,1080}, {3440,1440}, {1365,767}, {2559,1079}, {1152,640}}) {
        c_rasterizer::render_globals = {size.x, size.y};
        const float fit = std::min(size.x / 1152.f, size.y / 640.f);
        const rectangle2d viewport = {0, size.x, 0, size.y};
        for (int anchor = 0; anchor < 10; ++anchor) {
            // Opposite corners of panels touching the authored frame.
            for (int side : {-1, 1}) {
                real_rectangle2d panel = {-576, -300, -320, -200};
                if (side > 0) panel = {300, 576, 200, 320};
                scale_and_position_rectangle_for_display_resolution(0, &panel, anchor);
                real_point3d p = {side < 0 ? panel.x0 : panel.x1, side < 0 ? panel.y0 : panel.y1, 0};
                gui_real_rectangle2d::transform_real_point3d(&p, &viewport);
                if (std::fabs(p.x - (size.x * .5f + side * 576 * fit)) > .001f ||
                    std::fabs(p.y - (size.y * .5f + side * 320 * fit)) > .001f ||
                    std::fabs(panel.x1 - panel.x0 - 276 * fit) > .001f ||
                    std::fabs(panel.y1 - panel.y0 - 120 * fit) > .001f) {
                    std::fprintf(stderr, "%dx%d anchor %d side %d projected to (%f,%f)\n",
                                 size.x, size.y, anchor, side, p.x, p.y);
                    return 1;
                }
            }
        }
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "ui_projection"
    subprocess.run(["clang++", "-std=c++17", "-I", UI.parents[1] / "port/sdk/input",
                    "-x", "c++", "-", "-o", exe],
                   input=source, text=True, check=True)
    subprocess.run([exe], check=True)
