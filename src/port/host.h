// What the game and the launcher need from the operating system beyond C++ and SDL: Linux, macOS and Windows.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace vs2::host {

// The folder of saves, settings and texture packs. $XDG_DATA_HOME/vs2-native where that variable is set, else
// ~/.local/share/vs2-native, ~/Library/Application Support/vs2-native or %APPDATA%\vs2-native.
std::string data_dir();
void set_environment(const char* name, const char* value);
extern const char* const kNullDevice;
extern const char* const kProgramSuffix;   // of an executable's file name

// A whole file, read-only, or null. Its pages are read as they are used.
const uint8_t* map_file(const std::string& path, size_t& size);
// The pages read so far are not needed soon, and the next ones will be anywhere in the file.
void expect_random_reads(const uint8_t* file, size_t size);
// Zeroed memory that takes up RAM as it is used, aligned to `alignment` (a power of two) and in large pages where the
// system has them. Never released. Null when there is none.
void* reserve_memory(size_t bytes, size_t alignment);
void lower_thread_priority();

// Runs a program, waits for it, and returns its exit status, or -1 when it did not start or was killed.
int run_program(const std::vector<std::string>& arguments);

// A second stack that the thread can switch to and back (tasks.cpp).
struct Context {
    void* saved = nullptr;   // where it continues, while another one runs
    void* stack = nullptr;
};
void create_context(Context& context, void (*entry)());   // the first switch to it calls `entry`, which never returns
void destroy_context(Context& context);                   // not the running one
void switch_context(Context& from, Context& to);          // `from` is the running one

}  // namespace vs2::host
