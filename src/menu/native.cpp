#include "menu/native.hpp"
#include "net/session.hpp"
#include "core/log.hpp"
#include <windows.h>
#include <MinHook.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>
#include <optional>

namespace echelon::menu {
namespace {
// Conviction C-455. The FSCommand and FlashMovie ABI is documented by
// ThirteenAG's SplinterCellConviction.FusionFix/NativeMenu.ixx.
// Resolve every dependency before modifying the command handler.
using Command = int (__fastcall*)(void*, void*, const char*, const char*, void*);
using Construct = void (__fastcall*)(void*, void*, const char*);
using Destroy = void (__fastcall*)(void*, void*);
using Invoke = void (__cdecl*)(void*, void*, void*, const char*, ...);
using Number = double (__fastcall*)(void*, void*, void*);
using SetBool = void (__fastcall*)(void*, void*, void*, int);
using SetNumber = void (__fastcall*)(void*, void*, void*, float);
Command original;
Construct construct;
Destroy destroy, destroy_wide;
Invoke invoke;
bool multiplayer, allow_noray, allow_nohub, original_find, live_updates;

struct Code {
    const unsigned char* begin;
    const unsigned char* end;

    bool readable() const {
        for (auto cursor = begin; cursor < end; ) {
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(cursor, &region, sizeof(region)) || region.State != MEM_COMMIT ||
                (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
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

// C-455 startup sequence and opening page timing, based on the FusionFix
// SkipIntro and SkipPressStart work. Leave Bink and gameplay movies alone.
void skip_logos() {
    ECHELON_INFO("Skipped startup movies");
}

using Update = int (__fastcall*)(void*, void*, float);
Update original_update;
bool advance_title = false;
thread_local void* opening_manager = nullptr;
void refresh_status(void* manager);
void advance_lobby(void* manager);

int __fastcall update(void* manager, void* edx, float delta) {
    if (live_updates) {
        refresh_status(manager);
        advance_lobby(manager);
    }
    if (manager && manager == opening_manager) {
        opening_manager = nullptr;
        // Let OpeningPage finish registering its input listeners first. Use
        // the same local profile selection as a key press, once per launch.
        using Dispatch = int (__fastcall*)(void*, void*, const char*, const char*, int);
        auto table = *static_cast<void***>(manager);
        if (table && table[0x2c / 4]) {
            auto dispatch = reinterpret_cast<Dispatch>(table[0x2c / 4]);
            dispatch(manager, nullptr, "SignIn", "LIVE=0 PRESSSTART=1", 0);
            ECHELON_INFO("Advanced opening screen");
        }
    }
    return original_update(manager, edx, delta);
}

void install_intro(Code code) {
    auto logos = code.find({0x55,0x8d,0x6c,0x24,0x88,0x81,0xec,-1,-1,-1,-1,0xa1,-1,-1,-1,-1,
                            0x33,0xc5,0x89,0x45,0x74,0x53,0x56,0x57,0xbe,-1,-1,-1,-1,0x68,
                            -1,-1,-1,-1,0x8b,0xce,0xe8,-1,-1,-1,-1,0xe8,-1,-1,-1,-1,0x50});
    if (!hook_function(logos, reinterpret_cast<void*>(skip_logos)))
        ECHELON_WARN("Startup movie hook unavailable");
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

// Every operation is scoped to the source movie of the current command.
// Projected menu movies can differ from the manager's primary movie.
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
        // Keep the original indices and click handlers for the remaining items.
        auto item = "callbackObject.menu.components.collection." + std::to_string(index);
        call(item + ".disable", "");
        call(item + ".hide", "");
    }
    void describe(const std::string& text) const {
        // Descriptions and invite codes are ASCII.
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

// Only the UI thread may update the originating movie.
struct Page {
    void* manager = nullptr;
    void* source = nullptr;
    void** table = nullptr;
};

// Track either the Find Match page or one highlighted multiplayer action.
struct Feedback : Page {
    bool finding = false;
    int row = 0;
    ULONGLONG next_check = 0;
    std::string last;

    void show(Movie movie, const std::string& notice) {
        next_check = GetTickCount64() + 150;
        // Keep an action-specific warning visible until the session changes.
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
    if (!movie.current(feedback.table) || (feedback.finding ? movie.number("isInFindMode") != 1 :
                          selection(movie) != feedback.row)) {
        feedback = {};
        return;
    }
    feedback.last = text;
    movie.describe(text);
}

struct MatchOptions {
    int mode = 2, map = 0, difficulty = 1;
};

// Only a deliberate online action arms a transition. Idle connections,
// local play, and merely highlighting Status must never navigate the menu.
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

// Send from the projected movie, through the same dispatch path as user
// input. Only our own commands bypass the Find Game handlers.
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
    // The frame now owns the displayed title. Restore the page's localized
    // title for the next visit, which may be a local or split-screen game.
    movie.call("frame.activePage.handleEngineCallback", "W", L"Localize");
}

void advance_lobby(void* manager) {
    if (!manager) return;
    if (manager == title.manager) {
        Movie movie{title.source};
        auto table = title.table;
        title = {};
        if (online_manager == manager && movie.current(table) &&
            movie.field("frame.activePage.lobbyIsInit") == 1)
            online_title(movie, L"ONLINE LOBBY");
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
            // UnInit resets the lobby flags even when the page stays open.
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
        // C-455 keeps ListGamesPage at index 14. Page.hasControllerConnected
        // makes it the callback target without activating or displaying it.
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
            ECHELON_INFO("Creating game lobby (%d-%d-%d)", options.mode, options.map, options.difficulty);
            handoff = {};
            send("CreateSession");
            return;
        }
        movie.call("callbackObject.servers.removeItems", "");
        handoff.step = Step::searching;
        handoff.refresh = now + 6000;
        handoff.deadline = now + 18000;
        send("SearchForMatches", "PERFORM_SEARCH=1");
        ECHELON_INFO("Waiting for partner's game lobby");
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
        ECHELON_INFO("Joining partner's game lobby");
        send("JoinMatch", "INDEX=0");
    } else {
        // A mouseover can change the target of asynchronous search results.
        if (movie.number("servers.components.collection.length") != 6)
            movie.call("frame.pages.collection.14.hasControllerConnected", "");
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
    MatchOptions options{int(mode), int(map), int(difficulty)};
    auto settings = std::to_string(options.mode) + '-' + std::to_string(options.map) +
                    '-' + std::to_string(options.difficulty);
    ECHELON_INFO("Find Match settings (mode-map-difficulty) %s", settings.c_str());
    // Story maps have a heading followed by playable chapters. Private
    // Match already advances to chapter one in the movie.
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
constexpr int stock_find = 1, lan = 3;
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
    for (auto& row : rows) if (row.id == id) return &row;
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

// C-455 creates three empty arrays before sending GetConnectionTypes.
// The stock handler returns before its Find Match and LAN rows are readable.
// Supply the complete PC list here, or roll back and let the game fill it.
bool populate(Movie movie, int page) {
    if (movie.number("connectionTypes.length") != 0 || movie.number("connectionTypesIDs.length") != 0 ||
        movie.number("connectionAvailable.length") != 0) return false;
    int index = 0;
    auto add = [&](int id) {
        auto row = lookup(id);
        return row && append(movie, index++, id, row->label);
    };
    bool ok;
    if (page == find_page) ok = add(quick_match) && add(host_public);
    else if (page == direct_page || !allow_noray) ok = add(host_ip) && add(join_ip);
    else {
        ok = !allow_nohub || (original_find ? append(movie, index++, stock_find, L"FIND GAME") : add(find_page));
        ok = ok && add(host_code) && add(join_code) && add(direct_page);
    }
    // ID 3 routes through the game's own sign-in checks and LAN browser.
    if (ok && append(movie, index++, lan, L"LOCAL PLAY") && add(status) && add(disconnect) &&
        (page == main_page || add(main_page))) return true;
    movie.resize(labels, 0);
    movie.resize(ids, 0);
    movie.resize(available, 0);
    return false;
}

int selection(Movie movie) {
    if (movie.number("menu.selectedIndex") != 3 || movie.number("menu.subMenuSelectedIndex") != 3)
        return 0;
    auto slot = movie.number("menu.sublist.selectedIndex");
    if (!(slot >= 0 && slot < 7 && slot == std::floor(slot))) return 0;
    auto suffix = std::to_string(int(slot));
    auto id = movie.number("connectionTypesIDs." + suffix);
    if (!(id >= int(host_code) && id <= int(main_page) && id == std::floor(id)) ||
        movie.number("menu.sublist.locIDs." + suffix) != id) return 0;
    return int(id);
}

// setupConnectionTypes rebuilds the sublist synchronously. Only its nested
// callback on this movie receives the requested page. A normal open resets it.
struct Rebuild {
    void* source;
    int page;
    bool done = false;
};
thread_local Rebuild* rebuilding = nullptr;

bool has_find_game(Movie movie) {
    return original_find && movie.number("connectionTypesIDs.0") == stock_find &&
           movie.number("connectionTypesIDs.1") == int(host_code);
}

void show_action(void* manager, Movie movie, int id, const std::string& notice = {}) {
    if (!live_updates || !manager) {
        if (!notice.empty()) movie.describe(notice);
        else if (id == status) {
            auto role = net::connection().role;
            movie.describe(role == net::Role::host ? "Connected. Select Local Play, then Create." :
                           role == net::Role::guest ? "Connected. Select Local Play, then Refresh." :
                           net::session_status());
        }
        else movie.describe("Select Status to check your progress.");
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
    if (advance_title && cmd == "ResetPressStart") {
        advance_title = false;
        opening_manager = manager;
    } else if (cmd == "SignIn" && manager == opening_manager) {
        opening_manager = nullptr;
    }
    if (!multiplayer) return forward();
    Movie movie{source};
    if (!sending.empty() && cmd == sending) return forward();
    if (cmd == "UnInitMPConnection" || cmd == "InitMPConnection" || cmd == "LeaveMatch") {
        title = {};
        online_manager = cmd == "InitMPConnection" && params == "TYPE=LAN" &&
                         net::connection().role != net::Role::none ? manager : nullptr;
    }
    if (manager && manager == online_manager && cmd == "SearchForMatches" && movie.valid())
        online_title(movie, L"ONLINE GAMES");
    if (manager && manager == online_manager && cmd == "InitLobby" && movie.valid()) {
        feedback = {};
        handoff = {};
        int rc = forward();
        // InitLobby is sent partway through activation. Wait for the movie
        // to finish initializing the page before updating its projection.
        title = {manager, source, movie.table()};
        ECHELON_INFO("Online lobby opened");
        return rc;
    }
    if (manager == handoff.manager && (cmd == "UnInitMPConnection" || cmd == "LeaveMatch" ||
        cmd == "InitMPConnection" || cmd == "TRAVEL_MENU")) handoff = {};
    if (cmd == "UnInitMPConnection" || cmd == "LeaveMatch" || cmd == "InitMPConnection" ||
        (cmd == "TRAVEL_MENU" && (feedback.finding || feedback.row)) ||
        (feedback.row && (cmd == "GetConnectionTypes" || cmd == "LocalizeDescription" ||
                          cmd == "SetGameMode"))) feedback = {};
    if (original_find) {
        // ID 1 follows the game's normal account checks. Only replace the
        // retired directory connection, leaving the custom lobby active.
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
                // This stock callback reveals Public Match beside Private Match.
                movie.call("callbackObject.handleEngineCallback", "W", L"FailedToJoin");
                ECHELON_INFO("Original Find Match lobby ready");
                return rc;
            }
            if (feedback.finding && (cmd == "FindMatch" || cmd == "CreatePrivateMatch" || cmd == "CreateSession") &&
                movie.number("isInFindMode") == 1) {
                submit_match(movie, cmd == "FindMatch" ? Request::find_game :
                             cmd == "CreatePrivateMatch" ? Request::host_code : Request::host_public);
                return 1;
            }
        }
    }
    if (cmd == "SetUPlayFlag" && movie.valid()) {
        // The movie has a built-in layout without Uplay or Extras > Marketplace.
        int rc = forward();
        if (movie.valid() && movie.table()[0x78 / 4]) {
            Path path("_root.FlashMenu.isUPlayAvailable");
            reinterpret_cast<SetBool>(movie.table()[0x78 / 4])(source, nullptr, path.data, 0);
        }
        return rc;
    }
    if (cmd == "GetCurrentObjectives" && movie.valid()) {
        // The pause menu has Friends after Resume and three objective labels.
        auto items = movie.number("nbSelectableItems");
        if ((items == 5 || items == 6 || items == 7) &&
            movie.number("menu.components.collection.length") == items + 3)
            movie.hide_item(1);
    }
    if (cmd == "GetConnectionTypes" && params == "PLAYERMATCH=0" && movie.valid()) {
        auto rebuild = rebuilding && rebuilding->source == source ? rebuilding : nullptr;
        int page = rebuild ? rebuild->page : main_page;
        // A refresh while open must keep the IDs behind the visible labels.
        if (!rebuild && allow_noray && movie.number("menu.subMenuSelectedIndex") == 3) {
            auto first = movie.number("menu.sublist.locIDs.0");
            if (first == int(quick_match)) page = find_page;
            if (first == int(host_ip)) page = direct_page;
        }
        if (populate(movie, page)) {
            if (rebuild) rebuild->done = true;
            // MainMenuPage requests connections on activation and on each open.
            // Friends immediately precedes Exit in both stock layouts.
            auto count = movie.number("menu.components.collection.length");
            if (count == 9 || count == 10) movie.hide_item(int(count) - 2);
            ECHELON_INFO("Echelon Multiplayer menu populated");
            return 1;
        }
        ECHELON_WARN("Native Multiplayer list unavailable. Keeping stock entries.");
    }
    if (cmd == "LocalizeDescription" && params.find("SECTION=CONNECTIONTYPES_DESC ") != params.npos &&
        movie.valid()) {
        auto key = params.find(" KEY=Description");
        if (key == params.npos) return forward();
        auto value = params.substr(key + std::strlen(" KEY=Description"));
        if (value == "1" && has_find_game(movie)) {
            movie.describe("Find or host a game by mode, map and difficulty.");
            return 1;
        }
        if (value == "3") {
            // All patch layouts have a custom second row. Preserve stock LAN help on rollback.
            auto second = movie.number("connectionTypesIDs.1");
            if (second >= int(host_code) && second <= int(main_page)) {
                movie.describe("Create or join a game on your home network.");
                return 1;
            }
        }
        for (auto& row : rows) {
            if (value != std::to_string(row.id)) continue;
            if (row.action == Request::status) show_action(manager, movie, row.id);
            else movie.describe(row.description);
            return 1;
        }
    }
    if (cmd == "SetGameMode" && params == "GAMEMOD=2" && movie.valid()) {
        // MainMenuPage sends this immediately before dispatching a connection
        // ID. Custom IDs have no game action. Pass all stock IDs through.
        int id = selection(movie);
        if (auto row = lookup(id)) {
            if (row->action) {
                auto notice = net::request(*row->action);
                if (id == disconnect) handoff = {};
                else if (notice.empty()) await_partner(manager, movie, false);
                show_action(manager, movie, id, notice);
            } else if (!rebuilding && allow_noray) {
                Rebuild change{source, id};
                rebuilding = &change;
                movie.call("callbackObject.setupConnectionTypes", "B", 1);
                rebuilding = nullptr;
                if (!change.done) ECHELON_WARN("Could not open Multiplayer page %d", id);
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
}

void install(const Config& cfg) {
    multiplayer = cfg.enable_lan_fix && cfg.native_menu;
    if (!cfg.skip_intros && !multiplayer) return;
    allow_nohub = cfg.enable_noray && cfg.enable_nohub;
    allow_noray = cfg.enable_noray;
    if (MH_Initialize() != MH_OK) {
        ECHELON_WARN("Could not initialize menu hooks");
        return;
    }
    auto image = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    auto pe = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + dos->e_lfanew);
    auto section = IMAGE_FIRST_SECTION(pe);
    for (unsigned i = 0; i < pe->FileHeader.NumberOfSections; ++i, ++section) {
        if (std::memcmp(section->Name, ".text\0", 6) || !(section->Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        auto start = image + section->VirtualAddress;
        Code code{start, start + section->Misc.VirtualSize};
        if (!code.readable()) continue;
        if (cfg.skip_intros) install_intro(code);
        bool want_find = multiplayer && allow_nohub && cfg.original_find_game;
        if (cfg.skip_intros || multiplayer) {
            bool hooked = install_update(code);
            live_updates = multiplayer && hooked;
            advance_title = cfg.skip_intros && hooked;
            original_find = want_find && hooked;
            if (!hooked) ECHELON_WARN("Menu update unavailable. Keeping title prompt and compact menu.");
        }
        if (!multiplayer && !advance_title) return;
        if (attach(code)) {
            if (multiplayer) ECHELON_INFO("Native Multiplayer menu hook installed");
            return;
        }
    }
    ECHELON_WARN("Native menu API unavailable. Stock menu retained.");
}
}
