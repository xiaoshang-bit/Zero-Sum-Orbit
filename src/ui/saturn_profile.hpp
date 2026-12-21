#pragma once
#include "planetary_ring_model.hpp"
#include "planetary_ring_palette.hpp"
#include <algorithm>

namespace moonflight::planetary_rings {
// One texel per km for the C, B and A rings and Cassini Division.
// Pack the entire 1D mip chain into a small 2D texture. This avoids the
// GPU's row-size limit and keeps the same radial resolution at every angle.
inline constexpr int atlas_width=256, atlas_height=512, profile_size=65536;
inline constexpr int profile_origin=74000;
inline constexpr int main_end=SATURN_FIRST_KM+int(SATURN_OPACITY.size());
static_assert(main_end<=profile_origin+profile_size && atlas_width*atlas_height==2*profile_size);

inline std::vector<uint8_t> saturn_profile(){
    std::vector<uint8_t> rgba(atlas_width*atlas_height*4,0);
    const auto& regions=bands("saturn");
    const auto& holes=gaps("saturn");
    auto band=regions.begin();
    auto gap=holes.begin();
    auto narrow=saturn_ringlets.begin();
    for(int km=SATURN_FIRST_KM;km<main_end;++km){
        while(band!=regions.end() && km>=band->outer)++band;
        if(band==regions.end() || km<band->inner)continue;
        while(gap!=holes.end() && km>=gap->outer)++gap;
        while(narrow!=saturn_ringlets.end() && km>=narrow->outer)++narrow;
        double opacity=SATURN_OPACITY[km-SATURN_FIRST_KM]/255.;
        if(gap!=holes.end() && km>=gap->inner)opacity=0.;
        if(narrow!=saturn_ringlets.end() && km>=narrow->inner)
            opacity=1.-std::exp(-narrow->optical_depth);
        // Approximate lit-side scattering, preserving tenuous C-ring
        // plateaus and contrast between the optically thick B-ring zones.
        const double alpha=1.-std::pow(1.-opacity,1.45);
        const int at=4*(km-profile_origin);
        for(int c=0;c<3;++c)
            rgba[at+c]=uint8_t(std::lround(255.*alpha*band->color[c]));
        rgba[at+3]=uint8_t(std::lround(255.*alpha));
    }
    // Average premultiplied light and coverage together. Narrow ringlets
    // fade continuously at distance without coloring adjacent empty space.
    int src=0;
    for(int count=profile_size;count>1;count/=2){
        const int dest=src+count;
        for(int i=0;i<count/2;++i){
            for(int c=0;c<4;++c){
                const int j=4*(src+2*i)+c;
                rgba[4*(dest+i)+c]=uint8_t((rgba[j]+rgba[j+4]+1)/2);
            }
        }
        src=dest;
    }
    return rgba;
}
}
