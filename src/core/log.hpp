#pragma once

#include <string>

namespace echelon::log {

// Opens base.log, or base.2.log and so on while another process writes the
// earlier file. The same folder may be reached through several drive letters.
void init(const std::string& base, bool enabled);
void shutdown();
void write(const char* level, const char* fmt, ...);

} // namespace echelon::log

#define ECHELON_INFO(fmt, ...)  ::echelon::log::write("INFO",  fmt, ##__VA_ARGS__)
#define ECHELON_WARN(fmt, ...)  ::echelon::log::write("WARN",  fmt, ##__VA_ARGS__)
#define ECHELON_ERROR(fmt, ...) ::echelon::log::write("ERROR", fmt, ##__VA_ARGS__)
