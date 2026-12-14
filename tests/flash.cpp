// Minimal x86 movie test double. The signature fixtures let the unmodified
// release DLL find and hook this EXE. No game files or Flash runtime needed.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <cmath>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "menu line %d: %s\n", \
    __LINE__, #x); ExitProcess(1); } } while (false)

void wait_for(const char*);
extern "C" int __fastcall dispatch(void*, void*, const char*, const char*, void*) asm("_dispatch");
extern "C" void movie_call();
extern "C" void startup_movie();
extern "C" int __fastcall frame(void*, void*, float) asm("_frame");
extern "C" { int movie_count = 0; }
asm(R"(
.text
# C-455 startup and menu update signatures with minimal test bodies.
_startup_movie:
.byte 0x55,0x8d,0x6c,0x24,0x88,0x81,0xec,0x80,0,0,0,0xa1
.long _movie_count
.byte 0x33,0xc5,0x89,0x45,0x74,0x53,0x56,0x57,0xbe,0,0,0,0,0x68,0,0,0,0,0x8b,0xce
call 1f
call 1f
push %eax
incl _movie_count
add $8,%esp
pop %edi
pop %esi
pop %ebx
add $128,%esp
pop %ebp
ret
1: ret

_frame:
.byte 0x55,0x8b,0xec,0xd9,0x45,0x08,0x83,0xec,0x48,0x56,0x57,0x51,0xd9,0x1c,0x24,0x8b,0xf1
call 1f
.byte 0x8b,0x8e,0xc4,0x02,0,0
add $4,%esp
pop %edi
pop %esi
leave
mov $42,%eax
ret $4
1: ret

_dispatch:
.byte 0x55,0x8d,0x6c,0x24,0x94,0x81,0xec,0xc0,0,0,0,0x53,0x56,0x57
.byte 0x89,0x4d,0x68,0x33,0xdb,0x33,0xff
call 1f
.byte 0x8b,0xf0
pop %edi
pop %esi
pop %ebx
add $192,%esp
pop %ebp
jmp _stock_menu
1: ret

# String path wrapper stores a borrowed pointer in its first field.
.byte 0x33,0xc0,0x56,0x8b,0xf1,0x57,0x8b,0x7c,0x24,0x0c,0x89,0x46,4,0x89
.byte 0x46,8,0x89,6,0x89,0x46,0x0c,0x38,7,0x74,0
mov %edi,(%esi)
pop %edi
pop %esi
ret $4

.byte 0x8b,0xce,0x5e,0xe9,0,0,0,0
.macro destructor width
.byte 0x56,0x8b,0xf1,0x33,0xc0,0x39,0x46,8,0x89,0x46,4,0x74,10,0x6a,\width
.byte 0x89,0x46,8,0xe8,0,0,0,0
pop %esi
ret
.endm
destructor 1
destructor 2

_movie_call:
.byte 0x55,0x8b,0xec,0x83,0xec,0x34,0x56,0x8b,0x75,0x0c,0x8b,0xce,0xe8,0,0,0,0
.byte 0x8b,0x4d,8,0x8d,0x55,0x18,0x52,0xff,0x75,0x14,0x8d,0x55,0xcc,0xff,0x75
.byte 0x10,0xc6,6,0,0x8b,1,0x52,0xff,0x50,0x34
# The dummy call above leaves its return address on the stack.
add $4,%esp
pop %esi
leave
ret
)");

namespace {
struct Flash {
    void** table;
    unsigned char manager_data[0x2c8]{};
    int presses = 0;
    std::vector<int> ids, visible;
    std::vector<std::wstring> labels;
    std::wstring description;
    int flags = 0, index = 0, parent = -1;
    bool reject = false, uplay = true, finding = false, public_button = false;
    bool background = false, automatic = false, entered = false;
    int results = 0, searches = 0, creates = 0, joins = 0, titles = 0;
    std::string game_mode, map, difficulty;
    std::wstring title;
    std::wstring page_title = L"LAN";
    int items = 9, selectable = 0, disabled = -1, hidden = -1;

    int send(const char* name, const char* args) {
        return dispatch(this, nullptr, name, args, this);
    }
    void setup(bool rebuild = true) {
        ids.clear();
        labels.clear();
        flags = 0;
        // On C-455 the arrays are still empty when the stock command
        // returns to the hook. Only then does the stock list appear.
        if (send("GetConnectionTypes", "PLAYERMATCH=0") == 17) {
            CHECK(ids.empty() && labels.empty() && !flags);
            ids = {1, 3};
            labels = {L"FIND MATCH", L"LAN"};
            flags = 2;
        }
        if (rebuild) {
            visible = ids;
            parent = 3;
            index = 0;
        }
    }
    void select(int id) {
        for (size_t i = 0; i < visible.size(); ++i) {
            if (visible[i] != id) continue;
            index = int(i);
            auto args = "FILE=Menus SECTION=CONNECTIONTYPES_DESC KEY=Description" + std::to_string(id);
            send("LocalizeDescription", args.c_str());
            return;
        }
        CHECK(false);
    }
    int accept() { return send("SetGameMode", "GAMEMOD=2"); }
};

int __fastcall press(Flash* f, void*, const char* command, const char* args, int player) {
    CHECK(!std::strcmp(command, "SignIn") && !std::strcmp(args, "LIVE=0 PRESSSTART=1") && !player);
    return ++f->presses;
}

std::string_view field(const char** path) {
    std::string_view name(*path);
    constexpr std::string_view prefix = "_root.FlashMenu.callbackObject.";
    CHECK(name.starts_with(prefix));
    return name.substr(prefix.size());
}

double __fastcall read_number(Flash* f, void*, const char** path) {
    std::string_view name(*path);
    if (name == "_root.FlashMenu.frame.activePage.isInFindMode") return f->finding;
    if (name == "_root.FlashMenu.frame.activePage.lobbyIsInit") return !f->finding;
    if (name == "_root.FlashMenu.frame.activePage.menu.subMenuSelectedIndex") return f->parent;
    if (name == "_root.FlashMenu.frame.pages.collection.14.servers.components.collection.length") return 6;
    if (name == "_root.FlashMenu.frame.pages.collection.14.servers.items.length") return f->results;
    auto key = field(path);
    if (key == "servers.components.collection.length") return f->background ? 6 : NAN;
    if (key == "isInFindMode") return f->finding;
    if (key == "gameModeID") return 2;
    if (key == "selectedMap") return 0;
    if (key == "selectedDiff") return 1;
    if (key == "connectionTypes.length") return f->labels.size();
    if (key == "connectionTypesIDs.length") return f->ids.size();
    if (key == "connectionAvailable.length") return f->flags;
    if (key == "menu.components.collection.length") return f->items;
    if (key == "nbSelectableItems") return f->selectable;
    if (key == "menu.selectedIndex") return 3;
    if (key == "menu.subMenuSelectedIndex") return f->parent;
    if (key == "menu.sublist.selectedIndex") return f->index;
    if (key.starts_with("connectionTypesIDs.") || key.starts_with("menu.sublist.locIDs.")) {
        auto& data = key.starts_with("menu") ? f->visible : f->ids;
        size_t i = key.back() - '0';
        if (i < data.size()) return data[i];
    }
    return NAN;
}

void __fastcall set_bool(Flash* f, void*, const char** path, int value) {
    CHECK(!std::strcmp(*path, "_root.FlashMenu.isUPlayAvailable"));
    f->uplay = value;
}

void __fastcall resize(Flash* f, void*, const char** path, float length) {
    auto key = field(path);
    if (key == "connectionTypes.length") f->labels.resize(length);
    else if (key == "connectionTypesIDs.length") f->ids.resize(length);
    else if (key == "connectionAvailable.length") f->flags = int(length);
    else CHECK(false);
}

void __fastcall invoke(Flash* f, void*, void*, const char** path, const char* fmt, uintptr_t* args) {
    std::string_view method(*path);
    if (method == "_root.FlashMenu.sendCommand") {
        CHECK(!std::strcmp(fmt, "WW"));
        std::wstring cmd(reinterpret_cast<const wchar_t*>(args[0]));
        std::wstring params(reinterpret_cast<const wchar_t*>(args[1]));
        f->send(std::string(cmd.begin(), cmd.end()).c_str(), std::string(params.begin(), params.end()).c_str());
        return;
    }
    if (method == "_root.FlashMenu.frame.pages.collection.14.hasControllerConnected") {
        f->background = true;
        return;
    }
    if (method == "_root.FlashMenu.frame.activePage.hasControllerConnected") {
        f->background = false;
        return;
    }
    if (method == "_root.FlashMenu.frame.lobby.setIsInFindMode") {
        f->finding = args[0];
        return;
    }
    if (method == "_root.FlashMenu.frame.activePage.handleEngineCallback") {
        CHECK(!std::wcscmp(reinterpret_cast<const wchar_t*>(args[0]), L"Localize"));
        f->page_title = L"LAN";
        return;
    }
    if (method == "_root.FlashMenu.frame.activePage.setTitle") {
        f->page_title = reinterpret_cast<const wchar_t*>(args[0]);
        return;
    }
    if (method == "_root.FlashMenu.frame.refreshPageTitle") {
        f->title = f->page_title;
        return;
    }
    if (method == "_root.FlashMenu.frame.setDescription") {
        CHECK(!std::strcmp(fmt, "BW") && args[0] == 1);
        f->description = reinterpret_cast<const wchar_t*>(args[1]);
        for (auto term : {L"Noray", L"nohub", L"UDP", L"IPv4", L"relay", L"peer"})
            CHECK(f->description.find(term) == f->description.npos);
        return;
    }
    auto name = field(path);
    if (name == "servers.removeItems") {
        CHECK(f->background);
        f->results = 0;
    }
    else if (name == "handleEngineCallback") {
        CHECK(f->finding && !std::strcmp(fmt, "W"));
        CHECK(!std::wcscmp(reinterpret_cast<const wchar_t*>(args[0]), L"FailedToJoin"));
        f->public_button = true;
    }
    else if (name.starts_with("menu.components.collection.")) {
        int i = name[std::strlen("menu.components.collection.")] - '0';
        CHECK(i >= 0 && i < f->items);
        if (name.ends_with(".disable")) f->disabled = i;
        else if (name.ends_with(".hide")) f->hidden = i;
        else CHECK(false);
    }
    else if (name == "setupConnectionTypes") {
        CHECK(!std::strcmp(fmt, "B") && args[0] == 1);
        f->setup();
    }
    else if (name == "connectionTypes.push") f->labels.emplace_back(reinterpret_cast<const wchar_t*>(args[0]));
    else if (name == "connectionTypesIDs.push") {
        if (!f->reject) f->ids.push_back(args[0]);
    } else if (name == "connectionAvailable.push") ++f->flags;
    else CHECK(false);
}
}

extern "C" int __fastcall stock_menu(Flash*, void*, const char*, const char*, void*) asm("_stock_menu");
extern "C" int __fastcall stock_menu(Flash* f, void*, const char* name, const char* args, void*) {
    if (!f->automatic) return 17;
    std::string_view cmd(name);
    if (cmd == "UnInitMPConnection") f->finding = false;
    if (cmd == "SetGameMode") f->game_mode = args;
    if (cmd == "SetMap") f->map = args;
    if (cmd == "SetDifficulty") f->difficulty = args;
    if (cmd == "SearchForMatches" || cmd == "RefreshMatches") {
        CHECK(f->background && !f->results);
        ++f->searches;
    }
    if (cmd == "CreateSession" || cmd == "JoinMatch") {
        CHECK(!f->background);
        if (cmd == "CreateSession") ++f->creates;
        else {
            CHECK(f->results == 1 && !std::strcmp(args, "INDEX=0"));
            ++f->joins;
        }
        f->entered = true;
    }
    if (cmd == "SetPageTitle") ++f->titles;
    return 17;
}

void test_menu(std::string mode) {
    void* vtable[32]{};
    vtable[11] = reinterpret_cast<void*>(press);
    vtable[13] = reinterpret_cast<void*>(invoke);
    vtable[14] = reinterpret_cast<void*>(movie_call);
    vtable[26] = reinterpret_cast<void*>(read_number);
    vtable[30] = reinterpret_cast<void*>(set_bool);
    vtable[31] = reinterpret_cast<void*>(resize);
    Flash f{vtable};
    Flash other{vtable};
    CHECK(f.send("SetUPlayFlag", "") == 17);
    f.setup();
    if (mode == "menu-off") {
        CHECK(f.uplay && f.hidden == -1 && f.disabled == -1);
        CHECK(f.ids == std::vector<int>({1, 3}));
        return;
    }
    wait_for("Native Multiplayer menu hook installed");
    CHECK(!f.uplay && f.hidden == 7 && f.disabled == 7);
    auto expected = std::vector<int>{1, 8101, 8102, 8110, 3, 8105, 8106};
    if (mode == "menu-compact") expected.front() = 8109;
    if (mode == "menu-local") expected = {8103, 8104, 3, 8105, 8106};
    if (mode == "menu-nohub-off") expected.erase(expected.begin());
    if (mode == "menu-splitscreen") expected = {1, 8101, 8102, 8110, 2, 8105, 8106};
    CHECK(f.ids == expected);
    if (mode == "menu-splitscreen") {
        f.select(2);
        CHECK(f.labels[f.index] == L"SPLIT SCREEN");
        CHECK(f.accept() == 17);
        f.select(8110);
        CHECK(f.labels[f.index] == L"LOCAL / DIRECT");
        CHECK(f.accept() == 1 && f.ids == std::vector<int>({8103, 8104, 3, 8105, 8106, 8111}));
        f.select(3);
        CHECK(f.labels[f.index] == L"LOCAL PLAY" && f.accept() == 17);
        return;
    }
    auto direct_menu = [&] {
        if (mode == "menu-local") return;
        f.select(8110);
        CHECK(f.accept() == 1 && f.ids == std::vector<int>({8103, 8104, 3, 8105, 8106, 8111}));
        f.setup(false);
        CHECK(f.visible == f.ids);
    };
    if (mode != "menu-local") {
        f.select(8101);
        CHECK(f.labels[f.index] == L"INVITE FRIEND" && f.description.find(L"code") != f.description.npos);
        f.select(8102);
        CHECK(f.labels[f.index] == L"JOIN WITH CODE" && f.description.starts_with(L"Copy"));
        direct_menu();
        f.select(8111);
        CHECK(f.accept() == 1 && f.ids == expected);
    }
    if (expected.front() == 8109) {
        CHECK(f.labels.front() == L"FIND GAME");
        f.select(8109);
        CHECK(f.accept() == 1 && f.ids == std::vector<int>({8107, 8108, 3, 8105, 8106, 8111}));
        f.setup(false);
        CHECK(f.visible == f.ids);
        f.select(8111);
        CHECK(f.accept() == 1 && f.ids == expected);
    }
    CHECK(f.send("GetConnectionTypes", "PLAYERMATCH=1") == 17);
    CHECK(f.ids == expected);
    CHECK(f.ids.size() == f.labels.size() && f.flags == int(f.ids.size()));
    f.setup(false);
    CHECK(f.ids == f.visible);
    f.select(3);
    CHECK(f.labels[f.index] == L"LOCAL PLAY" && f.description.find(L"Create") != f.description.npos);
    CHECK(f.accept() == 17);
    CHECK(f.send("InitMPConnection", "TYPE=LAN") == 17);
    CHECK(f.send("SearchForMatches", "PERFORM_SEARCH=1") == 17 && f.title.empty());
    CHECK(f.send("CreateSession", "") == 17);
    CHECK(f.send("InitLobby", "") == 17 && f.title.empty());
    CHECK(frame(&f, nullptr, 0) == 42 && f.title.empty());
    auto expect_lobby = [&] {
        wait_for("Peer connected");
        f.automatic = true;
        bool guest = mode.ends_with("-client");
        f.results = 1; // Leftover row from a previous search.
        int searches = guest ? (mode == "menu-client" ? 1 : 2) : 0;
        for (int tick = 0; tick < 125 && !f.titles; ++tick) {
            Sleep(75);
            CHECK(frame(&other, nullptr, 0) == 42);
            CHECK(frame(&f, nullptr, 0) == 42);
            if (f.entered) {
                f.entered = f.finding = false;
                CHECK(f.send("InitLobby", "") == 17);
            }
            if (f.searches == 1 && searches == 2 && f.background && tick < 25)
                f.background = false; // Simulate moving the mouse during discovery.
            if (mode == "menu-ip-client" && f.searches == 1) {
                if (f.description.starts_with(L"Couldn't join.")) {
                    CHECK(!f.joins && !f.background);
                    f.select(8105);
                    CHECK(f.accept() == 1);
                } else f.results = 2; // Never guess between multiple games.
            }
            if (guest && f.searches == searches && !f.results) {
                CHECK(guest && !f.joins);
                f.results = 1;
            }
        }
        CHECK(f.creates == !guest && f.joins == guest && f.searches == searches);
        CHECK(!f.finding && f.titles == 1 && f.title == L"ONLINE LOBBY");
        CHECK(f.page_title == L"LAN");
        CHECK(f.game_mode == "GAMEMOD=2");
        if (!guest) {
            CHECK(f.map == (mode == "menu-public-host" ? "INDEX=1" : "INDEX=0"));
            CHECK(f.difficulty == "DIFFICULTY=1");
        }
    };
    if (expected.front() == 1) {
        f.select(1);
        CHECK(f.accept() == 17 && f.description.find(L"mode, map and difficulty") != f.description.npos);
        CHECK(f.send("InitMPConnection", "TYPE=ONLINE") == 1);
        f.finding = true;
        CHECK(f.send("InitLobby", "") == 17 && f.public_button);
        CHECK(other.send("CreateSession", "") == 17);
        if (mode.starts_with("menu-public-")) {
            if (mode == "menu-public-host" || mode == "menu-public-cancel") {
                CHECK(f.send("ActivateMatchManager", "ACTIVE=0 CUSTOM=1") == 17);
                CHECK(f.send("CreateSession", "") == 1);
            } else CHECK(f.send("FindMatch", "DIFFICULTY=1") == 1);
            // Optional local playtest against the real game. Handshake only.
            if (mode == "menu-public-probe") {
                wait_for("Peer connected via Noray");
                Sleep(15000);
                return;
            }
            if (mode == "menu-public-empty" || mode == "menu-public-failed") {
                bool empty = mode == "menu-public-empty";
                wait_for(empty ? "No open games on nohub" : "Could not query nohub");
                Sleep(250);
                CHECK(frame(&f, nullptr, 0) == 42);
                CHECK(f.description.starts_with(empty ? L"No matching" : L"Search failed"));
                return;
            }
            if (mode == "menu-public-cancel") {
                wait_for("Public game listed on nohub");
                CHECK(f.send("FindMatch", "DIFFICULTY=1") == 1 && f.description.find(L"Disconnect") != f.description.npos);
                Sleep(200);
                CHECK(frame(&f, nullptr, 0) == 42 && f.description.find(L"Disconnect") != f.description.npos);
            }
        } else if (mode == "menu-private") {
            CHECK(f.send("CreatePrivateMatch", "") == 1);
            wait_for("Noray host code");
            Sleep(200);
            CHECK(frame(&f, nullptr, 0) == 42 && f.description.starts_with(L"Code copied"));
        }
        if (mode == "menu-public-host" || mode == "menu-public-client") {
            expect_lobby();
            return;
        }
        CHECK(f.send("LeaveMatch", "") == 17);
        CHECK(f.send("CreateSession", "") == 17);
        f.finding = false;
        if (mode == "menu-public-cancel" || mode == "menu-private") {
            if (mode == "menu-private") {
                f.select(8105);
                CHECK(f.accept() == 1);
                Sleep(250);
                CHECK(frame(&f, nullptr, 0) == 42 && f.description.starts_with(L"Code copied again."));
            }
            f.select(8106);
            CHECK(f.accept() == 1);
            wait_for("Returned to LAN");
            return;
        }
    }
    if (mode.ends_with("-host") || mode.ends_with("-client")) {
        bool direct = mode.starts_with("menu-ip");
        if (mode == "menu-ip-client") {
            HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
            CHECK(owner && OpenClipboard(owner) && EmptyClipboard());
            const char ip[] = "127.0.0.1:29303";
            auto memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(ip));
            CHECK(memory);
            std::memcpy(GlobalLock(memory), ip, sizeof(ip));
            GlobalUnlock(memory);
            CHECK(SetClipboardData(CF_TEXT, memory));
            CloseClipboard();
            DestroyWindow(owner);
        }
        bool client = mode.ends_with("-client");
        if (direct) direct_menu();
        f.select((direct ? 8103 : 8101) + int(client));
        CHECK(f.accept() == 1);
        if (mode == "menu-ip-client") {
            CHECK(f.send("TRAVEL_MENU", "PAGE=IndexPage") == 17);
            wait_for("Peer connected");
            CHECK(f.send("InitMPConnection", "TYPE=LAN") == 17);
            CHECK(f.send("SearchForMatches", "PERFORM_SEARCH=1") == 17);
            CHECK(f.title == L"ONLINE GAMES" && f.page_title == L"LAN");
            CHECK(f.send("UnInitMPConnection", "") == 17);
            f.title.clear();
            f.select(8105);
            CHECK(frame(&f, nullptr, 0) == 42 && f.game_mode.empty());
            CHECK(f.accept() == 1);
        }
        expect_lobby();
        return;
    }
    if (mode == "menu-empty") {
        CHECK(OpenClipboard(nullptr) && EmptyClipboard());
        CloseClipboard();
        f.select(8102);
        CHECK(f.accept() == 1);
        Sleep(250);
        CHECK(frame(&f, nullptr, 0) == 42 && f.description == L"Copy your friend's invite code and try again.");
        direct_menu();
        f.select(8104);
        CHECK(f.accept() == 1);
        Sleep(250);
        CHECK(frame(&f, nullptr, 0) == 42 && f.description == L"Copy your friend's IP address and try again.");
        return;
    }
    direct_menu();
    f.select(8103);
    CHECK(f.accept() == 1);
    auto initial = f.description;
    wait_for("Direct IP host waiting");
    Sleep(200);
    CHECK(frame(&other, nullptr, 0) == 42 && f.description == initial);
    CHECK(frame(&f, nullptr, 0) == 42 && f.description.starts_with(L"Waiting"));
    f.select(8105);
    CHECK(f.description.find(L"Share your IP address") != f.description.npos);
    f.select(8106);
    CHECK(f.accept() == 1);
    f.select(8104);
    auto hint = f.description;
    wait_for("Returned to LAN");
    Sleep(200);
    CHECK(frame(&f, nullptr, 0) == 42 && f.description == hint);
    f.select(8105);
    CHECK(f.description.starts_with(L"Disconnected"));
    f.parent = -1;
    f.hidden = f.disabled = -1;
    f.selectable = 7;
    CHECK(f.send("GetCurrentObjectives", "") == 17 && f.hidden == -1);
    f.items = 10;
    CHECK(f.send("GetCurrentObjectives", "") == 17 && f.disabled == 1 && f.hidden == 1);
    f.reject = true;
    f.setup();
    CHECK(f.ids == std::vector<int>({1, 3}) && f.labels.size() == 2 && f.flags == 2);
    CHECK(f.send("LocalizeDescription", "FILE=Menus SECTION=CONNECTIONTYPES_DESC KEY=Description3") == 17);
    vtable[14] = nullptr;
    f.setup();
    CHECK(f.ids == std::vector<int>({1, 3}) && f.accept() == 17);
}
