#pragma once
#include "core/chemical_engine_geometry.hpp"
#include "ntr_visuals.hpp"
namespace godot {
using ChemicalEngineVisualVertex=NtrVisualVertex;
using ChemicalEngineVisualTriangle=NtrVisualTriangle;
std::vector<ChemicalEngineVisualTriangle> chemical_engine_visual_triangles(const moonflight::Json&,bool detail);
moonflight::Json chemical_engine_visual_self_test();
}
