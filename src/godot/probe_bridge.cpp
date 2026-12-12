#include "godot/app.hpp"
#include "core/version.hpp"
#include "godot/runtime_probe.hpp"
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <windows.h>
#include <vector>

namespace godot {
namespace {
std::string utf8(const String& s){return s.utf8().get_data();}
std::wstring wide(const String& s){auto chars=s.utf16();return std::wstring(reinterpret_cast<const wchar_t*>(chars.get_data()),size_t(chars.length()));}
std::wstring quote_windows_path(const std::wstring& path){return L"\""+path+L"\"";}
}
void MoonFlightApp::probe_event(const std::string& name,const moonflight::Json& fields){if(runtime_probe)runtime_probe->event(name,fields);}
void MoonFlightApp::probe_phase(const std::string& name){if(runtime_probe)runtime_probe->phase(name,process_count);}
void MoonFlightApp::start_runtime_probe(){
    runtime_probe=std::make_unique<moonflight::diagnostics::RuntimeProbe>();
    const String user_directory=ProjectSettings::get_singleton()->globalize_path("user://");
    moonflight::diagnostics::ProbeStartError user_error,fallback_error;
    bool fallback=false;
    if(!runtime_probe->start(wide(user_directory),&user_error)){
        UtilityFunctions::printerr("MOONFLIGHT_PROBE_PATH_FAILED path=",user_directory," stage=",user_error.stage," Win32=",int64_t(user_error.win32_error));
        const String executable_directory=OS::get_singleton()->get_executable_path().get_base_dir();
        if(!runtime_probe->start(wide(executable_directory),&fallback_error)){
            UtilityFunctions::printerr("MOONFLIGHT_PROBE_UNAVAILABLE fallback=",executable_directory," stage=",fallback_error.stage," Win32=",int64_t(fallback_error.win32_error));return;
        }
        fallback=true;
    }
    auto directory=runtime_probe->session_directory();
    UtilityFunctions::print("MOONFLIGHT_PROBE_SESSION ",String::utf16(reinterpret_cast<const char16_t*>(directory.c_str()))," source=",fallback?"executable_directory_fallback":"user_directory");
    probe_event("diagnostic_directory",{{"source",fallback?"executable_directory_fallback":"user_directory"},{"userDirectory",utf8(user_directory)},{"userDirectoryFailureStage",user_error.stage},{"userDirectoryWin32Error",user_error.win32_error}});
    auto version=Engine::get_singleton()->get_version_info();
    probe_event("application_start",{{"build",moonflight::APP_VERSION},{"engine",utf8(String(version.get("string",String())))},{"engineHash",utf8(String(version.get("hash",String())))},{"displayServer",utf8(DisplayServer::get_singleton()->get_name())},{"pointerBits",sizeof(void*)*8},{"logicalProcessors",OS::get_singleton()->get_processor_count()}});
    auto* rendering=RenderingServer::get_singleton();
    // These signals bracket engine drawing submission; they are not GPU timers.
    rendering->connect("frame_pre_draw",callable_mp(this,&MoonFlightApp::probe_render_pre_draw));
    rendering->connect("frame_post_draw",callable_mp(this,&MoonFlightApp::probe_render_post_draw));
    probe_event("renderer",{{"adapter",utf8(rendering->get_video_adapter_name())},{"vendor",utf8(rendering->get_video_adapter_vendor())},{"api",utf8(rendering->get_video_adapter_api_version())}});
    String helper=OS::get_singleton()->get_executable_path().get_base_dir().path_join("MoonFlightProbe.exe");
    if(!FileAccess::file_exists(helper))helper=ProjectSettings::get_singleton()->globalize_path("res://bin/MoonFlightProbe.exe");
    if(!FileAccess::file_exists(helper)){probe_event("monitor_unavailable",{{"reason","helper_executable_missing"}});return;}
    auto executable=wide(helper);
    std::wstring command=quote_windows_path(executable)+L" --pid "+std::to_wstring(GetCurrentProcessId())+L" --output "+quote_windows_path(directory)+L" --heartbeat "+quote_windows_path(runtime_probe->heartbeat_path());
    // Restrict inherited handles to the diagnostic file and NUL input. A helper
    // that exits before its first sample still leaves its error in this file.
    const auto stderr_path=directory+L"\\monitor_stderr.log";
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    HANDLE stderr_file=CreateFileW(stderr_path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,&security,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    DWORD redirect_error=stderr_file==INVALID_HANDLE_VALUE?GetLastError():0;
    HANDLE null_input=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(null_input==INVALID_HANDLE_VALUE&&!redirect_error)redirect_error=GetLastError();
    if(redirect_error){if(stderr_file!=INVALID_HANDLE_VALUE)CloseHandle(stderr_file);if(null_input!=INVALID_HANDLE_VALUE)CloseHandle(null_input);probe_event("monitor_unavailable",{{"reason","stderr_redirect_failed"},{"win32Error",redirect_error}});return;}
    SIZE_T attribute_bytes=0;InitializeProcThreadAttributeList(nullptr,1,0,&attribute_bytes);
    std::vector<unsigned char> attributes(attribute_bytes);auto* attribute_list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    bool initialized=InitializeProcThreadAttributeList(attribute_list,1,0,&attribute_bytes)!=FALSE;
    HANDLE inherited_handles[]{stderr_file,null_input};
    bool configured=initialized&&UpdateProcThreadAttribute(attribute_list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited_handles,sizeof(inherited_handles),nullptr,nullptr)!=FALSE;
    if(!configured){DWORD error=GetLastError();if(initialized)DeleteProcThreadAttributeList(attribute_list);CloseHandle(stderr_file);CloseHandle(null_input);probe_event("monitor_unavailable",{{"reason","stderr_handle_configuration_failed"},{"win32Error",error}});return;}
    STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;startup.StartupInfo.hStdError=stderr_file;startup.StartupInfo.hStdOutput=stderr_file;startup.StartupInfo.hStdInput=null_input;startup.lpAttributeList=attribute_list;PROCESS_INFORMATION process{};
    bool launched=CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&process)!=FALSE;
    DWORD error=launched?0:GetLastError();
    DeleteProcThreadAttributeList(attribute_list);CloseHandle(stderr_file);CloseHandle(null_input);
    if(launched){probe_event("monitor_started",{{"monitorProcessId",process.dwProcessId},{"stderrFile","monitor_stderr.log"}});if(WaitForSingleObject(process.hProcess,0)==WAIT_OBJECT_0){DWORD exit_code=0;bool read_exit=GetExitCodeProcess(process.hProcess,&exit_code)!=FALSE;probe_event("monitor_exited_immediately",{{"exitCode",exit_code},{"win32Error",read_exit?0:GetLastError()}});}CloseHandle(process.hThread);CloseHandle(process.hProcess);}
    else probe_event("monitor_unavailable",{{"reason","create_process_failed"},{"win32Error",error}});
}
void MoonFlightApp::probe_render_pre_draw(){++render_pre_draw_count;render_started_us=Time::get_singleton()->get_ticks_usec();probe_phase("render-pre-draw");}
void MoonFlightApp::probe_render_post_draw(){++render_post_draw_count;if(render_started_us)last_render_signal_ms=(Time::get_singleton()->get_ticks_usec()-render_started_us)/1000.;probe_phase("render-post-draw");}
}
