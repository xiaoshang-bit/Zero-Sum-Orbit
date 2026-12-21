#include "app.hpp"
#include "core/systems.hpp"
#include "core/simulation_workers.hpp"
#include "ui/lunar_motion.hpp"
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;
static void initialize_moonflight(ModuleInitializationLevel level) {
    if(level!=MODULE_INITIALIZATION_LEVEL_SCENE)return;
    GDREGISTER_CLASS(MoonFlightCanvas);
    GDREGISTER_CLASS(LunarMotion);
    GDREGISTER_CLASS(MoonFlightApp);
}
static void uninitialize_moonflight(ModuleInitializationLevel level) {if(level==MODULE_INITIALIZATION_LEVEL_SCENE){moonflight::shutdown_system_workers();moonflight::shutdown_simulation_workers();clear_part_visual_cache();clear_designer_visual_cache();clear_sensor_visual_cache();}}
extern "C" {
GDExtensionBool GDE_EXPORT moonflight_library_init(GDExtensionInterfaceGetProcAddress get_proc_address,GDExtensionClassLibraryPtr library,GDExtensionInitialization* initialization) {
    GDExtensionBinding::InitObject init(get_proc_address,library,initialization);
    init.register_initializer(initialize_moonflight);
    init.register_terminator(uninitialize_moonflight);
    init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}
}
