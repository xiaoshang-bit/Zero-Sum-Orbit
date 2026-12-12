#include "vls_loadout_ui_selftest.hpp"
#include "godot/app.hpp"
#include "core/kkv.hpp"
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
Json vls_loadout_ui_self_test(MoonFlightApp* app){
    int checks=0;auto check=[&](bool value,const char* why){++checks;if(!value)throw std::runtime_error(std::string("VLS loadout UI: ")+why);};
    auto old_editor=std::move(app->editor);const auto old_page=app->page,old_message=app->message;const auto old_pan=app->design_pan;const auto old_size=app->get_size(),old_layout=app->layout_size;const double old_scale=app->design_scale;const bool old_refreshing=app->refreshing;
    Dictionary metadata;for(auto key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app->get_meta(key);
    auto restore=[&]{app->editor=std::move(old_editor);app->page=old_page;app->message=old_message;app->design_pan=old_pan;app->design_scale=old_scale;app->set_size(old_size);for(auto key:app->get_meta_list())app->remove_meta(key);for(auto key:metadata.keys())app->set_meta(key,metadata[key]);app->rebuild();app->layout_size=old_layout;app->refreshing=old_refreshing;};
    auto picker=[&](const char* name){return Object::cast_to<OptionButton>(app->screen->find_child(name,true,false));};
    auto current=[&]()->Json{return app->editor->blueprint.at("parts").at(0);};
    auto ids=[&](const char* key){const auto raw=String(app->get_meta(String("assembly_values_")+key,String("[]")));return Json::parse(std::string(raw.utf8().get_data()));};
    Json models=Json::array();
    try{
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());app->page="assembly";app->set_size({1600,900});app->set_meta("assembly_fit_pending",false);app->set_meta("assembly_category",String("weapons"));app->set_meta("assembly_budget_open",false);
        for(const char* type:{"vls-small","vls-basic","vls-large-side"}){
            auto p=app->catalog->default_part(type,"p-native-vls");app->editor->set_blueprint({{"rootId",p["id"]},{"parts",Json::array({p})}});app->editor->select(text(p,"id"));app->rebuild();
            const Json allowed=std::string(type)=="vls-small"?Json::array({"small"}):std::string(type)=="vls-basic"?Json::array({"basic","large"}):Json::array({"small","basic","large"});
            check(ids("kkvSizeId")==allowed,"size choices match the hard launcher compatibility matrix");
            for(int i=0;i<int(allowed.size());++i){
                auto* size=picker("AssemblyChoice_kkvSizeId");check(size&&size->get_item_count()==int(allowed.size()),"actual size selector exposes only permitted sizes");size->select(i);size->emit_signal("item_selected",i);
                check(text(current(),"kkvSizeId")==allowed.at(i).get<std::string>(),"native size signal edits the real loadout");app->rebuild();
                for(int payload=0;payload<4;++payload){
                    auto* choice=picker("AssemblyChoice_kkvWarheadId");const auto keys=ids("kkvWarheadId");check(choice&&choice->get_item_count()==4&&keys==Json::array({"kinetic","he","fragment","nuclear"}),"all four requested payload choices exist for every size");
                    choice->select(payload);choice->emit_signal("item_selected",payload);const auto state=current();check(text(state,"kkvWarheadId")==keys.at(payload).get<std::string>(),"native payload signal edits the actual painted loadout");const auto spec=kkv_spec(*app->catalog,state);check(number(spec,"massKg")>0&&number(spec,"dvMS")>0,"selected size and payload resolve to finite physical specification");app->rebuild();
                }
            }
            const auto before=current();auto* count=Object::cast_to<SpinBox>(app->screen->find_child("AssemblyVlsModuleCount",true,false));check(count!=nullptr,"native module count control is present");count->set_value(3);app->rebuild();
            check(number(current(),"cellCount")==3&&number(app->catalog->definition(current()),"capacityRounds")==3,"actual module signal rebuilds three real single-round cells");
            auto* ammo=Object::cast_to<SpinBox>(app->screen->find_child("AssemblyVlsAmmo",true,false));check(ammo&&ammo->get_max()==3,"ammo control follows installed cell capacity");ammo->set_value(2);app->rebuild();check(number(current(),"ammo")==2&&current()["ammoSlots"]==Json::array({true,true,false}),"native ammo signal resolves exact occupied cells");
            app->editor->undo();check(number(current(),"ammo")==number(before,"ammo"),"undo restores previous ammunition inventory");app->editor->redo();check(number(current(),"ammo")==2,"redo restores exact occupied cell configuration");
            models.push_back({{"typeId",type},{"allowedSizes",allowed},{"payloads",4},{"moduleCount",3},{"loadedRounds",2}});
        }
        restore();return {{"passed",true},{"assertions",checks},{"models",models},{"scope","actual native size, payload, module and ammunition signals; compatibility matrix, physical spec resolution, occupied slots and undo/redo; no pixel or flight-input claim"}};
    }catch(...){restore();throw;}
}
}
