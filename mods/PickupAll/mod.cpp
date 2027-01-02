// Pickup All (PickupAll), the version for Stracker's Loader.
//
// Picks up what is near the own hunter: shiny monster drops, tracks, gathering points and items on the ground, and insect spots. It makes the
// same calls that the hunter's own pickup and track actions make, so the game itself decides what comes out and puts it into the pouch.
// Nothing is written into the game's memory from here. Slinger ammo, carving and all other button prompts are left alone.
//
//   - The game keeps everything that can show a button prompt in one table. A part of it is read in every frame, and what is within reach
//     is read again in every frame. At most one point is picked in a frame.
//   - Gathering points of a few known classes are emptied at once: one gather after the other, each time with a look whether the number of
//     gathers left fell by exactly one. Monster drops too: in the Guiding Lands the game gives them a second gather with Geologist, and counts it
//     as a gather left from the start. Other points and drops give one gather per pickup, a track is taken once.
//   - Before a gather the pouch is asked, with the game's own reading functions, about the item that will really come out: a full pouch wastes
//     no gather, and the game's "replace an item" window stays closed. A new kind of item is taken only while 2 slots of the item pouch are
//     free, because auto-crafting can make a second kind out of one gather.
//   - When a pickup is refused for a full pouch, the mod Pouch Reset Key is asked to make room, when it is there (lwy_links.h).
//   - Alone and with other hunters it works the same. Only the things that the whole team shares are left to the team then.
//   - After the goal is reached it goes on until the results of the quest begin. When the hunter stays in the same stage after the quest, it
//     goes on there once the stage has been loaded again.
//
// Every pointer is read in the frame in which it is used. From one frame to the next only the numbers of the points and addresses that are
// compared are kept. The pickup is refused while the stage changes or loads, while a menu has the input, while the hunter is down and while
// the game's own pickup runs. All of this happens in the per-frame call, before the game's own update.
#include "../../base/lwy_game.h"
#include "../../base/lwy_links.h"

#include <algorithm>
#include <cmath>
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

// ---------- two small containers without the heap ----------
// The last N things.
template <class T, int N> struct Few {
    T of[N];
    int count = 0, next = 0;
    bool Has(const T& v) const {
        for (int i = 0; i < count; ++i) if (of[i] == v) return true;
        return false;
    }
    void Add(const T& v) {
        of[next] = v;
        next = (next + 1) % N;
        count = std::min(count + 1, N);
    }
};

// Values by a key other than 0; at most three quarters of the N places are used.
template <class K, class V, int N> class Table {
public:
    V* Find(K key) {
        for (std::size_t i = Place(key); place_[i].key; i = (i + 1) % N) if (place_[i].key == key) return &place_[i].value;
        return nullptr;
    }
    bool Full() const { return count_ >= N / 4 * 3; }
    V& operator[](K key) {               // not a new key when it is full
        if (V* v = Find(key)) return *v;
        std::size_t i = Place(key);
        while (place_[i].key) i = (i + 1) % N;
        ++count_;
        place_[i] = {key, V{}};
        return place_[i].value;
    }
    template <class F> void Each(F f) { for (auto& p : place_) if (p.key) f(p.key, p.value); }
    template <class F> void Keep(F f) {  // throws the others out
        for (std::size_t i = 0; i < N; ++i) while (place_[i].key && !f(place_[i].value)) Remove(i);
    }
    void Clear() {
        for (auto& p : place_) p.key = 0;
        count_ = 0;
    }
private:
    void Remove(std::size_t i) {         // the ones behind it move up when they still can be found there
        for (std::size_t j = (i + 1) % N; place_[j].key; j = (j + 1) % N) {
            if ((j + N - Place(place_[j].key)) % N < (j + N - i) % N) continue;
            place_[i] = place_[j];
            i = j;
        }
        place_[i].key = 0;
        --count_;
    }
    static std::size_t Place(K key) { return static_cast<std::size_t>((static_cast<u64>(key) * 0x9E3779B97F4A7C15) >> 32) % N; }
    struct { K key; V value; } place_[N] = {};
    int count_ = 0;
};

// ---------- settings ----------
char gSkipText[1024], gStageText[1024] = "101,102,103,104,105,106,107,108,109,201,202,203,403,405,409,412,413,415,416,417";

// The ini file takes 0.5 to 50 for all of them; the sliders have the limits of the C# version's.
#define RANGE(name, normal, least, most, by, english, japanese, helpEnglish, helpJapanese, ...) \
    {.section = "Settings", .key = name, .kind = Kind::Float, .value = normal, .low = 0.5, .high = 50, .step = 0.5, \
     .menuLow = least, .menuHigh = most, .menuStep = by, .en = english, .ja = japanese, \
     .helpEn = helpEnglish, .helpJa = helpJapanese, .formatEn = "%.3g m", .formatJa = "%.3g m" \
     __VA_OPT__(,) __VA_ARGS__}
#define INI_NUMBER(part, name, type, normal, least, most, english, japanese, helpEnglish) \
    {.section = part, .key = name, .kind = type, .flags = kIniOnly, .value = normal, .low = least, .high = most, .en = english, .ja = japanese, \
     .helpEn = helpEnglish}
#define INI_SWITCH(part, name, normal, english, japanese, helpEnglish) \
    {.section = part, .key = name, .flags = kIniOnly, .value = normal, .en = english, .ja = japanese, .helpEn = helpEnglish}

enum {
    kEnabled, kPickUpHeading, kPickDrops, kPickTracks, kPickGathering, kPickInsects, kDropRange, kTrackRange, kGatherRange, kInsectRange, kMaxHeight,
    kMakeRoom, kTakeAll, kSkipItems, kRespectTiming, kMinSeconds, kMaxPicks, kReadOnly,
    kReset, kResetSeconds, kAfterPick, kResetsPerStage, kResetChat, kSend, kSendSeconds, kSendsPerStage, kSendChat,
    kEntries, kSettle, kStages, kSettingCount
};
template <int kSwitch> const char* IfOn(bool ja);        // why a row is grey, null = it is not: its kind of thing is not picked up
const char* InsectsOff(bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "PickUp", .kind = Kind::Heading, .en = "Pick up", .ja = "拾う物",
     .helpEn = "Gathering also takes items on the ground. Insects are spots with Flashflies, Thunderbugs and the like.",
     .helpJa = "「採取」は、落ちているアイテムも拾います。「虫」は、雷光虫などの集まる所です。"},
    {.section = "Settings", .key = "PickDrops", .value = 1, .en = "Shiny drops", .ja = "落とし物"},
    {.section = "Settings", .key = "PickTracks", .value = 1, .en = "Tracks", .ja = "痕跡"},
    {.section = "Settings", .key = "PickGathering", .value = 1, .en = "Gathering", .ja = "採取"},
    {.section = "Settings", .key = "PickInsects", .value = 1, .en = "Insects", .ja = "虫", .grey = InsectsOff},
    RANGE("DropRangeMeters", 15, 1, 50, 1, "Shiny drops range", "落とし物の距離", "", "", .grey = IfOn<kPickDrops>),
    RANGE("TrackRangeMeters", 15, 1, 50, 1, "Tracks range", "痕跡の距離", "", "", .grey = IfOn<kPickTracks>),
    RANGE("GatherRangeMeters", 4, 1, 30, 0.5, "Gathering range", "採取の距離", "", "", .grey = IfOn<kPickGathering>),
    RANGE("InsectRangeMeters", 4, 1, 30, 0.5, "Insects range", "虫の距離", "", "", .grey = IfOn<kPickInsects>),
    RANGE("MaxHeightMeters", 5, 0.5, 20, 0.5, "Height difference", "高さの差", "How far above or below you things may lie.",
          "上や下に、どれだけ離れた物まで拾うかです。"),
    {.section = "Settings", .key = "MakeRoom", .flags = kMenuOnly, .value = 1, .en = "Make room when a pouch is full", .ja = "ポーチがいっぱいなら空ける",
     .helpEn = "A full item pouch goes back to what you set out with, and materials go to the item box. Needs the mod Pouch Reset Key.",
     .helpJa = "アイテムポーチは出発したときの中身に戻し、素材はアイテムボックスへ送ります。MOD「ポーチを戻すキー」が要ります。"},

    INI_SWITCH("Settings", "TakeAllGathers", 1, "Empty a gathering point at once", "採取ポイントの残りを 1 度に取る",
               "Take every gather left of a gathering point or a monster drop at once. 0 takes one gather per pickup."),
    {.section = "Settings", .key = "SkipItemIds", .kind = Kind::Text, .flags = kIniOnly, .en = "Items left alone", .ja = "拾わないアイテム",
     .helpEn = "Numbers of the items (the game's own ones) that are never picked up, e.g. 77, 99. Empty: nothing is skipped.",
     .text = gSkipText, .textSize = sizeof gSkipText},
    INI_SWITCH("Settings", "RespectPickupTiming", 0, "Only when the hunter could", "拾える動きのときだけ",
               "1 picks up only when the action of your hunter would let the game offer a pickup, not in the middle of an attack. The requests to "
               "Pouch Reset Key wait in the same way."),
    INI_NUMBER("Settings", "MinSecondsBetweenPickups", Kind::Float, 0.02, 0.02, 10, "Time between two pickups", "拾う間隔", "Shortest time, in seconds."),
    INI_NUMBER("Settings", "MaxPicksPerPoint", Kind::Int, 5, 1, 100, "Pickups in a row", "同じ所を続けて拾う回数",
               "A point that is still there after this many pickups in a row, and after more than it had gathers, is left alone for the stage."),
    INI_SWITCH("Settings", "ReadOnly", 0, "Only look", "拾わずに数えるだけ", "1 picks up nothing and only writes to the log what is near (with WriteLog=1)."),

    INI_SWITCH("PouchResetKey", "AutoPouchReset", 1, "Reset a full item pouch", "アイテムポーチを戻す",
               "All of these need the mod Pouch Reset Key. This one: when the item pouch is full, it goes back to what you set out with."),
    INI_NUMBER("PouchResetKey", "AutoPouchResetSeconds", Kind::Float, 10, 3, 600, "Time between two resets", "戻す間隔", "Shortest time, in seconds."),
    INI_NUMBER("PouchResetKey", "AutoPouchResetAfterPickSeconds", Kind::Float, 0.3, 0.1, 5, "Wait after a pickup", "拾ったあとの待ち",
               "No reset and no sending within this time (seconds) after a pickup of this mod. After one by hand it is 2 seconds."),
    INI_NUMBER("PouchResetKey", "AutoPouchResetMaxPerStage", Kind::Int, 30, 1, 1000, "Resets per stage", "1 つの場所で戻す回数", "The most of them."),
    INI_SWITCH("PouchResetKey", "AutoPouchResetChat", 1, "Chat line of a reset", "戻したことをチャットに出す", "0 resets quietly."),
    INI_SWITCH("PouchResetKey", "AutoSendMaterials", 1, "Send materials", "素材を送る",
               "When a material does not fit into the pouch, the materials go to the item box. Pouch Reset Key decides which ones."),
    INI_NUMBER("PouchResetKey", "AutoSendMaterialsSeconds", Kind::Float, 3, 3, 600, "Time between two sendings", "送る間隔",
               "Shortest time, in seconds."),
    INI_NUMBER("PouchResetKey", "AutoSendMaterialsMaxPerStage", Kind::Int, 120, 1, 1000, "Sendings per stage", "1 つの場所で送る回数", "The most of them."),
    INI_SWITCH("PouchResetKey", "AutoSendMaterialsChat", 1, "Chat line of a sending", "送ったことをチャットに出す", "0 sends quietly."),

    INI_NUMBER("Advanced", "EntriesPerFrame", Kind::Int, 32, 8, 512, "Entries per frame", "1 コマで調べる件数",
               "How much of the game's table is read per frame. More finds new points sooner and costs more time."),
    INI_NUMBER("Advanced", "SettleSeconds", Kind::Float, 3, 0.5, 30, "Wait in a new place", "場所が変わったあとの待ち",
               "Seconds to wait after the stage has changed or your hunter was made anew."),
    {.section = "Advanced", .key = "FieldStages", .kind = Kind::Text, .flags = kIniOnly, .en = "Stages", .ja = "働く場所",
     .helpEn = "Numbers of the stages where the mod works: the regions and the Guiding Lands, the arenas and some maps of special quests.",
     .text = gStageText, .textSize = sizeof gStageText},
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int which) { return gSettings[which].On(); }
template <int kSwitch> const char* IfOn(bool) { return On(kSwitch) ? nullptr : ""; }
float Number(int which) { return gSettings[which].F(); }

struct List : Few<int, 512> { char read[1024] = ""; } gSkipItems, gStages;         // more numbers than 1023 letters can hold

void ReadList(const Setting& s, List& list) {
    if (!std::strcmp(list.read, s.text)) return;
    list = {};
    std::snprintf(list.read, sizeof list.read, "%s", s.text);
    bool good = true;
    for (const char* p = s.text; *p;) {
        char* end;
        const long v = std::strtol(p, &end, 10);
        if (end == p) {
            good &= std::strchr(" ,\t[]", *p) != nullptr;
            ++p;
            continue;
        }
        list.Add(static_cast<int>(v));
        p = end;
    }
    if (!good) Log("%s=%s: only whole numbers with commas between them are read", s.key, s.text);
}

// The menu has one box for the two requests to Pouch Reset Key, the ini file has both.
void Changed() {
    static double shown = 1;
    Setting &box = gSettings[kMakeRoom], &reset = gSettings[kReset], &send = gSettings[kSend];
    if (box.value != shown) {            // a click, or "Reset to default"
        reset.value = send.value = box.value;
        SettingChanged();
    }
    box.value = shown = reset.On() == send.On() ? reset.On() : kSome;
    ReadList(gSettings[kSkipItems], gSkipItems);
    ReadList(gSettings[kStages], gStages);
}

// ---------- the game's code ----------
constexpr u64 kExeSize = 0x55D3000;
bool InExe(u64 p) { return p >= Exe() && p < Exe() + kExeSize; }

// Start bytes. Where the first five are a jump, another mod has hooked the function: the game's own calls go through that hook too.
struct Bytes { const char* name; u64 rva; const char* hex; };
constexpr Bytes kLayout[] = {            // these fix the places in the game's objects that are read below
    {"prompt table: entry count", 0x1A42917, "48 81 BB C0 A9 03 00 DC 05 00 00"},
    {"prompt table: entry id", 0x1A42EB5, "8B 4A 70 0F 1F 84 00 00 00 00 00 41 39 88 8C 00 00 00"},
    {"prompt table: kind", 0x1A434C2, "44 8B 83 88 00 00 00"},
    {"prompt table: owner", 0x1A434FF, "48 8B 43 40"},
    {"prompt table: filler", 0x1A43516, "48 8B 4B 38"},
    {"prompt table: pointer", 0x13E63C1, "48 8B 0D D8 69 C2 03"},
    {"prompt component: on flag", 0x13E6120, "3A 51 78 74 20 48 8B 41 30 88 51 78"},
    {"gathering point: component", 0x1CEDDDE, "44 8B 87 20 09 00 00 48 8D 8F 80 04 00 00 8B 97 10 09 00 00 4C 8B CF"},
    {"track: component", 0x205E78F, "BA 06 00 00 00 48 8D 8B 90 02 00 00 4C 8B CB 44 8D 42 FE"},
    {"track: data", 0x205CD00, "48 8B 81 60 02 00 00 C3"},
};
constexpr u64 kSetPick = 0x179F920, kBeginPick = 0x179F650, kEndPick = 0x179FBB0, kCancelPick = 0x179F400, kFill = 0xA983B0;
constexpr u64 kSetTrack = 0x179FAC0, kBeginTrack = 0x179F760, kEndTrack = 0x2046D70, kCancelTrack = 0x179F470;
constexpr u64 kPickKind = 0x2419B0, kTrackKind = 0x2682C0;
constexpr u64 kCanObtain = 0x1897D00, kRoomFor = 0x1897090, kCountOf = 0x1896EC0, kPouchOf = 0x1897610;
constexpr u64 kPointFill = 0x1CF2C10;    // what the filler calls for a gathering point
constexpr Bytes kCalled[] = {            // the functions that are called, and code that the decisions rely on
    {"pickup: set target", kSetPick, "48 83 EC 28 83 B9 34 02 00 00 02 0F 84 83 00 00 00 48 8B 42 08 48 89 81 E8 00 00 00"},
    {"pickup: start", kBeginPick, "40 53 48 83 EC 40 83 B9 34 02 00 00 00 48 8B D9 0F 84 89 00 00 00 48 8B 89 70 01 00 00"},
    {"pickup: end", kEndPick, "40 53 48 83 EC 40 83 B9 34 02 00 00 00 48 8B D9 74 69 48 8B 89 70 01 00 00"},
    {"pickup: cancel", kCancelPick, "40 53 48 83 EC 30 83 B9 34 02 00 00 02 48 8B D9 75 4B"},
    {"prompt filler", kFill, "48 89 5C 24 08 57 48 83 EC 20 48 8B 02 48 8B F9 48 8B CA 48 8B DA FF 50 08 83 F8 03"},
    {"track: set target", kSetTrack, "48 83 EC 28 83 B9 3C 02 00 00 02 74 4C 48 8B 42 08 48 89 81 40 01 00 00"},
    {"track: start", kBeginTrack, "40 53 48 83 EC 40 83 B9 3C 02 00 00 00 48 8B D9 0F 84 89 00 00 00 48 8B 89 A0 01 00 00"},
    {"track: finish", kEndTrack, "40 57 48 83 EC 50 48 8B F9 48 8B 89 E0 7A 00 00 48 85 C9 0F 84 C1 02 00 00"},
    {"track: cancel", kCancelTrack, "40 53 48 83 EC 20 83 B9 3C 02 00 00 02 48 8B D9 75 16"},
    {"request of kind 2", kPickKind, "B8 02 00 00 00 C3"},
    {"request of kind 4", kTrackKind, "B8 04 00 00 00 C3"},
    {"pouch: can obtain", kCanObtain, "40 56 48 83 EC 30 8B F1 81 F9 CC 00 00 00 0F 84 65 01 00 00 81 F9 F5 06"},
    {"pouch: room", kRoomFor, "89 4C 24 08 53 55 57 41 56 48 83 EC 38 8B DA E8 6C 05 00 00 48 8B 0D A5"},
    {"pouch: count", kCountOf, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 8B DA 8B F1 E8 38 07 00 00"},
    {"pouch: kind", kPouchOf, "40 53 48 83 EC 20 8B D9 85 C9 74 30 83 F9 FF 74 2B 48 8B 0D D8 A9 77 03"},
    {"gathering point: fill request", kPointFill, "48 89 5C 24 10 57 48 83 EC 20 48 8B 02 48 8B D9 48 8B CA 48 8B FA FF 50"},
    {"gathering point: lots", 0x12E25E0, "40 53 48 83 EC 30 80 B9 E0 00 00 00 00 48 8B DA F2 0F 10 05 58 7B F6 01 4C 8B C1 44 8B 0D 56 7B"},
    {"gathering point: gather", 0x1CF38F8, "48 8D 8E C0 0C 00 00 4C 89 BC 24 30 03 00 00 45 33 ED E8 D1 EC 5E FF 48"},
    {"gathering point: gathers left", 0x1CF3A4C,
     "80 BE A0 0D 00 00 00 4C 8B AC 24 40 03 00 00 4C 8B A4 24 78 03 00 00 75 44 83 BE 9C 0D 00 00 00"},
    {"track: can-pick flag", 0x205CED0, "48 8B C4 48 89 48 08 41 56 48 83 EC 50 4C 8B F1 48 8B 89 60 02 00 00 48 85 C9 0F 84 AA 02 00 00"},
};
constexpr u64 kFlyFill = 0x1BF1AE0, kFlyHandler = 0x1BF1C70, kCrabFill = 0xFC5A00, kCrabHandler = 0xFC5E10;
constexpr Bytes kInsectCode[] = {        // when one of these differs, only the insects are left alone
    {"uAnimal032 fill", kFlyFill, "48 89 5C 24 08 57 48 83 EC 20 48 8B 02 48 8B F9 48 8B CA 48 8B DA FF 50 08 83 F8 02 75 67 8B 87 10 09 00 00"},
    {"uAnimal032 handler", kFlyHandler,
     "48 89 5C 24 08 57 48 83 EC 20 48 8B 02 48 8B D9 48 8B CA 48 8B FA FF 50 08 83 F8 0E "
     "74 2E 83 F8 24 75 14 48 8B 8B 78 08 00 00 48 85 C9 74 08 48"},
    {"uAnimal032 handler end", 0x1BF1CBC,
     "B2 01 48 8B CB E8 3A 6F 13 00 48 8B CB E8 E2 8E 13 00 "
     "48 8B 03 48 8B CB FF 90 80 03 00 00 48 8B CB 48 8B 5C 24 30 48 83 C4 20 5F E9 A4 A3 13 00"},
    {"uAnimal041 fill", kCrabFill,
     "48 89 74 24 10 57 48 83 EC 20 80 B9 3C 26 00 00 00 "
     "48 8B FA 48 8B F1 74 53 48 8B 02 48 8B CA FF 50 08 83 F8 02 75 45 8B 86 10 09 00 00 48 89 5C"},
    {"uAnimal041 handler", kCrabHandler,
     "48 89 5C 24 18 48 89 7C 24 20 55 48 8D AC 24 30 FF FF FF 48 81 EC D0 01 00 00 48 8B 02 48 8B D9 48 8B CA 48 8B FA FF 50 08 83 F8 0E 74 10"},
    {"uAnimal041 handler end", 0xFC5F97, "48 8D 8B 80 04 00 00 C6 83 3C 26 00 00 00 33 D2 E8"},
    {"insect spot: hide", 0x1D2C090, "40 53 48 83 EC 20 80 B9 B6 11 00 00 00 48 8B D9 0F 85 AA 01 00 00 C6 81 B6 11 00 00 01"},
    {"insect spot: state", 0x1D2B490, "40 53 48 83 EC 20 48 8B D9 C7 81 18 1B 00 00 04 00 00 00"},
    {"uAnimal032 setup", 0x1BF16F5, "C7 87 44 09 00 00 01 00 00 00 C7 87 10 09 00 00 07 00 00 00 C7 87 20 09 00 00 02 00 00 00"},
};
constexpr Bytes kWindowCode[] = {        // for the requests to Pouch Reset Key: how the game sees its "replace an item" window
    {"replace window: window list", 0x1894D20, "48 8B 87 78 02 00 00 8B CB 48 8B 34 C8 48 8B CE 48 8B 06 FF 50 20 8B 0D 48 63 79 03 39"},
    {"replace window: open flags", 0x1895195, "F7 83 98 22 00 00 11 00 00 80 75 19 33 D2 48 8B"},
};
constexpr u64 kPickRequestTable = 0x322C010, kTrackRequestTable = 0x324F4F0, kReplaceTable = 0x347AE98;     // method tables
constexpr u64 kTrackTable = 0x34A8C58;                                                                      // of uReactTrace
constexpr u64 kPointHandler = 0x1CF31C0, kDropHandler = 0x1CF63A0, kHandler5xx = 0x4EC2F0;     // the common one, and two that call it first

template <std::size_t N> bool AsExpected(const Bytes (&list)[N]) {
    for (const Bytes& b : list) {
        u8 want[64], now[64];
        std::size_t n = 0;
        for (const char* p = b.hex; *p && n < sizeof want; ++n) {
            char* end;
            want[n] = static_cast<u8>(std::strtoul(p, &end, 16));
            p = end;
        }
        const bool read = Read(Exe() + b.rva, now, n);
        if (read && !std::memcmp(now, want, n)) continue;
        // the hooks of this author's DLLs also blank the rest of the moved instructions, up to the eighth byte
        std::size_t from = 5;
        while (from < 8 && now[from] == 0x90) ++from;
        if (read && n > 8 && now[0] == 0xE9 && !std::memcmp(now + from, want + from, n - from)) {
            Log("%s (exe+0x%llX) is hooked by another mod; the calls go through that hook", b.name, static_cast<unsigned long long>(b.rva));
            continue;
        }
        Log("the game's code at exe+0x%llX (%s) is not the expected one", static_cast<unsigned long long>(b.rva), b.name);
        return false;
    }
    return true;
}
bool gInsectsKnown, gWindowKnown;
const char* InsectsOff(bool ja) {
    if (gInsectsKnown) return nullptr;
    return ja ? "起動のときの確かめで、この働きは使えませんでした。" : "Not usable in this game start: its startup check failed.";
}

template <class R, class... A> R Call(u64 rva, A... a) { return reinterpret_cast<R (*)(A...)>(Exe() + rva)(a...); }

template <class T> T Get(u64 address, T otherwise) {
    T v;
    return Read(address, v) ? v : otherwise;
}
bool Alive(u32 state) { return (state & 0xE) != 0; }

// ---------- places in the game's objects ----------
constexpr u64 kEntries0 = 0x40, kEntryCount = 0x3A9C0, kMostEntries = 1500;                     // sActionButton: the prompt table
struct Entry {
    u8 a[0x38];
    u64 filler, owner;
    u8 b[0x38];
    i32 category, c, kind;
    u32 id;
    u8 d[0x10];
};
static_assert(sizeof(Entry) == 0xA0 && offsetof(Entry, filler) == 0x38 && offsetof(Entry, category) == 0x80 && offsetof(Entry, id) == 0x8C);

struct Unit { u64 table; u32 a, state; u8 b[0x150]; float at[3]; };
static_assert(offsetof(Unit, state) == addr::Unit::kState && offsetof(Unit, at) == addr::Unit::kPosition);

constexpr u64 kPointPrompt = 0x480, kTrackPrompt = 0x290;            // the prompt component inside of a gathering point and of a track
struct Prompt { u64 table, owner; u8 a[0x40]; float at[3]; u8 b[0x14]; u32 id; float angle; u8 on, c[7]; };
static_assert(sizeof(Prompt) == 0x80 && offsetof(Prompt, at) == 0x50 && offsetof(Prompt, id) == 0x70 && offsetof(Prompt, on) == 0x78);

constexpr u64 kDrawFlags = 0x92C, kTaken = 0xBFC, kGathersLeft = 0xD9C, kGatherFlags = 0xE14;               // gathering points and drops
constexpr u64 kFlyHidden = 0x11B6, kFlyClass = 0x1AF0, kFlyVariant = 0x1AF4, kFlyState = 0x1B18, kCrabGlows = 0x263C;       // insect spots
constexpr u64 kTrackData = 0x260;

constexpr u64 kPops = 0x7940;                                        // hunter: the object that runs pickups
constexpr u64 kPopStates = 0x7B70, kPickState = 0x7B74, kTrackState = 0x7B7C;       // int each: 0 nothing, 1 a prompt is shown, 2 it runs
constexpr u64 kPickTarget = 0x7A28, kPickUnit = 0x7AB0, kTrackUnit = 0x7AE0;
constexpr u64 kController = 0x14F8, kWeaponState = 0x7D20, kStateBits = 0x8948, kBlockBits = 0x8954;

struct Request {                         // what the game hands to a pickup
    u64 table, target;
    i32 button, icon, category, item, count;
    u8 cannot, a[3];
} gRequest;
static_assert(sizeof(Request) == 0x28);

// ---------- classes of the things in the table ----------
enum What { Other, Drop, Gather, Track, Insect, kWhats };
constexpr const char* kWhatText[] = {"other", "drop", "gathering", "track", "insect"};
struct Class {
    What what = Other;
    char name[32] = "";
    u64 prompt = 0;                      // place of the prompt component, 0 = not known
    bool commonCode = false;             // is picked up with the common code
    bool shared = false;                 // one for the whole team
    bool takeAll = false;                // may be emptied at once
    bool exactTrack = false;
    int insect = 0;                      // 32 = uAnimal032, 41 = uAnimal041 (a crab), both with the expected code
};
Table<u64, Class, 1024> gClasses;        // by method table

Class MakeClass(u64 object, u64 table) {
    static constexpr struct { u64 table; const char* name; } kTakeAllClasses[] = {
        {0x3454890, "uGm000"}, {0x31F79D8, "uGm000_005"}, {0x31F7D30, "uGm000_040"}, {0x2F9AB70, "uGm000_211"}, {0x2F9C420, "uGm000_500"}};
    Class c;
    const u64 info = ClassInfo(object), fill = Get(table + 0x1F8, u64{0}), handler = Get(table + 0xA0, u64{0});
    if (!info) return c;
    ReadText(Get(info + addr::Dti::kName, u64{0}), c.name, sizeof c.name);
    const auto is = [&](const char* name) { return !std::strcmp(c.name, name); };
    if (IsClass(object, "uGm000")) {
        c.what = is("uGm000_014") ? Drop : Gather;
        c.prompt = kPointPrompt;
        const bool common = handler == Exe() + kPointHandler;
        c.commonCode = fill == Exe() + kPointFill && (common || handler == Exe() + kDropHandler || handler == Exe() + kHandler5xx);
        c.shared = is("uGm000_254") || is("uGm000_255");
        for (const auto& k : kTakeAllClasses) c.takeAll |= table == Exe() + k.table && is(k.name) && c.commonCode && common;
    } else if (IsClass(object, "uReactTrace")) {
        c.what = Track;
        c.prompt = kTrackPrompt;
        c.exactTrack = table == Exe() + kTrackTable;
    } else if (IsClass(object, "uGmAnimal")) {
        if (is("uAnimal032") && fill == Exe() + kFlyFill && handler == Exe() + kFlyHandler) c.insect = 32;
        if (is("uAnimal041") && fill == Exe() + kCrabFill && handler == Exe() + kCrabHandler) c.insect = 41;
        if (c.insect) {
            c.what = Insect;
            c.prompt = kPointPrompt;
        }
    }
    return c;
}

const Class& ClassOf(u64 object, u64 table) {
    if (const Class* known = gClasses.Find(table)) return *known;
    if (gClasses.Full()) gClasses.Clear();
    const Class& c = gClasses[table] = MakeClass(object, table);
    if (c.what != Other)
        Detail("class %s (%s)%s%s%s", c.name, kWhatText[c.what], c.takeAll ? ", emptied at once" : "", c.shared ? ", shared by the team" : "",
               (c.what == Drop || c.what == Gather) && !c.commonCode ? ", has its own pickup code: left alone" : "");
    return c;
}

// ---------- one point, read in this frame ----------
struct Values {                          // of a gathering point or drop
    u8 state = 0;
    bool ammo = false, infinite = false, flying = false, timer = false;
    int kind = 0, taken = 0, item = 0, count = 0, dropType = -1, lotItem = 0, lotCount = 0;
    u32 drawFlags = 0, gathers = 0, left = 0, flags = 0, button = 0;
    u64 head = 0, lots = 0, table = 0;
    float elapsed = 0, limit = 0;

    bool HasLot() const { return !infinite && lots > 0 && head <= 15 && lotItem != 0 && lotCount > 0; }
    // what the next gather gives: the first lot, or the one fixed item. -1 = the game draws it only then
    int Gives() const { return HasLot() ? lotItem : infinite && table ? -1 : item; }
};

struct Point {
    int index = 0;                       // in the table
    u32 id = 0, state = 0;
    int kind = 0, category = 0;
    u64 owner = 0, filler = 0;
    const Class* cls = nullptr;
    What what = Other;
    bool prompt = false;                 // the prompt component is the one of this entry
    bool on = false;                     // and it is switched on
    float distance = 0, height = 0;      // metres from the hunter
    bool read = false;                   // the values below were read (only when near)
    Values v;
    int flyClass = 0, flyVariant = 0, flyState = 0;
    u8 flyHidden = 0, crabGlows = 0;
};

bool ReadValues(u64 point, bool drop, Values& v) {
    constexpr u64 kFrom = 0x280, kTo = 0xE20, kDropTo = 0x1120;
    alignas(8) static u8 block[kDropTo - kFrom];
    if (!Read(point + kFrom, block, (drop ? kDropTo : kTo) - kFrom)) return false;
    const auto get = [&]<class T>(T& to, u64 place) { std::memcpy(&to, block + (place - kFrom), sizeof(T)); };
    v = {};
    v.state = Get(point + addr::Unit::kState, u8{0});
    v.ammo = block[1] == 1;              // slinger ammo
    v.kind = block[2];
    get(v.button, 0x8D8);
    get(v.drawFlags, kDrawFlags);
    get(v.taken, kTaken);
    get(v.head, 0xD88);
    get(v.lots, 0xD90);
    get(v.gathers, 0xD98);
    get(v.left, kGathersLeft);
    v.infinite = block[0xDA0 - kFrom] != 0;
    get(v.table, 0xDA8);
    get(v.item, 0xDD0);
    get(v.count, 0xDD8);
    get(v.flags, kGatherFlags);
    if (v.head <= 15) {                  // 16 lots of 12 bytes
        get(v.lotItem, 0xCC8 + 12 * v.head);
        get(v.lotCount, 0xCC8 + 12 * v.head + 4);
    }
    if (drop) {
        get(v.dropType, 0x10C8);
        get(v.elapsed, 0x10E0);
        get(v.limit, 0x10E4);
        v.timer = block[0x10E8 - kFrom] != 0;
        v.flying = block[0x10F4 - kFrom] != 0;
    }
    return true;
}

constexpr float kNearMargin = 2;         // metres: points this little out of reach are followed too

float RangeOf(What what) {               // metres, -1 = this kind is switched off
    switch (what) {
    case Drop: return On(kPickDrops) ? Number(kDropRange) : -1;
    case Gather: return On(kPickGathering) ? Number(kGatherRange) : -1;
    case Track: return On(kPickTracks) ? Number(kTrackRange) : -1;
    case Insect: return On(kPickInsects) && gInsectsKnown ? Number(kInsectRange) : -1;
    default: return -1;
    }
}
bool WithinReach(const Point& p, float range) { return p.distance <= range && std::fabs(p.height) <= Number(kMaxHeight); }

bool ReadPoint(const Entry& e, int index, const float (&hunter)[3], Point& p) {
    p = {};
    p.index = index;
    p.id = e.id;
    p.kind = e.kind;
    p.category = e.category;
    p.owner = e.owner;
    p.filler = e.filler;
    Unit unit;
    if (!Plausible(p.owner) || !Read(p.owner, unit) || !Alive(unit.state) || !InExe(unit.table)) return false;      // 0 = the owner is gone
    p.state = unit.state;
    p.cls = &ClassOf(p.owner, unit.table);
    p.what = p.cls->what;
    const float* at = unit.at;
    Prompt prompt;
    if (p.cls->prompt && Read(p.owner + p.cls->prompt, prompt) && prompt.owner == p.owner && prompt.id == p.id) {
        p.prompt = true;
        p.on = prompt.on != 0;
        if (prompt.at[0] != 0 || prompt.at[1] != 0 || prompt.at[2] != 0) at = prompt.at;
    }
    const float x = at[0] - hunter[0], y = at[1] - hunter[1], z = at[2] - hunter[2];
    p.distance = std::sqrt(x * x + y * y + z * z) / 100;
    p.height = y / 100;
    if (!(p.distance >= 0)) return false;                                // not a number
    if (p.what == Insect && (p.kind != 2 || p.category != 7)) p.what = Other;
    const float range = RangeOf(p.what);
    if (range < 0 || p.distance > range + kNearMargin) return true;
    if (p.what == Insect) {
        p.v.taken = Get(p.owner + kTaken, -1);
        if (p.cls->insect == 32) {
            p.flyClass = Get(p.owner + kFlyClass, -1);
            p.flyVariant = Get(p.owner + kFlyVariant, -1);
            p.flyState = Get(p.owner + kFlyState, -1);
            p.flyHidden = Get(p.owner + kFlyHidden, u8{0xFF});
        } else p.crabGlows = Get(p.owner + kCrabGlows, u8{0});
        p.read = true;
    } else if (p.what != Track && ReadValues(p.owner, p.what == Drop, p.v)) {
        p.read = true;
        if (p.v.ammo) p.what = Other;
    }
    return true;
}

// ---------- what is kept from frame to frame ----------
struct Known {                           // about a table entry, for the stage
    double until = 0;                    // it is left alone until then
    int inRow = 0, atStart = 0;          // pickups in a row while it stayed on, and the gathers left before the first of them
    bool blocked = false;                // left alone for the rest of the stage
    bool forMaterials = false;           // refused for the material pouch since the last sending
    bool told = false;
};
Table<u32, Known, 4096> gKnown;
struct Taken {                           // a track
    u64 unit, data, stamp;
    bool operator==(const Taken&) const = default;
};
Few<Taken, 512> gTracksTaken;
int gToldPoints, gForMaterials;

bool Held(u32 id, double now) {
    const Known* k = gKnown.Find(id);
    return k && (k->blocked || now < k->until);
}

// Throws out what says nothing any more. Heaps of drops can bring thousands of points into one stage.
void CleanKnown(double now) {
    gKnown.Keep([&](const Known& k) { return k.blocked || now < k.until || k.inRow || k.forMaterials || k.told; });
    if (gKnown.Full()) gKnown.Keep([&](const Known& k) { return k.blocked || now < k.until; });
    if (gKnown.Full()) gKnown.Clear();
}

// Points within reach and a little farther. They are looked for again by their place in the table and compared by id and owner.
struct Near {
    bool used;
    int index;                           // -1 = not found now; the slice finds it again
    u32 id;
    u64 owner;                           // only compared
    What what;
    float distance;
    bool inReach, takeable;
    double last, refusedAt;              // seen the last time; refused for a reason that may pass
    int pass;
};
constexpr int kMostNear = 64, kJudgedPerFrame = 12, kFollowedPerFrame = 8;
Near gNear[kMostNear];
int gFreeNear[kMostNear], gFreeNears;
int gCursor, gPass;

int gStage = -2;
u64 gPlayer;
double gStageAt, gPlayerAt, gNextStageRead;
bool gQuestOver, gOthers;                // gOthers: other hunters are there
bool gLoadsAgain;                        // the same stage is loaded again after a quest
QuestWatch gQuest;
double gLastPick = -100, gGameBusyAt = -100;

int gPicked[kWhats], gGathers;           // since the start, for the log
struct Reason { const char* text; int times; } gReasons[32];
double gNextReasons;

void Count(const char* text) {           // text: a constant
    if (!gDetail.load(std::memory_order_relaxed)) return;
    for (Reason& r : gReasons) {
        if (r.text && std::strcmp(r.text, text) != 0) continue;
        r.text = text;
        ++r.times;
        return;
    }
}

// The last refusal for a full pouch, or the pouch that stopped the emptying of a point.
enum class Result { Picked, Refused, Failed, PouchFull, NoSlot };        // PouchFull: this item does not fit; NoSlot: no slot for a new one
bool IsPouch(Result r) { return r == Result::PouchFull || r == Result::NoSlot; }
struct Lack { Result why = Result::Picked; int item = 0, pouch = -1, category = 0; };
const char* WhyText(const Lack& lack) { return lack.why == Result::PouchFull ? "does not fit" : "no free slot"; }
Lack gLack, gLackLater;
char gNote[320];                         // about the last try, for the log

struct Reset { double at = -1000; int times = 0, item = -1; Few<int, 64> useless; } gReset;
struct Sending {
    double at = -1000, notBefore = -1000;
    int times = 0, nothing = 0;          // nothing: calls in a row that did nothing
    bool stopped = false;
    Few<int, 64> useless;                // items that a call made no room for
    bool waits = false;                  // a request that is made when the waits allow it
    Lack lack;
    int had = -1;
    double since = 0, first = 0, next = 0;
} gSending;

void ClearNear() {
    gFreeNears = 0;
    for (int i = kMostNear - 1; i >= 0; --i) {
        gNear[i].used = false;
        gFreeNear[gFreeNears++] = i;
    }
}

void NewStage() {                        // also when the hunter is another object
    gCursor = 0;
    gKnown.Clear();
    gTracksTaken = {};
    gToldPoints = gForMaterials = 0;
    ClearNear();
    gLackLater = {};
    const double resetAt = gReset.at, sentAt = gSending.at;
    gReset = {};
    gSending = {};
    gReset.at = resetAt;
    gSending.at = sentAt;
}

// ---------- may anything be done now? ----------
void TrackStage(double now, u64 player) {
    if (now >= gNextStageRead) {
        gNextStageRead = now + 0.25;
        const u64 area = Singleton(addr::kSMhAreaPtr);
        const int stage = area ? Get(area + addr::Area::kStage, -1) : -1;
        if (stage != gStage) {
            Detail("stage %d -> %d%s", gStage, stage, stage > 0 && !gStages.Has(stage) ? " (not in FieldStages: nothing is done here)" : "");
            gStage = stage;
            gStageAt = now;
            gQuestOver = false;
            NewStage();
        }
    }
    if (player != gPlayer) {
        gPlayer = player;
        gPlayerAt = now;
        NewStage();
    }
}

// The game loads the stage again in which the hunter is. The number of the stage stays the same then. For one frame the change is pending, after
// that one of the areas is not loaded, for some seconds.
bool SameStageLoads() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    const int stage = area ? Get(area + addr::Area::kStage, -1) : -1;
    if (stage <= 0 || stage != gStage || Get(area + addr::Area::kStageWanted, -1) != stage) return false;
    if (Get(area + addr::Area::kChangePending, u8{0})) return true;
    const int areas = Get(area + addr::Area::kAreaCount, 0);
    for (int i = 0; i < areas && i < 8; ++i) {
        const u64 one = Ptr(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8);
        if (one && !Get(one + addr::Area::kAreaLoaded, u8{1})) return true;
    }
    return false;
}

// null = the table may be read
const char* NotHere(u64 player, double now) {
    if (!player) return "no hunter";
    if (!Alive(Get(player + addr::Unit::kState, 0u))) return "hunter not active";
    const u64 area = Singleton(addr::kSMhAreaPtr);
    if (!area) return "no stage object";
    const auto byte = [&](int place) { return Get(area + static_cast<unsigned>(place), u8{0xFF}); };
    if (byte(addr::Area::kChangePending) || byte(addr::Area::kRebuild) || byte(addr::Area::kToTitle) || Get(area + addr::Area::kJump, ~u64{0}))
        return "stage change pending";
    const int stage = Get(area + addr::Area::kStage, -1);
    if (Get(area + addr::Area::kStageBefore, -2) != stage || stage != gStage) return "stage just changed";
    if (byte(addr::Area::kTown)) return "town";
    if (!gStages.Has(stage)) return "not in FieldStages";
    const int areas = Get(area + addr::Area::kAreaCount, -1);
    if (areas < 1 || areas > 8) return "number of areas";
    for (int i = 0; i < areas; ++i) {
        const u64 one = Ptr(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8);
        if (!one || !Get(one + addr::Area::kAreaLoaded, u8{0})) return "area still loading";
    }
    if (now - gStageAt < Number(kSettle) || now - gPlayerAt < Number(kSettle)) return "waiting after a stage change";
    return nullptr;
}

// Another hunter in the stage, or more than one member in the quest session. When the session cannot be read: yes.
bool OtherHunters(u64 players, u64 own) {
    for (unsigned i = 0; i < addr::Players::kPlaces; ++i) {
        const u64 p = Ptr(players + addr::Players::kFirst + i * addr::Players::kPlaceSize + addr::Players::kPlaceUnit);
        if (p && p != own && Alive(Get(p + addr::Unit::kState, 0u))) return true;
    }
    const u64 net = Singleton(addr::kSMhNetworkPtr), session = net ? Ptr(net + 0x258) : 0, data = session ? Ptr(session + 0x10) : 0;
    if (!data || !(Get(data + 0xBFF0, u8{0}) & 1)) return false;
    struct { u8 there, rest[0x12F]; } members[16];
    if (!Read(data + 0x66D0, members)) return true;
    int n = 0;
    for (const auto& m : members) n += m.there != 0;
    return n > 1;
}

bool OwnPickupRuns(u64 player, int whenUnreadable) {
    for (unsigned k = 0; k < 5; ++k) if (Get(player + kPopStates + k * 4, whenUnreadable) == 2) return true;
    return false;
}

constexpr const char* kTooSoon = "too soon";
// null = a pickup may be made: the game's own conditions for one, and those of this mod. tracks: also one of a track.
const char* NotNow(u64 player, double now, bool& tracks) {
    tracks = false;
    if (On(kReadOnly)) return "ReadOnly";
    if (!On(kPickDrops) && !On(kPickTracks) && !On(kPickGathering) && !On(kPickInsects)) return "every kind is off";
    if (gQuestOver) return "the quest was left";
    if (now - gLastPick < Number(kMinSeconds)) return kTooSoon;
    const u64 players = Singleton(addr::kSPlayerPtr);
    if (!players) return "no hunter list";
    gOthers = OtherHunters(players, player);
    if (!(Get(players + 0xB008, 1.0f) <= 0)) return "the game blocks pickups (sPlayer+0xB008)";
    const bool noTracks = Get(players + 0xB00C, 0.0f) > 0;
    if (InputLocked()) return "a menu has the input";
    if (Get(player + kBlockBits, ~0u) & 0x7000) return "the game blocks pickups (hunter+0x8954)";
    if (!Ptr(player + kController)) return "no action controller";
    if (OwnPickupRuns(player, 2)) {
        gGameBusyAt = now;
        return "a pickup is running";
    }
    if (now - gGameBusyAt < 0.5) return "the game's own pickup just ran";
    const u64 health = Ptr(player + addr::Hunter::kHealth);
    if (!health || !(Get(health + 0x64, 0.0f) > 0)) return "the hunter is down";
    if (Ptr(player + kPops + 8) != player) return "another owner of the pickup object";
    tracks = !noTracks;
    return nullptr;
}

// ---------- which points are taken (this part only reads) ----------
bool GivesNoItem(const Values& v) {
    for (const int item : {0x290, 0x291, 0x292, 0x702, 0xCC, 0x6F5}) if (v.item == item) return true;
    return v.button == 0x84;
}

bool FillerKnown(const Point& p) {       // the object that fills in the request
    const u64 table = Plausible(p.filler) ? Ptr(p.filler) : 0;
    return table && InExe(table) && Get(table + 0x10, u64{0}) == Exe() + kFill;
}

bool InsectShown(const Point& p) {
    if (p.cls->insect != 32) return p.crabGlows != 0;
    return p.v.taken == 0 && p.flyHidden == 0 && p.flyState != 4 && p.flyState != 5;
}

bool AnyWeaponState(u64 block) {         // unreadable counts as yes
    return block && (Get(block + 0x660, u8{1}) | Get(block + 0x661, u8{1}) | Get(block + 0x662, u8{1})) != 0;
}
bool WeaponPath(u64 player) { return (Get(player + kStateBits, 0u) >> 5 & 1) != 0; }

// The answers of the next four: null = pick it up, "" = nothing to say (off, out of reach, taken, waiting), otherwise why not.
const char* InsectRefusal(const Point& p) {
    if (!p.prompt) return "prompt component not found";
    if (!p.on) return "";
    if (!p.read) return "values not read";
    if (p.cls->insect == 32) {
        if (p.flyClass != 32) return "insect: another class number";
        if (p.flyVariant < 1 || p.flyVariant > 5) return "insect: a variant that gives nothing";
    }
    if (!InsectShown(p)) return "";
    return FillerKnown(p) ? nullptr : "unknown filler";
}

const char* TrackRefusal(const Point& p, u64 player, bool tracks) {
    if (!p.cls->exactTrack) return "a track of an unknown class";
    if (p.kind != 4) return "a track of another kind";
    const u64 data = Ptr(p.owner + kTrackData);
    if (!data) return "";                // taken
    if (Ptr(data + 0x08) != p.owner) return "the data of another track";
    if ((Get(data + 0xA8, 0u) & 3) != 3) return "";                      // the game clears bit 1 when it is taken
    if (gTracksTaken.Has({p.owner, data, Get(data + 0x50, u64{0})})) return "";
    if (!tracks) return "the game takes no tracks now (sPlayer+0xB00C)";
    if (p.filler) return "a track with a filler";
    if (Get(player + kTrackState, 1) != 0) return "the game has chosen a track for the hunter";
    // the game's own conditions
    const int state = Get(data + 0x88, -1), other = Get(data + 0x8C, -1);
    if (state == 1) return "track state 1";
    const u64 link = Ptr(data + 0x68);
    if (link && Alive(Get(link + addr::Unit::kState, 0u)) && (Get(link + 0x60, u8{0}) & 1) && state == 2) return "track state 2";
    const bool path = WeaponPath(player);
    if (path && AnyWeaponState(Ptr(player + kWeaponState)) && other != 1) return "track: the state of the weapon";
    if (On(kRespectTiming) && !path) {
        const u64 n = Get(Ptr(player + kController) + 0x4E08, u64{0});
        if (n < 1 || n > 10) return "the action of the hunter does not allow a track";
    }
    return nullptr;
}

const char* PointRefusal(const Point& p) {
    const Values& v = p.v;
    if (p.state != 8) return "another state of the object";
    if (!p.prompt) return "prompt component not found";
    if (!p.on) {                         // by the game: taken, empty, not ready. A run of pickups is over
        if (Known* known = gKnown.Find(p.id)) known->inRow = 0;
        return "";
    }
    if (p.kind != 2) return "another kind of prompt";
    if (!p.cls->commonCode) return "a class with its own pickup code";
    if (p.cls->shared && gOthers) return "shared: left to the team";
    if (!p.read) return "values not read";
    // 0x2000 in the same word is no reason: the game sets it for drawing only (spider webs have it)
    if (v.drawFlags & 0x800) return "removed";
    if (v.taken == 1) return "taken";
    if (v.infinite) return "never runs out";
    if (v.left == 0) return "no gathers left";
    if (v.flags & 0x2000) return "nothing to take (flag 0x2000)";
    if (v.flags & 0x10) return "is being picked up";
    if (GivesNoItem(v)) return "gives no item";
    if (gSkipItems.Has(v.Gives())) return "in SkipItemIds";
    if (p.what == Drop) {
        if (v.flying) return "still flying";
        if (v.dropType == 3) return "slinger ammo";
        if (v.timer && v.limit > 0 && v.elapsed >= v.limit - 0.5f) return "about to vanish";
    }
    return FillerKnown(p) ? nullptr : "unknown filler";
}

const char* Refusal(const Point& p, u64 player, bool tracks, double now) {
    const float range = RangeOf(p.what);
    if (range < 0 || !WithinReach(p, range) || !p.id || Held(p.id, now)) return "";
    return p.what == Track ? TrackRefusal(p, player, tracks) : p.what == Insect ? InsectRefusal(p) : PointRefusal(p);
}

// Still there, with something to take, and not one that is never taken: only something that passes can be in the way.
bool LooksTakeable(const Point& p) {
    if (!p.read || !p.prompt || !p.on || p.kind != 2) return false;
    const Values& v = p.v;
    if (p.what == Insect)
        return (p.cls->insect != 32 || (p.flyClass == 32 && p.flyVariant >= 1 && p.flyVariant <= 5)) && InsectShown(p) && FillerKnown(p);
    if (p.what != Gather && p.what != Drop) return false;
    if (v.taken || !v.left || (v.drawFlags & 0x800) || !p.cls->commonCode || v.infinite || (v.flags & 0x2000) || GivesNoItem(v))
        return false;
    return !(p.what == Drop && v.dropType == 3) && !(p.cls->shared && gOthers) && !gSkipItems.Has(v.Gives()) && FillerKnown(p);
}

// The game's own test whether the action of the hunter allows a pickup. Without RespectPickupTiming only its first part counts.
bool ActionAllows(u64 player, int category) {
    const auto always = [](int k) { return k == 8 || ((k - 2) & ~6) != 0; };
    if (WeaponPath(player)) return !AnyWeaponState(Ptr(player + kWeaponState)) || always(category);
    if (!On(kRespectTiming)) return true;
    const u64 controller = Ptr(player + kController), n = controller ? Get(controller + 0x4E60, u64{0}) : 0;
    if (n > 10) return false;
    for (u64 i = 0; i < n; ++i) {
        const u64 step = Ptr(controller + 0x4E10 + i * 8), hunter = step ? Ptr(step + 0x10) : 0, block = hunter ? Ptr(hunter + kWeaponState) : 0;
        if (!block) continue;
        const int k = Get(step + 0x38, -1);
        const bool free = Get(step + 0x3D, u8{0}) || !(Get(hunter + 0x893C, ~0u) & 8);
        if ((k == 8 || k == category) && free && (!AnyWeaponState(block) || always(k))) return true;
    }
    return false;
}

// ---------- the pouch (functions of the game that only read) ----------
bool PouchReady() {
    const int slot = SaveSlot();
    return slot >= 0 && slot <= 2 && Singleton(addr::kItemData) && Singleton(addr::kItemData2) && Singleton(addr::kItemData3);
}
bool ItemExists(int item) {              // the game's functions do not check the number
    const u64 list = Singleton(addr::kItemData);
    return list && item >= 0 && static_cast<u32>(item) < Get(list + 0xB8, 0u);
}
int CountOf(int item) { return Call<int>(kCountOf, item, 0); }

int FreeItemSlots() {                    // -1 = cannot be read
    const u64 data = Ptr(Singleton(addr::kSUserDataPtr) + addr::Save::kData);
    const int slot = SaveSlot();
    struct { u64 table; i32 item, count; } pouch[24];
    if (!data || slot < 0 || !Read(data + static_cast<unsigned>(slot) * addr::Save::kSlotSize + 0x38080, pouch)) return -1;
    int free = 0;
    for (const auto& p : pouch) {
        if (p.item < 0 || p.item > 0xFFFF) return -1;
        free += p.item == 0;
    }
    return free;
}

// Picked = it may be taken. pouch: 0 items, 1 ammo, 2 materials, 3 fixed, 4 tools, 6 decorations; -1 = not asked
Result AskPouch(int item, int need, int& pouch, const char*& why) {
    pouch = -1;
    why = "the pouch is not ready";
    if (!PouchReady()) return Result::Refused;
    why = "not in the game's item list";
    if (!ItemExists(item)) return Result::Refused;
    pouch = Call<int>(kPouchOf, item);
    const int have = CountOf(item);
    why = "at its carry limit";
    if (!Call<bool>(kCanObtain, item)) return Result::PouchFull;
    why = "the gather gives more than fits";                             // the rest would be lost
    if (have > 0 && need > 0 && Call<int>(kRoomFor, item, 0) < need) return Result::PouchFull;
    const u64 rows = Ptr(Singleton(addr::kItemData) + 0xC8), row = rows ? Ptr(rows + 8 * static_cast<u64>(item)) : 0;
    const int type = row ? Get(row + 0xC, -1) : -1;
    why = nullptr;
    if (have != 0 || type == 2 || type == 5) return Result::Picked;
    why = "no free slot";
    if (Call<int>(kRoomFor, item, 0) == 0 && pouch >= 0 && pouch <= 3) return Result::NoSlot;
    const int free = pouch == 0 ? FreeItemSlots() : -1;
    why = "fewer than 2 free slots for a new item";                      // the item and what auto-crafting makes of it
    if (free == 0 || free == 1) return Result::NoSlot;
    why = nullptr;
    return Result::Picked;
}

// ---------- the pickup ----------
void FillRequest(const Point& p) {
    gRequest = {};
    gRequest.table = Exe() + kPickRequestTable;
    gRequest.target = p.owner;
    gRequest.button = 0x21;
    gRequest.icon = 0x1F;
    gRequest.category = 8;
    Call<void>(kFill, p.filler, &gRequest);                              // the rest, as when the game shows the prompt
}

int PickState(u64 player, int otherwise) { return Get(player + kPickState, otherwise); }

// Sets the target, starts and ends the pickup, with the request above. null = done; otherwise nothing is left running.
const char* TakeOne(u64 player, u64 point, bool mustPrepare) {
    const u64 pops = player + kPops;
    if (PickState(player, 2) == 2) return "a pickup is already running";
    Call<void>(kSetPick, pops, &gRequest);
    if (PickState(player, -1) != 1 || Ptr(player + kPickTarget) != point || Ptr(player + kPickUnit) != point) return "the target was not set";
    Call<void>(kBeginPick, pops);
    if (PickState(player, -1) != 2) return "the pickup did not start";
    if (mustPrepare && !(Get(point + kGatherFlags, 0u) & 0x10)) {
        Call<void>(kCancelPick, pops);
        return "the point did not take the start; cancelled";
    }
    Call<void>(kEndPick, pops);
    if (PickState(player, -1) != 0) {
        Call<void>(kCancelPick, pops);
        return "the pickup did not end; cancelled";
    }
    return nullptr;
}

// null = the point can be emptied at once
const char* OneByOne(const Point& p, const Values& v) {
    const bool drop = p.what == Drop;
    if (!On(kTakeAll) || (p.what != Gather && !drop)) return "one per pickup";
    if (drop ? v.dropType != 1 && v.dropType != 4 : !p.cls->takeAll) return "not a class that is emptied at once";
    if (!(v.flags & 4) || (v.flags & (drop ? 0x2610u : 0x2612u))) return "its flags";     // 2: gone when it is empty, every drop has it
    if (v.kind == 0x3B) return "goes away when it is picked";
    if (v.left < 1 || v.left > 16 || v.head > 15) return "its number of gathers";
    if (v.table ? v.lots != v.left : v.item == 0 || v.count == 0) return "its lots";
    return nullptr;
}

struct Counted { int item = 0, count = 0; double at = 0; } gCounted;     // for the line half a second after a pickup

// Drops, gathering points and items. atStart: the gathers left before.
Result PickPoint(u64 player, const Point& p, int& atStart, double now) {
    Values v;
    if (!ReadValues(p.owner, p.what == Drop, v)) {
        std::snprintf(gNote, sizeof gNote, "values not readable");
        return Result::Failed;
    }
    const char* const single = OneByOne(p, v);
    const u32 before = v.left;
    atStart = static_cast<int>(std::min(before, 100u));
    int all = single ? 1 : static_cast<int>(before), taken = 0, item = 0, had = 0;
    const char* stop = nullptr;
    Result result = Result::Failed;
    for (int i = 0; i < all; ++i) {
        // whatever stops the first gather is the answer; later ones only end the loop
        const auto ends = [&](const char* why, Result r) {
            stop = why;
            result = r;
        };
        if (i > 0) {
            if (!ReadValues(p.owner, p.what == Drop, v)) { ends("values not readable", Result::Failed); break; }
            if (!Alive(v.state) || v.taken || !(v.flags & 4) || (v.flags & 0x10) || (v.drawFlags & 0x800)) { ends("the point changed", Result::Failed); break; }
        }
        FillRequest(p);
        if (gRequest.target != p.owner) { ends("the filler changed the target", Result::Failed); break; }
        if (!single && (Get(p.owner + kGatherFlags, 0u) & 0x400)) {      // a hint for treasure: one gather only
            if (i > 0) { ends("treasure hint", Result::Failed); break; }
            all = 1;
        }
        int gives = v.Gives();
        if (gives <= 0) gives = gRequest.item;
        if (gives <= 0) { ends("no item to give", Result::Refused); break; }
        if (gSkipItems.Has(gives)) { ends("in SkipItemIds", Result::Refused); break; }
        const int asked = gRequest.cannot && gRequest.item > 0 ? gRequest.item : gives;
        const int need = gRequest.cannot ? 0 : v.HasLot() ? v.lotCount : v.count > 0 ? v.count : gRequest.count;
        Lack lack{.item = asked, .category = gRequest.category};
        const char* why;
        lack.why = AskPouch(asked, need, lack.pouch, why);
        if (gRequest.cannot || lack.why != Result::Picked) {
            ends(why ? why : "the game says it cannot be taken now", IsPouch(lack.why) ? lack.why : Result::Refused);
            if (i == 0) gLack = lack;
            else if (IsPouch(lack.why)) gLackLater = lack;               // the pouch stopped it after some were taken
            break;
        }
        if (!ActionAllows(player, gRequest.category)) { ends("the action of the hunter does not allow it", Result::Refused); break; }
        if (i == 0 && gDetail.load(std::memory_order_relaxed)) {
            item = gives;
            had = CountOf(item);
        }
        if (const char* failed = TakeOne(player, p.owner, true)) { ends(failed, Result::Failed); break; }
        ++taken;
        const u32 left = Get(p.owner + kGathersLeft, ~0u);
        if (left != v.left - 1) { ends("the gathers left did not fall by one", Result::Failed); break; }
        if (!left || Get(p.owner + kTaken, 0) != 0 || !(Get(p.owner + kGatherFlags, 0u) & 4)) break;
    }
    if (!taken) {
        std::snprintf(gNote, sizeof gNote, "%s (item %d)", stop, gRequest.item);
        Count(stop);
        return result;
    }
    gGathers += taken;
    const u32 left = Get(p.owner + kGathersLeft, ~0u);
    const bool stuck = left == before && Get(p.owner + kPointPrompt + offsetof(Prompt, on), u8{0});
    if (stuck) gKnown[p.id].blocked = true;
    if (item > 0) {
        const int have = PouchReady() ? CountOf(item) : -1;
        gCounted = {item, have, now};
        std::snprintf(gNote, sizeof gNote, "%d of %u gathers, item %d in the pouch %d -> %d%s%s%s%s%s", taken, before, item, had, have,
                      single ? ", one at a time: " : "", single ? single : "", stop ? ", stopped: " : "", stop ? stop : "",
                      stuck ? "; it did not get less: left alone for this stage" : "");
    }
    return Result::Picked;
}

Result PickInsect(u64 player, const Point& p) {
    const auto no = [&](const char* why, Result r) {
        std::snprintf(gNote, sizeof gNote, "%s (item %d)", why, gRequest.item);
        Count(why);
        return r;
    };
    FillRequest(p);
    const Request& r = gRequest;
    if (r.target != p.owner) return no("the filler changed the target", Result::Refused);
    const bool fly = p.cls->insect == 32, itemKnown = fly ? r.item >= 49 && r.item <= 53 : r.item == 952 || r.item == 953;
    if (r.button != 7 || r.category != 1 || !itemKnown) {
        gKnown[p.id].blocked = true;
        return no("unexpected request: left alone for this stage", Result::Refused);
    }
    if (gSkipItems.Has(r.item)) return no("in SkipItemIds", Result::Refused);
    Lack lack{.item = r.item, .category = r.category};
    const char* why;
    lack.why = AskPouch(r.item, r.count, lack.pouch, why);
    if (r.cannot || lack.why != Result::Picked) {
        gLack = lack;
        return no(why ? why : "the game says it cannot be taken now", IsPouch(lack.why) ? lack.why : Result::Refused);
    }
    if (!ActionAllows(player, r.category)) return no("the action of the hunter does not allow it", Result::Refused);
    if (const char* failed = TakeOne(player, p.owner, false)) return no(failed, Result::Failed);
    // it hides itself at once, or it is never picked again
    const bool hidden = fly ? Get(p.owner + kFlyHidden, u8{0}) == 1 && Get(p.owner + kFlyState, 0) == 4 && Get(p.owner + kTaken, 0) == 2
                            : !Get(p.owner + kCrabGlows, u8{1}) && !Get(p.owner + kPointPrompt + offsetof(Prompt, on), u8{1});
    if (!hidden) gKnown[p.id].blocked = true;
    std::snprintf(gNote, sizeof gNote, "item %d x%d%s", r.item, r.count, hidden ? "" : "; it did not hide: left alone for this stage");
    return Result::Picked;
}

Result PickTrack(u64 player, const Point& p) {
    const u64 pops = player + kPops, data = Ptr(p.owner + kTrackData);
    const auto no = [](const char* why) {
        std::snprintf(gNote, sizeof gNote, "%s", why);
        Count(why);
        return Result::Failed;
    };
    const auto state = [&] { return Get(player + kTrackState, -1); };
    gTracksTaken.Add({p.owner, data, Get(data + 0x50, u64{0})});         // never again, whatever happens now
    if (state() != 0) return no("the track state is not 0");
    gRequest = {};
    gRequest.table = Exe() + kTrackRequestTable;
    gRequest.target = p.owner;
    Call<void>(kSetTrack, pops, &gRequest);
    if (state() != 1 || Ptr(player + kTrackUnit) != p.owner) return no("the track was not set as the target");
    Call<void>(kBeginTrack, pops);
    if (state() != 2) return no("the pickup of the track did not start");
    Call<void>(kEndTrack, player);
    if (state() != 0) {
        Call<void>(kCancelTrack, pops);
        return no("the pickup of the track did not end; cancelled");
    }
    const u64 after = Ptr(p.owner + kTrackData);
    std::snprintf(gNote, sizeof gNote, "%s", !after || !(Get(after + 0xA8, 0u) & 2) ? "taken" : "the game still has it");
    return Result::Picked;
}

// ---------- making room with Pouch Reset Key ----------
const links::Pouch* PouchResetKey() {
    const auto* pouch = static_cast<const links::Pouch*>(Find(links::kPouch));
    static bool told;
    if (!pouch && !told && ModActive("PouchResetKey")) {
        Log("PouchResetKey is here as the SharpPluginLoader version: it cannot be asked to make room. Both must be of the same kind");
        told = true;
    }
    return pouch;
}

// The game's "replace an item" window takes away what is in the chosen slot at that moment, so the pouch must not change while it is open
// or about to open. null = closed.
const char* ReplaceWindow() {
    if (!gWindowKnown) return "the replace window cannot be seen";
    const u64 gui = Singleton(addr::kSMhGUIPtr);
    if (!gui) return "no GUI object";
    const u32 n = Get(gui + 0x268, ~0u);
    const u64 list = Ptr(gui + 0x278);
    if (n > 4096 || (n && !list)) return "the list of windows cannot be read";
    for (u32 i = 0; i < n; ++i) {
        const u64 window = Ptr(list + 8ull * i);
        if (window && Get(window, u64{0}) == Exe() + kReplaceTable)
            return Get(window + 0x2298, ~0u) & 0x80000011 ? "the replace window is open" : nullptr;
    }
    return nullptr;
}

// null = the pouch may be changed now
const char* PouchMustWait(const Lack& lack, double now, u64 player) {
    if (now - gLastPick < Number(kAfterPick) || now - gGameBusyAt < 2) return "a pickup just ran";
    if (const char* window = ReplaceWindow()) return window;
    return On(kRespectTiming) && !ActionAllows(player, lack.category) ? "the action of the hunter" : nullptr;
}

// The item pouch is full: back to its state at the start, when that helps. true = done
bool ResetPouch(const Lack& lack, double now, u64 player) {
    if (!On(kReset) || now - gReset.at < Number(kResetSeconds) || gReset.times >= gSettings[kResetsPerStage].I()) return false;
    if (now - gLastPick < Number(kAfterPick) || now - gGameBusyAt < 2) return false;
    if (lack.pouch != 0 || gReset.useless.Has(lack.item)) return false;
    if (lack.item == gReset.item && now - gReset.at < 60) {
        gReset.useless.Add(lack.item);
        Detail("pouch reset: the last one did not help for item %d; not tried again for it in this stage", lack.item);
        return false;
    }
    if (const char* wait = PouchMustWait(lack, now, player)) {
        Count(wait);
        return false;
    }
    const links::Pouch* const pouch = PouchResetKey();
    if (!pouch) return false;
    if (lack.why == Result::PouchFull) {
        const int start = pouch->startCount(lack.item);
        if (start < 0 || CountOf(lack.item) <= start) return false;      // what is more than at the start goes to the box
    } else if (!pouch->freesSlot()) return false;
    gReset.at = now;
    gReset.item = lack.item;
    ++gReset.times;
    char said[256] = "";
    const bool done = pouch->resetNow(!On(kResetChat), kMod.name, said, sizeof said);
    Detail("pouch reset for item %d (%s): %s (%d in this stage)", lack.item, WhyText(lack), done ? said : "nothing was done", gReset.times);
    return done;
}

int CountIfFull(const Lack& lack) { return lack.why == Result::PouchFull && PouchReady() && ItemExists(lack.item) ? CountOf(lack.item) : -1; }

bool RoomNow(const Lack& lack, int before) {
    if (!PouchReady() || !ItemExists(lack.item)) return false;
    if (lack.why == Result::PouchFull) return CountOf(lack.item) < before;
    int pouch;
    const char* why;
    return AskPouch(lack.item, 0, pouch, why) == Result::Picked;
}

void MaterialsWereSent(double now) {     // the points that were refused for them are tried again soon
    gKnown.Each([&](u32, Known& k) {
        if (k.forMaterials && k.until > now + 1) k.until = now + 1;
        k.forMaterials = false;
    });
    gForMaterials = 0;
}

bool MaySend() { return On(kSend) && !gSending.stopped && gSending.times < gSettings[kSendsPerStage].I(); }

// A material did not fit: all of them go to the item box. Pouch Reset Key does not know the item and may keep it, so afterwards the item is
// looked at again; one that got no room is not asked for again in this stage.
enum class Sent { Yes, NotNow, No };     // NotNow: only a wait holds it
Sent SendMaterials(const Lack& lack, double now, u64 player) {
    Sending& s = gSending;
    if (!MaySend() || s.useless.Has(lack.item) || now < s.notBefore) return Sent::No;
    if (now - s.at < Number(kSendSeconds)) return Sent::NotNow;
    if (const char* wait = PouchMustWait(lack, now, player)) {
        Count(wait);
        return Sent::NotNow;
    }
    s.at = now;
    ++s.times;
    s.waits = false;
    const int before = std::max(CountIfFull(lack), 0);
    const links::Pouch* const pouch = PouchResetKey();
    char said[256] = "";
    const bool answered = pouch && pouch->sendMaterials(!On(kSendChat), kMod.name, said, sizeof said);
    const bool sent = answered && !std::strncmp(said, "sent ", 5), onlyLog = answered && !std::strncmp(said, "log only:", 9);
    const bool room = RoomNow(lack, before);
    Detail("materials to the box for item %d (%s): %s; %s (%d in this stage)", lack.item, WhyText(lack),
           answered ? said : pouch ? "nothing was done" : "PouchResetKey is not there", room ? "there is room now" : "still no room", s.times);
    if (sent) {
        s.nothing = 0;
        MaterialsWereSent(now);
        if (room) return Sent::Yes;
    }
    if (!room && pouch) s.useless.Add(lack.item);
    if (sent) return Sent::No;
    if (onlyLog) s.notBefore = now + 30;                                 // it changed nothing
    else if (++s.nothing >= 3) {
        s.stopped = true;
        Detail("materials to the box: %d calls in a row did nothing; not asked again in this stage", s.nothing);
    }
    return Sent::No;
}

// Only a wait held the request, or the emptying of a point stopped at the material pouch: it is kept for 10 seconds.
void SendLater(const Lack& lack, double now, u32 id) {
    Sending& s = gSending;
    if (!MaySend() || s.useless.Has(lack.item)) return;
    Known& k = gKnown[id];
    if (!k.forMaterials && gForMaterials < 256) {
        k.forMaterials = true;
        ++gForMaterials;
    }
    if (!s.waits) s.first = now;
    s.waits = true;
    s.lack = lack;
    s.since = now;
    s.had = CountIfFull(lack);
    s.next = now + 0.1;
}

void WaitingRequest(double now, u64 player) {    // in every frame in which a pickup could be made
    Sending& s = gSending;
    if (!s.waits) return;
    if (now - s.since > 10 || !MaySend()) {
        s.waits = false;
        return;
    }
    if (now < s.next) return;
    s.next = now + 0.1;
    if (s.lack.why == Result::NoSlot && RoomNow(s.lack, 0)) {            // a slot came free
        s.waits = false;
        return;
    }
    if (s.had > 0) {                                                     // the stack got smaller: Pouch Reset Key also sends by itself
        const int have = CountIfFull(s.lack);
        if (have >= 0 && have < s.had) {
            Detail("materials to the box: item %d went from %d to %d meanwhile; no request is needed", s.lack.item, s.had, have);
            MaterialsWereSent(now);
            s.waits = false;
            return;
        }
    }
    const double first = s.first;
    const Sent sent = SendMaterials(s.lack, now, player);
    if (sent != Sent::NotNow) {
        s.waits = false;
        Detail("that request had waited %.1f s", now - first);
    }
}

// ---------- judging a point ----------
Near* NearOf(const Point& p) {
    for (Near& n : gNear) if (n.used && n.id == p.id) return &n;
    return nullptr;
}
void Forget(Near& n) {
    n.used = false;
    gFreeNear[gFreeNears++] = static_cast<int>(&n - gNear);
}

void TellRefused(const Point& p, const char* why) {      // once for each point, at most 80 in a stage
    if (!gDetail.load(std::memory_order_relaxed) || gToldPoints >= 80) return;
    Known& k = gKnown[p.id];
    if (k.told) return;
    k.told = true;
    ++gToldPoints;
    char values[160] = "";
    if (p.read && p.what != Insect)
        std::snprintf(values, sizeof values, " | item %d x%d, gives %d, gathers left %u of %u, flags %X, draw flags %X, taken %d", p.v.item,
                      p.v.count, p.v.Gives(), p.v.left, p.v.gathers, p.v.flags, p.v.drawFlags, p.v.taken);
    Detail("not picked: %s %s id %u at %.1f m (height %.1f): %s%s", kWhatText[p.what], p.cls->name, p.id, static_cast<double>(p.distance),
           static_cast<double>(p.height), why, values);
}

void AfterPick(const Point& p, int atStart, double now) {
    ++gPicked[p.what];
    gLastPick = now;
    if (gLackLater.pouch == 2) SendLater(gLackLater, now, p.id);         // not in this frame: a pickup has just run
    Known& k = gKnown[p.id];
    bool stillOn = false;
    // one that goes away when it is picked is marked as removed; the game switches it off later in this frame
    if (p.what == Drop || p.what == Gather)
        stillOn = !(Get(p.owner + kDrawFlags, 0u) & 0x800) && Get(p.owner + p.cls->prompt + offsetof(Prompt, on), u8{0}) != 0;
    if (!stillOn) k.inRow = 0;
    else if (++k.inRow == 1) k.atStart = atStart;
    k.until = now + (stillOn ? 1 : 3);
    Detail("PICKED %s %s id %u at %.1f m (height %.1f): %s%s", kWhatText[p.what], p.cls->name, p.id, static_cast<double>(p.distance),
           static_cast<double>(p.height), gNote, stillOn ? "; it is still there" : "");
    if (stillOn && k.inRow >= std::max(gSettings[kMaxPicks].I(), k.atStart + 1)) {
        k.blocked = true;
        Detail("left alone for this stage: %s id %u is still there after %d pickups in a row", p.cls->name, p.id, k.inRow);
    }
}

// true = a pickup was tried, with or without success. fromTable: found by the slice (only counted there)
bool Judge(u64 player, const Point& p, bool tracks, double now, bool fromTable) {
    if (gKnown.Full()) CleanKnown(now);
    const char* const why = Refusal(p, player, tracks, now);
    if (why) {
        if (!*why) return false;
        if (Near* n = NearOf(p)) n->refusedAt = now;                     // looked at again after half a second
        if (fromTable) Count(why);
        TellRefused(p, why);
        return false;
    }
    gLackLater = {};
    gNote[0] = 0;
    int atStart = 0;
    const Result result = p.what == Track ? PickTrack(player, p) : p.what == Insect ? PickInsect(player, p) : PickPoint(player, p, atStart, now);
    if (result == Result::Picked) {
        AfterPick(p, atStart, now);
        return true;
    }
    gKnown[p.id].until = now + (IsPouch(result) ? 5 : result == Result::Refused ? 30 : 10);
    if (result != Result::Failed) TellRefused(p, gNote);
    else
        Detail("a pickup failed: %s %s id %u at %.1f m: %s", kWhatText[p.what], p.cls->name, p.id, static_cast<double>(p.distance), gNote);
    if (!IsPouch(result)) return true;
    bool soon = false;
    if (gLack.pouch == 2) {
        const Sent sent = SendMaterials(gLack, now, player);
        soon = sent == Sent::Yes;
        if (sent == Sent::NotNow) SendLater(gLack, now, p.id);
    } else soon = ResetPouch(gLack, now, player);
    if (soon) gKnown[p.id].until = now + 1;
    return true;
}

// ---------- the points within reach, in every frame ----------
void Note(const Point& p, double now) {  // called for every point that is read
    if (p.what != Gather && p.what != Drop && p.what != Insect) return;  // for tracks the slice is enough
    const float range = RangeOf(p.what);
    Near* n = NearOf(p);
    if (n && n->owner != p.owner) {      // the number belongs to another object now
        Forget(*n);
        n = nullptr;
    }
    if (range < 0 || p.distance > range + kNearMargin) {
        if (n) Forget(*n);
        return;
    }
    if (!n) {
        if (!gFreeNears) return;
        n = &gNear[gFreeNear[--gFreeNears]];
        *n = {.used = true, .index = 0, .id = p.id, .owner = p.owner, .what = p.what, .distance = 0, .inReach = false, .takeable = false, .last = 0,
              .refusedAt = -100, .pass = 0};
    }
    n->index = p.index;
    n->what = p.what;
    n->distance = p.distance;
    n->inReach = WithinReach(p, range);
    if (p.read) n->takeable = LooksTakeable(p);
    else if (p.prompt && !p.on) n->takeable = false;
    n->pass = gPass;
    n->last = now;
}

// Reads the entry of a point again. The game closes a gap in the table by moving the later entries down, and new ones come at the end with
// higher numbers: so it is at its old place or a little below.
bool ReadAgain(Near& n, u64 table, u64 count, const float (&hunter)[3], Point& p) {
    constexpr int kLookDown = 16;
    Entry block[kLookDown + 1];
    const int last = static_cast<int>(std::min<u64>(static_cast<u64>(std::max(n.index, 0)), count ? count - 1 : 0));
    const int first = std::max(0, last - kLookDown);
    const auto at = [&](int i) { return table + kEntries0 + static_cast<unsigned>(i) * sizeof(Entry); };
    const auto same = [&](const Entry& e) { return e.id == n.id && e.owner == n.owner; };
    const bool known = n.index >= 0 && count;
    n.index = -1;                        // unless it is found
    if (!known || !Read(at(last), block[0])) return false;
    int found = same(block[0]) ? last : -1;
    if (found < 0 && last > first && Read(at(first), block, static_cast<std::size_t>(last - first) * sizeof(Entry)))
        for (int k = last - first - 1; k >= 0 && block[k].id >= n.id; --k) {
            if (!same(block[k])) continue;
            found = first + k;
            block[0] = block[k];
            break;
        }
    if (found < 0 || !ReadPoint(block[0], found, hunter, p)) return false;
    n.index = found;
    return true;
}

bool WorthATry(const Near& n, double now) { return n.takeable && !Held(n.id, now) && now - n.refusedAt >= 0.5; }

bool PromptTable(u64& table, u64& count) {
    table = Singleton(addr::kSActBtnPtr);
    return table && Read(table + kEntryCount, count) && count <= kMostEntries;
}

// Those worth a try are read again and judged, the nearest to their range first; the others are only followed. true = a pickup was tried
bool JudgeNear(u64 player, const float (&hunter)[3], bool mayPick, bool tracks, double now) {
    u64 table, count;
    if (gFreeNears == kMostNear || !PromptTable(table, count)) return false;
    struct Turn {
        double order;
        Near* n;
        bool operator<(const Turn& b) const { return order != b.order ? order < b.order : n < b.n; }
    } judged[kMostNear], followed[kMostNear];
    int judge = 0, follow = 0;
    for (Near& n : gNear) {
        if (!n.used || n.index < 0 || !mayPick || !WorthATry(n, now)) continue;
        judged[judge++] = {static_cast<double>(n.distance - std::max(0.0f, RangeOf(n.what))), &n};
    }
    std::sort(judged, judged + judge);
    for (Near& n : gNear) {
        if (!n.used || n.index < 0 || now - n.last < 0.25) continue;
        bool first = false;
        for (int i = 0; i < std::min(judge, kJudgedPerFrame); ++i) first |= judged[i].n == &n;
        if (!first) followed[follow++] = {n.last, &n};
    }
    std::sort(followed, followed + follow);
    Point p;
    for (int i = 0; i < std::min(follow, kFollowedPerFrame); ++i) if (ReadAgain(*followed[i].n, table, count, hunter, p)) Note(p, now);
    for (int i = 0; i < std::min(judge, kJudgedPerFrame); ++i) {
        if (!ReadAgain(*judged[i].n, table, count, hunter, p)) continue;
        Note(p, now);
        const Near* n = NearOf(p);
        if (n && n->owner == p.owner && n->inReach && WorthATry(*n, now) && Judge(player, p, tracks, now, false)) return true;
    }
    return false;
}

// ---------- the whole table, a slice in every frame ----------
void PassEnds(double now) {              // points that were not seen in the whole pass are gone
    for (Near& n : gNear) if (n.used && n.pass != gPass && (n.index < 0 || now - n.last > 0.5)) Forget(n);
    ++gPass;
}

void ReadSlice(u64 player, const float (&hunter)[3], bool mayPick, bool tracks, double now) {
    static Entry slice[512];
    u64 table, count;
    if (!PromptTable(table, count)) return;
    if (static_cast<u64>(gCursor) >= count) {
        PassEnds(now);
        gCursor = 0;
        if (!count) return;
    }
    const int n = static_cast<int>(std::min<u64>(static_cast<u64>(gSettings[kEntries].I()), count - static_cast<u64>(gCursor)));
    if (!Read(table + kEntries0 + static_cast<unsigned>(gCursor) * sizeof(Entry), slice, static_cast<std::size_t>(n) * sizeof(Entry))) {
        gCursor = 0;
        return;
    }
    Point p;
    for (int i = 0; i < n; ++i) {
        if (!ReadPoint(slice[i], gCursor + i, hunter, p)) continue;
        Note(p, now);
        if (!mayPick || !Judge(player, p, tracks, now, true)) continue;
        gCursor += i + 1;                // one try in a frame: the rest comes in the next one
        return;
    }
    gCursor += n;
}

// ---------- every frame ----------
void EveryHalfMinute(double now) {
    if (now < gNextReasons) return;
    gNextReasons = now + 30;
    if (!gDetail.load(std::memory_order_relaxed)) return;
    int close = 0, takeable = 0;
    for (const Near& n : gNear) {
        close += n.used && n.inReach;
        takeable += n.used && n.inReach && n.takeable;
    }
    char text[700] = "";
    std::sort(std::begin(gReasons), std::end(gReasons), [](const Reason& a, const Reason& b) { return a.times > b.times; });
    for (int i = 0, at = 0; i < 8 && gReasons[i].times; ++i)
        at += std::snprintf(text + at, sizeof text - static_cast<std::size_t>(at), "%s%.60s x%d", i ? ", " : "", gReasons[i].text, gReasons[i].times);
    std::fill(std::begin(gReasons), std::end(gReasons), Reason{});
    Detail("so far %d drops, %d gathering points (%d gathers with the drops), %d tracks, %d insects; %d points within reach, %d of them to take; "
           "not picked in the last 30 s: %s", gPicked[Drop], gPicked[Gather], gGathers, gPicked[Track], gPicked[Insect], close, takeable,
           *text ? text : "-");
}

void WorkAgain(double now, const char* why) {
    gQuestOver = false;
    gStageAt = now;
    NewStage();
    Detail("%s: things are picked up again", why);
}

// A quest is over for this mod when it is left, abandoned or returned from, and when its results begin. Alone and online the same: the goal or a
// failure alone does not end it, the hunter can still walk about until the count-down is over. After that nothing is picked up until another
// stage, another quest, or the same stage loaded again without a quest (the hunter stayed there).
void WatchQuest(double now) {
    constexpr int kCountDown = 4;        // QuestState::phase: 4 = the count-down after the end of a quest; the results come after it
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        const bool over = e == QuestEvent::Abandoned || e == QuestEvent::Returned || e == QuestEvent::Left;
        gQuestOver |= over;
        if (over || e == QuestEvent::GoalReached || e == QuestEvent::Failed || e == QuestEvent::Entered)
            Detail("quest %d: %s%s", gQuest.id, e == QuestEvent::Entered ? "entered" : e == QuestEvent::GoalReached ? "goal reached" :
                   e == QuestEvent::Failed ? "failed" : e == QuestEvent::Left ? "left" : e == QuestEvent::Abandoned ? "abandoned" : "returned",
                   over ? ", nothing more is picked up in this stage" : "");
        if (e == QuestEvent::Entered && gQuestOver) WorkAgain(now, "a new quest");
    }

    QuestState quest;
    const bool known = GetQuest(quest);
    if (!gQuestOver && known && quest.state > addr::Quest::Running && quest.phase > kCountDown) {
        gQuestOver = true;
        Detail("quest %d: the results begin, nothing more is picked up in this stage", quest.id);
    }
    if (!gQuestOver && !gLoadsAgain) return;
    const bool loads = SameStageLoads();
    if (gQuestOver && loads && known && quest.state <= addr::Quest::Accepted) {
        gLoadsAgain = true;
        WorkAgain(now, "the same stage is loaded again after the quest");
    }
    if (loads && gLoadsAgain) gStageAt = now;                            // the wait of SettleSeconds begins when it is loaded
    else if (now - gStageAt >= Number(kSettle)) gLoadsAgain = false;
}

void Tick() {
    const double now = Seconds();
    WatchQuest(now);
    if (!On(kEnabled)) return;
    const u64 player = MainPlayer();
    TrackStage(now, player);
    if (player && OwnPickupRuns(player, 0)) gGameBusyAt = now;           // the hunter picks something up by hand
    float at[3];
    if (NotHere(player, now) || !Read(player + addr::Unit::kPosition, at)) return;
    bool tracks;
    const char* const wait = NotNow(player, now, tracks);
    if (wait && wait != kTooSoon) Count(wait);
    const bool tried = JudgeNear(player, at, !wait, tracks, now);
    ReadSlice(player, at, !wait && !tried, tracks, now);
    if (!wait) WaitingRequest(now, player);
    EveryHalfMinute(now);
    if (gCounted.at && now - gCounted.at >= 0.5) {
        if (!wait && PouchReady())
            Detail("half a second later: item %d in the pouch %d (it was %d)", gCounted.item, CountOf(gCounted.item), gCounted.count);
        gCounted.at = 0;
    }
}

bool Start() {
    u64 pick, track, window;
    if (!AsExpected(kLayout) || !AsExpected(kCalled)) return false;
    if (!Read(Exe() + kPickRequestTable + 8, pick) || pick != Exe() + kPickKind || !Read(Exe() + kTrackRequestTable + 8, track) ||
        track != Exe() + kTrackKind) {
        Log("the game's method tables of the requests are not the expected ones");
        return false;
    }
    gInsectsKnown = AsExpected(kInsectCode);
    if (!gInsectsKnown) Log("insects are not picked up");
    gWindowKnown = AsExpected(kWindowCode) && Read(Exe() + kReplaceTable, window) && InExe(window);
    if (!gWindowKnown) Log("no room is made in a full pouch");
    ClearNear();
    return true;
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "PickupAll", .version = MOD_VERSION, .splDll = "PickupAll.dll",
    .titleEn = "Pickup All", .titleJa = "拾える物を自動で拾う",
    .aboutEn = "Picks up things as you walk past them. Slinger ammo is not included. The mod Slinger Auto Load does that.",
    .aboutJa = "そばを通るだけで拾います。スリンガーの弾は拾いません。それは「スリンガー自動装てん」の役目です。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = nullptr, .changedWhileOff = true};
