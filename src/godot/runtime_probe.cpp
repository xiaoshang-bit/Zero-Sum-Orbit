#include "runtime_probe.hpp"
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <algorithm>
#include <filesystem>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../../tools/probe/probe_shared.hpp"
#endif

namespace moonflight::diagnostics {
namespace {
constexpr uint64_t log_limit=8*1024*1024;
constexpr size_t record_limit=1024*1024;
#ifdef _WIN32
std::string utc_timestamp(){
    SYSTEMTIME at;GetSystemTime(&at);char text[32];
    std::snprintf(text,sizeof(text),"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",unsigned(at.wYear),unsigned(at.wMonth),unsigned(at.wDay),unsigned(at.wHour),unsigned(at.wMinute),unsigned(at.wSecond),unsigned(at.wMilliseconds));return text;
}
bool write_all(HANDLE handle,const std::string& text){
    size_t offset=0;while(offset<text.size()){DWORD written=0;DWORD count=DWORD(std::min<size_t>(text.size()-offset,1024*1024));if(!WriteFile(handle,text.data()+offset,count,&written,nullptr)||!written)return false;offset+=written;}return true;
}
HANDLE open_log(const std::wstring& path,DWORD disposition){return CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,disposition,FILE_ATTRIBUTE_NORMAL,nullptr);}
bool write_atomic(const std::wstring& path,const std::string& text){
    auto temporary=path+L".tmp";HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return false;
    bool success=write_all(file,text);if(success)success=FlushFileBuffers(file)!=0;CloseHandle(file);return success&&MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
}
#endif
}

RuntimeProbe::~RuntimeProbe() noexcept {stop();}

bool RuntimeProbe::start(const std::wstring& user_dir,ProbeStartError* error) noexcept {
    if(error)*error={};
    try{
        std::lock_guard<std::mutex> lock(mutex_);stop_locked();directory_.clear();log_path_.clear();health_path_.clear();
#ifdef _WIN32
        auto fail=[&](const char* stage,DWORD code){if(error)*error={stage,code};stopped_=true;close_shared_locked();close_locked();return false;};
        if(user_dir.empty())return fail("empty_user_directory",ERROR_PATH_NOT_FOUND);
        std::filesystem::path root=std::filesystem::path(user_dir)/L"diagnostics";std::error_code directory_error;std::filesystem::create_directories(root,directory_error);if(directory_error)return fail("create_diagnostics_directory",DWORD(directory_error.value()));
        SYSTEMTIME at;GetSystemTime(&at);wchar_t name[96];
        std::swprintf(name,sizeof(name)/sizeof(name[0]),L"%04u%02u%02u_%02u%02u%02u_%lu",unsigned(at.wYear),unsigned(at.wMonth),unsigned(at.wDay),unsigned(at.wHour),unsigned(at.wMinute),unsigned(at.wSecond),GetCurrentProcessId());
        bool created=false;for(unsigned attempt=0;attempt<64;++attempt){auto candidate=root/(std::wstring(name)+(attempt?L"_"+std::to_wstring(attempt):L""));if(CreateDirectoryW(candidate.c_str(),nullptr)){directory_=candidate.wstring();created=true;break;}DWORD code=GetLastError();if(code!=ERROR_ALREADY_EXISTS)return fail("create_session_directory",code);}if(!created)return fail("create_unique_session_directory",ERROR_ALREADY_EXISTS);
        log_path_=(std::filesystem::path(directory_)/L"runtime_events.jsonl").wstring();health_path_=(std::filesystem::path(directory_)/L"runtime_health.json").wstring();
        HANDLE file=open_log(log_path_,CREATE_NEW);if(file==INVALID_HANDLE_VALUE)return fail("create_runtime_log",GetLastError());log_handle_=file;
        start_tick_=GetTickCount64();last_health_tick_=start_tick_;log_bytes_=0;last_health_=Json::object();stopped_=false;enabled_.store(true,std::memory_order_relaxed);
        auto mapping_name=L"Local\\MoonFlightProbe_"+std::to_wstring(GetCurrentProcessId());
        HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,DWORD(sizeof(ProbeSharedState)),mapping_name.c_str());
        if(mapping){mapping_handle_=mapping;auto* shared=static_cast<ProbeSharedState*>(MapViewOfFile(mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(ProbeSharedState)));if(shared){shared_state_=shared;InterlockedExchange(&shared->sequence,1);shared->version=1;shared->process_id=GetCurrentProcessId();shared->reserved=0;shared->phase_uptime_ms=GetTickCount64();shared->process_frames=0;std::memset(shared->phase,0,sizeof(shared->phase));std::memcpy(shared->phase,"startup",7);MemoryBarrier();InterlockedExchange(&shared->sequence,2);phase_enabled_.store(true,std::memory_order_release);}}
        if(!append_locked("startup",{{"formatVersion",1},{"logFileBytesLimit",log_limit},{"logFilesLimit",3},{"sharedPhaseEnabled",phase_enabled_.load(std::memory_order_relaxed)}}))return fail("write_runtime_log",GetLastError());if(!health_locked(last_health_,false))return fail("write_runtime_health",GetLastError());
        auto latest=record_locked("session_start",Json::object());latest.erase("fields");latest["path"]=std::filesystem::path(directory_).u8string();latest["sessionDirectoryTimeZone"]="UTC";write_atomic((root/L"latest_session.json").wstring(),latest.dump(2)+'\n');return enabled();
#else
        (void)user_dir;if(error)*error={"unsupported_platform",0};return false;
#endif
    }catch(const std::filesystem::filesystem_error& failure){if(error)*error={"filesystem_exception",uint32_t(failure.code().value())};close_shared_locked();close_locked();return false;}
    catch(...){if(error)*error={"startup_exception",31};close_shared_locked();close_locked();return false;}
}

Json RuntimeProbe::record_locked(const std::string& name,const Json& fields) const {
#ifdef _WIN32
    auto tick=GetTickCount64();return {{"timestampUtc",utc_timestamp()},{"uptimeMs",tick-start_tick_},{"systemUptimeMs",tick},{"processId",GetCurrentProcessId()},{"threadId",GetCurrentThreadId()},{"event",name},{"fields",fields}};
#else
    return {{"event",name},{"fields",fields}};
#endif
}

bool RuntimeProbe::rotate_locked(){
#ifdef _WIN32
    if(log_handle_){FlushFileBuffers(static_cast<HANDLE>(log_handle_));CloseHandle(static_cast<HANDLE>(log_handle_));log_handle_=nullptr;}
    // These are the probe's three fixed log names inside its unique session.
    auto first=log_path_+L".1",second=log_path_+L".2";
    DWORD attr=GetFileAttributesW(second.c_str());if(attr!=INVALID_FILE_ATTRIBUTES&&!DeleteFileW(second.c_str()))return false;
    attr=GetFileAttributesW(first.c_str());if(attr!=INVALID_FILE_ATTRIBUTES&&!MoveFileExW(first.c_str(),second.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return false;
    if(!MoveFileExW(log_path_.c_str(),first.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return false;
    HANDLE file=open_log(log_path_,CREATE_NEW);if(file==INVALID_HANDLE_VALUE)return false;log_handle_=file;log_bytes_=0;return true;
#else
    return false;
#endif
}

bool RuntimeProbe::append_locked(const std::string& name,const Json& fields){
#ifdef _WIN32
    if(!log_handle_)return false;
    auto record=record_locked(name,fields);auto text=record.dump(-1,' ',false,Json::error_handler_t::replace);if(text.size()>record_limit){record["fields"]={{"truncated",true},{"originalRecordBytes",text.size()}};text=record.dump();}text+='\n';
    if(log_bytes_+text.size()>log_limit&&!rotate_locked()){enabled_.store(false,std::memory_order_relaxed);return false;}
    if(!write_all(static_cast<HANDLE>(log_handle_),text)||!FlushFileBuffers(static_cast<HANDLE>(log_handle_))){close_locked();return false;}log_bytes_+=text.size();return true;
#else
    (void)name;(void)fields;return false;
#endif
}

bool RuntimeProbe::health_locked(const Json& fields,bool clean_shutdown){
#ifdef _WIN32
    if(health_path_.empty())return false;
    Json health=fields.is_object()?fields:Json{{"fields",fields}};auto metadata=record_locked(clean_shutdown?"shutdown":"heartbeat",Json::object());metadata.erase("fields");health.update(metadata);health["cleanShutdown"]=clean_shutdown;
    auto text=health.dump(2,' ',false,Json::error_handler_t::replace);if(text.size()>record_limit)return false;text+='\n';return write_atomic(health_path_,text);
#else
    (void)fields;(void)clean_shutdown;return false;
#endif
}

void RuntimeProbe::event(const std::string& name,const Json& fields) noexcept {
    try{std::lock_guard<std::mutex> lock(mutex_);if(!stopped_)append_locked(name,fields);}catch(...){}
}

void RuntimeProbe::heartbeat(const Json& fields) noexcept {
    try{
        std::lock_guard<std::mutex> lock(mutex_);if(stopped_)return;
#ifdef _WIN32
        auto tick=GetTickCount64();if(tick-last_health_tick_<1000)return;last_health_tick_=tick;
#endif
        last_health_=fields;health_locked(fields,false);append_locked("heartbeat",fields);
    }catch(...){}
}

void RuntimeProbe::phase(const std::string& name,uint64_t process_frames) noexcept {
#ifdef _WIN32
    if(!phase_enabled_.load(std::memory_order_acquire)||phase_busy_.test_and_set(std::memory_order_acquire))return;
    if(phase_enabled_.load(std::memory_order_relaxed)&&shared_state_){
        auto* shared=static_cast<ProbeSharedState*>(shared_state_);long sequence=InterlockedCompareExchange(&shared->sequence,0,0);
        long writing=static_cast<long>(static_cast<unsigned long>(sequence)+1UL),finished=static_cast<long>(static_cast<unsigned long>(sequence)+2UL);
        if(!(sequence&1)&&InterlockedCompareExchange(&shared->sequence,writing,sequence)==sequence){size_t count=std::min(name.size(),sizeof(shared->phase)-1);shared->phase_uptime_ms=GetTickCount64();shared->process_frames=process_frames;std::memcpy(shared->phase,name.data(),count);shared->phase[count]=0;MemoryBarrier();InterlockedExchange(&shared->sequence,finished);}
    }
    phase_busy_.clear(std::memory_order_release);
#else
    (void)name;(void)process_frames;
#endif
}

void RuntimeProbe::close_locked() noexcept {
#ifdef _WIN32
    if(log_handle_){FlushFileBuffers(static_cast<HANDLE>(log_handle_));CloseHandle(static_cast<HANDLE>(log_handle_));log_handle_=nullptr;}
#endif
    enabled_.store(false,std::memory_order_relaxed);
}

void RuntimeProbe::close_shared_locked() noexcept {
    phase_enabled_.store(false,std::memory_order_release);
#ifdef _WIN32
    // phase() does only bounded memory writes. New calls now return immediately;
    // wait for the one in-flight writer before releasing its mapped memory.
    while(phase_busy_.test_and_set(std::memory_order_acquire))SwitchToThread();
    if(shared_state_){UnmapViewOfFile(shared_state_);shared_state_=nullptr;}if(mapping_handle_){CloseHandle(static_cast<HANDLE>(mapping_handle_));mapping_handle_=nullptr;}
    phase_busy_.clear(std::memory_order_release);
#endif
}

void RuntimeProbe::stop_locked(){
    if(stopped_)return;stopped_=true;
    try{append_locked("shutdown",{{"cleanShutdown",true}});health_locked(last_health_,true);}catch(...){}
    close_shared_locked();close_locked();
}

void RuntimeProbe::stop() noexcept {try{std::lock_guard<std::mutex> lock(mutex_);stop_locked();}catch(...){close_shared_locked();close_locked();}}
std::wstring RuntimeProbe::session_directory() const {std::lock_guard<std::mutex> lock(mutex_);return directory_;}
std::wstring RuntimeProbe::heartbeat_path() const {std::lock_guard<std::mutex> lock(mutex_);return health_path_;}

} // namespace moonflight::diagnostics
