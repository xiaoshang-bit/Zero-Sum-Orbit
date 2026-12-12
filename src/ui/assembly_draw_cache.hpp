#pragma once
#include "godot/app.hpp"
namespace godot {
bool replay_assembly_meshes(MoonFlightApp&,MoonFlightCanvas*,const moonflight::Json&,moonflight::Vec2d,double,double,bool);
void begin_assembly_mesh_capture(MoonFlightApp&,MoonFlightCanvas*,const moonflight::Json&,moonflight::Vec2d,double,double,bool);
void finish_assembly_mesh_capture(MoonFlightCanvas*);
void abort_assembly_mesh_capture(MoonFlightCanvas*);
void assembly_mesh_capture_nonmesh(MoonFlightCanvas*);
void draw_recordable_mesh(MoonFlightCanvas*,const Ref<ArrayMesh>&,const Transform2D&,Color=Color(1,1,1,1));
void clear_assembly_mesh_cache(MoonFlightCanvas* = nullptr);
struct AssemblyMeshCaptureGuard {MoonFlightCanvas* view;~AssemblyMeshCaptureGuard(){abort_assembly_mesh_capture(view);}};
}
