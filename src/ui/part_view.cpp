#include "part_view.hpp"
#include "readonly_visual_definitions.hpp"
#include "core/catalog.hpp"
#include "core/armor_frame.hpp"
#include "core/ciws_geometry.hpp"
#include "core/laser_geometry.hpp"
#include "core/radar_geometry.hpp"
#include "core/infrared_geometry.hpp"
#include "core/collision.hpp"
#include "core/editing.hpp"
#include "core/simulation.hpp"
#include "core/orbit.hpp"
#include "frame_visual_geometry.hpp"
#include <algorithm>
#include <stdexcept>

using namespace moonflight;
namespace godot {
std::vector<PartViewSector> part_view_sectors(const Catalog& catalog,const Json& part){
    const auto& d=catalog.definition(part);std::vector<PartViewSector> out;
    auto add=[&](double lo,double hi,const std::string& kind,Vec2d origin=Vec2d{}){if(!std::isfinite(lo)||!std::isfinite(hi))return;lo=std::clamp(lo,-720.,720.);hi=std::clamp(hi,lo,lo+360.);if(hi-lo>1e-6)out.push_back({lo*PI/180,hi*PI/180,kind,origin});};
    if(d.contains("laserId")||d.contains("gunId")){
        const bool laser=d.contains("laserId");Json spec=d;auto key=laser?"lasers":"guns";if(catalog.weapons.contains(key))for(const auto& item:catalog.weapons[key])if(text(item,"id")==text(d,laser?"laserId":"gunId")){spec=item;break;}
        add(number(spec,"gimbalMinDeg",number(d,"gimbalMinDeg",-180)),number(spec,"gimbalMaxDeg",number(d,"gimbalMaxDeg",180)),"rotation",is_ciws_definition(d)?ciws_pivot(d):is_laser_definition(d)?laser_pivot(d):Vec2d{});
    }else if(is_infrared_optical_definition(d)){const auto limits=infrared_aim_limits(d);add(limits[0]*180/PI,limits[1]*180/PI,"rotation",infrared_pivot(d));}
    else if(d.contains("infraredId")||d.contains("gimbalMinDeg")&&d.contains("gimbalMaxDeg"))add(number(d,"gimbalMinDeg",-90),number(d,"gimbalMaxDeg",90),"rotation");
    if(number(d,"searchRangeKm")>0||number(d,"trackingRangeKm")>0){
        if(is_radar_definition(d)){
            // A player steering window can restrict a physical face. It cannot
            // rotate the face or fill the blind interval between two arrays.
            const double span=std::clamp(number(part,"radarDetectionAngleDeg",360),1.,360.),heading=number(part,"radarHeadingDeg");
            const bool clip=(part.contains("radarDetectionAngleDeg")||part.contains("radarHeadingDeg"))&&span<360.-1e-8;
            for(const auto& face:radar_geometry(d).faces){
                const double lo=face.min_angle*180/PI,hi=face.max_angle*180/PI;
                if(!clip){add(lo,hi,"search",face.origin);continue;}
                for(int turn=-2;turn<=2;++turn){const double a=std::max(lo,heading-span/2+360*turn),b=std::min(hi,heading+span/2+360*turn);if(b>a)add(a,b,"search",face.origin);}
            }
        }else{double span=std::clamp(number(part,"radarDetectionAngleDeg",number(d,"detectionAngleDeg",360)),1.,360.),heading=number(part,"radarHeadingDeg",number(d,"detectionHeadingDeg"));add(heading-span/2,heading+span/2,"search");}
    }
    return out;
}
bool part_view_selected(const MoonFlightApp& app,const MoonFlightCanvas* view,const Json& part){
    if(!view)return false;
    if(view->context=="assembly")return app.editor&&std::find(app.editor->selection.begin(),app.editor->selection.end(),part.value("id",Json()))!=app.editor->selection.end();
    if(view->context=="flight"&&app.sim&&app.sim->player())return view->lighting_parts==&app.sim->player()->parts&&!app.flight_part_id.empty()&&text(part,"id")==app.flight_part_id;
    return false;
}
bool part_view_cutaway(const MoonFlightApp& app,const MoonFlightCanvas* view,const Json& part){
    if(view&&view->context=="assembly"&&bool(app.get_meta("assembly_external_view",false)))return false;
    if(view&&view->context=="flight"&&is_armor_frame(part)&&app.sim&&app.sim->player()&&view->lighting_parts==&app.sim->player()->parts&&!app.flight_part_id.empty()){
        for(const auto& internal:*view->lighting_parts)if(text(internal,"id")==app.flight_part_id){
            auto local=rotate(Vec2d{number(internal,"x")-number(part,"x"),number(internal,"y")-number(part,"y")},-number(part,"angle"));if(flag(part,"mirrored"))local.y=-local.y;auto profile=armor_frame_profile(part);
            for(size_t i=1;i<profile.size();++i)if(local.x>=profile[i-1].x&&local.x<=profile[i].x){double u=(local.x-profile[i-1].x)/(profile[i].x-profile[i-1].x),r=profile[i-1].y+(profile[i].y-profile[i-1].y)*u;if(std::abs(local.y)<=r+.03)return true;}
        }
    }
    return view&&(view->context=="assembly"||view->context=="blueprint_preview"||part_view_selected(app,view,part)||(view->context=="laboratory_scene"&&bool(app.get_meta("lab_cutaway",false))));
}
bool part_view_crew_marker(const MoonFlightApp& app,const MoonFlightCanvas* view,const Json& part){
    if(!view||!app.catalog||part.contains("cppFragmentClip"))return false;
    const auto& definition=view->context=="assembly"?readonly_visual_definition(*app.catalog,part):app.catalog->definition(part);if(text(definition,"category")!="crew")return false;
    if(view->context=="assembly")return !bool(app.get_meta("assembly_external_view",false));
    return view->context=="blueprint_preview"||view->context=="assembly_thumbnail"||view->context=="assembly_part_preview"||view->context=="assembly_drag";
}
bool part_view_indicator_visible(const MoonFlightApp& app,const MoonFlightCanvas* view,const Json& part,Vec2d point){
    if(!view||view->context!="flight"||!view->lighting_parts)return true;
    if(flag(part,"mirrored"))point.y=-point.y;point=rotate(point,number(part,"angle"))+Vec2d{number(part,"x"),number(part,"y")};
    for(const auto& frame:*view->lighting_parts){if(!is_armor_frame(frame)||text(frame,"id")==text(part,"id")||part_view_cutaway(app,view,frame))continue;
        auto local=rotate(point-Vec2d{number(frame,"x"),number(frame,"y")},-number(frame,"angle"));if(flag(frame,"mirrored"))local.y=-local.y;
        if(frame_visual_cover_contains(frame,local))return false;
    }return true;
}
bool part_view_contains(const Catalog& catalog,const Json& part,Vec2d point){
    for(const auto& ring:part_surface_geometry(catalog,part)){if(ring.size()<3)continue;bool inside=false;for(size_t i=0,j=ring.size()-1;i<ring.size();j=i++){
        auto a=ring[j],b=ring[i],edge=b-a,relative=point-a;double length=edge.dot(edge),fraction=length>0?std::clamp(relative.dot(edge)/length,0.,1.):0;
        if((relative-edge*fraction).length()<1e-7)return true;
        if((a.y>point.y)!=(b.y>point.y)&&point.x<(b.x-a.x)*(point.y-a.y)/(b.y-a.y)+a.x)inside=!inside;
    }if(inside)return true;}return false;
}
void draw_blueprint_sectors(MoonFlightApp& app,MoonFlightCanvas* view,const Json& parts,Vector2 center,double scale,double angle){
    if(view->context!="assembly"&&view->context!="flight")return;
    for(const auto& part:parts){if(!part_view_selected(app,view,part)||flag(part,"destroyed"))continue;const auto& d=app.catalog->definition(part);
        for(const auto& sector:part_view_sectors(*app.catalog,part)){
            Vec2d pivot=sector.origin;if(flag(part,"mirrored"))pivot.y=-pivot.y;pivot=rotate(pivot,number(part,"angle"));auto at=rotate(Vec2d{number(part,"x"),number(part,"y")}+pivot,angle);Vector2 origin=center+Vector2(float(at.x*scale),float(-at.y*scale));
            const double radius=std::clamp(std::max(number(d,"width"),number(d,"height"))*scale*.85,65.,180.),span=sector.maximum-sector.minimum;const int steps=std::clamp(int(std::ceil(span*24/PI)),4,64);Color line=sector.kind=="search"?Color(.37,.75,1,.85):Color(1,.72,.32,.85),fill=line;fill.a=.075;PackedVector2Array arc;
            auto point=[&](double a){Vec2d q{std::cos(a)*radius,std::sin(a)*radius*(flag(part,"mirrored")?-1:1)};q=rotate(q,number(part,"angle")+angle);return origin+Vector2(float(q.x),float(-q.y));};
            for(int i=0;i<=steps;++i)arc.push_back(point(sector.minimum+span*i/steps));
            for(int i=1;i<arc.size();++i)view->draw_line(arc[i-1],arc[i],fill,1.0f,true);view->draw_polyline(arc,line,1.5,true);
            if(span<2*PI-1e-6){view->draw_line(origin,arc[0],line,1,true);view->draw_line(origin,arc[arc.size()-1],line,1,true);}auto label=(sector.kind=="search"?String::utf8("搜索 "):String::utf8("旋转 "))+String::num(sector.minimum*180/PI,0)+String::utf8("°～")+String::num(sector.maximum*180/PI,0)+String::utf8("°");auto label_at=point((sector.minimum+sector.maximum)*.5);view->draw_string(app.ui_font,label_at+Vector2(5,-7),label,HORIZONTAL_ALIGNMENT_LEFT,-1,12,line);view->effect_counts["selectedPartSectors"]=number(view->effect_counts,"selectedPartSectors")+1;
        }
    }
}
bool apply_part_view_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind=="collision-detail"||kind=="collision-detail-selected"||kind=="collision-detail-rotated"){
        Json parts=Json::array(),inventory=Json::array();const std::vector<std::string> types={"rcs-hydrazine-180mm","rcs-hall-xenon-200mm","rcs-cold-nitrogen-120mm","rcs-green-afm315e-220mm","rcs-mmh-nto-260mm","radar-search-large","laser-sphere-large","tank-small","crew-cabin","radar-phased-large","gun-railgun-sniper","antenna-comm-small","antenna-comm-large","solar-panel","ir-optical-small"};
        for(size_t i=0;i<types.size();++i){auto part=app.catalog->default_part(types[i],"p-detail-"+std::to_string(i),(int(i%4)-1.5)*3.5,(1-int(i/4))*3.2);if(types[i]=="tank-small")part["size"]={{"width",2.0},{"height",1.2}};part["fuelKg"]=0;if(kind=="collision-detail-rotated"){part["angle"]=(i%3-1.)*.45;part["mirrored"]=true;}auto geometry=part_collision_geometry(*app.catalog,part,false);int vertices=0;for(const auto& ring:geometry)vertices+=int(ring.size());inventory.push_back({{"type",types[i]},{"pieces",geometry.size()},{"vertices",vertices}});parts.push_back(part);}
        app.editor->set_blueprint({{"name","统一中等碰撞精度"},{"rootId","p-detail-0"},{"parts",parts}});app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=parts;ship->stats=app.catalog->mass_properties(parts);ship->state=circular_state("earth",400,0);ship->state.theta=0;app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=70;auto com=ship->stats["com"];app.camera={-number(com,"x")+.45,-number(com,"y")};app.flight_drawer=kind=="collision-detail-selected"?"parts":"";app.flight_part_id=kind=="collision-detail-selected"?"p-detail-0":"";app.preferences["showPartBoxes"]=true;app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory}}.dump().c_str()));app.rebuild();return true;
    }
    if(kind!="blueprint-cutaway"&&kind!="blueprint-sectors"&&kind!="blueprint-sectors-clear"&&kind!="flight-cutaway"&&kind!="flight-cutaway-armor"&&kind!="flight-cutaway-clear"&&kind!="flight-selected-laser"&&kind!="flight-selected-radar")return false;
    Json parts=Json::array();auto tank=app.catalog->default_part("tank-small","p-view-tank",-1.9,0);tank["tankFrame"]=true;tank["armor"]=Json::array({{{"id","a-view"},{"materialId","M-01"},{"thicknessMm",10},{"gapMm",0}}});parts.push_back(tank);
    auto bay=app.catalog->default_part("vls-basic","p-view-bay",1.6,.7);bay["cellCount"]=3;bay["ammo"]=2;bay["ammoSlots"]=Json::array({true,false,true});parts.push_back(bay);
    auto laser=app.catalog->default_part("laser-side","p-view-laser",1.7,-1.6);laser["mirrored"]=true;laser["angle"]=.35;parts.push_back(laser);
    for(const auto& item:app.catalog->parts.items())if(number(item.value(),"searchRangeKm")>0){auto radar=app.catalog->default_part(item.key(),"p-view-radar",-1.5,2);radar["radarDetectionAngleDeg"]=120;radar["radarHeadingDeg"]=25;parts.push_back(radar);break;}
    app.editor->set_blueprint({{"name","蓝图透视与角度范围"},{"rootId","p-view-tank"},{"parts",parts}});app.editor->selection=kind=="blueprint-sectors-clear"?Json::array():kind=="blueprint-sectors"?Json::array({"p-view-laser","p-view-radar"}):Json::array({"p-view-tank"});app.page="assembly";app.design_scale=90;app.design_pan={};app.set_meta("assembly_fit_pending",false);app.set_meta("assembly_budget_open",false);
    if(kind.rfind("flight-cutaway",0)==0){app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=parts;ship->stats=app.catalog->mass_properties(parts);ship->state=circular_state("earth",400,0);app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=100;app.camera={};app.flight_drawer=kind=="flight-cutaway-clear"?"":"parts";app.flight_part_id=kind=="flight-cutaway-clear"?"":kind=="flight-cutaway-armor"?"p-view-tank":"p-view-bay";}
    if(kind=="flight-selected-laser"||kind=="flight-selected-radar"){
        app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=parts;ship->stats=app.catalog->mass_properties(parts);ship->state=circular_state("earth",400,0);app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=65;app.camera={};app.flight_drawer="parts";app.flight_part_id=kind=="flight-selected-laser"?"p-view-laser":"p-view-radar";
    }
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"selectedPartId",app.flight_part_id}}.dump().c_str()));app.rebuild();return true;
}
Json part_view_self_test(MoonFlightApp* app){
    int count=0;auto check=[&](bool okay,const char* why){++count;if(!okay)throw std::runtime_error(std::string("Part view: ")+why);};auto laser=app->catalog->default_part("laser-side","p-sector");auto sector=part_view_sectors(*app->catalog,laser);check(sector.size()==1&&std::abs(sector[0].minimum+10*PI/180)<1e-9&&std::abs(sector[0].maximum-32*PI/180)<1e-9,"side laser reads actual asymmetric traverse");
    for(const auto& item:app->catalog->parts.items()){auto part=app->catalog->default_part(item.key(),"p-sector");const auto& d=app->catalog->definition(part);auto arcs=part_view_sectors(*app->catalog,part);if(d.contains("laserId")||d.contains("gunId")||d.contains("infraredId"))check(!arcs.empty(),"every rotating weapon and optical sensor exposes its traverse");if(number(d,"searchRangeKm")>0||number(d,"trackingRangeKm")>0){part["radarDetectionAngleDeg"]=120;part["radarHeadingDeg"]=25;auto radar=part_view_sectors(*app->catalog,part);check(!radar.empty(),"explicit scan window retains at least one real reference face");for(const auto& sector:radar){check(sector.kind=="search"&&sector.minimum*180/PI>=-35-1e-8&&sector.maximum*180/PI<=85+1e-8,"custom heading clips search view without exceeding its requested window");if(is_radar_definition(d)){bool physical=false;for(const auto& face:radar_geometry(d).faces)physical=physical||((sector.origin-face.origin).length()<1e-9&&sector.minimum>=face.min_angle-1e-8&&sector.maximum<=face.max_angle+1e-8);check(physical,"scan overlay retains the physical face origin and hard blind regions");}}}}
    for(const char* type:{"ir-optical-small","ir-optical-large"}){const auto part=app->catalog->default_part(type,"p-ir-sector");const auto& d=app->catalog->definition(part);const auto arcs=part_view_sectors(*app->catalog,part);check(arcs.size()==1&&std::abs(arcs[0].minimum-PI/2)<1e-9&&std::abs(arcs[0].maximum-188*PI/180)<1e-9,"reference optical traverse is the actual local 90..188 degree sector");check((arcs[0].origin-infrared_pivot(d)).length()<1e-9&&arcs[0].origin.y>0,"IR overlay originates at the real support-top trunnion rather than part centre");}
    auto* view=memnew(MoonFlightCanvas);view->app=app;view->context="assembly";auto selection=app->editor->selection;app->editor->selection=Json::array();check(!part_view_selected(*app,view,laser),"deselected blueprint parts hide angular overlays");check(part_view_cutaway(*app,view,laser),"blueprint cutaway remains available without selection");app->editor->selection=Json::array({"p-sector"});check(part_view_selected(*app,view,laser),"blueprint selection enables its own overlay");app->editor->selection=selection;
    auto cabin=app->catalog->default_part("crew-cabin","p-marker-cabin");auto saved_external=bool(app->get_meta("assembly_external_view",false));app->set_meta("assembly_external_view",false);check(part_view_crew_marker(*app,view,cabin),"blueprint keeps the cabin design marker");app->set_meta("assembly_external_view",true);check(!part_view_cutaway(*app,view,laser)&&!part_view_crew_marker(*app,view,cabin),"external blueprint view shows a solid exterior without design markers");app->set_meta("assembly_external_view",saved_external);
    auto previous_id=app->flight_part_id;view->context="flight";check(!part_view_crew_marker(*app,view,cabin),"flight hides the cabin centre marker independently of selection");view->lighting_parts=&app->sim->player()->parts;app->flight_part_id="p-sector";check(part_view_cutaway(*app,view,laser),"flight selected part opens cutaway");Json unrelated=app->sim->player()->parts;view->lighting_parts=&unrelated;check(!part_view_cutaway(*app,view,laser),"another ship with the same part id stays solid");view->lighting_parts=&app->sim->player()->parts;app->flight_part_id="";check(!part_view_cutaway(*app,view,laser),"clearing flight selection closes cutaway");app->flight_part_id=previous_id;memdelete(view);return {{"passed",true},{"assertions",count}};
}
}
