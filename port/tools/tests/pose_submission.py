"""Exercise the actual mesh-part submission branch with a reused pose buffer."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[3] / "tu/graphicslibxbox/render_objects.cpp").read_text()
start = source.index("void c_object_renderer::render_object_context_mesh_part(")
end = source.index("  render_method_submit_set_extern_info(", start)
branch = source[source.index("  if (mesh->vertex_type == 2)", start):end]
fixture = """
#include <cassert>
struct Mesh { int vertex_type; int region_index; };
using s_model_skinning_matrix = int;
static int uploaded, submissions;
static const int *render_objects_skinning_region_matrices(const int *p, int, long *count)
{ *count = 2; return p; }
static const int *render_objects_skinning_rigid_matrix(const int *p, int) { return p; }
static void render_mesh_submit_skinning(const int *p, long count)
{ ++submissions; uploaded = p[count-1]; }
static void draw(Mesh *mesh, const int *skinning, int entry_point)
{
  auto mesh_part = mesh;
  long matrix_count = 1;
  const s_model_skinning_matrix *matrices;
""" + branch + """
}
int main()
{
    Mesh mesh{2, 0};
    int pose[] = {1, 2};
    draw(&mesh, pose, 0);
    assert(uploaded == 2);
    pose[1] = 3;
    draw(&mesh, pose, 1);
    assert(uploaded == 3);
    uploaded = 0; // a separate command stream has no previous constants
    draw(&mesh, pose, 2);
    assert(uploaded == 3 && submissions == 3);
    mesh.vertex_type = 1;
    draw(&mesh, pose, 1);
    assert(uploaded == 1);
}
"""
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "pose.exe"
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-x", "c++", "-", "-o", exe], input=fixture, text=True, check=True)
    subprocess.run([exe], check=True)
