// host.h for Windows. File names are UTF-8 in the whole program: src/platform/windows.manifest asks for that code page.
#ifdef _WIN32
#include "host.h"

#include <windows.h>

#include <cstdlib>

namespace vs2::host {
namespace {

constexpr size_t kStackBytes = 1u << 20;

std::wstring wide(const std::string& text) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

// Quoted as the C runtime of the started program splits its command line.
std::wstring quoted(const std::wstring& argument) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'"') out.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        out += c;
    }
    out.append(slashes, L'\\');
    return out + L'"';
}

void WINAPI fiber_main(void* entry) { reinterpret_cast<void (*)()>(entry)(); }

}  // namespace

const char* const kNullDevice = "NUL";
const char* const kProgramSuffix = ".exe";

std::string data_dir() {
    if (const char* folder = getenv("XDG_DATA_HOME")) return std::string(folder) + "/vs2-native";
    const char* folder = getenv("APPDATA");
    return std::string(folder ? folder : ".") + "/vs2-native";
}

void set_environment(const char* name, const char* value) { _putenv_s(name, value); }

const uint8_t* map_file(const std::string& path, size_t& size) {
    const HANDLE file = CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER bytes{};
    const void* data = nullptr;
    if (GetFileSizeEx(file, &bytes) && bytes.QuadPart > 0) {
        size = static_cast<size_t>(bytes.QuadPart);
        if (const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
            data = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
            CloseHandle(mapping);   // the view keeps it
        }
    }
    CloseHandle(file);
    return static_cast<const uint8_t*>(data);
}

void expect_random_reads(const uint8_t*, size_t) {}

void* reserve_memory(size_t bytes, size_t alignment) {
    void* const area = VirtualAlloc(nullptr, bytes + alignment, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!area) return nullptr;
    return reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(area) + alignment - 1) & ~(alignment - 1));
}

void lower_thread_priority() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); }

int run_program(const std::vector<std::string>& arguments) {
    std::wstring line;
    for (const std::string& argument : arguments) line += (line.empty() ? L"" : L" ") + quoted(wide(argument));
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(wide(arguments[0]).c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process))
        return -1;
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD status = 0;
    const bool known = GetExitCodeProcess(process.hProcess, &status) != 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return known ? static_cast<int>(status) : -1;
}

// The system keeps the bounds of a thread's stack, so other stacks are its fibers.
void create_context(Context& context, void (*entry)()) {
    context.saved = CreateFiberEx(0, kStackBytes, FIBER_FLAG_FLOAT_SWITCH, fiber_main, reinterpret_cast<void*>(entry));
    if (!context.saved) std::abort();
}

void destroy_context(Context& context) {
    DeleteFiber(context.saved);
    context = {};
}

void switch_context(Context& from, Context& to) {
    if (!from.saved) from.saved = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
    SwitchToFiber(to.saved);
}

}  // namespace vs2::host
#endif
