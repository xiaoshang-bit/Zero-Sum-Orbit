#pragma once
#include "ntr_visuals.hpp"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
namespace godot {
struct EngineIndexedMesh {
    PackedVector3Array vertices;
    PackedVector2Array uv,optical,thermal;
    PackedInt32Array indices;
    Ref<ArrayMesh> finish() const;
    Ref<ArrayMesh> finish_emission() const;
    size_t reserved_bytes(bool include_emission=true) const;
};
// Exact float32 attribute equality only: no positional weld tolerances, UV
// blending, quantisation, changed triangle order or lost surface/material seams.
EngineIndexedMesh index_engine_triangles(const std::vector<NtrVisualTriangle>&);
std::string engine_geometry_cache_key(const moonflight::Json&,bool detail);
moonflight::Json engine_indexed_mesh_self_test();
}
