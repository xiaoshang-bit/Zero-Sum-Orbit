#pragma once
#include "catalog.hpp"

namespace moonflight {
// Editor-only seats. Flight topology uses actual surviving material and never
// applies these authored attachment poses.
Json capture_surface_attachments(const Catalog&,const Json& parts);
void follow_surface_attachments(const Catalog&,const Json& before,Json& parts,const Json& attachments);
void refresh_surface_attachments(const Catalog&,Json& parts);
}
