#pragma once

#include <string>

namespace scconline::log {

// Opens <folder>\.log\<stem>.log, or <stem>.2.log while another process writes
// the earlier file. Creates the .log folder if needed.
void init(const std::string& folder, const std::string& stem, bool enabled);
void shutdown();
void write(const char* level, const char* fmt, ...);

} // namespace scconline::log

#define SCC_INFO(...)  ::scconline::log::write("INFO",  __VA_ARGS__)
#define SCC_WARN(...)  ::scconline::log::write("WARN",  __VA_ARGS__)
#define SCC_ERROR(...) ::scconline::log::write("ERROR", __VA_ARGS__)
