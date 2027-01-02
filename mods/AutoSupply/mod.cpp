// Auto Supply (AutoSupply), the version for Stracker's Loader.
//
// Takes the chosen items out of the blue supply box by itself at the start of a quest, one stack of each: the usual share of one hunter.
//
// For every stack the function is called that the game's own supply window calls for one slot (exe+0x1B6BC20). The game then does everything
// itself: it gives the item, asks the host when others may be there, and lowers the stack in the box for everybody. No item is made, and nothing is
// written into the game's memory from here.
//
//   - When: a few seconds after the start, once the hunter has stood, walked or run freely for a second: no start scene, no menu, map or message,
//     no saving, nothing in the hands. All of it is read again in the frame of every take. Not in quests that use a pouch of their own.
//   - Left alone: everything that is not chosen; items that would stay after the quest; stacks that do not fit whole; the last free slots of the
//     pouch; a second stack of the same item; the whole box from the moment the player opens it.
//   - The first test: the first take ever is one single stack, in a quest that is played alone. That stack is watched until the quest is over and
//     the game has taken back what is left of it. Only when all of that was as expected several stacks are taken, and only then with other hunters.
//     The state of the test stands in the ini file (FirstTake). When something is not as expected, the mod stops, says why in the menu, and stays
//     off until "Reset to default".
//
// Works next to Pouch Reset Key and Pickup All: they never move supply items, and each of them changes the pouch within one call.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "AutoSupply"
#define TITLE_EN "Auto Supply"
#define TITLE_JA "自動補給"

#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using i32 = std::int32_t;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
void State(char* to, int size, bool ja);

enum { kEnabled, kStateLine, kItemsHeading, kFirstItem, kItemEnd = kFirstItem + 12, kKeepFree, kWait, kMessage, kFirstTake, kSettingCount };
constexpr int kMostSlots = 20;
char gFirstTake[1024];

// All of them are supply items: the game takes back what is left of them after the quest. In this order they are taken.
struct Item { int id; const char *en, *ja; };
constexpr Item kItems[] = {
    {182, "First-aid Med+", "応急薬グレート"}, {181, "First-aid Med", "応急薬"}, {201, "EZ Tranq Bomb", "支給品の捕獲用麻酔玉"},
    {183, "EZ Ration", "携帯食料"}, {185, "EZ Max Potion", "支給品の秘薬"}, {184, "EZ Lifepowder", "支給品の生命の粉塵"},
    {189, "EZ Herbal Powder", "支給品の漢方の粉塵"}, {190, "EZ Demon Powder", "支給品の鬼人の粉塵"}, {191, "EZ Hardshell Powder", "支給品の硬化の粉塵"},
    {187, "EZ Shock Trap", "支給品のシビレ罠"}, {188, "EZ Pitfall Trap", "支給品の落とし穴"}, {200, "EZ Farcaster", "支給品のモドリ玉"},
};
constexpr int kKinds = static_cast<int>(std::size(kItems));
static_assert(kItemEnd - kFirstItem == kKinds);

#define ITEM(name, which, first) {.section = "Items", .key = name, .value = first, .en = kItems[which].en, .ja = kItems[which].ja}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Items", .kind = Kind::Heading, .flags = kOpen, .en = "Items", .ja = "取る品",
     .helpEn = "The game takes back what is left of them after the quest.", .helpJa = "残った分は、クエストのあとでゲームが回収します。"},
    ITEM("FirstAidMedPlus", 0, 1), ITEM("FirstAidMed", 1, 1), ITEM("TranqBomb", 2, 1), ITEM("Ration", 3, 0), ITEM("MaxPotion", 4, 0),
    ITEM("Lifepowder", 5, 0), ITEM("HerbalPowder", 6, 0), ITEM("DemonPowder", 7, 0), ITEM("HardshellPowder", 8, 0), ITEM("ShockTrap", 9, 0),
    ITEM("PitfallTrap", 10, 0), ITEM("Farcaster", 11, 0),
    {.section = "Items", .kind = Kind::Heading},
    {.section = "Settings", .key = "KeepFreeSlots", .kind = Kind::Int, .value = 4, .low = 0, .high = kMostSlots, .en = "Keep free slots",
     .ja = "空けておく枠",
     .helpEn = "In the item pouch. Pouch Reset Key makes room at 3 or fewer. In another hunter's quest at least 2 stay free.",
     .helpJa = "アイテムポーチの枠です。3 以下にすると、Pouch Reset Key が空きを作り始めます。ほかのハンターのクエストでは、少なくとも 2 枠を空けておきます。",
     .formatEn = "%.0f", .formatJa = "%.0f"},
    {.section = "Settings", .key = "WaitSeconds", .kind = Kind::Float, .value = 5, .low = 5, .high = 60, .step = 1, .en = "Wait after the start",
     .ja = "始まってから待つ時間", .helpEn = "Then it waits until your hunter moves freely.", .helpJa = "そのあと、ハンターが自由に動けるまで待ちます。",
     .formatEn = "%.0f s", .formatJa = "%.0f 秒", .iniHelp = "Seconds after the start of the quest. Then it waits until your hunter moves freely."},
    {.section = "Settings", .key = "ShowMessage", .value = 1, .en = "Show a message", .ja = "画面に知らせる",
     .helpEn = "One line in the chat area, in English.", .helpJa = "チャットの欄に、英語で 1 行出します。"},
    // "Reset to default" empties it; Changed() then puts it back, and only a failure is forgotten
    {.section = "State", .key = "FirstTake", .kind = Kind::Text, .flags = kIniOnly | kReset, .en = "Written by the mod",
     .helpEn = "The state of the first test. Empty: not made yet; else calling, given, passed or failed, with details.",
     .text = gFirstTake, .textSize = sizeof gFirstTake},
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int which) { return gSettings[which].On(); }
bool Chosen(int kind) { return On(kFirstItem + kind); }

int KindOf(int id) {                     // place in kItems, -1 = not one of them
    for (int k = 0; k < kKinds; ++k) if (kItems[k].id == id) return k;
    return -1;
}

// ---------- text ----------
// A short text that stays good for the next 31 calls.
__attribute__((format(printf, 1, 2))) const char* Say(const char* format, ...) {
    static char text[32][512];
    static unsigned next;
    char* const to = text[next++ % 32];
    va_list args;
    va_start(args, format);
    std::vsnprintf(to, sizeof text[0], format, args);
    va_end(args);
    return to;
}

template <int N> struct Text {           // a text that grows and stops when it is full
    char s[N] = {};
    int n = 0;
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        const int m = std::vsnprintf(s + n, static_cast<std::size_t>(N - n), format, args);
        va_end(args);
        if (m > 0) n = std::min(n + m, N - 1);
    }
};

const char* Name(int id) {
    const int k = KindOf(id);
    return k < 0 ? Say("item %d", id) : Say("%s (%d)", kItems[k].en, id);
}

const char* Short(double v) {            // at most two digits behind the point, no zeros at the end
    char* const text = const_cast<char*>(Say("%.2f", v));
    char* end = text + std::strlen(text);
    while (end[-1] == '0') --end;
    if (end[-1] == '.') --end;
    *end = 0;
    return text;
}

// A reason, in both languages and with details for the log. rest: nothing more is taken in this quest
struct Why {
    const char *en = nullptr, *ja = nullptr;
    bool rest = false;
    char detail[256] = "";
    Why With(const char* text) const {
        Why w = *this;
        std::snprintf(w.detail, sizeof w.detail, "%s", text);
        return w;
    }
    const char* Log() const { return detail[0] ? Say("%s (%s)", en, detail) : en; }
    explicit operator bool() const { return en != nullptr; }
};
constexpr Why kByHand{"you used the supply box yourself", "支給品ボックスを自分で開けました", true},
              kNoRoom{"no room in the item pouch", "アイテムポーチに空きがありません"},
              kNotThere{"none of the chosen items is in the box", "選んだ品が、支給品ボックスにありません"},
              kNoOther{"the other chosen items are not in the box", "ほかに選んだ品は、支給品ボックスにありません"},
              kBusy{"waiting until your hunter is free", "ハンターが自由に動けるのを待っています"},
              kSessions{"the connection changed or is not complete", "通信の状態が変わったか、そろっていません", true},
              kGameNotReady{"waiting for the game", "ゲームの準備を待っています"},
              kStoppedForGood{"stopped until the game is restarted", "ゲームを起動し直すまで止まっています", true};

// ---------- the game's code ----------
constexpr u64 kTake = 0x1B6BC20;         // void(sQuest, int list, int slot): what the game's own supply window calls for one slot
struct Code { const char* name; u64 at; const char* hex; };
constexpr Code kCode[] = {               // everything that this mod relies on
    {"take one slot", kTake,
     "40 53 55 56 57 48 83 EC 78 41 8B F8 8B EA 48 8B F1 8B C2 85 D2 74 13 83 F8 01 0F 85 29 01 00 00 48 8D 1C BD 3A 51 00 00 EB 08 48 "
     "8D 1C BD C2 50 00 00 48 03 DF 48 8D 1C D9 48 85 DB 0F 84 07 01 00 00 48 8B 0D 4F 8A 65 03"},
    {"the answer to a take", 0x1B64610,
     "40 53 56 57 48 83 EC 70 48 8B F1 48 8B DA 8B 4A 24 8B 52 20 85 D2 74 13 83 FA 01 0F 85 34 01 00 00 48 8D 3C 8D 3A 51 00 00 EB 08 "
     "48 8D 3C 8D C2 50 00 00 48 03 F9 48 8D 3C FE"},
    {"room for an item", 0x1897090, "89 4C 24 08 53 55 57 41 56 48 83 EC 38 8B DA E8 6C 05 00 00 48 8B 0D A5 C8 77 03"},
    {"both sessions on", 0x1B02720,
     "81 FA 80 00 00 00 75 06 8B 91 BC 49 05 00 83 FA 02 73 60 4C 8B 05 7E 1F 6C 03 33 C0 49 8B 88 58 02 00 00 48 85 C9 75 04 8B C8 EB "
     "04 48 8B 49 10 4D 8B 80 60 02 00 00"},
    {"slot address", 0x1B58450,
     "85 D2 74 1B 83 FA 01 74 03 33 C0 C3 41 8B C0 48 8D 04 80 48 8D 80 3A 51 00 00 48 8D 04 C1 C3 41 8B C0 48 8D 04 80 48 8D 80 C2 50 "
     "00 00 48 8D 04 C1 C3"},
    {"who took from a slot", 0x1B583E0,
     "4C 8B C9 85 D2 74 1B 83 FA 01 74 06 B8 FF FF FF FF C3 41 8B C0 48 8D 0C 80 41 8B 84 C9 E8 89 02 00 C3 41 8B C0 48 8D 0C 80 41 8B "
     "84 C9 28 86 02 00 C3"},
    {"own hunter index", 0x1B41C00, "48 89 5C 24 08 57 48 83 EC 20 48 8B B9 40 AE 00 00 48 8B D9 48 8B 0D 9D 2A 68 03"},
    {"host test", 0x1B02960, "81 FA 80 00 00 00 75 06 8B 91 BC 49 05 00 48 8B 05 43 1D 6C 03 8B CA 48 8B 8C C8 58 02 00 00"},
    {"session members", 0x1AF9CC6, "48 81 C1 D0 66 00 00 0F 1F 00 44 38 21 74 05 41 3B C7 74 30 FF C0 48 FF C2 48 81 C1 30 01 00 00"},
    {"supply flag", 0x1898630,
     "48 83 EC 28 85 C9 74 2F 83 F9 FF 74 2A 48 8B 05 BC 99 77 03 48 85 C0 74 1E 8B D1 48 8B C8 E8 AD A0 BC FE 48 85 C0 74 0F 8B 40 18 "
     "83 E0 02 74 07"},
    {"item table entry", 0x462700, "48 8B C1 3B 91 B8 00 00 00 72 03 33 C0 C3 48 8B 80 C8 00 00 00 48 63 CA 48 8B 04 C8 C3"},
    {"which pouch", 0x1897639, "8B 40 18 83 E0 01 74 0B B8 03 00 00 00 48 83 C4 20 5B C3"},
    {"which pouch, ammo", 0x1898608, "0F B6 40 10 3C 01 74 04 3C 04 75 07 B0 01"},
    {"carry limit", 0x18971A7, "0F BE 40 12"},
    {"current save data", 0x1B8DBB0, "48 63 81 A0 00 00 00 48 69 C0 00 CC 26 00 48 03 81 A8 00 00 00 C3"},
    {"pouch address", 0x13558E0, "83 EA 01 74 45 83 EA 01 74 2F 83 EA 01 74 19 83 FA 01 74 11 41 8B C0 48 05 08 38 00 00 48 C1 E0 04 48 03 C1 C3"},
    {"pouch sizes", 0x1355A80,
     "85 D2 74 29 83 EA 01 74 1E 83 EA 01 74 1F 83 EA 01 74 0E 83 FA 01 74 03 33 C0 C3 B8 02 00 00 00 C3 B8 05 00 00 00 C3 B8 10 00 00 "
     "00 C3 B8 18 00 00 00 C3"},
    {"box address", 0x1353490, "41 8B C0 48 C1 E0 04 85 D2 75 0A 48 05 08 8A 03 00 48 03 C1 C3"},
    {"pouch copy byte", 0x1353360, "80 B9 A0 91 26 00 00"},
    {"count setter", 0x11CEA20, "89 51 0C 85 D2 75 09 41 80 F8 01 75 03 89 51 08 C3"},
    {"quest enter", 0x1B6A7C4, "C7 41 38 02 00 00 00 48 C7 41 54 02 00 00 00"},
    {"the quest's stage", 0x1B7125E, "48 8B 05 53 30 65 03 44 8B 81 B0 91 02 00 44 39 80 28 D3 00 00 75 DA"},
    {"hunters in the quest", 0x1B6ACF2,
     "48 8B 05 37 40 4A 03 8B 88 8C 94 02 00 89 8B 7C 73 01 00 83 F9 01 76 0D BA 01 00 00 00 48 8B CB E8 D9 27 00 00"},
    {"late join answer", 0x1B63989, "C7 43 3C 02 00 00 00 41 8B 56 A0"},
    {"late join byte", 0x1B659E2, "40 88 73 40"},
    {"in-town byte", 0x1B646E4, "48 8B 05 CD FB 65 03 80 B8 EA D2 00 00 01 74 71"},
    {"supply window", 0x1B6BD11, "48 8B 8E 88 8C 02 00 48 85 C9 74 3F"},
    {"input lock", 0x11A9356, "48 8B 0D FB B1 01 04 8B 81 68 0E 00 00 D1 E8 A8 01 75 46 8B 81 88 0E 00 00 D1 E8 A8 01 75 3A"},
    {"start scene", 0x24F898, "48 8B 0D D1 E5 DB 04 83 79 58 01 77 47"},
    {"saving", 0xCDD21C, "48 8B 05 2D 67 33 04 83 B8 D0 F8 01 00 01 74 17"},
    {"message window", 0x25EA35, "48 8B 05 04 5C F6 04 40 38 B0 C0 46 01 00 0F 85 9E 02 00 00"},
};

// null = the bytes are there, otherwise the first ones that are
const char* OtherBytes(const Code& c) {
    u8 want[96], now[96];
    std::size_t n = 0;
    for (const char* p = c.hex; *p && n < sizeof want; ++n) {
        char* end;
        want[n] = static_cast<u8>(std::strtoul(p, &end, 16));
        p = end;
    }
    if (!Read(Exe() + c.at, now, n)) return "not readable";
    if (!std::memcmp(now, want, n)) return nullptr;
    return Say("%02X %02X %02X %02X %02X %02X %02X %02X", now[0], now[1], now[2], now[3], now[4], now[5], now[6], now[7]);
}

// ---------- where things are ----------
// The supply box in sQuest: list 0 with 24 slots, right behind it list 1 with 16.
constexpr u64 kBoxAt = 0x28610, kWindowAt = 0x28C88, kQuestStageAt = 0x291B0, kHuntersAt = 0x2948C;
constexpr int kSlots = 40, kList0 = 24;
struct BoxSlot { u64 table, a; i32 item, count, taker, group; u8 open, b[7]; };          // taker: who took last, -1 = nobody
static_assert(sizeof(BoxSlot) == 0x28 && offsetof(BoxSlot, item) == 0x10 && offsetof(BoxSlot, open) == 0x20);
// cUserData: the item pouch, the byte that says that the game keeps a copy of it (arenas), the item box
constexpr u64 kPouchAt = 0x38080, kCopyAt = 0x2691A0, kStoreAt = 0x38A08, kSavingAt = 0x1F8D0;
constexpr int kPouchSlots = 24, kStoreSlots = 400;
struct PouchSlot { u64 table; i32 item, count; };
constexpr u64 kArmActions = 0x6878;      // the controller of the arms: map, items, slinger

// ---------- one look at everything ----------
struct Look {
    const char* unread = nullptr;        // the first thing that could not be read; then nothing may be decided
    u64 quest = 0, window = 0;
    int state = 0, join = 0, late = 0, id = 0, status = 0, end = 0, questStage = 0, hunters = 0;
    BoxSlot box[kSlots] = {};
    int stage = 0, town = 0;
    bool loaded = false;
    int net = 0, lobby = 0, hostSeat = 0, ownSeat = 0, members = 0, own = 0, othersHere = 0;     // net, lobby: 1 = on, 0 = off
    float health = 0;
    char act[100] = "", arm[100] = "";   // the names of the actions of the body and of the arms, "" = not known
    u64 user = 0;
    int slot = 0, saving = 0, copy = 0;
    PouchSlot pouch[kPouchSlots] = {};
    u32 lock1 = 0, lock2 = 0;
    int demo = 0, message = 0;

    bool Running() const { return state == 2 && status == 2; }
    bool Direct() const { return net == 0 && lobby == 0; }               // no session: the game gives the items itself, without asking a host
    bool Others() const { return hunters > 1 || members > 1 || othersHere > 0; }
    bool Alone() const { return !Others() && late == 0; }
    int Held(int item) const {
        int n = 0;
        for (const PouchSlot& p : pouch) if (p.item == item) n += p.count;
        return n;
    }
    int Free() const {
        int n = 0;
        for (const PouchSlot& p : pouch) n += p.item == 0;
        return n;
    }
    void Missing(const char* what) { if (!unread) unread = what; }
};

// The object at a place; table = the method table that it must have, 0 = one of the exe
u64 Thing(u64 at, u64 table) {
    const u64 p = Ptr(Exe() + at);
    u64 t;
    if (!p || !Read(p, t)) return 0;
    return (table ? t == Exe() + table : t > Exe() && t < Exe() + 0x5600000) ? p : 0;
}

void ReadQuest(Look& w) {                // in every frame
    struct { i32 state, join; u8 late, a[11]; i32 id, b, status, end; } head;            // +0x38 .. +0x5B
    static_assert(offsetof(decltype(head), id) == 0x14 && offsetof(decltype(head), status) == 0x1C && sizeof head == 0x24);
    w.unread = nullptr;
    w.quest = Thing(addr::kSQuestPtr, addr::ksQuestTable);
    if (!w.quest || !Read(w.quest + 0x38, head)) {
        w.unread = "the quest";
        return;
    }
    w.state = head.state;
    w.join = head.join;
    w.late = head.late;
    w.id = head.id;
    w.status = head.status;
    w.end = head.end;
}

// The supply box and the pouch. Also used right after a take.
bool ReadGoods(Look& w) {
    if (!Read(w.quest + kBoxAt, w.box) || !Read(w.quest + kWindowAt, w.window)) {
        w.Missing("the supply box");
        return false;
    }
    const u64 all = Thing(addr::kSUserDataPtr, addr::ksUserDataTable);
    u64 first;
    w.user = 0;
    if (!all || !Read(all + addr::Save::kSlot, w.slot) || w.slot < 0 || w.slot > 2 || !Read(all + addr::Save::kData, first) || !first ||
        !Read(all + kSavingAt, w.saving)) {
        w.Missing("the save data");
        return false;
    }
    const u64 user = first + static_cast<unsigned>(w.slot) * addr::Save::kSlotSize;
    u8 copy;
    bool good = Read(user + kPouchAt, w.pouch) && Read(user + kCopyAt, copy);
    if (good) {
        w.copy = copy;
        for (const PouchSlot& p : w.pouch) good &= p.item >= 0 && p.item <= 9999 && p.count >= 0 && p.count <= 9999;
    }
    if (!good) {
        w.Missing("the item pouch");
        return false;
    }
    w.user = user;
    return true;
}

void ReadPlace(Look& w) {
    w.stage = w.town = -1;
    w.loaded = false;
    const u64 area = Thing(addr::kSMhAreaPtr, addr::ksMhAreaTable);
    u8 town, change, done;
    i32 before, parts;
    if (!area || !Read(area + addr::Area::kStage, w.stage) || !Read(area + addr::Area::kTown, town) ||
        !Read(area + addr::Area::kStageBefore, before) || !Read(area + addr::Area::kChangePending, change) ||
        !Read(area + addr::Area::kAreaCount, parts)) {
        w.Missing("the stage");
        return;
    }
    w.town = town;
    if (before != w.stage || change || parts < 1 || parts > 8) return;
    for (int i = 0; i < parts; ++i)
        if (!Read(Ptr(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8) + addr::Area::kAreaLoaded, done) || !done) return;
    w.loaded = true;
}

// As the game's own test (exe+0x1B02720): no object counts as off.
bool Session(u64 at, int& on, u64& body) {
    u64 session;
    u8 b;
    on = -1;
    body = 0;
    if (!Read(at, session) || (session && !Read(session + 0x10, body))) return false;
    if (!body) {
        on = 0;
        return true;
    }
    if (!Read(body + 0xBFF0, b)) return false;
    on = b & 1;
    return true;
}

int ReadNet(Look& w) {                   // gives the kind of the session in use: 0 quest, 1 lobby
    w.net = w.lobby = w.hostSeat = w.ownSeat = -1;
    w.members = 0;
    i32 kind = -1;
    const u64 net = Thing(addr::kSMhNetworkPtr, 0);
    u64 body, other;
    if (!net || !Read(net + 0x549BC, kind) || !Session(net + 0x258, w.net, body) || !Session(net + 0x260, w.lobby, other)) {
        w.Missing("the network state");
        return kind;
    }
    if (w.net != 1) return kind;
    static struct { u8 there, rest[0x12F]; } seats[16];
    if (!Read(body + 0xBFE8, w.hostSeat) || !Read(body + 0xBFEC, w.ownSeat) || !Read(body + 0x66D0, seats)) {
        w.Missing("the members of the session");
        return kind;
    }
    for (const auto& s : seats) w.members += s.there != 0;
    return kind;
}

// The name of the action that runs now. They stand in the exe.
bool ActionNow(u64 control, char (&name)[100]) {
    i32 set, id, count;
    u64 list, action, at;
    name[0] = 0;
    if (!Read(control + 0xAC, set) || !Read(control + 0xB0, id) || set < 0 || set > 3 || id < 0) return false;
    const u64 lists = control + 0x68 + static_cast<unsigned>(set) * 16;
    if (!Read(lists, list) || !Read(lists + 8, count) || id >= count) return false;
    if (!Read(list + static_cast<unsigned>(id) * 8ull, action) || !Read(action + 0x20, at) || at <= Exe() || at >= Exe() + 0x5600000) return false;
    return ReadText(at, name, sizeof name);
}

void ReadHunters(Look& w, int kind) {
    static struct { u64 id; i32 index[2]; u64 hunter; u8 rest[0x740 - 0x18]; } places[addr::Players::kPlaces];
    static_assert(sizeof places[0] == addr::Players::kPlaceSize);
    w.own = -1;
    w.othersHere = 0;
    w.act[0] = w.arm[0] = 0;
    w.health = 0;
    const u64 players = Thing(addr::kSPlayerPtr, addr::ksPlayerTable);
    u64 me, hunter = 0, table, health;
    if (!players || !Read(players + addr::Players::kOwnId, me) || !Read(players + 0x48, places)) {
        w.Missing("the list of hunters");
        return;
    }
    bool found = false;
    for (const auto& p : places) {
        if (!found && p.id == me) {      // the first one, as the game does (exe+0x1B41C00)
            found = true;
            w.own = kind == 0 || kind == 1 ? p.index[kind] : -1;
            hunter = p.hunter;
        } else if (p.hunter) {
            u8 state;
            if (!Read(p.hunter + addr::Unit::kState, state)) w.Missing("another hunter");
            else w.othersHere += (state & 0xE) != 0;
        }
    }
    if (!hunter || !Read(hunter, table) || table != Exe() + addr::kuPlayerTable) {
        w.Missing("your hunter");
        return;
    }
    if (!Read(hunter + addr::Hunter::kHealth, health) || !Read(health + 0x64, w.health)) w.Missing("your health");
    const bool body = ActionNow(hunter + addr::Hunter::kActions, w.act), arms = ActionNow(hunter + kArmActions, w.arm);
    if (!body || !arms) w.Missing("your hunter's action");
}

// Everything else that decides whether a take is all right now.
void ReadRest(Look& w) {
    if (!Read(w.quest + kQuestStageAt, w.questStage) || !Read(w.quest + kHuntersAt, w.hunters)) w.Missing("the quest");
    ReadPlace(w);
    ReadHunters(w, ReadNet(w));
    const u64 pad = Thing(addr::kSMhPadPtr, 0), demo = Thing(addr::kSEventDemoPtr, 0), gui = Thing(addr::kSMhGUIPtr, addr::ksMhGUITable);
    if (!pad || !Read(pad + 0xE68, w.lock1) || !Read(pad + 0xE88, w.lock2)) w.Missing("the input lock");
    if (!demo || !Read(demo + 0x58, w.demo)) w.Missing("the state of scenes");
    u8 message = 0;
    if (!gui || !Read(gui + 0x146C0, message)) w.Missing("the message windows");
    w.message = message;
}

struct Row {                             // what the game's list says about an item
    int limit, type, belt;
    u32 flags;
    bool ItemPouch() const { return type == 0 && !(flags & 1) && belt != 1 && belt != 4; }       // the game's own rule (exe+0x1897610)
    bool Supply() const { return (flags & 2) != 0; }                     // the game takes these back at the end of the quest
};
bool ReadRow(int id, Row& row) {
    u64 table, list, entry;
    i32 count;
    u8 b[0x1C];
    if (id <= 0 || !Read(Exe() + addr::kItemData, table) || !Read(table + 0xB8, count) || id >= count || !Read(table + 0xC8, list)) return false;
    if (!Read(list + static_cast<unsigned>(id) * 8ull, entry) || !Read(entry, b)) return false;
    row.limit = static_cast<signed char>(b[0x12]);
    row.belt = b[0x10];
    std::memcpy(&row.type, b + 0x0C, 4);
    std::memcpy(&row.flags, b + 0x18, 4);
    return true;
}

int InStore(u64 user, int item) {        // how many of an item are in the item box, -1 = not readable
    static PouchSlot store[kStoreSlots];
    if (!user || !Read(user + kStoreAt, store)) return -1;
    int n = 0;
    for (const PouchSlot& s : store) if (s.item == item) n += s.count;
    return n;
}

// ---------- the state of the first test ----------
// One of these words, then details. "calling" stands in the file only from right before the first call until its answer.
constexpr const char *kCalling = "calling", *kGiven = "given", *kPassed = "passed", *kFailed = "failed";
bool Is(const char* state) { return !std::strncmp(gFirstTake, state, std::strlen(state)); }

// The ini file as text. As the base does it, also when an editor has saved it as UTF-16 or with a UTF-8 mark; it stays as it is. One at a time.
alignas(2) char gRaw[64 * 1024];         // the base takes no longer file either
char gText[sizeof gRaw / 2 * 3 + 2 * sizeof gFirstTake];

struct IniFile {
    HANDLE h = INVALID_HANDLE_VALUE;
    DWORD error = ERROR_PATH_NOT_FOUND, mark = 0;                        // mark: the bytes before the text
    std::size_t n = 0;                   // the length of the text
    bool low = false, high = false;      // UTF-16 with the low or the high byte first
    bool empty = false;                  // nothing in it. The base makes such a file anew, as one that is gone
    char *from = nullptr, *to = nullptr; // the value of FirstTake in the text, null = there is no such line

    IniFile(DWORD access, DWORD share) {
        wchar_t path[MAX_PATH];
        HMODULE own = nullptr;
        constexpr DWORD kHow = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
        if (!GetModuleHandleExW(kHow, reinterpret_cast<LPCWSTR>(&gRaw), &own)) return;
        const DWORD length = GetModuleFileNameW(own, path, MAX_PATH);
        wchar_t* const name = length && length < MAX_PATH ? wcsrchr(path, L'\\') : nullptr;
        constexpr wchar_t kFile[] = L"\\" MOD_NAME ".ini";
        if (!name || static_cast<std::size_t>(name - path) + std::size(kFile) > MAX_PATH) return;
        std::memcpy(name, kFile, sizeof kFile);
        for (int i = 0; i < 20 && h == INVALID_HANDLE_VALUE; ++i) {      // the base or an editor may hold it for a moment
            if (i) Sleep(5);
            h = CreateFileW(path, access, share, nullptr, OPEN_EXISTING, 0, nullptr);
            error = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
            if (error && error != ERROR_SHARING_VIOLATION) return;
        }
    }
    IniFile(const IniFile&) = delete;
    ~IniFile() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }

    bool Gone() const { return empty || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }

    static void Swap(DWORD size) { for (DWORD i = 0; i + 1 < size; i += 2) std::swap(gRaw[i], gRaw[i + 1]); }

    bool Load() {                        // false: not readable (then error says why), or not clean text
        DWORD size = 0;
        if (error) return false;
        if (!ReadFile(h, gRaw, sizeof gRaw, &size, nullptr)) {
            error = GetLastError();
            return false;
        }
        low = size >= 2 && !std::memcmp(gRaw, "\xFF\xFE", 2);
        high = size >= 2 && !std::memcmp(gRaw, "\xFE\xFF", 2);
        mark = low || high ? 2 : size >= 3 && !std::memcmp(gRaw, "\xEF\xBB\xBF", 3) ? 3 : 0;
        if (low || high) {
            if (high) Swap(size);
            const auto* const wide = reinterpret_cast<const wchar_t*>(gRaw + 2);
            const int length = static_cast<int>(size - 2) / 2;
            const int m = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, length, gText, sizeof gRaw / 2 * 3, nullptr, nullptr);
            n = m > 0 && size % 2 == 0 ? static_cast<std::size_t>(m) : 0;
        } else std::memcpy(gText, gRaw + mark, n = size - mark);
        gText[n] = 0;
        empty = size == mark;
        if (!n || size == sizeof gRaw || std::memchr(gText, 0, n)) return false;
        Find(gSettings[kFirstTake]);
        return true;
    }

    void Find(const Setting& s) {        // the line "key=" in its section
        const std::size_t section = std::strlen(s.section), key = std::strlen(s.key);
        bool inside = false;
        for (char* p = gText; *p && !from;) {
            char* const end = p + std::strcspn(p, "\r\n");
            while (*p == ' ' || *p == '\t') ++p;
            if (*p == '[') inside = !_strnicmp(p + 1, s.section, section) && p[1 + section] == ']';
            else if (inside && !_strnicmp(p, s.key, key)) {
                char* q = p + key;
                while (*q == ' ' || *q == '\t') ++q;
                if (*q == '=') {
                    from = q + 1;
                    to = end;
                }
            }
            p = end + std::strspn(end, "\r\n");
        }
    }

    void Value(char (&value)[sizeof gFirstTake]) const {                 // without the quotes, "" when there is no such line
        const char *a = from, *b = to;
        while (a < b && (*a == ' ' || *a == '\t')) ++a;
        if (a < b && *a == '"')
            if (const void* const quote = std::memchr(a + 1, '"', static_cast<std::size_t>(b - a - 1))) {
                ++a;
                b = static_cast<const char*>(quote);
            }
        while (b > a && (b[-1] == ' ' || b[-1] == '\t')) --b;
        std::snprintf(value, sizeof value, "%.*s", static_cast<int>(b - a), a ? a : "");
    }

    bool Save() {
        DWORD size = mark, done = 0;     // the mark still stands at the front of gRaw
        if (low || high) {
            const int m = MultiByteToWideChar(CP_UTF8, 0, gText, static_cast<int>(n), reinterpret_cast<wchar_t*>(gRaw + 2), sizeof gRaw / 2 - 2);
            if (m <= 0) return false;
            size += static_cast<DWORD>(m) * 2;
            if (high) Swap(size);
        } else {
            if (mark + n >= sizeof gRaw) return false;
            std::memcpy(gRaw + mark, gText, n);
            size += static_cast<DWORD>(n);
        }
        return SetFilePointer(h, 0, nullptr, FILE_BEGIN) == 0 && WriteFile(h, gRaw, size, &done, nullptr) && done == size && SetEndOfFile(h) &&
               FlushFileBuffers(h);
    }
};

// The base saves a changed setting about half a second later. "calling" must be in the file before the game's function is called, because it tells
// the next start that the game ended there. So it is written here, while the file is held alone; the base gets it as any change.
bool gNoFile;                            // there was no file, or nothing in it, the last time
bool WriteNow(const Setting& s) {
    IniFile f(GENERIC_READ | GENERIC_WRITE, 0);
    const bool read = f.Load();
    gNoFile = f.Gone();
    if (!read) return false;
    static Text<sizeof gFirstTake + 160> line;
    line = {};
    const char* const quote = std::strpbrk(s.text, ";#") ? "\"" : "";    // or the rest would be a comment
    char* const end = gText + f.n;
    if (!f.from) {                       // the line is gone: a section can stand there twice
        f.from = f.to = end;
        line.Add("\r\n[%s]\r\n%s=%s%s%s\r\n", s.section, s.key, quote, s.text, quote);
    } else line.Add("%s%s%s", quote, s.text, quote);
    const auto text = static_cast<std::size_t>(line.n), rest = static_cast<std::size_t>(end - f.to);
    std::memmove(f.from + text, f.to, rest);
    std::memcpy(f.from, line.s, text);
    f.n = static_cast<std::size_t>(f.from - gText) + text + rest;
    return f.Save();
}

char gMark[sizeof gFirstTake];           // the state as this mod wrote or read it
bool gStarted, gForget;
bool gHeld;                              // the ini file could not be read at the start: then nothing is done, and the state in it stays

// false = it does not stand in the file; "calling" is then not set at all
bool Store(const char* state, const char* detail = "") {
    if (*state) std::snprintf(gFirstTake, sizeof gFirstTake, "%s: %s", state, detail);
    else gFirstTake[0] = 0;
    for (char* p = gFirstTake; *p; ++p) if (*p == '"' || *p == '\r' || *p == '\n') *p = '\'';
    const bool good = WriteNow(gSettings[kFirstTake]);
    if (!good && Is(kCalling)) {
        std::memcpy(gFirstTake, gMark, sizeof gFirstTake);
        return false;
    }
    std::memcpy(gMark, gFirstTake, sizeof gMark);
    SettingChanged();
    return good;
}

// Did somebody save a file without the state? After "Reset to default" the old one still stands there, for about half a second.
bool EmptyInFile() {
    IniFile f(GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    char value[sizeof gFirstTake];
    if (!f.Load()) return f.empty;
    f.Value(value);
    return !value[0];
}

// The state only changes here, not by the file while the game runs. "Reset to default" empties it: a failure is then forgotten, so that the test
// can be made once more. A pass stays, and so does a test that is under way.
void Changed() {
    if (gHeld && !gMark[0]) std::memcpy(gMark, gFirstTake, sizeof gMark);                // the base could read the file later
    if (!gStarted || !std::strcmp(gFirstTake, gMark)) return;
    gForget |= !gFirstTake[0] && !EmptyInFile();
    std::memcpy(gFirstTake, gMark, sizeof gFirstTake);
    SettingChanged();
}

// ---------- one quest ----------
constexpr double kSettledFor = 1, kGiveUpAfter = 180, kAnswerWithin = 3, kBetweenTakes = 0.3, kLookAgain = 1;
constexpr int kMostNoAnswer = 2, kMostWaitLines = 80;
// As a guest the answer comes some frames later. The game lowers the stack also when the pouch has filled up by then, so a stack that needs a new
// slot leaves this many free, whatever the setting says.
constexpr int kGuestSpare = 2;
constexpr int kTakenBack = 8;            // the quest's state in which the game has just taken the supply items back (exe+0x1B61326..0x1B61433)

struct Taken { int item, count, before, inStore; double at; bool looked; };
struct Outing {
    int id = 0, net = 0, lobby = 0, slot = 0, waits = 0;
    u64 user = 0;
    double at = 0, freeSince = -1, nextTake = 0, townAt = 0;
    bool middle = false, test = false, townSeen = false, talked = false, takenBack = false;
    Why rest;                            // why nothing more is taken in this quest
    Taken took[kKinds] = {};
    int tookCount = 0;
    bool leave[kKinds] = {};             // items that are not tried (again) in this quest
    char said[kKinds][160] = {};

    const Taken* Took(int item) const {
        for (int i = 0; i < tookCount; ++i) if (took[i].item == item) return &took[i];
        return nullptr;
    }
    void Leave(int item) { if (const int k = KindOf(item); k >= 0) leave[k] = true; }
    bool Leaves(int item) const { const int k = KindOf(item); return k >= 0 && leave[k]; }
};
struct Request { int at, item, count, held, free, inStore, frames; double time; bool test, direct, others; } gRequest;
Look gW, gBefore;                        // gBefore: box and pouch right before the take
Outing gOut, gAfter;                     // the quest that runs, and one that is over and still has to be checked
bool gOuting, gChecking, gAsked;         // gOut, gAfter and gRequest are in use
bool gBlind = true;                      // it is not known what happened to the box before
int gItems[kSlots];                      // the item of each slot; a slot that was emptied loses it
BoxSlot gBoxBefore[kSlots];
bool gHaveBox;
Why gWhy;                                // why nothing is taken now
double gNow, gNextIdle;
char gStopped[160];                      // why nothing is taken until the game is restarted
int gNoAnswer;

const char* Place(int i) { return i < kList0 ? Say("0/%d", i) : Say("1/%d", i - kList0); }

const char* TakenText(const Outing& o) {
    Text<500> t;
    for (int i = 0; i < o.tookCount; ++i) t.Add("%s%s x%d", i ? ", " : "", Name(o.took[i].item), o.took[i].count);
    return t.n ? Say("%s", t.s) : "nothing";
}

void Chat(const char* text) {
    if (On(kMessage)) Detail("message%s: %s", ChatMessage(text) ? "" : " NOT shown", text);
}

void Announce(bool noRoom) {             // one short line on the screen per quest
    Outing& o = gOut;
    if (!gOuting || o.talked) return;
    if (o.tookCount) {
        Text<360> t;
        for (int i = 0; i < o.tookCount; ++i) t.Add("%s%s x%d", i ? ", " : TITLE_EN ": ", kItems[KindOf(o.took[i].item)].en, o.took[i].count);
        Chat(t.s);
    } else if (noRoom) Chat(TITLE_EN ": no room in the pouch");
    else return;
    o.talked = true;
}

void Rest(const Why& why) {
    if (!gOuting || gOut.rest) return;
    gOut.rest = why;
    Detail("DONE for this quest: %s; taken %s", why.Log(), TakenText(gOut));
    Announce(false);
}

void Wait(const Why& why) {
    if (gWhy && !std::strcmp(gWhy.Log(), why.Log())) return;
    gWhy = why;
    if (!gOuting || ++gOut.waits > kMostWaitLines) return;
    const char* const seen = gW.unread ? "" : Say(" | action %s, arms %s, input lock %X/%X, scene %d, message %d", gW.act, gW.arm, gW.lock1, gW.lock2,
                                                  gW.demo, gW.message);
    Detail("WAIT %s s after the start: %s%s", Short(gNow - gOut.at), why.Log(), seen);
}

// The game did something else than expected: off, also after a restart, until the player resets it.
void Fault(const char* what) {
    Log("FAULT: %s. Nothing is taken any more until the settings are reset", what);
    Store(kFailed, what);
    Chat(TITLE_EN ": stopped, see its settings");
    Rest(Why{"stopped", "止まりました", true}.With(what));
}

// The mod did not see everything: in the running quest nothing is taken any more.
void Missed(const char* why) {
    gBlind = true;
    gHaveBox = false;
    if (gOuting) Rest(Why{"it was not running all the time in this quest", "このクエストでは、途中で止まっていました", true}.With(why));
}

const char* Path() { return gW.Direct() ? "no session" : gW.hostSeat == gW.ownSeat ? "host" : "guest"; }

void EnterQuest() {
    ReadRest(gW);
    gOut = {};
    gOuting = true;
    gOut.id = gW.id;
    gOut.at = gNow;
    gOut.net = gW.net;
    gOut.lobby = gW.lobby;
    gOut.middle = gBlind;
    gOut.user = gW.user;
    gOut.slot = gW.slot;
    gHaveBox = false;
    gWhy = {};
    Detail("ENTER quest %d: %s, quest session %d, lobby %d, hunters %d, members %d, others here %d, joined late %d, joinSync %d, own index %d | "
           "stage %d, quest's stage %d, copy byte %d, free pouch slots %d | first test: %.300s%s%s", gW.id, Path(), gW.net, gW.lobby, gW.hunters,
           gW.members, gW.othersHere, gW.late, gW.join, gW.own, gW.stage, gW.questStage, gW.copy, gW.Free(),
           *gFirstTake ? gFirstTake : "not made yet", gW.unread ? " | not readable: " : "", gW.unread ? gW.unread : "");
    Text<900> t;                         // a line of the log holds about 1000 letters
    for (int i = 0; i < kSlots; ++i) {
        const BoxSlot& s = gW.box[i];
        if (KindOf(s.item) < 0) continue;
        if (t.n > 800) {
            Detail("BOX %s", t.s);
            t = {};
        }
        t.Add("%s%s %s x%d group %d%s", t.n ? ", " : "", Place(i), Name(s.item), s.count, s.group, s.open == 1 ? "" : " locked");
        if (s.taker != -1) t.Add(" taker %d", s.taker);
    }
    Detail("BOX %s", t.n ? t.s : "none of the items that this mod knows");
    // A late joiner gets the seat of a hunter who may have left: what that seat has taken counts as taken.
    for (int i = 0; i < kSlots; ++i) if (gW.own >= 0 && gW.box[i].taker == gW.own) gOut.Leave(gItems[i]);
}

void LeaveQuest() {
    if (gAsked) {
        Detail("the quest ended before the answer to the take of %s", Name(gRequest.item));
        if (gRequest.test) Store("");
        gAsked = false;
    }
    const char* const waiting = gOut.rest ? "" : Say("; still waiting: %s", gWhy ? gWhy.Log() : "");
    Detail("LEAVE quest %d after %s s, state %d, status %d: taken %s%s", gOut.id, Short(gNow - gOut.at), gW.state, gW.status, TakenText(gOut),
           waiting);
    gOuting = false;
    gWhy = {};
    gChecking = gOut.tookCount > 0;
    if (gChecking) gAfter = gOut;
}

// The box in the hands of the player. ours: the last change of the box was an own take
void LookAtBox(bool ours) {
    Outing& o = gOut;
    if (gW.window) Rest(kByHand.With("the supply window is open"));
    if (gHaveBox && !ours)
        for (int i = 0; i < kSlots; ++i) {
            const int before = gBoxBefore[i].count, now = gW.box[i].count, taker = gW.box[i].taker;
            if ((gAsked && gRequest.at == i) || now >= before) continue;
            const bool own = (taker == gW.own && taker >= 0) || (o.net == 0 && o.lobby == 0);
            Detail("BOX %s %s %d -> %d, taker %d%s", Place(i), Name(gItems[i]), before, now, taker, own ? " = you, by hand" : "");
            if (!own) continue;
            o.Leave(gItems[i]);
            Rest(kByHand.With(Say("you took %s", Name(gItems[i]))));
        }
    std::memcpy(gBoxBefore, gW.box, sizeof gBoxBefore);
    gHaveBox = true;
}

// ---------- may something be taken now? ----------
// The movements in which the player has his hunter under control and nothing else is going on.
bool Walks(const char* act) {
    for (const char* name : {"Common::IDLE", "Common::WALK", "Common::WALK_END", "Common::R_WALK_END", "Common::RUN", "Common::RUN_END",
                             "Common::RUN_END_TO_TURN", "Common::DASH", "Common::DASH_END", "Common::DASH_TURN"})
        if (!std::strcmp(act, name)) return true;
    return false;
}

// What stands against a take in this frame; nothing = it may be done.
Why Problem() {
    const Look& w = gW;
    const Outing& o = gOut;
    if (Is(kFailed)) return Why{"stopped", "止まりました", true}.With(gFirstTake);
    if (gStopped[0]) return kStoppedForGood.With(gStopped);
    if (o.middle) return {"it did not see the start of this quest", "クエストの初めを見ていません", true};
    if (o.id == 1601) return Why{"this quest is left alone", "このクエストでは働きません", true}.With("its supply items are not always taken back");
    if (gNow - o.at > kGiveUpAfter) {
        Why last = gWhy ? gWhy : kNotThere;
        last.rest = true;
        return last;
    }
    if (!On(kEnabled)) return {"off", "切ってあります"};
    if (w.unread) return kGameNotReady.With(Say("%s cannot be read", w.unread));
    if (w.state != 2 || w.status != 2 || w.end != 0)
        return Why{"the quest is ending", "クエストが終わる所です"}.With(Say("state %d, status %d, end %d", w.state, w.status, w.end));
    if (w.user != o.user || w.slot != o.slot) return {"the save data changed", "セーブデータが変わりました", true};
    if (w.copy != 0) return {"this quest uses a pouch of its own", "このクエストは、専用のポーチを使います", true};
    if (w.net != w.lobby || w.net != o.net || w.lobby != o.lobby)
        return kSessions.With(Say("quest session %d -> %d, lobby %d -> %d", o.net, w.net, o.lobby, w.lobby));
    if (w.own < 0 || w.own > 15 || (w.net == 1 && (w.own != w.ownSeat || w.members < 1)))
        return Why{"it is not certain which hunter is you", "どのハンターが自分か、確かではありません"}
            .With(Say("own index %d, own seat %d, members %d", w.own, w.ownSeat, w.members));
    if (!Is(kPassed) && !w.Alone())
        return Why{"with other hunters it starts after the first test, in a quest you play alone",
                   "ほかのハンターがいるときは、ひとりのクエストでの初回の試しが済んでから働きます", true}
            .With(Say("hunters %d, members %d, others here %d, joined late %d", w.hunters, w.members, w.othersHere, w.late));
    if (w.late != 0 && w.join != 2)
        return Why{"waiting for the contents from the host", "ホストから中身が届くのを待っています"}.With(Say("joinSync %d", w.join));
    if (gNow - o.at < static_cast<double>(gSettings[kWait].F())) return {"the quest has just started", "クエストが始まったばかりです"};
    if (w.town != 0 || !w.loaded || w.stage != w.questStage)
        return kBusy.With(Say("stage %d of %d, town %d, %s", w.stage, w.questStage, w.town, w.loaded ? "loaded" : "loading"));
    if (w.saving != 0) return kBusy.With("the game is saving");
    if (w.demo != 0) return kBusy.With(Say("a scene is running (%d)", w.demo));
    if (w.message != 0) return kBusy.With("a message window is open");
    if ((w.lock1 | w.lock2) & 2) return kBusy.With("the input is locked, a menu is open");
    if (std::strcmp(w.arm, "BustCommon::IDLE") != 0) return kBusy.With(Say("map, item or slinger: %s", w.arm));
    if (!Walks(w.act)) return kBusy.With(Say("action %s", w.act));
    if (!(w.health > 0)) return kBusy.With("no health");
    return {};
}

// ---------- which stack ----------
void Note(int kind, const char* why) {
    char(&said)[160] = gOut.said[kind];
    if (!std::strncmp(said, why, sizeof said - 1)) return;
    std::snprintf(said, sizeof said, "%s", why);
    Detail("SKIP %s: %s", Name(kItems[kind].id), why);
}

// true = r is a stack that may be taken; otherwise why not
bool Choose(Request& r, Why& why) {
    const Outing& o = gOut;
    const Look& w = gW;
    bool room = false, waiting = false, any = false;
    for (int k = 0; k < kKinds; ++k) {
        const int id = kItems[k].id;
        Row row;
        if (!Chosen(k)) continue;
        any = true;
        if (o.Took(id) || o.leave[k]) continue;
        waiting = true;
        if (!ReadRow(id, row)) {
            Note(k, "not in the game's list of items");
            continue;
        }
        if (!row.Supply() || !row.ItemPouch()) {
            Note(k, Say("not a supply item for the item pouch (flags %X, type %d, belt %d)", row.flags, row.type, row.belt));
            continue;
        }
        int open[kSlots], openCount = 0, copies = 0;
        for (int i = 0; i < kSlots; ++i) {
            if (gItems[i] != id) continue;
            ++copies;
            if (w.box[i].item == id && w.box[i].open == 1 && w.box[i].count > 0) open[openCount++] = i;
        }
        if (!openCount) {
            Note(k, copies ? Say("no open stack left (%d in all)", copies) : "not in the box");
            continue;
        }
        // The box holds one stack of an item for each hunter. Where there are fewer, one stack would be more than a share.
        const int hunters = std::max({1, w.hunters, w.members, w.othersHere + 1});
        if (copies < hunters) {
            Note(k, Say("only %d stacks for %d hunters", copies, hunters));
            continue;
        }
        const int at = open[w.own % openCount], count = w.box[at].count;
        if (row.limit < 1 || count > row.limit) {
            Note(k, Say("%d in one stack, but only %d can be carried", count, row.limit));
            continue;
        }
        const int held = w.Held(id), free = w.Free(), left = held > 0 ? free : free - 1;
        int keep = gSettings[kKeepFree].I();
        if (held == 0 && !w.Direct() && w.hostSeat != w.ownSeat) keep = std::max(keep, kGuestSpare);
        if (!Is(kPassed) && held > 0) {
            Note(k, "you carry some already; not for the first test");
            continue;
        }
        if (left < keep || left < 0 || held + count > row.limit) {
            room = true;
            Note(k, Say("no room: %d free slots, %d of %d carried, stack of %d, %d slots must stay free", free, held, row.limit, count, keep));
            continue;
        }
        r = {.at = at, .item = id, .count = count, .held = held, .free = free, .inStore = -1, .frames = 0, .time = gNow, .test = !Is(kPassed),
             .direct = w.Direct(), .others = w.Others()};
        return true;
    }
    why = !any ? Why{"no item is chosen", "品がひとつも選ばれていません"} : !waiting ? Why{"finished", "済みました", true} : room ? kNoRoom : kNotThere;
    return false;
}

// ---------- the take ----------
void Unexpected(int item, const char* what) {
    gAsked = false;
    gOut.Leave(item);
    Fault(what);
}

// Without a session everything happens inside the call, so nothing else may be different right after it.
void LookForOthers() {
    const Request& r = gRequest;
    for (int i = 0; i < kPouchSlots; ++i) {
        const PouchSlot &was = gBefore.pouch[i], &is = gW.pouch[i];
        if ((is.item == r.item && (was.item == 0 || was.item == is.item)) || (is.item == was.item && is.count == was.count)) continue;
        Unexpected(r.item, Say("pouch slot %d changed from %d x%d to %d x%d at the take of %s", i, was.item, was.count, is.item, is.count,
                               Name(r.item)));
        return;
    }
    for (int i = 0; i < kSlots; ++i) {
        const BoxSlot &was = gBefore.box[i], &is = gW.box[i];
        if (i == r.at || (is.item == was.item && is.count == was.count)) continue;
        Unexpected(r.item, Say("slot %s of the box changed at the take from %s", Place(i), Place(r.at)));
        return;
    }
}

void Got(int count, const char* saw) {
    const Request r = gRequest;
    Outing& o = gOut;
    gAsked = false;
    if (o.tookCount < kKinds) o.took[o.tookCount++] = {r.item, count, r.held, r.inStore, gNow, false};
    o.nextTake = gNow + kBetweenTakes;
    if (r.frames > 1) o.freeSince = -1;                  // the hunter was not looked at while the answer was on its way
    Detail("GOT %s x%d: %s, %d free pouch slots", Name(r.item), count, saw, gW.Free());
    if (!r.test) return;
    Store(kGiven, Say("%s x%d in quest %d, waiting for the end of the quest", Name(r.item), count, o.id));
    Rest({"the first test: one stack was taken, and it is watched until the quest is over", "初回の試しで 1 つ取り、クエストの終わりまで見ています",
          true});
}

// Has the take been answered? True when this look ended it, one way or the other. read: box and pouch could be read
bool Answer(bool read) {
    Request& r = gRequest;
    ++r.frames;
    const double waited = gNow - r.time;
    if (!read) {
        if (waited < kAnswerWithin) return false;
        Detail("NO ANSWER for %s: the box or the pouch cannot be read any more", Name(r.item));
    } else {
        const int left = gW.box[r.at].count, fell = r.count - left, held = gW.Held(r.item), rose = held - r.held, taker = gW.box[r.at].taker;
        static Look now;
        ReadQuest(now);
        if (!now.unread) ReadRest(now);
        else now.own = now.hunters = now.members = now.othersHere = 0;
        const bool mine = taker == now.own, others = r.others || now.Others();
        const char* const saw = Say("slot %d -> %d, taker %d, pouch %d -> %d, after %s ms, %d frames", r.count, left, taker, r.held, held,
                                    Short(waited * 1000), r.frames - 1);
        const char* const name = Name(r.item);
        const auto fault = [&](const char* what) {
            Unexpected(r.item, what);
            return true;
        };
        if (left < 0) return fault(Say("the count of a slot went below zero at %s: %s", name, saw));
        if (rose > r.count) return fault(Say("more arrived than was in the stack of %s: %s", name, saw));
        // With others: somebody may have taken a part of the same stack in the moment before, or asked for it right after. The answer to him, even
        // one with nothing, writes his index over the own one (exe+0x1B64709), so there the gain in the pouch is what counts.
        if (rose > 0 && ((mine && rose == fell) || (others && rose <= fell))) {
            Got(rose, saw);
            return true;
        }
        if (waited < kAnswerWithin) return false;
        // Alone, a stack that left the box must be in the pouch. With others the stack may have gone to somebody else a moment before: the host then
        // answers with nothing, and the slot shows the own index all the same.
        if (mine && fell > 0 && rose < fell && !others) return fault(Say("%s left the box but did not arrive: %s", name, saw));
        if (rose > 0) return fault(Say("%s arrived, but the box does not show it: %s", name, saw));
        const char* const gone = fell <= 0 ? "" : mine && held == 0 && gW.Free() == 0 ?
            "; the stack is gone and the pouch is full: it probably filled up before the answer, and the stack is lost" :
            "; the stack is gone, probably another hunter was faster";
        Detail("NO ANSWER for %s: %s%s", name, saw, gone);
    }
    ++gNoAnswer;
    gAsked = false;
    gOut.Leave(r.item);
    if (r.test) Store("");               // nothing came, nothing was lost: the test is made anew in a later quest
    if (gNoAnswer >= kMostNoAnswer) std::snprintf(gStopped, sizeof gStopped, "the game did not answer %d times", gNoAnswer);
    Rest({"a stack did not come, so the rest is left alone", "品が届かなかったので、残りは取りません", true});
    return true;
}

void Take(Request r) {
    if (OtherBytes(kCode[0])) {          // another mod may have put a hook there since the start
        std::snprintf(gStopped, sizeof gStopped, "another plugin has changed the function for a take");
        Rest(kStoppedForGood.With(gStopped));
        return;
    }
    const char* const what = Say("%s x%d in quest %d", Name(r.item), r.count, gOut.id);
    r.inStore = InStore(gW.user, r.item);
    if (r.test) {
        if (r.inStore < 0) {
            Wait(kGameNotReady.With("the item box cannot be read"));
            return;
        }
        if (!Store(kCalling, what)) {
            if (gNoFile) {               // the base makes a new one, with all settings, as soon as one of them has changed
                Store("not made yet", Say("the settings file was gone in quest %d", gOut.id));
                gOut.nextTake = gNow + kLookAgain;
                Wait({"the settings file is being made anew", "設定ファイルを作り直しています"});
                return;
            }
            Rest({"the settings file cannot be written, so the first test cannot be noted", "設定ファイルに書けないので、初回の試しができません", true});
            return;
        }
        gOut.test = true;
    }
    std::memcpy(gBefore.box, gW.box, sizeof gBefore.box);
    std::memcpy(gBefore.pouch, gW.pouch, sizeof gBefore.pouch);
    gRequest = r;
    gAsked = true;
    gWhy = {};
    Detail("TAKE %s %s%s: %s, own index %d, group %d, taker %d, held %d, free slots %d, in the item box %d | action %s, arms %s, input lock %X/%X, "
           "hunters %d, members %d", Place(r.at), what, r.test ? ", the first test" : "", Path(), gW.own, gW.box[r.at].group, gW.box[r.at].taker,
           r.held, r.free, r.inStore, gW.act, gW.arm, gW.lock1, gW.lock2, gW.hunters, gW.members);
    reinterpret_cast<void (*)(u64, int, int)>(Exe() + kTake)(gW.quest, r.at < kList0 ? 0 : 1, r.at < kList0 ? r.at : r.at - kList0);
    if (!ReadGoods(gW)) {
        Detail("right after the take the box or the pouch cannot be read");
        return;
    }
    if (r.direct) LookForOthers();
    if (!gAsked || Answer(true)) LookAtBox(true);
}

void Step() {
    ReadRest(gW);
    Outing& o = gOut;
    const auto stop = [](const Why& why) { why.rest ? Rest(why) : Wait(why); };
    Why why = Problem();
    if (why) {
        o.freeSince = -1;
        stop(why);
        return;
    }
    if (o.freeSince < 0) o.freeSince = gNow;
    if (gNow - o.freeSince < kSettledFor) {
        Wait(kBusy.With("free now; it must last 1 s without a break"));
        return;
    }
    if (gNow < o.nextTake) return;
    Request r;
    if (Choose(r, why)) {
        Take(r);
        return;
    }
    o.nextTake = gNow + kLookAgain;      // a slot may open later, or the pouch may get room
    Announce(why.en == kNoRoom.en);
    if (why.en == kNotThere.en && o.tookCount) why = kNoOther;
    stop(why);
}

// ---------- what became of it ----------
void LookAtTaken() {
    for (int i = 0; i < gOut.tookCount; ++i) {
        Taken& t = gOut.took[i];
        const double since = gNow - t.at;
        if (t.looked || since < 1) continue;
        const int held = gW.Held(t.item);
        if (held > t.before + t.count && !gOut.Leaves(t.item)) {
            t.looked = true;
            Fault(Say("%d %s are in the pouch soon after %d were taken", held, Name(t.item), t.count));
            return;
        }
        if (since < 10) continue;
        t.looked = true;
        Detail("CHECK 10 s later: %s, %d in the pouch, %d taken", Name(t.item), held, t.count);
    }
}

// After the quest the game must have taken back what is left, and nothing may be in the item box. next: the next quest begins already
void AfterQuest(bool next) {
    static Look w;
    Outing& o = gAfter;
    ReadQuest(w);
    if (!w.unread && ReadGoods(w)) ReadPlace(w);
    if (!next) {
        if (w.unread || w.town != 1 || !w.loaded) {
            o.townAt = 0;
            return;
        }
        if (o.townAt == 0) {
            o.townAt = gNow;
            return;
        }
        o.townSeen = true;
        if (gNow - o.townAt < 5 || w.saving != 0) return;
    }
    gChecking = false;
    const char* const why = !o.townSeen ? "the town was not seen after the quest" : w.unread ? Say("%s cannot be read", w.unread) :
                            w.user != o.user || w.slot != o.slot ? "another save is loaded" : nullptr;
    if (why) {
        Detail("RESULT of quest %d not checked: %s", o.id, why);
        if (o.test && Is(kGiven)) Store("");
        return;
    }
    Text<900> bad;
    for (int i = 0; i < o.tookCount; ++i) {
        const Taken& t = o.took[i];
        const int held = w.Held(t.item), store = InStore(w.user, t.item);
        Detail("RESULT of quest %d: %s, taken %d, pouch %d before and %d now, item box %d before and %d now", o.id, Name(t.item), t.count, t.before,
               held, t.inStore, store);
        if (held > 0) bad.Add("%s%d %s are still in the pouch after the quest", bad.n ? "; " : "", held, Name(t.item));
        if (store > t.inStore && t.inStore >= 0)
            bad.Add("%sthe item box holds %d %s, before the take %d", bad.n ? "; " : "", store, Name(t.item), t.inStore);
    }
    if (bad.n) {
        Fault(bad.s);
        return;
    }
    if (!o.test || !Is(kGiven)) return;
    if (!o.takenBack) {
        Detail("the first test is made anew: quest %d did not go through the state in which the game takes the supply items back (abandoned, or "
               "left for the title)", o.id);
        Store("");
        return;
    }
    Store(kPassed, Say("%s in quest %d", TakenText(o), o.id));
    Log("the FIRST TEST has passed: from the next quest on it takes every chosen item, also with other hunters");
}

// ---------- every frame ----------
void OneLook() {
    ReadQuest(gW);
    if (gW.unread) {
        Wait(kGameNotReady.With(Say("%s cannot be read", gW.unread)));
        return;
    }
    if (gOuting && ((gW.status != 2 && gW.status != 3) || gW.id != gOut.id)) LeaveQuest();
    // Clear, failure and return pass through this state. An abandoned quest and a way to the title do not.
    Outing* const last = gOuting ? &gOut : gChecking ? &gAfter : nullptr;
    if (last && gW.id == last->id && gW.state == kTakenBack) last->takenBack = true;
    if ((gW.status == 0 || gW.status == 1) && gW.state != 2) gBlind = false;
    if (gW.id == -1) {
        std::memset(gItems, 0, sizeof gItems);
        gHaveBox = false;
    }
    if (!gOuting && !gW.Running() && gW.status != 1) {
        if (gChecking && gNow >= gNextIdle) {
            gNextIdle = gNow + 0.25;
            AfterQuest(false);
        }
        return;
    }
    const bool read = ReadGoods(gW);
    if (read) for (int i = 0; i < kSlots; ++i) if (gW.box[i].item) gItems[i] = gW.box[i].item;
    if (!gOuting && gW.Running()) {
        if (gChecking) AfterQuest(true);
        EnterQuest();
    }
    if (!gOuting) return;
    if (!read) {
        Wait(kGameNotReady.With(Say("%s cannot be read", gW.unread)));
        if (gAsked) Answer(false);
        return;
    }
    const bool ours = gAsked && Answer(true);
    LookAtBox(ours);
    if (gAsked) return;
    LookAtTaken();
    if (!gOut.rest) Step();
}

void Tick() {
    static double last, nextLook;
    static DWORD thread;
    static bool wasEnabled = true;
    gNow = Seconds();
    if (last != 0 && gNow - last > 20) { // a long loading takes less
        Detail("no update for %.3f s", gNow - last);
        Missed("the mod was not running all the time");
    }
    last = gNow;
    if (gNow >= nextLook) {
        nextLook = gNow + 0.25;
        if (On(kEnabled) != wasEnabled) {
            wasEnabled = On(kEnabled);
            Detail("the mod was turned %s", wasEnabled ? "on" : "off");
        }
    }
    if (const DWORD now = GetCurrentThreadId(); thread != now) {
        if (thread) {
            Detail("the updates come on another thread now (%lu -> %lu)", thread, now);
            Missed("the updates changed to another thread");
        }
        thread = now;
    }
    if (gForget) {                       // "Reset to default"
        gForget = false;
        if (Is(kFailed)) {
            Detail("the failure is forgotten: the first test may be made again");
            Store("");
        }
    }
    OneLook();
}

char gOffReason[200];                    // the mod does nothing in this game start

bool Start() {
    gStarted = true;
    if (!gFirstTake[0]) {                // or another program held the file when the base wanted to read it
        IniFile f(GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
        if (f.Load()) f.Value(gFirstTake);
        else gHeld = f.error && !f.Gone();
    }
    std::memcpy(gMark, gFirstTake, sizeof gMark);
    if (gHeld) {
        std::snprintf(gOffReason, sizeof gOffReason, "its settings file cannot be read (it is left as it is)");
        StopWorking(gOffReason);
        return false;
    }
    for (const Code& c : kCode)
        if (const char* now = OtherBytes(c)) {
            std::snprintf(gOffReason, sizeof gOffReason, "the game's code is not as expected (%s: %s)", c.name, now);
            StopWorking(gOffReason);
            return false;
        }
    Detail("all %d places of the game's code are as expected", static_cast<int>(std::size(kCode)));
    if (Is(kCalling)) {
        Log("the game ended during the first take (%s)", gFirstTake);
        Store(kFailed, "the game closed during the first take");
    } else if (Is(kGiven)) {
        Detail("the quest of the first take was not finished (%s): the test starts anew", gFirstTake);
        Store("");
    }
    return true;
}

// The C# version is here now. Nothing in the game has to be put back. A first take that waits for its answer is no crash of the game.
void Stop() {
    if (gAsked && gRequest.test) Store("");
    Missed("the version for SharpPluginLoader is here");
}

// The lines in the menu. The page itself says it when the mod is switched off.
void State(char* to, int size, bool ja) {
    Text<1000> t;
    if (gOffReason[0]) t.Add(LWY_WARN "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", gOffReason);
    else if (!On(kEnabled)) {
    } else if (Is(kFailed)) {
        const std::size_t from = std::min(std::strlen(gFirstTake), std::strlen(kFailed) + 2);
        t.Add(LWY_WARN "%s%.400s", ja ? "止まっています。初めの設定に戻すと、もう一度試します：" : "Stopped. Reset to default to try once more: ", gFirstTake + from);
    } else if (gStopped[0]) {
        t.Add(LWY_WARN "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Stopped until the game is restarted: ", gStopped);
    }
    else if (!gOuting) t.Add("%s", ja ? "次のクエストの初めに働きます。" : "Works at the start of the next quest.");
    else {
        const Outing& o = gOut;
        for (int i = 0; i < o.tookCount; ++i) {
            const Item& item = kItems[KindOf(o.took[i].item)];
            t.Add("%s%s x%d", i ? ja ? "、" : ", " : ja ? "取った品：" : "Taken: ", ja ? item.ja : item.en, o.took[i].count);
        }
        if (o.tookCount) t.Add("%s", ja ? "。" : ". ");
        const Why& why = o.rest ? o.rest : gWhy;
        if (!why) t.Add("%s", !gAsked ? "" : ja ? "ゲームの答えを待っています。" : "Waiting for the game's answer.");
        else {
            if (!o.tookCount) t.Add("%s", ja ? "取っていません：" : "Nothing taken: ");
            if (ja) t.Add("%s。", why.ja);
            else t.Add("%c%s.", why.en[0] >= 'a' && why.en[0] <= 'z' ? why.en[0] - 'a' + 'A' : why.en[0], why.en + 1);
        }
    }
    if (t.n) t.Add("\n");
    if (!Is(kPassed))
        t.Add(LWY_WARN "%s\n", ja ? "初回の試し：ひとりのクエストで、1 つだけ取ります。それが済むと、選んだ品を全部取ります。" :
                                    "First test: one single stack, in a quest you play alone. After that it takes everything you chose.");
    t.Add("%s", ja ? "ほかのハンターがいるとき：初回の試しのあとで、ふつうの取り分（同じ品は 1 つ）だけを取ります。" :
                     "With other hunters: only your usual share, one stack of each item, and only after the first test.");
    std::snprintf(to, static_cast<std::size_t>(size), "%s", t.s);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Takes the items you choose out of the supply box at the start of a quest.",
    .aboutJa = "クエストの初めに、選んだ支給品を青いボックスから自動で取ります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .changedWhileOff = true};
