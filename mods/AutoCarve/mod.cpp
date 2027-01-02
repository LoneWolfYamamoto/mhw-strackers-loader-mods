// Auto Carve (AutoCarve), the version for Stracker's Loader.
//
// Carves the bodies near the own hunter by itself: large and small monsters, cut tails and other parts, also in the time after the goal of a quest.
//
//   - A carve of the hunter is three calls of the game: set the target, begin, end. The same three calls are made here with a body as the target, at
//     most one carve in a frame. The game does the rest: it takes the next item out of the queue of the body, puts it into the pouch and shows it.
//     How many carves a body has and what they give was drawn when it became carvable. Nothing is written into the game's memory from here.
//   - The game asks almost nothing at the end of a carve. It takes the item out of the queue first and looks for room afterwards, and it gives
//     nothing while the results of a quest are shown. So everything is asked before each single carve: the body is dead and switched on, the queue
//     and the number left are equal, the quest is not over, the pouch has room for all of it. Otherwise the carve stays where it is.
//   - The first carve of each kind (large, small, cut part) is a single one without other hunters, looked at after one second and again after five.
//     When all is as expected that is remembered in the ini file, and the kind is carved normally from then on. Before such a first call the ini file
//     gets a note, and the call waits until the note is on the disk: if the game does not survive the call, nothing more is carved until "Reset to
//     default". A file that can not be written within 10 seconds holds nothing back, as in the C# version: then it is made without the note.
//     Any surprise later stops the mod until the game is restarted.
//   - What the ini file remembers of the first carves is only changed by this mod: an older file that is saved while the game runs does not count for
//     that. When the file cannot be read at the start of the game, nothing is done and it stays as it is.
//   - Every hunter has his own carves, and a carve changes only the own ones. One exception: the last carve of a small body can shorten the time of
//     the others with it. That one waits until it cannot (LeavesOthersTime).
//   - When a carve does not fit, the mod Pouch Reset Key is asked to make room, once for each body, when it is there (lwy_links.h).
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "AutoCarve"
#define TITLE_EN "Auto Carve"
#define TITLE_JA "自動剥ぎ取り"

#include "../../base/lwy_game.h"
#include "../../base/lwy_links.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

namespace {

using namespace lwy;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
enum {
    kEnabled, kState, kLarge, kSmall, kParts, kOnlyAfterGoal, kGap, kDistance, kGoalDistance, kGap2, kRoom, kLargeProven, kSmallProven, kPartProven,
    kFirstRunning, kSettingCount
};
void State(char* to, int size, bool ja);
const char* NoKind(bool ja);
const char* NoLarge(bool ja);
char gRunning[32] = "";                  // the kind whose first carve is being made right now; still there at the next start = the game closed in it

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "LargeMonsters", .value = 1, .en = "Large monsters", .ja = "大型モンスター"},
    {.section = "Settings", .key = "SmallMonsters", .value = 1, .en = "Small monsters", .ja = "小型モンスター",
     .helpEn = "With other hunters the last carve of some small bodies waits, so that they keep their time with it.",
     .helpJa = "ほかのハンターがいるときは、相手が剥ぎ取る時間を減らさないよう、最後の 1 回を待つことがあります。"},
    {.section = "Settings", .key = "TailsAndParts", .value = 1, .en = "Tails and parts", .ja = "尻尾や部位"},
    {.section = "Settings", .key = "OnlyAfterGoal", .value = 0, .en = "Only after the quest goal", .ja = "クエストの目標を達成してから",
     .helpEn = "Expeditions have no goal: bodies are carved at once there.", .helpJa = "探索と導きの地には目標がないので、すぐに剥ぎ取ります。"},
    {.section = "Settings", .key = "Gap", .kind = Kind::Heading},
    {.section = "Settings", .key = "DistanceMeters", .kind = Kind::Float, .value = 10, .low = 1, .high = 50, .step = 1, .en = "Distance", .ja = "距離",
     .formatEn = "%.0f m", .formatJa = "%.0f m", .grey = NoKind},
    {.section = "Settings", .key = "DistanceAfterGoalMeters", .kind = Kind::Float, .value = 30, .low = 1, .high = 50, .step = 1,
     .en = "After the goal", .ja = "目標達成のあとの距離",
     .helpEn = "For large monsters, because the time is short.",
     .helpJa = "大型モンスターだけです。残り時間が短いためです。",
     .formatEn = "%.0f m", .formatJa = "%.0f m", .grey = NoLarge},
    {.section = "Settings", .key = "Gap2", .kind = Kind::Heading},
    {.section = "Settings", .key = "MakeRoom", .value = 1, .en = "Make room in a full pouch", .ja = "ポーチがいっぱいなら空ける",
     .helpEn = "Sends materials to the item box. If the carved item belongs in the item pouch, the whole item pouch goes back to how it was at the "
               "start: gathered items go to the box. Needs the mod Pouch Reset Key for Stracker's Loader. Without room a carve waits; "
               "nothing is lost.",
     .helpJa = "素材をアイテムボックスへ送ります。剥ぎ取る物がアイテムポーチに入る物なら、アイテムポーチ全体を出発したときの中身に戻し、"
               "拾った物はボックスへ送ります。MOD「ポーチを戻すキー」の Stracker's Loader 版が要ります。"
               "空きがなければ剥ぎ取らずに待つので、なくなる物はありません。"},

    // written by the mod itself
    {.section = "FirstCarves", .key = "LargeProven", .flags = kIniOnly, .en = "Large monsters",
     .helpEn = "Written by the mod: the first carve of a large monster went as expected."},
    {.section = "FirstCarves", .key = "SmallProven", .flags = kIniOnly, .en = "Small monsters", .helpEn = "The same for a small monster."},
    {.section = "FirstCarves", .key = "PartProven", .flags = kIniOnly, .en = "Tails and parts", .helpEn = "The same for a cut part."},
    {.section = "FirstCarves", .key = "FirstCarveRunning", .kind = Kind::Text, .flags = kIniOnly | kReset, .en = "First carve now",
     .helpEn = "The kind whose first carve is being made right now. Still there at the next start: the game closed during it, and nothing is carved "
               "until \"Reset to default\" in the menu empties it.",
     .text = gRunning, .textSize = sizeof gRunning},
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int which) { return gSettings[which].On(); }
const char* NoKind(bool) { return On(kLarge) || On(kSmall) || On(kParts) ? nullptr : ""; }
const char* NoLarge(bool) { return On(kLarge) ? nullptr : ""; }

// ---------- small things ----------
constexpr double kSettle = 3, kAfterOwnPickup = 0.5, kFirstLook = 1, kSecondLook = 5, kSendWait = 3;           // seconds
constexpr int kMostTries = 3;

template <int N> struct Text { char s[N] = {}; };
template <int N> void Add(Text<N>& t, const char* format, ...) __attribute__((format(printf, 2, 3)));
template <int N> void Add(Text<N>& t, const char* format, ...) {
    const std::size_t n = std::strlen(t.s);
    va_list args;
    va_start(args, format);
    std::vsnprintf(t.s + n, sizeof t.s - n, format, args);
    va_end(args);
}
bool Same(const char* a, const char* b) { return a == b || (a && b && !std::strcmp(a, b)); }

// at most so many digits behind the point, without zeros at the end: 3.05, 12
Text<40> Num(double v, int digits = 3) {
    Text<40> t;
    if (std::fabs(v) < 1e15) std::snprintf(t.s, sizeof t.s, "%.*f", digits, v + std::copysign(1e-9, v));       // a half goes up, as in the C# version
    else std::snprintf(t.s, sizeof t.s, "%g", v);
    if (char* end = std::strchr(t.s, '.')) {
        end += std::strlen(end);
        while (end[-1] == '0') *--end = 0;
        if (end[-1] == '.') end[-1] = 0;
    }
    return t;
}
bool LogOn() { return gDetail.load(std::memory_order_relaxed); }

template <class T> T Get(u64 address, T otherwise = T{}) {
    T v;
    return Read(address, v) ? v : otherwise;
}
constexpr u64 kExeSize = 0x55D3000;
bool InExe(u64 p) { return p >= Exe() && p < Exe() + kExeSize; }
template <class R, class... A> R Call(u64 rva, A... a) { return reinterpret_cast<R (*)(A...)>(Exe() + rva)(a...); }

struct Point {
    float x = 0, y = 0, z = 0;
    bool Known() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && (x != 0 || y != 0 || z != 0); }
};
float Metres(const Point& a, const Point& b) {           // the game counts in centimetres
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z) / 100;
}

struct Unit {                            // the beginning of a hunter, a monster, a cut part
    u64 table;
    u8 a[4], state, b[0x153];
    Point at;
    u8 c[4];
    bool Alive() const { return (state & 0xE) != 0; }
};
static_assert(sizeof(Unit) == 0x170 && offsetof(Unit, state) == 0xC && offsetof(Unit, at) == 0x160);

// ---------- the game's code. All of it must be exactly as expected ----------
constexpr u64 kSetPick = 0x179F920, kBegin = 0x179F650, kEnd = 0x179FBB0, kCancel = 0x179F400, kFill = 0xAFE070;
constexpr u64 kCanObtain = 0x1897D00, kRoomFor = 0x1897090, kCountOf = 0x1896EC0, kPouchOf = 0x1897610, kGive = 0x18989E0;
constexpr u64 kBodyHandler = 0x1CC80F0, kPartHandler = 0x1C88B70;
constexpr u64 kRequestKind = 0x2419B0, kMessageId0F = 0x2684F0, kMessageId0E = 0x2684E0;
// tables in the exe
constexpr u64 kFillerTable = 0x30B0CC0, kBeginMessage = 0x336DAD0, kEndMessage = 0x336DAC0, kRequestTable = 0x322C010;
constexpr u64 kPartTable = 0x343F6F0, kReplaceTable = 0x347AE98, kLargeTable = 0x3255990, kReplacedA = 0x33B19F0, kReplacedB = 0x33B1A38;

// hooked: another mod may have put a jump over the first five bytes there. OneTouchGathering does so at these four places. Its hooks go straight on
// to the game's own function unless its own pickup is running. Anywhere else a jump stops this mod.
struct Bytes { const char* what; u64 rva; const char* hex; bool hooked = false; };
constexpr Bytes kCode[] = {
    {"pickup: set the target", kSetPick, "48 83 EC 28 83 B9 34 02 00 00 02 0F 84 83 00 00 00 48 8B 42 08 48 89 81 E8 00 00 00"},
    {"pickup: begin", kBegin, "40 53 48 83 EC 40 83 B9 34 02 00 00 00 48 8B D9 0F 84 89 00 00 00 48 8B 89 70 01 00 00"},
    {"pickup: end", kEnd, "40 53 48 83 EC 40 83 B9 34 02 00 00 00 48 8B D9 74 69 48 8B 89 70 01 00 00", true},
    {"pickup: cancel", kCancel, "40 53 48 83 EC 30 83 B9 34 02 00 00 02 48 8B D9 75 4B"},
    {"carve: request", kFill, "48 C7 42 10 03 00 00 00 C7 42 18 05 00 00 00 C7 42 20 01 00 00 00 C3"},
    {"carve: carves left?", 0xAFE450, "40 53 48 83 EC 20 8D 42 FE 48 8B D9 83 F8 01 76 63 83 FA 04 75 10"},
    {"carve: switched on?", 0xAFE4E0, "8B 81 18 0B 00 00 0F A3 D0 0F 92 C0 C3"},
    {"carve: give one", 0xAFE790, "48 89 5C 24 20 57 48 81 EC B0 01 00 00 C6 81 98 0B 00 00 00 48 8B D9 80 B9 00 0B 00 00 00 75 0D"},
    {"carve: begin", 0xAFE9B0, "48 89 5C 24 08 57 48 81 EC 70 01 00 00 80 B9 00 0B 00 00 00 48 8B FA"},
    {"messages of a monster", kBodyHandler,
     "48 89 74 24 18 48 89 7C 24 20 55 48 8D 6C 24 F0 48 81 EC 10 01 00 00 48 8B F2 48 8B F9", true},
    {"messages of a part", kPartHandler, "48 89 5C 24 08 57 48 83 EC 20 48 8B DA 48 8B F9", true},
    {"give an item", kGive, "44 89 44 24 18 48 89 4C 24 08 55 57 41 54 41 56 48 8D 6C 24 C1 48 81 EC E8 00 00 00 4C 8B F1", true},
    {"dead?", 0x1CB94F0, "48 8B 81 70 76 00 00 0F 57 C0 0F 2F 40 64 73 10 8B 81 80 EA 01 00"},
    {"large?", 0x139FD10, "8B C1 48 8D 15 77 5C EB 01 8B 0C 82 FF C9 83 F9 01 0F 96 C0 C3"},
    {"message 0F", kMessageId0F, "B8 0F 00 00 00 C3"},
    {"message 0E", kMessageId0E, "B8 0E 00 00 00 C3"},
    {"request of kind 2", kRequestKind, "B8 02 00 00 00 C3"},
    // the places in the game's objects
    {"prompt table: pointer", 0x13E63C1, "48 8B 0D D8 69 C2 03"},
    {"prompt table: count", 0x1A42917, "48 81 BB C0 A9 03 00 DC 05 00 00"},
    {"prompt table: id", 0x1A42EB5, "8B 4A 70 0F 1F 84 00 00 00 00 00 41 39 88 8C 00 00 00"},
    {"prompt table: kind", 0x1A434C2, "44 8B 83 88 00 00 00"},
    {"prompt table: owner", 0x1A434FF, "48 8B 43 40"},
    {"prompt table: filler", 0x1A43516, "48 8B 4B 38"},
    {"carve prompt: category 3, kind 2", 0xAFF0F3,
     "48 FF 87 10 0A 00 00 BA 03 00 00 00 48 8B 87 10 0A 00 00 4C 8B CE 44 8D 42 FF 4C 8D 34 80 49 C1 E6 05 49 03 CE"},
    {"carves of a body", 0x1CAFBE2, "48 8D 8F 70 DE 01 00 45 33 C9 45 33 C0 48 8B D7"},
    {"carves of a body: message", 0x1CC8336, "48 8D 8F 70 DE 01 00 E8 4E 64 E3 FE"},
    {"carves of a part", 0x1C88F10,
     "48 8B 91 10 76 00 00 4C 8B C1 48 85 D2 74 06 F6 42 0C 0E 75 02 33 D2 45 8B 88 20 82 00 00 48 81 C1 40 76 00 00"},
    {"carves of a part: message", 0x1C88BCF, "48 8D 8F 40 76 00 00 E8 B5 5B E7 FE"},
    {"carves: queue", 0xAFE7E4, "48 8D 8B 20 0A 00 00 E8 F0 3D 7E 00"},
    {"queue: next one", 0x12E2659,
     "48 8B 91 C8 00 00 00 48 8D 04 52 F2 0F 10 44 81 08 44 8B 4C 81 10 33 C9 48 83 FA 0F 48 8D 42 01 48 0F 45 C8 "
     "49 FF 88 D0 00 00 00 49 89 88 C8 00 00"},
    {"number of a monster", 0x1CB4FB0, "8B 81 80 22 01 00 C3"},
    {"times of a body", 0x1CAFBF7, "48 8D 8F C0 C3 01 00"},
    {"times of a body: fields", 0xB00296, "F3 0F 10 43 14 F3 0F 10 4B 2C 0F 2F C1 76 09 F3 0F 5C C1 F3 0F 11 43 10"},
    {"pickup object of the hunter", 0x173675A, "83 B8 74 7B 00 00 02 74 10 48 8D 88 40 79 00 00"},
    {"quest: pointer", 0x1B4A0C0, "48 89 1D 69 4C 4C 03"},
    {"quest: items to deliver", 0x1B74080,
     "48 0F BF C2 48 8D 0C 40 41 8B 84 CE 98 00 00 00 A9 00 00 00 0C 75 0F A8 02 74 0B 66 45 39 BC CE 9C 00 00 00"},
    {"hunters: pointer", 0x1B40083, "48 89 3D 16 EC 4C 03 4C 89 BF 40 AE 00 00"},
    {"hunters: the own one", 0x1B42037, "49 8B 40 F8 48 39 81 40 AE 00 00"},
    {"save data: pointer", 0x1B8B5C3, "4C 89 35 86 83 48 03"},
    {"save data: slot", 0x1B8DBB0, "48 63 81 A0 00 00 00 48 69 C0 00 CC 26 00 48 03 81 A8 00 00 00 C3"},
    {"stage: pointer", 0x2260659, "48 89 1D 58 3C F6 02"},
    {"items: pointer", 0x1898C65, "48 8B 0D 94 93 77 03"},
    {"items: rows", 0x462700, "48 8B C1 3B 91 B8 00 00 00 72 03 33 C0 C3 48 8B 80 C8 00 00 00 48 63 CA"},
    {"pouch: can obtain", kCanObtain, "40 56 48 83 EC 30 8B F1 81 F9 CC 00 00 00 0F 84 65 01 00 00 81 F9 F5 06"},
    {"pouch: room", kRoomFor, "89 4C 24 08 53 55 57 41 56 48 83 EC 38 8B DA E8 6C 05 00 00 48 8B 0D A5"},
    {"pouch: count", kCountOf, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 8B DA 8B F1 E8 38 07 00 00"},
    {"pouch: kind", kPouchOf, "40 53 48 83 EC 20 8B D9 85 C9 74 30 83 F9 FF 74 2B 48 8B 0D D8 A9 77 03"},
    {"replace window: list", 0x1894D20, "48 8B 87 78 02 00 00 8B CB 48 8B 34 C8 48 8B CE 48 8B 06 FF 50 20 8B 0D 48 63 79 03 39"},
    {"replace window: open", 0x1895195, "F7 83 98 22 00 00 11 00 00 80 75 19 33 D2 48 8B"},
};

// What the monsters do with a message (entry +0xA0 of their method tables). The first is the common one. All others were read: for the two
// messages of a carve (0x0F, 0x0E) they do nothing but call the common one.
constexpr u64 kKnownHandlers[] = {
    kBodyHandler, 0x1C2C6F0, 0x1C304C0, 0x4AC370, 0x1C33B80, 0xFD3840, 0x1C38E80, 0xA20770, 0xFDCCF0, 0xA25190, 0x1C40420, 0x1C422F0, 0x4C8A50,
    0xFDFD10, 0xA2EAF0, 0x1C47390, 0x1C4ABE0, 0xA314C0, 0x1C57D70, 0xFE5960, 0x1C75380, 0xA39A70, 0xFEA6D0, 0xA47720, 0xA4F2A0, 0xA54520, 0xA5AF70,
    0xFF2F20, 0xA734B0, 0x1C99920, 0x1C9C350};
// Fatalis, Alatreon, Safi'jiiva, Xeno'jiiva, Zorah Magdaros, Kulve Taroth, Behemoth, Leshen and Ancient Leshen: their bodies are special and were
// never watched
constexpr const char* kSpecialClasses[] = {"uEm013", "uEm050", "uEm104", "uEm105", "uEm106", "uEm117", "uEm121", "uEm127", "uEm127_01"};

struct Swap { i32 from, to; } gReplaced[15];             // items that the game replaces when it gives them

Text<200> gBad;                          // why the last check of the code did not pass
template <class... A> const char* Bad(const char* format, A... a) {
    std::snprintf(gBad.s, sizeof gBad.s, format, a...);
    return gBad.s;
}

// Compares everything with what is expected. Gives why this mod must not work, or null. tell: write who has hooked what.
const char* CheckCode(bool tell) {
    for (const Bytes& b : kCode) {
        u8 want[64], now[64];
        std::size_t n = 0;
        for (const char* p = b.hex; *p && n < sizeof want; ++n) {
            char* end;
            want[n] = static_cast<u8>(std::strtoul(p, &end, 16));
            p = end;
        }
        const bool read = Read(Exe() + b.rva, now, n);
        if (read && !std::memcmp(now, want, n)) continue;
        std::size_t from = 5;            // some hooks blank the rest of the instructions they have moved
        while (from < 8 && now[from] == 0x90) ++from;
        if (read && b.hooked && now[0] == 0xE9 && !std::memcmp(now + from, want + from, n - from)) {
            i32 by;
            std::memcpy(&by, now + 1, 4);
            if (tell) Log("CODE %s (exe+0x%llX): hooked by another mod (%d bytes, jump to 0x%llX); the calls go through that hook, "
                          "as the game's own do", b.what, static_cast<unsigned long long>(b.rva), static_cast<int>(from),
                          static_cast<unsigned long long>(Exe() + b.rva + 5 + static_cast<u64>(static_cast<i64>(by))));
            continue;
        }
        Text<40> hex;
        for (std::size_t i = 0; read && i < std::min<std::size_t>(n, 8); ++i) Add(hex, "%s%02X", i ? " " : "", now[i]);
        return Bad("the game's code is not as expected (%s, exe+0x%llX: %s%s)", b.what, static_cast<unsigned long long>(b.rva),
                   read ? hex.s : "not readable", read && (now[0] == 0xE9 || now[0] == 0xFF) ? ", a jump of another mod" : "");
    }
    const auto entry = [](u64 table, u64 at, u64 function) { return Get<u64>(Exe() + table + at) == Exe() + function; };
    if (!entry(kFillerTable, 0x10, kFill)) return "the object that fills in a carve is not as expected";
    if (!entry(kBeginMessage, 8, kMessageId0F) || !entry(kEndMessage, 8, kMessageId0E)) return "the messages of a pickup are not as expected";
    if (!entry(kRequestTable, 8, kRequestKind)) return "the request of a pickup is not as expected";
    if (!entry(kPartTable, 0xA0, kPartHandler)) return "the class of the cut parts is not as expected";
    if (!InExe(Get<u64>(Exe() + kReplaceTable))) return "the replace window is not as expected";
    for (int i = 0; i < 15; ++i) {
        const u64 at = Exe() + (i < 9 ? kReplacedA + static_cast<unsigned>(i) * 8 : kReplacedB + static_cast<unsigned>(i - 9) * 8);
        gReplaced[i] = Get<Swap>(at);
        const int from = i < 9 ? 530 + i : i < 11 ? 1395 + i - 9 : 1398 + i - 11, to = i < 9 ? 539 + i : 1417 + i - 9;
        if (gReplaced[i].from != from || gReplaced[i].to != to) return "the list of the replaced items is not as expected";
    }
    return nullptr;
}

// The item that the game gives instead of this one in some saves, or the item itself.
int Replaced(int item) {
    for (const Swap& s : gReplaced) if (s.from == item) return s.to;
    return item;
}

// ---------- the game's objects ----------
struct { u64 prompts, hunters, quest, area, net, save, pads, gui, items; } gGame;

void ReadPointers() {
    gGame = {Singleton(0x500CDA0), Singleton(0x500ECA0), Singleton(0x500ED30), Singleton(0x51C42B8), Singleton(0x51C46B8), Singleton(0x5013950),
             Singleton(0x51C4558), Singleton(0x51C4640), Singleton(0x5012000)};
}

// The own hunter, found as the game's own search does it (exe+0x1B42010), 0 = not there.
u64 FindHunter(Point& at) {
    static int last;                     // where it was the last time
    at = {};
    u64 key;
    if (!gGame.hunters || !Read(gGame.hunters + 0xAE40, key)) return 0;
    for (int k = 0; k < 24; ++k) {
        const int i = (last + k) % 24;
        struct { u64 key; i32 used[2]; u64 unit; } place;
        if (!Read(gGame.hunters + 0x48 + static_cast<unsigned>(i) * 0x740ull, place) || (place.used[0] < 0 && place.used[1] < 0) || place.key != key)
            continue;
        last = i;
        Unit u;
        if (!Read(place.unit, u) || !u.Alive()) return 0;
        at = u.at;
        return place.unit;
    }
    return 0;
}

// Another hunter in the stage, or more than one member in the quest session. When that cannot be read: yes.
bool OtherHunters(u64 own) {
    if (!gGame.hunters) return true;
    for (unsigned i = 0; i < 24; ++i) {
        u64 p;
        if (!Read(gGame.hunters + 0x58 + i * 0x740ull, p)) return true;
        if (p && p != own && (Get<u8>(p + 0xC) & 0xE)) return true;
    }
    const u64 session = gGame.net ? Ptr(gGame.net + 0x258) : 0, data = session ? Ptr(session + 0x10) : 0;
    if (!data) return false;
    u8 on;
    if (!Read(data + 0xBFF0, on)) return true;
    if (!(on & 1)) return false;
    int members = 0;
    for (unsigned i = 0; i < 16; ++i) {
        u8 there;
        if (!Read(data + 0x66D0 + i * 0x130ull, there)) return true;
        members += there != 0;
    }
    return members > 1;
}

// The number of the stage (-1 = not readable) and why nothing may be done there now (null = it may).
int ReadStage(const char*& wait) {
    constexpr u64 kBlock = 0xD2E0;
    u8 b[0x60];
    wait = "the stage cannot be read";
    if (!gGame.area || !Read(gGame.area + kBlock, b)) return -1;
    i32 stage, before, count;
    std::memcpy(&stage, b + 0xD328 - kBlock, 4);
    std::memcpy(&before, b + 0xD334 - kBlock, 4);
    u64 jump;
    if (!Read(gGame.area + 0x8040, jump) || !Read(gGame.area + 0x803C, count)) return stage;
    wait = "the stage is changing";
    if (b[0xD330 - kBlock] || b[0xD2E8 - kBlock] || b[0xD314 - kBlock] || jump || before != stage) return stage;
    wait = "in town";
    if (stage <= 0 || b[0xD2EA - kBlock]) return stage;
    wait = "the stage is loading";
    if (count < 1 || count > 8) return stage;
    for (unsigned i = 0; i < static_cast<unsigned>(count); ++i) {
        u64 part;
        u8 done;
        if (!Read(gGame.area + 0x8048 + i * 8, part) || !Read(part + 0x38, done) || !done) return stage;
    }
    wait = nullptr;
    return stage;
}
bool IsField(int stage) { return stage >= 101 && stage <= 109; }        // the open regions, the Guiding Lands (109) among them

struct QuestNow {
    i32 phase = 0;                       // 1 none or accepted, 2 running, 4 the count-down after the end, more: the results
    i32 a[4] = {}, id = 0;               // -1 = none
    i32 b = 0, state = 0;                // 0 none, 1 accepted, 2 running, 3 the goal is reached, 4 done, 5 failed, 6 abandoned, 7 returned
};
static_assert(sizeof(QuestNow) == 0x20 && offsetof(QuestNow, id) == 0x14 && offsetof(QuestNow, state) == 0x1C);
bool ReadQuest(QuestNow& q) {
    q = {};
    return gGame.quest && Read(gGame.quest + 0x38, q);
}

// Why nothing may be carved now, or null. The game takes a carve away and gives nothing for it while the state is 4 to 7, so the state is read
// again right before every carve. Expeditions and the Guiding Lands are not quests: number -1, state 0, in an open region.
const char* QuestWait(bool known, const QuestNow& q, int stage) {
    if (!known) return "the quest cannot be read";
    if (q.id == -1 && q.state == 0) return IsField(stage) ? nullptr : "no quest";
    if (q.id == 50910) return "this quest is left to you";               // the game's own carve opens extra windows there
    if (q.state > 3 || q.phase > 4) return "the quest is over";
    return q.id > 0 && (q.state == 2 || q.state == 3) && q.phase >= 2 && q.phase <= 4 ? nullptr : "the quest has not begun";
}

// The quest asks for this item, so a part of it does not go into the pouch.
bool QuestTakes(int item) {
    for (unsigned i = 0; gGame.quest && i < 4; ++i) {
        u32 flags;
        if (!Read(gGame.quest + 0x98 + i * 24, flags) || (flags & 0xC000000) || !(flags & 2)) continue;
        if (Get<std::uint16_t>(gGame.quest + 0x9C + i * 24) == item) return true;
    }
    return false;
}

// ---------- the hunter ----------
constexpr u64 kPickup = 0x7940, kStates = 0x7B70, kPickState = 0x7B74;   // five states: 0 nothing, 1 a prompt is shown, 2 it runs

bool PickupRuns(u64 hunter, bool whenUnreadable) {
    i32 s[5];
    if (!Read(hunter + kStates, s)) return whenUnreadable;
    return std::find(std::begin(s), std::end(s), 2) != std::end(s);
}

// Why the hunter cannot pick anything up now, or null: the game's own conditions.
const char* HunterWait(u64 hunter) {
    float block;
    u32 a, b, bits;
    if (!hunter || !(Get<u8>(hunter + 0xC) & 0xE)) return "no hunter";
    if (!gGame.hunters || !Read(gGame.hunters + 0xB008, block) || !(block <= 0)) return "the game allows no pickup now";
    if (!gGame.pads || !Read(gGame.pads + 0xE68, a) || !Read(gGame.pads + 0xE88, b) || ((a | b) & 2)) return "a menu is open";
    if (!Read(hunter + 0x8954, bits) || (bits & 0x7000)) return "the game allows no pickup now";
    if (!Ptr(hunter + 0x14F8)) return "the hunter is not ready";
    const u64 health = Ptr(hunter + 0x7630);
    if (!health || !(Get<float>(health + 0x64) > 0)) return "the hunter is down";
    return Get<u64>(hunter + kPickup + 8) == hunter ? nullptr : "the hunter is not ready";
}

// The game's "replace an item" window: why nothing may change in the pouch now, or null = it is closed.
const char* ReplaceWindow() {
    u32 n;
    if (!gGame.gui || !Read(gGame.gui + 0x268, n) || n > 4096) return "the replace window cannot be seen";
    const u64 list = Ptr(gGame.gui + 0x278);
    if (n && !list) return "the replace window cannot be seen";
    for (u32 i = 0; i < n; ++i) {
        const u64 window = Ptr(list + 8ull * i);
        if (window && Get<u64>(window) == Exe() + kReplaceTable)
            return Get<u32>(window + 0x2298, ~0u) & 0x80000011 ? "the replace window is open" : nullptr;
    }
    return nullptr;
}

// The panel that shows what was picked up: its request flags, only for the log. Bit 1 = begun, no result yet.
u32 PanelFlags() {
    const u64 panel = gGame.gui ? Ptr(gGame.gui + 0x13E08) : 0;
    return panel ? Get<u32>(panel + 0x2D8C) : 0;
}

// ---------- classes ----------
struct ClassKind { u64 table, handler; char name[32]; bool enemy, part, special, known; };

// The class of an object by its method table. The table's entry 4 is only "lea rax,[class]; ret": read, not called.
const ClassKind& ClassOf(u64 table) {
    static ClassKind known[1024];        // by the address of the table, at most 600 of them are used
    static int count;
    if (count >= 600) {
        std::memset(known, 0, sizeof known);
        count = 0;
    }
    std::size_t i = static_cast<std::size_t>((table * 0x9E3779B97F4A7C15) >> 54);
    while (known[i].table && known[i].table != table) i = (i + 1) % std::size(known);
    ClassKind& c = known[i];
    if (c.table) return c;
    ++count;
    c = {.table = table, .handler = Get<u64>(table + 0xA0) - Exe(), .name = "?", .enemy = false, .part = false, .special = false, .known = false};
    const u64 getter = Get<u64>(table + 0x20);
    u8 code[8];
    if (InExe(getter) && Read(getter, code) && code[0] == 0x48 && code[1] == 0x8D && code[2] == 0x05 && code[7] == 0xC3) {
        i32 by;
        std::memcpy(&by, code + 3, 4);
        u64 d = getter + 7 + static_cast<u64>(static_cast<i64>(by));
        for (int depth = 0; InExe(d) && depth < 16; ++depth, d = Ptr(d + 0x20)) {
            char name[64];
            if (!ReadText(Get<u64>(d + 8), name, sizeof name)) std::strcpy(name, "?");       // not Ptr: a name can stand anywhere
            if (!depth) std::snprintf(c.name, sizeof c.name, "%s", name);
            c.enemy |= !std::strcmp(name, "uEnemy");
            c.part |= !std::strcmp(name, "uEmDetachParts");
        }
    }
    for (const char* s : kSpecialClasses) c.special |= !std::strcmp(c.name, s);
    c.known = c.part ? table == Exe() + kPartTable && c.handler == kPartHandler
                     : c.enemy && std::find(std::begin(kKnownHandlers), std::end(kKnownHandlers), c.handler) != std::end(kKnownHandlers);
    if (c.enemy || c.part)
        Detail("CLASS %s: messages go to exe+0x%llX%s%s", c.name, static_cast<unsigned long long>(c.handler),
               c.handler == kBodyHandler || c.handler == kPartHandler ? "" : c.known ? ", which passes a carve on" : ", NOT KNOWN: left to you",
               c.special ? ", a special monster: left to you" : "");
    return c;
}

bool IsLarge(int monster) {              // by the game's own table: 1 and 2 are large
    if (monster < 0 || monster >= 200) return false;
    const i32 size = Get<i32>(Exe() + kLargeTable + static_cast<unsigned>(monster) * 4);
    return size == 1 || size == 2;
}

// ---------- the pouch: questions of the game that only read ----------
enum class Room { Yes, Unknown, Full, NoSlot };          // Full: this item does not fit; NoSlot: no slot for a new one

int Slot() {
    i32 slot;
    return gGame.save && Read(gGame.save + 0xA0, slot) && slot >= 0 && slot <= 2 ? slot : -1;
}
bool PouchReady() {
    return Slot() >= 0 && Ptr(gGame.save + 0xA8) && gGame.items && Singleton(0x5012008) && Singleton(0x5012060);
}
bool ItemExists(int item) {              // the game's functions do not check the number
    u32 n;
    return gGame.items && item > 0 && Read(gGame.items + 0xB8, n) && static_cast<u32>(item) < n;
}
int CountOf(int item) { return Call<int>(kCountOf, item, 0); }
int PouchOf(int item) { return Call<int>(kPouchOf, item); }              // 0 items, 1 ammo, 2 materials, 3 fixed, 4 tools, 6 decorations

int FreeItemSlots() {                    // -1 = cannot be read
    struct { u64 table; i32 item, count; } pouch[24];
    const int slot = Slot();
    if (slot < 0 || !Read(Ptr(gGame.save + 0xA8) + static_cast<unsigned>(slot) * 0x26CC00ull + 0x38080, pouch)) return -1;
    int free = 0;
    for (const auto& p : pouch) free += p.item == 0;
    return free;
}

// 1 material, 2 account item (the give function 0x18989E0 notes it and puts nothing into the pouch), -1 = cannot be read.
int TypeOf(int item) {
    const u64 rows = ItemExists(item) ? Ptr(gGame.items + 0xC8) : 0, row = rows ? Ptr(rows + 8 * static_cast<u64>(item)) : 0;
    return row ? Get<i32>(row + 0xC) : -1;
}

// Whether this many of the item fit into the pouch, all of them.
Room AskPouch(int item, int need, const char*& why) {
    static Text<60> notThere;
    why = "the pouch is not ready";
    if (!PouchReady()) return Room::Unknown;
    if (!ItemExists(item)) {
        std::snprintf(notThere.s, sizeof notThere.s, "item %d is not in the game's list", item);
        why = notThere.s;
        return Room::Unknown;
    }
    why = "the pouch is full";
    if (!Call<bool>(kCanObtain, item)) return Room::Full;
    const int have = CountOf(item), room = Call<int>(kRoomFor, item, 0), type = TypeOf(item);
    if (have > 0 && room < need) return Room::Full;
    if (have == 0 && type != 2 && type != 5) {
        const int pouch = PouchOf(item);
        if (pouch >= 0 && pouch <= 3) {
            if (room == 0) return Room::NoSlot;
            if (room < need) return Room::Full;
        }
        const int free = pouch == 0 ? FreeItemSlots() : -1;
        if (free == 0 || free == 1) return Room::NoSlot;                 // auto-crafting can make a second new item out of one
    }
    why = nullptr;
    return Room::Yes;
}

// ---------- the bodies and cut parts of the stage. This part only reads ----------
enum BodyKind { Large, Small, Part };
constexpr const char* kKindNames[] = {"Large", "Small", "Part"};

// The carves of a body (cEmPopHolder), from +0xA28 on. The items are drawn when the body becomes carvable, all of them at once.
constexpr u64 kHolderFrom = 0xA28, kPrompt = 0xC0;       // the prompt in the holder: owner +8, position +0x50, id +0x70, on +0x78, code +0x80
struct Holder {
    i32 lots[48];                        // 16 lots of item, count, animation
    i64 first, queued;
    i32 total, left;
    u8 endless, a[0x17];
    i32 bits;                            // bit 0: it can be carved. Other bits come on for living monsters too
    u8 b[0xC];
    u64 monster;
    u8 c[0x10];
    u64 part;
    u8 d[0x50], running, e[0x3F];
    bool QueueGood() const { return first >= 0 && first <= 15 && queued >= 1 && queued <= 16; }
    int Item() const { return lots[first * 3]; }
    int Count() const { return lots[first * 3 + 1]; }
};
static_assert(sizeof(Holder) == 0x1B0 && offsetof(Holder, first) == 0xAE8 - kHolderFrom && offsetof(Holder, left) == 0xAFC - kHolderFrom &&
              offsetof(Holder, bits) == 0xB18 - kHolderFrom && offsetof(Holder, monster) == 0xB28 - kHolderFrom &&
              offsetof(Holder, part) == 0xB40 - kHolderFrom && offsetof(Holder, running) == 0xB98 - kHolderFrom);

struct Body {
    int no = 0, index = 0, firstIndex = 0, monster = 0, missed = 0, tries = 0, lines = 0, taken = 0;       // index: of its entry in the table, now
    u32 id = 0;
    u64 owner = 0, table = 0, parent = 0, filler = 0;    // filler: lies in the entry itself, so it moves with it
    u32 unfit = 0;                       // what the last ENTRY line said, one bit for each of kUnfit
    int unfitLines = 0;
    BodyKind kind = Large;
    char name[32] = "";
    bool special = false, known = false, seen = false, asked = false, leftBehind = false;      // leftBehind: written and counted
    Holder h = {};
    Point at;
    float health = 1, elapsed = 0, limit = 0, second = 0, distance = 0;
    bool timesKnown = false;
    double deadAt = -1, readyAt = -1, notBefore = 0;
    bool hasWhy = false, whyIsWritten = false;
    Text<120> why, whyWritten;           // why it is not carved now

    u64 HolderPlace() const { return owner + (kind == Part ? 0x7640 : 0x1DE70); }
    bool Carvable() const { return (h.bits & 1) != 0; }
    bool Hot() const { return Carvable() || (kind != Part && health <= 0); }
    bool HasCarves() const { return Carvable() && h.left > 0; }
    const char* Why(const char* otherwise) const { return hasWhy ? why.s : otherwise; }
    void SetWhy(const char* text) {
        hasWhy = text != nullptr;
        if (text && text != why.s) std::snprintf(why.s, sizeof why.s, "%s", text);
    }
};
constexpr int kMostBodies = 256;
Body gBodies[kMostBodies];               // in the order in which they were found
int gBodyCount;
int gNumbers, gCursor, gCold;
int gLeftBehind;                         // bodies that still had carves when they went away
const char* gWait = "starting";          // why nothing at all is carved now, null = bodies are looked at

Text<90> Tag(const Body& b) {
    Text<90> t;
    std::snprintf(t.s, sizeof t.s, "#%d %s (%s%d, %s)", b.no, b.name, b.kind == Part ? "part of " : "", b.monster,
                  b.kind == Large ? "large" : b.kind == Small ? "small" : "cut part");
    return t;
}
Text<100> Carves(const Holder& h) {
    Text<100> t;
    std::snprintf(t.s, sizeof t.s, "left %d of %d%s, queued %lld, bits 0x%X", h.left, h.total, h.endless ? " ENDLESS" : "",
                  static_cast<long long>(h.queued), static_cast<unsigned>(h.bits));
    return t;
}
Text<120> Times(const Body& b) {
    Text<120> t;
    if (b.timesKnown) std::snprintf(t.s, sizeof t.s, ", time %s of %s s, for the others %s s", Num(b.elapsed).s, Num(b.limit).s, Num(b.second).s);
    return t;
}
constexpr float kNowhere = 3.4028235e38f;                // a distance that is not known
Text<40> Distance(const Body& b) { return b.distance == kNowhere ? Text<40>{"?"} : Num(b.distance); }
Text<300> Queue(const Holder& h) {
    Text<300> t;
    if (!h.QueueGood()) {
        std::snprintf(t.s, sizeof t.s, "queue not usable (first %lld, queued %lld)", static_cast<long long>(h.first),
                      static_cast<long long>(h.queued));
        return t;
    }
    Add(t, "items");
    for (i64 k = 0; k < h.queued; ++k) {
        const i64 i = ((h.first + k) & 15) * 3;
        Add(t, " %dx%d", h.lots[i], h.lots[i + 1]);
    }
    return t;
}

// The numbers of the prompts of other things, so that their classes are not read again.
constexpr std::size_t kPlaces = 8192;
struct {
    u64 place[kPlaces];                  // number + 1, 0 = free
    int count;
    static std::size_t From(u32 id) { return (id * 0x9E3779B1u) >> 19; }
    bool Has(u32 id) const {
        for (std::size_t i = From(id); place[i]; i = (i + 1) % kPlaces) if (place[i] == id + 1ull) return true;
        return false;
    }
    void Add(u32 id) {
        if (count >= 5000 || Has(id)) return;
        std::size_t i = From(id);
        while (place[i]) i = (i + 1) % kPlaces;
        place[i] = id + 1ull;
        ++count;
    }
    void Clear() {
        if (count) std::memset(place, 0, sizeof place);
        count = 0;
    }
} gOthers;

// A body that could be carved cannot be carved any more: one line and one count for each body, if it had carves left.
void Leave(Body& b, const char* how) {
    if (b.leftBehind || b.h.left <= 0) return;
    b.leftBehind = true;
    ++gLeftBehind;
    Detail("LEFT BEHIND %s: %d carves, because %s%s%s (%s)", Tag(b).s, b.h.left, b.Why("it was not looked at"),
           gWait ? "; nothing was carved then: " : "", gWait ? gWait : "", how);
}

void Remove(int i, const char* why) {
    if (gBodies[i].Carvable()) Leave(gBodies[i], why);
    std::move(gBodies + i + 1, gBodies + gBodyCount, gBodies + i);
    --gBodyCount;
}

void ClearBodies(const char* why) {
    while (gBodyCount) Remove(gBodyCount - 1, why);
    gOthers.Clear();
    gCursor = gNumbers = 0;
}

// Reads all values anew. False: one of them cannot be read, or the object is not the same any more.
bool Look(Body& b, double now, const Point& hunter) {
    Unit u;
    Holder h;
    if (!Read(b.owner, u) || !u.Alive() || u.table != b.table || !Read(b.HolderPlace() + kHolderFrom, h)) return false;
    const bool wasOn = b.Carvable();
    b.h = h;
    Point prompt;
    b.at = Read(b.HolderPlace() + kPrompt + 0x50, prompt) && prompt.Known() ? prompt : u.at;
    b.distance = b.at.Known() && hunter.Known() ? Metres(b.at, hunter) : kNowhere;
    if (b.kind != Part) {
        const u64 health = Ptr(b.owner + 0x7670);
        float value;
        if (!health || !Read(health + 0x64, value) || !std::isfinite(value)) {
            b.health = 1;
            return false;
        }
        b.health = value;
        if (value > 0) b.deadAt = -1;
        else if (b.deadAt < 0) b.deadAt = now;
        b.timesKnown = Read(b.owner + 0x1C3D0, b.elapsed) && Read(b.owner + 0x1C3D4, b.limit) && Read(b.owner + 0x1C3EC, b.second) &&
                       std::isfinite(b.elapsed) && std::isfinite(b.limit) && std::isfinite(b.second);
    }
    if (b.Carvable() && !wasOn) {
        b.readyAt = now;
        if (LogOn()) {
            Text<60> dead;
            if (b.deadAt >= 0) Add(dead, "%s s after its death, ", Num(now - b.deadAt).s);
            Detail("%s %s can be carved: %s%s m away at (%s,%s,%s), %s, %s%s", b.kind == Part ? "PART" : "BODY", Tag(b).s, dead.s, Distance(b).s,
                   Num(b.at.x, 0).s, Num(b.at.y, 0).s, Num(b.at.z, 0).s, Carves(b.h).s, Queue(b.h).s, Times(b).s);
        }
    } else if (!b.Carvable() && b.readyAt >= 0 && !b.leftBehind) {
        // the game takes the switch away when the time of a body is over; the object goes later
        Text<160> how{"it can not be carved any more"};
        Add(how, "%s", Times(b).s);
        Leave(b, how.s);
    }
    return true;
}

struct Entry {                           // of the game's table of button prompts
    u8 a[0x38];
    u64 filler, owner;
    u8 b[0x38];
    i32 category, c, kind;
    u32 id;
    u8 d[0x10];
};
static_assert(sizeof(Entry) == 0xA0 && offsetof(Entry, filler) == 0x38 && offsetof(Entry, category) == 0x80 && offsetof(Entry, id) == 0x8C);
constexpr u64 kEntries = 0x40, kEntryCount = 0x3A9C0;
constexpr int kMostEntries = 1500, kPerFrame = 256, kColdPerFrame = 8;

void AddBody(const Entry& e, int index, double now, const Point& hunter) {
    Unit u;
    if (!Read(e.owner, u) || !u.Alive() || !InExe(u.table)) return;      // looked at again in the next pass
    const ClassKind c = ClassOf(u.table);
    if (!c.enemy && !c.part) return gOthers.Add(e.id);
    if (gBodyCount == kMostBodies) {
        static bool told;
        if (!told) Detail("more than %d bodies and monsters: the others are looked at when there is room", kMostBodies);
        told = true;
        return;
    }
    Body b;
    b.no = ++gNumbers;
    b.id = e.id;
    b.index = b.firstIndex = index;
    b.owner = e.owner;
    b.table = u.table;
    b.filler = e.filler;
    b.seen = true;
    b.special = c.special;
    b.known = c.known;
    std::snprintf(b.name, sizeof b.name, "%s", c.name);
    u64 monster = e.owner;
    if (c.part) {
        b.kind = Part;
        monster = b.parent = Ptr(e.owner + 0x7610);
        Unit p;
        if (!monster || !Read(monster, p) || !p.Alive() || !InExe(p.table)) return;
        const ClassKind parent = ClassOf(p.table);
        if (!parent.enemy) return;
        std::snprintf(b.name, sizeof b.name, "%s", parent.name);
        b.special = parent.special;
    }
    b.monster = Get<i32>(monster + 0x12280);
    if (!c.part) b.kind = IsLarge(b.monster) ? Large : Small;
    Look(b, now, hunter);
    gBodies[gBodyCount++] = b;
}

// The table, a slice in every frame: all of it within 6 frames.
void Scan(double now, const Point& hunter) {
    static Entry slice[kPerFrame];
    u64 n;
    if (!gGame.prompts || !Read(gGame.prompts + kEntryCount, n) || n > kMostEntries) return;
    const int count = static_cast<int>(n);
    if (gCursor >= count) {
        gCursor = 0;
        for (int i = gBodyCount - 1; i >= 0; --i) {
            Body& b = gBodies[i];
            if (b.seen) {
                b.seen = false;
                b.missed = 0;
            } else if (++b.missed >= 3) Remove(i, "it is gone");
        }
        if (!count) return;
    }
    const int from = std::min(gCursor, kMostEntries - kPerFrame), to = std::min(from + kPerFrame, count);
    if (!Read(gGame.prompts + kEntries + static_cast<unsigned>(from) * sizeof(Entry), slice)) {
        gCursor = 0;
        return;
    }
    for (int i = gCursor; i < to; ++i) {
        const Entry& e = slice[i - from];
        if (e.category != 3 || e.kind != 2) continue;
        int k = 0;
        while (k < gBodyCount && gBodies[k].id != e.id) ++k;
        if (k < gBodyCount) {
            if (gBodies[k].owner == e.owner) {
                gBodies[k].seen = true;
                gBodies[k].index = i;
                gBodies[k].filler = e.filler;
                continue;
            }
            Remove(k, "its number belongs to something else now");
        }
        if (Plausible(e.owner) && !gOthers.Has(e.id)) AddBody(e, i, now, hunter);
    }
    gCursor = to;
}

void LookAtAll(double now, const Point& hunter) {
    for (int i = 0; i < gBodyCount; ++i) if (gBodies[i].Hot()) Look(gBodies[i], now, hunter);
    for (int k = 0; k < std::min(kColdPerFrame, gBodyCount); ++k) {
        if (++gCold >= gBodyCount) gCold = 0;
        if (!gBodies[gCold].Hot()) Look(gBodies[gCold], now, hunter);
    }
}

// The index of the entry with the number of this body, -1 = there is none. The game puts a new entry at the end, and when one goes away it moves all
// later ones up by one. So an entry only ever gets a smaller index: it is looked for from the last known one towards the beginning.
int FindEntry(const Body& b, int count, Entry& to) {
    static Entry part[32];
    constexpr int kPart = std::size(part);
    for (int end = std::min(b.index + 1, count), from; end > 0; end = from) {
        from = std::max(end - kPart, 0);
        if (!Read(gGame.prompts + kEntries + static_cast<unsigned>(from) * sizeof(Entry), part)) return -1;
        for (int i = end - 1; i >= from; --i) {
            if (part[i - from].id != b.id) continue;
            to = part[i - from];
            return i;
        }
    }
    return -1;
}

constexpr const char* kUnfit[] = {"not found", "category", "kind", "owner", "filler table", "filler+8", "prompt owner", "prompt id", "code"};
enum Unfit { NotFound, Category, EntryKind, Owner, FillerTable, FillerBody, PromptOwner, PromptId, Code };

// The table still has the entry of this body, its filler is the one for the carves of this body, and the prompt inside of the body is the one of that
// entry. The index and the filler are the ones of this moment afterwards. The log says what does not fit, once for each set of things.
bool EntryIsThere(Body& b) {
    u64 n = 0, filler[2] = {};           // the filler: its table, the place of the carves
    Entry e = {};
    const bool readable = gGame.prompts && Read(gGame.prompts + kEntryCount, n) && n <= kMostEntries;
    const int i = readable ? FindEntry(b, static_cast<int>(n), e) : -1;
    const u64 holder = b.HolderPlace(), p = holder + kPrompt, promptOwner = Get<u64>(p + 8);
    const u32 promptId = Get<u32>(p + 0x70);
    const i32 code = Get<i32>(p + 0x80, -1);
    u32 unfit = 0;
    const auto must = [&](Unfit what, bool fits) { unfit |= fits ? 0 : 1u << what; };
    must(NotFound, i >= 0);
    if (i >= 0) {
        const bool known = Plausible(e.filler) && Read(e.filler, filler);
        must(Category, e.category == 3);
        must(EntryKind, e.kind == 2);
        must(Owner, e.owner == b.owner);
        must(FillerTable, known && filler[0] == Exe() + kFillerTable);
        must(FillerBody, known && filler[1] == holder);
    }
    must(PromptOwner, promptOwner == b.owner);
    must(PromptId, promptId == b.id);
    must(Code, code == 0);
    if (!unfit) {
        b.index = i;
        b.filler = e.filler;
        b.unfit = 0;
        return true;
    }
    if (!LogOn() || unfit == b.unfit || b.unfitLines >= 5) return false;
    b.unfit = unfit;
    ++b.unfitLines;
    const auto x = [](u64 v) { return static_cast<unsigned long long>(v); };
    Text<160> what;
    for (std::size_t k = 0; k < std::size(kUnfit); ++k) if (unfit >> k & 1) Add(what, "%s%s", what.s[0] ? ", " : "", kUnfit[k]);
    Text<500> entry;
    if (i < 0) Add(entry, "id %u not found (remembered %d)", b.id, b.index);
    else {
        const bool own = InExe(filler[0]);
        Add(entry, "found at %d (remembered %d) | entry: category %d, kind %d, id %u (body %u), owner 0x%llX (body 0x%llX)", i, b.index, e.category,
            e.kind, e.id, b.id, x(e.owner), x(b.owner));
        Add(entry, ", filler 0x%llX (remembered 0x%llX) -> %s0x%llX, filler+8 0x%llX (holder 0x%llX)", x(e.filler), x(b.filler), own ? "exe+" : "",
            x(own ? filler[0] - Exe() : filler[0]), x(filler[1]), x(holder));
    }
    Detail("ENTRY %s: failed: %s | table %llu entries, %s | prompt in the body: +8 0x%llX, id %u, on %d, code %d", Tag(b).s, what.s, x(n), entry.s,
           x(promptOwner), promptId, Get<u8>(p + 0x78), code);
    return false;
}

// Why this body must not be carved, from its own values (null = it can be). The game itself checks almost nothing when a carve ends: not the death,
// not the switch, not the queue. A carve at the wrong time would use one up for nothing, so all of it is asked here.
const char* BodyWhyNot(Body& b) {
    static Text<120> text;
    const Holder& h = b.h;
    if (!b.Carvable()) return "it can not be carved yet";
    if (h.left == 0) return "empty";
    if (b.kind != Part && !(b.health <= 0)) return "it is alive";
    if (!b.known) return "a monster of an unknown kind";
    if (b.special) return "special monsters are left to you";
    if (h.endless) return "it has endless carves";
    if (h.left < 1 || h.left > 16 || !h.QueueGood() || h.queued != h.left) {
        std::snprintf(text.s, sizeof text.s, "its carves do not fit together (left %d, queued %lld, first %lld)", h.left,
                      static_cast<long long>(h.queued), static_cast<long long>(h.first));
        return text.s;
    }
    if (h.Item() <= 0 || h.Count() < 1 || h.Count() > 99) {
        std::snprintf(text.s, sizeof text.s, "its next item is not usable (%d x%d)", h.Item(), h.Count());
        return text.s;
    }
    if (h.running) return "a carve of it is running";
    const u64 monster = b.kind == Part ? b.parent : b.owner;
    if (h.monster != monster || h.part != (b.kind == Part ? b.owner : 0)) return "its owner is not the expected one";
    Unit m;                              // the game's code reads both of these of the monster without asking
    if (!Read(monster, m) || !m.Alive() || !Ptr(monster + 0x12278)) return "its monster is gone";
    if (b.kind == Part && Get<u64>(b.owner + 0x7610) != b.parent) return "its monster is another one now";
    return EntryIsThere(b) ? nullptr : "its prompt is not in the table";
}

// With other hunters: the last carve of a small body waits. When the own carves of a small body are used up, the PC that runs the monster tells the
// others, and their time with the body is cut to "second" (exe+0xB00280). Once no more than that is left, nothing is cut.
bool LeavesOthersTime(const Body& b) {
    return b.kind != Small || b.h.left > 1 || (b.timesKnown && (b.limit <= b.second || b.elapsed >= b.limit - b.second));
}

// ---------- one carve: the same three calls that the hunter's own carve makes ----------
struct Request {                         // the game's own request for a carve: button 3, category 5, count 1, the rest 0
    u64 table, target;
    i32 button, icon, category, item, count, cannot;
} gRequest;
static_assert(sizeof(Request) == 0x28);

enum class Took { Yes, NotStarted, Broken };             // Yes: the three calls were made. NotStarted: nothing was taken and nothing is left running.
                                                         // Broken: the pickup is not in the state it should be in

// lastLook: called right before the end, when the body has taken the begin and nothing is taken yet.
template <class F> Took TakeOne(u64 hunter, const Body& b, F lastLook, Text<120>& why) {
    const u64 pick = hunter + kPickup, body = b.owner;
    const auto state = [&](int otherwise) { return Get<i32>(hunter + kPickState, otherwise); };
    const auto is = [&](const char* text) { std::snprintf(why.s, sizeof why.s, "%s", text); };
    is("a pickup is already running");
    if (state(2) == 2) return Took::NotStarted;
    gRequest = {};                       // the filler does not write all of the fields
    gRequest.table = Exe() + kRequestTable;
    gRequest.target = body;
    Call<void>(kFill, b.filler, &gRequest);
    is("the request is not the one of a carve");
    const Request& r = gRequest;
    if (r.target != body || r.button != 3 || r.icon || r.category != 5 || r.item || r.count != 1 || r.cannot) return Took::NotStarted;
    Call<void>(kSetPick, pick, &gRequest);
    is("the target was not set");
    if (state(-1) != 1 || Get<u64>(pick + 0xE8) != body || Get<u64>(pick + 0x170) != body) return Took::NotStarted;
    Call<void>(kBegin, pick);
    is("the pickup did not begin");
    if (state(-1) != 2) return Took::NotStarted;
    if (const char* no = Get<u8>(b.HolderPlace() + 0xB98) == 1 ? lastLook() : "the body did not take the begin") {
        is(no);
        Call<void>(kCancel, pick);
        return state(-1) == 2 ? Took::Broken : Took::NotStarted;
    }
    Call<void>(kEnd, pick);
    if (state(-1) == 0) return Took::Yes;
    std::snprintf(why.s, sizeof why.s, "the pickup did not end (state %d)", state(-1));
    Call<void>(kCancel, pick);
    return Took::Broken;
}

// ---------- what goes on now ----------
u64 gHunter;
Point gHunterAt;
int gPlace = -1;                         // the stage
QuestNow gQuest;
bool gQuestKnown, gCodeLooked;
double gSettleFrom, gGoalAt = -1, gBusyAt = -1000, gLastCarve = -1000, gAskedAt = -1000;
const char* gWaitWritten;                // what the log says about gWait
Text<120> gShown{"starting"};            // for the menu; "" = nothing holds it back
Text<200> gStopWhy, gOffReason;          // why nothing is carved any more until the game is restarted: stopped later, or not usable from the start
int gCarved[3], gNotStarted;
struct { int item, other, have; double at; bool on; } gCounted;          // for the line half a second after a carve

struct {                                 // the first carve of a kind: looked at after 1 and after 5 seconds
    bool on = false, looked = false, byHand = false;                     // byHand: the hunter has picked something up himself since
    BodyKind kind = Large;
    u64 owner = 0, table = 0, holder = 0, hunter = 0;
    double at = 0;
    int stage = 0, left = 0;
} gFirst;

void Stop(const char* why) {
    if (gStopWhy.s[0]) return;
    std::snprintf(gStopWhy.s, sizeof gStopWhy.s, "%s", why);
    Log("STOPPED: %s. Nothing more is carved until the game is restarted; the log goes on", why);
}

bool KindOn(BodyKind k) { return On(k == Large ? kLarge : k == Small ? kSmall : kParts); }
int ProvenAt(BodyKind k) { return k == Large ? kLargeProven : k == Small ? kSmallProven : kPartProven; }
bool Proven(BodyKind k) { return On(ProvenAt(k)); }
bool AfterGoal() { return gQuestKnown && gQuest.id != -1 && gQuest.state == 3; }
float RangeOf(BodyKind k) {
    const float normal = gSettings[kDistance].F();
    return k == Large && AfterGoal() ? std::max(normal, gSettings[kGoalDistance].F()) : normal;
}

// ---------- the ini file, read by this mod itself ----------
// The base reads it before the first frame. When another program holds it then, the base goes on with the first values and reads it later, and what
// this mod remembers in it would look as if it had never been there. It is read here in every form that the base reads.
alignas(2) char gRaw[64 * 1024];
char gIni[sizeof gRaw / 2 * 3 + 1];      // the same as UTF-8
enum class File { Read, None, Held };    // None: there is no file. Held: there is one, but it cannot be read now

bool IniPath(wchar_t (&path)[MAX_PATH]) {              // next to the DLL, with the name of the mod and not that of the DLL
    HMODULE own = nullptr;
    constexpr DWORD kHow = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    GetModuleHandleExW(kHow, reinterpret_cast<LPCWSTR>(&gRaw), &own);
    const DWORD length = GetModuleFileNameW(own, path, MAX_PATH);
    wchar_t* const name = length && length < MAX_PATH ? std::wcsrchr(path, L'\\') : nullptr;
    constexpr wchar_t kFile[] = L"\\" MOD_NAME ".ini";
    if (!name || static_cast<std::size_t>(name - path) + std::size(kFile) > MAX_PATH) return false;
    std::memcpy(name, kFile, sizeof kFile);
    return true;
}

File ReadIni(ULONGLONG wait = 0) {       // waits at most so many milliseconds for a program that holds it for a moment
    wchar_t path[MAX_PATH];
    if (!IniPath(path)) return File::None;
    HANDLE h;
    for (const ULONGLONG from = GetTickCount64();; Sleep(5)) {
        h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) break;
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return File::None;
        if (error != ERROR_SHARING_VIOLATION || GetTickCount64() - from >= wait) return File::Held;
    }
    DWORD size = 0;
    const bool read = ReadFile(h, gRaw, sizeof gRaw, &size, nullptr);
    CloseHandle(h);
    if (!read) return File::Held;
    const bool low = size >= 2 && !std::memcmp(gRaw, "\xFF\xFE", 2), high = size >= 2 && !std::memcmp(gRaw, "\xFE\xFF", 2);
    std::size_t n;
    if (low || high) {                   // UTF-16 with the low or the high byte first
        if (high) for (DWORD i = 0; i + 1 < size; i += 2) std::swap(gRaw[i], gRaw[i + 1]);
        const int m = WideCharToMultiByte(CP_UTF8, 0, reinterpret_cast<const wchar_t*>(gRaw + 2), static_cast<int>(size - 2) / 2, gIni,
                                          sizeof gIni - 1, nullptr, nullptr);
        n = m > 0 ? static_cast<std::size_t>(m) : 0;
    } else {
        const std::size_t mark = size >= 3 && !std::memcmp(gRaw, "\xEF\xBB\xBF", 3) ? 3 : 0;
        std::memcpy(gIni, gRaw + mark, n = size - mark);
    }
    gIni[n] = 0;
    std::replace(gIni, gIni + n, '\0', '?');
    return File::Read;
}

// The value that a setting has in gIni, "" when there is no such line: the first line with the key in its section counts, also with blanks around its
// parts, quotes around the value or a comment behind it, and the names in small letters.
Text<1024> FromIni(const Setting& s) {
    const auto after = [](const char* p) { return p + std::strspn(p, " \t"); };
    const std::size_t section = std::strlen(s.section), key = std::strlen(s.key);
    Text<1024> value;
    bool inside = false;
    for (const char* p = gIni; *p; p += std::strcspn(p, "\r\n"), p += std::strspn(p, "\r\n")) {
        const char* a = after(p);
        if (*a == '[') inside = !_strnicmp(a + 1, s.section, section) && a[1 + section] == ']';
        if (!inside || _strnicmp(a, s.key, key) != 0) continue;
        a = after(a + key);
        if (*a != '=') continue;
        const char *const from = ++a, *b = a + std::strcspn(a, "\r\n");
        a = after(a);
        const void* const quote = *a == '"' ? std::memchr(a + 1, '"', static_cast<std::size_t>(b - a - 1)) : nullptr;
        if (quote) {
            ++a;
            b = static_cast<const char*>(quote);
        } else for (const char* c = from + 1; c < b; ++c) if ((*c == ';' || *c == '#') && (c[-1] == ' ' || c[-1] == '\t')) b = c;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t')) --b;
        std::snprintf(value.s, sizeof value.s, "%.*s", static_cast<int>(b - a), a);
        return value;
    }
    return value;
}
bool YesInIni(const Setting& s) {        // of a switch
    Text<1024> value = FromIni(s);
    value.s[std::strcspn(value.s, " \t;#")] = 0;
    return !std::strcmp(value.s, "1") || !_stricmp(value.s, "true") || !_stricmp(value.s, "on") || !_stricmp(value.s, "yes");
}

// ---------- the note in the ini file ----------
// It has to be on the disk before the first call, or a crash in the call would be tried again at the next start. The base writes the file about
// half a second after a change, so the mod waits for that and looks at everything anew. All times here are those of the clock, not of the game.
struct {
    const char* kind = nullptr;          // asked for, and no carve was made with it yet
    bool there = false;                  // it is in the file
    bool off = false;                    // the file could not be written: no waiting for it any more in this game start
    ULONGLONG since = 0, cleared = 0;
} gNote;

// What stands in the ini file about the first carves, as this mod read or wrote it.
constexpr BodyKind kKinds[] = {Large, Small, Part};
struct {
    bool read = false;                   // at the start of the game
    char running[sizeof gRunning];
    bool proven[std::size(kKinds)];
} gKept;
void Keep() {
    std::memcpy(gKept.running, gRunning, sizeof gKept.running);
    for (std::size_t i = 0; i < std::size(kKinds); ++i) gKept.proven[i] = Proven(kKinds[i]);
}

void SetRunning(const char* kind) {
    if (!std::strcmp(gRunning, kind)) return;
    std::snprintf(gRunning, sizeof gRunning, "%s", kind);
    if (!*kind) gNote.cleared = GetTickCount64();
    Keep();
    SettingChanged();
}

// The ini file on the disk has this value now.
bool InFile(const Setting& s, const char* value) { return ReadIni() == File::Read && !std::strcmp(FromIni(s).s, value); }

void AskForNote(BodyKind k) {
    gNote.kind = kKindNames[k];
    gNote.there = false;
    gNote.since = GetTickCount64();
    SetRunning(gNote.kind);
}
void DropNote() {
    gNote.kind = nullptr;
    gNote.there = false;
    SetRunning("");
}
// True while the mod waits for the note.
bool NoteWaits() {
    if (!gNote.kind || gNote.there) return false;
    const ULONGLONG now = GetTickCount64();
    // the same word from the time before can still be in the file for a moment
    if (now - gNote.cleared > 1500 && InFile(gSettings[kFirstRunning], gNote.kind)) gNote.there = true;
    else if (now - gNote.since > 10000) {
        gNote.there = gNote.off = true;
        Log("the settings file can not be written: the first carves are made without a note in it, and are made again after the next start");
    }
    return !gNote.there;
}
bool ClosedInFirst() { return gRunning[0] && !gFirst.on && !gNote.kind; }

void EndFirst(const char* how) {
    Detail("FIRST carve: %s", how);
    gFirst.on = false;
    SetRunning("");
}

const char* FirstIsQuiet() {
    if (gFirst.byHand) return nullptr;   // then a pickup or a window can be the hunter's own
    return PickupRuns(gFirst.hunter, false) ? "a pickup is still running" : ReplaceWindow();
}

void FollowFirst(double now) {
    if (!gFirst.on) return;
    Text<200> text;
    if (gFirst.hunter != gHunter || gFirst.stage != gPlace) {
        Add(text, "not decided: the place changed after %s s", Num(now - gFirst.at).s);
        return EndFirst(text.s);
    }
    const auto failed = [&](int seconds, const char* bad) {
        Text<120> why;
        Add(why, "%s", bad);
        Add(text, "FAILED after %d s: %s", seconds, bad);
        EndFirst(text.s);
        Stop(why.s);
    };
    if (!gFirst.looked && now - gFirst.at >= kFirstLook) {
        const char* bad = FirstIsQuiet();
        Text<120> wentOn;
        Unit u;
        i32 left;
        const bool same = !gFirst.byHand && Read(gFirst.owner, u) && u.Alive() && u.table == gFirst.table;
        if (!bad && same && Read(gFirst.holder + 0xAFC, left) && left != gFirst.left) {
            Add(wentOn, "the carves left went on by themselves, %d -> %d", gFirst.left, left);
            bad = wentOn.s;
        }
        if (bad) return failed(1, bad);
        gFirst.looked = true;
        SetRunning("");
        Detail("FIRST look after %s s: as expected, panel flags 0x%X%s. The rest of this kind goes on", Num(now - gFirst.at).s, PanelFlags(),
               gFirst.byHand ? ", you picked something up meanwhile" : "");
    }
    if (gFirst.looked && now - gFirst.at >= kSecondLook) {
        if (const char* bad = FirstIsQuiet()) return failed(5, bad);
        if (gStopWhy.s[0]) {
            Add(text, "not counted: %s", gStopWhy.s);
            return EndFirst(text.s);
        }
        gSettings[ProvenAt(gFirst.kind)].value = 1;
        Keep();
        SettingChanged();
        Add(text, "PASSED (%s), panel flags 0x%X", kKindNames[gFirst.kind], PanelFlags());
        EndFirst(text.s);
    }
}

// ---------- the pouch ----------
// Once for a body: Pouch Reset Key is asked for room. A full material pouch is never answered with a reset of the item pouch.
void MakeRoom(Body& b, int item, Room room, double now) {
    const int pouch = PouchOf(item);
    if (!On(kRoom) || b.asked || (pouch != 0 && pouch != 2) || now - gAskedAt < kSendWait || now - gLastCarve < 0.3 || now - gBusyAt < 2) return;
    if (ReplaceWindow()) return;
    const auto* const key = static_cast<const links::Pouch*>(Find(links::kPouch));
    if (!key) return;
    b.asked = true;
    gAskedAt = now;
    char said[256] = "";
    bool done = false;
    if (pouch == 2) done = key->sendMaterials(false, kMod.name, said, sizeof said);
    else {
        const int start = room == Room::NoSlot ? 0 : key->startCount(item);
        if (room == Room::NoSlot ? key->freesSlot() : start >= 0 && CountOf(item) > start) done = key->resetNow(false, kMod.name, said, sizeof said);
    }
    Detail("ROOM for item %d of %s, %s: %s", item, Tag(b).s, pouch == 2 ? "materials to the item box" : "item pouch back to the start",
           done ? said : "nothing was done");
}

void FollowPouch(double now) {
    if (!gCounted.on || now - gCounted.at < 0.5) return;
    if (LogOn() && gHunter && PouchReady())
        Detail("LATER half a second after the last carve: item %d in the pouch %d (it was %d)", gCounted.item,
               CountOf(gCounted.item) + (gCounted.other == gCounted.item ? 0 : CountOf(gCounted.other)), gCounted.have);
    gCounted.on = false;
}

// Null = the next item fits, all of it. An item that the game replaces has to fit in both forms.
const char* PouchWait(Body& b, double now) {
    int item = b.h.Item();
    const int other = Replaced(item);
    const char* why;
    Room room = AskPouch(item, b.h.Count(), why);
    if (room == Room::Yes && other != item) room = AskPouch(item = other, b.h.Count(), why);
    if (room != Room::Yes) b.notBefore = now + (AfterGoal() ? 0.1 : 0.5);
    if (room == Room::Full || room == Room::NoSlot) MakeRoom(b, item, room, now);
    return why;
}

// ---------- which body, and one carve of it ----------
const char* WhyNot(Body& b, bool others, double now) {
    if (const char* why = BodyWhyNot(b)) return why;
    if (!(b.distance <= RangeOf(b.kind))) return "too far away";
    if (gFirst.on && !gFirst.looked) return "the first carve is being checked";
    if (!Proven(b.kind) && !gFirst.on && others) return "the first carve of this kind has to be without other hunters";
    if (!Proven(b.kind) && gFirst.on && (gFirst.kind != b.kind || others)) return "the first carve is being checked";
    if (others && !LeavesOthersTime(b)) return "its last carve waits, so the others keep their time with it";
    return PouchWait(b, now);
}

void Carve(Body& b, bool others, double now) {
    const int item = b.h.Item(), count = b.h.Count(), other = Replaced(item), left = b.h.left;
    const i64 queued = b.h.queued, head = b.h.first;
    const auto inPouch = [&] { return CountOf(item) + (other == item ? 0 : CountOf(other)); };
    const int pouch = PouchOf(item), before = inPouch();
    const bool questTakes = QuestTakes(item) || QuestTakes(other), first = !Proven(b.kind) && !gFirst.on;
    if (first) {
        if (gNote.off) SetRunning(kKindNames[b.kind]);
        else if (!gNote.there || gNote.kind != kKindNames[b.kind]) return AskForNote(b.kind);          // and everything once more when it is there
        gNote.kind = nullptr;            // from here on gFirst stands for it
        gNote.there = false;
        gFirst = {.on = true, .kind = b.kind, .owner = b.owner, .table = b.table, .holder = b.HolderPlace(), .hunter = gHunter, .at = now,
                  .stage = gPlace, .left = 0};
        Detail("FIRST carve of this kind, a single one: %s, %s, next %d x%d, others there: %s, panel flags 0x%X", Tag(b).s, Carves(b.h).s, item,
               count, others ? "yes" : "no", PanelFlags());
    }
    const double start = Seconds();
    // the last look, when the body has taken the begin: everything is still as it was judged
    const auto lastLook = [&]() -> const char* {
        Holder h;
        if (!Read(b.HolderPlace() + kHolderFrom, h) || h.left != left || h.queued != queued || h.first != head || !(h.bits & 1) || h.Item() != item ||
            h.Count() != count)
            return "the body changed";
        QuestNow q;
        return ReadQuest(q) ? QuestWait(true, q, gPlace) : "the quest cannot be read";
    };
    Text<120> why;
    const Took took = TakeOne(gHunter, b, lastLook, why);
    const double ms = (Seconds() - start) * 1000;
    Text<240> text;
    if (took != Took::Yes) {
        ++b.tries;
        b.notBefore = now + 0.5;
        b.SetWhy(why.s);
        ++gNotStarted;
        Detail("NOT CARVED %s: %s (try %d of %d, %.2f ms)", Tag(b).s, why.s, b.tries, kMostTries, ms);
        if (first) {
            Add(text, "not made: %s", why.s);
            EndFirst(text.s);
        }
        if (took == Took::Broken) {
            Text<200> stop;
            Add(stop, "a carve did not end as expected: %s", why.s);
            Stop(stop.s);
        }
        return;
    }

    gLastCarve = now;
    b.tries = 0;
    ++b.taken;
    ++gCarved[b.kind];
    Text<160> wrong;
    Holder after = {};
    if (!Read(b.HolderPlace() + kHolderFrom, after)) Add(wrong, "the body can not be read after a carve");
    else {
        b.h = after;
        if (after.left != left - 1 || after.queued != queued - 1)
            Add(wrong, "one carve changed the number left from %d to %d and the queue from %lld to %lld", left, after.left,
                static_cast<long long>(queued), static_cast<long long>(after.queued));
        else if (after.running) Add(wrong, "the carve still runs after its end");
        else if (b.kind != Part && Get<float>(Ptr(b.owner + 0x7670) + 0x64) > 0) Add(wrong, "the monster was alive");
    }
    const int have = inPouch(), got = have - before;
    // Only materials are counted strictly. Other items can be turned into something else at once, and account items (type 2) never go into the pouch,
    // although the game names the material pouch for them
    const bool strict = pouch == 2 && TypeOf(item) == 1 && TypeOf(other) == 1;
    if (!wrong.s[0] && got != count && strict && !questTakes) Add(wrong, "item %d: %d expected, %d arrived in the pouch", item, count, got);
    gCounted = {item, other, have, now, true};
    if (LogOn()) {
        Text<80> orOther, loose, death, goal, entry;
        if (other != item) Add(orOther, " (or %d)", other);
        if (!strict) Add(loose, " (type %d, not counted strictly)", TypeOf(item));
        if (b.deadAt >= 0) Add(death, ", %s s after its death", Num(now - b.deadAt).s);
        if (AfterGoal()) Add(goal, ", %s s after the goal", Num(now - gGoalAt).s);
        Add(entry, ", entry %d -> %d", b.firstIndex, b.index);              // the index when the body was found, and now
        Detail("CARVED %s: %d x%d%s, left %d -> %d, queued %lld -> %lld, pouch %d: %d -> %d%s%s, %.2f ms, %s m away%s%s, action %d:%d, "
               "weapon %s%s%s%s",
               Tag(b).s, item, count, orOther.s, left, after.left, static_cast<long long>(queued), static_cast<long long>(after.queued), pouch,
               before, have, questTakes ? " (the quest takes some)" : "", loose.s, ms, Num(b.distance, 2).s,
               death.s, goal.s, Get<i32>(gHunter + 0x6274),
               Get<i32>(gHunter + 0x6278), WeaponDrawn(gHunter) ? "drawn" : "sheathed", others ? ", other hunters are there" : "",
               entry.s, wrong.s[0] ? " = NOT AS EXPECTED" : "");
    }
    if (first) gFirst.left = after.left;
    if (!wrong.s[0]) return;
    if (first) {
        Add(text, "FAILED: %s", wrong.s);
        EndFirst(text.s);
    }
    Stop(wrong.s);
}

void CarveOne(double now) {
    static Body* turn[kMostBodies];
    static_assert(kMostTries == 3);
    int count = 0;
    for (int i = 0; i < gBodyCount; ++i) {
        Body& b = gBodies[i];
        if (!b.HasCarves()) continue;
        const char* why = !KindOn(b.kind) ? "this kind is switched off" : b.tries >= kMostTries ? "3 tries failed" :
                          !(b.distance <= RangeOf(b.kind)) ? "too far away" : nullptr;
        if (why) b.SetWhy(why);
        else if (now >= b.notBefore) turn[count++] = &b;
    }
    if (!count) return;
    // small ones last: after the goal the time can be very short
    std::sort(turn, turn + count, [](const Body* a, const Body* b) {
        if ((a->kind == Small) != (b->kind == Small)) return b->kind == Small;
        return a->distance != b->distance ? a->distance < b->distance : a->no < b->no;
    });
    const bool others = OtherHunters(gHunter);
    for (int i = 0; i < count; ++i) {
        Body& b = *turn[i];
        const char* why = Look(b, now, gHunterAt) ? WhyNot(b, others, now) : "it cannot be read";
        b.SetWhy(why);
        if (!why) return Carve(b, others, now);
    }
}

// ---------- quests, for the counters of the menu and the summary in the log ----------
bool gInQuest, gInField;                 // gInField: in the field without a quest, counted like one
int gQuestId = -1;
double gFieldFrom;
QuestWatch gQuestWatch;
double gMsSum, gMsMost;
int gFrames;

void Summary(const char* why) {
    if (!LogOn()) return;
    Text<900> t;
    Add(t, "SUMMARY %s, quest %d | carved: large %d, small %d, parts %d; did not start %d; bodies left behind %d", why, gQuestId, gCarved[Large],
        gCarved[Small], gCarved[Part], gNotStarted, gLeftBehind);
    if (gWait) Add(t, "; nothing is carved now: %s", gWait);
    Add(t, " | first carve done: large %d, small %d, part %d%s%s", On(kLargeProven), On(kSmallProven), On(kPartProven),
        gStopWhy.s[0] ? ", STOPPED: " : "", gStopWhy.s);
    Add(t, " | %.3f ms per frame, at most %.2f ms", gFrames ? gMsSum / gFrames : 0.0, gMsMost);
    for (int i = 0; i < gBodyCount && std::strlen(t.s) < 650; ++i)
        if (gBodies[i].HasCarves()) Add(t, "; still there %s: %d, %s", Tag(gBodies[i]).s, gBodies[i].h.left, gBodies[i].Why("-"));
    Detail("%s", t.s);
}

void BeginQuest(int id, const char* noticed) {
    gQuestId = id;
    gInField = false;
    gInQuest = true;
    Detail("QUEST %d start%s", id, noticed);
    std::fill(std::begin(gCarved), std::end(gCarved), 0);
    gNotStarted = gFrames = gLeftBehind = 0;
    gMsSum = gMsMost = 0;
}
void EndQuest(const char* why, double now) {
    if (!gInQuest) return;
    gInQuest = gInField = false;
    gFieldFrom = now + 10;               // still in the same stage then: the hunter has stayed there on an expedition
    Summary(why);
}

void FollowQuests(double now) {
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) {
        const char* over = e == QuestEvent::Left ? "quest leave" : e == QuestEvent::Returned ? "quest return" :
                           e == QuestEvent::Abandoned ? "quest abandon" : e == QuestEvent::Cancelled ? "quest cancel" : nullptr;
        if (over && !gInField) EndQuest(over, now);      // in the field without a quest it can only be about one that was posted there
        if (e != QuestEvent::Entered) continue;
        EndQuest("quest a new quest started", now);
        BeginQuest(gQuestWatch.id, "");
    }
    // The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage, when the loading is over.
    static int stage = -1;
    static double next;
    if (now < next) return;
    next = now + 0.25;
    const int is = Stage();
    if (is != stage) {
        if (gInField) {
            Text<80> why;
            Add(why, "quest field left, stage %d -> %d", stage, is);
            EndQuest(why.s, now);
        }
        stage = is;
        gFieldFrom = now;
    }
    if (gInQuest || !MainPlayer() || !IsField(stage) || now < gFieldFrom || !StageLoaded()) return;
    Text<80> how;
    Add(how, " (in the field without a quest, stage %d)", stage);
    BeginQuest(-1, how.s);
    gInField = true;
}

// ---------- every frame ----------
void WatchPlace(double now, const char*& stageWait) {
    const int stage = ReadStage(stageWait);
    const u64 hunter = FindHunter(gHunterAt);
    if (stage != gPlace || hunter != gHunter) {
        if (stage != gPlace || hunter) ClearBodies(stage != gPlace ? "another stage" : "another hunter object");
        Detail("PLACE stage %d -> %d, the own hunter %s", gPlace, stage, !hunter ? "is not there" : hunter == gHunter ? "stays" : "is there");
        gPlace = stage;
        gHunter = hunter;
        gSettleFrom = now;
        gCodeLooked = false;
    }
    if (!stageWait) return;
    gSettleFrom = now;
    if (std::strcmp(stageWait, "in town") != 0 && gBodyCount) ClearBodies(stageWait);
}

void WatchQuest(double now) {
    const QuestNow before = gQuest;
    QuestNow q;
    const bool known = ReadQuest(q);
    gQuest = q;
    if (!known) {
        gQuestKnown = false;
        return;
    }
    if (gQuestKnown && before.id == q.id && before.state == q.state && before.phase == q.phase) return;
    if (q.state == 3 && !(gQuestKnown && before.state == 3 && before.id == q.id)) gGoalAt = now;
    // from a quest to none and back: the place is asked to settle again. Reaching the goal is no such change
    if (gQuestKnown && (before.state >= 2) != (q.state >= 2)) gSettleFrom = now;
    if (q.state < 3) gGoalAt = -1;
    gQuestKnown = true;
    Text<60> after;
    if (gGoalAt >= 0 && q.state > 3) Add(after, ", %s s after the goal", Num(now - gGoalAt).s);
    Detail("QUEST %d: phase %d, state %d%s%s", q.id, q.phase, q.state, q.state == 3 ? " (the goal is reached)" : "", after.s);
}

// Why nothing may be carved at all now, or null. The short states come last.
const char* MayCarve(double now) {
    if (gStopWhy.s[0]) return "stopped";
    if (ClosedInFirst()) return "the first carve did not end well";
    if (!On(kEnabled)) return "off";
    if (NoKind(false)) return "all kinds are switched off";
    if (const char* wait = QuestWait(gQuestKnown, gQuest, gPlace)) return wait;
    if (On(kOnlyAfterGoal) && gQuest.id != -1 && gQuest.state != 3) return "the goal is not reached yet";
    if (const char* wait = HunterWait(gHunter)) return wait;
    if (PickupRuns(gHunter, true) || now - gBusyAt < kAfterOwnPickup) return "you are picking something up";
    return ReplaceWindow();
}

void Tell(const char* wait) {
    gWait = wait;
    if (Same(wait, gWaitWritten) || !LogOn()) return;
    // Short changes while hunting are no news. What is not written now stays open: a wait that lasts is written when a body turns ready
    if (!gFirst.on && std::none_of(gBodies, gBodies + gBodyCount, [](const Body& b) { return b.HasCarves(); })) return;
    gWaitWritten = wait;
    if (wait) Detail("WAIT nothing is carved now: %s", wait);
    else Detail("MAY carve now");
}

void WriteReasons() {
    if (!LogOn() || gWait) return;
    for (int i = 0; i < gBodyCount; ++i) {
        Body& b = gBodies[i];
        if (!b.HasCarves() || !b.hasWhy || (b.whyIsWritten && !std::strcmp(b.why.s, b.whyWritten.s)) || b.lines >= 30) continue;
        b.whyWritten = b.why;
        b.whyIsWritten = true;
        ++b.lines;
        Detail("NOT CARVED %s: %s; %s, %s m away", Tag(b).s, b.why.s, Carves(b.h).s, Distance(b).s);
    }
}

void Step(double now) {
    if (!On(kEnabled) && !gFirst.on) {
        if (gNote.kind) DropNote();
        if (gBodyCount) ClearBodies("the mod is off");
        gWait = "off";
        gShown = {"off"};
        return;
    }
    static DWORD thread;
    if (!thread) thread = GetCurrentThreadId();
    else if (thread != GetCurrentThreadId()) Stop("the game's updates changed to another thread");
    ReadPointers();
    const char* stageWait;
    WatchPlace(now, stageWait);
    WatchQuest(now);
    if (gHunter && PickupRuns(gHunter, false)) {
        gBusyAt = now;
        gFirst.byHand = true;            // counts only while gFirst.on
    }
    const bool waited = gNote.kind;      // the frame in which the note is there goes on where the one that asked for it ended
    if (NoteWaits()) return;
    FollowFirst(now);
    FollowPouch(now);
    const char* wait = !gHunter ? "no hunter" : stageWait ? stageWait : now - gSettleFrom >= kSettle ? nullptr : "a new place";
    if (!wait && !waited) {
        Scan(now, gHunterAt);
        LookAtAll(now, gHunterAt);
        if (!gCodeLooked) {
            gCodeLooked = true;
            if (const char* changed = CheckCode(false)) Stop(changed);
        }
    }
    if (!wait) wait = MayCarve(now);
    Tell(wait);
    if (!wait) CarveOne(now);
    if (gNote.kind && !gNote.there) return;              // it was asked for just now
    if (waited && gNote.there) {         // the body or the place is another one after the half second: again from the beginning
        Detail("FIRST carve: not made, something changed while the settings file was written");
        DropNote();
    }
    WriteReasons();
    const Body* nearest = nullptr;
    for (int i = 0; i < gBodyCount; ++i) {
        const Body& b = gBodies[i];
        if (b.HasCarves() && b.hasWhy && (!nearest || b.distance < nearest->distance)) nearest = &b;
    }
    std::snprintf(gShown.s, sizeof gShown.s, "%s", wait ? wait : nearest ? nearest->why.s : "");
}

void Tick() {
    const double now = Seconds();
    static bool wasOn = true;
    if (On(kEnabled) != wasOn) {
        wasOn = On(kEnabled);
        Detail("the mod was turned %s", wasOn ? "on" : "off");
    }
    FollowQuests(now);
    Step(now);
    const double ms = (Seconds() - now) * 1000;
    ++gFrames;
    gMsSum += ms;
    gMsMost = std::max(gMsMost, ms);
}

// The note does not stand in the ini file any more. Also true when the file cannot be read now: the note is kept, which is the safe side.
bool FileIsEmptied() {
    const File file = ReadIni(50);
    return file == File::Held || (file == File::Read && !FromIni(gSettings[kFirstRunning]).s[0]);
}

// What is remembered of the first carves only changes in this mod, not by a file that was saved while the game runs, perhaps an older one. "Reset to
// default" empties the note: then the first carve may be made once more, but not while one is being checked. The old note still stands in the file at
// that moment; when it does not, it was the file that emptied it.
void Changed() {
    if (!gKept.read) return;
    if (!gRunning[0] && gKept.running[0] && !gNote.kind && !gFirst.on && !FileIsEmptied()) gKept.running[0] = 0;
    bool same = !std::strcmp(gRunning, gKept.running);
    for (std::size_t i = 0; i < std::size(kKinds); ++i) same &= Proven(kKinds[i]) == gKept.proven[i];
    if (same) return;
    std::memcpy(gRunning, gKept.running, sizeof gRunning);
    for (std::size_t i = 0; i < std::size(kKinds); ++i) gSettings[ProvenAt(kKinds[i])].value = gKept.proven[i];
    SettingChanged();
}

// False when there is an ini file that cannot be read. At the start of the game.
bool ReadMemory() {
    if (!gRunning[0] && !Proven(Large) && !Proven(Small) && !Proven(Part)) {             // or another program held it when the base wanted to read it
        const File file = ReadIni(50);
        if (file == File::Held) return false;
        if (file == File::Read) {
            std::snprintf(gRunning, sizeof gRunning, "%s", FromIni(gSettings[kFirstRunning]).s);
            for (const BodyKind k : kKinds) gSettings[ProvenAt(k)].value = YesInIni(gSettings[ProvenAt(k)]);
        }
    }
    Keep();
    return gKept.read = true;
}

bool Start() {
    if (const char* bad = !ReadMemory() ? "its settings file cannot be read (it is left as it is)" : CheckCode(true)) {
        std::snprintf(gOffReason.s, sizeof gOffReason.s, "%s", bad);
        Log("%s", bad);
        return false;
    }
    if (gRunning[0])
        Log("the game was closed or crashed during the first carve (%s) last time. Nothing is carved until \"Reset to default\" is pressed "
            "in the menu",
            gRunning);
    Detail("START all code places are as expected");
    return true;
}

// The C# version came while the game runs: between two carves nothing in the game is changed.
void PutBack() {
    if (gFirst.on) EndFirst("not decided: the mod is stopped");
    if (gNote.kind) DropNote();
    if (gInQuest) Summary("the mod is stopped");
}

// ---------- the line in the menu: what it did, or why it carves nothing ----------
struct Said { const char *en, *ja; };
constexpr Said kReasons[] = {            // the first one that the reason begins with
    {"the first carve of this kind has to be", "この種類の初めての 1 回は、ほかのハンターがいないときだけです"},
    {"the first carve is being", "初めての剥ぎ取りを確かめています"},
    {"its last carve waits", "ほかのハンターの時間を減らさないよう、最後の 1 回を待っています"},
    {"the pouch is full", "ポーチがいっぱいです"},
    {"the pouch is not ready", "ポーチを読めません"},
    {"too far away", "遠すぎます"},
    {"this kind is switched off", "この種類は切ってあります"},
    {"special monsters", "特別なモンスターは、手で剥ぎ取ってください"},
    {"a monster of an unknown", "知らない種類のモンスターです"},
    {"this quest is left", "このクエストでは、手で剥ぎ取ってください"},
    {"the goal is not", "クエストの目標をまだ達成していません"},
    {"the quest is over", "クエストは終わりました"},
    {"the quest has not", "クエストはまだ始まっていません"},
    {"no quest", "クエストの外です"},
    {"in town", "拠点にいます"},
    {"the stage", "場所が切り替わっています"},
    {"a new place", "場所が変わったばかりです"},
    {"no hunter", "ハンターがいません"},
    {"starting", "始まったばかりです"},
    {"a menu is open", "メニューが開いています"},
    {"the hunter is down", "力尽きています"},
    {"the hunter is not", "ハンターを読めません"},
    {"the game allows", "いまは物を拾えない状態です"},
    {"you are picking", "手で拾っている途中です"},
    {"the replace window", "アイテムの入れ替えの画面が開いています"},
    {"all kinds", "どの種類も切ってあります"},
    {"off", "切ってあります"},
    {"the quest cannot", "クエストを読めません"},
    {"it has endless", "回数の決まりがない体です"},
    {"a carve of it", "剥ぎ取りの途中です"},
    {"it is alive", "まだ生きています"},
    {"it can", "まだ剥ぎ取れません"},
    {"3 tries", "3 回試してできませんでした"},
    {"its ", "体の値が見込みと違います"},
    {"item ", "知らないアイテムです"},
};

void State(char* to, int size, bool ja) {
    const std::size_t room = static_cast<std::size_t>(size);
    const char* const off = gOffReason.s[0] ? gOffReason.s : On(kEnabled) && gStopWhy.s[0] ? gStopWhy.s : nullptr;
    if (off) {
        std::snprintf(to, room, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : off == gOffReason.s ? "Off until the game is restarted: " :
                      "Stopped until the game is restarted: ", off);
        return;
    }
    if (!On(kEnabled) || ClosedInFirst()) {
        std::snprintf(to, room, "%s", !On(kEnabled) ? (ja ? "切ってあります。" : "Off.") : ja ?
                      "止めてあります：初めての剥ぎ取りの途中でゲームが終わりました。「初めの設定に戻す」でもう一度試します。" :
                      "Off: the game closed during the first carve. \"Reset to default\" tries again.");
        return;
    }
    const int n = gCarved[Large] + gCarved[Small] + gCarved[Part];
    Text<100> done;
    if (n) Add(done, ja ? "このクエストで %d 回剥ぎ取りました。" : "Carved %d times in this quest.", n);
    const char* why = gShown.s;
    if (!*why) {
        std::snprintf(to, room, "%s", n ? done.s : ja ? "働いています。" : "Ready.");
        return;
    }
    if (!ja) {
        std::snprintf(to, room, "%s%sNot now: %s.", done.s, n ? " " : "", why);
        return;
    }
    const char* reason = "剥ぎ取りを始められませんでした";
    for (const Said& r : kReasons) if (!std::strncmp(why, r.en, std::strlen(r.en))) {
        reason = r.ja;
        break;
    }
    std::snprintf(to, room, "%sいまは剥ぎ取りません：%s。", done.s, reason);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Carves dead monsters, cut tails and other parts near you by itself.",
    .aboutJa = "近くの死体、切れた尻尾や部位を、自動で剥ぎ取ります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = PutBack, .changedWhileOff = true};
