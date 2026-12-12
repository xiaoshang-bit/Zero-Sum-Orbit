#pragma once
#include <string>
namespace godot {
// UV.x=-9001 identifies the original editor compositor's tagged mesh.
// Put this declaration before vertex(); call mf_authored_plume_point from the
// tagged branch, and use the two varyings directly in fragment().
std::string authored_plume_shader_code();
}
