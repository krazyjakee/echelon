#pragma once
#include "core/config.hpp"
#include "net/lines.hpp"

namespace echelon::net {
enum class Match { found, empty, unavailable };

// A public listing belongs to its TCP session. Closing it unlists the host
// without blocking the gameplay loop on a second request/response.
class NohubClient {
    Lines tcp;
    bool start(const Config& cfg);
public:
    bool publish(const Config& cfg, const std::string& open_id, const std::string& settings);
    Match find(const Config& cfg, std::string& open_id, const std::string& settings);
    SOCKET control() const { return tcp.socket_handle(); }
    void close() { tcp.close(); }
};
}
