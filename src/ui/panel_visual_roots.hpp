#pragma once
#include "core/panels.hpp"
#include "core/armor_frame.hpp"
#include "readonly_visual_definitions.hpp"
#include <unordered_map>

namespace moonflight {
// A draw-time numerical view of the same mounting-end rule as panels.cpp.
// Definitions and JSON fields are read once, rather than once per panel/host.
class PanelVisualRoots {
    const Catalog* catalog_=nullptr;
    const Json* source_=nullptr;
    uint64_t epoch_=0;
    uint64_t prepared_revision_=0;
    Json snapshot_;
    std::unordered_map<std::string,double> signs_;
    struct Host{bool eligible=false;double x=0,y=0,angle=0,width=0,height=0;bool operator==(const Host& h)const{return eligible==h.eligible&&x==h.x&&y==h.y&&angle==h.angle&&width==h.width&&height==h.height;}};
    struct Panel{bool eligible=false,explicit_root=false;double x=0,y=0,angle=0,reflection=1,span=0,width=0,cosine=1,sine=0,sign=-1;size_t winner=size_t(-1);};
    std::vector<Host> hosts_;
    std::vector<Panel> panels_;
    static Host host(const Catalog& c,const Json& q){const auto& d=readonly_visual_definition(c,q);if(text(d,"category")=="thermal"||number(d,"peakPowerW")>0||flag(q,"destroyed")||!flag(q,"attached",true)||is_armor_frame(q))return {};return {true,number(q,"x"),number(q,"y"),number(q,"angle"),number(d,"width"),number(d,"height")};}
    static Panel panel(const Catalog& c,const Json& p){const auto& d=readonly_visual_definition(c,p);Panel result;if(text(d,"category")!="thermal"&&number(d,"peakPowerW")<=0)return result;result.eligible=true;result.explicit_root=is_panel_leaf(p)||p.contains("panelRootSign")||p.contains("cppPanelRootSign");if(result.explicit_root){result.sign=panel_root_sign(p);return result;}result.x=number(p,"x");result.y=number(p,"y");result.angle=number(p,"angle");result.reflection=flag(p,"mirrored")?-1.:1.;result.span=number(d,"designSpanHeight",number(d,"height"));result.width=number(d,"width");result.cosine=std::cos(-result.angle);result.sine=std::sin(-result.angle);return result;}
    // Test the unchanged physical contact rule. A possible new contact is a
    // conservative invalidation; the full original-order scan chooses ties.
    static bool contact(const Panel& p,const Host& target,double& best,double& sign){if(!target.eligible)return false;auto delta=Vec2d{target.x,target.y}-Vec2d{p.x,p.y};Vec2d v{delta.x*p.cosine-delta.y*p.sine,delta.x*p.sine+delta.y*p.cosine};v.y*=p.reflection;const double relative=target.angle-p.angle,relative_cosine=std::cos(relative),relative_sine=std::sin(relative),half_x=(std::abs(relative_cosine)*target.width+std::abs(relative_sine)*target.height)/2,half_y=(std::abs(relative_sine)*target.width+std::abs(relative_cosine)*target.height)/2;bool touching=false;for(double end:{-1.,1.}){double dx=std::max(0.,std::abs(v.x)-half_x-p.width/2),dy=std::max(0.,std::abs(v.y-end*p.span/2)-half_y);if(dx>.05||dy>.05||std::hypot(dx,dy)>.05)continue;touching=true;double distance=std::hypot(v.x,v.y-end*p.span/2);if(distance<best){best=distance;sign=end;}}return touching;}
public:
    void prepare(const Catalog& c,const Json& parts){
        source_=&parts;
        const auto revision=readonly_visual_definitions().prepared_revision(c,parts);
        const bool compatible=catalog_==&c&&epoch_==c.definition_epoch()&&snapshot_.is_array()&&snapshot_.size()==parts.size()&&hosts_.size()==parts.size()&&panels_.size()==parts.size();
        if(compatible&&((revision&&revision==prepared_revision_)||snapshot_==parts)){prepared_revision_=revision;return;}
        std::vector<bool> changed(parts.size(),!compatible),changed_host(parts.size(),!compatible);std::vector<size_t> host_changes;
        if(!compatible){hosts_.resize(parts.size());panels_.resize(parts.size());}
        // Definitions keep the original first host pass / second panel pass.
        for(size_t i=0;i<parts.size();++i)if(!compatible||snapshot_[i]!=parts[i]){changed[i]=true;auto value=host(c,parts[i]);changed_host[i]=!compatible||!(value==hosts_[i]);hosts_[i]=value;if(changed_host[i])host_changes.push_back(i);}
        for(size_t i=0;i<parts.size();++i)if(changed[i])panels_[i]=panel(c,parts[i]);
        signs_.clear();
        for(size_t i=0;i<parts.size();++i){auto& p=panels_[i];if(!p.eligible)continue;
            if(!p.explicit_root){bool rescan=changed[i]||(p.winner<changed_host.size()&&changed_host[p.winner]);if(!rescan)for(auto j:host_changes){double best=1e100,sign=-1;if(contact(p,hosts_[j],best,sign)){rescan=true;break;}}if(rescan){double best=1e100;p.sign=-1;p.winner=size_t(-1);for(size_t j=0;j<hosts_.size();++j){double before=best;contact(p,hosts_[j],best,p.sign);if(best<before)p.winner=j;}}}
            signs_[text(parts[i],"id")]=p.sign;
        }
        if(compatible){for(size_t i=0;i<parts.size();++i)if(snapshot_[i]!=parts[i])snapshot_[i]=parts[i];}else snapshot_=parts;catalog_=&c;epoch_=c.definition_epoch();prepared_revision_=revision;
    }
    double get(const Catalog& c,const Json& part,const Json& parts)const{
        if(source_==&parts&&catalog_==&c&&epoch_==c.definition_epoch()){auto it=signs_.find(text(part,"id"));if(it!=signs_.end())return it->second;}
        return panel_mount_root_sign(c,part,parts);
    }
};
inline PanelVisualRoots& panel_visual_roots(){static PanelVisualRoots cache;return cache;}
}
