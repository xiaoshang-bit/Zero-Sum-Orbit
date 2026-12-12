#pragma once
#include "common.hpp"

namespace moonflight {
// Source and destination must be disjoint JSON trees: neither may reference
// the other or one of its descendants. Reuse storage, never numeric equality.
// Every scalar keeps its source type and floating-point bit pattern. The
// optional omitted key applies only to this root object, not nested objects.
inline void reuse_json_storage(Json& destination,const Json& source,std::string_view omitted_root_key={}){
    if(source.is_object()){
        if(!destination.is_object())destination=Json::object();
        auto& target=destination.get_ref<Json::object_t&>();
        const auto& fields=source.get_ref<const Json::object_t&>();
        auto at=target.begin();
        for(const auto& field:fields){
            if(!omitted_root_key.empty()&&std::string_view(field.first)==omitted_root_key)continue;
            while(at!=target.end()&&at->first<field.first)at=target.erase(at);
            if(at!=target.end()&&at->first==field.first){reuse_json_storage(at->second,field.second);++at;}
            else{at=target.emplace_hint(at,field.first,field.second);++at;}
        }
        target.erase(at,target.end());return;
    }
    if(source.is_array()){
        if(!destination.is_array())destination=Json::array();
        auto& target=destination.get_ref<Json::array_t&>();
        const auto& values=source.get_ref<const Json::array_t&>();
        target.resize(values.size());
        for(size_t i=0;i<values.size();++i)reuse_json_storage(target[i],values[i]);
        return;
    }
    if(destination.is_string()&&source.is_string()){
        destination.get_ref<std::string&>()=source.get_ref<const std::string&>();return;
    }
    destination=source;
}
}
