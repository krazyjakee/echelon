#include "net/nohub.hpp"
#include "net/noray.hpp"
#include <vector>

namespace echelon::net {
namespace {
// The compact UI has no filters. The original lobby matches the numeric
// mode, map and difficulty selected by both players.
std::string tags(const std::string& settings) {
    return " protocol=ech1" + (settings.empty() ? std::string{} : " settings=" + settings);
}

std::string open_lobby(std::string_view row, std::string_view tag) {
    if (!row.ends_with(tag)) return {};
    row.remove_suffix(tag.size());
    return valid_code(row) ? std::string(row) : std::string{};
}
}

bool NohubClient::start(const Config& cfg) {
    std::string response;
    return cfg.enable_nohub && cfg.enable_noray && valid_code(cfg.nohub_game) &&
           tcp.open(cfg.nohub_host, cfg.nohub_port) &&
           tcp.send("session/set-game? " + cfg.nohub_game + "\n") &&
           tcp.read(response, GetTickCount64() + 3000) && response == ". ok";
}

bool NohubClient::publish(const Config& cfg, const std::string& open_id, const std::string& settings) {
    std::string response;
    auto tag = tags(settings);
    return (settings.empty() || valid_code(settings)) && valid_code(open_id) && start(cfg) &&
           tcp.send("lobby/create? noray://" + open_id + tag + "\n") &&
           tcp.read(response, GetTickCount64() + 3000) && response.starts_with(". ") &&
           !open_lobby(std::string_view(response).substr(2), tag).empty();
}

Match NohubClient::find(const Config& cfg, std::string& open_id, const std::string& settings) {
    auto tag = tags(settings);
    if (!start(cfg) || !tcp.send(settings.empty() ? "lobby/list? protocol\n" : "lobby/list? protocol settings\n")) return Match::unavailable;
    // Consume the entire stream before asking to join. Limit both total rows
    // and time spent on a busy or broken directory.
    const auto deadline = GetTickCount64() + 5000;
    std::vector<std::string> candidates;
    std::string line;
    for (unsigned i = 0; ; ++i) {
        if (i > 4096 || !tcp.read(line, deadline)) return Match::unavailable;
        if (line == "|") break;
        if (!line.starts_with("| ")) return Match::unavailable;
        if (candidates.size() < 16) {
            auto id = open_lobby(std::string_view(line).substr(2), tag);
            if (!id.empty()) candidates.push_back(std::move(id));
        }
    }
    constexpr std::string_view prefix = ". noray://";
    for (const auto& id : candidates) {
        if (!tcp.send("lobby/join? " + id + "\n") || !tcp.read(line, deadline))
            return Match::unavailable;
        // Another player can take the last slot between list and join.
        if (line.starts_with("! LockedError ") || line.starts_with("! DataNotFoundError ")) continue;
        if (!line.starts_with(prefix) || !valid_code(std::string_view(line).substr(prefix.size())))
            return Match::unavailable;
        open_id = line.substr(prefix.size());
        return Match::found;
    }
    return Match::empty;
}
}
