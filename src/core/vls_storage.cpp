#include "vls_storage.hpp"
#include <stdexcept>
namespace moonflight {
namespace {
VlsStorageLayout frame(const Json& d,const Json& p){
    VlsStorageLayout out;const auto variant=text(d,"vlsVariant");
    if(variant!="small"&&variant!="basic"&&variant!="large-side")throw std::invalid_argument("Unknown VLS storage variant");
    out.internal=variant=="large-side";
    out.module_width_m=number(d,"vlsModuleWidthM",number(d,"width",variant=="small"?.783:variant=="basic"?1.45:3.6));
    out.module_height_m=number(d,"vlsModuleHeightM",number(d,"height",variant=="small"?2.05:variant=="basic"?3.8:2.73));
    if(!std::isfinite(out.module_width_m)||!std::isfinite(out.module_height_m)||out.module_width_m<=0||out.module_height_m<=0)throw std::invalid_argument("Invalid VLS storage dimensions");
    if(!out.internal){out.capacity=MAX_VLS_SLOTS;return out;}
    const auto size=text(p,"kkvSizeId",text(d,"kkvSizeId",text(d,"weaponId","basic")));
    if(size!="small"&&size!="basic"&&size!="large")throw std::invalid_argument("Unknown packed KKV size");
    const double length=number(d,"kkvLengthM",size=="small"?1.05:size=="basic"?1.93:3.);
    const double diameter=number(d,"kkvDiameterM",size=="small"?.44:size=="basic"?.45:.68);
    if(!std::isfinite(length)||!std::isfinite(diameter)||length<=0||diameter<=0)throw std::invalid_argument("Invalid packed KKV dimensions");
    constexpr double wall=.12,gap=.04;
    out.columns=int(std::clamp(std::floor((out.module_width_m-2*wall+gap)/(length+gap)+1e-10),0.,double(MAX_VLS_SLOTS)));
    out.rows=int(std::clamp(std::floor((out.module_height_m-2*wall+gap)/(diameter+gap)+1e-10),0.,double(MAX_VLS_SLOTS)));
    if(out.columns<1||out.rows<1)throw std::invalid_argument("KKV does not fit inside the side-launch bay");
    out.capacity=std::min(MAX_VLS_SLOTS,out.columns*out.rows);
    return out;
}
}
int vls_storage_capacity(const Json& d,const Json& p){return frame(d,p).capacity;}
VlsStorageLayout vls_storage_layout(const Json& d,const Json& p){
    auto out=frame(d,p);const double raw=number(p,"cellCount",number(d,"cellCount",1));
    if(!std::isfinite(raw)||raw<1||raw>out.capacity||raw!=std::floor(raw))throw std::invalid_argument("VLS slot count exceeds physical bay capacity");
    const int count=int(raw);out.slot_centers.reserve(count);
    if(!out.internal){const auto v=text(d,"vlsVariant");const double offset=v=="small"?.15:.08;for(int i=0;i<count;++i)out.slot_centers.push_back({(i-(count-1)/2.+offset)*out.module_width_m,0});out.columns=count;return out;}
    const auto size=text(p,"kkvSizeId",text(d,"kkvSizeId",text(d,"weaponId","basic")));
    const double length=number(d,"kkvLengthM",size=="small"?1.05:size=="basic"?1.93:3.),diameter=number(d,"kkvDiameterM",size=="small"?.44:size=="basic"?.45:.68);
    for(int i=0;i<count;++i){const int column=i%out.columns,row=i/out.columns;out.slot_centers.push_back({(column-(out.columns-1)/2.)*(length+.04),((out.rows-1)/2.-row)*(diameter+.04)});}
    return out;
}
int vls_module_count(const Json& d,const Json& p){const auto layout=vls_storage_layout(d,p);return layout.internal?1:int(layout.slot_centers.size());}
int vls_slot_module_index(const Json& d,const Json& p,int slot){const auto layout=vls_storage_layout(d,p);if(slot<0||slot>=int(layout.slot_centers.size()))throw std::invalid_argument("Invalid VLS slot index");return layout.internal?0:slot;}
}
