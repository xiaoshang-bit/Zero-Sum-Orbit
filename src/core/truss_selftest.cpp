#include "truss_selftest.hpp"
#include "truss_geometry.hpp"
#include "armor_frame.hpp"
#include "collision.hpp"
#include "damage_effects.hpp"
#include "editing.hpp"
#include "debris.hpp"
#include "systems.hpp"
#include "tank_venting.hpp"
#include <stdexcept>
#include <limits>

namespace moonflight {
Json truss_self_test(Catalog& catalog) {
    int checks = 0;
    auto check = [&](bool pass, const char* why) {
        ++checks;
        if (!pass) throw std::runtime_error(std::string("Truss: ") + why);
    };
    auto tube = catalog.default_part("structural-tube-frame","p-truss-1");
    auto square = catalog.default_part("structural-square-truss","p-truss-2");
    auto girder = catalog.default_part("structural-steel-girder","p-steel");
    auto xl = catalog.default_part("structural-steel-girder-xl","p-steel-long");
    for (const auto& base : {tube,square,girder,xl}) {
        const bool tall = base == tube;
        const double width = tall || base==square ? 3. : 2., height = tall ? 5. : base==xl ? 9. : 3.;
        const double mass = tall ? 112. : base==square ? 86. : base==girder ? 125. : 375.;
        const double hp = tall ? 165. : base==square ? 150. : base==girder ? 200. : 450.;
        double last_price=0;
        for (const double scale : {.5,1.,2.}) {
            const auto type=text(base,"typeId")+(scale<1. ? "-s" : scale>1. ? "-l" : "");
            auto part=catalog.default_part(type,"p-"+type);
            const double w=width*scale,h=height*scale;
            const auto& def = catalog.definition(part);
            check(is_truss(part) && text(def,"category")=="structure","registered structure");
            check(number(def,"width")==w && number(def,"height")==h,"dimensions");
            check(number(def,"dryMassKg")==std::round(mass*scale*scale*100.)/100.,"scaled mass");
            check(number(def,"hp")==std::round(hp*scale),"scaled durability");
            check(!part.contains("fuelKg") && !flag(def,"armorAllowed"),"standalone open structure");
            auto beams = truss_beams(part,w,h);
            check(beams.size()==(tall ? 10u : base==xl ? 12u : 6u) && catalog.collision_polygons(part).size()==beams.size(),"beam count");
            check(part_surface_geometry(catalog,part,false).size()==beams.size(),"matching surfaces");
            for (const auto& beam : beams)
                check(assembly_part_contains(catalog,part,(beam.a+beam.b)*.5),"selectable member");
            Vec2d hole = tall ? Vec2d{} : Vec2d{0,.8*scale};
            check(!assembly_part_contains(catalog,part,hole),"select through clear opening");
            auto probe = catalog.default_part("probe-1u","p-truss-probe",hole.x,hole.y);
            check(catalog.separation(part,probe)>.15*scale,"clear space around isolated part");
            check(catalog.connections(Json::array({part,probe})).empty(),"no phantom weld");
            auto turned=part;
            turned["angle"]=PI/2; turned["x"]=4.; turned["mirrored"]=true;
            check(assembly_part_contains(catalog,turned,{4+h*.5-.03*scale,0}),"rotated end seat");
            check(!assembly_part_contains(catalog,turned,{4+hole.y,hole.x}),"rotated clear opening");
            auto stats=catalog.mass_properties(Json::array({part}));
            check(number(stats,"massKg")==number(def,"dryMassKg") && number(stats,"fuelKg")==0,"dry structure");
            check(number(stats,"inertiaKgM2")>number(stats,"massKg")*(w*w+h*h)/12.,"peripheral mass");
            const double price=number(catalog.cost_estimate(Json::array({part})),"totalUSD");
            check(price>last_price,"increasing price by size");
            last_price=price;
            Simulation sim(&catalog);
            Ship ship;
            ship.id="truss-test";
            ship.parts=Json::array({part});
            ship.parts[0]["destroyed"]=true;
            emit_destroyed_debris(sim,ship,stats);
            double shard_mass=0; size_t members=0;
            for(const auto& piece : sim.debris) if(flag(piece,"cppFragment")) {
                ++members;
                shard_mass+=number(piece,"fragmentMassKg");
                Vec2d origin{number(piece,"fragmentOriginX"),number(piece,"fragmentOriginY")};
                check(assembly_part_contains(catalog,part,origin),"fragment within member");
            }
            check(members==beams.size() && std::abs(shard_mass-number(def,"dryMassKg"))<1e-6,
                  "all beams accounted for");
        }
        auto small=catalog.default_part(text(base,"typeId")+"-s","p-small");
        auto large=catalog.default_part(text(base,"typeId")+"-l","p-large");
        const double reach=width+height*.25;
        small["x"]=reach+.10;
        small["y"]=.10;
        small["angle"]=PI/2;
        auto pose=assembly_placement(catalog,small,Json::array({small}),Json::array({large}),"p-large",.25,true,false);
        check(flag(pose,"surfaceSnapped") && std::abs(number(pose,"x")-reach)<1e-6 &&
              std::abs(number(pose,"y"))<1e-6 && std::abs(number(pose,"angle")-PI/2)<1e-6,
              "center rotated small end on large side");
        small.update(pose);
        check(std::abs(catalog.separation(large,small))<1e-6 &&
              catalog.connections(Json::array({large,small})).size()==1,"mixed-size structural joint");
    }
    for (const auto& offset : {Vec2d{3,0},Vec2d{-3,0},Vec2d{0,3},Vec2d{0,-3}}) {
        auto neighbor=catalog.default_part("structural-square-truss","p-neighbor",offset.x,offset.y);
        check(catalog.connections(Json::array({square,neighbor})).size()==1,"four-way assembly");
        neighbor["x"]=offset.x*1.2; neighbor["y"]=offset.y*1.2;
        check(catalog.connections(Json::array({square,neighbor})).empty(),"separate sockets");
    }
    for(bool turned : {false,true}) {
        auto moving=turned?tube:catalog.default_part("structural-square-truss","p-next");
        const double x=turned?4.10:.10, y=turned?.10:3.10;
        moving["x"]=x;moving["y"]=y;moving["angle"]=turned?PI/2:0.;
        auto snap=assembly_placement(catalog,moving,Json::array({moving}),Json::array({square}),"p-truss-2",.25,true,false);
        check(std::abs(number(snap,"x")-(turned?4.:0.))<1e-6 &&
              std::abs(number(snap,"y")-(turned?0.:3.))<1e-6,"center sockets on approach");
    }
    girder["y"]=6.;
    check(catalog.connections(Json::array({xl,girder})).size()==1,"end-to-end long and short");
    auto loose=girder;loose["x"]=.1;loose["y"]=6.1;
    auto snap=assembly_placement(catalog,loose,Json::array({loose}),Json::array({xl}),"p-steel-long",.25,true,false);
    check(flag(snap,"surfaceSnapped")&&std::abs(number(snap,"x"))<1e-6&&
          std::abs(number(snap,"y")-6.)<1e-6,"center steel modules");
    auto free=assembly_placement(catalog,loose,Json::array({loose}),Json::array({xl}),"p-steel-long",.25,false,false);
    check(!flag(free,"surfaceSnapped")&&std::abs(number(free,"x")-.1)<1e-6&&
          std::abs(number(free,"y")-6.1)<1e-6,"respect snap toggle");
    tube["x"]=4.;tube["angle"]=PI/2;
    auto tip=catalog.default_part("probe-1u","p-truss-tip",6.55,0);
    const auto parts=Json::array({square,tube,tip});
    check(catalog.components(parts).size()==1 && catalog.connections(parts).size()==2,"mixed attachment");
    auto assembly=Json{{"name","结构连接检查"},{"rootId","p-truss-tip"},{"parts",parts}};
    BlueprintEditor editor(&catalog);
    editor.set_blueprint(assembly);
    editor.select("p-truss-1"); editor.delete_selected();
    check(catalog.components(editor.blueprint.at("parts")).size()==2,"remove bridge");
    editor.undo();
    check(catalog.components(editor.blueprint.at("parts")).size()==1,"restore bridge");
    BlueprintEditor restored(&catalog);
    restored.import_blueprint_text(editor.export_blueprint_text());
    check(restored.blueprint.at("parts")==editor.blueprint.at("parts"),"round trip");
    const int ordinary_checks=checks;
    for(const auto& family : {std::string("pinch"),std::string("titan"),std::string("bronto")}){
        const auto engine=catalog.default_part(family=="pinch"?"engine-z-pinch":"engine-daedalus-"+family,"p-motor");
        const auto main=catalog.default_part("structural-giant-"+family,"p-girder");
        const auto taper=catalog.default_part("structural-adapter-"+family,"p-reducer");
        const auto small=catalog.default_part("structural-square-truss-l","p-end");
        const double face=number(catalog.definition(engine),"width")*.5;
        // Measure the mounting plate on the engine's actual contact polygons,
        // not the diameter of the engine or its surrounding tanks.
        double radius=0;
        for(const auto& poly:catalog.collision_polygons(engine))for(auto v:poly)
            if(std::abs(v.x-face)<1e-6)radius=std::max(radius,std::abs(v.y));
        check(radius>8,"fusion mount found");
        for(const auto& part:{main,taper}){
            const auto& d=catalog.definition(part);
            const double w=number(d,"width"),h=number(d,"height");
            const bool reduced=part==taper;
            check(std::abs(h-radius*2)<1e-8,"matched mounting plate");
            const auto members=truss_beams(part,w,h);
            auto count_role=[&](TrussRole role){
                return std::count_if(members.begin(),members.end(),[&](const auto& beam){return beam.role==role;});
            };
            const int bays=family=="pinch"?(reduced?2:3):family=="titan"?(reduced?3:4):(reduced?4:6);
            check(count_role(TrussRole::Socket)==2&&count_role(TrussRole::Crossbar)==bays-1,
                  "giant bulkheads and station count");
            check(count_role(TrussRole::Brace)>=2*bays&&count_role(TrussRole::Stay)>0,
                  "braced bays with cable stays");
            check((count_role(TrussRole::Stringer)>0)==(family!="pinch"),"secondary stringers on larger spans");
            const auto rings=catalog.collision_polygons(part);
            check(rings.size()==members.size(),"one collider per member");
            double right=0,left=0,max_x=0;
            for(const auto& poly:rings)for(const auto v:poly){
                if(std::abs(v.x+w*.5)<1e-6)left=std::max(left,std::abs(v.y));
                if(std::abs(v.x-w*.5)<1e-6)right=std::max(right,std::abs(v.y));
                max_x=std::max(max_x,std::abs(v.x));
            }
            check(std::abs(left-radius)<1e-6 && std::abs(right-(reduced?3.:radius))<1e-6 &&
                  max_x<=w*.5+1e-6,"flat flush seats");
            for(const auto& beam:members)
                check(assembly_part_contains(catalog,part,(beam.a+beam.b)*.5),"giant member selectable");
            check(!assembly_part_contains(catalog,part,{-.38*w,h*.185}),"clear truss opening");
            const auto mass=catalog.mass_properties(Json::array({part}));
            const double center=number(mass.at("com"),"x");
            check(reduced?center<-.01:std::abs(center)<1e-8,"center of mass follows taper");
            check(number(mass,"dryMassKg")==number(d,"dryMassKg")&&number(mass,"inertiaKgM2")>0,"dry mass and inertia");
            Simulation sim(&catalog);
            Ship ship;ship.id="giant";ship.parts=Json::array({part});
            ship.parts[0]["destroyed"]=true;
            emit_destroyed_debris(sim,ship,mass);
            size_t count=0;double recovered=0;
            for(const auto& piece:sim.debris)if(flag(piece,"cppFragment")){
                ++count;recovered+=number(piece,"fragmentMassKg");
            }
            check(members.size()==count&&std::abs(recovered-number(d,"dryMassKg"))<1e-6,"heavy fracture mass");
        }
        auto half=[&](const Json& p){return number(catalog.definition(p),"width")*.5;};
        for(int q=0;q<4;++q){
            const double angle=q*PI*.5;
            auto set_pose=[&](Json body,double station){
                const auto at=rotate({station,0.},angle)+Vec2d{.13,.14};
                body["angle"]=angle;body["x"]=at.x;body["y"]=at.y;
                return body;
            };
            auto fit=[&](const Json& fixed,Json moving,double offset){
                const double x=number(moving,"x"),y=number(moving,"y");
                moving["x"]=x+offset;moving["y"]=y+.75*offset;
                auto pose=assembly_placement(catalog,moving,Json::array({moving}),Json::array({fixed}),text(fixed,"id"),.25,true,true);
                check(flag(pose,"surfaceSnapped")&&std::abs(number(pose,"x")-x)<1e-6&&std::abs(number(pose,"y")-y)<1e-6,
                      "heavy centered attachment");
                moving.update(pose);
                check(catalog.connections(Json::array({fixed,moving})).size()==1,"heavy weld");
            };
            const auto motor=set_pose(engine,-face);
            const auto a=set_pose(main,half(main));
            const auto b=set_pose(taper,2*half(main)+half(taper));
            const auto c=set_pose(small,2*(half(main)+half(taper))+half(small));
            fit(motor,a,.4);fit(a,motor,.4);fit(motor,set_pose(taper,half(taper)),.4);
            fit(a,b,.4);fit(b,c,.1);
            {
                const std::string prefix="structural-decoupler-";
                const auto ring=catalog.default_part(prefix+family,"p-ring");
                const double length=half(ring)*2;
                const auto seat=set_pose(ring,half(ring));
                const auto straight=set_pose(main,length+half(main));
                const auto reducer=set_pose(taper,length+half(taper));
                check(std::abs(number(catalog.definition(ring),"height")-radius*2)<1e-8,"ring fits engine plate");
                fit(motor,seat,.35);fit(seat,motor,.35);
                fit(seat,straight,.35);fit(straight,seat,.35);
                fit(seat,reducer,.35);
                const auto chain=Json::array({motor,seat,straight});
                check(catalog.components(chain).size()==1&&catalog.connections(chain).size()==2,"stage has no bypass");
                const auto standard=catalog.default_part(std::string(prefix)+"l","p-small-ring");
                fit(b,set_pose(standard,2*(half(main)+half(taper))+half(standard)),.11);
                // Keep centre snapping, provide a detent for the next
                // collar, and allow spaced banks on the same physical plane.
                const auto module=radius<9.?catalog.default_part(prefix+"m","p-mid-ring"):standard;
                const double pitch=number(catalog.definition(module),"height");
                for(double side:{-1.,1.}){
                    const auto axis=rotate({side,0.},angle),across=rotate({0.,1.},angle);
                    auto fixed=Json::array({a});
                    const auto base=Vec2d{number(a,"x"),number(a,"y")}+axis*(half(main)+half(module));
                    int serial=0;
                    for(double offset:{0.,pitch,-1.3*pitch}){
                        auto moving=module;
                        moving["id"]="p-bank-"+std::to_string(++serial);
                        const auto target=base+across*offset;
                        const auto cursor=target+axis*(pitch*.052)+across*(offset<0.?0.:-.11);
                        moving["x"]=cursor.x;moving["y"]=cursor.y;moving["angle"]=angle;
                        auto pose=assembly_placement(catalog,moving,Json::array({moving}),fixed,text(a,"id"),.25,true,true);
                        check(flag(pose,"surfaceSnapped")&&std::abs(number(pose,"x")-target.x)<1e-6&&
                              std::abs(number(pose,"y")-target.y)<1e-6,"parallel collar placement on rotated wide face");
                        moving.update(pose);fixed.push_back(moving);
                    }
                    check(catalog.components(fixed).size()==1,"all wide-face mounts attach");
                }
            }
            const auto assembly=Json::array({motor,a,b,c});
            check(catalog.components(assembly).size()==1&&catalog.connections(assembly).size()==3,"one connected assembly");
            const auto aft=set_pose(main,-2*face-half(main)-.09);
            auto pose=assembly_placement(catalog,aft,Json::array({aft}),Json::array({motor}),"p-motor",.25,true,false);
            check(!flag(pose,"surfaceSnapped"),"no automatic nozzle attachment");
            if(q==0){
                const Json design={{"name","Heavy rig"},{"rootId","p-motor"},{"parts",assembly}};
                BlueprintEditor edit(&catalog);edit.set_blueprint(design);
                BlueprintEditor copy(&catalog);copy.import_blueprint_text(edit.export_blueprint_text());
                check(copy.blueprint.at("parts")==edit.blueprint.at("parts"),"giant blueprint round trip");
            }
        }
    }
    const int adapter_start=checks;
    struct Transition {std::string wide,narrow;double length,mass,hp;};
    const Transition adapters[]={{"bronto","titan",72.,72000.,4100.},
                                 {"bronto","pinch",84.,79000.,4350.},
                                 {"titan","pinch",24.,12300.,1560.},
                                 {"l","m",4.5,199.,300.},{"l","s",6.,235.,360.},{"m","s",2.25,49.,145.}};
    int variants=0,small_variants=0;
    for(const auto& spec:adapters){
        ++variants;
        const bool small=spec.wide.size()==1;
        if(small)++small_variants;
        auto main_id=[&](const std::string& family){
            if(!small)return "structural-giant-"+family;
            return std::string("structural-steel-girder-xl")+(family=="m"?"":"-"+family);
        };
        const auto type="structural-adapter-"+spec.wide+"-"+spec.narrow;
        const auto adapter=catalog.default_part(type,"p-transition");
        const auto left=catalog.default_part(main_id(spec.wide),"p-wide");
        const auto right=catalog.default_part(main_id(spec.narrow),"p-narrow");
        const char* face_axis=small?"width":"height";
        const double wide=number(catalog.definition(left),face_axis),narrow=number(catalog.definition(right),face_axis);
        const double w=spec.length;
        const auto& def=catalog.definition(adapter);
        check(truss_kind(adapter)==TrussKind::Adapter&&number(def,"width")==w&&
              std::abs(number(def,"height")-wide)<1e-8&&std::abs(truss_narrow_span(adapter)-narrow)<1e-8,
              "inter-family adapter size and socket family");
        const double dry=number(def,"dryMassKg");
        check(dry==spec.mass&&number(def,"hp")==spec.hp,"adapter mass and durability");
        const auto beams=truss_beams(adapter,w,wide);
        const auto rings=catalog.collision_polygons(adapter);
        check(!beams.empty()&&rings.size()==beams.size()&&part_surface_geometry(catalog,adapter,false).size()==beams.size(),
              "adapter collider and surface per member");
        // Measure both actual mating edges, independent of the advertised dimensions.
        for(double side:{-1.,1.}){
            double lo=wide,hi=-wide,overhang=0.;
            for(const auto& ring:rings)for(const auto v:ring){
                overhang=std::max(overhang,side*v.x-.5*w);
                if(std::abs(side*v.x-.5*w)<1e-7){lo=std::min(lo,v.y);hi=std::max(hi,v.y);}
            }
            const double radius=.5*(side<0.?wide:narrow);
            check(overhang<1e-7&&std::abs(lo+radius)<1e-7&&std::abs(hi-radius)<1e-7,"flush adapter socket edges");
        }
        // Search inside the broad part of the web. Bay spacing varies by model.
        bool clear=false;
        for(int i=1;i<=6&&!clear;++i)for(int j=1;j<=6&&!clear;++j){
            const Vec2d hole{(-.44+.05*i)*w,(.06+.045*j)*wide};
            if(assembly_part_contains(catalog,adapter,hole))continue;
            const auto probe=catalog.default_part("probe-1u","p-inner",hole.x,hole.y);
            clear=catalog.separation(adapter,probe)>(small?.025:.15)&&catalog.connections(Json::array({adapter,probe})).empty();
        }
        check(clear,"adapter web contains a physical opening without a weld");
        const auto stats=catalog.mass_properties(Json::array({adapter}));
        const auto material=truss_mass(adapter,w,wide,dry);
        const double cx=material.moment_x/dry, inertia=material.inertia-cx*cx*dry;
        check(cx<0.&&number(stats,"massKg")==dry&&inertia>0.&&
              std::abs(number(stats,"inertiaKgM2")-inertia)<1e-8*inertia,"adapter centroidal inertia");
        Simulation sim(&catalog);
        Ship ship;ship.id="adapter";ship.parts=Json::array({adapter});
        ship.parts[0]["destroyed"]=true;
        emit_destroyed_debris(sim,ship,stats);
        size_t count=0;double recovered=0.;
        for(const auto& piece:sim.debris)if(flag(piece,"cppFragment")){
            ++count;recovered+=number(piece,"fragmentMassKg");
            check(assembly_part_contains(catalog,adapter,{number(piece,"fragmentOriginX"),number(piece,"fragmentOriginY")}),
                  "adapter shard originates on a solid member");
        }
        check(count==beams.size()&&std::abs(recovered-dry)<1e-6,"adapter fracture conserves mass");
        for(int q=0;q<4;++q){
            const double angle=q*PI*.5;
            const Vec2d axis=rotate({1.,0.},angle),tangent{-axis.y,axis.x},origin{.13,.14};
            auto place=[&](Json p,Vec2d at){
                p["x"]=at.x;p["y"]=at.y;p["angle"]=angle;return p;
            };
            auto link=place(adapter,origin);
            const auto mass=catalog.mass_properties(Json::array({link}));
            const auto& com=mass.at("com");
            check((Vec2d{number(com,"x"),number(com,"y")}-origin-axis*cx).length()<1e-7&&
                  std::abs(number(mass,"inertiaKgM2")-inertia)<1e-8*inertia,"rotated adapter mass properties");
            Json chain=Json::array({link});
            for(double side:{-1.,1.}){
                const auto& main=side<0.?left:right;
                const auto outward=axis*side;
                const auto at=origin+outward*(.5*(w+number(catalog.definition(main),small?"height":"width")));
                auto fixed=place(main,at);
                if(small)fixed["angle"]=angle-PI*.5;
                chain.push_back(fixed);
                auto snap_to=[&](const Json& hosts,const Json& moving,Vec2d goal,Vec2d delta){
                    auto loose=moving;
                    loose["x"]=goal.x+delta.x;loose["y"]=goal.y+delta.y;
                    auto pose=assembly_placement(catalog,loose,Json::array({loose}),hosts,text(hosts.front(),"id"),.25,true,true);
                    check(flag(pose,"surfaceSnapped")&&(Vec2d{number(pose,"x"),number(pose,"y")}-goal).length()<1e-6&&
                          std::abs(wrap_angle(number(pose,"angle")-number(moving,"angle")))<1e-7,"adapter aligns either dragged end");
                    loose.update(pose);
                    check(std::abs(catalog.separation(hosts.front(),loose))<1e-6,"adapter face touches without overlap");
                    return loose;
                };
                const auto delta=outward*(small?.09:.31)+tangent*(small?.06:.10);
                snap_to(Json::array({fixed}),link,origin,delta*(-1.));
                snap_to(Json::array({link}),fixed,at,delta);
                if(small)continue;
                // Both sides of a giant inter-family adapter are broad enough for
                // three standard mounts. A 6 m outlet cannot seat this bank.
                const double span=side<0.?wide:narrow;
                auto ring=catalog.default_part(span<18.?"structural-decoupler-m":"structural-decoupler-l","p-center");
                const auto& rd=catalog.definition(ring);
                const double pitch=number(rd,"height");
                const auto center=origin+outward*(.5*(w+number(rd,"width")));
                ring["angle"]=angle;
                Json bank=Json::array({link});
                for(int j:{0,-1,1}){
                    ring["id"]="p-bank-"+std::to_string(j+1);
                    bank.push_back(snap_to(bank,ring,center+tangent*(j*pitch),outward*.12+tangent*.08));
                }
                check(catalog.components(bank).size()==1,"adapter holds parallel standard mounts at both ends");
            }
            check(catalog.components(chain).size()==1&&catalog.connections(chain).size()==2,"adapter joins two main trusses");
            BlueprintEditor edit(&catalog),copy(&catalog);
            edit.set_blueprint({{"name",type},{"rootId","p-wide"},{"parts",chain}});
            copy.import_blueprint_text(edit.export_blueprint_text());
            check(copy.blueprint.at("parts")==edit.blueprint.at("parts")&&catalog.components(copy.blueprint.at("parts")).size()==1,
                  "inter-family assembly survives blueprint round trip");
        }
    }
    const int damage_start=checks;
    int damage_variants=0;
    auto test_member_cut=[&](const std::string& type){
        auto part=catalog.default_part(type,"p-cut");
        const auto& def=catalog.definition(part);
        const double w=number(def,"width"),h=number(def,"height"),dry=number(def,"dryMassKg");
        const auto pristine=catalog.mass_properties(Json::array({part}));
        const auto original=intact_truss_beams(part,w,h);
        const auto rail=std::find_if(original.begin(),original.end(),[](const auto& b){return b.role==TrussRole::Rail;});
        check(rail!=original.end(),"damage test rail exists");
        const auto index=size_t(rail-original.begin());
        const auto axis=rail->b-rail->a;
        // Select a point clear of crossings so the opening must be traversable.
        auto free_point=[&](double start){
            for(int k=0;k<18;++k){
                const auto at=rail->a+axis*(start+.01*k);
                bool occupied=false;
                for(const auto& b:original)if(&b!=&*rail){
                    const auto dir=b.b-b.a;
                    const double t=std::clamp((at-b.a).dot(dir)/dir.dot(dir),0.,1.);
                    if((at-b.a-dir*t).length()<=b.width*.5+1.e-6){occupied=true;break;}
                }
                if(!occupied)return at;
            }
            throw std::runtime_error("Truss: no clear rail sample for "+type);
        };
        const auto hit=free_point(.22);
        check(assembly_part_contains(catalog,part,hit)&&
              !damage_truss_member(part,w,h,hit,.0019)&&
              !damage_truss_member(part,w,h,{w,h},1.)&&!part.contains("cppTrussDamage"),"grazes and misses preserve steel");
        check(damage_truss_member(part,w,h,hit,.1)&&part.at("cppTrussDamage").size()==1,"one hit makes one cut");
        const auto cut=part.at("cppTrussDamage").front();
        const double from=number(cut,"from"),to=number(cut,"to");
        const auto remaining=truss_beams(part,w,h);
        check(number(cut,"beam")==index&&from>0.&&to>from&&to<1.&&remaining.size()==original.size()+1,
              "cut addresses an original member and leaves both halves");
        bool unchanged=true;
        for(size_t i=0;i<original.size();++i)if(i!=index){
            const auto& b=remaining[i+(i>index)];
            unchanged=unchanged&&b.role==original[i].role&&b.width==original[i].width&&
                      (b.a-original[i].a).length()==0.&&(b.b-original[i].b).length()==0.;
        }
        check(unchanged&&intact_truss_beams(part,w,h).size()==original.size(),"other members do not move");
        check(catalog.collision_polygons(part).size()==remaining.size()&&
              part_surface_geometry(catalog,part,false).size()==remaining.size()&&
              !assembly_part_contains(catalog,part,hit)&&
              assembly_part_contains(catalog,part,rail->a+axis*(from*.5))&&
              assembly_part_contains(catalog,part,rail->a+axis*((1.+to)*.5)),"gap and stubs in both geometry caches");
        check(!damage_truss_member(part,w,h,hit,1.)&&part.at("cppTrussDamage").size()==1,"no second hit in empty space");
        double area=0.;
        for(const auto& b:original)area+=(b.b-b.a).length()*b.width;
        const double length=axis.length()*(to-from),removed=dry*length*rail->width/area;
        const auto center=rail->a+axis*((from+to)*.5);
        const Vec2d old_com{number(pristine.at("com"),"x"),number(pristine.at("com"),"y")};
        const auto com=(old_com*dry-center*removed)/(dry-removed);
        const double inertia=number(pristine,"inertiaKgM2")+dry*old_com.dot(old_com)-
                             removed*(center.dot(center)+(length*length+rail->width*rail->width)/12.)-
                             (dry-removed)*com.dot(com);
        auto posed=part;
        posed["angle"]=PI*.5;posed["mirrored"]=true;
        const auto stats=catalog.mass_properties(Json::array({posed}));
        check(std::abs(number(stats,"massKg")-(dry-removed))<1.e-9*dry&&
              std::abs(number(stats.at("com"),"x")-com.y)<1.e-8&&std::abs(number(stats.at("com"),"y")-com.x)<1.e-8&&
              std::abs(number(stats,"inertiaKgM2")-inertia)<1.e-8*inertia&&
              !assembly_part_contains(catalog,posed,{hit.y,hit.x}),"lost interval shifts mass, both moments and mirrored independent geometry");
        check(damage_truss_member(part,w,h,free_point(.65),.002)&&
              number(part.at("cppTrussDamage").back(),"beam")==index&&
              truss_beams(part,w,h).size()==original.size()+2&&!assembly_part_contains(catalog,part,hit),
              "new cut on a remaining stub preserves original gap");
        const Json design={{"rootId","p-cut"},{"parts",Json::array({part})}};
        const auto restored=catalog.normalize_blueprint(Json::parse(design.dump())).at("parts").front();
        check(restored.at("cppTrussDamage")==part.at("cppTrussDamage")&&
              !assembly_part_contains(catalog,restored,hit)&&!assembly_part_contains(catalog,restored,free_point(.65)),
              "two cuts survive save normalization");
        auto invalid=design;
        invalid["parts"][0]["cppTrussDamage"].push_back(cut);
        bool rejected=false;
        try{catalog.normalize_blueprint(invalid);}catch(const std::invalid_argument&){rejected=true;}
        check(rejected,"overlapping cuts rejected");
        auto joint=catalog.default_part(type,"p-joint");
        check(damage_truss_member(joint,w,h,rail->a,10.)&&joint.at("cppTrussDamage").size()==1&&
              truss_beams(joint,w,h).size()==original.size()+1,"high-energy hit at joint still cuts only one member");
        ++damage_variants;
    };
    for(const auto& family:{"pinch","titan","bronto"}){
        test_member_cut(std::string("structural-giant-")+family);
        test_member_cut(std::string("structural-adapter-")+family);
    }
    for(const auto& spec:adapters)test_member_cut("structural-adapter-"+spec.wide+"-"+spec.narrow);
    check(!damage_truss_member(xl,2.,9.,{0.,0.},.2)&&!xl.contains("cppTrussDamage"),"ordinary frame damage unchanged");
    const int integration_start=checks;
    {
        // Exercise the flight entry point, including a mirrored hit just off a
        // diagonal crossing. Only the targeted brace should lose material.
        auto frame=catalog.default_part("structural-giant-pinch","p-web");
        frame["mirrored"]=true;
        const auto& spec=catalog.definition(frame);
        const double w=number(spec,"width"),h=number(spec,"height");
        auto cabin=catalog.default_part("crew-cabin","p-cabin");
        auto tank=catalog.default_part("tank-sphere-large","p-tank");
        cabin["x"]=-(w+number(catalog.definition(cabin),"width"))*.5;
        tank["x"]=(w+number(catalog.definition(tank),"width"))*.5;
        Simulation flight(&catalog);
        flight.reset({{"name","Local damage"},{"rootId","p-cabin"},{"parts",Json::array({cabin,frame,tank})}},false);
        check(flight.player()&&flight.ships.size()==1&&flight.player()->parts.size()==3,"intact three-part test ship");
        auto find_part=[](Json& list,const char* id)->Json&{
            for(auto& p:list)if(text(p,"id")==id)return p;
            throw std::runtime_error(std::string("Truss: missing part ")+id);
        };
        auto& web=find_part(flight.player()->parts,"p-web");
        auto& reservoir=find_part(flight.player()->parts,"p-tank");
        const auto intact=intact_truss_beams(web,w,h);
        const auto diagonal=std::find_if(intact.begin(),intact.end(),[](const auto& b){return b.role==TrussRole::Brace;});
        check(diagonal!=intact.end()&&diagonal+1!=intact.end()&&(diagonal+1)->role==TrussRole::Stay,
              "test bay has a crossed brace and stay");
        const auto i=size_t(diagonal-intact.begin());
        const auto hit=diagonal->a+(diagonal->b-diagonal->a)*.47;
        const auto joint=(diagonal->a+diagonal->b)*.5;
        const Vec2d mapped{hit.x,-hit.y};
        const auto contact=[](Vec2d p){
            return Json{{"kind","impact"},{"face","front"},{"diameterM",.08},{"positionLocalM",{{"x",p.x},{"y",p.y}}}};
        };
        const double area=PI*.04*.04;
        check(assembly_part_contains(catalog,web,mapped),"mirrored brace collidable before impact");
        impact_damage_at(catalog,web,number(spec,"dryMassKg")*45.*4.,area,contact(hit));
        check(web.at("cppTrussDamage").size()==1&&number(web.at("cppTrussDamage").front(),"beam")==i&&
              number(web,"health")>0.&&number(web,"health")<number(spec,"hp")&&!flag(web,"destroyed")&&flag(web,"attached"),
              "large impact reaches the unmirrored member without destroying the frame");
        const auto after=truss_beams(web,w,h);
        check(after.size()==intact.size()+1&&(after[i+2].a-intact[i+1].a).length()==0.&&
              (after[i+2].b-intact[i+1].b).length()==0.&&assembly_part_contains(catalog,web,{joint.x,-joint.y})&&
              !assembly_part_contains(catalog,web,mapped)&&assembly_part_contains(catalog,web,hit),
              "only the mirrored brace opens and the crossing stay remains solid");

        const auto& vessel=catalog.definition(reservoir);
        const double full=number(reservoir,"fuelKg");
        const auto point=contact({number(vessel,"width")*.5,0.});
        const double load=.03*number(vessel,"dryMassKg")*45.;
        impact_damage_at(catalog,reservoir,load,area,point);
        const double first=number(reservoir.at("cppSectionDamage").front(),"damage");
        impact_damage_at(catalog,reservoir,load,area,point);
        const auto& zones=reservoir.at("cppSectionDamage");
        check(zones.size()==1&&first>0.&&number(zones.front(),"damage")>first&&flag(zones.front(),"penetrated")&&
              !flag(reservoir,"destroyed")&&flag(reservoir,"attached")&&number(reservoir,"health")>0.,
              "repeated tank impacts accumulate in one section and preserve the vessel");
        const auto flow=advance_tank_venting(catalog,reservoir,catalog.definition(reservoir),.1);
        check(tank_has_opening(reservoir)&&reservoir.at("cppTankFluid").at("holes").size()==1&&
              number(reservoir,"leakKgS")>0.&&flow.lost_kg>0.&&std::abs(full-number(reservoir,"fuelKg")-flow.lost_kg)<1.e-6,
              "one physical puncture vents propellant exactly once");
        flight.refresh_ship_stats(*flight.player());
        Simulation loaded(&catalog);
        loaded.restore(Json::parse(flight.save().dump()));
        check(loaded.player()&&loaded.ships.size()==1&&loaded.player()->connections.size()==2,"damaged ship remains connected on reload");
        const auto& saved_web=find_part(loaded.player()->parts,"p-web");
        const auto& saved_tank=find_part(loaded.player()->parts,"p-tank");
        check(saved_web.at("cppTrussDamage")==web.at("cppTrussDamage")&&!assembly_part_contains(catalog,saved_web,mapped)&&
              saved_tank.at("cppSectionDamage")==zones&&tank_has_opening(saved_tank)&&
              saved_tank.at("cppTankFluid").at("holes")==reservoir.at("cppTankFluid").at("holes")&&
              number(saved_tank,"fuelKg")==number(reservoir,"fuelKg"),"save restores cut, section and fluid loss");
        auto fresh=loaded.editing_blueprint();
        const auto& new_web=find_part(fresh.at("parts"),"p-web");
        const auto& new_tank=find_part(fresh.at("parts"),"p-tank");
        check(!new_web.contains("cppTrussDamage")&&!new_web.contains("cppImpactSites")&&
              assembly_part_contains(catalog,new_web,mapped)&&!new_tank.contains("cppSectionDamage")&&
              !new_tank.contains("cppTankFluid")&&!tank_has_opening(new_tank)&&number(new_tank,"fuelKg")==full&&
              saved_tank.contains("cppSectionDamage")&&saved_web.contains("cppTrussDamage"),
              "editing a fresh design clears damage without mutating the running flight");
    }
    const int path_start=checks;
    {
        // Replay the Titan diagonal fixture at the normal gameplay contact
        // boundary. Only a verified penetration has a path beyond the hit.
        auto frame=catalog.default_part("structural-giant-titan","p-titan");
        const auto& spec=catalog.definition(frame);
        const double w=number(spec,"width"),h=number(spec,"height"),hp=number(spec,"hp");
        const auto beams=intact_truss_beams(frame,w,h);
        const auto top=std::find_if(beams.begin(),beams.end(),[](const auto& b){
            return b.role==TrussRole::Rail&&b.a.y>0.;
        });
        check(top!=beams.end(),"Titan upper rail available");
        const auto entry=top->a+(top->b-top->a)*.224;
        const Json contact={{"kind","impact"},{"face","top"},{"atM",entry.x},{"diameterM",.18},
                            {"positionLocalM",{{"x",entry.x},{"y",entry.y}}},
                            {"relativeVelocityLocalMS",{{"x",1.},{"y",-.97}}}};
        const double fraction=.4;
        auto first_only=[&](Json hit,bool through){
            auto sample=frame;
            check(local_part_damage(catalog,sample,hit,fraction,through)&&sample.contains("cppTrussDamage"),
                  "point contact reaches Titan rail");
            const auto& cuts=sample.at("cppTrussDamage");
            check(cuts.size()==1&&number(cuts.front(),"beam")==double(top-beams.begin()),
                  "contact without confirmed travel cuts only original rail");
        };
        first_only(contact,false);
        auto stationary=contact;
        stationary.erase("relativeVelocityLocalMS");
        first_only(stationary,true);
        auto collision=contact;
        collision["kind"]="collision";
        first_only(collision,true);

        auto cabin=catalog.default_part("crew-cabin-long","p-pilot");
        cabin["x"]=(w+number(catalog.definition(cabin),"width"))*.5;
        Simulation flight(&catalog);
        flight.reset({{"name","Titan contact"},{"rootId","p-pilot"},{"parts",Json::array({frame,cabin})}},false);
        auto titan=[&](Simulation& sim)->Json&{
            check(sim.player()&&sim.ships.size()==1&&sim.player()->parts.size()==2,"connected Titan contact ship");
            for(auto& p:sim.player()->parts)if(text(p,"id")=="p-titan")return p;
            throw std::runtime_error("Truss: missing Titan frame");
        };
        auto& web=titan(flight);
        check(local_part_damage(catalog,web,contact,fraction,true),"through contact reaches Titan frame");
        const double work=fraction*std::max(250.,number(spec,"dryMassKg")*45.);
        record_surface_impact(catalog,web,contact,work,work);
        auto marked=frame;
        auto transit=contact;
        transit["depositedEnergyJ"]=1000.;
        record_surface_impact(catalog,marked,transit,1e8,1e8);
        const auto& mark=marked.at("cppImpactSites").front();
        check(number(mark,"visualEjectaEnergyJ")==10.&&number(mark,"breakupEnergyBudgetJ")==30.&&
              number(mark,"incidentJ")==1e8,"a perforation spends deposited work, not the projectile's full energy");
        const auto cuts=web.at("cppTrussDamage");
        bool upper=false,spine=false,lower=false;
        for(const auto& cut:cuts){
            const auto& beam=beams.at(size_t(number(cut,"beam")));
            const auto q=beam.a+(beam.b-beam.a)*(.5*(number(cut,"from")+number(cut,"to")));
            upper|=beam.role==TrussRole::Rail&&q.y>0.;
            spine|=beam.role==TrussRole::Spine;
            lower|=beam.role==TrussRole::Rail&&q.y<0.;
        }
        check(upper&&spine&&lower,"one through contact cuts both rails and spine");
        const double health=number(web,"health");
        check(std::abs(health-.96*hp)<1.e-8*hp&&web.at("cppImpactSites").size()==1,
              "multi-member traversal charges one health loss and one surface impact");
        check(!assembly_part_contains(catalog,web,entry)&&local_part_damage(catalog,web,contact,fraction,true)&&
              web.at("cppTrussDamage")==cuts&&number(web,"health")==health,
              "entry in an existing gap cannot start a second traversal");

        // Positions already use material coordinates. Velocity still uses
        // the reflected part frame, independent of its placement angle.
        auto posed=frame,reflected=contact;
        posed["mirrored"]=true;posed["angle"]=PI*.5;
        reflected["face"]="bottom";reflected["relativeVelocityLocalMS"]["y"]=.97;
        const Vec2d mapped{entry.y,entry.x};
        check(assembly_part_contains(catalog,posed,mapped)&&
              local_part_damage(catalog,posed,reflected,fraction,true)&&
              posed.at("cppTrussDamage")==cuts&&!assembly_part_contains(catalog,posed,mapped)&&
              number(posed,"health")==health,"rotated mirror preserves the same material path exactly once");
        flight.refresh_ship_stats(*flight.player());
        Simulation loaded(&catalog);
        loaded.restore(Json::parse(flight.save().dump()));
        const auto& restored=titan(loaded);
        check(restored.at("cppTrussDamage")==cuts&&number(restored,"health")==health&&
              restored.at("cppImpactSites")==web.at("cppImpactSites")&&!assembly_part_contains(catalog,restored,entry),
              "flight save preserves every traversed interval and the single impact");
        // Compare a common material point before and after the graph split.
        // Its position and velocity must agree even when the two COMs differ.
        auto reference=[](const Ship& body){
            const auto& cm=body.stats.at("com");
            auto r=rotate(Vec2d{number(cm,"x"),number(cm,"y")},body.state.theta);
            const auto& st=body.state;
            return std::array<Vec2d,2>{{{1000*st.x-r.x,1000*st.y-r.y},
                {1000*st.vx+st.omega*r.y,1000*st.vy-st.omega*r.x}}};
        };
        auto split_check=[&](Simulation& world,double omega){
            auto& st=world.player()->state;
            st.theta=.83;st.omega=omega;
            if(omega==0.)st.vx=st.vy=0.;
            const auto expected=reference(*world.player());
            const auto events=world.events.size();
            world.split_disconnected();
            check(world.ships.size()>=2,"cut releases multiple sections");
            for(const auto& hull:world.ships){
                const auto actual=reference(hull);
                // This fixture is in heliocentric coordinates (~1.5e11 m).
                const double rounding=4*std::numeric_limits<double>::epsilon()*expected[0].length();
                check((actual[0]-expected[0]).length()<1e-6+rounding,"partition keeps every material point in place");
                check((actual[1]-expected[1]).length()<1e-8&&hull.state.omega==omega,
                      "partition inherits contact velocity and rotation without extra impulse");
            }
            for(size_t i=events;i<world.events.size();++i)
                check(text(world.events[i],"type")!="part-breakup","a released rod cannot detonate its source truss");
            for(const auto& piece:world.debris)
                check(flag(piece,"cppFragment")&&number(piece,"breakupEnergyJ")==0.,
                      "detached rods carry no additional breakup work");
        };
        Simulation stationary_cut(&catalog);
        stationary_cut.restore(Json::parse(flight.save().dump()));
        split_check(stationary_cut,0.);
        // At the lab's offset this displacement rounds to zero on every
        // individual step. A 100 ms coast must still move the body by 1 mm.
        Simulation coast(&catalog);
        coast.reset({{"name","Vacuum coast"},{"rootId","p-titan"},{"parts",Json::array({frame})}},false);
        coast.player()->state={0.,1e9,0.,.00001,0.,0.,0.};
        for(int i=0;i<100;++i)coast.advance_local_vacuum(.001);
        const auto& drift=coast.player()->state;
        check(std::abs((drift.y-1e9)*1000.-.001)<.000061&&drift.vy==.00001,
              "sub-step laboratory drift accumulates without changing velocity");
        split_check(loaded,.137);
        check(loaded.ships.size()>=2,"broken Titan divides into independently mounted hulls");
        auto owned=[](const Simulation& world){
            Json spans=Json::object();
            for(const auto& body:world.ships)for(const auto& piece:body.parts)
                if(piece.contains("cppTrussSpans"))spans[text(piece,"id")]=piece.at("cppTrussSpans");
            return spans;
        };
        const auto sections=owned(loaded);
        check(sections.size()>=2&&loaded.player()&&text(loaded.player()->blueprint,"rootId")=="p-pilot",
            "crew stays with its own mounting face");
        Simulation resumed(&catalog);
        resumed.restore(Json::parse(loaded.save().dump()));
        resumed.split_disconnected();
        check(resumed.ships.size()==loaded.ships.size()&&owned(resumed)==sections,
            "saved section ownership is stable and cannot spawn duplicate islands");
        auto foil=frame;
        auto real=contact;
        real["sweptMember"]=true;real["depositedEnergyJ"]=1.;
        check(local_part_damage(catalog,foil,real,.9,true)&&!foil.contains("cppTrussDamage")&&
              foil.contains("cppTrussContact"),"negligible absorbed work cannot sever a chord");
        const double limit=number(foil.at("cppTrussContact"),"workJ");
        real["depositedEnergyJ"]=limit*.55;
        local_part_damage(catalog,foil,real,.9,true);
        check(!foil.contains("cppTrussDamage"),"one subcritical hit leaves a ligament");
        local_part_damage(catalog,foil,real,.9,true);
        check(foil.at("cppTrussDamage").size()==1&&flag(foil.at("cppTrussContact"),"severed"),
              "two local impacts accumulate without pre-cutting the next chord");
    }
    const int opening_start=checks;
    {
        auto strike=[&](Json& part,Vec2d q,const char* kind,double fraction,bool through,double diameter,double time){
            Json hit={{"kind",kind},{"face","top"},{"atM",q.x},{"timeS",time},{"diameterM",diameter},
                      {"positionLocalM",{{"x",q.x},{"y",q.y}}}};
            bool opened=false;
            check(local_part_damage(catalog,part,hit,fraction,through,&opened),"contact accepted by local section");
            hit["sectionOpened"]=opened;
            const auto& spec=catalog.definition(part);
            const double work=fraction*std::max(250.,number(spec,"coreDryMassKg",number(spec,"dryMassKg"))*45.);
            record_surface_impact(catalog,part,hit,work,through?work:0.);
            validate_damage_visual_state(part);
            return opened;
        };
        auto tank=catalog.default_part("tank-sphere-large","p-radius");
        const double radius=.5*number(catalog.definition(tank),"width");
        auto engine=catalog.default_part("engine-z-pinch","p-channel");
        const auto& motor=catalog.definition(engine);
        struct Case{const char* source;double fraction;bool through;const char* expected;};
        const Case cases[]={{"impact",.005,false,"surface"},{"impact",.018,true,"pierce"},
                            {"collision",.15,false,"open"},{"laser",.15,false,"melt"}};
        for(bool shell:{false,true}){
            const Vec2d q=shell?Vec2d{-.49*radius,.60*radius}:Vec2d{0.,23.*number(motor,"height")/91.};
            for(const auto& test:cases){
                auto part=shell?tank:engine;
                const bool opened=strike(part,q,test.source,test.fraction,test.through,.04,2.);
                const auto& mark=part.at("cppSectionDamage").front();
                check(text(mark,"section")== (shell?"tank":"frame")&&text(mark,"openingKind")==test.expected&&
                      opened==(std::string_view(test.expected)!="surface")&&flag(mark,"penetrated")==opened&&
                      (opened?number(mark,"openingRadiusM")>0.:number(mark,"openingRadiusM",-1.)==0.),
                      "surface, piercing, torn and melted contacts retain their own opening class and radius");
            }
        }
        const Vec2d q{-.64*radius,.36*radius},nearby{-.56*radius,.36*radius};
        strike(tank,q,"impact",.005,true,.04,1.);
        strike(tank,nearby,"impact",.005,true,.04,2.);
        const auto& sites=tank.at("cppSectionDamage");
        const double spacing=(nearby-q).length();
        check(sites.size()==2&&tank.at("cppImpactSites").size()==2&&
              tank.at("cppTankFluid").at("holes").size()==2&&
              number(sites[0],"openingRadiusM")+number(sites[1],"openingRadiusM")<spacing,
              "two close punctures stay separate on a large shell");
        const Json first=sites[0],second=sites[1];
        strike(tank,q,"impact",.07,true,.04,3.);
        check(sites.size()==2&&sites[1]==second&&number(sites[0],"damage")>number(first,"damage")&&
              number(sites[0],"openingRadiusM")>number(first,"openingRadiusM")&&
              text(sites[0],"openingKind")=="open"&&number(sites[0],"openedAtS")==1.&&
              tank.at("cppTankFluid").at("holes").size()==2,
              "repeat impact deepens its original breach without resetting time or merging its neighbour");
    }
    const int plate_start=checks;
    {
        auto plate=catalog.default_part("armor-frame","p-plate");
        plate["frameNodes"]=default_armor_frame_nodes(8.,2.4);
        plate["mirrored"]=true;
        plate["armor"]=Json::array({
            {{"id","a-inner"},{"materialId","MAT-015"},{"thicknessMm",6.},{"gapMm",0.}},
            {{"id","a-outer"},{"materialId","MAT-015"},{"thicknessMm",6.},{"gapMm",0.}}});
        Simulation test(&catalog);
        test.reset({{"name","Plate openings"},{"rootId","p-plate"},{"parts",Json::array({plate})}},false);
        check(test.player()&&test.player()->parts.size()==1,"test plate is a single live part");
        auto& frame=test.player()->parts.front();
        const double work=number(catalog.definition(frame),"hp",600.)*20.;
        int tick=0;
        auto mark=[&](Vec2d q,double load,bool rail){
            const Json hit={{"kind","impact"},{"positionLocalM",{{"x",q.x},{"y",q.y}}},
                            {"face",q.y<0.?"bottom":"top"},{"diameterM",.024},{"timeS",++tick}};
            record_surface_impact(catalog,frame,hit,work,work);
            armor_frame_damage(frame,q,.036,load,false,rail,1.,{.012,false});
        };
        const Vec2d start{-3.84,1.2};
        mark(start,.5,false);
        const auto first=armor_frame_openings(frame).front();
        check(number(first,"layersLost")==1&&!flag(first,"frameLost")&&number(first,"y")==-start.y&&
              number(first,"radiusM")==.012,"partial plate contact keeps local radius and mirrored position");
        mark({start.x+.05,start.y},1.,true);
        check(armor_frame_openings(frame).size()==2&&armor_frame_openings(frame).front()==first&&
              number(armor_frame_openings(frame).back(),"layersLost")==2,
              "overlapping physical intervals do not recut an adjacent aperture");
        mark({start.x,-start.y},1.,true);
        check(armor_frame_openings(frame).size()==3&&number(armor_frame_openings(frame).back(),"y")==start.y,
              "opposite sides retain distinct apertures");
        bool stable=true;
        for(int i=0;i<72;++i){
            mark({-3.6+.1*i,i%2?1.2:-1.2},1.,true);
            stable=stable&&armor_frame_openings(frame).front()==first&&armor_frame_openings(frame).size()==size_t(i+4);
        }
        check(stable&&frame.at("cppImpactSites").size()==32&&frame.at("frameDamage").size()<=64,
              "old aperture survives repeated turnover of effects and axial span compaction");
        bool side_preserved=true;
        for(const auto& span:frame.at("frameDamage"))side_preserved&=number(span,"side")!=0.;
        check(side_preserved,"bounded span compaction never opens the opposite side");
        armor_frame_damage(frame,start,.04,1.,false,true,1.,{.018,false});
        const auto grown=armor_frame_openings(frame).front();
        check(armor_frame_openings(frame).size()==75&&number(grown,"radiusM")==.018&&
              number(grown,"x")==start.x&&number(grown,"layersLost")==2&&flag(grown,"frameLost"),
              "same spot deepens without relocating or duplicating the hole");
        armor_frame_damage(frame,start,.04,.2,false,false,1.,{.006,true});
        check(grown==armor_frame_openings(frame).front(),"weaker contact cannot shrink or reshape a hole");
        validate_damage_visual_state(frame);
        test.refresh_ship_stats(*test.player());
        Simulation restored(&catalog);
        restored.restore(Json::parse(test.save().dump()));
        check(restored.player()&&armor_frame_openings(restored.player()->parts.front())==armor_frame_openings(frame),
              "flight save retains cold apertures and layer depths");
        const auto clean=restored.editing_blueprint();
        check(!clean.at("parts").front().contains("cppFrameOpenings")&&!clean.at("parts").front().contains("frameDamage"),
              "starting a fresh design clears plate damage");
        auto old=frame;
        old.erase("cppFrameOpenings");
        check(armor_frame_openings(old)==old.at("cppImpactSites"),"old saves still expose local impact points");
        preserve_legacy_frame_openings(old);
        old.erase("cppImpactSites");
        check(armor_frame_openings(old).size()==32,"legacy localized holes survive the first effects eviction");
        auto split=plate;
        split["frameHostId"]="p-left";
        split["frameProtectedIds"]=Json::array({"p-left","p-right"});
        for(double x:{-2.,0.,2.})armor_frame_damage(split,{x,1.2},.02,1.);
        auto left=catalog.default_part("crew-cabin","p-left"),right=catalog.default_part("crew-cabin","p-right");
        left["x"]=-2.;right["x"]=2.;
        std::vector<Json> groups{Json::array({left}),Json::array({right})};
        auto wreck=catalog.default_part("tank-medium","p-fixed-wreck");
        wreck["x"]=2.;wreck["health"]=0.;wreck["destroyed"]=true;wreck["attached"]=true;
        wreck["cppArmorWreck"]=true;wreck["cppDebrisSpawned"]=true;wreck["cppWreckFrameId"]=split.at("id");
        const auto wreck_parts=Json::array({left,right,split,wreck});
        distribute_armor_frames(catalog,wreck_parts,groups);
        check(groups.size()==2&&groups[0].size()==2&&groups[1].size()==2&&
              armor_frame_openings(groups[0].back()).size()==2&&armor_frame_openings(groups[1].back()).size()==2&&
              armor_frame_openings(groups[0].back()).back()==armor_frame_openings(groups[1].back()).front(),
              "a hole crossing a torn section boundary is preserved on both halves");
        const auto right_frame=text(groups[1].back(),"id");
        distribute_armor_wrecks(wreck_parts,groups,0);
        check(groups[0].size()==2&&groups[1].size()==3&&right_frame!=text(split,"id")&&
              text(groups[1].back(),"id")==text(wreck,"id")&&text(groups[1].back(),"cppWreckFrameId")==right_frame&&
              !groups[0][1].contains("cppWreckSourceFrameId")&&!groups[1][1].contains("cppWreckSourceFrameId"),
              "a fixed wreck stays on only its torn frame section and takes the section ID");
        std::vector<Json> orphan_groups{Json::array({left}),Json::array({right})};
        distribute_armor_wrecks(wreck_parts,orphan_groups,1);
        check(orphan_groups[0].size()==1&&orphan_groups[1].size()==2&&orphan_groups[1].back()==wreck,
              "loss of the entire frame preserves the wreck on the original hull");
        auto capped=plate;
        for(size_t i=0;i<armor_opening_limit;++i){
            auto cut=first;
            cut["x"]=-3.+5.*double(i)/armor_opening_limit;
            capped["cppFrameOpenings"].push_back(std::move(cut));
        }
        const auto original=armor_frame_openings(capped);
        armor_frame_damage(capped,{3.5,1.2},.02,1.);
        check(armor_frame_openings(capped)==original,"detail saturation never displaces existing openings");
        armor_frame_damage(capped,{-3.,1.2},.02,1.);
        check(number(armor_frame_openings(capped).front(),"layersLost")==2,
              "detail saturation still allows existing holes to deepen");
        auto invalid=frame;
        invalid["cppFrameOpenings"][0]["radiusM"]=-1.;
        bool rejected=false;
        try{validate_damage_visual_state(invalid);}catch(const std::invalid_argument&){rejected=true;}
        check(rejected,"invalid plate aperture is rejected on restore");
    }
    return {{"passed",true},{"assertions",checks},{"giantAssertions",adapter_start-ordinary_checks},
            {"damageVariants",damage_variants},{"damageAssertions",integration_start-damage_start},
            {"impactIntegrationAssertions",plate_start-integration_start},{"armorOpeningAssertions",checks-plate_start},
            {"traversalAssertions",opening_start-path_start},{"openingAssertions",plate_start-opening_start},
            {"adapterVariants",variants},{"adapterAssertions",damage_start-adapter_start},
            {"giantAdapterVariants",variants-small_variants},{"smallAdapterVariants",small_variants},
            {"connections",catalog.connections(parts).size()}};
}
}
