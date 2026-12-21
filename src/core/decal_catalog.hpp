#pragma once
#include "common.hpp"

namespace moonflight {
// The blueprint only contains one of these stable identifiers. Paths and
// prices are never taken from player-authored blueprint data.
struct DecalInfo {
    const char* id;
    const char* name;
    int style;
    int width;
    int height;
    int wrap_after = 0; // Preferred two-line caption split in the palette.
    double ratio() const { return double(height)/width; }
};
inline constexpr DecalInfo decal_library[] = {
    {"ship-mark", "飞船标识", 0, 329, 346},
    {"flag-1", "社会主义共同防御条约组织", 2, 535, 361, 6},
    {"flag-2", "北大西洋 - 太平洋公约组织", 1, 534, 362, 6},
    {"flag-3", "世界人民团结阵线", 2, 535, 365, 4},
    {"flag-4", "全球共同防御条约组织", 2, 534, 365, 6},
    {"flag-5", "不结盟国家共同体", 1, 610, 382, 5},
    {"mark-01", "识别标 01", 1, 322, 322},
    {"mark-02", "识别标 02", 0, 310, 306},
    {"mark-03", "识别标 03", 1, 312, 318},
    {"mark-04", "识别标 04", 0, 318, 324},
    {"mark-05", "识别标 05", 0, 359, 350},
    {"mark-06", "识别标 06", 0, 347, 342},
    {"mark-07", "识别标 07", 0, 217, 224},
    {"mark-08", "识别标 08", 1, 225, 230},
    {"mark-09", "识别标 09", 1, 226, 220},
    {"mark-10", "识别标 10", 0, 246, 251},
    {"mark-11", "识别标 11", 0, 241, 245},
    {"mark-12", "识别标 12", 1, 488, 497},
    {"mark-13", "识别标 13", 1, 508, 509},
    {"mark-14", "识别标 14", 0, 654, 573},
    {"mark-15", "识别标 15", 2, 1473, 987},
    {"cn", "中国国旗", 1, 2560, 1707},
    {"banner-01", "旗帜 01", 1, 1280, 853},
    {"banner-02", "旗帜 02", 1, 3850, 2475},
    {"sign-002", "标牌 002", 2, 1024, 1024},
    {"sign-007", "标牌 007", 2, 2048, 2048},
    {"sign-009", "标牌 009", 2, 1024, 1024},
    {"sign-010", "标牌 010", 2, 1024, 1024},
    {"sign-011", "标牌 011", 2, 1024, 1024},
    {"symbol", "徽记", 1, 250, 180},
    {"badge", "图章", 2, 1010, 806},
};
inline const DecalInfo* decal_info(const std::string& id) {
    for (const auto& item:decal_library) if (id==item.id) return &item;
    return nullptr;
}
// Game estimates in USD per square metre of the printed rectangle.
inline double decal_cost(const std::string& id,double width,double height) {
    const auto* item=decal_info(id);
    if (!item || !std::isfinite(width) || !std::isfinite(height) ||
        width<=0 || height<=0 || width>10000 || height>10000) return 0;
    constexpr double rates[]={40.,75.,120.};
    return std::max(0.01,std::round(width*height*rates[item->style]*100.)/100.);
}
inline double part_decal_cost(const Json& part) {
    const auto it=part.find("decals");
    if (it==part.end() || !it->is_array()) return 0;
    double sum=0;
    for (const auto& mark:*it)
        sum+=decal_cost(text(mark,"id"),number(mark,"width"),number(mark,"height"));
    return sum;
}
}
