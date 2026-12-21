#include "assembly_palette_selftest.hpp"
#include "core/presentation.hpp"
#include "core/assembly_placement.hpp"
#include "core/fusion_geometry.hpp"
#include <godot_cpp/classes/container.hpp>
#include <godot_cpp/classes/range.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <functional>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
ScrollContainer* palette(MoonFlightApp* app){return Object::cast_to<ScrollContainer>(app->screen->find_child("AssemblyPaletteScroll",true,false));}
Range* bar(ScrollContainer* scroll){Object* object=scroll->call("get_v_scroll_bar");return Object::cast_to<Range>(object);}
Button* tile(MoonFlightApp* app,const std::string& type){
    auto* grid=app->screen->find_child("AssemblyPaletteTiles",true,false);if(!grid)return nullptr;
    for(int i=0;i<grid->get_child_count();++i)if(auto* button=Object::cast_to<Button>(grid->get_child(i)))if(String(button->get_meta("assembly_palette_type",String()))==String::utf8(type.c_str()))return button;
    return nullptr;
}
void layout(MoonFlightApp* app){
    // Theme inheritance is also deferred. The engine's scroll-container theme
    // cache must be populated before a synchronous SORT can update its ranges;
    // SORT alone leaves max/page at zero despite correctly sized child content.
    std::function<void(Node*)> theme=[&](Node* node){if(auto* control=Object::cast_to<Control>(node))control->notification(Control::NOTIFICATION_THEME_CHANGED);for(int i=0;i<node->get_child_count();++i)theme(node->get_child(i));};theme(app->screen);
    // Exercise the engine's real layout/shaping; do not manufacture bar ranges.
    std::function<void(Node*)> sort=[&](Node* node){if(auto* container=Object::cast_to<Container>(node))container->notification(Container::NOTIFICATION_SORT_CHILDREN);for(int i=0;i<node->get_child_count();++i)sort(node->get_child(i));};
    std::function<void(Node*)> minimum=[&](Node* node){for(int i=0;i<node->get_child_count();++i)minimum(node->get_child(i));if(auto* control=Object::cast_to<Control>(node))control->update_minimum_size();};
    for(int pass=0;pass<12;++pass){
        sort(app->screen);
        // Control also defers minimum_size_changed delivery. Deliver that real
        // signal after shaping, just as idle would, so the production card-fit
        // callback sees the measured caption height. No expected sizes/ranges
        // are installed by the harness.
        if(auto* grid=app->screen->find_child("AssemblyPaletteTiles",true,false))for(int i=0;i<grid->get_child_count();++i)if(auto* content=grid->get_child(i)->find_child("AssemblyPaletteCardContent",true,false))content->emit_signal("minimum_size_changed");
        minimum(app->screen);
        app->refresh_assembly_preview();
    }
}
Json palette_snapshot(MoonFlightApp* app,String command){
    if(app->page!="assembly")return Json::object();auto* scroll=palette(app);if(!scroll||!bar(scroll))return Json::object();
    int count=0,wrapped=0,escaped=0,hidden=0;Json types=Json::array(),names=Json::array(),categories=Json::array(),engine_subcategories=Json::array();auto* grid=app->screen->find_child("AssemblyPaletteTiles",true,false);
    if(grid)for(int i=0;i<grid->get_child_count();++i)if(auto* card=Object::cast_to<Button>(grid->get_child(i)))if(auto* caption=Object::cast_to<Label>(card->find_child("AssemblyPaletteCaption",true,false))){++count;types.push_back(std::string(String(card->get_meta("assembly_palette_type",String())).utf8().get_data()));names.push_back(std::string(caption->get_text().utf8().get_data()));if(caption->get_line_count()>1)++wrapped;const auto bounds=card->get_global_rect(),name=caption->get_global_rect();if(name.position.x<bounds.position.x-.1||name.get_end().x>bounds.get_end().x+.1||name.position.y<bounds.position.y-.1||name.get_end().y>bounds.get_end().y+.1)++escaped;if(caption->get_visible_line_count()!=caption->get_line_count())++hidden;}
    if(auto* rail=Object::cast_to<Control>(app->screen->find_child("AssemblyCategoryRail",true,false)))for(int i=0;i<rail->get_child_count();++i)if(auto* button=Object::cast_to<Button>(rail->get_child(i))){const auto bounds=rail->get_global_rect(),rect=button->get_global_rect();categories.push_back({{"node",std::string(String(button->get_name()).utf8().get_data())},{"text",std::string(button->get_text().utf8().get_data())},{"pressed",button->is_pressed()},{"wrap",button->get_autowrap_mode()==TextServer::AUTOWRAP_WORD_SMART},{"width",rect.size.x},{"height",rect.size.y},{"withinRail",rect.position.x>=bounds.position.x-.1&&rect.get_end().x<=bounds.get_end().x+.1&&rect.position.y>=bounds.position.y-.1&&rect.get_end().y<=bounds.get_end().y+.1}});}
    if(auto* tabs=Object::cast_to<Control>(app->screen->find_child("AssemblyEngineSubcategories",true,false)))for(int i=0;i<tabs->get_child_count();++i)if(auto* button=Object::cast_to<Button>(tabs->get_child(i))){const auto bounds=tabs->get_global_rect(),rect=button->get_global_rect(),library=scroll->get_global_rect();const auto minimum=button->get_combined_minimum_size();engine_subcategories.push_back({{"node",std::string(String(button->get_name()).utf8().get_data())},{"text",std::string(button->get_text().utf8().get_data())},{"pressed",button->is_pressed()},{"wrap",button->get_autowrap_mode()==TextServer::AUTOWRAP_WORD_SMART},{"width",rect.size.x},{"height",rect.size.y},{"withinGroup",rect.position.x>=bounds.position.x-.1&&rect.get_end().x<=bounds.get_end().x+.1&&rect.position.y>=bounds.position.y-.1&&rect.get_end().y<=bounds.get_end().y+.1},{"withinLibraryWidth",rect.position.x>=library.position.x-.1&&rect.get_end().x<=library.get_end().x+.1},{"captionFits",rect.size.x+.1>=minimum.x&&rect.size.y+.1>=minimum.y}});}
    auto* header=Object::cast_to<Label>(app->screen->find_child("AssemblyPaletteHeader",true,false));
    const auto data=Json{{"case",std::string(command.utf8().get_data())},{"category",std::string(String(app->get_meta("assembly_category",String())).utf8().get_data())},{"header",header?std::string(header->get_text().utf8().get_data()):std::string()},{"visibleTypeIds",types},{"visibleNames",names},{"categoryButtons",categories},{"mainButtons",categories},{"mainButtonCount",categories.size()},{"engineSubcategoryButtons",engine_subcategories},{"engineSubcategoryButtonCount",engine_subcategories.size()},{"previewTypeId",std::string(String(app->get_meta("assembly_preview_type",String())).utf8().get_data())},{"actualScroll",scroll->get_v_scroll()},{"rangeMax",bar(scroll)->get_max()},{"rangePage",bar(scroll)->get_page()},{"restorePending",bool(scroll->get_meta("restore_pending",true))},{"tileCount",count},{"wrappedCaptionCount",wrapped},{"escapedCaptionCount",escaped},{"hiddenCaptionCount",hidden}};
    return data;
}
void record_palette_fixture(MoonFlightApp* app,String command){
    app->refresh_assembly_preview();const auto data=palette_snapshot(app,command);
    if(!data.empty()&&!flag(data,"restorePending",true))app->set_meta("fixture_verification",String::utf8(data.dump().c_str()));
}
void queue_palette_fixture_record(MoonFlightApp* app,String command){callable_mp_static(&record_palette_fixture).bind(app,command).call_deferred();}
void palette_fixture_scrolled(double,MoonFlightApp* app,String command){queue_palette_fixture_record(app,command);}
}
Json assembly_palette_ui_self_test(MoonFlightApp* app){
    int assertions=0;auto require=[&](bool yes,const std::string& reason){++assertions;if(!yes)throw std::runtime_error("Assembly palette: "+reason);};
    auto original=std::move(app->editor);const auto page=app->page;const auto size=app->get_size();const auto pan=app->design_pan;const auto scale=app->design_scale;Dictionary metadata;
    for(auto key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app->get_meta(key);
    const auto original_language=app->language;
    auto restore=[&]{app->language=original_language;app->editor=std::move(original);app->page=page;app->set_size(size);app->design_pan=pan;app->design_scale=scale;for(auto key:app->get_meta_list())app->remove_meta(key);for(auto key:metadata.keys())app->set_meta(key,metadata[key]);app->rebuild();};
    try{
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());app->editor->add_part("tank-small",0,0);app->page="assembly";app->set_size({1600,900});app->set_meta("assembly_category",String("tank"));if(app->has_meta("assembly_engine_subcategory"))app->remove_meta("assembly_engine_subcategory");app->set_meta("assembly_fit_pending",false);app->set_meta("assembly_palette_scroll_engine_chemical",0);app->set_meta("assembly_palette_scroll_engine_ntr",0);app->set_meta("assembly_palette_scroll_tank",0);app->design_scale=60;app->design_pan={};app->rebuild();layout(app);
        auto press_category=[&](const String& category){const bool subcategory=category=="engine-chemical"||category=="engine-ntr"||category=="engine-fusion";const String node=(subcategory?String("AssemblyEngineSubcategory_"):String("AssemblyCategory_"))+category;String expected=category;if(category=="engine")expected=String(app->get_meta("assembly_engine_subcategory",String("engine-chemical")));auto* button=Object::cast_to<Button>(app->screen->find_child(node,true,false));require(button,"actual main or engine-subcategory button is present");button->emit_signal("pressed");layout(app);require(String(app->get_meta("assembly_category"))==expected,"real pressed signal routes to the requested main/subcategory library");auto* active=Object::cast_to<Button>(app->screen->find_child(node,true,false));require(active&&active->is_pressed(),"rebuilt native button shows the selected main/subcategory");};
        press_category("engine");require(String(app->get_meta("assembly_category"))=="engine-chemical","the single engine main entry defaults to chemical engines");
        auto inspect_engine_group=[&](const char* category,int expected,bool nuclear){const auto snapshot=palette_snapshot(app,"native:engine-library");require(text(snapshot,"category")==category&&snapshot["tileCount"]==expected,"engine family shows its complete expected production catalogue");for(const auto& id:snapshot["visibleTypeIds"]){const auto& definition=app->catalog->parts.at(id.get<std::string>());require(text(definition,"category")=="engine","library grouping preserves the physical engine category");require(!text(definition,nuclear?"ntrVariant":"chemicalVariant").empty()&&text(definition,nuclear?"chemicalVariant":"ntrVariant").empty(),"engine family never mixes the other model family");}auto* main=Object::cast_to<Button>(app->screen->find_child("AssemblyCategory_engine",true,false));require(main&&main->get_text()==String::utf8("发动机")&&main->is_pressed(),"one selected engine entry remains in the main rail");require(snapshot["mainButtons"].size()==8&&snapshot["engineSubcategoryButtons"].size()==3,"three engine types are subfilters inside the library, with seven part categories and one decal library");require(!app->screen->find_child("AssemblyCategory_engine-chemical",true,false)&&!app->screen->find_child("AssemblyCategory_engine-ntr",true,false),"neither engine family appears as a separate main-rail entry");return snapshot;};
        const auto chemical=inspect_engine_group("engine-chemical",10,false);require(text(chemical,"header")=="化学燃料发动机 · 10","chemical library header is read from its actual native label");
        auto* scroll=palette(app);require(scroll&&bar(scroll),"actual engine library has a native scrollbar");require(!bool(scroll->get_meta("restore_pending",true)),"restoration waits for and completes actual container layout");
        const int target=int(bar(scroll)->get_max()-bar(scroll)->get_page());require(target>100,"engine catalogue has a real scrollable extent");scroll->set_v_scroll(target);layout(app);const int before=scroll->get_v_scroll();require(before==target&&int(app->get_meta("assembly_palette_scroll_engine_chemical",-1))==before,"native scrollbar changes persist the chemical category offset");
        auto* grid=app->screen->find_child("AssemblyPaletteTiles",true,false);auto* source=Object::cast_to<Button>(grid->get_child(grid->get_child_count()-1));require(source,"last visible engine tile exists");const String type=source->get_meta("assembly_palette_type");const auto part_count=app->editor->blueprint["parts"].size();const auto old_rebuild=app->rebuild_count;
        const Vector2 start=source->get_global_position()+Vector2(8,8),drop=app->canvas->get_global_position()+app->canvas->get_size()*.5+Vector2(120,50);
        Ref<InputEventMouseButton> pointer;pointer.instantiate();pointer->set_button_index(MOUSE_BUTTON_LEFT);pointer->set_pressed(true);pointer->set_position({8,8});pointer->set_global_position(start);source->emit_signal("gui_input",pointer);pointer->set_pressed(false);pointer->set_position(drop-source->get_global_position());pointer->set_global_position(drop);source->emit_signal("gui_input",pointer);layout(app);
        require(app->editor->blueprint["parts"].size()==part_count+1&&app->rebuild_count>old_rebuild,"real tile press/drop creates a part and rebuilds the assembly view");require(app->editor->selection.size()==1,"drop selects its newly placed part");bool placed=false;for(const auto& part:app->editor->blueprint["parts"])if(text(part,"id")==app->editor->selection[0].get<std::string>())placed=text(part,"typeId")==std::string(type.utf8().get_data());require(placed,"real placement keeps the selected catalogue type");require(palette(app)!=scroll&&palette(app)->get_v_scroll()==before,"replacement palette preserves the scrolled position after actual drop");
        app->rebuild();layout(app);require(palette(app)->get_v_scroll()==before,"same-category rebuild also preserves the offset");const auto selection=app->editor->selection;
        press_category("engine-ntr");const auto nuclear=inspect_engine_group("engine-ntr",11,true);require(text(nuclear,"header")=="核热发动机 · 11"&&palette(app)->get_v_scroll()==0,"nuclear library starts at its own top with its actual distinct header");require(tile(app,text(nuclear,"previewTypeId")),"switching the category selects a preview that actually belongs to that library");require(app->editor->selection==selection,"switching libraries preserves the placed-part selection");
        const int nuclear_target=int(bar(palette(app))->get_max()-bar(palette(app))->get_page());require(nuclear_target>100,"nuclear catalogue has an independent real scrollable extent");palette(app)->set_v_scroll(nuclear_target);layout(app);const int nuclear_before=palette(app)->get_v_scroll();require(int(app->get_meta("assembly_palette_scroll_engine_ntr",-1))==nuclear_before,"nuclear scroll signals persist to their own key");
        press_category("engine-chemical");require(palette(app)->get_v_scroll()==before,"returning to chemical engines restores its prior offset");require(tile(app,std::string(String(app->get_meta("assembly_preview_type")).utf8().get_data())),"returning to chemical engines also switches its actual catalogue preview");press_category("tank");require(palette(app)->get_v_scroll()==0,"an unvisited non-engine category begins at its own top");press_category("engine");require(String(app->get_meta("assembly_category"))=="engine-chemical"&&palette(app)->get_v_scroll()==before,"the engine main button restores the last chemical subcategory and its offset");press_category("engine-ntr");require(palette(app)->get_v_scroll()==nuclear_before,"nuclear offset survives visiting both chemical and non-engine libraries");press_category("tank");press_category("engine");require(String(app->get_meta("assembly_category"))=="engine-ntr"&&palette(app)->get_v_scroll()==nuclear_before,"the same single engine main button also restores the last nuclear subcategory and offset");
        press_category("engine-fusion");
        const auto concepts=palette_snapshot(app,"native:fusion-library");
        require(concepts.at("tileCount")==3&&text(concepts,"header")=="概念型引擎 · 3","three concept drives have their own subfilter");
        for(const auto& id:concepts.at("visibleTypeIds"))require(app->catalog->parts.at(id.get<std::string>()).contains("fusionVariant"),"fusion library excludes other engine families");
        press_category("tank");
        for(const auto* id:{"tank-sphere-small","tank-sphere-medium","tank-sphere-large"})require(tile(app,id),"spherical tanks are available from the fuel library");
        press_category("engine");press_category("engine-ntr");
        app->set_size({960,540});app->rebuild();layout(app);const auto compact=palette_snapshot(app,"native:compact-engine-library");require(text(compact["mainButtons"][6],"node")=="AssemblyCategory_sensor"&&text(compact["mainButtons"][7],"node")=="AssemblyDecalToggle","decal library follows communications in the category rail");require(compact["mainButtons"].size()==8&&compact["engineSubcategoryButtons"].size()==3,"compact layout retains one engine main entry and exactly three internal subfilters");for(const auto& entry:compact["mainButtons"]){require(flag(entry,"withinRail")&&flag(entry,"wrap"),"compact main-category controls fit inside their actual rail");}for(const auto& entry:compact["engineSubcategoryButtons"]){require(flag(entry,"withinGroup")&&flag(entry,"withinLibraryWidth")&&flag(entry,"captionFits")&&flag(entry,"wrap"),"long engine subfilter names wrap within the library rather than expanding the main rail");}require(text(compact["engineSubcategoryButtons"][0],"text")=="化学燃料发动机"&&text(compact["engineSubcategoryButtons"][1],"text")=="核热发动机","internal subfilter captions retain both complete engine-family names");auto* long_tile=tile(app,"engine-ntr-h2-hot-radiator-9m");require(long_tile,"long production NTR name has a real compact-window card");
        auto inspect=[&](Button* card,bool must_wrap){
            auto* caption=Object::cast_to<Label>(card->find_child("AssemblyPaletteCaption",true,false));
            auto* content=Object::cast_to<Control>(card->find_child("AssemblyPaletteCardContent",true,false));
            auto* size_line=Object::cast_to<Label>(card->find_child("AssemblyPaletteDimensions",true,false));
            require(caption&&content,"card separates preview and caption in its own layout");
            const auto bounds=card->get_global_rect();
            auto check_line=[&](Label* line){
                require(line->get_autowrap_mode()==TextServer::AUTOWRAP_WORD_SMART,"card uses smart word wrapping");
                require(line->get_visible_line_count()==line->get_line_count(),"all wrapped lines stay visible");
                const auto rect=line->get_global_rect();
                require(rect.position.x>=bounds.position.x&&rect.get_end().x<=bounds.get_end().x+.1&&rect.position.y>=bounds.position.y&&rect.get_end().y<=bounds.get_end().y+.1,"wrapped text stays fully inside its card");
            };
            check_line(caption);
            if(must_wrap)require(caption->get_line_count()>1,"long name shapes to multiple lines at actual card width");
            require(content->get_child_count()==(size_line?3:2),"each tile has a thumbnail, a name, and optionally its fixed dimensions");
            auto* thumbnail=Object::cast_to<Control>(content->get_child(0));
            require(thumbnail&&thumbnail->get_global_rect().get_end().y<=caption->get_global_rect().position.y,"name never overlaps the graphic area");
            if(size_line){
                check_line(size_line);
                require(caption->get_global_rect().get_end().y<=size_line->get_global_rect().position.y,"size stays below the caption");
            }
            return caption;
        };
        auto* caption=inspect(long_tile,true);caption->set_text(String::utf8("超长型号名称：高温反应堆自带双翼散热板液氢发动机 · LongUnbrokenEngineModelDesignation12345678901234567890"));layout(app);inspect(long_tile,true);require(long_tile->get_size().y>112,"very long mixed-language model name grows its card rather than clipping or escaping");
        require(apply_assembly_palette_fixture(*app,"fixture:dev21-palette-thermal"),"thermal verification opens its actual category fixture");layout(app);const auto thermal=assembly_palette_capture_state(app);
        require(text(thermal,"category")=="thermal"&&thermal["tileCount"]==1&&thermal["visibleTypeIds"]==Json::array({"radiator-panel"}),"thermal library has exactly one real adjustable radiator tile");require(tile(app,"radiator-panel")&&!tile(app,"radiator-fixed")&&!tile(app,"radiator-retractable"),"duplicate fixed and retractable radiator entries are absent from the native library");
        require(apply_assembly_palette_fixture(*app,"fixture:dev21-palette-power"),"power verification opens its actual category fixture");layout(app);const auto power=assembly_palette_capture_state(app);require(text(power,"category")=="power","capture category is read from the actual selected library");int batteries=0;for(const auto& id:power["visibleTypeIds"])if(id.get<std::string>().rfind("battery-",0)==0)++batteries;
        require(batteries==1&&tile(app,"battery-5kwh")&&!tile(app,"battery-large"),"power library contains only the new reference-based 5kWh battery tile");require(!app->catalog->parts.contains("radiator-fixed")&&!app->catalog->parts.contains("radiator-retractable")&&!app->catalog->parts.contains("battery-small")&&!app->catalog->parts.contains("battery-large"),"retired palette entries are deleted from the catalogue");
        for(const auto* id:{"tank-sphere-small","tank-sphere-medium","tank-sphere-large"}){
            auto sphere=app->catalog->default_part(id,"p-sphere");
            app->editor->set_blueprint({{"name","Cryogenic check"},{"rootId","p-sphere"},{"parts",Json::array({sphere})}});
            app->editor->select("p-sphere");
            app->set_meta("assembly_category",String("tank"));app->rebuild();layout(app);
            auto* choice=Object::cast_to<OptionButton>(app->screen->find_child("AssemblyChoice_fuelId",true,false));
            require(choice&&choice->get_item_count()==2,"sphere offers only two cryogens");
            const double diameter=number(app->catalog->parts.at(id),"width");
            const double volume=.9*PI*diameter*diameter*diameter/6.;
            require(std::abs(number(sphere,"fuelKg")-volume*163.83)<1.e-6,"default sphere has correct usable deuterium volume");
            choice->emit_signal("item_selected",1);
            const auto restored=app->catalog->normalize_blueprint(Json::parse(app->editor->blueprint.dump()));
            const auto& filled=restored.at("parts").at(0);
            require(text(filled,"fuelId")=="liquid-helium3"&&std::abs(number(filled,"fuelKg")-volume*59.)<1.e-6,"selecting helium changes loaded mass and survives blueprint round trip");
            const auto costs=app->catalog->cost_estimate(restored.at("parts"));
            require(number(costs,"coreUSD")==number(app->catalog->parts.at(id),"baseCostUSD")&&std::abs(number(costs,"fuelUSD")/number(filled,"fuelKg")-2000000.)<.01,"sphere price and actual fill are charged separately");
        }
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());
        app->editor->add_part("probe-1u",-43,0);
        app->design_scale=3;app->design_pan={};
        app->set_meta("assembly_surface_snap",false);
        app->set_meta("assembly_grid_step",.25);
        app->rebuild();layout(app);
        press_category("components");
        struct StructureCase {const char* type; double width, height; double mass=0; int hp=0;};
        constexpr StructureCase giant_pairs[]={
            {"structural-giant-pinch",36,84.*19.25/91.,12000,1600},
            {"structural-adapter-pinch",18,84.*19.25/91.,6000,1000},
            {"structural-giant-titan",54,76.*256./726.,27000,2400},
            {"structural-adapter-titan",27,76.*256./726.,13500,1500},
            {"structural-giant-bronto",108,81,108000,4800},
            {"structural-adapter-bronto",54,81,54000,3000},
            {"structural-adapter-bronto-titan",72,81,72000,4100},
            {"structural-adapter-bronto-pinch",84,81,79000,4350},
            {"structural-adapter-titan-pinch",24,76.*256./726.,12300,1560},
            {"structural-adapter-l-m",4.5,4,199,300},
            {"structural-adapter-l-s",6,4,235,360},
            {"structural-adapter-m-s",2.25,2,49,145}
        };
        constexpr StructureCase trusses[]={
            {"structural-tube-frame-s",1.5,2.5,28,83},
            {"structural-tube-frame",3,5,112,165},
            {"structural-tube-frame-l",6,10,448,330},
            {"structural-square-truss-s",1.5,1.5,21.5,75},
            {"structural-square-truss",3,3,86,150},
            {"structural-square-truss-l",6,6,344,300},
            {"structural-steel-girder-s",1,1.5,31.25,100},
            {"structural-steel-girder",2,3,125,200},
            {"structural-steel-girder-l",4,6,500,400},
            {"structural-steel-girder-xl-s",1,4.5,93.75,225},
            {"structural-steel-girder-xl",2,9,375,450},
            {"structural-steel-girder-xl-l",4,18,1500,900}
        };
        constexpr StructureCase separators[]={
            {"structural-radial-s",1.2,.36}, {"structural-radial-m",2.4,.6},
            {"structural-radial-l",4.8,1},
            {"structural-decoupler-s",.3,1.5}, {"structural-decoupler-m",.5,3},
            {"structural-decoupler-l",.8,6}
        };
        constexpr StructureCase legacy[]={
            {"structural-radial-pinch",9,1.8}, {"structural-radial-titan",15,3},
            {"structural-radial-bronto",30,6}, {"structural-decoupler-pinch",2,84.*19.25/91.},
            {"structural-decoupler-titan",3,76.*256./726.}, {"structural-decoupler-bronto",6,81}
        };
        for(const auto& spec:trusses)require(tile(app,spec.type),"each frame and girder appears in All Components");
        for(const auto& spec:giant_pairs)require(tile(app,spec.type),"each main truss and adapter appears in All Components");
        for(const auto& spec:separators)require(tile(app,spec.type),"each separation part appears in All Components");
        for(const auto& spec:legacy){
            require(!tile(app,spec.type),"All Components excludes legacy separators");
            const auto old=app->catalog->default_part(spec.type,"p-old");
            const auto saved=app->catalog->normalize_blueprint({{"rootId","p-old"},{"parts",Json::array({old})}});
            const auto& restored=saved.at("parts").at(0);
            const auto& def=app->catalog->definition(restored);
            require(text(restored,"typeId")==spec.type&&std::abs(number(def,"width")-spec.width)<1e-9&&
                    std::abs(number(def,"height")-spec.height)<1e-9,"legacy blueprints preserve their original separator and size");
        }
        auto* structural=Object::cast_to<Button>(app->screen->find_child("AssemblyComponentSubcategory_structure",true,false));
        require(structural,"Components offers a Structure filter");
        structural->emit_signal("pressed");layout(app);
        require(String(app->get_meta("assembly_category"))=="structure"&&tile(app,"armor-frame")&&tile(app,"structural-side-plate")&&!tile(app,"tank-small"),"Structure keeps the original armor parts and excludes tanks");
        const auto structural_ids=palette_snapshot(app,"native:structure").at("visibleTypeIds");
        for(const auto& spec:legacy)require(!tile(app,spec.type),"Structure excludes legacy separators");
        size_t pair_index=0;
        for(const auto& spec:giant_pairs)require(structural_ids.at(pair_index++)==spec.type,"main trusses and matching adapters lead the Structure library in pairs");
        Json separation_ids=Json::array();
        for(const auto& spec:separators){
            require(structural_ids.at(pair_index++)==spec.type,"main truss pairs are followed by three radial and three axial parts");
            const auto& def=app->catalog->parts.at(spec.type);
            const auto* mode=separation_ids.size()<3?"radial":"axial";
            require(text(def,"category")=="structure"&&text(def,"separationMode")==mode,"radial S/M/L lead the list, followed by axial S/M/L");
            separation_ids.push_back(spec.type);
        }
        auto inspect_structure=[&](const StructureCase& spec){
            auto* card=tile(app,spec.type);
            require(card,"structural component appears in the palette");
            const auto& def=app->catalog->parts.at(spec.type);
            require(inspect(card,false)->get_text()==app->tr_text(text(def,"name")),"structural caption fits in the compact palette");
            auto* size_line=Object::cast_to<Label>(card->find_child("AssemblyPaletteDimensions",true,false));
            auto metres=[](double value){
                if(value==84.*19.25/91.)return String("17.77");
                if(value==76.*256./726.)return String("26.8");
                if(value==.36)return String("0.36");
                if(value==2.25)return String("2.25");
                return String::num(value,value==int(value)?0:1);
            };
            const auto expected=metres(spec.width)+String::utf8(" × ")+metres(spec.height)+" m";
            require(size_line&&size_line->get_text()==expected,"size line reports the component dimensions in metres");
            return card;
        };
        auto drop_structure=[&](const StructureCase& spec,double& left_edge){
            const char* id=spec.type;
            auto* card=inspect_structure(spec);
            palette(app)->ensure_control_visible(card);
            const auto& def=app->catalog->parts.at(id);
            require(std::abs(number(def,"width")-spec.width)<1e-10&&std::abs(number(def,"height")-spec.height)<1e-10,"structural component dimensions match the catalogue");
            if(spec.mass>0)require(number(def,"dryMassKg")==spec.mass&&number(def,"hp")==spec.hp,"truss mass and durability match the catalogue");
            for(auto key:{"name","description"}){
                const auto& translation=app->catalog->locales.at(text(def,key));
                require(translation.is_array()&&translation.size()==2&&!translation.at(0).empty()&&!translation.at(1).empty(),"structural component has English and Russian translations");
            }
            card->emit_signal("mouse_entered");
            require(String(app->get_meta("assembly_preview_type"))==String::utf8(id)&&card->get_tooltip_text().contains(app->tr_text(text(def,"description"))),"hover previews the correct frame and its mount information");
            const auto count=app->editor->blueprint["parts"].size();
            // The cursor and the grid follow mass, which is offset on tapered frames.
            const auto offset=assembly_part_center(*app->catalog,app->catalog->default_part(id,"p-check")).x;
            const bool horizontal=std::string(id).find("structural-steel-girder")==0||
                                  std::string(id).find("structural-tube-frame")==0;
            const double dx=horizontal?spec.height:spec.width,dy=horizontal?spec.width:spec.height;
            const double drop_x=std::round((left_edge+dx*.5+offset)*4.)*.25;
            const auto target_pos=app->canvas->get_global_rect().get_center()+Vector2(drop_x*app->design_scale,0);
            const Vector2 half(float(dx*app->design_scale*.5),float(dy*app->design_scale*.5));
            require(app->canvas->get_global_rect().has_point(target_pos-half)&&app->canvas->get_global_rect().has_point(target_pos+half),"full frame fits the compact assembly viewport");
            pointer->set_position({8,8});pointer->set_global_position(card->get_global_position()+Vector2(8,8));pointer->set_pressed(true);
            card->emit_signal("gui_input",pointer);
            pointer->set_position(target_pos-card->get_global_position());pointer->set_global_position(target_pos);pointer->set_pressed(false);
            card->emit_signal("gui_input",pointer);layout(app);
            const auto& parts=app->editor->blueprint.at("parts");
            require(parts.size()==count+1&&text(parts.back(),"typeId")==id&&app->editor->selection==Json::array({parts.back().at("id")}),"drop places and selects one standalone frame without a tank");
            require(std::abs(number(parts.back(),"x")+offset-drop_x)<.01,
                    std::string(id)+" drops with center of mass on the requested grid point");
            require(std::abs(number(parts.back(),"angle")-(horizontal?PI/2:0.))<1e-8,
                    std::string(id)+" initial palette orientation");
            left_edge+=dx+1.;
            require(app->property_angle&&!app->property_width&&!app->property_height,"structural component allows rotation and keeps its fixed dimensions");
            const auto* dimensions=def.contains("separationMode")?"AssemblySeparatorDimensions":"AssemblyTrussDimensions";
            require(app->screen->find_child(dimensions,true,false),"structural inspector displays fixed dimensions");
            require(!app->screen->find_child("AssemblyArmorSection",true,false)&&!app->screen->find_child("AssemblyFrameStyle",true,false)&&!app->screen->find_child("AssemblyChoice_fuelId",true,false),"structural components expose no armor or tank controls");
        };
        double left_edge=-39.; // Rotated lengths and eleven 1 m gaps.
        for(const auto& spec:trusses)drop_structure(spec,left_edge);
        // A separate, zoomed-out assembly keeps even the largest adapter on screen.
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());
        app->editor->add_part("probe-1u",-260,0);
        app->design_scale=.60;app->design_pan={};
        app->rebuild();layout(app);
        left_edge=-252.; // Main trusses and all terminal and transition adapters.
        for(const auto& spec:giant_pairs)drop_structure(spec,left_edge);
        for(const char* locale:{"en","ru"}){
            app->language=locale;
            app->rebuild();layout(app);
            for(const auto& spec:trusses)inspect_structure(spec);
            for(const auto& spec:giant_pairs)inspect_structure(spec);
        }
        app->language=original_language;
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());
        app->editor->add_part("probe-1u",-10,0);
        app->design_scale=15;app->design_pan={};
        app->rebuild();layout(app);
        auto separator_tab=[&](){
            return Object::cast_to<Button>(app->screen->find_child("AssemblyComponentSubcategory_separator",true,false));
        };
        auto* filter=separator_tab();
        require(filter,"Components includes a separator subfilter");
        palette(app)->ensure_control_visible(filter);
        filter->emit_signal("pressed");layout(app);
        auto check_separator_rows=[&](){
            auto* active=separator_tab();
            require(active&&active->is_pressed()&&active->get_text()==app->tr_text("分离器"),"localized separator subfilter stays active");
            const auto snapshot=palette_snapshot(app,"native:separator");
            require(text(snapshot,"category")=="separator"&&snapshot.at("visibleTypeIds")==separation_ids,"separator subfilter shows exactly the standard six parts");
            for(size_t i=0;i<separation_ids.size();i+=2){
                const auto left=inspect_structure(separators[i])->get_global_rect();
                const auto right=inspect_structure(separators[i+1])->get_global_rect();
                require(left.get_end().x<=right.position.x&&std::abs(left.position.y-right.position.y)<.1,"radial and axial separator rows each have two aligned columns");
            }
        };
        check_separator_rows();
        left_edge=-7.5; // 10 m of standard separators and five 1 m gaps.
        for(const auto& spec:separators)drop_structure(spec,left_edge);
        for(const char* locale:{"en","ru"}){
            app->language=locale;
            app->rebuild();layout(app);
            check_separator_rows();
        }
        restore();return {{"passed",true},{"assertions",assertions},{"scope","Engine subfilters and scroll restoration, compact wrapped cards, drag and drop, radiator, battery, cryogenic tanks, 24 trusses, six standard separators, six legacy blueprint sizes, localized subfilter and fixed dimensions"}};
    }catch(...){restore();throw;}
}
bool apply_assembly_palette_fixture(MoonFlightApp& app,const String& command){
    if(command.begins_with("fixture:fusion-")){
        const bool tanks=command=="fixture:fusion-tanks";
        Json parts=Json::array();
        auto add=[&](std::string type,double x,double y){
            auto part=app.catalog->default_part(type,"p-"+type,x,y);
            parts.push_back(part);
        };
        if(command.begins_with("fixture:fusion-flight")){
            const char* engine=command.ends_with("titan")?"engine-daedalus-titan":command.ends_with("pinch")?"engine-z-pinch":"engine-daedalus-bronto";
            add(engine,0,0);
            const auto& spec=app.catalog->parts.at(engine);
            const double nose=number(spec,"width")*.5;
            add("tank-sphere-small",nose+5,0);
            add("tank-sphere-medium",nose+25,0);
            parts[2]["fuelId"]="liquid-helium3";
            parts[2]["fuelKg"]=number(app.catalog->definition(parts[2]),"capacityKg");
            add("crew-cabin-long",nose+43,0);
            add("battery-5kwh",nose+46+1.845*.5,0);
            app.editor->set_blueprint({{"name",text(spec,"name")+" · 双工质推进"},{"rootId",parts[3]["id"]},{"parts",parts}});
            app.sim->reset(app.editor->blueprint,false);
            auto* ship=app.sim->player();
            if(!ship||app.sim->ships.size()!=1||!app.sim->controllable(*ship))throw std::runtime_error("Fusion gallery ship is disconnected");
            ship->state=circular_state("earth",400,0);ship->state.theta=0;ship->hold_angle=0;
            app.sim->engine_latched=true;app.sim->throttle=1;app.sim->paused=false;
            app.sim->advance(.1);app.sim->paused=true;
            if(std::abs(number(ship->runtime,"lastThrustN")-number(spec,"thrustN"))>1.||ship->runtime.at("lastEngineJets").size()!=1)throw std::runtime_error("Missing operating fusion drive");
            app.page="flight";app.started=true;app.map_view=false;app.flight_drawer="";
            const double visibleTail=fusion_outlet_radius(spec)*9.;
            app.ship_scale=std::min((app.get_size().y-300.)/number(spec,"height"),(app.get_size().x-440.)/(2*nose+48+visibleTail));
            const auto com=ship->stats.at("com");
            app.camera={(48-visibleTail)*.5-number(com,"x"),-number(com,"y")};
            if(command.contains("-close")){
                const double diameter=2.*fusion_outlet_radius(spec);
                app.ship_scale=app.get_size().y/(2.5*diameter);
                app.camera.x=-nose-number(com,"x")+(command.ends_with("pinch")?.48:-.46)*diameter;
            }
            app.rebuild();
            app.set_meta("fixture_verification",String::utf8(Json{{"case","fusion-flight"},{"thrustN",ship->runtime.at("lastThrustN")},{"massFlowKgS",ship->runtime.at("lastMassFlowKgS")},{"engineJets",ship->runtime.at("lastEngineJets")}}.dump().c_str()));
            return true;
        }
        if(tanks){
            add("tank-sphere-small",-62,0);
            add("tank-sphere-medium",-34,0);
            add("tank-sphere-large",24,0);
            parts[1]["fuelId"]="liquid-helium3";
            parts[1]["fuelKg"]=number(app.catalog->definition(parts[1]),"capacityKg");
        }else if(command=="fixture:fusion-drives"){
            add("engine-daedalus-bronto",-142,0);
            add("engine-daedalus-titan",-15,0);
            add("engine-z-pinch",115,0);
            parts[2]["angle"]=PI/2;
        }else if(command=="fixture:fusion-bronto")add("engine-daedalus-bronto",0,0);
        else if(command=="fixture:fusion-titan")add("engine-daedalus-titan",0,0);
        else if(command=="fixture:fusion-pinch")add("engine-z-pinch",0,0);
        else return false;
        app.editor->set_blueprint({{"name",tanks?"低温球形储罐":"概念型引擎"},{"rootId",parts[0]["id"]},{"parts",parts}});
        app.editor->selection=Json::array();
        if(tanks)app.editor->select(text(parts[1],"id"));
        app.page="assembly";
        app.set_meta("assembly_category",String(tanks?"tank":"engine-fusion"));
        app.set_meta("assembly_external_view",true);
        app.set_meta("assembly_fit_pending",true);
        app.rebuild();
        if(!tanks)app.assembly_palette_hover(String::utf8(text(parts[0],"typeId").c_str()));
        app.set_meta("fixture_verification",String::utf8(Json{{"case",std::string(command.utf8().get_data())},{"parts",parts}}.dump().c_str()));
        return true;
    }
    const bool engine_library=command=="fixture:dev23-palette-chemical"||command=="fixture:dev23-palette-chemical-scrolled"||command=="fixture:dev23-palette-ntr"||command=="fixture:dev23-palette-ntr-scrolled";
    if(!engine_library&&command!="fixture:dev21-palette"&&command!="fixture:dev21-palette-scrolled"&&command!="fixture:dev21-palette-thermal"&&command!="fixture:dev21-palette-power")return false;
    const String category=command.ends_with("-thermal")?String("thermal"):command.ends_with("-power")?String("power"):command.contains("palette-ntr")?String("engine-ntr"):String("engine-chemical");
    app.page="assembly";app.set_meta("assembly_palette_fixture_command",command);app.set_meta("assembly_category",category);app.set_meta("assembly_palette_scroll_"+category.replace("-","_"),command.ends_with("scrolled")?420:0);app.set_meta("assembly_fit_pending",false);app.rebuild();
    auto* scroll=palette(&app);scroll->connect("sort_children",callable_mp_static(&queue_palette_fixture_record).bind(&app,command));bar(scroll)->connect("value_changed",callable_mp_static(&palette_fixture_scrolled).bind(&app,command));queue_palette_fixture_record(&app,command);return true;
}
Json assembly_palette_capture_state(MoonFlightApp* app){
    // Explicit capture reads the final live tree after startup prewarming has
    // replaced controls. It neither sets layout nor substitutes expected values.
    if(!app->has_meta("assembly_palette_fixture_command"))return Json::object();
    return palette_snapshot(app,String(app->get_meta("assembly_palette_fixture_command")));
}
}
