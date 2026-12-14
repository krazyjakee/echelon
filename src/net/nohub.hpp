#pragma once

#include "net/lines.hpp"
#include "core/config.hpp"
#include <string>

namespace scconline::net {

enum class Match { found, empty, unavailable };

class NohubClient {
    Lines tcp;
    bool start(const Config& cfg);
public:
    bool publish(const Config& cfg, const std::string& open_id, const std::string& settings = {});
    Match find(const Config& cfg, std::string& open_id, const std::string& settings = {});
    void close() { tcp.close(); }
    SOCKET control() const { return tcp.socket(); }
};

} // namespace scconline::net
