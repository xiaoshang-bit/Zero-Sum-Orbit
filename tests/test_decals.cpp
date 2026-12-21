#include "core/armor_frame.hpp"
#include "core/blueprint_design.hpp"
#include "core/decal_catalog.hpp"
#include "core/decals.hpp"
#include "core/editing.hpp"
#include "core/simulation.hpp"
#include <iostream>

using namespace moonflight;
namespace {
int checks = 0;
void require(bool ok, const char* why) {
    ++checks;
    if (!ok) throw std::runtime_error(why);
}

void vector_catalog(Catalog& c) {
    auto part = c.default_part("crew-cabin","vector-cabin");
    int count = 0;
    for (const auto& entry : decal_library) {
        ++count;
        require(entry.width>0 && entry.height>0 && decal_info(entry.id)==&entry,"unique decal and dimensions");
        const auto mark = make_decal(part,entry.id,{},1.25,1.25*entry.ratio());
        part["decals"] = Json::array({mark});
        auto loaded = Json::parse(part.dump());
        normalize_decals(loaded);
        require(loaded["decals"]==part["decals"],"decal survives blueprint roundtrip");
        require(part_decal_cost(loaded)==decal_cost(entry.id,1.25,1.25*entry.ratio()) &&
                part_decal_cost(loaded)>0,"price uses unrounded asset aspect ratio");
    }
    require(count==31,"decal catalog size");
    require(!decal_info("../flag-1") && !decal_info("flag-6"),"only known designs may be resolved");
}

void surfaces(Catalog& c) {
    auto crew = c.default_part("crew-cabin","p-crew");
    auto tank = c.default_part("tank-small","p-tank");
    auto plate = c.default_part("structural-side-plate","p-plate");
    auto frame = c.default_part("armor-frame","p-frame");
    auto battery = c.default_part("battery-5kwh","p-battery");
    for (auto& p : {crew,tank,plate}) {
        require(decal_host(c,p),"expected paintable surface");
        const bool internal = text(p,"typeId")!="structural-side-plate";
        require(pick_decal_host(c,Json::array({p}),{},internal)==0,"surface center in matching view");
        require(pick_decal_host(c,Json::array({p}),{},!internal)==-1,"other view cannot paint this material");
    }
    const auto& d = c.definition(crew);
    require(pick_decal_host(c,Json::array({crew}),{number(d,"width")*.48,number(d,"height")*.48},true)==-1,
            "reject invisible capsule corner");
    require(!decal_host(c,battery),"reject battery");
    frame["armor"] = Json::array();
    require(!decal_host(c,frame),"reject bare rails");
    require(pick_decal_host(c,Json::array({frame,tank}),{},false)==-1,"bare frame cannot expose tank to exterior paint");
    frame["armor"].push_back({{"materialId","M-06"},{"thicknessMm",10.},{"gapMm",0.}});
    require(decal_host(c,frame),"accept armor plating");
    const auto parts = Json::array({frame,crew});
    require(pick_decal_host(c,parts,{},false)==0,"exterior hits frame shell first");
    require(pick_decal_host(c,parts,{},true)==1,"cutaway exposes crew compartment");
    require(pick_decal_host(c,Json::array({frame}),{},true)==-1,"armor is not editable in cutaway");
    const auto layered = Json::array({plate,tank});
    require(pick_decal_host(c,layered,{},false)==0,"exterior targets plate over tank");
    require(pick_decal_host(c,layered,{},true)==1,"cutaway ignores plate over tank");
    auto large = crew;
    large["size"]={{"width",8.},{"height",6.}};
    auto rails = decal_surfaces(c,frame,true);
    require(!rails.empty() && !rails.front().empty(),"fixture has visible cutaway rails");
    Vec2d edge{};
    for (const auto& p : rails.front()) edge=edge+p;
    edge=edge/double(rails.front().size());
    require(pick_decal_host(c,Json::array({large,frame}),edge,true)==0,"cutaway paints through armor edge");
    require(pick_decal_host(c,Json::array({large,frame}),{2.7,0},false)==-1,"no exterior paint through a gap");
    require(pick_decal_host(c,Json::array({large,frame}),{2.7,0},true)==0,"interior behind gap remains editable");
    auto painted = Json::array({crew,plate});
    for (auto& p : painted) p["decals"]=Json::array({make_decal(p,"ship-mark",{},.2,.2)});
    require(pick_decal(c,painted,{},true).part==0 && pick_decal(c,painted,{},false).part==1,
            "existing mark selection follows material mode");
    for (auto p : {crew,tank,plate,frame}) {
        const auto parent = decal_surfaces(c,p,false);
        p["attached"]=false;
        p["cppFragment"]=true;
        require(!decal_host(c,p),"detached fragment is not an editable part");
        const auto shard = decal_surfaces(c,p,false);
        require(!shard.empty() && shard.size()==parent.size(),"detached fragment retains source paint contours");
    }
    tank["destroyed"]=true;
    require(!decal_host(c,tank),"reject destroyed hull");
}

void cylinders(Catalog& c) {
    const auto plate = c.default_part("structural-side-plate","p-plate");
    const auto frame = c.default_part("armor-frame","p-frame");
    require(decal_radius(c,plate)==0 && decal_radius(c,frame)==0,"armor keeps flat mapping");
    require(decal_arc(-3.125,0)==-3.125 && decal_project(2.75,0)==2.75,"flat mapping is identity");
    for (const std::string type : {"tank-small","crew-cabin"}) {
        auto part = c.default_part(type,"p-painted",4,-2);
        part["size"]={{"width",4.},{"height",2.}};
        part["angle"]=.54;
        part["mirrored"]=true;
        const double r = decal_radius(c,part);
        require(std::abs(r-(type=="tank-small"?1.:990./1014.))<1e-12,"radius follows resized painted body");
        for (double y : {-2*r,-r,-.85*r,0.,.85*r,r,2*r})
            require(std::abs(decal_project(decal_arc(y,r),r)-y)<1e-12,"surface projection roundtrip");
        require(std::abs(decal_arc(r,r)-PI*r/2)<1e-12,"rim is a quarter circumference from the center");
        require(std::abs(decal_project(PI*r/2+.2,r)-r-.2)<1e-12,"oversized print extends without folding");
        const double cy = .85*r;
        const auto cursor = decal_world(part,{0,cy});
        auto mark = make_decal(part,"ship-mark",cursor,.4*r,.2*r,number(part,"angle")-PI/2);
        part["decals"] = Json::array({mark});
        const auto parts = Json::array({part});
        auto pick = [&](double ds) {
            const double y = decal_project(decal_arc(cy,r)+ds,r);
            return pick_decal(c,parts,decal_world(part,{0,y}),true).decal;
        };
        require(pick(0)==0 && pick(.15*r)==0 && pick(-.15*r)==0,"rotated mark keeps its anchor and visible extent");
        require(pick(.25*r)==-1,"near-rim click outside compressed image misses");
        require(pick_decal(c,parts,decal_world(part,{.12*r,cy}),true).decal==-1,"axial extent respects rotation");
    }
}

void edits(Catalog& c) {
    BlueprintEditor editor(&c);
    editor.add_part("crew-cabin",2,-3);
    editor.rotate_selected(.73);
    editor.flip_selected("x");
    auto& b = editor.blueprint;
    const auto host = b["parts"][0];
    const Vec2d cursor = decal_world(host,{.09,-.05});
    auto mark = make_decal(host,"ship-mark",cursor,.4,.12,.81,.75);
    require(std::abs(number(mark,"x")-.09)<1e-10 && std::abs(number(mark,"y")+.05)<1e-10,"mirrored local anchor");
    const auto tip = decal_world(host,decal_world(mark,{.1,0}));
    require((tip-cursor-rotate({.1,0},.81)).length()<1e-10,"brush orientation on mirrored host");
    const auto rev = editor.revision();
    require(add_decal(editor,0,mark)==0 && editor.revision()!=rev,"record stamp");
    require(pick_decal(c,b["parts"],tip,true).part==0,"paint picking");
    auto overlay = make_decal(host,"mark-01",cursor,.2,.2);
    require(add_decal(editor,0,overlay)==1,"second stamp");
    require(pick_decal(c,b["parts"],cursor,true).decal==1,"last stamp above first");
    require(erase_decal(editor,0,1),"erase stamp");
    editor.undo();
    require(b["parts"][0]["decals"].size()==2,"undo erase");
    editor.redo();
    require(b["parts"][0]["decals"].size()==1,"redo erase");
    editor.begin_edit();
    auto moved = mark;
    moved["x"]=.03;
    require(set_decal(editor,0,0,moved),"move stamp");
    moved["x"]=.06;
    moved["opacity"]=.01;
    require(set_decal(editor,0,0,moved),"change opacity");
    editor.end_edit();
    editor.undo();
    require(b["parts"][0]["decals"][0]==mark,"one drag is one undo");
    editor.redo();
    require(b["parts"][0]["decals"][0]==moved,"restore end of drag");
    editor.rotate_selected(PI/2);
    editor.flip_selected("y");
    editor.duplicate_selected();
    require(b["parts"].size()==2,"duplicate part");
    for (const auto& p : b["parts"]) require(p["decals"][0]==moved,"preserve local art through transforms");
    require(erase_decal(editor,1,0) && !b["parts"][1].contains("decals") &&
            b["parts"][0]["decals"].size()==1,"independent copy, removing last stamp cleans field");
    BlueprintEditor cloned(&c);
    cloned.import_blueprint_text(editor.export_blueprint_text());
    require(cloned.blueprint["parts"][0]["decals"][0]==moved,"blueprint text roundtrip");
    auto invalid = mark;
    invalid["id"]="../path";
    require(add_decal(editor,0,invalid)==-1,"unregistered art refused");
    auto dirty = b;
    dirty["parts"][0]["decals"].push_back(invalid);
    dirty["parts"][1]["decals"]="not an array";
    const auto clean = c.normalize_blueprint(dirty);
    require(clean["parts"][0]["decals"].size()==1 && !clean["parts"][1].contains("decals"),
            "invalid graphics do not invalidate a design");
}

void pricing_and_pairs(Catalog& c) {
    require(decal_cost("ship-mark",1,1)==40 && decal_cost("ship-mark",2,3)==240,"price scales with area");
    require(decal_cost("cn",1,1)==75 && decal_cost("badge",1,1)==120,"price per design style");
    require(decal_cost("missing",1,1)==0 && decal_cost("ship-mark",-1,1)==0,"invalid print has no price");
    BlueprintEditor e(&c);
    e.add_part("crew-cabin",0,3);
    e.set_mirror_mode(true,"x");
    auto& parts = e.blueprint["parts"];
    require(parts.size()==2,"create mirror pair");
    const auto base = c.cost_estimate(parts);
    auto first = make_decal(parts[0],"ship-mark",{0,3},1,.5);
    auto second = make_decal(parts[1],"cn",{0,-3},.8,.6);
    require(add_decal(e,0,first)==0 && add_decal(e,1,second)==0,"independent paint on mirror pair");
    auto updated = first;
    updated["opacity"]=.05;
    updated["angle"]=.72;
    require(set_decal(e,0,0,updated) && part_decal_cost(parts[0])==20,"opacity and angle have no cost effect");
    e.move_selected(1,0);
    const auto& moved = e.blueprint["parts"];
    require(moved[0]["decals"][0]==updated && moved[1]["decals"][0]==second,"pose sync keeps independent paint");
    const auto after = c.cost_estimate(moved);
    require(number(after,"decalUSD")==56,"ship price includes all stamps");
    require(std::abs(number(after,"totalUSD")-number(base,"totalUSD")-56)<1e-6,"ship price adds paint once");
}

void flight(Catalog& c) {
    auto design = c.normalize_blueprint(c.presets.at(0));
    std::string id;
    for (auto& p : design["parts"]) {
        if (!decal_host(c,p) || is_armor_frame(p)) continue;
        id = text(p,"id");
        p["decals"] = Json::array({make_decal(p,"ship-mark",decal_world(p,{}),.4,.3)});
        break;
    }
    require(!id.empty(),"fixture has a suitable hull");
    auto first_stamp = [&](const Json& parts) -> Json {
        for (const auto& p : parts)
            if (text(p,"id")==id && p.contains("decals")) return p["decals"].at(0);
        return nullptr;
    };
    auto mark = first_stamp(design["parts"]);
    require(!mark.is_null() && first_stamp(pristine_design_blueprint(c,design)["parts"])==mark,"clean design");
    Simulation sim(&c);
    sim.reset(design,false);
    require(sim.player() && first_stamp(sim.player()->parts)==mark,"flight carries paint");
    Simulation loaded(&c);
    loaded.restore(Json::parse(sim.save().dump()));
    require(loaded.player() && first_stamp(loaded.player()->parts)==mark,"save restore");
    auto refit = loaded.editing_blueprint();
    require(first_stamp(refit["parts"])==mark,"reopen for refit");
    mark["angle"]=.62;
    for (auto& p : refit["parts"]) if (text(p,"id")==id) p["decals"][0]=mark;
    loaded.refit_player(refit);
    require(loaded.player() && first_stamp(loaded.player()->parts)==mark,"apply refit");
}
}

int main(int argc,char** argv) {
    std::string data="godot/data", output;
    for (int i=1; i<argc; ++i)
        if (std::string(argv[i])=="--output" && i+1<argc) output=argv[++i]; else data=argv[i];
    Json report={{"test","test_decals"},{"passed",false}};
    try {
        Catalog c;
        c.load(data);
        vector_catalog(c);
        surfaces(c);
        cylinders(c);
        edits(c);
        pricing_and_pairs(c);
        flight(c);
        report["passed"]=true;
    } catch (const std::exception& e) { report["error"]=e.what(); }
    report["checks"]=checks;
    if (!output.empty()) write_json_file(output,report);
    std::cout << report.dump(2) << std::endl;
    return flag(report,"passed")?0:1;
}
