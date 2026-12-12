#include "debug_hardware_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "advapi32.lib")
#endif

namespace moonflight::diagnostics {
namespace {
Json unavailable_metrics() {
    return {{"available",false},{"sampleIntervalSeconds",1.0},{"cpuSampleWindowSeconds",nullptr},
        {"processCpuPercent",nullptr},{"systemCpuPercent",nullptr},
        {"processWorkingSetBytes",nullptr},{"processPrivateBytes",nullptr},
        {"processPeakWorkingSetBytes",nullptr},
        {"systemPhysicalTotalBytes",nullptr},{"systemPhysicalAvailableBytes",nullptr},
        {"systemPhysicalUsedBytes",nullptr},{"systemPhysicalLoadPercent",nullptr},
        {"cpuName","N/A"},{"logicalProcessors",nullptr},{"processId",nullptr},
        {"gpuAvailable",false},{"gpuName","N/A"},
        {"gpuDedicatedTotalBytes",nullptr},{"gpuSharedLimitBytes",nullptr},
        {"processGpuLocalUsageBytes",nullptr},{"processGpuNonLocalUsageBytes",nullptr},
        {"gpuLocalBudgetBytes",nullptr},{"gpuNonLocalBudgetBytes",nullptr},
        {"processGpu3DEnginePercent",nullptr},{"processGpuBusiestEnginePercent",nullptr},
        {"gpuUtilizationAvailable",false},{"gpuUtilizationReason","not sampled"},
        {"gpuMemoryScope","DXGI current-process usage, local/nonlocal segment; not total adapter usage"},
        {"gpuUtilizationScope","current process, selected adapter, busiest engine / busiest 3D engine; not whole-system GPU load"}};
}
#ifdef _WIN32
uint64_t file_time(const FILETIME& at) {
    return (uint64_t(at.dwHighDateTime)<<32)|uint64_t(at.dwLowDateTime);
}
std::string utf8(const wchar_t* value) {
    if(!value||!*value)return {};
    const int bytes=WideCharToMultiByte(CP_UTF8,0,value,-1,nullptr,0,nullptr,nullptr);
    if(bytes<=1)return {};
    std::string output(size_t(bytes),'\0');
    WideCharToMultiByte(CP_UTF8,0,value,-1,output.data(),bytes,nullptr,nullptr);
    output.resize(size_t(bytes-1));return output;
}
std::string cpu_name() {
    wchar_t value[256]={};DWORD bytes=DWORD(sizeof(value));
    if(RegGetValueW(HKEY_LOCAL_MACHINE,L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
        L"ProcessorNameString",RRF_RT_REG_SZ,nullptr,value,&bytes)!=ERROR_SUCCESS)return "N/A";
    auto result=utf8(value);const auto start=result.find_first_not_of(" \t");
    if(start==std::string::npos)return "N/A";
    return result.substr(start,result.find_last_not_of(" \t")-start+1);
}
std::string lower_ascii(std::string text) {
    for(char& c:text)if(c>='A'&&c<='Z')c=char(c-'A'+'a');return text;
}
std::string luid_instance(LUID id) {
    char text[64]={};
    std::snprintf(text,sizeof(text),"luid_0x%08lx_0x%08lx",static_cast<unsigned long>(id.HighPart),static_cast<unsigned long>(id.LowPart));
    return lower_ascii(text);
}
#endif
}

struct HardwareMetricsSampler::State {
    Json values=unavailable_metrics();
    double last_sample=-std::numeric_limits<double>::infinity();
#ifdef _WIN32
    bool initialized=false,cpu_baseline=false,process_baseline=false;
    uint64_t previous_idle=0,previous_kernel=0,previous_user=0,previous_process=0;
    double previous_process_seconds=0;
    DWORD logical_processors=1;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    std::string adapter_luid;
    PDH_HQUERY gpu_query=nullptr;
    PDH_HCOUNTER gpu_counter=nullptr;
    bool pdh_has_baseline=false;

    ~State(){if(gpu_query)PdhCloseQuery(gpu_query);}

    void initialize(const std::string& renderer_name) {
        initialized=true;values["available"]=true;values["cpuName"]=cpu_name();
        DWORD processors=GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        if(!processors){SYSTEM_INFO info={};GetNativeSystemInfo(&info);processors=info.dwNumberOfProcessors;}
        logical_processors=std::max<DWORD>(1,processors);
        values["logicalProcessors"]=logical_processors;values["processId"]=GetCurrentProcessId();
        values["cpuPercentScope"]="process CPU time / elapsed wall time / active logical processors, 0..100";
        values["systemCpuScope"]="GetSystemTimes active processor group; whole machine on systems with one processor group";

        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
        if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))){
            values["gpuUnavailableReason"]="DXGI factory unavailable";return;
        }
        Microsoft::WRL::ComPtr<IDXGIAdapter1> chosen;
        DXGI_ADAPTER_DESC1 chosen_desc={};bool matched=false;
        const auto wanted=lower_ascii(renderer_name);
        for(UINT index=0;;++index){
            Microsoft::WRL::ComPtr<IDXGIAdapter1> candidate;
            const HRESULT found=factory->EnumAdapters1(index,&candidate);
            if(found==DXGI_ERROR_NOT_FOUND)break;
            if(FAILED(found))break;
            DXGI_ADAPTER_DESC1 desc={};if(FAILED(candidate->GetDesc1(&desc)))continue;
            if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)continue;
            const auto description=lower_ascii(utf8(desc.Description));
            const bool name_matches=!wanted.empty()&&!description.empty()&&(description==wanted||wanted.find(description)!=std::string::npos);
            if(!chosen||(name_matches&&!matched)||(!matched&&!name_matches&&desc.DedicatedVideoMemory>chosen_desc.DedicatedVideoMemory)){
                chosen=candidate;chosen_desc=desc;matched=name_matches;
            }
        }
        if(!chosen){values["gpuUnavailableReason"]="No hardware DXGI adapter";return;}
        values["gpuAvailable"]=true;values["gpuName"]=utf8(chosen_desc.Description);
        values["gpuDedicatedTotalBytes"]=uint64_t(chosen_desc.DedicatedVideoMemory);
        values["gpuSharedLimitBytes"]=uint64_t(chosen_desc.SharedSystemMemory);
        values["gpuAdapterSelection"]=matched?"matched rendering adapter name":"largest dedicated-memory hardware adapter; renderer match unavailable";
        values["gpuAdapterMatchesRenderer"]=matched;
        values["gpuVendorId"]=chosen_desc.VendorId;values["gpuDeviceId"]=chosen_desc.DeviceId;
        adapter_luid=luid_instance(chosen_desc.AdapterLuid);values["gpuAdapterLuid"]=adapter_luid;
        chosen.As(&adapter);
        if(!adapter)values["gpuMemoryUnavailableReason"]="IDXGIAdapter3 unavailable";
        if(PdhOpenQueryW(nullptr,0,&gpu_query)!=ERROR_SUCCESS){gpu_query=nullptr;values["gpuUtilizationReason"]="PDH query unavailable";return;}
        const auto path=L"\\GPU Engine(pid_"+std::to_wstring(GetCurrentProcessId())+L"_*)\\Utilization Percentage";
        const PDH_STATUS added=PdhAddEnglishCounterW(gpu_query,path.c_str(),0,&gpu_counter);
        if(added!=ERROR_SUCCESS){gpu_counter=nullptr;values["gpuUtilizationReason"]="GPU Engine performance counter unavailable";return;}
        values["gpuUtilizationReason"]="waiting for second PDH sample";
    }

    void collect(double seconds) {
        for(const auto* key:{"processWorkingSetBytes","processPrivateBytes","processPeakWorkingSetBytes",
            "systemPhysicalTotalBytes","systemPhysicalAvailableBytes","systemPhysicalUsedBytes","systemPhysicalLoadPercent",
            "processCpuPercent","systemCpuPercent","cpuSampleWindowSeconds","processGpuLocalUsageBytes","processGpuNonLocalUsageBytes",
            "gpuLocalBudgetBytes","gpuNonLocalBudgetBytes"})values[key]=nullptr;
        MEMORYSTATUSEX memory={};memory.dwLength=sizeof(memory);
        if(GlobalMemoryStatusEx(&memory)){
            values["systemPhysicalTotalBytes"]=uint64_t(memory.ullTotalPhys);
            values["systemPhysicalAvailableBytes"]=uint64_t(memory.ullAvailPhys);
            values["systemPhysicalUsedBytes"]=uint64_t(memory.ullTotalPhys-memory.ullAvailPhys);
            values["systemPhysicalLoadPercent"]=memory.dwMemoryLoad;
        }
        PROCESS_MEMORY_COUNTERS_EX process_memory={};process_memory.cb=sizeof(process_memory);
        if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process_memory),sizeof(process_memory))){
            values["processWorkingSetBytes"]=uint64_t(process_memory.WorkingSetSize);
            values["processPrivateBytes"]=uint64_t(process_memory.PrivateUsage);
            values["processPeakWorkingSetBytes"]=uint64_t(process_memory.PeakWorkingSetSize);
        }
        FILETIME idle={},kernel={},user={};
        if(GetSystemTimes(&idle,&kernel,&user)){
            const uint64_t i=file_time(idle),k=file_time(kernel),u=file_time(user);
            if(cpu_baseline&&k>=previous_kernel&&u>=previous_user&&i>=previous_idle){
                const uint64_t total=(k-previous_kernel)+(u-previous_user),idle_delta=i-previous_idle;
                if(total)values["systemCpuPercent"]=std::clamp(100.0*(double(total)-double(idle_delta))/double(total),0.0,100.0);
            }
            previous_idle=i;previous_kernel=k;previous_user=u;cpu_baseline=true;
        }
        FILETIME created={},exited={},process_kernel={},process_user={};
        if(GetProcessTimes(GetCurrentProcess(),&created,&exited,&process_kernel,&process_user)){
            const uint64_t total=file_time(process_kernel)+file_time(process_user);
            const double elapsed=seconds-previous_process_seconds;
            values["cpuSampleWindowSeconds"]=process_baseline&&elapsed>0?Json(elapsed):Json(nullptr);
            if(process_baseline&&elapsed>0&&total>=previous_process)
                values["processCpuPercent"]=std::clamp(double(total-previous_process)*1e-7/elapsed/double(logical_processors)*100.0,0.0,100.0);
            previous_process=total;previous_process_seconds=seconds;process_baseline=true;
        }
        if(adapter){
            DXGI_QUERY_VIDEO_MEMORY_INFO info={};
            if(SUCCEEDED(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info))){
                values["processGpuLocalUsageBytes"]=uint64_t(info.CurrentUsage);values["gpuLocalBudgetBytes"]=uint64_t(info.Budget);
            }
            if(SUCCEEDED(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL,&info))){
                values["processGpuNonLocalUsageBytes"]=uint64_t(info.CurrentUsage);values["gpuNonLocalBudgetBytes"]=uint64_t(info.Budget);
            }
        }
        collect_gpu();
    }

    void collect_gpu() {
        values["processGpu3DEnginePercent"]=nullptr;values["processGpuBusiestEnginePercent"]=nullptr;
        values["gpuUtilizationAvailable"]=false;
        if(!gpu_query||!gpu_counter)return;
        const auto collected=PdhCollectQueryData(gpu_query);
        if(collected!=ERROR_SUCCESS){values["gpuUtilizationReason"]="PDH sample unavailable";return;}
        if(!pdh_has_baseline){pdh_has_baseline=true;values["gpuUtilizationReason"]="waiting for second PDH sample";return;}
        DWORD bytes=0,count=0;PDH_STATUS status=PdhGetFormattedCounterArrayW(gpu_counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,nullptr);
        if(status!=PDH_MORE_DATA||!bytes||bytes>4*1024*1024){values["gpuUtilizationReason"]="No GPU engine samples for this process";return;}
        // Array storage uses the alignment required by PDH_FMT_COUNTERVALUE_ITEM_W.
        std::vector<std::max_align_t> storage((bytes+sizeof(std::max_align_t)-1)/sizeof(std::max_align_t));
        auto* items=reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(storage.data());
        status=PdhGetFormattedCounterArrayW(gpu_counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,items);
        if(status!=ERROR_SUCCESS){values["gpuUtilizationReason"]="GPU engine sample changed; retry next second";return;}
        bool any=false,any_3d=false;double busiest=0,busiest_3d=0;unsigned matching=0;
        for(DWORD n=0;n<count;++n){
            const auto& item=items[n];if(item.FmtValue.CStatus!=PDH_CSTATUS_VALID_DATA&&item.FmtValue.CStatus!=PDH_CSTATUS_NEW_DATA)continue;
            const auto instance=lower_ascii(utf8(item.szName));
            if(instance.find(adapter_luid)==std::string::npos)continue;
            const double usage=item.FmtValue.doubleValue;if(!std::isfinite(usage)||usage<0)continue;
            any=true;++matching;busiest=std::max(busiest,std::clamp(usage,0.0,100.0));
            if(instance.find("engtype_3d")!=std::string::npos){any_3d=true;busiest_3d=std::max(busiest_3d,std::clamp(usage,0.0,100.0));}
        }
        if(any){values["processGpuBusiestEnginePercent"]=busiest;values["gpuUtilizationAvailable"]=true;}
        if(any_3d)values["processGpu3DEnginePercent"]=busiest_3d;
        values["gpuEngineSamples"]=matching;
        values["gpuUtilizationReason"]=any?"measured via Windows GPU Engine counters":"No matching selected-adapter GPU engines for this process";
    }
#endif
};

HardwareMetricsSampler::HardwareMetricsSampler():state_(std::make_unique<State>()){}
HardwareMetricsSampler::~HardwareMetricsSampler()=default;

Json HardwareMetricsSampler::sample(double monotonic_seconds,const std::string& renderer_gpu_name) {
    auto& state=*state_;
    if(!std::isfinite(monotonic_seconds))monotonic_seconds=0;
#ifdef _WIN32
    if(!state.initialized)state.initialize(renderer_gpu_name);
    if(monotonic_seconds<state.last_sample||monotonic_seconds-state.last_sample>=1.0){
        // Reopening F3 after a long hidden interval starts a fresh rate window,
        // rather than presenting the whole hidden interval as current CPU/GPU.
        if(monotonic_seconds<state.last_sample||monotonic_seconds-state.last_sample>3.0){
            state.cpu_baseline=false;state.process_baseline=false;state.pdh_has_baseline=false;
        }
        state.collect(monotonic_seconds);state.last_sample=monotonic_seconds;
        state.values["sampleTimeSeconds"]=monotonic_seconds;
    }
#else
    (void)renderer_gpu_name;
    state.values["unavailableReason"]="Windows hardware sampler unavailable on this platform";
    state.last_sample=monotonic_seconds;
#endif
    Json result=state.values;
    result["sampleAgeSeconds"]=std::isfinite(state.last_sample)?std::max(0.0,monotonic_seconds-state.last_sample):0.0;
    return result;
}

} // namespace moonflight::diagnostics
