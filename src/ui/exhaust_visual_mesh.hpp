#pragma once
#include "core/common.hpp"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/canvas_item.hpp>
namespace godot {
struct ExhaustVisualJet {moonflight::Json outlet,look;double level=1;};
Ref<ArrayMesh> build_exhaust_visual_mesh(const std::vector<ExhaustVisualJet>&,double time_s,double scale,bool simple);
moonflight::Json draw_reference_exhaust_jets(CanvasItem* view,const std::vector<ExhaustVisualJet>& jets,double time_s,double scale,const Transform2D& parent,bool simple,std::vector<Ref<ArrayMesh>>* keepalive=nullptr);
const moonflight::Json& reference_exhaust_document();
moonflight::Json reference_exhaust_look(const std::string& fuel,bool main,const moonflight::Json& definition=moonflight::Json(),double exposure_seconds=1./60.);
moonflight::Json reference_exhaust_cache_stats();
moonflight::Json warm_reference_exhaust_step(int maximum_frames=4);
void clear_reference_exhaust_cache();
}
