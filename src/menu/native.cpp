#include "menu/native.hpp"
#include "net/session.hpp"
#include "core/config.hpp"
#include "core/log.hpp"

#include <windows.h>
#include <MinHook.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

namespace scconline::menu {
namespace {

// Flash FSCommand and FlashMovie ABI (same FlashMenu3DManager / Scaleform interface
// across PC builds; signatures verified at startup with safe fallback to hotkeys/INI).
using Command = int(__fastcall*)(void*, void*, const char*, const char*, void*);
using Construct = void(__fastcall*)(void*, void*, const char*);
using Destroy = void(__fastcall*)(void*, void*);
using Invoke = void(__cdecl*)(void*, void*, void*, const char*, ...);
using Number = double(__fastcall*)(void*, void*, void*);
using SetBool = void(__fastcall*)(void*, void*, void*, int);
using SetNumber = void(__fastcall*)(void*, void*, void*, float);
using Update = int(__fastcall*)(void*, void*, float);

Command original = nullptr;
Update original_update = nullptr;
Construct construct = nullptr;
Destroy destroy = nullptr, destroy_wide = nullptr;
Invoke invoke = nullptr;
bool multiplayer = false;
bool live_updates = false;
bool want_original_find = true;

bool splitscreen_present() {
    return GetModuleHandleA("ConvictionSplitscreen.asi") != nullptr ||
           GetEnvironmentVariableA("SCCONLINE_TEST_SPLITSCREEN", nullptr, 0) != 0;
}

struct Code {
    const unsigned char* begin;
    const unsigned char* end;

    bool readable() const {
        for (auto cursor = begin; cursor < end; ) {
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(cursor, &region, sizeof(region)) || region.State != MEM_COMMIT ||
                (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
                return false;
            }
            cursor = static_cast<const unsigned char*>(region.BaseAddress) + region.RegionSize;
        }
        return true;
    }

    // A negative byte is a wildcard. Reject ambiguous matches.
    const unsigned char* find(std::initializer_list<int> pattern) const {
        const unsigned char* result = nullptr;
        auto cursor = begin;
        while (cursor < end) {
            cursor = std::search(cursor, end, pattern.begin(), pattern.end(),
                [](unsigned char byte, int want) { return want < 0 || byte == want; });
            if (cursor == end) break;
            if (result) return nullptr;
            result = cursor++;
        }
        return result;
    }
};

bool hook_function(const unsigned char* target, void* replacement, void** trampoline = nullptr) {
    if (!target) return false;
    auto address = const_cast<unsigned char*>(target);
    if (MH_CreateHook(address, replacement, trampoline) != MH_OK) return false;
    if (MH_EnableHook(address) == MH_OK) return true;
    MH_RemoveHook(address);
    return false;
}

void refresh_status(void* manager);
void advance_lobby(void* manager);

int __fastcall update(void* manager, void* edx, float delta) {
    if (live_updates) {
        refresh_status(manager);
        advance_lobby(manager);
    }
    return original_update(manager, edx, delta);
}

bool install_update(Code code) {
    auto tick = code.find({0x55,0x8b,0xec,0xd9,0x45,0x08,0x83,0xec,0x48,0x56,0x57,0x51,0xd9,
                           0x1c,0x24,0x8b,0xf1,0xe8,-1,-1,-1,-1,0x8b,0x8e,0xc4,0x02,0,0});
    return hook_function(tick, reinterpret_cast<void*>(update), reinterpret_cast<void**>(&original_update));
}

struct Path {
    alignas(4) unsigned char data[20]{};
    std::string value;
    explicit Path(std::string name) : value(std::move(name)) { construct(data, nullptr, value.c_str()); }
    ~Path() { destroy(data, nullptr); }
};

struct Movie {
    void* object;
    void** table() const { return *static_cast<void***>(object); }
    bool valid() const {
        return object && table() && table()[0x38 / 4] == reinterpret_cast<void*>(invoke);
    }
    bool current(void** expected) const {
        MEMORY_BASIC_INFORMATION region{};
        return object && VirtualQuery(object, &region, sizeof(region)) && region.State == MEM_COMMIT &&
               !(region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && table() == expected && valid();
    }
    double field(const std::string& name) const {
        Path path("_root.FlashMenu." + name);
        return reinterpret_cast<Number>(table()[0x68 / 4])(object, nullptr, path.data);
    }
    double number(const std::string& name) const { return field("callbackObject." + name); }
    void resize(const std::string& array, int length) const {
        Path path("_root.FlashMenu.callbackObject." + array + ".length");
        reinterpret_cast<SetNumber>(table()[0x7c / 4])(object, nullptr, path.data, float(length));
    }
    template<class... Args>
    void call(const std::string& method, const char* format, Args... args) const {
        Path path("_root.FlashMenu." + method);
        alignas(4) unsigned char result[64]{};
        invoke(object, result, path.data, format, args...);
        destroy_wide(result + 0x20, nullptr);
        destroy(result + 0x0c, nullptr);
    }
    void hide_item(int index) const {
        auto item = "callbackObject.menu.components.collection." + std::to_string(index);
        call(item + ".disable", "");
        call(item + ".hide", "");
    }
    void describe(const std::string& text) const {
        std::wstring wide(text.begin(), text.end());
        call("frame.setDescription", "BW", 1, wide.c_str());
    }
    void send(const char* name, const std::string& args = {}) const {
        std::wstring command(name, name + std::strlen(name)), params(args.begin(), args.end());
        call("sendCommand", "WW", command.c_str(), params.c_str());
    }
};

using net::Request;

int selection(Movie movie);

struct Page {
    void* manager = nullptr;
    void* source = nullptr;
    void** table = nullptr;
};

struct Feedback : Page {
    bool finding = false;
    int row = 0;
    ULONGLONG next_check = 0;
    std::string last;

    void show(Movie movie, const std::string& notice) {
        next_check = GetTickCount64() + 150;
        last = net::session_status(finding);
        movie.describe(notice.empty() ? last : notice);
    }
};
thread_local Feedback feedback;

void refresh_status(void* manager) {
    if (feedback.manager != manager || !feedback.next_check) return;
    auto now = GetTickCount64();
    if (now < feedback.next_check) return;
    feedback.next_check = now + 150;
    auto text = net::session_status(feedback.finding);
    if (text == feedback.last) return;
    Movie movie{feedback.source};
    if (!movie.current(feedback.table) ||
        (feedback.finding ? movie.number("isInFindMode") != 1 : selection(movie) != feedback.row)) {
        feedback = {};
        return;
    }
    feedback.last = text;
    movie.describe(text);
}

struct MatchOptions {
    int mode = 2, map = 0, difficulty = 1;
};

enum class Step { waiting, initialize, activate, searching };
struct Handoff : Page {
    bool finding = false;
    MatchOptions options;
    Step step = Step::waiting;
    uint64_t connection = 0;
    ULONGLONG check = 0, refresh = 0, deadline = 0;
};
thread_local Handoff handoff;
thread_local void* online_manager = nullptr;
thread_local std::string_view sending;
thread_local Page title;

void await_partner(void* manager, Movie movie, bool finding, MatchOptions options = {}) {
    if (!manager || !live_updates) return;
    handoff = {{manager, movie.object, movie.table()}, finding, options};
}

void send_command(Movie movie, const char* name, const std::string& args = {}) {
    auto previous = sending;
    sending = name;
    movie.send(name, args);
    sending = previous;
}

void online_title(Movie movie, const wchar_t* label) {
    movie.call("frame.activePage.setTitle", "W", label);
    movie.call("frame.refreshPageTitle", "");
    movie.send("SetPageTitle");
    movie.call("frame.activePage.handleEngineCallback", "W", L"Localize");
}

void advance_lobby(void* manager) {
    if (!manager) return;
    if (manager == title.manager) {
        Movie movie{title.source};
        auto table = title.table;
        title = {};
        if (online_manager == manager && movie.current(table) &&
            movie.field("frame.activePage.lobbyIsInit") == 1) {
            online_title(movie, L"ONLINE LOBBY");
        }
    }
    if (manager != handoff.manager) return;
    auto now = GetTickCount64();
    if (now < handoff.check) return;
    handoff.check = now + 150;
    Movie movie{handoff.source};
    if (!movie.current(handoff.table) ||
        (handoff.finding ? movie.field("frame.activePage.isInFindMode") != 1 :
                           movie.field("frame.activePage.menu.subMenuSelectedIndex") != 3)) {
        handoff = {};
        return;
    }
    auto peer = net::connection();
    if (peer.role == net::Role::none && handoff.step == Step::waiting) return;
    auto send = [&](const char* name, const std::string& args = {}) {
        send_command(movie, name, args);
    };
    auto fail = [&](const char* message) {
        bool finding = handoff.finding;
        handoff = {};
        online_manager = nullptr;
        send("ActivateMatchManager", "ACTIVE=0 CUSTOM=0");
        movie.call("frame.activePage.hasControllerConnected", "");
        if (finding) {
            send("ActivateMatchManager", "ACTIVE=1 CUSTOM=1");
            movie.call("callbackObject.handleEngineCallback", "W", L"FailedToJoin");
        }
        movie.describe(message);
    };
    if (handoff.step != Step::waiting &&
        (peer.role == net::Role::none || peer.id != handoff.connection)) {
        fail("Lost connection. Try again.");
        return;
    }
    switch (handoff.step) {
    case Step::waiting:
        if (handoff.finding) feedback.next_check = 0;
        else feedback = {};
        handoff.connection = peer.id;
        online_manager = manager;
        movie.describe(peer.role == net::Role::host ? "Creating your lobby..." : "Joining your partner...");
        if (handoff.finding) {
            send("ActivateMatchManager", "ACTIVE=0 CUSTOM=1");
            send("UnInitMPConnection");
            movie.call("frame.lobby.setIsInFindMode", "B", 1);
        }
        handoff.step = Step::initialize;
        handoff.check = now + 250;
        return;
    case Step::initialize:
        send("SetPlayerCount", "COUNT=2");
        send("SetGameMode", "GAMEMOD=" + std::to_string(handoff.options.mode));
        send("InitMPConnection", "TYPE=LAN");
        handoff.step = Step::activate;
        handoff.check = now + 900;
        return;
    case Step::activate: {
        if (movie.field("frame.pages.collection.14.servers.components.collection.length") != 6) {
            fail("Couldn't open the lobby. Disconnect and try again.");
            return;
        }
        movie.call("frame.pages.collection.14.hasControllerConnected", "");
        send("ActivateMatchManager", "ACTIVE=1 CUSTOM=0");
        if (peer.role == net::Role::host) {
            auto options = handoff.options;
            send("ActivateMatchManager", "ACTIVE=0 CUSTOM=0");
            send("GetMapList");
            send("SetMap", "INDEX=" + std::to_string(options.map));
            send("SetDifficulty", "DIFFICULTY=" + std::to_string(options.difficulty));
            movie.call("frame.activePage.hasControllerConnected", "");
            SCC_INFO("Creating game lobby (%d-%d-%d)", options.mode, options.map, options.difficulty);
            handoff = {};
            send("CreateSession");
            return;
        }
        movie.call("callbackObject.servers.removeItems", "");
        handoff.step = Step::searching;
        handoff.refresh = now + 6000;
        handoff.deadline = now + 18000;
        send("SearchForMatches", "PERFORM_SEARCH=1");
        SCC_INFO("Waiting for partner's game lobby");
        return;
    }
    case Step::searching:
        break;
    }
    auto count = movie.field("frame.pages.collection.14.servers.items.length");
    if (now >= handoff.deadline || count > 1) {
        fail(handoff.finding ? "Couldn't join. Go back and select Status to retry." :
                               "Couldn't join. Select Status to try again.");
    } else if (count == 1) {
        handoff = {};
        movie.call("frame.activePage.hasControllerConnected", "");
        SCC_INFO("Joining partner's game lobby");
        send("JoinMatch", "INDEX=0");
    } else {
        if (movie.number("servers.components.collection.length") != 6) {
            movie.call("frame.pages.collection.14.hasControllerConnected", "");
        }
        if (now >= handoff.refresh) {
            handoff.refresh = now + 6000;
            send("RefreshMatches");
        }
    }
}

void submit_match(Movie movie, Request action) {
    auto mode = movie.number("gameModeID");
    auto map = movie.number("selectedMap");
    auto difficulty = movie.number("selectedDiff");
    auto valid = [](double n) { return n >= 0 && n <= 65535 && n == std::floor(n); };
    if (!valid(mode) || !valid(map) || !valid(difficulty)) {
        movie.describe("Select a game mode, map and difficulty first.");
        return;
    }
    MatchOptions options{static_cast<int>(mode), static_cast<int>(map), static_cast<int>(difficulty)};
    auto settings = std::to_string(options.mode) + '-' + std::to_string(options.map) +
                    '-' + std::to_string(options.difficulty);
    SCC_INFO("Find Match settings (mode-map-difficulty) %s", settings.c_str());
    if (action == Request::host_public && options.mode == 2) ++options.map;
    auto notice = net::request(action, settings);
    if (notice.empty()) await_partner(feedback.manager, movie, true, options);
    feedback.show(movie, notice);
}

struct Row {
    int id;
    const wchar_t* label;
    const char* description;
    std::optional<Request> action;
};

constexpr int stock_find = 1, stock_split = 2, lan = 3;
enum MenuId {
    host_code = 8101, join_code, host_ip, join_ip, status, disconnect,
    quick_match, host_public, find_page, direct_page, main_page
};

constexpr Row rows[] = {
    {find_page, L"FIND GAME", "Join or host a public game.", {}},
    {direct_page, L"DIRECT PLAY", "Host or join using an IP address.", {}},
    {main_page, L"BACK", "Return to Coop & Multiplayer.", {}},
    {quick_match, L"QUICK MATCH", "Join the first available public game.", Request::find_game},
    {host_public, L"HOST PUBLIC", "Start a public game anyone can join.", Request::host_public},
    {host_ip, L"HOST GAME", "Host a game and share your IP address.", Request::host_ip},
    {join_ip, L"JOIN GAME", "Copy your friend's IP address, then select Join Game.", Request::join_ip},
    {host_code, L"INVITE FRIEND", "Get a private code to send to a friend.", Request::host_code},
    {join_code, L"JOIN WITH CODE", "Copy your friend's code, then select Join with Code.", Request::join_code},
    {status, L"STATUS", "", Request::status},
    {disconnect, L"DISCONNECT", "Stop hosting or end your current connection.", Request::disconnect},
};

const Row* lookup(int id) {
    for (auto& row : rows) {
        if (row.id == id) return &row;
    }
    return nullptr;
}

constexpr const char* labels = "connectionTypes";
constexpr const char* ids = "connectionTypesIDs";
constexpr const char* available = "connectionAvailable";

bool append(Movie movie, int index, int id, const wchar_t* label) {
    movie.call("callbackObject.connectionTypes.push", "W", label);
    movie.call("callbackObject.connectionTypesIDs.push", "i", id);
    movie.call("callbackObject.connectionAvailable.push", "B", 1);
    return movie.number("connectionTypes.length") == index + 1 &&
           movie.number("connectionTypesIDs.length") == index + 1 &&
           movie.number("connectionAvailable.length") == index + 1 &&
           movie.number("connectionTypesIDs." + std::to_string(index)) == id;
}

bool use_original_find(const Config& cfg) {
    return cfg.enable_noray && cfg.enable_nohub && want_original_find && live_updates;
}

bool populate(Movie movie, int page) {
    if (movie.number("connectionTypes.length") != 0 || movie.number("connectionTypesIDs.length") != 0 ||
        movie.number("connectionAvailable.length") != 0) {
        return false;
    }
    const Config cfg = get_config();
    const bool allow_noray = cfg.enable_noray;
    const bool allow_nohub = cfg.enable_noray && cfg.enable_nohub;
    const bool split = splitscreen_present();
    int index = 0;
    auto add = [&](int id) {
        auto row = lookup(id);
        return row && append(movie, index++, id, row->label);
    };
    bool ok = true;
    if (page == find_page) {
        ok = add(quick_match) && add(host_public) &&
             append(movie, index++, lan, L"LOCAL PLAY") && add(status) && add(disconnect) && add(main_page);
    } else if (page == direct_page || !allow_noray) {
        ok = add(host_ip) && add(join_ip) &&
             append(movie, index++, lan, L"LOCAL PLAY");
        if (ok && !allow_noray && split) ok = append(movie, index++, stock_split, L"SPLIT SCREEN");
        ok = ok && add(status) && add(disconnect) && (page == main_page || add(main_page));
    } else if (split && allow_nohub) {
        // Keep all 7 main slots clean when ConvictionSplitscreen is installed:
        // Find Game, Invite Friend, Join with Code, Local / Direct submenu, Split Screen, Status, Disconnect.
        ok = (use_original_find(cfg) ? append(movie, index++, stock_find, L"FIND GAME") : add(find_page)) &&
             add(host_code) && add(join_code) &&
             append(movie, index++, direct_page, L"LOCAL / DIRECT") &&
             append(movie, index++, stock_split, L"SPLIT SCREEN") &&
             add(status) && add(disconnect);
    } else {
        if (allow_nohub) {
            ok = use_original_find(cfg) ? append(movie, index++, stock_find, L"FIND GAME") : add(find_page);
        }
        ok = ok && add(host_code) && add(join_code) && add(direct_page) &&
             append(movie, index++, lan, L"LOCAL PLAY");
        if (ok && split) ok = append(movie, index++, stock_split, L"SPLIT SCREEN");
        ok = ok && add(status) && add(disconnect);
    }
    if (ok) return true;
    movie.resize(labels, 0);
    movie.resize(ids, 0);
    movie.resize(available, 0);
    return false;
}

int selection(Movie movie) {
    if (movie.number("menu.selectedIndex") != 3 || movie.number("menu.subMenuSelectedIndex") != 3) return 0;
    auto slot = movie.number("menu.sublist.selectedIndex");
    if (!(slot >= 0 && slot < 7 && slot == std::floor(slot))) return 0;
    auto suffix = std::to_string(static_cast<int>(slot));
    auto id = movie.number("connectionTypesIDs." + suffix);
    if (!(id >= static_cast<int>(host_code) && id <= static_cast<int>(main_page) && id == std::floor(id)) ||
        movie.number("menu.sublist.locIDs." + suffix) != id) {
        return 0;
    }
    return static_cast<int>(id);
}

struct Rebuild {
    void* source;
    int page;
    bool done = false;
};
thread_local Rebuild* rebuilding = nullptr;

bool has_find_game(Movie movie) {
    return use_original_find(get_config()) &&
           movie.number("connectionTypesIDs.0") == stock_find &&
           movie.number("connectionTypesIDs.1") == static_cast<int>(host_code);
}

void show_action(void* manager, Movie movie, int id, const std::string& notice = {}) {
    if (!live_updates || !manager) {
        if (!notice.empty()) {
            movie.describe(notice);
        } else if (id == status) {
            auto role = net::connection().role;
            movie.describe(role == net::Role::host ? "Connected. Select Local Play, then Create." :
                           role == net::Role::guest ? "Connected. Select Local Play, then Refresh." :
                           net::session_status());
        } else {
            movie.describe("Select Status to check your progress.");
        }
        return;
    }
    feedback = {};
    feedback.manager = manager;
    feedback.source = movie.object;
    feedback.table = movie.table();
    feedback.row = id;
    feedback.show(movie, notice);
}

int __fastcall command(void* manager, void* edx, const char* name, const char* args, void* source) {
    const std::string_view cmd = name ? name : "";
    const std::string_view params = args ? args : "";
    auto forward = [&]() { return original(manager, edx, name, args, source); };
    if (!multiplayer) return forward();
    Movie movie{source};
    if (!sending.empty() && cmd == sending) return forward();

    if (cmd == "UnInitMPConnection" || cmd == "InitMPConnection" || cmd == "LeaveMatch") {
        title = {};
        online_manager = cmd == "InitMPConnection" && params == "TYPE=LAN" &&
                         net::connection().role != net::Role::none ? manager : nullptr;
    }
    if (manager && manager == online_manager && cmd == "SearchForMatches" && movie.valid()) {
        online_title(movie, L"ONLINE GAMES");
    }
    if (manager && manager == online_manager && cmd == "InitLobby" && movie.valid()) {
        feedback = {};
        handoff = {};
        int rc = forward();
        title = {manager, source, movie.table()};
        SCC_INFO("Online lobby opened");
        return rc;
    }
    if (manager == handoff.manager &&
        (cmd == "UnInitMPConnection" || cmd == "LeaveMatch" || cmd == "InitMPConnection" || cmd == "TRAVEL_MENU")) {
        handoff = {};
    }
    if (cmd == "UnInitMPConnection" || cmd == "LeaveMatch" || cmd == "InitMPConnection" ||
        (cmd == "TRAVEL_MENU" && (feedback.finding || feedback.row)) ||
        (feedback.row && (cmd == "GetConnectionTypes" || cmd == "LocalizeDescription" || cmd == "SetGameMode"))) {
        feedback = {};
    }

    const Config cfg = get_config();
    if (use_original_find(cfg)) {
        if (cmd == "InitMPConnection" && params == "TYPE=ONLINE" && movie.valid() && has_find_game(movie)) {
            feedback.manager = manager;
            feedback.source = source;
            feedback.table = movie.table();
            return 1;
        }
        if (manager && !feedback.row && manager == feedback.manager && source == feedback.source && movie.valid()) {
            if (cmd == "InitLobby" && movie.number("isInFindMode") == 1) {
                int rc = forward();
                feedback.finding = true;
                movie.call("callbackObject.handleEngineCallback", "W", L"FailedToJoin");
                SCC_INFO("Original Find Match lobby ready");
                return rc;
            }
            if (feedback.finding &&
                (cmd == "FindMatch" || cmd == "CreatePrivateMatch" || cmd == "CreateSession") &&
                movie.number("isInFindMode") == 1) {
                submit_match(movie, cmd == "FindMatch" ? Request::find_game :
                             cmd == "CreatePrivateMatch" ? Request::host_code : Request::host_public);
                return 1;
            }
        }
    }

    if (cmd == "SetUPlayFlag" && movie.valid()) {
        int rc = forward();
        if (movie.valid() && movie.table()[0x78 / 4]) {
            Path path("_root.FlashMenu.isUPlayAvailable");
            reinterpret_cast<SetBool>(movie.table()[0x78 / 4])(source, nullptr, path.data, 0);
        }
        return rc;
    }
    if (cmd == "GetCurrentObjectives" && movie.valid()) {
        auto items = movie.number("nbSelectableItems");
        if ((items == 5 || items == 6 || items == 7) &&
            movie.number("menu.components.collection.length") == items + 3) {
            movie.hide_item(1);
        }
    }
    if (cmd == "GetConnectionTypes" && params == "PLAYERMATCH=0" && movie.valid()) {
        auto rebuild = rebuilding && rebuilding->source == source ? rebuilding : nullptr;
        int page = rebuild ? rebuild->page : main_page;
        if (!rebuild && cfg.enable_noray && movie.number("menu.subMenuSelectedIndex") == 3) {
            auto first = movie.number("menu.sublist.locIDs.0");
            if (first == static_cast<int>(quick_match)) page = find_page;
            if (first == static_cast<int>(host_ip)) page = direct_page;
        }
        if (populate(movie, page)) {
            if (rebuild) rebuild->done = true;
            auto count = movie.number("menu.components.collection.length");
            if (count == 9 || count == 10) movie.hide_item(static_cast<int>(count) - 2);
            SCC_INFO("SCCOnline Multiplayer menu populated");
            return 1;
        }
        SCC_WARN("Native Multiplayer list unavailable. Keeping stock entries.");
    }
    if (cmd == "LocalizeDescription" && params.find("SECTION=CONNECTIONTYPES_DESC ") != params.npos && movie.valid()) {
        auto key = params.find(" KEY=Description");
        if (key == params.npos) return forward();
        auto value = params.substr(key + std::strlen(" KEY=Description"));
        if (value == "1" && has_find_game(movie)) {
            movie.describe("Find or host a game by mode, map and difficulty.");
            return 1;
        }
        if (value == "3") {
            auto second = movie.number("connectionTypesIDs.1");
            if (second >= static_cast<int>(host_code) && second <= static_cast<int>(main_page)) {
                movie.describe("Create or join a game on your home network.");
                return 1;
            }
        }
        for (auto& row : rows) {
            if (value != std::to_string(row.id)) continue;
            if (row.action == Request::status) show_action(manager, movie, row.id);
            else if (row.id == direct_page && splitscreen_present()) {
                movie.describe("Play on your home network or connect by IP address.");
            } else {
                movie.describe(row.description);
            }
            return 1;
        }
    }
    if (cmd == "SetGameMode" && params == "GAMEMOD=2" && movie.valid()) {
        int id = selection(movie);
        if (auto row = lookup(id)) {
            if (row->action) {
                auto notice = net::request(*row->action);
                if (id == disconnect) handoff = {};
                else if (notice.empty()) await_partner(manager, movie, false);
                show_action(manager, movie, id, notice);
            } else if (!rebuilding && cfg.enable_noray) {
                Rebuild change{source, id};
                rebuilding = &change;
                movie.call("callbackObject.setupConnectionTypes", "B", 1);
                rebuilding = nullptr;
                if (!change.done) SCC_WARN("Could not open Multiplayer page %d", id);
            }
            return 1;
        }
    }
    return forward();
}

bool attach(Code code) {
    auto target = code.find({0x55,0x8d,0x6c,0x24,0x94,0x81,0xec,0xc0,0,0,0,0x53,0x56,0x57,
                             0x89,0x4d,0x68,0x33,0xdb,0x33,0xff,0xe8,-1,-1,-1,-1,0x8b,0xf0});
    auto ctor = code.find({0x33,0xc0,0x56,0x8b,0xf1,0x57,0x8b,0x7c,0x24,0x0c,0x89,0x46,4,0x89,
                           0x46,8,0x89,6,0x89,0x46,0x0c,0x38,7,0x74});
    auto dtor = code.find({0x8b,0xce,0x5e,0xe9,-1,-1,-1,-1,0x56,0x8b,0xf1,0x33,0xc0,0x39,0x46,
                           8,0x89,0x46,4,0x74,10,0x6a,1,0x89,0x46,8,0xe8});
    auto wide = code.find({0x56,0x8b,0xf1,0x33,0xc0,0x39,0x46,8,0x89,0x46,4,0x74,10,0x6a,2,
                           0x89,0x46,8,0xe8});
    auto call = code.find({0x55,0x8b,0xec,0x83,0xec,0x34,0x56,0x8b,0x75,0x0c,0x8b,0xce,0xe8,
                          -1,-1,-1,-1,0x8b,0x4d,8,0x8d,0x55,0x18,0x52,0xff,0x75,0x14,0x8d,
                          0x55,0xcc,0xff,0x75,0x10,0xc6,6,0,0x8b,1,0x52,0xff,0x50,0x34});
    if (!target || !ctor || !dtor || !wide || !call) return false;
    construct = reinterpret_cast<Construct>(ctor);
    destroy = reinterpret_cast<Destroy>(dtor + 8);
    destroy_wide = reinterpret_cast<Destroy>(wide);
    invoke = reinterpret_cast<Invoke>(call);
    return hook_function(target, reinterpret_cast<void*>(command), reinterpret_cast<void**>(&original));
}

} // namespace

void install(const Config& cfg) {
    multiplayer = cfg.native_menu;
    want_original_find = cfg.original_find_game;
    if (!multiplayer) return;

    auto image = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
    if (!image) return;
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    auto pe = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + dos->e_lfanew);
    auto section = IMAGE_FIRST_SECTION(pe);
    for (unsigned i = 0; i < pe->FileHeader.NumberOfSections; ++i, ++section) {
        if (std::memcmp(section->Name, ".text\0", 6) || !(section->Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
            continue;
        }
        auto start = image + section->VirtualAddress;
        Code code{start, start + section->Misc.VirtualSize};
        if (!code.readable()) continue;
        bool hooked = install_update(code);
        live_updates = hooked;
        if (!hooked) SCC_WARN("Menu update hook unavailable; falling back to compact menu and status polling.");
        if (attach(code)) {
            SCC_INFO("Native Multiplayer menu hook installed%s",
                     splitscreen_present() ? " (Split Screen detected)" : "");
            return;
        }
    }
    SCC_WARN("Native menu API unavailable for this build. Use hotkeys (F7-F10) or INI auto-connect.");
}

} // namespace scconline::menu
