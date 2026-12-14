#ifndef RASTERIZER_DX9_RASTERIZER_DYNAMIC_SCREEN_CALLS_H
#define RASTERIZER_DX9_RASTERIZER_DYNAMIC_SCREEN_CALLS_H

struct rasterizer_vertex_screen;
struct rasterizer_dynamic_screen_geometry_parameters;

extern "C" void rasterizer_draw_dynamic_screen_quad(const rasterizer_dynamic_screen_geometry_parameters *parameters, rasterizer_vertex_screen *vertices);
#if !defined(_XBOX) || defined(__clang__)
// Like the quad path, normalizes the supplied screen coordinates in place.
extern "C" void rasterizer_draw_dynamic_screen_triangles(const rasterizer_dynamic_screen_geometry_parameters *parameters,
    rasterizer_vertex_screen *vertices, long vertex_count);
#endif

#endif // RASTERIZER_DX9_RASTERIZER_DYNAMIC_SCREEN_CALLS_H
