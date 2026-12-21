#pragma once
#include <string_view>

namespace moonflight {
// Keep all six original definitions available to blueprints and flight saves.
// Only the new-part palette and the designer template list hide these sizes.
inline bool legacy_separator_id(std::string_view id){
    return id=="structural-radial-pinch"||id=="structural-radial-titan"||id=="structural-radial-bronto"||
           id=="structural-decoupler-pinch"||id=="structural-decoupler-titan"||id=="structural-decoupler-bronto";
}
}
