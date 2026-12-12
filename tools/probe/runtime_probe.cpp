// Local diagnostic companion. It observes only the game that created it, never
// terminates that process, and deliberately does not capture memory dumps.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <nlohmann/json.hpp>
#include "probe_shared.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "Psapi.lib")

namespace {
using Json = nlohmann::json;
using moonflight::diagnostics::ProbeSharedState;
constexpr std::uint64_t kLogBytes = 8ULL * 1024 * 1024;
constexpr DWORD kSampleMs = 1000;
constexpr std::uint64_t kStallMs = 8000;
constexpr DWORD kHeartbeatLimit = 64 * 1024;

struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE handle = INVALID_HANDLE_VALUE) : value(handle) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(other.value) { other.value = INVALID_HANDLE_VALUE; }
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) { reset(); value = other.value; other.value = INVALID_HANDLE_VALUE; }
        return *this;
    }
    bool valid() const { return value != INVALID_HANDLE_VALUE && value != nullptr; }
    void reset() { if (valid()) CloseHandle(value); value = INVALID_HANDLE_VALUE; }
};

std::uint64_t file_time(FILETIME time) {
    return (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

std::string utc_now() {
    SYSTEMTIME time{};
    GetSystemTime(&time);
    char buffer[40]{};
    sprintf_s(buffer, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", time.wYear,
              time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond,
              time.wMilliseconds);
    return buffer;
}

Json event(const char* kind) {
    return {{"event", kind}, {"utc", utc_now()}, {"uptimeMs", GetTickCount64()}};
}

std::wstring absolute_path(const std::wstring& path) {
    // Accept drive-qualified and UNC absolute paths; reject drive-relative paths.
    const bool drive = path.size() >= 3 && path[1] == L':' &&
                       (path[2] == L'\\' || path[2] == L'/');
    const bool unc = path.size() >= 3 && path[0] == L'\\' && path[1] == L'\\';
    if (!drive && !unc) throw std::runtime_error("Paths must be absolute");
    DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (needed == 0 || needed > 32768) throw std::runtime_error("Invalid absolute path");
    std::vector<wchar_t> buffer(std::size_t(needed) + 1);
    DWORD length = GetFullPathNameW(path.c_str(), static_cast<DWORD>(buffer.size()),
                                    buffer.data(), nullptr);
    if (length == 0 || length >= buffer.size()) throw std::runtime_error("Cannot resolve path");
    std::wstring result(buffer.data(), length);
    std::replace(result.begin(), result.end(), L'/', L'\\');
    while (result.size() > 3 && result.back() == L'\\') result.pop_back();
    // Alternate streams and device namespace paths are not diagnostic files.
    if (result.rfind(L"\\\\?\\", 0) == 0 || result.rfind(L"\\\\.\\", 0) == 0 ||
        result.find(L':', drive ? 2 : 0) != std::wstring::npos)
        throw std::runtime_error("Unsupported diagnostic path");
    return result;
}

struct Options { DWORD pid = 0; std::wstring directory, heartbeat; };

Options options(int argc, wchar_t** argv) {
    Options result;
    for (int i = 1; i < argc; i += 2) {
        if (i + 1 >= argc) throw std::runtime_error("Missing argument value");
        const std::wstring name = argv[i], value = argv[i + 1];
        if (name == L"--pid" && result.pid == 0) {
            if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring::npos)
                throw std::runtime_error("Invalid parent PID");
            const auto number = std::stoull(value);
            if (number == 0 || number > std::numeric_limits<DWORD>::max())
                throw std::runtime_error("Invalid parent PID");
            result.pid = static_cast<DWORD>(number);
        } else if (name == L"--output" && result.directory.empty()) {
            result.directory = absolute_path(value);
        } else if (name == L"--heartbeat" && result.heartbeat.empty()) {
            result.heartbeat = absolute_path(value);
        } else throw std::runtime_error("Unknown or duplicate argument");
    }
    if (!result.pid || result.directory.empty() || result.heartbeat.empty())
        throw std::runtime_error("Required: --pid --output --heartbeat");
    const DWORD attributes = GetFileAttributesW(result.directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Output must be an existing regular directory");
    const auto slash = result.heartbeat.find_last_of(L'\\');
    if (slash == std::wstring::npos ||
        _wcsicmp(result.heartbeat.substr(0, slash).c_str(), result.directory.c_str()) != 0 ||
        _wcsicmp(result.heartbeat.substr(slash + 1).c_str(), L"runtime_health.json") != 0)
        throw std::runtime_error("Heartbeat must be runtime_health.json in output directory");
    return result;
}

DWORD creating_parent() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot.valid()) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot.value, &entry)) do {
        if (entry.th32ProcessID == GetCurrentProcessId()) return entry.th32ParentProcessID;
    } while (Process32NextW(snapshot.value, &entry));
    return 0;
}

Handle open_parent(DWORD pid, std::wstring& basename, std::uint64_t& created) {
    if (creating_parent() != pid) throw std::runtime_error("PID is not the creating parent");
    Handle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION |
                                   PROCESS_VM_READ, FALSE, pid));
    if (!process.valid()) throw std::runtime_error("Cannot open creating parent");
    std::vector<wchar_t> path(32768);
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process.value, 0, path.data(), &length))
        throw std::runtime_error("Cannot identify creating parent");
    const std::wstring executable(path.data(), length);
    const auto slash = executable.find_last_of(L"\\/");
    basename = executable.substr(slash == std::wstring::npos ? 0 : slash + 1);
    if (_wcsicmp(basename.c_str(), L"零和轨道.exe") != 0 &&
        _wcsicmp(basename.c_str(), L"Godot.exe") != 0)
        throw std::runtime_error("Creating parent is not an allowed game executable");
    FILETIME parent_created{}, own_created{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process.value, &parent_created, &exit, &kernel, &user) ||
        !GetProcessTimes(GetCurrentProcess(), &own_created, &exit, &kernel, &user) ||
        file_time(parent_created) > file_time(own_created))
        throw std::runtime_error("Parent creation time validation failed");
    created = file_time(parent_created);
    return process;
}

class Log {
    std::wstring directory;
    Handle handle;
    std::uint64_t bytes = 0, last_flush = 0;
    std::wstring path(const wchar_t* name) const { return directory + L"\\" + name; }
    void open() {
        handle = Handle(CreateFileW(path(L"probe.ndjson").c_str(), GENERIC_WRITE,
                                    FILE_SHARE_READ, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!handle.valid()) throw std::runtime_error("Cannot create unique probe log");
        bytes = 0;
    }
    void rotate() {
        handle.reset();
        if (!DeleteFileW(path(L"probe.2.ndjson").c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
            throw std::runtime_error("Cannot remove oldest probe log");
        if (!MoveFileExW(path(L"probe.1.ndjson").c_str(), path(L"probe.2.ndjson").c_str(), 0) &&
            GetLastError() != ERROR_FILE_NOT_FOUND)
            throw std::runtime_error("Cannot rotate older probe log");
        if (!MoveFileExW(path(L"probe.ndjson").c_str(), path(L"probe.1.ndjson").c_str(), 0))
            throw std::runtime_error("Cannot rotate probe log");
        open();
    }
public:
    explicit Log(std::wstring output) : directory(std::move(output)) { open(); }
    void write(const Json& record) {
        const std::string line = record.dump(-1, ' ', false, Json::error_handler_t::replace) + "\n";
        if (line.size() > 64 * 1024) throw std::runtime_error("Diagnostic record exceeded limit");
        if (bytes + line.size() > kLogBytes) rotate();
        DWORD written = 0;
        if (!WriteFile(handle.value, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) ||
            written != line.size()) throw std::runtime_error("Cannot write probe log");
        bytes += written;
        flush(false);
    }
    void flush(bool final) {
        const auto now = GetTickCount64();
        if (final && last_flush && now - last_flush < kSampleMs)
            Sleep(static_cast<DWORD>(kSampleMs - (now - last_flush)));
        if (GetTickCount64() - last_flush >= kSampleMs) {
            if (!FlushFileBuffers(handle.value)) throw std::runtime_error("Cannot flush probe log");
            last_flush = GetTickCount64();
        }
    }
};

struct Heartbeat {
    bool available = false;
    std::uint64_t stamp = 0;
    Json details = Json::object();
};

class SharedPhase {
    Handle mapping;
    const ProbeSharedState* state = nullptr;
    DWORD pid;
public:
    explicit SharedPhase(DWORD parent_pid) : pid(parent_pid) {}
    ~SharedPhase() { if (state) UnmapViewOfFile(state); }
    Json sample(std::uint64_t now) {
        if (!state) {
            const auto name = L"Local\\MoonFlightProbe_" + std::to_wstring(pid);
            mapping = Handle(OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str()));
            if (mapping.valid())
                state = static_cast<const ProbeSharedState*>(MapViewOfFile(
                    mapping.value, FILE_MAP_READ, 0, 0, sizeof(ProbeSharedState)));
            if (!state) return {{"available", false}};
        }
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            const long before = state->sequence;
            MemoryBarrier();
            if (before & 1) continue;
            ProbeSharedState copy{};
            // A read-only view cannot use InterlockedCompareExchange. The
            // aligned Windows LONG read plus barriers implements this seqlock.
            std::memcpy(&copy, state, sizeof(copy));
            MemoryBarrier();
            const long after = state->sequence;
            if (before != after || (after & 1)) continue;
            if (copy.version != 1 || copy.process_id != pid)
                return {{"available", false}, {"invalidHeader", true}};
            const auto end = std::find(std::begin(copy.phase), std::end(copy.phase), '\0');
            Json result{{"available", true}, {"phase", std::string(copy.phase, end)},
                        {"phaseUptimeMs", copy.phase_uptime_ms},
                        {"processFrames", copy.process_frames}};
            if (copy.phase_uptime_ms <= now) result["phaseAgeMs"] = now - copy.phase_uptime_ms;
            else result["invalidUptime"] = true;
            return result;
        }
        return {{"available", true}, {"stableSnapshot", false}};
    }
};

Heartbeat read_heartbeat(const std::wstring& path) {
    Heartbeat result;
    Handle file(CreateFileW(path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file.valid()) { result.details["readError"] = GetLastError(); return result; }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.value, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        result.details["invalidFile"] = true;
        return result;
    }
    result.available = true;
    result.stamp = file_time(info.ftLastWriteTime);
    if (info.nFileSizeHigh || info.nFileSizeLow > kHeartbeatLimit) {
        result.details["oversized"] = true;
        return result;
    }
    std::string buffer(info.nFileSizeLow, '\0');
    DWORD read = 0;
    if (!ReadFile(file.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) {
        result.details["readError"] = GetLastError();
        return result;
    }
    buffer.resize(read);
    Json document = Json::parse(buffer, nullptr, false);
    result.details["parsed"] = document.is_object();
    if (document.is_object()) {
        // Whitelist small scalar fields; do not mirror user project/file contents.
        for (const char* key : {"uptimeMs", "systemUptimeMs", "processFrames", "rebuildCount", "ticksUsec", "frameRateLimit"}) {
            const auto found = document.find(key);
            if (found != document.end() && found->is_number_unsigned()) result.details[key] = *found;
            else if (found != document.end() && found->is_number_integer() && found->get<std::int64_t>() >= 0)
                result.details[key] = *found;
        }
        for (const char* key : {"stage", "page", "displayServer", "version"}) {
            const auto found = document.find(key);
            if (found != document.end() && found->is_string())
                result.details[key] = found->get<std::string>().substr(0, 160);
        }
    }
    return result;
}

int monitor(const Options& args) {
    std::wstring basename;
    std::uint64_t parent_created = 0;
    Handle process = open_parent(args.pid, basename, parent_created);
    Log log(args.directory);
    SharedPhase shared_phase(args.pid);
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    auto start = event("probe-start");
    start["pid"] = args.pid;
    start["probePid"] = GetCurrentProcessId();
    start["parentExecutable"] = _wcsicmp(basename.c_str(), L"Godot.exe") == 0 ? "Godot.exe" : "零和轨道.exe";
    start["parentCreationFileTime"] = parent_created;
    start["logicalProcessors"] = system.dwNumberOfProcessors;
    start["sampleIntervalMs"] = kSampleMs;
    start["heartbeatStallMs"] = kStallMs;
    start["logLimitBytes"] = kLogBytes;
    start["logFileLimit"] = 3;
    start["memoryDumpEnabled"] = false;
    log.write(start);

    std::uint64_t previous_cpu = 0, previous_tick = 0;
    std::uint64_t heartbeat_stamp = 0, heartbeat_changed = GetTickCount64();
    bool have_cpu = false, stalled = false;
    for (;;) {
        const auto now = GetTickCount64();
        Json sample = event("sample");
        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb = sizeof(counters);
        if (GetProcessMemoryInfo(process.value, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                 static_cast<DWORD>(sizeof(counters)))) {
            sample["processMemory"] = {{"privateBytes", counters.PrivateUsage},
                {"workingSetBytes", counters.WorkingSetSize}, {"peakWorkingSetBytes", counters.PeakWorkingSetSize},
                {"pagefileBytes", counters.PagefileUsage}, {"peakPagefileBytes", counters.PeakPagefileUsage},
                {"pageFaults", counters.PageFaultCount}};
        } else sample["processMemoryError"] = GetLastError();
        FILETIME created{}, exit{}, kernel{}, user{};
        if (GetProcessTimes(process.value, &created, &exit, &kernel, &user)) {
            const auto total = file_time(kernel) + file_time(user);
            sample["kernelCpuMs"] = file_time(kernel) / 10000;
            sample["userCpuMs"] = file_time(user) / 10000;
            if (have_cpu && now > previous_tick && total >= previous_cpu) {
                const double percent = double(total - previous_cpu) / double(now - previous_tick) / 100.;
                sample["cpuPercentOneCore"] = percent;
                sample["cpuPercentMachine"] = percent / std::max<DWORD>(1, system.dwNumberOfProcessors);
            }
            previous_cpu = total;
            previous_tick = now;
            have_cpu = true;
        } else sample["processTimesError"] = GetLastError();
        IO_COUNTERS io{};
        if (GetProcessIoCounters(process.value, &io))
            sample["processIo"] = {{"readBytes", io.ReadTransferCount}, {"writeBytes", io.WriteTransferCount},
                                   {"otherBytes", io.OtherTransferCount}};
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        if (GlobalMemoryStatusEx(&memory))
            sample["systemMemory"] = {{"loadPercent", memory.dwMemoryLoad},
                {"totalPhysicalBytes", memory.ullTotalPhys}, {"availablePhysicalBytes", memory.ullAvailPhys},
                {"commitLimitBytes", memory.ullTotalPageFile}, {"availableCommitBytes", memory.ullAvailPageFile}};
        else sample["systemMemoryError"] = GetLastError();

        Heartbeat heartbeat = read_heartbeat(args.heartbeat);
        if (heartbeat.available && heartbeat.stamp != heartbeat_stamp) {
            heartbeat_stamp = heartbeat.stamp;
            heartbeat_changed = now;
        }
        std::uint64_t age = now - heartbeat_changed;
        // App uptimeMs is session-relative; only systemUptimeMs shares the
        // helper's absolute monotonic clock. File-change age supports older apps.
        if (heartbeat.details.contains("systemUptimeMs") && heartbeat.details["systemUptimeMs"].is_number_unsigned()) {
            const auto tick = heartbeat.details["systemUptimeMs"].get<std::uint64_t>();
            if (tick <= now) age = now - tick;
        }
        heartbeat.details["available"] = heartbeat.available;
        heartbeat.details["ageMs"] = age;
        heartbeat.details["lastWriteFileTime"] = heartbeat.stamp;
        sample["heartbeat"] = heartbeat.details;
        sample["sharedPhase"] = shared_phase.sample(now);
        sample["heartbeatStalled"] = age >= kStallMs;
        log.write(sample);
        if (age >= kStallMs && !stalled) {
            auto notice = event("heartbeat-stalled");
            notice["heartbeat"] = heartbeat.details;
            notice["sharedPhase"] = sample["sharedPhase"];
            notice["action"] = "observe-only";
            log.write(notice);
            stalled = true;
        } else if (age < kStallMs && stalled) {
            auto notice = event("heartbeat-recovered");
            notice["heartbeat"] = heartbeat.details;
            log.write(notice);
            stalled = false;
        }
        const DWORD wait = WaitForSingleObject(process.value, kSampleMs);
        if (wait == WAIT_OBJECT_0) {
            DWORD exit_code = 0;
            auto end = event("parent-exit");
            if (GetExitCodeProcess(process.value, &exit_code)) end["exitCode"] = exit_code;
            else end["exitCodeError"] = GetLastError();
            log.write(end);
            log.flush(true);
            return 0;
        }
        if (wait == WAIT_FAILED) throw std::runtime_error("Cannot wait for creating parent");
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    // Avoid error dialogs during startup failure; the game records launch status.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    try { return monitor(options(argc, argv)); }
    catch (const std::exception& error) {
        fprintf(stderr, "MoonFlightProbe: %s (Win32=%lu)\n", error.what(), GetLastError());
        return 2;
    }
}
