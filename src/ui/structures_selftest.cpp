#include "blueprint_frame_ui_selftest.hpp"
#include "structures_selftest.hpp"
#include "ship_layers.hpp"
#include "part_view.hpp"
#include "surface_snap_fixtures.hpp"
#include "godot/app.hpp"
#include "core/armor_frame.hpp"
#include "core/assembly_placement.hpp"
#include "core/collision.hpp"
#include "core/saddle_geometry.hpp"
#include "core/version.hpp"
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& s){return String::utf8(s.c_str());}
Json steel_layer_test(Catalog& catalog){
    auto tank=catalog.default_part("tank-sphere-small","tank");
    auto beam=catalog.default_part("structural-giant-pinch","frame");
    auto armor=catalog.default_part("armor-frame","armor");
    int checks=0;
    auto require=[&](bool ok){++checks;if(!ok)throw std::runtime_error("Steel foreground or picking mismatch");};
    for(bool reverse:{false,true}){
        auto parts=reverse?Json::array({tank,beam}):Json::array({beam,tank});
        const auto baseline=parts;
        const ShipLayers layers(parts);
        require(layers.front.back()==&parts[reverse?1:0]);
        for(Vec2d point:{Vec2d{0,0},Vec2d{0,2.}}){
            const auto expected=point.y==0?"frame":"tank";
            require(layers.pick([&](const Json& p){return assembly_part_contains(catalog,p,point);})==expected);
            require(layers.pick([&](const Json& p){return part_view_contains(catalog,p,point);})==expected);
        }
        require(parts==baseline);
    }
    auto parts=Json::array({beam,armor,tank,beam,tank});
    const ShipLayers layers(parts);
    require(layers.front==std::vector<const Json*>{&parts[2],&parts[4],&parts[1],&parts[0],&parts[3]});
    return {{"passed",true},{"assertions",checks}};
}
Json saddle_picking_selftest(Catalog& catalog){
    int checks=0,poses=0,samples=0,knee_samples=0;
    for(const auto* size:{"s","m","l"})for(bool mirrored:{false,true}){
        const auto type=std::string("structural-radial-")+size;
        auto require=[&](bool pass,const char* why){
            ++checks;
            if(!pass)throw std::runtime_error(type+(mirrored?" mirrored: ":": ")+why);
        };
        auto mount=catalog.default_part(type,"p-saddle");
        const double angle=mirrored?PI/2.:0.;
        mount["angle"]=angle;mount["mirrored"]=mirrored;
        const auto& definition=catalog.definition(mount);
        const double w=number(definition,"width"),h=number(definition,"height");
        const auto members=saddle_members(w,h);
        const auto axis=rotate({0.,mirrored?-1.:1.},angle);
        const auto along=rotate({1.,0.},angle);
        auto inspect=[&](const Json& part){
            const int half=int(number(part,"separationHalf"));
            const auto geometry=part_collision_geometry(catalog,part);
            const auto surfaces=part_surface_geometry(catalog,part);
            for(const auto* polygons:{&geometry,&surfaces}){
                double lo=1e9,hi=-1e9;
                for(const auto& polygon:*polygons)for(auto vertex:polygon){
                    const double y=vertex.dot(axis);
                    lo=std::min(lo,y);hi=std::max(hi,y);
                }
                require(std::abs(lo-(half>0?0.:-.5*h))<1e-8&&std::abs(hi-(half<0?0.:.5*h))<1e-8,
                        "saddle reaches the mating plane and keeps its original outer edge");
            }
            // Probe in the pre-release assembly coordinates. Actual halves
            // have offset origins, but their occupied space must remain fixed.
            auto sample=[&](Vec2d local,int side,bool solid){
                const auto point=along*local.x+axis*(side*local.y);
                const double r=h*.001;
                const CollisionRing probe={{point.x-r,point.y-r},{point.x+r,point.y-r},
                                           {point.x+r,point.y+r},{point.x-r,point.y+r}};
                SurfaceContact contact;
                const bool hit=std::any_of(geometry.begin(),geometry.end(),[&](const CollisionRing& ring){
                    return convex_surface_contact(ring,probe,contact);
                });
                require(hit==solid,"collision does not match the projected saddle member or opening");
                require(assembly_part_contains(catalog,part,point)==solid,"assembly picking differs from physical contact");
                ++samples;
            };
            for(int side:{-1,1}){
                const bool present=!half||side==half;
                sample({0.,h*.17},side,false);
                for(const auto& bar:members){
                    const auto mid=(bar.a+bar.b)*.5;
                    sample(mid,side,present);
                    if(bar.role!=SaddleRole::Knee||!present)continue;
                    const auto delta=bar.b-bar.a;
                    const auto normal=Vec2d{-delta.y,delta.x}/delta.length();
                    for(double sign:{-1.,1.}){
                        sample(mid+normal*(sign*.35*bar.gauge),side,true);
                        sample(mid+normal*(sign*.75*bar.gauge),side,false);
                    }
                    ++knee_samples;
                }
            }
        };
        const int before=knee_samples;
        inspect(mount);
        if(w>2.)require(knee_samples>before,"braced saddle has selectable knee stays");
        const auto arm=axis*(h*.5+.05);
        auto base=catalog.default_part("probe-1u","p-base",-arm.x,-arm.y);
        auto pod=catalog.default_part("probe-1u","p-pod",arm.x,arm.y);
        Simulation test(&catalog);
        test.reset({{"rootId","p-base"},{"parts",Json::array({base,mount,pod})}},false);
        require(test.ships.size()==1,"mount is seated on both test bodies");
        test.split_ship(test.player_id,"p-saddle");
        bool lower=false,upper=false;
        for(const auto& ship:test.ships)for(const auto& part:ship.parts)if(text(part,"typeId")==type){
            const auto half=number(part,"separationHalf");
            require(flag(part,"separationSpent")&&std::abs(half)==1.,"split has a valid signed half");
            lower|=half<0;upper|=half>0;
            inspect(part);
        }
        require(lower&&upper,"both detached halves were examined");
        ++poses;
    }
    return {{"passed",true},{"assertions",checks},{"poses",poses},{"samples",samples},{"kneeSamples",knee_samples}};
}
}
Json structures_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool yes,const std::string& why){++checks;if(!yes)throw std::runtime_error("Structures UI: "+why);};require(app&&app->catalog&&app->editor&&app->sim,"application models exist");
    auto original_editor=std::move(app->editor);const String original_page=app->page,original_message=app->message;const auto original_size=app->get_size();const auto original_pan=app->design_pan;const double original_scale=app->design_scale;const bool original_focus=app->window_focused,original_started=app->started,original_refitting=app->refitting;const auto original_keys=app->flight_keys;const double original_turn=app->sim->input_turn,original_axial=app->sim->input_axial,original_lateral=app->sim->input_lateral;Dictionary metadata;for(auto key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app->get_meta(key);
    auto restore=[&]{app->editor=std::move(original_editor);app->page=original_page;app->message=original_message;app->set_size(original_size);app->design_pan=original_pan;app->design_scale=original_scale;app->window_focused=original_focus;app->started=original_started;app->refitting=original_refitting;app->flight_keys=original_keys;app->sim->input_turn=original_turn;app->sim->input_axial=original_axial;app->sim->input_lateral=original_lateral;for(auto key:app->get_meta_list())app->remove_meta(key);for(auto key:metadata.keys())app->set_meta(key,metadata[key]);app->rebuild();};
    try{
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());Json resolutions=Json::array();
        for(auto size:{Vector2(960,540),Vector2(1280,720),Vector2(1920,1080)}){
            app->set_size(size);app->page="menu";app->rebuild();auto* version=Object::cast_to<Label>(app->screen->find_child("ApplicationVersion",true,false));require(version&&version->get_text()==u(APP_VERSION),"main-menu footer uses the generated running build version");auto box=version->get_rect();require(box.position.x>=0&&box.position.y>=0&&box.position.x+box.size.x<=size.x+.1&&box.position.y+box.size.y<=size.y+.1,"version footer stays inside the right-bottom window bounds");require(version->get_minimum_size().x<=version->get_size().x+.1,"the entire version label fits its allotted width");require(version->get_tooltip_text().contains(u(APP_VERSION)),"version tooltip reports the same complete version");resolutions.push_back({{"width",size.x},{"height",size.y}});
        }
        const auto workflow=run_blueprint_frame_ui_selftest(app);require(flag(workflow,"passed"),"new direct blueprint/frame workflow passes");checks+=int(number(workflow,"assertions"));
        const auto surface_snap=surface_snap_ui_self_test(app);require(flag(surface_snap,"passed"),"native armor follow and independent centreline workflow passes");checks+=int(number(surface_snap,"assertions"));
        const auto layers=steel_layer_test(*app->catalog);checks+=int(number(layers,"assertions"));
        const auto hardware=steel_mesh_self_test(*app->catalog);checks+=int(number(hardware,"assertions"));
        const auto saddle=saddle_picking_selftest(*app->catalog);checks+=int(number(saddle,"assertions"));
        auto tank=app->catalog->default_part("tank-small","p-clean-tank"),crew=app->catalog->default_part("crew-cabin","p-clean-crew",4,0),battery=app->catalog->default_part("battery-5kwh","p-clean-battery",0,3);
        tank["fuelKg"]=0.;tank["health"]=1.;tank["temperatureK"]=950.;tank["leakKgS"]=3.;crew["health"]=1.;crew["crewAlive"]=0;crew["pressureKPa"]=4.;battery["chargeWh"]=0.;
        app->editor->set_blueprint({{"name","Blueprint initial-state regression"},{"rootId","p-clean-tank"},{"parts",Json::array({tank,crew,battery})}});
        const auto live_parts=app->sim->player()->parts;app->started=true;app->refitting=true;require(app->menu_action("new_blueprint"),"start-menu blueprint entry routes to the real initialization action");require(app->page=="assembly"&&!app->refitting,"new construction does not enter the live-refit flow");
        for(const auto& part:app->editor->blueprint["parts"]){const auto& def=app->catalog->definition(part);require(number(part,"health",number(def,"hp"))==number(def,"hp"),"blueprint displays initial durability");if(number(def,"capacityKg")>0)require(number(part,"fuelKg")==number(def,"capacityKg"),"blueprint starts with a full fuel inventory");if(number(def,"capacityWh")>0)require(number(part,"chargeWh")==number(def,"capacityWh"),"blueprint starts with a full battery");require(!part.contains("leakKgS")&&!part.contains("crewAlive")&&!part.contains("frameDamage"),"blueprint does not retain runtime leakage, casualties or frame damage");}
        require(app->sim->player()->parts==live_parts,"entering a fresh design cannot refill or repair the running ship");
        restore();return {{"passed",true},{"assertions",checks},{"runningVersion",APP_VERSION},{"menuResolutions",resolutions},{"frameWorkflow",workflow},{"surfaceSnap",surface_snap},{"saddlePicking",saddle},{"steelMeshes",hardware},{"steelLayers",layers},{"scope","native menu layout, palette snapping, direct endpoint edits, armor following, centreline, toolbar state and saddle picking against collision before and after release"}};
    }catch(...){restore();throw;}
}
}
