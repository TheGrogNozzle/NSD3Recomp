// The parts of shadPS4's emulator the shader recompiler calls: logging, asserts, paths.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "common/assert.h"
#include "common/logging/log.h"
#include "common/path_util.h"
#include "shader_recompiler/ir/passes/srt.h"
#include <fmt/format.h>

namespace Common::Log {
// Errors only, unless PS4SHADER_VERBOSE is set.
static std::array<Level, NUM_LOG_CLASSES> InitialLevels() {
    std::array<Level, NUM_LOG_CLASSES> levels;
    levels.fill(std::getenv("PS4SHADER_VERBOSE") ? Level::Trace : Level::Error);
    return levels;
}
std::array<Level, NUM_LOG_CLASSES> g_class_levels = InitialLevels();
void VLog(Class, Level, const char* file, int line, const char* func, fmt::string_view format,
          fmt::format_args args) {
    std::fprintf(stderr, "%s:%d %s: %s\n", file, line, func, fmt::vformat(format, args).c_str());
}
} // namespace Common::Log

// A failed check in the recompiler throws, so one bad shader does not stop a batch.
void assert_fail_impl() {
    throw std::runtime_error("shadPS4 assertion failed");
}
[[noreturn]] void unreachable_impl() {
    throw std::runtime_error("shadPS4 reached unreachable code");
}
void assert_fail_debug_msg(const char* msg) {
    throw std::runtime_error(std::string("shadPS4 assertion: ") + msg);
}

namespace Common::FS {
const std::filesystem::path& GetUserPath(PathType) {
    static const std::filesystem::path p = std::filesystem::temp_directory_path() / "ps4shader";
    return p;
}
} // namespace Common::FS

