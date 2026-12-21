#pragma once
#include "core/armor_frame.hpp"
#include <array>
#include <map>
namespace moonflight {
std::string frame_visual_style(const Json&);
bool frame_has_cladding(const Json&);
double frame_surface_radius(const Json&,int layer,double local_x,int side=0);
double frame_material_reference_radius(const Json&,int layer);
double frame_material_meridian(const Json&,int layer,double local_x,int side);
double frame_material_slope(const Json&,int layer,double local_x,int side);
struct FrameMaterialBounds {double left=0,right=0,radius=0;};
FrameMaterialBounds frame_material_bounds(const Json&);
struct FrameMaterialSample {double radius=0,factor=0,across=0,circumferential=0;};
FrameMaterialSample frame_material_sample(const Json&,int layer,Vec2d point,double reference_radius);
// Convex, stable, jagged projected openings bounded by the physical damage span.
// -1 requests severed steel; 0..N-1 request the corresponding armor layer.
std::vector<std::vector<Vec2d>> frame_visual_openings(const Json&,int layer);
void frame_visual_torn_edge(std::vector<Vec2d>& ring,const Json& part,const std::vector<Vec2d>& profile,double length);
bool frame_visual_cover_contains(const Json&,Vec2d frame_local_point);
// A single immutable mesh-construction pass owns this parsed material profile.
// It retains the original scalar formulas and cumulative addition order.
class FrameMaterialMapping {
public:
    struct Sample {double reference=0,radius=0,meridian=0;};
    explicit FrameMaterialMapping(const Json&);
    Sample sample(int layer,double x,int side) const;
    double surface_radius(int layer,double x,int side=0) const;
private:
    const Json& part_;
    std::array<std::vector<Vec2d>,3> profiles_;
    std::vector<double> offsets_;
    bool taper_left_=false,taper_right_=false;
    double left_=0,right_=0,left_span_=1,right_span_=1;
    struct Layer {
        double offset=0,reference=0;
        std::array<std::vector<double>,3> distance,coordinate;
    };
    mutable std::map<int,Layer> layers_;
    double offset(int) const;
    double factor(double) const;
    double radius(double offset,double x,int side) const;
    const Layer& layer(int) const;
    static size_t side_index(int side){return side<0?0:side>0?1:2;}
};
}
