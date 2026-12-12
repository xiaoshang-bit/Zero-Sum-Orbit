#pragma once
#include "core/common.hpp"
#include <set>

namespace godot {
// An unused imported-color node must not raise the resolution (and CPU work)
// of a material whose output still comes entirely from procedural nodes.
inline bool material_graph_has_output_image(const moonflight::Json& graph){
    auto nodes=graph.find("nodes"),links=graph.find("links");
    if(nodes==graph.end()||links==graph.end()||!nodes->is_array()||!links->is_array())return false;
    std::vector<std::string> pending;std::set<std::string> visited;
    for(const auto& node:*nodes)if(moonflight::text(node,"type")=="output")pending.push_back(moonflight::text(node,"id"));
    while(!pending.empty()){
        auto id=std::move(pending.back());pending.pop_back();if(!visited.insert(id).second)continue;
        for(const auto& node:*nodes)if(moonflight::text(node,"id")==id&&moonflight::text(node,"type")=="image")return true;
        for(const auto& link:*links)if(moonflight::text(link,"to")==id)pending.push_back(moonflight::text(link,"from"));
    }
    return false;
}
// Node positions change the editor layout, not the sampled material. Compare
// everything else, including future/unknown fields and the embedded color
// programs, without copying or serializing the graph.
inline bool same_material_graph_appearance(const moonflight::Json& left,const moonflight::Json& right){
    if(!left.is_object()||!right.is_object())return left==right;
    if(left.size()!=right.size())return false;
    const auto left_nodes=left.find("nodes"),right_nodes=right.find("nodes");
    if((left_nodes==left.end())!=(right_nodes==right.end()))return false;
    if(left_nodes!=left.end()){
        if(!left_nodes->is_array()||!right_nodes->is_array()){
            if(*left_nodes!=*right_nodes)return false;
        }else{
            if(left_nodes->size()!=right_nodes->size())return false;
            for(size_t index=0;index<left_nodes->size();++index){
                const auto& a=(*left_nodes)[index];const auto& b=(*right_nodes)[index];
                if(!a.is_object()||!b.is_object()){if(a!=b)return false;continue;}
                auto x=a.cbegin(),y=b.cbegin();
                for(;;){
                    while(x!=a.cend()&&(x.key()=="x"||x.key()=="y"))++x;
                    while(y!=b.cend()&&(y.key()=="x"||y.key()=="y"))++y;
                    if(x==a.cend()||y==b.cend()){if(x!=a.cend()||y!=b.cend())return false;break;}
                    if(x.key()!=y.key()||x.value()!=y.value())return false;
                    ++x;++y;
                }
            }
        }
    }
    // Compare inexpensive graph fields before walking a potentially large asset.
    for(auto x=left.cbegin();x!=left.cend();++x){
        auto y=right.find(x.key());if(y==right.end())return false;
        if(x.key()!="nodes"&&x.key()!="assets"&&x.value()!=y.value())return false;
    }
    auto assets=left.find("assets");return assets==left.end()||*assets==right.at("assets");
}
}
