#include "editing.hpp"
#include "assembly_part.hpp"
#include "part_limits.hpp"
#include "assembly_placement.hpp"
#include "tank_materials.hpp"
#include "crew_model.hpp"
#include "armor_frame.hpp"
#include "panels.hpp"
#include "surface_attachment.hpp"
#include <regex>
#include <stdexcept>

namespace moonflight {
namespace {
Json reflected(Json p,const std::string& axis,Vec2d origin={}) {
    if(axis!="x"&&axis!="y")throw std::invalid_argument("Mirror axis must be x or y");
    p[axis=="x"?"y":"x"]=2*(axis=="x"?origin.y:origin.x)-number(p,axis=="x"?"y":"x");
    p["angle"]=wrap_angle(axis=="x"?-number(p,"angle"):PI-number(p,"angle"));
    if(flag(p,"mirrored"))p.erase("mirrored");else p["mirrored"]=true;
    return p;
}
void clear_pair(Json& p){p.erase("mirrorPairId");p.erase("mirrorAxis");}
bool has_id(const Json& ids,const std::string& id){return std::find(ids.begin(),ids.end(),Json(id))!=ids.end();}
}
BlueprintEditor::BlueprintEditor(Catalog* c):catalog(c){if(!c)throw std::invalid_argument("Catalog is required");blueprint={{"format","orbital-flight-blueprint"},{"version",5},{"name","Custom spacecraft"},{"rootId",""},{"parts",Json::array()}};}
BlueprintEditor::Snapshot BlueprintEditor::snapshot()const{return {blueprint,selection,mirror_enabled_,mirror_axis_};}
void BlueprintEditor::restore(const Snapshot& s){blueprint=s.blueprint;selection=s.selection;mirror_enabled_=s.mirrored;mirror_axis_=s.axis;++revision_;}
void BlueprintEditor::normalize_draft(){
    if(!blueprint.contains("parts")||!blueprint["parts"].is_array())throw std::invalid_argument("Blueprint parts must be an array");
    if(blueprint["parts"].empty()){blueprint["rootId"]="";selection=Json::array();return;}
    blueprint=catalog->normalize_blueprint(blueprint);
    refresh_surface_attachments(*catalog,blueprint["parts"]);
    Json kept=Json::array();for(const auto& id:selection)for(const auto& p:blueprint["parts"])if(p["id"]==id){kept.push_back(id);break;}selection=kept;
}
void BlueprintEditor::transact(const std::function<void()>& fn,bool mirrors,bool surfaces){
    const auto before=snapshot();try{const auto seats=surfaces?capture_surface_attachments(*catalog,before.blueprint.at("parts")):Json::object();fn();if(mirrors)sync_mirrors();if(surfaces)follow_surface_attachments(*catalog,before.blueprint.at("parts"),blueprint["parts"],seats);normalize_draft();}catch(...){restore(before);throw;}
    if(before.blueprint!=blueprint||before.mirrored!=mirror_enabled_||before.axis!=mirror_axis_)++revision_;
    if(!edit_before_&&(before.blueprint!=blueprint||before.mirrored!=mirror_enabled_||before.axis!=mirror_axis_)){past_.push_back(before);if(past_.size()>50)past_.erase(past_.begin());future_.clear();}
}
void BlueprintEditor::begin_edit(){if(edit_before_)return;end_placement_drag(false);edit_before_=snapshot();}
void BlueprintEditor::end_edit(bool cancel){if(!edit_before_)return;auto before=std::move(*edit_before_);edit_before_.reset();if(cancel){restore(before);return;}if(before.blueprint!=blueprint||before.mirrored!=mirror_enabled_||before.axis!=mirror_axis_){past_.push_back(std::move(before));if(past_.size()>50)past_.erase(past_.begin());future_.clear();}}
void BlueprintEditor::set_blueprint(Json b){Json n=catalog->normalize_blueprint(b);end_edit(false);transact([&]{blueprint=std::move(n);selection=Json::array({blueprint["rootId"]});},false,false);}
void BlueprintEditor::rename(std::string name){
    if(name.empty())name="自定义飞船";
    if(name.size()>160)throw std::invalid_argument("Blueprint name exceeds 160 UTF-8 bytes");
    for(unsigned char byte:name)if(byte<0x20||byte==0x7f)throw std::invalid_argument("Blueprint name contains a control character");
    try{(void)Json(name).dump();}catch(const Json::type_error&){throw std::invalid_argument("Blueprint name must be valid UTF-8");}
    // Renaming must retain the current selection without creating mirrored parts.
    transact([&]{blueprint["name"]=std::move(name);},false);
}
void BlueprintEditor::import_blueprint_text(const std::string& s){if(s.size()>MAX_BLUEPRINT_TEXT_BYTES)throw std::invalid_argument("Blueprint exceeds "+std::to_string(MAX_BLUEPRINT_TEXT_BYTES/(1024*1024))+" MiB");set_blueprint(Json::parse(s));}
std::string BlueprintEditor::export_blueprint_text()const{const auto s=catalog->normalize_blueprint(blueprint).dump(2);if(s.size()>MAX_BLUEPRINT_TEXT_BYTES)throw std::invalid_argument("Blueprint exceeds "+std::to_string(MAX_BLUEPRINT_TEXT_BYTES/(1024*1024))+" MiB");return s;}
std::string BlueprintEditor::next_id(){for(;;){auto id="p"+std::to_string(next_id_++);bool found=false;for(const auto& p:blueprint["parts"])if(text(p,"id")==id){found=true;break;}if(!found)return id;}}
std::set<std::string> BlueprintEditor::selected_ids(bool groups)const{
    std::set<std::string> ids,tanks;for(const auto& v:selection)if(v.is_string())ids.insert(v.get<std::string>());
    if(groups){for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))&&!text(p,"tankGroupId").empty())tanks.insert(text(p,"tankGroupId"));for(const auto& p:blueprint["parts"])if(tanks.count(text(p,"tankGroupId")))ids.insert(text(p,"id"));}return ids;
}
void BlueprintEditor::add_part(std::string t,double x,double y,bool mirrors){transact([&]{if(blueprint["parts"].size()>=MAX_BLUEPRINT_PARTS)throw std::invalid_argument("At most "+std::to_string(MAX_BLUEPRINT_PARTS)+" total parts");auto p=make_assembly_part(*catalog,t,next_id(),x,y);const auto& definition=catalog->definition(p);if(text(definition,"category")=="tank")p["fuelKg"]=number(definition,"capacityKg");blueprint["parts"].push_back(p);selection=Json::array({p["id"]});if(text(blueprint,"rootId").empty())blueprint["rootId"]=p["id"];},mirrors);}
void BlueprintEditor::select(std::string id,bool additive){bool exists=false;for(const auto& p:blueprint["parts"])if(text(p,"id")==id)exists=true;if(!exists){if(!additive)selection=Json::array();return;}if(!additive)selection=Json::array({id});else if(has_id(selection,id)){Json n=Json::array();for(const auto& v:selection)if(v!=id)n.push_back(v);selection=n;}else selection.push_back(id);}
void BlueprintEditor::select_all(){selection=Json::array();for(const auto& p:blueprint["parts"])selection.push_back(p["id"]);}
void BlueprintEditor::box_select(double x1,double y1,double x2,double y2,bool additive){
    if(!additive)selection=Json::array();const double left=std::min(x1,x2),right=std::max(x1,x2),top=std::min(y1,y2),bottom=std::max(y1,y2);
    for(const auto& p:blueprint["parts"]){const auto rings=catalog->collision_polygons(p,false);bool hit=false;double minx=1e100,maxx=-1e100,miny=1e100,maxy=-1e100;for(const auto& ring:rings)for(const auto& q:ring){double x=q.x,y=q.y;minx=std::min(minx,x);maxx=std::max(maxx,x);miny=std::min(miny,y);maxy=std::max(maxy,y);}hit=maxx>=left&&minx<=right&&maxy>=top&&miny<=bottom;if(hit&&!has_id(selection,text(p,"id")))selection.push_back(p["id"]);}
}
void BlueprintEditor::move_selected(double dx,double dy){if(!std::isfinite(dx)||!std::isfinite(dy))throw std::invalid_argument("Movement must be finite");const auto ids=selected_ids();transact([&]{for(auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){p["x"]=number(p,"x")+dx;p["y"]=number(p,"y")+dy;}});}
void BlueprintEditor::rotate_selected(double a){if(!std::isfinite(a))throw std::invalid_argument("Rotation must be finite");const auto ids=selected_ids();Vec2d center;int n=0;for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){center=center+Vec2d{number(p,"x"),number(p,"y")};++n;}if(!n)return;center=center/double(n);transact([&]{for(auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){auto q=rotate(Vec2d{number(p,"x"),number(p,"y")}-center,a)+center;p["x"]=q.x;p["y"]=q.y;p["angle"]=wrap_angle(number(p,"angle")+a);}});}
void BlueprintEditor::flip_selected(std::string axis){const auto ids=selected_ids();Vec2d center;int n=0;for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){center=center+Vec2d{number(p,"x"),number(p,"y")};++n;}if(!n)return;center=center/double(n);transact([&]{for(auto& p:blueprint["parts"])if(ids.count(text(p,"id")))p=reflected(p,axis,center);});}
void BlueprintEditor::mirror_selected(){flip_selected("x");}
void BlueprintEditor::set_mirror_mode(bool enabled,std::string axis){if(axis!="x"&&axis!="y")throw std::invalid_argument("Mirror axis must be x or y");transact([&]{mirror_enabled_=enabled;mirror_axis_=axis;});}
void BlueprintEditor::sync_mirrors(){
    if(!mirror_enabled_)return;auto ids=selected_ids();std::set<std::string> handled,removed;Json additions=Json::array();
    for(auto& p:blueprint["parts"]){if(!ids.count(text(p,"id")))continue;auto pair=text(p,"mirrorPairId");if(!pair.empty()&&handled.count(pair))continue;const auto axis=pair.empty()?mirror_axis_:text(p,"mirrorAxis",mirror_axis_);const auto center=assembly_part_center(*catalog,p);const double distance=std::abs(axis=="x"?center.y:center.x);Json* target=nullptr;if(!pair.empty())for(auto& q:blueprint["parts"])if(&q!=&p&&text(q,"mirrorPairId")==pair){target=&q;break;}
        if(distance<=.005){if(target){removed.insert(text(*target,"id"));if((*target)["id"]==blueprint["rootId"])blueprint["rootId"]=p["id"];}clear_pair(p);continue;}
        if(pair.empty()){pair="mp-"+std::to_string(next_id_++);p["mirrorPairId"]=pair;p["mirrorAxis"]=axis;}
        handled.insert(pair);auto q=reflected(p,axis);if(target){
            q["id"]=(*target)["id"];
            if(p.contains("tankGroupId")&&target->contains("tankGroupId"))q["tankGroupId"]=(*target)["tankGroupId"];
            // Initial copies inherit paint, but resynchronizing a mirrored pose
            // must preserve artwork placed independently on the other side.
            if(target->contains("decals"))q["decals"]=(*target)["decals"];else q.erase("decals");
            *target=q;
        }else{q["id"]=next_id();if(q.contains("tankGroupId"))q["tankGroupId"]="tg-mirror-"+pair;additions.push_back(q);}
    }
    Json result=Json::array();for(const auto& p:blueprint["parts"])if(!removed.count(text(p,"id")))result.push_back(p);for(const auto& p:additions)result.push_back(p);if(result.size()>MAX_BLUEPRINT_PARTS)throw std::invalid_argument("Mirroring exceeds "+std::to_string(MAX_BLUEPRINT_PARTS)+" total parts");blueprint["parts"]=result;
}
void BlueprintEditor::delete_selected(){const auto ids=selected_ids();transact([&]{auto removed=ids;if(mirror_enabled_){std::set<std::string> pairs;for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))&&!text(p,"mirrorPairId").empty())pairs.insert(text(p,"mirrorPairId"));for(const auto& p:blueprint["parts"])if(pairs.count(text(p,"mirrorPairId")))removed.insert(text(p,"id"));}Json kept=Json::array();for(const auto& p:blueprint["parts"])if(!removed.count(text(p,"id")))kept.push_back(p);blueprint["parts"]=kept;if(removed.count(text(blueprint,"rootId"))){blueprint["rootId"]="";for(const auto& p:kept)if(text(catalog->definition(p),"category")=="crew"){blueprint["rootId"]=p["id"];break;}if(text(blueprint,"rootId").empty()&&!kept.empty())blueprint["rootId"]=kept[0]["id"];}selection=Json::array();},false);}
void BlueprintEditor::duplicate_selected(){const auto ids=selected_ids();transact([&]{
    Json copies=Json::array();std::map<std::string,std::string> groups,part_ids;
    for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id")))part_ids[text(p,"id")]=next_id();
    for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){auto q=p;q["id"]=part_ids.at(text(p,"id"));clear_pair(q);q["x"]=number(q,"x")+.25;q["y"]=number(q,"y")+.25;
        const auto g=text(q,"tankGroupId");if(!g.empty()){if(!groups.count(g))groups[g]="tg-copy-"+std::to_string(next_id_++);q["tankGroupId"]=groups[g];}
        if(is_armor_frame(q)){auto host=part_ids.find(text(q,"frameHostId"));if(host==part_ids.end()){for(auto field:{"frameHostId","frameProtectedIds","frameLegacyMounts","frameLegacyRectangularMount"})q.erase(field);}else{q["frameHostId"]=host->second;Json protected_ids=Json::array();for(const auto& id:q.value("frameProtectedIds",Json::array()))if(id.is_string()&&part_ids.count(id.get<std::string>()))protected_ids.push_back(part_ids.at(id.get<std::string>()));q["frameProtectedIds"]=protected_ids;
            Json seats=Json::array();for(auto seat:q.value("frameLegacyMounts",Json::array()))if(part_ids.count(text(seat,"partId"))){seat["partId"]=part_ids.at(text(seat,"partId"));seat["hostId"]=host->second;seats.push_back(std::move(seat));}if(!seats.empty())q["frameLegacyMounts"]=seats;else q.erase("frameLegacyMounts");}}
        copies.push_back(std::move(q));}
    if(blueprint["parts"].size()+copies.size()>MAX_BLUEPRINT_PARTS)throw std::invalid_argument("Duplicating exceeds the ordinary/frame part budget");selection=Json::array();for(const auto& q:copies){blueprint["parts"].push_back(q);selection.push_back(q["id"]);}
});}

void BlueprintEditor::set_property(std::string key,Json value){set_properties(Json{{key,value}});}
void BlueprintEditor::set_properties(const Json& values){
    if(!values.is_object())throw std::invalid_argument("Properties must be an object");if(values.contains("tankFrame")||values.contains("crewFrame"))throw std::invalid_argument("请使用独立装甲框架零件");for(const auto& item:values.items())if(item.key()=="id"||item.key()=="typeId"||item.key()=="mirrorPairId"||item.key()=="mirrorAxis")throw std::invalid_argument("Identity and mirror links cannot be edited as properties");
    const auto ids=selected_ids();transact([&]{for(auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){
        const auto previous=p;for(const auto& item:values.items())if(item.value().is_null())p.erase(item.key());else p[item.key()]=item.value();
        if(values.contains("fuelId")&&!values.contains("fuelKg")&&catalog->definition(p).contains("sphereVariant")){
            const double capacity=number(catalog->definition(previous),"capacityKg");
            const double fraction=capacity>0?std::clamp(number(previous,"fuelKg")/capacity,0.,1.):0.;
            p["fuelKg"]=fraction*number(catalog->definition(p),"capacityKg");
        }
        if(text(catalog->definition(p),"category")=="crew"&&values.contains("size")){const double capacity=number(catalog->definition(p),"crewCapacity");for(auto field:{"crewCount","crewAlive"})if(p.contains(field)&&!values.contains(field))p[field]=int(std::floor(std::clamp(number(p,field),0.,capacity)));}
        preserve_panel_root(*catalog,p,previous,blueprint["parts"]);
    }});
}
void BlueprintEditor::resize_selected(double w,double h){
    const auto ids=selected_ids();transact([&]{for(auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){
        const auto previous=p;const auto old=catalog->definition(p);p["size"]={{"width",w},{"height",h}};const auto& d=catalog->definition(p);
        if(text(d,"category")=="crew"){const double capacity=number(d,"crewCapacity");for(auto field:{"crewCount","crewAlive"})if(p.contains(field))p[field]=int(std::floor(std::clamp(number(p,field),0.,capacity)));}
        for(const auto& fields:std::vector<std::pair<std::string,std::string>>{{"fuelKg","capacityKg"},{"chargeWh","capacityWh"}}){double capacity=number(old,fields.second);if(capacity>0&&p.contains(fields.first))p[fields.first]=std::clamp(number(p,fields.first)/capacity,0.,1.)*number(d,fields.second);}
        preserve_panel_root(*catalog,p,previous,blueprint["parts"]);
    }});
}
void BlueprintEditor::set_root(std::string id){bool found=false;for(const auto& p:blueprint["parts"])if(text(p,"id")==id)found=true;if(!found)throw std::invalid_argument("Root part does not exist");transact([&]{blueprint["rootId"]=id;},false);}
void BlueprintEditor::snap_selected(double step,bool surface,bool grid_snap){
    if(!(step>0)||!std::isfinite(step))throw std::invalid_argument("Grid step must be positive");const auto ids=selected_ids();
    transact([&]{Json moving=Json::array();const Json* anchor=nullptr;for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){moving.push_back(p);if(!anchor||(!selection.empty()&&p["id"]==selection.front()))anchor=&p;}if(!anchor)return;auto candidate=*anchor;if(moving.size()==1&&is_armor_frame(candidate)&&candidate.at("frameNodes").size()==2){auto host=armor_frame_drop_host(*catalog,blueprint["parts"],{number(candidate,"x"),number(candidate,"y")});if(!host.empty()){for(auto& frame:blueprint["parts"])if(text(frame,"id")==text(candidate,"id"))for(const auto& target:blueprint["parts"])if(text(target,"id")==host){fit_armor_frame(*catalog,frame,target);return;}}}auto placement=placement_pose(candidate,moving,step,surface,grid_snap);auto positioned=placed_assembly_parts(moving,*anchor,placement);for(auto& p:blueprint["parts"])for(const auto& q:positioned)if(p["id"]==q["id"]){p=q;break;}});
}
void BlueprintEditor::begin_placement_drag(std::string anchor){end_edit(false);end_placement_drag(true);const auto ids=selected_ids();if(!ids.count(anchor))throw std::invalid_argument("Placement anchor must be selected");placement_attachments_=capture_surface_attachments(*catalog,blueprint.at("parts"));placement_before_=snapshot();placement_anchor_=std::move(anchor);}
bool BlueprintEditor::update_placement_drag(double dx,double dy,double step,bool surface,bool grid){
    if(!placement_before_)return false;if(!std::isfinite(dx)||!std::isfinite(dy)||!std::isfinite(step)||step<=0)throw std::invalid_argument("Invalid placement gesture");
    // A drag only changes the selected rigid poses. Their other fields were
    // validated before the gesture; normalize the whole design once on release,
    // rather than cloning and reconnecting every stationary part per mouse event.
    if(!mirror_enabled_){
        const auto ids=selected_ids();Json moving=Json::array(),anchor;
        for(const auto& p:placement_before_->blueprint["parts"])if(ids.count(text(p,"id"))){moving.push_back(p);if(text(p,"id")==placement_anchor_)anchor=p;}
        if(anchor.is_null())return false;auto candidate=anchor;candidate["x"]=number(anchor,"x")+dx;candidate["y"]=number(anchor,"y")+dy;
        auto frame_host=moving.size()==1&&is_armor_frame(candidate)&&candidate.at("frameNodes").size()==2?armor_frame_drop_host(*catalog,blueprint["parts"],{number(candidate,"x"),number(candidate,"y")}):std::string();
        auto placement=placement_pose(candidate,moving,step,surface,grid);auto positioned=placed_assembly_parts(moving,anchor,placement);
        if(!frame_host.empty())for(auto& frame:positioned)for(const auto& host:blueprint["parts"])if(text(host,"id")==frame_host)fit_armor_frame(*catalog,frame,host);
        for(const auto& p:positioned)if(std::abs(number(p,"x"))>MAX_BLUEPRINT_COORDINATE_M||std::abs(number(p,"y"))>MAX_BLUEPRINT_COORDINATE_M)return false;
        std::map<std::string,const Json*> replacements;for(const auto& p:positioned)replacements.emplace(text(p,"id"),&p);
        auto trial=blueprint["parts"];std::map<std::string,const Json*> baseline;for(const auto& p:placement_before_->blueprint["parts"])baseline.emplace(text(p,"id"),&p);
        for(auto& p:trial){const auto id=text(p,"id");auto it=replacements.find(id);if(it!=replacements.end())p=*it->second;else if(placement_attachments_.contains(id))p=*baseline.at(id);}
        follow_surface_attachments(*catalog,placement_before_->blueprint["parts"],trial,placement_attachments_);blueprint["parts"]=std::move(trial);++revision_;return true;
    }
    auto previous=snapshot();restore(*placement_before_);const auto ids=selected_ids();Json moving=Json::array(),anchor;for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){moving.push_back(p);if(text(p,"id")==placement_anchor_)anchor=p;}if(anchor.is_null()){restore(previous);return false;}auto candidate=anchor;candidate["x"]=number(anchor,"x")+dx;candidate["y"]=number(anchor,"y")+dy;auto frame_host=moving.size()==1&&is_armor_frame(candidate)&&candidate.at("frameNodes").size()==2?armor_frame_drop_host(*catalog,blueprint["parts"],{number(candidate,"x"),number(candidate,"y")}):std::string();auto placement=placement_pose(candidate,moving,step,surface,grid);auto positioned=placed_assembly_parts(moving,anchor,placement);if(!frame_host.empty())for(auto& frame:positioned)for(const auto& host:blueprint["parts"])if(text(host,"id")==frame_host)fit_armor_frame(*catalog,frame,host);for(const auto& p:positioned)if(std::abs(number(p,"x"))>MAX_BLUEPRINT_COORDINATE_M||std::abs(number(p,"y"))>MAX_BLUEPRINT_COORDINATE_M){restore(previous);return false;}try{for(auto& p:blueprint["parts"])for(const auto& q:positioned)if(p["id"]==q["id"]){p=q;break;}sync_mirrors();follow_surface_attachments(*catalog,placement_before_->blueprint["parts"],blueprint["parts"],placement_attachments_);++revision_;return true;}catch(...){restore(previous);throw;}
}
void BlueprintEditor::end_placement_drag(bool cancel){if(!placement_before_)return;auto before=std::move(*placement_before_);placement_before_.reset();placement_anchor_.clear();if(cancel){restore(before);return;}try{normalize_draft();}catch(...){restore(before);throw;}++revision_;if(before.blueprint!=blueprint||before.mirrored!=mirror_enabled_||before.axis!=mirror_axis_){past_.push_back(std::move(before));if(past_.size()>50)past_.erase(past_.begin());future_.clear();}}

void BlueprintEditor::frame_command(std::string command,const Json& args){const auto ids=selected_ids(false);transact([&]{bool found=false;for(auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){edit_armor_frame(*catalog,p,blueprint["parts"],command,args);found=true;}if(!found)throw std::invalid_argument("请选择独立装甲框架");});}
void BlueprintEditor::armor_command(std::string cmd,const Json& args){
    const auto ids=selected_ids();transact([&]{
        // Coaxial members share one stack, including identical layer identities.
        std::map<std::string,Json> groups;
        for(auto& p:blueprint["parts"])if(ids.count(text(p,"id"))){
            if(!is_armor_frame(p))throw std::invalid_argument("装甲只能安装在独立装甲框架上，请选择装甲框架。");p.erase("frameLegacyLayerMassKg");
            const auto group=text(p,"tankGroupId");
            if(!group.empty()&&groups.count(group)){p["armor"]=groups.at(group);continue;}
            if(!p.contains("armor"))p["armor"]=Json::array();auto& layers=p["armor"];
            auto next_layer=[&]{for(;;){auto id="a-"+std::to_string(next_id_++);bool used=false;for(const auto& l:layers)if(text(l,"id")==id){used=true;break;}if(!used)return id;}};
            const int index=int(number(args,"index",0));
            if(cmd=="replace")layers=args.at("layers");
            else if(cmd=="add")layers.push_back({{"id",next_layer()},{"materialId",text(args,"materialId","M-14")},{"thicknessMm",number(args,"thicknessMm",1)},{"gapMm",number(args,"gapMm",0)}});
            else{
                if(index<0||size_t(index)>=layers.size())throw std::invalid_argument("Armor layer does not exist");
                if(cmd=="remove")layers.erase(layers.begin()+index);
                else if(cmd=="duplicate"){auto layer=layers[index];layer["id"]=next_layer();layers.insert(layers.begin()+index+1,layer);}
                else if(cmd=="move"){const int target=index+int(number(args,"direction",1));if(target<0||size_t(target)>=layers.size())throw std::invalid_argument("Armor move outside stack");std::swap(layers[index],layers[target]);}
                else if(cmd=="set"){for(const auto& item:args.at("values").items())if(item.key()!="id")layers[index][item.key()]=item.value();}
                else throw std::invalid_argument("Unknown armor command");
            }
            if(!group.empty())groups[group]=layers;
        }
    });
}
void BlueprintEditor::armor_group_command(std::string command){
    const auto ids=selected_ids();if(ids.empty())return;
    transact([&]{
        if(command=="unmerge"){std::set<std::string> groups;for(const auto& p:blueprint["parts"])if(ids.count(text(p,"id"))&&!text(p,"tankGroupId").empty())groups.insert(text(p,"tankGroupId"));for(auto& p:blueprint["parts"])if(groups.count(text(p,"tankGroupId")))p.erase("tankGroupId");return;}
        std::vector<size_t> members;size_t anchor=0;bool found_anchor=false,support=false;
        for(size_t i=0;i<blueprint["parts"].size();++i){const auto& p=blueprint["parts"][i];if(!ids.count(text(p,"id")))continue;const auto& d=catalog->definition(p);auto cat=text(d,"category");if(cat=="tank"&&!tank_has_frame(p))throw std::invalid_argument("请先为每个油箱添加框架，再组合装甲外壳。");if(cat=="crew"&&!crew_has_frame(p))throw std::invalid_argument("Add a frame to every crew cabin before combining armor");if(!flag(d,"armorAllowed",cat=="tank"||cat=="crew")||(cat=="tank"&&text(p,"tankModel")!="capsule"))throw std::invalid_argument("请选择胶囊油箱、乘员舱或装甲支撑板。");members.push_back(i);support=support||flag(d,"armorSupport");if(!found_anchor||(!selection.empty()&&p["id"]==selection.front())){anchor=i;found_anchor=true;}}
        if(members.size()<2)throw std::invalid_argument("至少选择两个支持装甲的组件。");
        auto primary=blueprint["parts"][anchor];const double angle=number(primary,"angle");const Vec2d axis{std::cos(angle),std::sin(angle)},origin{number(primary,"x"),number(primary,"y")};
        std::sort(members.begin(),members.end(),[&](size_t a,size_t b){auto coordinate=[&](size_t i){auto& p=blueprint["parts"][i];return (Vec2d{number(p,"x"),number(p,"y")}-origin).dot(axis);};return coordinate(a)<coordinate(b);});
        if(command=="align"){size_t pivot=size_t(std::find(members.begin(),members.end(),anchor)-members.begin());std::vector<double> positions(members.size());if(support){for(size_t i=0;i<members.size();++i){auto& p=blueprint["parts"][members[i]];positions[i]=(Vec2d{number(p,"x"),number(p,"y")}-origin).dot(axis);}}else{auto width=[&](size_t i){return number(catalog->definition(blueprint["parts"][members[i]]),"width");};for(size_t i=pivot+1;i<members.size();++i)positions[i]=positions[i-1]+(width(i-1)+width(i))/2;for(size_t i=pivot;i>0;--i)positions[i-1]=positions[i]-(width(i-1)+width(i))/2;}for(size_t i=0;i<members.size();++i){auto& p=blueprint["parts"][members[i]];auto at=origin+axis*positions[i];p["x"]=at.x;p["y"]=at.y;p["angle"]=angle;}return;}
        if(command!="merge")throw std::invalid_argument("Unknown armor group command");
        const auto group="tg-editor-"+std::to_string(next_id_++);auto candidate=blueprint["parts"];for(auto i:members){candidate[i]["tankGroupId"]=group;if(primary.contains("armor"))candidate[i]["armor"]=primary["armor"];else candidate[i].erase("armor");}catalog->sync_armor_shells(candidate,true);for(auto i:members)if(text(candidate[i],"tankGroupId")!=group)throw std::invalid_argument(support?"组合要求轴线平行且居中；请先点击轴线对齐。":"直接组合须同轴且端面接触；请先端面对齐，或加入支撑板。");blueprint["parts"]=std::move(candidate);
    },false);
}
void BlueprintEditor::undo(){end_edit(false);if(placement_before_){end_placement_drag(true);return;}if(past_.empty())return;future_.push_back(snapshot());restore(past_.back());past_.pop_back();}
void BlueprintEditor::redo(){end_edit(false);if(placement_before_)end_placement_drag(true);if(future_.empty())return;past_.push_back(snapshot());restore(future_.back());future_.pop_back();}
Json BlueprintEditor::placement_pose(const Json& candidate,const Json& moving,double step,bool surface,bool grid)const{
    const auto& all=placement_before_?placement_before_->blueprint.at("parts"):blueprint.at("parts");
    if(!surface)return assembly_placement(*catalog,candidate,moving,all,text(blueprint,"rootId"),step,false,grid);
    auto nearby=placement_index_.nearby(*catalog,candidate,moving,all,text(blueprint,"rootId"),grid?std::max(.22,step/4):.22);
    return assembly_placement(*catalog,candidate,moving,nearby,text(blueprint,"rootId"),step,true,grid);
}
const Json& BlueprintEditor::cached_mass_properties()const{
    const auto& parts=blueprint.at("parts");const auto epoch=catalog->definition_epoch();
    if(mass_epoch_!=epoch||mass_parts_cache_!=parts){auto result=catalog->mass_properties(parts);mass_parts_cache_=parts;mass_result_cache_=std::move(result);mass_epoch_=epoch;}
    return mass_result_cache_;
}
Vec2d BlueprintEditor::cached_center_of_mass()const{
    const auto& parts=blueprint.at("parts");const auto epoch=catalog->definition_epoch();
    if(center_epoch_!=epoch||center_parts_cache_!=parts){
        // Match Catalog::mass_properties' complete first moment, including the
        // definition's crew/ammunition mass, frame armor and local offsets.
        // The blueprint cross needs no collision-radius or inertia traversal.
        double mass=0;Vec2d moment;
        for(const auto& part:parts)if(!flag(part,"destroyed")&&flag(part,"attached",true)){
            const auto& d=catalog->definition(part);const double m=number(d,"dryMassKg")+number(part,"fuelKg");
            const auto offset=rotate({m>0?number(d,"armorFirstMomentXKgM")/m:0,number(d,"massCenterOffsetY",number(d,"centerOffsetY"))*(flag(part,"mirrored")?-1:1)},number(part,"angle"));
            moment=moment+(Vec2d{number(part,"x"),number(part,"y")}+offset)*m;mass+=m;
        }
        center_result_=mass>0?moment/mass:Vec2d{};center_parts_cache_=parts;center_epoch_=epoch;
    }
    return center_result_;
}
Json BlueprintEditor::summary()const{
    const auto& parts=blueprint.at("parts");const auto epoch=catalog->definition_epoch();
    if(summary_epoch_!=epoch||summary_parts_cache_!=parts){
        const auto edges=catalog->connections(parts);const auto groups=catalog->components(parts,edges);auto stats=cached_mass_properties();Json issues=Json::array();if(parts.empty())issues.push_back("Add at least one part");if(groups.size()>1)issues.push_back("Unconnected components launch as independent rigid bodies");stats["partCount"]=parts.size();stats["connections"]=edges;stats["components"]=groups;stats["issues"]=issues;summary_parts_cache_=parts;summary_result_cache_=std::move(stats);summary_epoch_=epoch;
    }
    auto stats=summary_result_cache_;stats["selection"]=selection;stats["canUndo"]=!past_.empty();stats["canRedo"]=!future_.empty();stats["mirrorEnabled"]=mirror_enabled_;stats["mirrorAxis"]=mirror_axis_;return stats;
}
}
