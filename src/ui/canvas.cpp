#include "assembly_draw_cache.hpp"
#include "lunar_palette.hpp"
#include "decal_tools.hpp"
#include "core/time_warp.hpp"
#include "kkv_control.hpp"
#include "kkv_visuals.hpp"
#include "core/rcs_geometry.hpp"
#include "core/celestial_system.hpp"
#include "core/ciws_munition.hpp"
#include "flight_render_bounds.hpp"
#include "plume_control_preview.hpp"
#include "core/fusion_geometry.hpp"
#include "flight_optical_scene.hpp"
#include "flight_round_visual.hpp"
#include "projectile_contact_fixtures.hpp"
#include "view_camera.hpp"
#include "orbit_display.hpp"
#include "navigation_display.hpp"
#include "collision_overlay.hpp"
#include "celestial_map_model.hpp"
#include "part_selection.hpp"
#include "fleet_agent_ui.hpp"
#include "flight_pan_input.hpp"
#include "key_bindings.hpp"
#include "godot/app.hpp"
#include "ui/debug_overlay.hpp"
#include "reference_plumes.hpp"
#include "core/catalog.hpp"
#include "core/armor_frame.hpp"
#include "core/assembly_placement.hpp"
#include "core/assembly_part.hpp"
#include "core/collision.hpp"
#include "core/damage_effects.hpp"
#include "core/orbit.hpp"
#include "core/simulation.hpp"
#include "core/editing.hpp"
#include "core/packages.hpp"
#include "core/navigation.hpp"
#include "core/kkv.hpp"
#include "core/projectiles.hpp"
#include "core/celestial.hpp"
#include "armor_material_picker.hpp"
#include "designer_interaction_test.hpp"
#include "tank_connector_geometry.hpp"
#include "part_view.hpp"
#include "ship_layers.hpp"
#include "part_visual_cache.hpp"
#include "panel_visual_roots.hpp"
#include "compact_numbers.hpp"
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/geometry2d.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <set>
#include <unordered_map>
#include <optional>

using namespace moonflight;
namespace godot {
static Color color_for(const std::string& category){
    if(category=="crew")return Color(.73,.77,.81);if(category=="tank")return Color(.48,.52,.55);if(category=="engine")return Color(.39,.42,.45);if(category=="power")return Color(.31,.42,.52);if(category=="weapon")return Color(.56,.47,.44);if(category=="sensor")return Color(.52,.58,.52);if(category=="thermal")return Color(.61,.54,.43);return Color(.6,.6,.6);
}
static Vector2 v2(Vec2d v){return {float(v.x),float(v.y)};}
static String str(const std::string& s){return String::utf8(s.c_str());}
static bool active_fusion_exhaust(const Json& jets){
    for(const auto& jet:jets){
        const auto fuel=jet.find("fuelId");
        if(fuel!=jet.end()&&*fuel=="d-he3"&&number(jet,"level")>0.)return true;
    }
    return false;
}
static double fusion_exhaust_reach(const Catalog& catalog){
    // The active-jet snapshot identifies the mixture, not the model. Bound
    // every variant by the widest outlet without walking a vessel's parts.
    double diameter=0.;
    for(const auto* type:{"engine-daedalus-bronto","engine-daedalus-titan","engine-z-pinch"}){
        auto spec=catalog.parts.find(type);
        if(spec!=catalog.parts.end())diameter=std::max(diameter,2.*fusion_outlet_radius(*spec));
    }
    return 7.5*diameter;
}
static bool material_resolved(const Json& definition,double scale,bool selected=false){
    double width=number(definition,"width"),height=number(definition,"height");
    // A long structural sliver may span several pixels along its length while
    // its width is far below one pixel. Retain its complete AA silhouette at
    // that distance; detailed material and lighting return on zoom/selection.
    return width>0&&height>0&&std::max(width,height)*scale>=4&&(selected||std::min(width,height)*scale>=1);
}
// Screen-space broad phase for the interior/debris/exterior ordering. Only
// built if a visible ship has cladding. No collision mesh, source artwork,
// or rotated shard polygons are needed. Draw submission still does all the
// ordinary exact visibility and clipping tests in draw_damage_debris().
struct FlightDebrisCoverage {
    struct Extent {Vector2 at;double radius;};
    std::vector<Extent> visible;
    bool unbounded=false;

    FlightDebrisCoverage(const Simulation& sim,const FlightOpticalScene& optical,
                         Vector2 origin,Vector2 viewport,Vec2d eye,double scale,const Json& preferences){
        const bool fx=flag(preferences,"showEffects",true);
        const bool particles=fx&&flag(preferences,"showParticles",true);
        const bool chips=particles&&flag(preferences,"fragmentVariation",true);
        auto project=[&](Vec2d q){
            return origin+Vector2(float((q.x-eye.x)*1000*scale),float(-(q.y-eye.y)*1000*scale));
        };
        auto onscreen=[&](Vector2 at,double padding){
            return at.x>=-padding&&at.y>=-padding&&at.x<=viewport.x+padding&&at.y<=viewport.y+padding;
        };
        for(const auto& piece:sim.debris){
            const auto stored=piece.find("s");
            const auto& state=stored==piece.end()?piece:*stored;
            const Vec2d pos{number(state,"x"),number(state,"y")};
            // An expanding cloud has its own ballistic centre and is drawn
            // even when the source shard itself is outside the viewport.
            if(particles)if(auto cloud=piece.find("cppDestructionCloud");cloud!=piece.end()&&cloud->contains("birthState")){
                const double age=sim.time-number(cloud->at("birthState"),"t");
                if(age>=0.&&age<number(*cloud,"lifetimeS")){
                    const auto s=destruction_cloud_state(*cloud,sim.time);
                    const auto centre=project({s.x,s.y});
                    const double radius=(number(*cloud,"initialRadiusM")+age*number(*cloud,"expansionMS"))*scale+162.;
                    if(onscreen(centre,radius)&&optical.visible_fragment(piece,pos))visible.push_back({centre,radius});
                }
            }
            const auto at=project(pos);
            if(flag(piece,"destroyed")){
                // Impact ejecta can travel away from either surface. Keep
                // the old order for the short life of any visible burst.
                const auto sites=piece.find("cppImpactSites");
                if(particles&&number(piece,"age")<=1.8&&sites!=piece.end()&&!sites->empty()&&
                   onscreen(at,181.)&&optical.visible_fragment(piece,pos)){unbounded=true;return;}
                continue;
            }
            const double pixels=number(piece,"fragmentRadiusM")*scale;
            if(!onscreen(at,pixels+13.)||!optical.visible_fragment(piece,pos))continue;
            // Old intact debris has no saved fragment radius.
            if(!flag(piece,"cppFragment")){unbounded=true;return;}
            double reach=pixels+3.; // Includes AA and subpixel dots.
            if(pixels>=2.){
                if(fx)reach=std::max(reach,48.); // Hot fragment glow.
                // The fracture burst travels at most 9.15 m/s for .65 s,
                // plus the chip's own radius. Keep this in world units.
                if(chips&&number(piece,"age",99.)<.75)reach+=7.*scale;
            }
            visible.push_back({at,reach});
        }
    }
    bool overlaps(Vec2d center,double hull_px)const{
        if(unbounded)return true;
        for(const auto& piece:visible){
            const double pad=hull_px+piece.radius+10.;
            if(std::abs(piece.at.x-center.x)<=pad&&std::abs(piece.at.y-center.y)<=pad)return true;
        }
        return false;
    }
};
static void draw_background_stars(MoonFlightCanvas* view,Vector2 size){
    if(view->background_star_mesh.is_null()||view->background_star_size!=size){
        constexpr int count=150,segments=64,vertices_per_star=segments+2;
        PackedVector3Array vertices;PackedColorArray colors;PackedInt32Array indices;vertices.resize(count*vertices_per_star);colors.resize(vertices.size());indices.resize(count*segments*3);auto* vertex=vertices.ptrw();auto* color=colors.ptrw();auto* index=indices.ptrw();const float step=float(2*PI)/segments;
        for(int i=0;i<count;++i){Vector2 center(float(std::fmod(i*787.319+23,size.x)),float(std::fmod(i*i*167.129+17,size.y)));float light=.15f+float((i*47)%60)/100.f,radius=i%11==0?1.2f:.65f;int offset=i*vertices_per_star;
            for(int j=0;j<=segments;++j){float angle=j*step;vertex[offset+j]={Math::cos(angle)*radius+center.x,Math::sin(angle)*radius+center.y,0};}vertex[offset+segments+1]={center.x,center.y,0};for(int j=0;j<vertices_per_star;++j)color[offset+j]=Color(light,light,light);
            for(int j=0;j<segments;++j){int at=(i*segments+j)*3;index[at]=offset+segments+1;index[at+1]=offset+j;index[at+2]=offset+j+1;}
        }
        Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=vertices;arrays[Mesh::ARRAY_COLOR]=colors;arrays[Mesh::ARRAY_INDEX]=indices;view->background_star_mesh.instantiate();view->background_star_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays);view->background_star_size=size;
    }
    view->draw_mesh(view->background_star_mesh,Ref<Texture2D>());
}
struct ProjectileRenderPoint {Vector2 at,direction{1,0};Color color{1,.65f,.3f,1};float length_scale=1,width_scale=1;};
static void submit_projectile_points(MoonFlightCanvas* view,const std::vector<ProjectileRenderPoint>& points,size_t& cursor,bool trail=false){
    if(points.empty())return;
    auto* server=RenderingServer::get_singleton();
    if(view->projectile_point_mesh.is_null()){
        // Filled Canvas circles use a 64-segment fan. Reuse that complete fan,
        // retaining the original three-pixel radius and every visible round.
        PackedVector3Array vertices;PackedInt32Array indices;vertices.resize(66);indices.resize(64*3);auto* vertex=vertices.ptrw();auto* index=indices.ptrw();const float step=float(2*PI)/64;
        for(int i=0;i<=64;++i){float angle=i*step;vertex[i]={Math::cos(angle)*3,Math::sin(angle)*3,0};}vertex[65]={0,0,0};
        for(int i=0;i<64;++i){index[i*3]=65;index[i*3+1]=i;index[i*3+2]=i+1;}
        Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=vertices;arrays[Mesh::ARRAY_INDEX]=indices;view->projectile_point_mesh.instantiate();view->projectile_point_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays);
    }
    if(trail&&view->projectile_trail_mesh.is_null()){
        // One instanced strip contains a fine bright centre and feathered
        // outer glow. No extra node, blur pass or draw call per trajectory.
        constexpr float y[]={-8,-4,-2,-.8f,0,.8f,2,4,8};
        constexpr float a[]={0,.055f,.20f,.82f,1,.82f,.20f,.055f,0};
        constexpr float x[]={-3,-2.85f,2.85f,3},v[]={.08f,.85f,1,.28f};
        PackedVector3Array vertices;PackedColorArray colors;PackedInt32Array indices;
        for(int column=0;column<4;++column)for(int row=0;row<9;++row){
            vertices.push_back({x[column],y[row],0});colors.push_back(Color(1,1,1,a[row]*v[column]));
            if(column&&row){const int i=column*9+row;for(int q:{i-10,i-1,i,i-10,i,i-9})indices.push_back(q);}
        }
        Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=vertices;arrays[Mesh::ARRAY_COLOR]=colors;arrays[Mesh::ARRAY_INDEX]=indices;
        view->projectile_trail_mesh.instantiate();view->projectile_trail_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays);
    }
    if(!view->projectile_canvas_item.is_valid()){
        // Render projectile MultiMeshes on an unshaded child CanvasItem so they
        // never inherit tank_surface_canvas_shader (which would otherwise force
        // a ~20s ANGLE D3D11 USE_INSTANCING shader compile on first shot and run
        // the full ship-material fragment shader on every bullet/tracer pixel).
        view->projectile_canvas_item=server->canvas_item_create();
        server->canvas_item_set_parent(view->projectile_canvas_item,view->get_canvas_item());
        server->canvas_item_set_use_parent_material(view->projectile_canvas_item,false);
        server->canvas_item_set_draw_index(view->projectile_canvas_item,50);
    }
    if(cursor==view->projectile_point_batches.size())view->projectile_point_batches.push_back({server->multimesh_create(),0,{}});
    auto& batch=view->projectile_point_batches[cursor++];
    if(size_t(batch.capacity)<points.size()){batch.capacity=std::max(256,batch.capacity);while(size_t(batch.capacity)<points.size())batch.capacity*=2;server->multimesh_allocate_data(batch.instances,batch.capacity,RenderingServer::MULTIMESH_TRANSFORM_2D,true);batch.buffer.resize(batch.capacity*12);auto* clear=batch.buffer.ptrw();std::fill(clear,clear+batch.buffer.size(),0.f);}
    server->multimesh_set_mesh(batch.instances,trail?view->projectile_trail_mesh->get_rid():view->projectile_point_mesh->get_rid());
    auto* values=batch.buffer.ptrw();
    for(size_t i=0;i<points.size();++i){const auto& point=points[i];auto* value=values+i*12;value[0]=point.direction.x*point.length_scale;value[1]=-point.direction.y*point.width_scale;value[4]=point.direction.y*point.length_scale;value[5]=point.direction.x*point.width_scale;value[3]=point.at.x;value[7]=point.at.y;value[8]=point.color.r;value[9]=point.color.g;value[10]=point.color.b;value[11]=point.color.a;}
    server->multimesh_set_buffer(batch.instances,batch.buffer);server->multimesh_set_visible_instances(batch.instances,int(points.size()));server->canvas_item_add_multimesh(view->projectile_canvas_item,batch.instances);
    view->effect_counts["projectilePointBatches"]=number(view->effect_counts,"projectilePointBatches")+1;view->effect_counts["projectilePoints"]=number(view->effect_counts,"projectilePoints")+points.size();
}
void prewarm_projectile_multimesh(MoonFlightCanvas* view){
    if(!view)return;
    size_t cursor=0;
    std::vector<ProjectileRenderPoint> sample(1);
    sample[0].at={8.f,8.f};sample[0].color=Color(1.f,.85f,.55f,.05f);
    submit_projectile_points(view,sample,cursor,false);
    submit_projectile_points(view,sample,cursor,true);
}
// Closed strokes retain Godot 4.7's compensated one-pixel width, clamped
// miters and two coverage feathers. Cache triangles instead of rebuilding
// three RenderingServer polygon commands for every ring on every frame.
static void append_silhouette_stroke(const PackedVector2Array& ring,std::vector<Vector3>& vertices,std::vector<Color>& colors){
    if(ring.size()<3)return;const Color solid(.76,.77,.78,1),clear(.76,.77,.78,0);
    auto triangle=[&](Vector2 a,Vector2 b,Vector2 c,Color ca,Color cb,Color cc){vertices.push_back({a.x,a.y,0});vertices.push_back({b.x,b.y,0});vertices.push_back({c.x,c.y,0});colors.push_back(ca);colors.push_back(cb);colors.push_back(cc);};
    const int count=int(ring.size());Vector2 first,last;
    for(int i=0;i<count;++i){auto direction=(ring[(i+1)%count]-ring[i]).normalized();if(!direction.is_zero_approx()){first=direction;break;}}
    for(int i=count-1;i>=0;--i){auto direction=(ring[(i+1)%count]-ring[i]).normalized();if(!direction.is_zero_approx()){last=direction;break;}}
    std::vector<Vector2> inner_left,inner_right,outer_left,outer_right;inner_left.reserve(count+1);inner_right.reserve(count+1);outer_left.reserve(count+1);outer_right.reserve(count+1);Vector2 previous;
    for(int i=0;i<=count;++i){Vector2 direction=i==count?previous:(ring[(i+1)%count]-ring[i]).normalized();if(direction.is_zero_approx())direction=previous;if(i==0)previous=last;else if(i==count)previous=first;
        Vector2 bisector=(previous*direction.length()-direction*previous.length()).normalized();float extent=1;const float sine=std::sin(std::atan2(bisector.cross(previous),bisector.dot(previous)));
        if(!Math::is_zero_approx(sine)&&!direction.is_equal_approx(previous))extent=std::clamp(1.f/sine,-3.f,3.f);else bisector={direction.y,-direction.x};if(bisector.is_zero_approx())bisector={direction.y,-direction.x};const auto offset=bisector*extent,point=ring[i%count];
        // Native AA width 1 is compensated to .5; its 1.25 feather is
        // multiplied by that compensated width, giving .25/.875 radii.
        inner_left.push_back(point+offset*.25f);inner_right.push_back(point-offset*.25f);outer_left.push_back(point+offset*.875f);outer_right.push_back(point-offset*.875f);previous=direction;
    }
    for(int i=0;i<count;++i){triangle(inner_left[i],inner_right[i],inner_left[i+1],solid,solid,solid);triangle(inner_left[i+1],inner_right[i],inner_right[i+1],solid,solid,solid);}
    for(int i=0;i<count;++i){triangle(inner_left[i],outer_left[i],inner_left[i+1],solid,clear,solid);triangle(inner_left[i+1],outer_left[i],outer_left[i+1],solid,clear,clear);}
    for(int i=0;i<count;++i){triangle(inner_right[i],outer_right[i],inner_right[i+1],solid,clear,solid);triangle(inner_right[i+1],outer_right[i],outer_right[i+1],solid,clear,clear);}
}
static void draw_small_hull(MoonFlightCanvas* view,const Catalog& catalog,const Json& part,const Json& definition,Vec2d center,double scale,double angle,Color fill){
    // This key is process-local. Preserve exact scalar bits without formatting
    // JSON and reparsing immutable shape inputs for every subpixel part.
    std::string key;key.reserve(192);auto append=[&](const auto& value){key.append(reinterpret_cast<const char*>(&value),sizeof(value));};
    append(reinterpret_cast<uintptr_t>(&catalog));append(catalog.definition_epoch());
    if(definition.contains("gunId")){const auto tid=text(part,"typeId");append(tid.size());key+=tid;append(number(definition,"capacityRounds"));append(number(definition,"width"));append(number(definition,"height"));append(number(definition,"armorOuterOffsetM"));}
    else append(reinterpret_cast<uintptr_t>(&definition));
    append(scale);
    append(fill.r);append(fill.g);append(fill.b);append(fill.a);
    for(const auto* field:{"gunAimAngle","infraredAimAngle","laserAimAngle"})append(int64_t(std::llround(number(part,field)*36./PI)));
    for(const auto* field:{"mirrored","cppFragment","tankFrame","crewFrame"})append(flag(part,field));
    for(const auto* field:{"fragmentPolygon","tankShell","tankShellSupport","cppFragmentClip","frameNodes","frameLegacyProfile","frameBeamM","frameTaperProfile","frameBraceProfile","frameDamage","cppArmorWreck","cppFrameOpenings","frameTornLeft","frameTornRight"}){auto value=part.find(field);std::string encoded=value==part.end()?std::string():value->dump();append(encoded.size());key+=encoded;}
    auto cached=view->silhouette_cache.find(key);
    if(cached==view->silhouette_cache.end()){
        view->effect_counts["smallHullCacheMisses"]=number(view->effect_counts,"smallHullCacheMisses")+1;
        MoonFlightCanvas::SilhouetteGeometry geometry;geometry.bytes=key.size();std::vector<Vector3> vertices;std::vector<Color> colors;
        auto neutral=part;neutral["x"]=0;neutral["y"]=0;neutral["angle"]=0;
        for(const auto& ring:catalog.collision_polygons(neutral,false)){if(ring.size()<3)continue;PackedVector2Array polygon;polygon.resize(ring.size());auto* points=polygon.ptrw();for(size_t i=0;i<ring.size();++i)points[i]={float(ring[i].x*scale),float(-ring[i].y*scale)};
            auto triangles=Geometry2D::get_singleton()->triangulate_polygon(polygon);
            for(int i=0;i<triangles.size();++i){auto p=polygon[triangles[i]];vertices.push_back({p.x,p.y,0});colors.push_back(fill);}
            append_silhouette_stroke(polygon,vertices,colors);
        }
        if(!vertices.empty()){MoonFlightCanvas::SilhouetteRing surface;PackedVector3Array packed_vertices;PackedColorArray packed_colors;packed_vertices.resize(vertices.size());packed_colors.resize(colors.size());std::copy(vertices.begin(),vertices.end(),packed_vertices.ptrw());std::copy(colors.begin(),colors.end(),packed_colors.ptrw());surface.fill.instantiate();Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=packed_vertices;arrays[Mesh::ARRAY_COLOR]=packed_colors;surface.fill->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays);geometry.bytes+=vertices.size()*7*sizeof(float)*2;geometry.rings.push_back(std::move(surface));}
        constexpr size_t budget=8*1024*1024;
        while(!view->silhouette_cache.empty()&&(view->silhouette_cache.size()>=2048||view->silhouette_cache_bytes+geometry.bytes>budget)){auto oldest=std::min_element(view->silhouette_cache.begin(),view->silhouette_cache.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});view->silhouette_cache_bytes-=oldest->second.bytes;view->silhouette_cache.erase(oldest);}
        view->silhouette_cache_bytes+=geometry.bytes;cached=view->silhouette_cache.emplace(std::move(key),std::move(geometry)).first;
    }else view->effect_counts["smallHullCacheHits"]=number(view->effect_counts,"smallHullCacheHits")+1;
    cached->second.used=++view->silhouette_use_serial;
    // Exact local contours are shared across every translated/rotated instance.
    // Pixel-width outlines keep the same scale and antialiasing as before.
    auto offset=rotate({number(part,"x"),number(part,"y")},angle);Vector2 origin(float(center.x+offset.x*scale),float(center.y-offset.y*scale));
    // The draw list is in its neutral transform here. Put the identical local
    // pose on the mesh command, avoiding two redundant state commands per part.
    const Transform2D transform(float(-angle-number(part,"angle")),origin);
    for(const auto& ring:cached->second.rings)if(ring.fill.is_valid()){draw_recordable_mesh(view,ring.fill,transform);view->effect_counts["smallHullMeshSubmissions"]=number(view->effect_counts,"smallHullMeshSubmissions")+1;}
}
static RID ensure_tactical_overlay(MoonFlightCanvas* view){
    auto* server=RenderingServer::get_singleton();
    if(!view||!server)return RID();
    if(!view->tactical_overlay_item.is_valid()){
        view->tactical_overlay_item=server->canvas_item_create();
        server->canvas_item_set_parent(view->tactical_overlay_item,view->get_canvas_item());
        server->canvas_item_set_use_parent_material(view->tactical_overlay_item,false);
        server->canvas_item_set_z_index(view->tactical_overlay_item,0);
        server->canvas_item_set_draw_index(view->tactical_overlay_item,100);
    }
    return view->tactical_overlay_item;
}
static void overlay_polyline(RID item,const PackedVector2Array& points,Color color,float width=1.6f){
    if(!item.is_valid()||points.size()<2)return;
    PackedColorArray colors;colors.resize(1);colors.set(0,color);
    RenderingServer::get_singleton()->canvas_item_add_polyline(item,points,colors,width,true);
}
static void overlay_ring(RID item,Vector2 center,float radius,Color color,float width=1.5f,int segments=32){
    if(!item.is_valid()||radius<=0)return;
    PackedVector2Array ring;ring.resize(segments+1);auto* dst=ring.ptrw();
    for(int i=0;i<=segments;++i){const float a=float(2*PI)*i/segments;dst[i]=center+Vector2(Math::cos(a)*radius,Math::sin(a)*radius);}
    overlay_polyline(item,ring,color,width);
}
static void overlay_box(RID item,Vector2 center,float half,Color color,float width=1.4f){
    if(!item.is_valid()||half<=0)return;
    PackedVector2Array rect;rect.resize(5);auto* dst=rect.ptrw();
    dst[0]=center+Vector2(-half,-half);dst[1]=center+Vector2(half,-half);
    dst[2]=center+Vector2(half,half);dst[3]=center+Vector2(-half,half);dst[4]=dst[0];
    overlay_polyline(item,rect,color,width);
}
static State flight_camera_state(MoonFlightApp* app){return controlled_vehicle_state(app);}
MoonFlightCanvas::~MoonFlightCanvas(){clear_assembly_mesh_cache(this);if(auto* server=RenderingServer::get_singleton()){for(const auto& item:designer_material_items)if(item.is_valid())server->free_rid(item);for(const auto& item:celestial_planet_items)if(item.is_valid())server->free_rid(item);for(const auto& batch:projectile_point_batches)if(batch.instances.is_valid())server->free_rid(batch.instances);if(projectile_canvas_item.is_valid())server->free_rid(projectile_canvas_item);if(tactical_overlay_item.is_valid())server->free_rid(tactical_overlay_item);}}
void MoonFlightCanvas::_draw(){
    part_visual_meshes.clear();
    if(auto* server=RenderingServer::get_singleton()){
        if(projectile_canvas_item.is_valid())server->canvas_item_clear(projectile_canvas_item);
        if(tactical_overlay_item.is_valid())server->canvas_item_clear(tactical_overlay_item);
    }
    if(!app)return;
    if(context=="flight"){
        if(auto* markers=Object::cast_to<MoonFlightCanvas>(get_node_or_null("MapNavigation"))){
            const bool show=app->map_view&&app->sim&&app->sim->controlled_kkv_id.empty();
            markers->set_visible(show);
            if(show)markers->queue_redraw();
        }
    }
    if(render_target){render_target->queue_redraw();return;}auto key=std::string(context.utf8().get_data());
    app->probe_phase("draw:"+key);
    app->canvas_draw_counts[key]=number(app->canvas_draw_counts,key)+1;
    if(first_draw){app->probe_event("first_draw_begin",{{"context",key}});app->record_runtime_health("draw-begin:"+context);}
    const auto begin=Time::get_singleton()->get_ticks_usec();
    auto size=get_size();if(std::isfinite(size.x)&&std::isfinite(size.y)&&size.x>0&&size.y>0&&size.x<=16384&&size.y<=16384)app->draw_canvas(this,context);
    const double elapsed=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;auto& timings=app->canvas_draw_timings[key];double peak=number(timings,"peakMs");timings={{"lastMs",elapsed},{"peakMs",std::max(peak,elapsed)}};
    if(first_draw){app->probe_event("first_draw_end",{{"context",key},{"preparationMs",elapsed}});app->record_runtime_health("draw-end:"+context);first_draw=false;}
    if(elapsed>50){uint64_t now=Time::get_singleton()->get_ticks_usec(),last=uint64_t(int64_t(app->get_meta("probe_slow_draw_usec",int64_t(0))));if(now-last>1000000){app->set_meta("probe_slow_draw_usec",int64_t(now));Json evidence={{"context",key},{"milliseconds",elapsed}};if(app->sim&&flag(app->sim->settings,"profileCombatSystems")){evidence["effects"]=effect_counts;evidence["partVisualCache"]=part_visual_cache_stats();}app->probe_event("slow_draw_preparation",evidence);}}
    app->probe_phase("draw-end:"+key);
}
void MoonFlightCanvas::_gui_input(const Ref<InputEvent>& e){if(app)app->canvas_input(this,context,e);}

void MoonFlightApp::draw_ship(MoonFlightCanvas* view,const Json& parts,Vector2 center,double scale,double angle,bool show_selection,const State* lighting_state,const Vec2d* precise_center,ShipPass pass){
    const Vec2d exact_center=precise_center?*precise_center:Vec2d{center.x,center.y};
    const bool profile=(sim&&flag(sim->settings,"profileCombatSystems"))||(view->context=="assembly"&&has_meta("blueprint_performance")&&flag(preferences,"profileBlueprintStages"));std::array<double,4> timings{};std::map<std::string,double> detail_types;
    auto stamp=[&](){return profile?Time::get_singleton()->get_ticks_usec():uint64_t(0);};auto started=stamp();
    // Blueprint construction deliberately has no cast shadows. Flight and
    // laboratory views retain their own lighting and material reflections.
    if(view->context.begins_with("assembly")||view->context=="blueprint_preview")lighting_state=nullptr;
    // Subpixel hulls use their silhouette only. None of those surfaces consumes
    // the shadow geometry, so avoid rebuilding unused occluders for every shard.
    // Only reuse an interior from this flight draw while that exact ship's
    // lighting is still bound. Drawing another ship replaces the binding.
    const bool reuse_lighting=pass==ShipPass::Exterior&&view->context=="flight"&&lighting_state&&
        view->lighting_parts==&parts&&view->lighting_state.t==lighting_state->t;
    const bool shadows=lighting_state&&!reuse_lighting&&
        (view->context=="laboratory_scene"?bool(get_meta("lab_shadows",true)):flag(preferences,"showShadows",true));
    bool material_visible=false;
    if(shadows)for(const auto& part:parts)if(!flag(part,"destroyed")&&flag(part,"attached",true)){const auto& d=catalog->definition(part);bool selected=(show_selection||view->context=="flight")&&part_view_selected(*this,view,part);if(material_resolved(d,scale,selected)){material_visible=true;break;}}
    if(replay_assembly_meshes(*this,view,parts,exact_center,scale,angle,show_selection))return;
    begin_assembly_mesh_capture(*this,view,parts,exact_center,scale,angle,show_selection);AssemblyMeshCaptureGuard capture_guard{view};
    if(!reuse_lighting)prepare_ship_lighting(view,parts,lighting_state,material_visible);
    if(profile)timings[0]=(stamp()-started)/1000.;
    // A cutaway exposes the near half of its shell. Draw the dark far half
    // behind all enclosed hardware, then draw the open steel/front edges last.
    if(pass!=ShipPass::Exterior)for(const auto& part:parts)if(is_armor_frame(part)&&part_view_cutaway(*this,view,part))draw_part_detail(view,part,center,scale,angle,true,&exact_center);
    const ShipLayers layers(parts);
    std::vector<PackedVector2Array> selection_outlines;size_t selected_rcs_parts=0,selected_rcs_rings=0,drawn_parts=0,culled_parts=0;
    for(auto* part_pointer:layers.front){const auto& part=*part_pointer;
        if(pass!=ShipPass::All){
            const bool exterior=is_armor_frame(part)||is_truss(part);
            if(exterior!=(pass==ShipPass::Exterior))continue;
        }
        if(!flag(part,"attached",true))continue;
        if(flag(part,"cppArmorWreck")){
            draw_part_detail(view,part,center,scale,angle,false,&exact_center);
            view->effect_counts["fixedArmorWrecks"]=number(view->effect_counts,"fixedArmorWrecks")+1;
            continue;
        }
        if(flag(part,"destroyed"))continue;
        const auto& definition=view->context=="assembly"?readonly_visual_definition(*catalog,part):catalog->definition(part);std::string category=text(definition,"category");Color fill=color_for(category);
        const auto part_offset=rotate({number(part,"x"),number(part,"y")},angle);if(!part_viewport_visible(exact_center+Vec2d{part_offset.x*scale,-part_offset.y*scale},view->get_size(),definition,scale)){++culled_parts;continue;}++drawn_parts;
        double health=number(part,"health",number(definition,"hp",100))/std::max(1.,number(definition,"hp",100));fill=fill.darkened(float(std::clamp(1-health,0.,.8)));
        // Collision proxies have their own final overlay, independent of
        // selection and of the ordinary authored silhouette below.
        const bool boxes=false;bool selected=(show_selection||view->context=="flight")&&part_view_selected(*this,view,part);
        bool authored_rcs=is_rcs_definition(definition);
        bool cached_hull=material_resolved(definition,scale,selected);
        bool small_cached=!cached_hull&&!selected&&!boxes;
        auto rings=authored_rcs?rcs_selection_contours(*catalog,part,selected):small_cached||cached_hull&&!selected&&!boxes?std::vector<std::vector<Vec2d>>{}:catalog->collision_polygons(part,boxes);
        if(authored_rcs&&selected&&!rings.empty()){++selected_rcs_parts;selected_rcs_rings+=rings.size();}
        // Selection follows the smooth authored tank, while the collision
        // proxy remains deliberately cheap for physics and optional debug boxes.
        if(selected&&!boxes&&category=="tank"&&text(definition,"shape")=="capsule"&&!flag(part,"tankFrame")&&!part.contains("cppFragmentClip")){
            double w=number(definition,"width"),h=number(definition,"height"),neck=std::min(h*.036,w*.045),length=w-2*neck,cap=std::min(h*.24,length*.45);std::vector<Vec2d> outline;outline.reserve(130);
            for(int side=0;side<2;++side)for(int i=0;i<=64;++i){double t=(side?PI/2:-PI/2)+PI*i/64;Vec2d local{(side?-1:1)*(length/2-cap)+cap*std::cos(t),h/2*std::sin(t)};if(flag(part,"mirrored"))local.y=-local.y;outline.push_back(rotate(local,number(part,"angle"))+Vec2d{number(part,"x"),number(part,"y")});}
            rings={std::move(outline)};for(double sign:{-1.,1.}){std::vector<Vec2d> connector;for(auto local:tank_connector_outline(w,h,sign,32)){if(flag(part,"mirrored"))local.y=-local.y;connector.push_back(rotate(local,number(part,"angle"))+Vec2d{number(part,"x"),number(part,"y")});}rings.push_back(std::move(connector));}
        }
        started=stamp();if(cached_hull)draw_part_detail(view,part,center,scale,angle,false,&exact_center);if(profile){double duration=(stamp()-started)/1000.;timings[1]+=duration;if(view->context=="assembly")detail_types[text(part,"typeId")]+=duration;}
        started=stamp();if(small_cached)draw_small_hull(view,*catalog,part,definition,exact_center,scale,angle,fill);if(profile)timings[2]+=(stamp()-started)/1000.;started=stamp();
        if(!rings.empty())assembly_mesh_capture_nonmesh(view);
        for(auto& ring:rings){if(ring.size()<3)continue;PackedVector2Array polygon;for(auto point:ring){auto p=rotate(point,angle);polygon.push_back({float(exact_center.x+p.x*scale),float(exact_center.y-p.y*scale)});}
            // Small damaged fragments can collapse to coincident float pixels
            // after projection. Validate that exact projected contour before
            // submitting it to CanvasServer; its outline remains visible.
            if(!cached_hull&&!authored_rcs){
                // Submit only validated triangles.  Passing a concave or
                // nearly-collinear contour directly to CanvasServer can make
                // its triangulator reject the complete polygon and emit an
                // "Invalid polygon data" error.  Geometry2D gives us a
                // stable index list; each triangle is checked for finite,
                // non-zero area before submission.
                const auto indices=Geometry2D::get_singleton()->triangulate_polygon(polygon);
                size_t valid_triangles=0;
                for(int i=0;i+2<indices.size();i+=3){
                    const int ia=indices[i],ib=indices[i+1],ic=indices[i+2];
                    if(ia<0||ib<0||ic<0||ia>=polygon.size()||ib>=polygon.size()||ic>=polygon.size())continue;
                    const Vector2 a=polygon[ia],b=polygon[ib],c=polygon[ic];
                    const float area=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
                    if(!std::isfinite(area)||std::abs(area)<1e-4f)continue;
                    PackedVector2Array triangle;triangle.push_back(a);triangle.push_back(b);triangle.push_back(c);
                    view->draw_polyline(triangle,fill,1.0f,true);++valid_triangles;
                }
                if(!valid_triangles)view->effect_counts["collapsedHullFills"]=number(view->effect_counts,"collapsedHullFills")+1;
            }
            PackedVector2Array outline=polygon;outline.push_back(polygon[0]);if(selected)selection_outlines.push_back(std::move(outline));else view->draw_polyline(outline,boxes?Color(.45,.85,.9,.8):Color(.76,.77,.78),1.f,true);
        }
        Vec2d offset=rotate({number(part,"x"),number(part,"y")},angle);Vector2 p(float(exact_center.x+offset.x*scale),float(exact_center.y-offset.y*scale));
        if(scale>12&&part_view_crew_marker(*this,view,part)){assembly_mesh_capture_nonmesh(view);view->draw_circle(p,4,Color(.26,.54,.68));}
        if(!part.contains("cppFragmentClip")&&number(part,"temperatureK",285)>700){assembly_mesh_capture_nonmesh(view);view->draw_circle(p,3,Color(1,.3,.08,.7));}
        if(profile)timings[3]+=(stamp()-started)/1000.;
    }
    view->effect_counts["drawnParts"]=number(view->effect_counts,"drawnParts")+drawn_parts;view->effect_counts["culledParts"]=number(view->effect_counts,"culledParts")+culled_parts;
    if(pass!=ShipPass::Interior)draw_collision_overlay(*this,view,parts,exact_center,scale,angle);
    // Highlight every selected part at the same final layer. Later hardware
    // and outer armour must not paint over an earlier part's gold contour.
    for(const auto& outline:selection_outlines)view->draw_polyline(outline,Color(1,.82,.4),2.5f,true);
    view->effect_counts["selectedOutlineRings"]=number(view->effect_counts,"selectedOutlineRings")+selection_outlines.size();
    view->effect_counts["rcsSelectedParts"]=number(view->effect_counts,"rcsSelectedParts")+selected_rcs_parts;
    view->effect_counts["rcsSelectedOutlineRings"]=number(view->effect_counts,"rcsSelectedOutlineRings")+selected_rcs_rings;
    if(pass!=ShipPass::Interior&&view->context=="flight")draw_blueprint_sectors(*this,view,parts,center,scale,angle);
    finish_assembly_mesh_capture(view);
    if(profile){size_t index=0;for(auto name:{"drawLightingMs","drawDetailMs","drawSilhouetteMs","drawContourMs"})view->effect_counts[name]=number(view->effect_counts,name)+timings[index++];if(view->context=="assembly")view->effect_counts["detailByTypeMs"]=detail_types;}
}
void MoonFlightApp::draw_canvas(MoonFlightCanvas* view,String context){
    if(context=="map_navigation"){
        RenderingServer::get_singleton()->canvas_item_set_draw_index(view->get_canvas_item(),200);
        draw_navigation_overlay(view);
        return;
    }
    if(draw_reference_plume_fixture(*this,view,context))return;
    if(context=="assembly_drag"){
        if(!assembly_palette_type.is_empty()&&(assembly_palette_pointer-assembly_palette_press).length()>=4&&catalog->parts.contains(std::string(assembly_palette_type.utf8().get_data()))){
            auto p=make_assembly_part(*catalog,assembly_palette_type.utf8().get_data(),"p-drag");const auto offset=assembly_part_center(*catalog,p);p["x"]=-offset.x;p["y"]=-offset.y;Vector2 origin=assembly_palette_pointer-view->get_global_position();Json preview;
            if(canvas&&canvas->get_global_rect().has_point(assembly_palette_pointer)){
                auto center=canvas->get_size()*.5+v2(design_pan);auto local=assembly_palette_pointer-canvas->get_global_position()-center;p["x"]=local.x/design_scale-offset.x;p["y"]=-local.y/design_scale-offset.y;bool fitted=false;
                if(is_armor_frame(p)){auto host=armor_frame_drop_host(*catalog,editor->blueprint["parts"],{local.x/design_scale,-local.y/design_scale});for(const auto& target:editor->blueprint["parts"])if(text(target,"id")==host){fit_armor_frame(*catalog,p,target);fitted=true;break;}}
                if(!fitted){auto placed=editor->placement_pose(p,Json::array({p}),double(get_meta("assembly_grid_step",.25)),bool(get_meta("assembly_surface_snap",true)),bool(get_meta("assembly_grid_lock",true)));for(const char* key:{"x","y","angle"})p[key]=placed[key];}
                origin=canvas->get_global_position()+center-view->get_global_position();preview=Json::array({p});if(editor->mirror_enabled()&&std::abs(assembly_part_center(*catalog,p).y)>.005){auto reflected=p;reflected["id"]="p-drag-mirror";reflected["y"]=-number(p,"y");reflected["angle"]=wrap_angle(-number(p,"angle"));reflected["mirrored"]=!flag(p,"mirrored");preview.push_back(reflected);}
            }else preview=Json::array({p});
            draw_ship(view,preview,origin,design_scale,0,false);
        }return;
    }
    if(context=="assembly_armor_profile"){draw_assembly_armor(view);return;}
    if(context.begins_with("demand:")){draw_demand_chart(view);return;}
    if(context=="radar_scope"||context=="infrared_scope"){draw_sensor_scope(view,context);return;}
    if(context.begins_with("designer")){draw_designer(view,context);return;}
    if(context=="startup_materials"){draw_startup_materials(view);return;}
    if(context.begins_with("laboratory")){draw_laboratory(view,context);return;}
    double ignored_draw_ms=0;auto draw_started=Time::get_singleton()->get_ticks_usec();struct DrawTimer{double& output;uint64_t started;~DrawTimer(){output=(Time::get_singleton()->get_ticks_usec()-started)/1000.;}} draw_timer{context=="flight"?last_draw_ms:ignored_draw_ms,draw_started};
    if(!catalog||!sim)return;struct DrawingDefinitions {Catalog* catalog;explicit DrawingDefinitions(Catalog* c):catalog(c){catalog->begin_tick_cache();}~DrawingDefinitions(){catalog->end_tick_cache();}} definitions(catalog.get());auto size=view->get_size();Vector2 center=size*.5;
    if(context=="menu"){draw_menu_backdrop(view);return;}
    if(context=="assembly_part_preview"||context=="assembly_thumbnail"||context=="blueprint_preview"){
        Json thumbnail_parts;
        const Json& parts=context=="blueprint_preview"?view->blueprint_preview_parts:thumbnail_parts;
        if(context=="blueprint_preview"){
            const bool blueprint=lunar_palette::second_sun();
            if(blueprint)view->draw_rect(Rect2({0,0},size),Color::html("#254e62"));
            const Color grid=blueprint?Color::html("#0b3041"):Color(.55,.54,.51,.15);
            const Color axis=blueprint?Color::html("#638698"):Color(.72,.70,.66,.30);
            for(float x=std::fmod(center.x,32.f);x<size.x;x+=32)view->draw_line({x,0},{x,size.y},grid);
            for(float y=std::fmod(center.y,32.f);y<size.y;y+=32)view->draw_line({0,y},{size.x,y},grid);
            view->draw_line({center.x,0},{center.x,size.y},axis);view->draw_line({0,center.y},{size.x,center.y},axis);
            if(parts.empty())return;
        }
        else{
            String type=context=="assembly_thumbnail"?String(view->get_meta("assembly_preview_type",String())):String(get_meta("assembly_preview_type",String()));String id=context=="assembly_part_preview"?String(get_meta("assembly_preview_part_id",String())):String();
            Json part;for(const auto& candidate:editor->blueprint["parts"])if(str(text(candidate,"id"))==id&&!id.is_empty()){part=candidate;break;}
            if(part.is_null()&&!type.is_empty()&&catalog->parts.contains(type.utf8().get_data()))part=make_assembly_part(*catalog,type.utf8().get_data(),"p-preview");
            if(part.is_null())return;part["x"]=0;part["y"]=0;thumbnail_parts=Json::array({std::move(part)});
        }
        double left=1e100,right=-1e100,low=1e100,high=-1e100;for(const auto& part:parts)for(const auto& ring:part_extent_hull(*catalog,part))for(auto p:ring){left=std::min(left,p.x);right=std::max(right,p.x);low=std::min(low,p.y);high=std::max(high,p.y);}
        if(right<left||high<low)return;const double margin=context=="blueprint_preview"?56.:18.;
        double scale=std::clamp(std::min((size.x-margin)/std::max(.05,right-left),(size.y-margin)/std::max(.05,high-low)),.2,300.);
        Vector2 origin=center+Vector2(float(-(left+right)*.5*scale),float((low+high)*.5*scale));draw_ship(view,parts,origin,scale,0,false);return;
    }
    if(context=="navball"){if(sim->player()){view->draw_circle(center,54,Color(.12,.13,.15));view->draw_arc(center,54,0,float(2*PI),64,Color(.6,.6,.6),1.5,true);view->draw_line(center-Vector2(48,0),center+Vector2(48,0),Color(.35,.35,.35),1);view->draw_line(center-Vector2(0,48),center+Vector2(0,48),Color(.35,.35,.35),1);double a=controlled_vehicle_state(this).theta;view->draw_line(center,center+Vector2(float(std::cos(a)*44),float(-std::sin(a)*44)),Color(.9,.9,.9),3,true);view->draw_string(ui_font,{10,139},str("姿态球"),HORIZONTAL_ALIGNMENT_LEFT,-1,11,Color(.7,.7,.7));}return;}
    const bool blue_stage=context=="assembly"&&lunar_palette::second_sun();
    view->draw_rect(Rect2({0,0},size),context=="assembly"?Color::html(blue_stage?"#254e62":"#191919"):Color(.015,.018,.025));
    if(context=="menu"||context=="flight"){
        draw_background_stars(view,size);
    }
    if(context=="assembly"||context=="designer"){
        double scale=design_scale;Vector2 origin=center+v2(design_pan);float step=float(scale*(context=="assembly"?double(get_meta("assembly_grid_step",.25)):1));
        if(!std::isfinite(step)||step<=0||!std::isfinite(origin.x)||!std::isfinite(origin.y))return;
        for(int grow=0;grow<32&&step<8;++grow)step*=2;step=std::max(step,8.f);
        const float start_x=std::fmod(origin.x,step),start_y=std::fmod(origin.y,step);
        const int columns=std::clamp(int(std::ceil((size.x-start_x)/step)),0,2048),rows=std::clamp(int(std::ceil((size.y-start_y)/step)),0,2048);
        const Color grid=blue_stage?Color::html("#0b3041"):Color(.12,.13,.14);
        const Color axis=blue_stage?Color::html("#638698"):Color(.23,.26,.28);
        for(int i=0;i<columns;++i){float x=start_x+i*step;view->draw_line({x,0},{x,size.y},grid,1);}
        for(int i=0;i<rows;++i){float y=start_y+i*step;view->draw_line({0,y},{size.x,y},grid,1);}
        view->draw_line({0,origin.y},{size.x,origin.y},axis,1);view->draw_line({origin.x,0},{origin.x,size.y},axis,1);
        if(context=="assembly"){
            struct AssemblyDrawTimer{MoonFlightApp* app;uint64_t begin;~AssemblyDrawTimer(){double ms=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;app->set_meta("assembly_last_draw_preparation_ms",ms);if(!app->has_meta("assembly_first_draw_preparation_ms"))app->set_meta("assembly_first_draw_preparation_ms",ms);}} assembly_timer{this,Time::get_singleton()->get_ticks_usec()};
            const bool profile_prepare=has_meta("blueprint_performance");auto prepare_tick=[&]{return profile_prepare?Time::get_singleton()->get_ticks_usec():uint64_t(0);};auto definitions_started=prepare_tick();
            auto definition_proof=readonly_visual_definitions().prepare_immutable_draw(*catalog,editor->blueprint["parts"]);auto roots_started=prepare_tick();
            panel_visual_roots().prepare(*catalog,editor->blueprint["parts"]);auto roots_finished=prepare_tick();
            const Vec2d exact_origin{double(size.x)*.5+design_pan.x,double(size.y)*.5+design_pan.y};view->effect_counts=Json::object();if(profile_prepare){view->effect_counts["prepareDefinitionsMs"]=(roots_started-definitions_started)/1000.;view->effect_counts["preparePanelRootsMs"]=(roots_finished-roots_started)/1000.;view->effect_counts["drawScalePixelsPerM"]=scale;}draw_ship(view,editor->blueprint["parts"],origin,scale,0,true,nullptr,&exact_origin);if(!bool(get_meta("assembly_external_view",false)))draw_blueprint_sectors(*this,view,editor->blueprint["parts"],origin,scale,0);draw_assembly_workspace_overlay(this,view);
            draw_decal_tools(this,view,exact_origin);
            auto com_started=prepare_tick();if(!bool(get_meta("assembly_external_view",false))){const auto com=readonly_visual_definitions().center_of_mass();Vector2 cp=origin+Vector2(float(com.x*scale),float(-com.y*scale));view->draw_circle(cp,5,Color(.9,.75,.25));view->draw_line(cp-Vector2(9,0),cp+Vector2(9,0),Color(.9,.75,.25),1);view->draw_line(cp-Vector2(0,9),cp+Vector2(0,9),Color(.9,.75,.25),1);}if(profile_prepare)view->effect_counts["prepareComMs"]=(prepare_tick()-com_started)/1000.;
        }else if(designer){
            auto& project=designer->project;auto shapes=project.value("shapes",Json::array());
            for(auto& shape:shapes){auto rings=shape_rings(shape);for(auto& ring:rings){if(!ring.is_array()||ring.size()<3)continue;PackedVector2Array poly;for(auto& p:ring){double x=p.is_array()?p[0].get<double>():number(p,"x"),y=p.is_array()?p[1].get<double>():number(p,"y");poly.push_back(origin+Vector2(float(x*scale),float(y*scale)));}poly.push_back(poly[0]);view->draw_polyline(poly,Color(.88,.88,.9),1.5,true);}}
            auto mounts=project.value("mounts",Json::array());for(auto& m:mounts){auto p=origin+Vector2(float(number(m,"x")*scale),float(number(m,"y")*scale));view->draw_circle(p,5,Color(.4,.8,.55));}
        }
        if(context=="assembly"){double wanted=100/std::max(.000001,scale),order=std::pow(10.,std::floor(std::log10(wanted))),fraction=wanted/order;double meters=order*(fraction>=5?5:fraction>=2?2:1);float pixels=float(meters*scale);Vector2 at(12,size.y-20);const Color ink=blue_stage?Color::html("#e5f0f2"):Color(.72,.75,.78);view->draw_line(at,at+Vector2(pixels,0),ink,2,true);view->draw_line(at-Vector2(0,4),at+Vector2(0,4),ink,1,true);view->draw_line(at+Vector2(pixels,-4),at+Vector2(pixels,4),ink,1,true);String length=str(compact_number(meters>=1000?meters/1000:meters,meters>=1?0:meters>=.1?1:meters>=.01?2:3))+(meters>=1000?" km":" m");view->draw_string(ui_font,at+Vector2(pixels+8,4),length,HORIZONTAL_ALIGNMENT_LEFT,-1,12,ink);view->effect_counts["assemblyScaleMeters"]=meters;view->effect_counts["assemblyScalePixels"]=pixels;}else view->draw_string(ui_font,{12,size.y-12},"1 m / "+String::num_real(scale)+" px",HORIZONTAL_ALIGNMENT_LEFT,-1,12,Color(.6,.6,.6));return;
    }
    if(context=="lab"){
        float thickness=float(std::clamp(number(lab_parameters,"thicknessMm",10)*2.,8.,180.));view->draw_rect(Rect2({center.x-thickness/2,25},{thickness,size.y-50}),Color(.5,.53,.56));view->draw_line({40,center.y},{center.x-thickness/2-12,center.y},Color(.9,.57,.25),3,true);view->draw_circle({center.x-thickness/2-14,center.y},8,Color(.85,.5,.2));view->draw_string(ui_font,{24,size.y-14},str("真空 / 独立试验 / 不推进飞行世界"),HORIZONTAL_ALIGNMENT_LEFT,-1,13,Color(.7,.7,.7));return;
    }
    if(context!="flight"||!sim->player())return;
    auto* player=sim->player();const auto observed=flight_camera_state(this);double now=observed.t;const auto* controlled=controlled_kkv(this);const auto active_target=controlled?text(*controlled,"targetId"):sim->target_id;
    if(map_view){
        Vec2d base=map_reference()+camera;double scale=std::min(size.x,size.y)/std::max(1e-9,span_km);
        auto project=[&](double x,double y){return center+Vector2(float((x-base.x)*scale),float(-(y-base.y)*scale));};
        draw_celestial_map(view);
        const auto contacts=known_contacts(*sim);const auto orbit_contacts=known_orbit_contacts(*sim);auto& orbit_history=player->runtime["displayedForeignOrbitKeys"];if(!orbit_history.is_array())orbit_history=Json::array();for(const auto& fitted:orbit_contacts)if(!flag(fitted,"friendly")&&canonical_target_key(active_target)==text(fitted,"key")&&std::find(orbit_history.begin(),orbit_history.end(),fitted["key"])==orbit_history.end()){if(orbit_history.size()>=128)orbit_history.erase(orbit_history.begin());orbit_history.push_back(fitted["key"]);}
        const auto tick=Time::get_singleton()->get_ticks_usec();
        const bool refresh_fallback=!view->orbit_refresh_us||tick-view->orbit_refresh_us>=500000;
        if(refresh_fallback){view->contact_orbits.clear();view->orbit_refresh_us=tick;}
        const bool clear_screen=bool(get_meta("cinematic_clear_screen",false));const auto picked_key=std::string(String(get_meta("flight_contact_key",String())).utf8().get_data());Json friendly_styles=Json::array();
        int continuous_curves=0,fallback_curves=0;bool observed_continuous=false;
        static std::map<uint64_t,std::pair<std::string,OrbitDisplayTrace>> traces;
        if(traces.size()>8)traces.clear();auto& trace=traces[uint64_t(view->get_instance_id())];
        const auto trace_id=player->id+":"+std::to_string(reinterpret_cast<uintptr_t>(sim.get()));if(trace.first!=trace_id){trace.first=trace_id;trace.second=OrbitDisplayTrace();}
        if(!clear_screen&&flag(preferences,"showOrbit",true))for(const auto& current:orbit_contacts){
            if(!flag(current,"orbitReady")||!current.contains("orbit"))continue;
            const auto key=text(current,"key");const bool friendly=flag(current,"friendly"),self=key=="ship:"+player->id;
            const bool missile=text(current,"kind")=="missile";
            if(missile&&!flag(preferences,"showKkvOrbits",true))continue;
            if(self&&bool(get_meta("celestial_forecast_visible",false))&&!bool(get_meta("celestial_forecast_live_conic",false)))continue;
            // Foreign geometry is derived only from the last measured solution,
            // never the hidden current state of that ship. Always show tracked
            // missile/KKV trajectories when KKV orbit visualization is enabled.
            if(!friendly&&!self&&!missile&&canonical_target_key(active_target)!=key&&std::find(orbit_history.begin(),orbit_history.end(),Json(key))==orbit_history.end())continue;
            auto source=state_from_json(current["orbit"]);if(!friendly&&sim->time>=source.t)source=conic_state_at(source,sim->time);
            OrbitDisplayCurve curve;const bool continuous=!missile&&orbit_display_conic(source,sim->time,scale,curve);OrbitPath fallback;
            if(missile){fallback=orbit_display_kkv_forward(source,sim->time);++fallback_curves;}
            else if(!continuous){
                auto cached=std::find_if(view->contact_orbits.begin(),view->contact_orbits.end(),[&](const auto& entry){return entry.key==key;});
                if(cached==view->contact_orbits.end()){if(sim->time>=source.t)source=conic_state_at(source,sim->time);view->contact_orbits.push_back({key,orbit_path(source,256),friendly});cached=std::prev(view->contact_orbits.end());}
                fallback=cached->path;++fallback_curves;
            }else{++continuous_curves;if(self){observed_continuous=true;trace.second.observe(curve,sim->time,scale);}}
            const auto style=map_orbit_contact_style(*sim,current,active_target,selected_kkv_key,picked_key);
            const bool designated=style.designated,kkv_highlighted=style.highlighted;
            const auto ink=self&&!sim->nodes.empty()?Color(.23f,.56f,.98f,.94f):style.ink;
            if(friendly)friendly_styles.push_back({{"key",key},{"highlighted",style.highlighted},{"alpha",ink.a}});
            PackedVector2Array line;PackedColorArray colors;const OrbitDirectionGradient gradient(source,sim->time);
            const celestial_map::Projection orbit_camera{base,size.x,size.y,span_km};
            const auto visible_curve=continuous?navigation_display::current_curve(source,sim->time,orbit_camera,curve):!missile?navigation_display::current_curve(fallback,orbit_camera):navigation_display::CurrentCurve{};
            const size_t total_points=missile?fallback.points.size():visible_curve.points.size();
            auto color_at=[&](Vec2d point,size_t point_index){
                auto color=ink;
                if(!missile){
                    const float light=float(gradient.luminance(point));
                    color.r*=light;color.g*=light;color.b*=light;
                }else if(total_points>1){
                    const float progress=float(point_index)/float(total_points-1);
                    color.a*=kkv_highlighted?(1.f-.12f*progress):(1.f-.35f*progress);
                }
                return color;
            };
            const float orbit_width=missile?(kkv_highlighted?1.9f:1.0f):(designated?1.7f:1.1f);
            auto flush=[&]{if(line.size()>1)view->draw_polyline_colors(line,colors,orbit_width,true);line=PackedVector2Array();colors=PackedColorArray();};
            auto world_at=[&](size_t index){return missile?Vec2d{fallback.points[index].x,fallback.points[index].y}:visible_curve.points[index];};
            for(size_t i=1;i<total_points;++i){const auto before=world_at(i-1),after=world_at(i);const auto first=orbit_camera.project(before),last=orbit_camera.project(after);auto a=first,b=last;
                if(!celestial_map::clip_segment(a,b,size.x,size.y)){flush();continue;}
                if((b-a).length()<1e-7)continue;
                const Vector2 p{float(a.x),float(a.y)},q{float(b.x),float(b.y)};
                if(!line.is_empty()&&line[line.size()-1].distance_to(p)>.01f)flush();
                const auto delta=last-first;const double square=delta.dot(delta);const auto ca=color_at(before,i-1),cb=color_at(after,i);
                const float ta=float(square>0?std::clamp((a-first).dot(delta)/square,0.,1.):0.),tb=float(square>0?std::clamp((b-first).dot(delta)/square,0.,1.):1.);
                if(line.is_empty()){line.push_back(p);colors.push_back(ca.lerp(cb,ta));}line.push_back(q);colors.push_back(ca.lerp(cb,tb));
            }flush();
            if(self)set_meta("current_orbit_screen_sampling",str(Json{{"adaptiveClosedCurve",visible_curve.adaptive},{"samplingLimited",visible_curve.limited},{"visibleErrorBoundPixels",visible_curve.maximum_visible_error_bound},{"submittedSourcePoints",total_points},{"openAndImpactKeepOriginalEventCurve",continuous?!curve.closed:!fallback.closed||fallback.impacted}}.dump()));
            const bool impacted=continuous?curve.impacted:fallback.impacted;const Vec2d impact=continuous?curve.impact:Vec2d{fallback.impact.x,fallback.impact.y};
            if(impacted&&(missile?kkv_highlighted:(friendly||designated))){auto at=project(impact.x,impact.y);view->draw_arc(at,8,0,float(2*PI),24,Color(1,.32,.18),2,true);view->draw_line(at-Vector2(5,5),at+Vector2(5,5),Color(1,.32,.18),2);view->draw_line(at+Vector2(-5,5),at+Vector2(5,-5),Color(1,.32,.18),2);view->draw_string(ui_font,at+Vector2(12,-9),str("预计撞击"),HORIZONTAL_ALIGNMENT_LEFT,-1,11,Color(1,.45,.3));}
        }
        set_meta("map_friendly_orbit_styles",str(friendly_styles.dump()));
        if(!clear_screen){
            const RID overlay=ensure_tactical_overlay(view);
            auto* rs=RenderingServer::get_singleton();
            const auto player_radar=player->runtime.value("radar",Json::object());
            const bool has_radar_obs=player_radar.contains("observerPositionKm")&&player_radar["observerPositionKm"].is_object();
            const Vec2d radar_obs_delta=has_radar_obs?Vec2d{player->state.x-number(player_radar["observerPositionKm"],"x"),player->state.y-number(player_radar["observerPositionKm"],"y")}:Vec2d{};
            for(const auto& contact:contacts){
                auto state=contact.value("state",Json::object());
                const bool friendly=flag(contact,"friendly");
                const Vec2d world_pos=friendly?Vec2d{number(state,"x"),number(state,"y")}:Vec2d{number(state,"x")+radar_obs_delta.x,number(state,"y")+radar_obs_delta.y};
                auto p=project(world_pos.x,world_pos.y);
                const bool is_missile=text(contact,"kind")=="missile";
                const bool is_enemy=text(contact,"faction")=="enemy"||flag(contact,"enemy");
                const bool incoming=is_missile&&!friendly&&flag(contact,"incoming");
                Color color=friendly?Color(.35f,.95f,.5f):is_enemy?Color(1.f,.28f,.24f):Color(.65f,.65f,.65f);
                const bool selected=canonical_target_key(active_target)==text(contact,"key");
                if(overlay.is_valid()&&rs){
                    const auto* ship_ptr=sim->ship(text(contact,"id"));
                    const auto* missile_ptr=is_missile?find_kkv(*sim,text(contact,"id")):nullptr;
                    const std::string menu_key=std::string(String(get_meta("flight_contact_key",String())).utf8().get_data());
                    const bool kkv_selected=is_missile&&(selected||text(contact,"key")==selected_kkv_key||text(contact,"key")==menu_key);
                    if(text(contact,"kind")=="debris"||(ship_ptr&&is_orbital_debris(*ship_ptr))){
                        color=Color(.62f,.62f,.62f);
                        rs->canvas_item_add_rect(overlay,Rect2(p-Vector2(3.5f,3.5f),Vector2(7.f,7.f)),color);
                    }else if(is_missile){
                        double heading=0.;
                        if(missile_ptr){
                            const auto mst=missile_ptr->value("state",missile_ptr->value("s",Json::object()));
                            heading=number(mst,"theta",std::atan2(number(mst,"vy"),number(mst,"vx")));
                            if(friendly)color=kkv_ai_enabled(*missile_ptr)?Color(.35f,.95f,.5f):Color(1,1,1);
                        }else{
                            heading=std::atan2(number(state,"vy")-observed.vy,number(state,"vx")-observed.vx);
                        }
                        PackedVector2Array arrow;for(Vec2d q:std::vector<Vec2d>{{4.6,0},{-3.2,-2.5},{-1.6,0},{-3.2,2.5}}){auto v=rotate(q,heading);arrow.push_back(p+Vector2(float(v.x),float(-v.y)));}
                        arrow.push_back(arrow[0]);overlay_polyline(overlay,arrow,color,1.35f);
                        if(kkv_selected)overlay_box(overlay,p,9.5f,friendly?Color(.45f,1.f,.62f,.95f):Color(1.f,.82f,.32f,.95f),1.4f);
                    }else if(ship_ptr&&ship_ptr->faction=="friendly"){
                        const double heading=ship_ptr->state.theta;
                        const bool ai=friendly_ai_proxy_enabled(*ship_ptr);
                        color=ai?Color(.35f,.95f,.5f):Color(1,1,1);
                        PackedVector2Array arrow;for(Vec2d q:std::vector<Vec2d>{{7,0},{-5,-4},{-3,0},{-5,4}}){auto v=rotate(q,heading);arrow.push_back(p+Vector2(float(v.x),float(-v.y)));}
                        arrow.push_back(arrow[0]);overlay_polyline(overlay,arrow,color,2.f);
                    }else{
                        rs->canvas_item_add_circle(overlay,p,3.5f,color,true);
                    }
                    if(!is_missile&&text(contact,"key")==menu_key)overlay_ring(overlay,p,12.f,Color(1,1,1),1.5f,36);
                    if(!is_missile&&selected)overlay_ring(overlay,p,9.f,Color(.95f,.8f,.3f),1.5f,28);
                    if((is_missile?kkv_selected:(selected||friendly))&&ui_font.is_valid())ui_font->draw_string(overlay,p+Vector2(11.f,-5.f),str(text(contact,"name")),HORIZONTAL_ALIGNMENT_LEFT,-1,11,color);
                }else{
                    const bool kkv_selected=is_missile&&(selected||text(contact,"key")==selected_kkv_key||text(contact,"key")==std::string(String(get_meta("flight_contact_key",String())).utf8().get_data()));
                    if(!friendly_map_marker(this,view,contact,p,color))view->draw_circle(p,3.f,color);
                    if(!is_missile&&text(contact,"key")==std::string(String(get_meta("flight_contact_key",String())).utf8().get_data()))view->draw_arc(p,12,0,float(2*PI),48,Color(1,1,1),1.5,true);
                    if(!is_missile&&selected)view->draw_arc(p,9,0,float(2*PI),32,Color(.95,.8,.3),1.5,true);
                    if(kkv_selected)view->draw_rect(Rect2(p-Vector2(9.5f,9.5f),Vector2(19.f,19.f)),friendly?Color(.45f,1.f,.62f):Color(1.f,.82f,.32f),false,1.4f);
                    if(is_missile?kkv_selected:(selected||friendly))view->draw_string(ui_font,p+Vector2(10,-6),str(text(contact,"name")),HORIZONTAL_ALIGNMENT_LEFT,-1,11,color);
                }
            }
        }
        const auto apsides=orbit_display_apsides(observed,now,scale);
        if(!clear_screen&&flag(preferences,"showOrbit",true)&&flag(preferences,"showApsides",true)&&(!bool(get_meta("celestial_forecast_visible",false))||bool(get_meta("celestial_forecast_live_conic",false)))&&apsides.resolved){
            for(bool apo:{false,true}){if(apo&&!apsides.has_apoapsis)continue;const auto location=apo?apsides.apoapsis:apsides.periapsis;auto at=project(location.x,location.y);if(at.x<0||at.x>size.x||at.y<0||at.y>size.y)continue;view->draw_circle(at,4,Color(.35,.95,.5));view->draw_string(ui_font,at+Vector2(7,-5),apo?"AP":"PE",HORIZONTAL_ALIGNMENT_LEFT,-1,11,Color(.55,.92,.64));}
        }
        set_meta("orbit_display_stats",str(Json{{"continuousCurves",continuous_curves},{"fallbackCurves",fallback_curves},{"observedContinuous",observed_continuous},{"apsidesResolved",apsides.resolved},{"eccentricity",apsides.eccentricity},{"radialSpanPixels",apsides.radial_span_pixels},{"drawFrames",trace.second.draw_frames},{"advancingFrames",trace.second.advancing_frames},{"changedFrames",trace.second.changed_frames},{"plateauFrames",trace.second.plateau_frames},{"maximumPlateauRun",trace.second.maximum_plateau_run},{"maximumStepPixels",trace.second.maximum_step_pixels},{"epoch",sim->time}}.dump()));

    }else{
        view->effect_particle_count=0;view->effect_meshes.clear();view->effect_counts=Json::object();Vec2d base={observed.x+camera.x/1000,observed.y+camera.y/1000};Vector2 origin=center+hit_shake_offset;double scale=ship_scale;
        // Definitions are pinned below, after fleet and viewport culling.
        // Hidden vessels need no render preparation; transient fragment artwork
        // continues through the ordinary definition checks.
        auto project=[&](double x,double y){return origin+Vector2(float((x-base.x)*1000*scale),float(-(y-base.y)*1000*scale));};
        std::array<double,7> draw_stages{};
        auto stamp=[](){return Time::get_singleton()->get_ticks_usec();};
        auto timed=[&](int index,uint64_t begin){draw_stages[index]+=(stamp()-begin)/1000.;};
        FlightOpticalScene optical(*sim,*player,{observed.x,observed.y});
        const bool exhaust_enabled=flag(preferences,"showEffects",true);
        double fusion_reach=-1.;
        // Compose all visible interiors first. Physical debris is submitted once
        // in world space, then the actual perforated skins and trusses occlude
        // it pixel by pixel, including pieces crossing a torn edge.
        struct Exterior {const Ship* ship;Vector2 origin;Vec2d precise;};
        std::vector<Exterior> exteriors;
        std::optional<FlightDebrisCoverage> coverage;
        for(auto& ship:sim->ships){
            Vector2 p=project(ship.state.x,ship.state.y);
            const double radius=number(ship.stats,"radius",10);
            const bool hull_in_view=flight_hull_visible(p,size,radius,scale);
            if(!hull_in_view){
                if(!exhaust_enabled)continue;
                const auto jets=ship.runtime.find("lastEngineJets");
                const bool burning=jets!=ship.runtime.end()&&active_fusion_exhaust(*jets);
                const bool preview_needed=!burning&&sim->paused&&(&ship==player)&&sim->engine_latched&&sim->throttle>0.;
                if(!burning&&!preview_needed)continue;
                if(fusion_reach<0.)fusion_reach=fusion_exhaust_reach(*catalog);
                if(!flight_hull_visible(p,size,1.15*(radius+fusion_reach),scale))continue;
                // A manual ignition while paused can precede the first
                // integrated jet. Only the local pilot has a live preview.
                if(preview_needed){
                    const auto preview=paused_main_exhaust_preview(*this,ship);
                    if(!preview||!active_fusion_exhaust(*preview))continue;
                }
            }
            if(!optical.visible_hull(ship))continue;
            auto cm=ship.stats.value("com",Json::object());auto offset=rotate({number(cm,"x"),number(cm,"y")},ship.state.theta);const Vec2d exact_origin{double(origin.x)+(((ship.state.x-observed.x)*1000-camera.x)-offset.x)*scale,double(origin.y)-(((ship.state.y-observed.y)*1000-camera.y)-offset.y)*scale};Vector2 drawing_origin(float(exact_origin.x),float(exact_origin.y));
            auto begin=stamp();
            if(!hull_in_view){
                // The ship stays culled: no hull geometry, definition prepass,
                // collision overlays, part effects or visible-hull counters.
                draw_ship_exhaust(view,ship,drawing_origin,scale);timed(1,begin);
                continue;
            }
            if(ship.faction!=player->faction)view->effect_counts["visibleForeignHulls"]=number(view->effect_counts,"visibleForeignHulls")+1;
            view->effect_counts["visibleShips"]=number(view->effect_counts,"visibleShips")+1;
            catalog->prime_readonly_definitions(ship.parts);view->effect_counts["definitionCandidateParts"]=number(view->effect_counts,"definitionCandidateParts")+ship.parts.size();
            bool layered=false;
            if(has_visible_armor(ship.parts)){
                layered=has_venting_wreck(ship.parts);
                if(!layered&&!sim->debris.empty()){
                    if(!coverage)coverage.emplace(*sim,optical,origin,size,base,scale,preferences);
                    // The COM extent already encloses the rotating hull. Use
                    // its larger armored bound, and the same precise origin
                    // as the part draw to avoid a pan/zoom edge discrepancy.
                    const Vec2d hull_center=exact_origin+Vec2d{offset.x*scale,-offset.y*scale};
                    const double hull_px=std::max({1.,radius,number(ship.stats,"collisionRadius")})*scale;
                    layered=coverage->overlaps(hull_center,hull_px);
                }
            }
            draw_ship(view,ship.parts,drawing_origin,scale,ship.state.theta,false,&ship.state,&exact_origin,layered?ShipPass::Interior:ShipPass::All);
            if(layered)exteriors.push_back({&ship,drawing_origin,exact_origin});
            timed(0,begin);if(flag(preferences,"showPartBoxes")){view->draw_line(p-Vector2(7,0),p+Vector2(7,0),Color(.9,.75,.25),1);view->draw_line(p-Vector2(0,7),p+Vector2(0,7),Color(.9,.75,.25),1);}
            begin=stamp();if(exhaust_enabled)draw_ship_exhaust(view,ship,drawing_origin,scale);timed(1,begin);
            begin=stamp();draw_part_effects(view,ship.parts,drawing_origin,scale,ship.state.theta,sim->time);timed(2,begin);
        }
        if(!exteriors.empty()){
            auto start=stamp();
            draw_damage_debris(view,sim->debris,origin,scale,base,sim->time,&optical);
            timed(5,start);
            start=stamp();
            for(const auto& outer:exteriors){
                const auto& ship=*outer.ship;
                draw_ship(view,ship.parts,outer.origin,scale,ship.state.theta,false,&ship.state,&outer.precise,ShipPass::Exterior);
            }
            view->effect_counts["debrisBehindArmor"]=exteriors.size();
            timed(0,start);
        }
        auto projectile_started=stamp();
        for(const auto& beam:sim->beams){
            if(!flag(beam,"visibleBeam",false))continue;
            const auto from=beam.find("from"),to=beam.find("to");if(from==beam.end()||to==beam.end())continue;
            const Vec2d a{number(*from,"x"),number(*from,"y")},b{number(*to,"x"),number(*to,"y")};
            if(optical.line_visible(a)&&optical.line_visible(b))view->draw_line(project(a.x,a.y),project(b.x,b.y),Color(1,.25,.25,.6),1.2,true);
        }
        std::vector<ProjectileRenderPoint> projectile_points;
        projectile_points.reserve(sim->projectiles.size());size_t point_batch_cursor=0;
        auto flush_points=[&](){submit_projectile_points(view,projectile_points,point_batch_cursor);projectile_points.clear();};
        auto increment=[&](const char* key){view->effect_counts[key]=number(view->effect_counts,key)+1;};
        auto& shutter=view->optical_frame;
        shutter.camera(observed,camera,{size.x,size.y},scale);
        const double wall=double(Time::get_singleton()->get_ticks_usec())/1e6;
        const bool inspect_optics=has_meta("live_optical_fixture");
        double oldest_sample=-1;
        for(auto& segment:shutter.strokes){
            const bool afterglow=segment.first_draw_s>=0;
            if(segment.first_draw_s<0)segment.first_draw_s=wall;
            const float fade=float(std::clamp(1.-(wall-segment.first_draw_s)/FlightOpticalFrame::shutter_seconds,0.,1.));
            if(fade<=0)continue;
            const double diameter=std::clamp(segment.diameter_m*scale,2.,8.);
            const auto exposure=clip_round_segment(shutter.project_at(segment.start,segment.start_t),shutter.project_at(segment.end,segment.end_t),{size.x,size.y},diameter);
            if(!exposure.visible||!optical.line_visible((segment.start+segment.end)*.5))continue;
            ProjectileRenderPoint point;point.at={float(exposure.center.x),float(exposure.center.y)};
            point.direction={float(exposure.direction.x),float(exposure.direction.y)};
            point.length_scale=float(exposure.length_px/6.);point.width_scale=float(diameter/6.);
            point.color=Color(float(segment.rgb[0]),float(segment.rgb[1]),float(segment.rgb[2]),fade*fade);
            projectile_points.push_back(point);increment(segment.tracer?"hotCiwsTracers":"gunRoundTraces");
            increment("presentedRoundSegments");
            if(afterglow)increment("afterglowSegments");
            if(inspect_optics&&segment.optical_age>oldest_sample){
                oldest_sample=segment.optical_age;view->effect_counts["coolestRoundRGB"]=segment.rgb;
            }
        }
        submit_projectile_points(view,projectile_points,point_batch_cursor,true);projectile_points.clear();
        view->effect_counts["sampledRoundSegments"]=shutter.sampled;
        view->effect_counts["culledRoundSegments"]=shutter.culled;
        view->effect_counts["roundSegmentBudgetDropped"]=shutter.dropped;
        for(const auto& missile:sim->projectiles){
            const auto status=missile.find("status");
            if(status!=missile.end()&&(*status=="spent"||*status=="expired"))continue;
            auto state=missile.find("state");if(state==missile.end())state=missile.find("s");
            if(state==missile.end()||!state->is_object())continue;
            const auto& s=*state;
            const Vec2d world{number(s,"x"),number(s,"y")};
            const Vector2 at=project(world.x,world.y);
            const auto velocity=Vec2d{number(s,"vx")-observed.vx,observed.vy-number(s,"vy")}*(1000*scale);
            if(missile.contains("kkvSizeId")){
                if(!optical.line_visible(world))continue;
                flush_points();draw_kkv_projectile(*this,view,missile,at,scale);continue;
            }
            ProjectileRenderPoint point;point.at=at;
            if(ballistic_round(missile)){
                const double diameter=std::clamp(2*number(missile,"radiusM",.01)*scale,2.,8.);
                const bool tracer=chemical_optical_tracer(missile);
                if(shutter.captured_tick()&&shutter.sampled){
                    // Real physical substeps above include rounds born and
                    // consumed between displayed frames. Keep cold solids.
                    if(!Rect2(Vector2(),size).grow(4).has_point(at)||gun_optical_emission(missile,number(missile,"age")).visible)continue;
                }
                // Ignore wholly off-screen rounds before evaluating thermal emission.
                const auto exposure=flight_round_exposure({at.x,at.y},velocity,{size.x,size.y},round_free_flight_age(missile,s),diameter);
                if(!exposure.visible||!optical.line_visible(world))continue;
                const auto heat=gun_optical_emission(missile,number(missile,"age"));
                if(!heat.visible){
                    if(!Rect2(Vector2(),size).grow(float(diameter*.5)).has_point(at))continue;
                    point.color=Color(0,0,0,1);point.length_scale=point.width_scale=float(diameter/6.);
                    increment(tracer?"coldCiwsProjectiles":"coldGunProjectiles");
                }else{
                    point.at={float(exposure.center.x),float(exposure.center.y)};
                    point.direction={float(exposure.direction.x),float(exposure.direction.y)};
                    point.length_scale=float(exposure.length_px/6);point.width_scale=float(diameter/6);
                    const float intensity=float(std::clamp(heat.intensity,0.,1.));
                    point.color=Color(float(heat.rgb[0])*intensity,float(heat.rgb[1])*intensity,float(heat.rgb[2])*intensity,1);
                    increment(tracer?"hotCiwsTracers":"gunRoundTraces");
                }
            }else{
                if(!Rect2(Vector2(),size).grow(4).has_point(at)||!optical.line_visible(world))continue;
                if(flag(missile,"chemicalFragment")){
                    const auto heat=thermal_emission(number(missile,"temperatureK",285),.75);
                    point.color=heat.visible?Color(float(heat.rgb[0]*heat.intensity),float(heat.rgb[1]*heat.intensity),float(heat.rgb[2]*heat.intensity),1):Color(.14,.16,.17,1);
                    point.length_scale=point.width_scale=float(std::clamp(number(missile,"radiusM")*scale,.65,4.)/3.);
                    increment("chemicalFragmentPoints");
                }else if(text(missile,"kind")=="fragment-piece"){
                    flush_points();const double speed=velocity.length();
                    if(speed>1e-9){const double trail=std::clamp(speed*.006,2.,16.);view->draw_line(at-Vector2(float(velocity.x/speed*trail),float(velocity.y/speed*trail)),at,Color(1,.69,.35,.6),1,true);}
                    view->draw_circle(at,1.5,Color(1,.83,.56));continue;
                }
            }
            projectile_points.push_back(point);
        }
        flush_points();
        timed(6,projectile_started);
        auto begin=stamp();draw_laser_effects(view,sim->beams,origin,scale,base,sim->time,&optical);timed(3,begin);
        begin=stamp();draw_burst_effects(view,sim->events,origin,scale,base,sim->time,&optical);timed(4,begin);
        if(exteriors.empty()){begin=stamp();draw_damage_debris(view,sim->debris,origin,scale,base,sim->time,&optical);timed(5,begin);}
        if(view->context=="flight"&&!bool(get_meta("cinematic_clear_screen",false))){
            const RID overlay=ensure_tactical_overlay(view);
            auto* rs=RenderingServer::get_singleton();
            if(overlay.is_valid()&&rs){
                struct KkvOverlayItem{
                    Vector2 at;
                    Vector2 rel_vel_px;
                    double dist_km=0;
                    double heading=0;
                    double length_px=0;
                    double age_s=999.;
                    float alpha_scale=1.f;
                    bool friendly=false,enemy=false,incoming=false,ai=false,has_heading=false,burning=false,ejecting=false;
                    std::string key,name;
                };
                std::vector<KkvOverlayItem> onscreen,offscreen_all;
                const Rect2 screen_rect(Vector2(),size);
                const Rect2 screen_grow=screen_rect.grow(10.f);
                const Json empty=Json::object();
                const auto& player_radar=player->runtime.contains("radar")?player->runtime.at("radar"):empty;
                const bool has_radar_obs=player_radar.contains("observerPositionKm")&&player_radar["observerPositionKm"].is_object();
                const Vec2d radar_obs_delta=has_radar_obs?Vec2d{player->state.x-number(player_radar["observerPositionKm"],"x"),player->state.y-number(player_radar["observerPositionKm"],"y")}:Vec2d{};
                const auto& sensor_tracks=player->runtime.contains("sensorTracks")?player->runtime.at("sensorTracks"):empty;
                std::set<std::string> seen_keys;
                auto resolve_length_px=[&](const Json* missile_ptr){
                    double length_m=1.93;
                    if(missile_ptr){
                        const auto size_id=text(*missile_ptr,"kkvSizeId");
                        if(!size_id.empty()&&catalog&&catalog->weapons.count("kkv")){
                            for(const auto& spec:catalog->weapons.at("kkv"))if(text(spec,"id")==size_id){length_m=number(spec,"width",1.93);break;}
                        }
                    }
                    return length_m*scale;
                };
                for(const auto& contact:optical.contacts()){
                    if(text(contact,"kind")!="missile")continue;
                    const auto ckey=text(contact,"key");
                    seen_keys.insert(ckey);
                    const auto st=contact.value("state",Json::object());
                    const bool friendly=flag(contact,"friendly");
                    const bool enemy=!friendly&&(text(contact,"faction")=="enemy"||flag(contact,"enemy"));
                    const bool incoming=enemy&&flag(contact,"incoming");
                    // Eliminate 10 Hz orbital sawtooth lag on non-friendly radar contacts by
                    // anchoring relative offset to the radar sweep's own observerPositionKm
                    // plus fitted relative-velocity coast (strictly radar-measured, zero target truth).
                    Vec2d world{number(st,"x"),number(st,"y")};
                    Vec2d rel_vel_km{};
                    if(!friendly){
                        world=world+radar_obs_delta;
                        if(sensor_tracks.is_object()&&sensor_tracks.contains(ckey)){
                            const auto& tr=sensor_tracks.at(ckey);
                            if(tr.contains("fit")&&tr["fit"].is_object()){
                                const auto& fit=tr["fit"];
                                const double dt_coast=std::clamp(sim->time-number(st,"t",sim->time),0.,0.25);
                                rel_vel_km={number(fit,"vx")-observed.vx,number(fit,"vy")-observed.vy};
                                world=world+rel_vel_km*dt_coast;
                            }
                        }
                    }
                    const auto* missile_ptr=find_kkv(*sim,text(contact,"id"));
                    KkvOverlayItem item;
                    item.key=ckey;
                    item.friendly=friendly;
                    item.enemy=enemy;
                    item.incoming=incoming;
                    item.name=text(contact,"name");
                    item.length_px=resolve_length_px(missile_ptr);
                    if(missile_ptr){
                        item.ai=kkv_ai_enabled(*missile_ptr);
                        item.age_s=number(*missile_ptr,"age",999.);
                        item.burning=flag(*missile_ptr,"burning");
                        item.ejecting=text(*missile_ptr,"status")=="ejecting";
                        const auto mst=missile_ptr->value("state",missile_ptr->value("s",Json::object()));
                        const Vec2d live_world{number(mst,"x"),number(mst,"y")};
                        const Vector2 live_at=project(live_world.x,live_world.y);
                        const bool optically_onscreen=screen_grow.has_point(live_at)&&optical.line_visible(live_world);
                        if(friendly||optically_onscreen){
                            // Lock on-screen known KKVs to their optical pixel position so
                            // launch wake, flight trail and bracket match the body 1:1.
                            world=live_world;
                            item.heading=number(mst,"theta");
                            item.has_heading=true;
                            rel_vel_km={number(mst,"vx")-observed.vx,number(mst,"vy")-observed.vy};
                        }
                    }
                    item.dist_km=(world-Vec2d{observed.x,observed.y}).length();
                    item.at=project(world.x,world.y);
                    item.rel_vel_px=Vector2(float(rel_vel_km.x*1000.*scale),float(-rel_vel_km.y*1000.*scale));
                    if(screen_grow.has_point(item.at)){
                        onscreen.push_back(std::move(item));
                    }else if(incoming||item.dist_km<=2500.){
                        offscreen_all.push_back(std::move(item));
                    }
                }
                // Short 1.8 s radar-sweep persistence from radar-measured sensorTracks so
                // rotating/slewing ships never cause incoming KKV markers to flash off/on.
                if(radar_observations_available(*player)&&sensor_tracks.is_object()){
                    for(const auto& entry:sensor_tracks.items()){
                        if(seen_keys.count(entry.key()))continue;
                        const auto& tr=entry.value();
                        if(!tr.is_object()||text(tr,"kind")!="missile")continue;
                        const double track_age=sim->time-number(tr,"lastSeenS",-1e9);
                        if(track_age<0.||track_age>1.8)continue;
                        if(!tr.contains("lastRelKm")||!tr["lastRelKm"].is_object())continue;
                        const auto& last_rel=tr["lastRelKm"];
                        Vec2d rel_km{number(last_rel,"x"),number(last_rel,"y")};
                        if(tr.contains("fit")&&tr["fit"].is_object()){
                            const auto& fit=tr["fit"];
                            rel_km=rel_km+Vec2d{number(fit,"vx")-observed.vx,number(fit,"vy")-observed.vy}*std::clamp(track_age,0.,1.8);
                        }
                        const Vec2d world=Vec2d{observed.x,observed.y}+rel_km;
                        KkvOverlayItem item;
                        item.key=entry.key();
                        item.friendly=false;
                        item.enemy=flag(tr,"enemy");
                        item.incoming=item.enemy&&flag(tr,"incoming");
                        const std::string display_num=std::to_string(int(number(tr,"displayId")));
                        item.name=item.incoming?("来袭 KKV "+display_num):item.enemy?("敌方 KKV "+display_num):("中立 KKV "+display_num);
                        item.dist_km=rel_km.length();
                        item.at=project(world.x,world.y);
                        item.length_px=1.93*scale;
                        item.alpha_scale=float(std::clamp(1.-track_age/2.4,0.45,1.0));
                        if(!screen_grow.has_point(item.at)&&(item.incoming||item.dist_km<=2500.)){
                            offscreen_all.push_back(std::move(item));
                        }
                    }
                }
                auto item_color=[](const KkvOverlayItem& item){
                    Color c;
                    if(item.friendly)c=item.ai?Color(.30f,.90f,.52f,.80f):Color(.92f,.95f,.98f,.80f);
                    else if(item.enemy)c=Color(1.f,.32f,.24f,.84f);
                    else c=Color(.74f,.74f,.74f,.75f);
                    c.a*=item.alpha_scale;
                    return c;
                };
                auto format_dist=[&](double dist_km){
                    return dist_km<1.?unit_value(dist_km*1000.,"m",0):unit_value(dist_km,"km",1);
                };
                auto by_onscreen_order=[](const KkvOverlayItem& a,const KkvOverlayItem& b){
                    if(a.incoming!=b.incoming)return a.incoming>b.incoming;
                    if(std::abs(a.dist_km-b.dist_km)>0.02)return a.dist_km<b.dist_km;
                    return a.key<b.key;
                };
                std::sort(onscreen.begin(),onscreen.end(),by_onscreen_order);
                std::vector<Vector2> placed_labels;
                auto draw_overlay_label=[&](Vector2 pos,const String& label_text,Color color){
                    if(!ui_font.is_valid())return;
                    const Vector2 text_size=ui_font->get_string_size(label_text,HORIZONTAL_ALIGNMENT_LEFT,-1,10);
                    pos.x=std::clamp(pos.x,8.f,std::max(8.f,size.x-text_size.x-8.f));
                    pos.y=std::clamp(pos.y,22.f,std::max(22.f,size.y-10.f));
                    for(int tries=0;tries<6;++tries){
                        bool clash=false;
                        for(const auto& prev:placed_labels)if(std::abs(prev.x-pos.x)<115.f&&std::abs(prev.y-pos.y)<13.f){clash=true;break;}
                        if(!clash)break;
                        pos.y+=(pos.y<size.y*.5f)?14.f:-14.f;
                        pos.y=std::clamp(pos.y,22.f,std::max(22.f,size.y-10.f));
                    }
                    placed_labels.push_back(pos);
                    ui_font->draw_string(overlay,pos+Vector2(1.f,1.f),label_text,HORIZONTAL_ALIGNMENT_LEFT,-1,10,Color(0.f,0.f,0.f,.65f*color.a));
                    ui_font->draw_string(overlay,pos,label_text,HORIZONTAL_ALIGNMENT_LEFT,-1,10,color);
                };
                // Compact KKV tactical markers:
                // - Unselected: tiny directional arrow only when zoomed out (body < 8 px),
                //   no direct text labels.
                // - Selected (clicked/targeted): square selection box + name/distance label
                //   even when zoomed in.
                const std::string active_target_key=controlled_kkv(this)?text(*controlled_kkv(this),"targetId"):sim->target_id;
                const std::string menu_contact_key=std::string(String(get_meta("flight_contact_key",String())).utf8().get_data());
                auto is_item_selected=[&](const std::string& k){
                    return (!selected_kkv_key.empty()&&canonical_target_key(selected_kkv_key)==k)||
                           (!active_target_key.empty()&&canonical_target_key(active_target_key)==k)||
                           (!menu_contact_key.empty()&&canonical_target_key(menu_contact_key)==k);
                };
                int onscreen_shown=0;
                for(const auto& item:onscreen){
                    const bool item_selected=is_item_selected(item.key);
                    if(!item_selected&&item.length_px>=8.)continue;
                    ++onscreen_shown;
                    const Color color=item_color(item);
                    if(item.length_px<8.){
                        Vector2 h(0.f,-1.f);
                        if(item.has_heading)h=Vector2(float(std::cos(item.heading)),float(-std::sin(item.heading)));
                        else if(item.rel_vel_px.length_squared()>1e-4f)h=item.rel_vel_px.normalized();
                        const Vector2 s(-h.y,h.x);
                        PackedVector2Array arrow;
                        arrow.push_back(item.at+h*4.2f);
                        arrow.push_back(item.at-h*3.0f+s*2.4f);
                        arrow.push_back(item.at-h*1.3f);
                        arrow.push_back(item.at-h*3.0f-s*2.4f);
                        arrow.push_back(arrow[0]);
                        overlay_polyline(overlay,arrow,color,1.25f);
                    }
                    if(item_selected){
                        const float box_half=float(std::clamp(item.length_px*.65+6.,9.,28.));
                        const Color box_color=item.friendly?Color(.45f,1.f,.62f,.95f):Color(1.f,.82f,.32f,.95f);
                        overlay_box(overlay,item.at,box_half,box_color,1.4f);
                        draw_overlay_label(item.at+Vector2(box_half+5.f,-6.f),str(item.name)+String::utf8(" · ")+format_dist(item.dist_km),box_color);
                    }
                }
                // Off-screen directional indicators: compact small arrows only (no text unless selected).
                offscreen_all.erase(std::remove_if(offscreen_all.begin(),offscreen_all.end(),[&](const KkvOverlayItem& it){return !is_item_selected(it.key)&&it.length_px>=8.;}),offscreen_all.end());
                const float safe_left=54.f;
                const float safe_right=size.x>1150.f?size.x-332.f:size.x-54.f;
                const float safe_top_open=64.f;
                const float safe_bottom=size.y>650.f?size.y-212.f:size.y-64.f;
                const float half_w=std::max(40.f,(safe_right-safe_left)*.5f);
                const float half_h=std::max(40.f,(safe_bottom-safe_top_open)*.5f);
                const Vector2 box_center(safe_left+half_w,safe_top_open+half_h);
                struct EdgeCluster{
                    int group=0; // 0=incoming enemy, 1=other enemy/neutral, 2=friendly
                    double angle_rad=0;
                    double min_dist_km=1e9;
                    int count=0;
                    bool has_selected=false;
                    KkvOverlayItem lead;
                    int edge_side=0; // 0=left, 1=right, 2=top, 3=bottom
                    Vector2 edge_pos;
                    Vector2 dir;
                };
                std::vector<EdgeCluster> clusters;
                auto item_group=[](const KkvOverlayItem& it){return it.friendly?2:(it.incoming?0:1);};
                std::sort(offscreen_all.begin(),offscreen_all.end(),[&](const KkvOverlayItem& a,const KkvOverlayItem& b){
                    const int ga=item_group(a),gb=item_group(b);
                    if(ga!=gb)return ga<gb;
                    const double aa=std::atan2(double(a.at.y-box_center.y),double(a.at.x-box_center.x));
                    const double ab=std::atan2(double(b.at.y-box_center.y),double(b.at.x-box_center.x));
                    if(std::abs(aa-ab)>1e-3)return aa<ab;
                    return a.key<b.key;
                });
                constexpr double cluster_rad=12.*PI/180.;
                for(const auto& item:offscreen_all){
                    const Vector2 delta=item.at-box_center;
                    if(delta.length_squared()<1e-4f)continue;
                    const double ang=std::atan2(double(delta.y),double(delta.x));
                    const int grp=item_group(item);
                    const bool sel=is_item_selected(item.key);
                    EdgeCluster* target_cluster=nullptr;
                    for(auto& c:clusters){
                        if(c.group==grp&&std::abs(wrap_angle(ang-c.angle_rad))<=cluster_rad){target_cluster=&c;break;}
                    }
                    if(!target_cluster){
                        EdgeCluster nc;nc.group=grp;nc.angle_rad=ang;nc.min_dist_km=item.dist_km;nc.count=1;nc.has_selected=sel;nc.lead=item;
                        clusters.push_back(std::move(nc));
                    }else{
                        ++target_cluster->count;
                        if(sel){target_cluster->has_selected=true;target_cluster->lead=item;target_cluster->min_dist_km=item.dist_km;}
                        else if(!target_cluster->has_selected&&item.dist_km<target_cluster->min_dist_km){target_cluster->min_dist_km=item.dist_km;target_cluster->lead=item;}
                        target_cluster->angle_rad=wrap_angle(target_cluster->angle_rad+wrap_angle(ang-target_cluster->angle_rad)/double(target_cluster->count));
                    }
                }
                for(auto& c:clusters){
                    const Vector2 dir(float(std::cos(c.angle_rad)),float(std::sin(c.angle_rad)));
                    const float tx=std::abs(dir.x)>1e-4f?half_w/std::abs(dir.x):1e9f;
                    const float ty=std::abs(dir.y)>1e-4f?half_h/std::abs(dir.y):1e9f;
                    c.dir=dir;
                    if(tx<ty){
                        c.edge_side=dir.x>0?1:0;
                        c.edge_pos=box_center+dir*tx;
                    }else{
                        c.edge_side=dir.y>0?3:2;
                        c.edge_pos=box_center+dir*ty;
                    }
                    if(size.y>650.f&&c.edge_pos.x<440.f&&c.edge_pos.y<168.f){
                        if(c.edge_side==2)c.edge_pos.y=168.f;
                        else c.edge_pos.y=std::max(c.edge_pos.y,168.f);
                    }
                }
                std::sort(clusters.begin(),clusters.end(),[](const EdgeCluster& a,const EdgeCluster& b){
                    if(a.has_selected!=b.has_selected)return a.has_selected>b.has_selected;
                    if(a.edge_side!=b.edge_side)return a.edge_side<b.edge_side;
                    const float ca=(a.edge_side<=1)?a.edge_pos.y:a.edge_pos.x;
                    const float cb=(b.edge_side<=1)?b.edge_pos.y:b.edge_pos.x;
                    if(std::abs(ca-cb)>1.f)return ca<cb;
                    return a.group<b.group;
                });
                int shown_hostile=0,shown_friendly=0;
                for(const auto& c:clusters){
                    if(!c.has_selected){
                        if(c.group==2){if(shown_friendly>=6)continue;++shown_friendly;}
                        else{if(shown_hostile>=6)continue;++shown_hostile;}
                    }else{
                        if(c.group==2)++shown_friendly;else ++shown_hostile;
                    }
                    const Vector2 edge=c.edge_pos,dir=c.dir,side(-dir.y,dir.x);
                    const Color color=item_color(c.lead);
                    PackedVector2Array arrow;
                    arrow.push_back(edge+dir*5.0f);
                    arrow.push_back(edge-dir*3.2f+side*2.8f);
                    arrow.push_back(edge-dir*1.4f);
                    arrow.push_back(edge-dir*3.2f-side*2.8f);
                    arrow.push_back(arrow[0]);
                    overlay_polyline(overlay,arrow,color,1.3f);
                    if(c.has_selected){
                        const Color box_color=c.lead.friendly?Color(.45f,1.f,.62f,.95f):Color(1.f,.82f,.32f,.95f);
                        overlay_box(overlay,edge,8.5f,box_color,1.35f);
                        const String label_text=str(c.lead.name)+String::utf8(" · ")+format_dist(c.min_dist_km);
                        Vector2 label_pos=edge;
                        if(ui_font.is_valid()){
                            const Vector2 text_size=ui_font->get_string_size(label_text,HORIZONTAL_ALIGNMENT_LEFT,-1,10);
                            if(c.edge_side==0){label_pos={edge.x+12.f,edge.y+3.f};}
                            else if(c.edge_side==1){label_pos={edge.x-text_size.x-12.f,edge.y+3.f};}
                            else if(c.edge_side==2){label_pos={edge.x-text_size.x*.5f,edge.y+19.f};}
                            else{label_pos={edge.x-text_size.x*.5f,edge.y-12.f};}
                        }
                        draw_overlay_label(label_pos,label_text,box_color);
                    }
                }
                view->effect_counts["tacticalKkvOnscreen"]=onscreen_shown;
                view->effect_counts["tacticalKkvOffscreenHostile"]=shown_hostile;
                view->effect_counts["tacticalKkvOffscreenFriendly"]=shown_friendly;
            }
        }
        shutter.presented();
        size_t index=0;for(auto name:{"drawHullMs","drawExhaustMs","drawPartEffectsMs","drawLaserEffectsMs","drawBurstEffectsMs","drawDebrisMs","drawProjectileMs"})view->effect_counts[name]=draw_stages[index++];
        observe_live_optics_fixture(*this,*view);
        set_meta("effects_stats",str(view->effect_counts.dump()));
    }

}

void MoonFlightApp::canvas_input(MoonFlightCanvas* view,String context,const Ref<InputEvent>& event){
    if(context=="assembly_armor_profile")return;
    if(context.begins_with("demand:"))return;
    if(context=="radar_scope"||context=="infrared_scope"){sensor_scope_input(view,context,event);return;}
    if(context.begins_with("designer")){designer_input(view,context,event);return;}
    if(context.begins_with("laboratory")){laboratory_input(view,context,event);return;}
    if(context=="flight"&&handle_flight_pan_input(*this,event)){view->accept_event();return;}
    if(context=="flight"){Ref<InputEventMouseMotion> motion=event;Ref<InputEventMouseButton> click=event;if(map_view){if(motion.is_valid()){celestial_pointer=motion->get_position();celestial_pointer_valid=true;}else if(click.is_valid()){celestial_pointer=click->get_position();celestial_pointer_valid=true;}}if(click.is_valid()&&click->is_pressed()&&click->get_button_index()==MOUSE_BUTTON_LEFT)close_contact_menu();}
    if(context=="flight"&&map_view&&canvas_navigation_input(view,event))return;
    // The ship canvas has no pointer hover layer. Drags are handled above,
    // and all clicks and wheel events still repaint immediately.
    if(context=="flight"&&!map_view&&!pan_drag&&Ref<InputEventMouseMotion>(event).is_valid())return;
    view->queue_redraw();
    try{
        if(context=="assembly"&&decal_canvas_input(this,view,event))return;
        if(context=="assembly"&&assembly_workspace_input(this,view,event))return;
        Ref<InputEventMouseButton> button=event;Ref<InputEventMouseMotion> motion=event;
        if(button.is_valid()){
            auto position=button->get_position();last_mouse={position.x,position.y};
            if(button->is_pressed()&&(button->get_button_index()==MOUSE_BUTTON_WHEEL_UP||button->get_button_index()==MOUSE_BUTTON_WHEEL_DOWN)){
                double zoom=button->get_button_index()==MOUSE_BUTTON_WHEEL_UP?1.15:1/1.15;
                if(context=="flight"){
                    if(map_view){
                        const auto map_origin_before=map_reference();
                        const auto old_projection=celestial_map::Projection{map_origin_before+camera,view->get_size().x,view->get_size().y,span_km};
                        const auto pointer_world=old_projection.unproject({double(position.x),double(position.y)});
                        span_km=std::clamp(span_km/zoom,celestial_map_min_span(),celestial_map_limit());
                        const auto new_origin=map_reference();
                        const auto new_projection=celestial_map::Projection{new_origin+camera,view->get_size().x,view->get_size().y,span_km};
                        // Preserve the world point under the cursor. This is
                        // the SFS/KSP-style behaviour needed to inspect a
                        // sibling planet without it sliding off-screen.
                        camera=(new_projection.center+pointer_world-new_projection.unproject({double(position.x),double(position.y)}))-new_origin;
                        sync_scene();
                    }else{
                        const Vec2d offset={double(position.x)-.5*view->get_size().x,double(position.y)-.5*view->get_size().y};
                        const double factor=button->get_factor()>0?button->get_factor():1.;
                        zoom_observer=sim->controlled_kkv_id.empty()?sim->player_id:sim->controlled_kkv_id;
                        flight_zoom_motion.request(ship_scale,camera,offset,zoom>1?factor:-factor);
                    }
                    set_meta("flight_zoom_input_events",int64_t(get_meta("flight_zoom_input_events",int64_t(0)))+1);
                }
                else if(context=="assembly")zoom_blueprint_camera(design_scale,design_pan,position,view->get_size(),zoom);
                else {auto center=view->get_size()*.5;double old=design_scale;design_scale=std::clamp(design_scale*zoom,2.,250.);design_pan={position.x-center.x-(position.x-center.x-design_pan.x)*design_scale/old,position.y-center.y-(position.y-center.y-design_pan.y)*design_scale/old};}
                view->accept_event();return;
            }
            if(button->get_button_index()==MOUSE_BUTTON_MIDDLE){if(context=="flight"){if(button->is_pressed())begin_flight_pan(*this,view);else cancel_flight_pan(*this);}else pan_drag=button->is_pressed();view->accept_event();return;}
            if(button->get_button_index()==MOUSE_BUTTON_LEFT){
                dragging=button->is_pressed();
                if(!dragging)assembly_move_started=false;
                // Selecting a part updates the inspector, which defers a full page
                // rebuild. Releasing happens after the gesture, so no drag state can
                // survive into the rebuilt canvas and follow the pointer.
                if(!dragging&&context=="assembly"&&has_meta("assembly_selection_dirty")){remove_meta("assembly_selection_dirty");update_properties();}
                if(dragging&&context=="assembly"){
                    assembly_press_at=position;assembly_move_started=false;
                    auto center=view->get_size()*.5+v2(design_pan);Vec2d world={(position.x-center.x)/design_scale,-(position.y-center.y)/design_scale};std::string hit;
                    hit=ShipLayers(editor->blueprint["parts"]).pick([&](const Json& p){
                        return assembly_part_contains(*catalog,p,world);
                    });
                    if(!hit.empty())editor->select(hit,button->is_shift_pressed());else if(!button->is_shift_pressed())editor->selection=Json::array();set_meta("assembly_selection_dirty",true);
                }
                if(dragging&&context=="flight"&&map_view){
                    auto base=map_reference()+camera;double scale=std::min(view->get_size().x,view->get_size().y)/span_km;double best=18;std::string hit,name;
                    const auto* player_ship=sim->player();
                    const auto player_radar=player_ship?player_ship->runtime.value("radar",Json::object()):Json::object();
                    const bool has_radar_obs=player_radar.contains("observerPositionKm")&&player_radar["observerPositionKm"].is_object();
                    const Vec2d radar_obs_delta=(player_ship&&has_radar_obs)?Vec2d{player_ship->state.x-number(player_radar["observerPositionKm"],"x"),player_ship->state.y-number(player_radar["observerPositionKm"],"y")}:Vec2d{};
                    auto consider=[&](Vec2d at,std::string key,std::string caption){Vector2 point=view->get_size()*.5+Vector2(float((at.x-base.x)*scale),float(-(at.y-base.y)*scale));double distance=point.distance_to(position);if(distance<best){best=distance;hit=key;name=caption;}};
                    for(const auto& contact:known_contacts(*sim)){
                        const bool self_ship=sim->controlled_kkv_id.empty()&&text(contact,"id")==sim->player_id;
                        if(self_ship)continue;
                        auto state=contact.value("state",Json::object());
                        Vec2d pos_km{number(state,"x"),number(state,"y")};
                        if(!flag(contact,"friendly"))pos_km=pos_km+radar_obs_delta;
                        consider(pos_km,text(contact,"key"),text(contact,"name"));
                    }
                    if(!sim->controlled_kkv_id.empty()&&player_ship&&!player_ship->crashed){
                        consider({player_ship->state.x,player_ship->state.y},"ship:"+player_ship->id,player_ship->name);
                    }
                    if(!hit.empty()){
                        const bool is_kkv_hit=hit.rfind("missile:",0)==0;
                        if(is_kkv_hit)selected_kkv_key=hit;else selected_kkv_key.clear();
                        if(button->is_double_click()&&is_kkv_hit){
                            const auto id=hit.substr(8);
                            if(auto* m=find_kkv(*sim,id);m&&controllable_kkv(*sim,*m)&&select_flight_vehicle(*this,hit)){rebuild();dragging=false;if(canvas&&canvas->is_inside_tree()){canvas->grab_focus();canvas->accept_event();}return;}
                        }else if(button->is_double_click()&&!sim->controlled_kkv_id.empty()&&hit.rfind("ship:",0)==0){
                            const auto id=hit.substr(5);
                            if(auto* s=sim->ship(id);s&&s->faction=="friendly"&&!s->crashed&&sim->controllable(*s)&&select_flight_vehicle(*this,id)){rebuild();dragging=false;if(canvas&&canvas->is_inside_tree()){canvas->grab_focus();canvas->accept_event();}return;}
                        }
                        show_contact_menu(str(hit),view->get_global_position()+position,view);dragging=false;
                    }else{
                        selected_kkv_key.clear();
                        if(celestial_map_click(view,position,button->is_double_click()))dragging=false;
                    }
                }
                if(dragging&&context=="flight"&&!map_view){
                    const auto observed=controlled_vehicle_state(this);
                    const auto* player=sim->player();
                    const Vector2 origin=view->get_size()*.5f+hit_shake_offset;
                    const Vec2d base{observed.x+camera.x/1000.,observed.y+camera.y/1000.};
                    auto project=[&](double x,double y){return origin+Vector2(float((x-base.x)*1000.*ship_scale),float(-(y-base.y)*1000.*ship_scale));};
                    const auto player_radar=player?player->runtime.value("radar",Json::object()):Json::object();
                    const bool has_radar_obs=player_radar.contains("observerPositionKm")&&player_radar["observerPositionKm"].is_object();
                    const Vec2d radar_obs_delta=(player&&has_radar_obs)?Vec2d{player->state.x-number(player_radar["observerPositionKm"],"x"),player->state.y-number(player_radar["observerPositionKm"],"y")}:Vec2d{};
                    // 1) Hit-test known/visible KKVs (single click selects & shows box+label; double-click friendly KKV enters KKV main view).
                    double best_kkv_dist=18.;
                    std::string hit_kkv_key,hit_kkv_id;
                    bool hit_kkv_friendly=false;
                    for(const auto& contact:known_contacts(*sim)){
                        if(text(contact,"kind")!="missile")continue;
                        const auto ckey=text(contact,"key"),cid=text(contact,"id");
                        const bool friendly=flag(contact,"friendly");
                        Vec2d world;
                        if(const auto* m=find_kkv(*sim,cid)){
                            const auto mst=m->value("state",m->value("s",Json::object()));
                            world={number(mst,"x"),number(mst,"y")};
                        }else{
                            const auto st=contact.value("state",Json::object());
                            world=Vec2d{number(st,"x"),number(st,"y")}+(friendly?Vec2d{}:radar_obs_delta);
                        }
                        const Vector2 screen_pt=project(world.x,world.y);
                        const double d=screen_pt.distance_to(position);
                        if(d<best_kkv_dist){best_kkv_dist=d;hit_kkv_key=ckey;hit_kkv_id=cid;hit_kkv_friendly=friendly;}
                    }
                    if(!hit_kkv_key.empty()){
                        if(button->is_double_click()&&hit_kkv_friendly){
                            if(auto* m=find_kkv(*sim,hit_kkv_id);m&&controllable_kkv(*sim,*m)&&select_flight_vehicle(*this,"missile:"+hit_kkv_id)){
                                rebuild();dragging=false;if(canvas&&canvas->is_inside_tree()){canvas->grab_focus();canvas->accept_event();}return;
                            }
                        }
                        selected_kkv_key=hit_kkv_key;
                        if(sim->controlled_kkv_id.empty()&&!hit_kkv_friendly){sim->target_id=hit_kkv_key;}
                        if(sim->controlled_kkv_id.empty())flight_part_id.clear();
                        dragging=false;
                    }else if(!sim->controlled_kkv_id.empty()){
                        // 2) In KKV main view: double-click any friendly controllable ship to return to that ship.
                        if(button->is_double_click()){
                            for(const auto& ship:sim->ships){
                                if(ship.faction!="friendly"||ship.crashed||!sim->controllable(ship))continue;
                                const Vector2 sp=project(ship.state.x,ship.state.y);
                                const double rad_px=std::max(18.,number(ship.stats,"radius",10.)*ship_scale+8.);
                                if(sp.distance_to(position)<=rad_px){
                                    if(select_flight_vehicle(*this,ship.id)){rebuild();dragging=false;if(canvas&&canvas->is_inside_tree()){canvas->grab_focus();canvas->accept_event();}return;}
                                }
                            }
                        }
                        selected_kkv_key.clear();dragging=false;
                    }else if(player){
                        selected_kkv_key.clear();
                        auto cm=player->stats.value("com",Json::object());
                        Vec2d local=rotate({(position.x-origin.x)/ship_scale+camera.x,-(position.y-origin.y)/ship_scale+camera.y},-player->state.theta)+Vec2d{number(cm,"x"),number(cm,"y")};
                        auto hit=ShipLayers(player->parts).pick([&](const Json& p){
                            return !flag(p,"destroyed")&&flag(p,"attached",true)&&part_view_contains(*catalog,p,local);
                        });
                        select_flight_part(str(hit));dragging=false;
                    }
                }
                view->grab_focus();view->accept_event();
            }
        }
        if(motion.is_valid()){
            auto rel=motion->get_relative();
            if(pan_drag){if(context=="flight"){double scale=map_view?std::min(view->get_size().x,view->get_size().y)/span_km:ship_scale;camera.x-=rel.x/scale;camera.y+=rel.y/scale;}else{design_pan.x+=rel.x;design_pan.y+=rel.y;}}
            else if(dragging&&context=="assembly"&&!editor->selection.empty()){
                // A plain click selects; the part only follows the pointer after the
                // drag threshold, so clicking never nudges the layout.
                if(!assembly_move_started){
                    if((motion->get_position()-assembly_press_at).length()<5.f){view->queue_redraw();return;}
                    assembly_move_started=true;
                }
                editor->move_selected(rel.x/design_scale,-rel.y/design_scale);update_properties();
            }
        }
    }catch(const std::exception& e){show_message(str(e.what()));}
}
void MoonFlightApp::_input(const Ref<InputEvent>& event){
    Ref<InputEventKey> debug_key=event;
    if(debug_key.is_valid()){
        auto code=debug_key->get_physical_keycode();if(code==KEY_NONE)code=debug_key->get_keycode();
        if(code==KEY_F3){if(debug_key->is_pressed()&&!debug_key->is_echo()&&!startup_loading)set_debug_overlay(*this,!debug_overlay_visible(*this));get_viewport()->set_input_as_handled();return;}
    }
    if(startup_loading){
        if(bool(get_meta("opening_active",false))){
            Ref<InputEventMouseButton> click=event;
            const bool left=click.is_valid()&&click->is_pressed()&&click->get_button_index()==MOUSE_BUTTON_LEFT;
            if(left||(debug_key.is_valid()&&debug_key->is_pressed()&&!debug_key->is_echo()&&
                (debug_key->get_keycode()==KEY_ESCAPE||debug_key->get_keycode()==KEY_SPACE)))
                set_meta("opening_skip",true);
        }
        get_viewport()->set_input_as_handled();return;
    }
    if(handle_decal_adjustment(this,event)){get_viewport()->set_input_as_handled();return;}
    if(handle_flight_pan_input(*this,event)){get_viewport()->set_input_as_handled();return;}
    // Explicit GUI fixtures own their injected pointer stream. Native focus
    // notifications remain real; ordinary gameplay never enters this branch.
    if(designer_interaction_suppresses_pointer(this,event.ptr())){get_viewport()->set_input_as_handled();return;}
    if(armor_material_picker_open(this)){Ref<InputEventKey> key=event;if(key.is_valid()&&key->is_pressed()&&(key->get_keycode()==KEY_ESCAPE||key->get_physical_keycode()==KEY_ESCAPE)){close_armor_material_picker(this);get_viewport()->set_input_as_handled();}return;}
    if(page!="assembly"||assembly_palette_type.is_empty())return;
    Ref<InputEventMouseMotion> motion=event;Ref<InputEventMouseButton> button=event;Ref<InputEventKey> key=event;
    if(motion.is_valid()){assembly_palette_pointer=motion->get_global_position();if(assembly_palette_type=="armor-frame"&&canvas)canvas->queue_redraw();}
    if(button.is_valid()&&button->get_button_index()==MOUSE_BUTTON_LEFT&&!button->is_pressed()){assembly_palette_pointer=button->get_global_position();auto type=assembly_palette_type;assembly_palette_input(event,type);get_viewport()->set_input_as_handled();}
    if(key.is_valid()&&key->is_pressed()&&!key->is_echo()&&
       (key->get_physical_keycode()==KEY_ESCAPE||key->get_keycode()==KEY_ESCAPE)){
        // Drop the pending type before the tile receives its button-up.
        assembly_palette_type=String();
        get_viewport()->set_input_as_handled();
    }
    if(canvas)canvas->queue_redraw();if(has_meta("assembly_drag_canvas"))if(auto* c=Object::cast_to<Control>(get_meta("assembly_drag_canvas").get_validated_object()))c->queue_redraw();
}
void MoonFlightApp::toggle_clear_screen(){
    const bool clear=!bool(get_meta("cinematic_clear_screen",false));set_meta("cinematic_clear_screen",clear);
    if(clear&&screen)for(int i=0;i<screen->get_child_count();++i)if(auto* child=Object::cast_to<Control>(screen->get_child(i)))if(child!=canvas)child->hide();
    if(!clear)rebuild();else if(canvas)canvas->queue_redraw();
}
void MoonFlightApp::_unhandled_input(const Ref<InputEvent>& event){
    if(startup_loading)return;
    if(armor_material_picker_open(this))return;
    if(!sim||!catalog)return;Ref<InputEventKey> key=event;if(key.is_null())return;auto code=key->get_physical_keycode();if(code==KEY_NONE)code=key->get_keycode();bool pressed=key->is_pressed();bool first=pressed&&!key->is_echo();bool ctrl=key->is_ctrl_pressed()||key->is_meta_pressed();
    if(page=="settings"&&first&&has_meta("settings_rebind_action")){
        const String rebind=get_meta("settings_rebind_action",String());
        if(!rebind.is_empty()){
            if(code==KEY_ESCAPE){
                remove_meta("settings_rebind_action");
                set_meta("settings_feedback",tr_text("已取消按键绑定。"));
                rebuild();get_viewport()->set_input_as_handled();return;
            }
            if(code!=KEY_NONE){
                auto draft=Json::parse(std::string(String(get_meta("settings_draft_json",String("{}"))).utf8().get_data()),nullptr,false);
                if(!draft.is_object())draft=Json::object();
                if(!draft.contains("keyBindings")||!draft["keyBindings"].is_object())draft["keyBindings"]=default_key_bindings_json();
                const std::string target_id(rebind.utf8().get_data());
                for(auto it=draft["keyBindings"].begin();it!=draft["keyBindings"].end();++it){
                    if(it.key()!=target_id&&it.value().is_number_integer()&&it.value().get<int64_t>()==int64_t(code)){
                        it.value()=int64_t(KEY_NONE);
                    }
                }
                draft["keyBindings"][target_id]=int64_t(code);
                set_meta("settings_draft_json",str(draft.dump()));
                remove_meta("settings_rebind_action");
                set_meta("settings_feedback",tr_text("按键已暂存，点击应用设置生效。"));
                rebuild();get_viewport()->set_input_as_handled();return;
            }
        }
    }
    if(first&&page=="flight"&&key_matches_binding(preferences,"clear_screen",code)){toggle_clear_screen();get_viewport()->set_input_as_handled();return;}
    // Text fields receive normal editing keys; global save/escape still work.
    auto* focus=get_viewport()->gui_get_focus_owner();bool typing=focus&&(Object::cast_to<TextEdit>(focus)||focus->is_class("LineEdit"));
    if(page=="designer"&&!typing&&canvas){designer_input(canvas,canvas->context,event);return;}
    if(first&&code==KEY_ESCAPE&&!typing&&decal_shortcut(this,"decal_cancel")){get_viewport()->set_input_as_handled();return;}
    if(first&&code==KEY_ESCAPE&&bool(get_meta("frame_node_drag",false))){set_meta("frame_node_drag",false);editor->end_edit(true);if(canvas)canvas->queue_redraw();call_deferred("rebuild");get_viewport()->set_input_as_handled();return;}
    if(first&&code==KEY_ESCAPE&&page=="assembly"&&editor&&editor->placement_dragging()){
        editor->end_placement_drag(true);
        dragging=pan_drag=assembly_move_started=false;
        remove_meta("assembly_selection_dirty");
        update_properties();
        if(canvas)canvas->queue_redraw();
        get_viewport()->set_input_as_handled();
        return;
    }
    if(first&&code==KEY_ESCAPE&& !String(get_meta("flight_contact_key",String())).is_empty()){close_contact_menu();get_viewport()->set_input_as_handled();return;}
    if(first&&code==KEY_ESCAPE&&page=="flight"&&map_view&&!typing&&canvas&&canvas_navigation_input(canvas,event)){get_viewport()->set_input_as_handled();return;}
    if(first&&code==KEY_ESCAPE){return_to_previous_page();get_viewport()->set_input_as_handled();return;}
    if(first&&key_matches_binding(preferences,"quicksave",code)){action("quicksave");return;}
    if(first&&key_matches_binding(preferences,"quickload",code)){action("quickload");return;}
    if(!pressed&&page=="flight"){flight_keys.erase(int64_t(code));update_flight_keys();}
    if(typing)return;
    if(first&&!ctrl&&(page=="assembly"||page=="flight")&&(code==KEY_EQUAL||code==KEY_PLUS||code==KEY_KP_ADD||code==KEY_MINUS||code==KEY_KP_SUBTRACT)){
        const bool inward=code==KEY_EQUAL||code==KEY_PLUS||code==KEY_KP_ADD;
        if(page=="flight")action(inward?"flight_zoom_in":"flight_zoom_out");
        else if(canvas){zoom_blueprint_camera(design_scale,design_pan,canvas->get_size()*.5,canvas->get_size(),inward?1.25:1/1.25);canvas->queue_redraw();}
        get_viewport()->set_input_as_handled();return;
    }
    if(page=="assembly"){
        if(!first)return;
        const bool editor_command=ctrl?(code==KEY_Z||code==KEY_Y||code==KEY_D||code==KEY_A||code==KEY_S):(code==KEY_DELETE||code==KEY_BACKSPACE||code==KEY_Q||code==KEY_E||code==KEY_F||code==KEY_LEFT||code==KEY_RIGHT||code==KEY_UP||code==KEY_DOWN);
        if(editor_command&&bool(get_meta("decal_mode",false))){
            if(!ctrl&&(code==KEY_Q||code==KEY_E)){
                action(code==KEY_Q?"assembly_rotate_left":"assembly_rotate_right");
                get_viewport()->set_input_as_handled();return;
            }
            if((ctrl&&(code==KEY_D||code==KEY_A))||(!ctrl&&(code==KEY_LEFT||code==KEY_RIGHT||code==KEY_UP||code==KEY_DOWN))){
                get_viewport()->set_input_as_handled();return;
            }
        }
        // Commit the pointer preview before a keyboard edit changes its source.
        if(editor_command&&bool(get_meta("frame_node_drag",false))){set_meta("frame_node_drag",false);editor->end_edit();}
        // Further pointer motion must not restore an older pose or selection.
        if(editor_command&&editor->placement_dragging()){editor->end_placement_drag(false);dragging=pan_drag=assembly_move_started=false;}
        if(ctrl){if(code==KEY_Z)action(key->is_shift_pressed()?"redo":"undo");else if(code==KEY_Y)action("redo");else if(code==KEY_D)action("duplicate");else if(code==KEY_A){editor->select_all();update_properties();}else if(code==KEY_S)action("save_blueprint");}
        else if(code==KEY_DELETE||code==KEY_BACKSPACE)action("delete");else if(code==KEY_Q)editor->rotate_selected(PI/2);else if(code==KEY_E)editor->rotate_selected(-PI/2);else if(code==KEY_F)fit_assembly_view();else if(code==KEY_LEFT)editor->move_selected(key->is_shift_pressed()?-2.5:-.25,0);else if(code==KEY_RIGHT)editor->move_selected(key->is_shift_pressed()?2.5:.25,0);else if(code==KEY_UP)editor->move_selected(0,key->is_shift_pressed()?2.5:.25);else if(code==KEY_DOWN)editor->move_selected(0,key->is_shift_pressed()?-2.5:-.25);update_properties();return;
    }
    if(page=="designer"&&first&&ctrl){if(code==KEY_Z)action(key->is_shift_pressed()?"dev_redo":"dev_undo");if(code==KEY_Y)action("dev_redo");if(code==KEY_S)action("dev_save");return;}
    if(page!="flight")return;
    if(map_view&&canvas&&canvas_navigation_input(canvas,event)){get_viewport()->set_input_as_handled();return;}
    if(first){
        if(key_matches_binding(preferences,"pause",code)){action("pause");return;}
        if(key_matches_binding(preferences,"toggle_map",code)){action("toggle_map");return;}
        if(key_matches_binding(preferences,"weapons",code)){action("weapons");return;}
        if(key_matches_binding(preferences,"warp_up",code)||key_matches_binding(preferences,"warp_down",code)){const bool faster=key_matches_binding(preferences,"warp_up",code);const int current=time_warp_index(sim->warp);if(current>=0)option_changed(std::clamp(current+(faster?1:-1),0,int(TIME_WARP_VALUES.size())-1),"warp");return;}
        if(key_matches_binding(preferences,"cycle_ship",code)){action("flight_cycle_ship");return;}
    }
    if(ctrl&&!key_matches_binding(preferences,"throttle_down",code)&&code!=KEY_CTRL)return;
    if(kkv_control_key(*this,int64_t(code),pressed,first)){get_viewport()->set_input_as_handled();return;}
    const bool is_turn=key_matches_binding(preferences,"turn_left",code)||key_matches_binding(preferences,"turn_right",code);
    const bool control=is_turn||key_matches_binding(preferences,"burn",code)||key_matches_binding(preferences,"brake",code)||key_matches_binding(preferences,"rcs_forward",code)||key_matches_binding(preferences,"rcs_backward",code)||key_matches_binding(preferences,"rcs_left",code)||key_matches_binding(preferences,"rcs_right",code)||key_matches_binding(preferences,"throttle_up",code)||key_matches_binding(preferences,"throttle_down",code);
    const bool proxy=proxy_pilot_available();
    const bool toggle=key_matches_binding(preferences,"engine_toggle",code);
    const bool zero=key_matches_binding(preferences,"throttle_zero",code);
    const bool full=key_matches_binding(preferences,"throttle_full",code);
    if(proxy&&pressed&&(control||toggle||zero||full)){
        if(code==KEY_SHIFT&&map_view&&bool(get_meta("navigation_dragging",false)))return;
        if(sim->paused||!sim->controllable(*sim->player()))return;
        if(!translation_mode&&!is_turn&&
            (key_matches_binding(preferences,"rcs_forward",code)||key_matches_binding(preferences,"rcs_backward",code)||
             key_matches_binding(preferences,"rcs_left",code)||key_matches_binding(preferences,"rcs_right",code)))return;
        interrupt_proxy_coast();
        if(sim->player_controls_locked())return;
        if(first){
            flight_keys.insert(int64_t(code));
            update_flight_keys();
            if(zero||full)sim->throttle=pilot_throttle=zero?0.:1.;
        }
        get_viewport()->set_input_as_handled();
        return;
    }
    if(proxy)return; // Releases were handled before the typing and modifier guards.
    if(sim->paused||!sim->player()||!sim->controllable(*sim->player())||sim->player_controls_locked())return;
    if(first){
        if(key_matches_binding(preferences,"engine_toggle",code)){action("engine");return;}
        if(key_matches_binding(preferences,"throttle_zero",code)){navigation_manual_takeover(*sim);sim->engine_latched=false;sim->throttle=0;flight_keys.erase(int64_t(bound_key(preferences,"burn")));flight_keys.erase(KEY_W);flight_keys.erase(KEY_UP);update_flight_keys();return;}
        if(key_matches_binding(preferences,"throttle_full",code)){navigation_manual_takeover(*sim);sim->throttle=1;return;}
    }
    if(!control)return;if(pressed){flight_keys.insert(int64_t(code));if(first)navigation_manual_takeover(*sim);if(is_turn)sim->mode="manual";}else flight_keys.erase(int64_t(code));update_flight_keys();get_viewport()->set_input_as_handled();
}
void MoonFlightApp::update_flight_keys(){
    if(sim&&sim->player_controls_locked()){flight_keys.clear();sim->clear_player_controls();refresh_attitude_controls();return;}
    if(sim&&!sim->controlled_kkv_id.empty()){update_kkv_controls(*this);refresh_attitude_controls();return;}
    auto down_binding=[&](const char* action_id){for(const auto k:flight_keys)if(key_matches_binding(preferences,action_id,Key(k)))return true;return false;};
    sim->input_turn=(down_binding("turn_left")?1.:0.)-(down_binding("turn_right")?1.:0.);
    sim->input_axial=translation_mode?(down_binding("rcs_forward")?1.:0.)-(down_binding("rcs_backward")?1.:0.):0;
    sim->input_lateral=translation_mode?(down_binding("rcs_left")?1.:0.)-(down_binding("rcs_right")?1.:0.):0;
    if(proxy_pilot_available()){
        auto& runtime=sim->player()->runtime;
        const bool trim=pilot_slider_held||down_binding("throttle_up")||down_binding("throttle_down")||
            down_binding("throttle_zero")||down_binding("throttle_full");
        // Dragging an idle throttle sets a preset. It must never start a burn.
        if(!trim)pilot_trim_powered=false;
        else if(!pilot_trim_powered&&!sim->engine_latched&&number(runtime,"lastNetThrustN")>0.&&number(runtime,"lastAppliedThrottle")>0.){
            pilot_trim_powered=true;
            if(!pilot_slider_held)pilot_throttle=std::clamp(number(runtime,"lastAppliedThrottle",number(runtime,"commandThrottle",pilot_throttle)),0.,1.);
        }
        sim->engine_latched=pilot_button_burn||down_binding("burn")||down_binding("engine_toggle")||pilot_trim_powered;
        runtime["brake"]=down_binding("brake");
        if(trim||sim->pilot_override())sim->throttle=pilot_throttle;
        refresh_attitude_controls();
        return;
    }
    bool burn=down_binding("burn");if(burn){if(!sim->engine_latched)set_meta("keyboard_started_engine",true);sim->engine_latched=true;}else if(has_meta("keyboard_started_engine")&&bool(get_meta("keyboard_started_engine"))){sim->engine_latched=false;set_meta("keyboard_started_engine",false);}
    if(auto* ship=sim->player()){bool brake=down_binding("brake");if(brake&&!flag(ship->runtime,"brake")&&sim->mode!="manual"){sim->mode="hold";ship->hold_angle=ship->state.theta;}ship->runtime["brake"]=brake;}
    refresh_attitude_controls();
}
}
