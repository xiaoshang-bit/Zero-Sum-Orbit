#pragma once
#include "core/common.hpp"
#include <godot_cpp/classes/shader_material.hpp>

namespace godot {
// UV is an unwrapped material-space coordinate. COLOR supplies vertex shading
// and opacity. Graph parameters are uniforms; the cached shader only describes
// topology. Both fitted color programs and legacy bitmap assets are supported.
// Invalid graphs return an empty Ref for the CPU path.
Ref<ShaderMaterial> procedural_material_shader(const moonflight::Json& graph,double light_degrees);
// Exposed for shader-parser/render regression probes without a visible editor.
std::string procedural_material_shader_code(const moonflight::Json& graph);
void clear_procedural_material_shader_cache();
}
