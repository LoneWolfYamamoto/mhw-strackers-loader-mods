// Slinger Auto Load (SlingerAutoLoad), the version for Stracker's Loader.
//
// Loads slinger ammo that lies near the own hunter into the slinger, without the pickup animation. It calls the game's own functions in the
// order of the game's own pickup:
//   fill      the ammo object fills in a request: type, number of shots (with the skill bonus), category, "cannot be taken"
//   target    the request becomes the target of the hunter's pickup controller (state 1)
//   begin     state 2
//   end       the object is used up: field ammo is switched off, dropped ammo goes away (state 0)
//   load      the shots go into the slinger; the game shows its message and drops what does not fit as a pile
//   show      the ammo is seen on the slinger
// The end comes before the loading, as in the game: ammo is only added when the object was really used up. When the end does not bring the
// state back to 0 the pickup is cancelled and nothing is loaded. The mod itself writes nothing into the game's memory.
//
// When: the own hunter is alive in a quest or an expedition, some seconds after the stage or the hunter changed, not once the results of a
// quest begin, not while the game blocks pickups or runs one itself. RespectPickupTiming also does the game's test whether the action of this moment
// allows a pickup. With PickWhileDrawn a "no" of this test only counts in actions that use the slinger.
// What: active slinger ammo of the class uGm000 and its children. By itself the mod only loads the type that is in the slinger, or any
// type when the slinger is empty. The key may also change the type, but never to a pile that a hunter dropped: the ammo from the slinger
// becomes such a pile, so the two could change places for ever.
//
// All objects are looked up anew in every search. Of the ones that were just picked only the address is kept, and only compared.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- the game's code ----------
constexpr addr::Code kFill{0x1CF2C10, false, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x02, 0x48, 0x8B, 0xD9,
                                              0x48, 0x8B, 0xCA, 0x48, 0x8B, 0xFA, 0xFF, 0x50, 0x08, 0x83, 0xF8, 0x02, 0x0F, 0x85, 0x80, 0x01}};
constexpr addr::Code kTarget{0x179F920, false, {0x48, 0x83, 0xEC, 0x28, 0x83, 0xB9, 0x34, 0x02, 0x00, 0x00, 0x02, 0x0F, 0x84, 0x83, 0x00, 0x00,
                                                0x00, 0x48, 0x8B, 0x42, 0x08, 0x48, 0x89, 0x81, 0xE8, 0x00, 0x00, 0x00, 0x8B, 0x42, 0x10, 0x89}};
constexpr addr::Code kBegin{0x179F650, false, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x83, 0xB9, 0x34, 0x02, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xD9,
                                               0x0F, 0x84, 0x89, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x89, 0x70, 0x01, 0x00, 0x00, 0x48, 0x85, 0xC9}};
constexpr addr::Code kEnd{0x179FBB0, false, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x83, 0xB9, 0x34, 0x02, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xD9,
                                             0x74, 0x69, 0x48, 0x8B, 0x89, 0x70, 0x01, 0x00, 0x00, 0x48, 0x85, 0xC9, 0x74, 0x5D, 0xF6, 0x41}};
constexpr addr::Code kCancel{0x179F400, false, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0xB9, 0x34, 0x02, 0x00, 0x00, 0x02, 0x48, 0x8B, 0xD9,
                                                0x75, 0x4B, 0x48, 0x8B, 0x0D, 0x27, 0x52, 0xA2, 0x03, 0xE8, 0x92, 0xA0, 0x33, 0x00, 0x48, 0x8B}};
constexpr addr::Code kLoad{0x1F72FE0, false, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
                                              0x48, 0x83, 0xEC, 0x20, 0x41, 0x8B, 0xE8, 0x8B, 0xFA, 0x48, 0x8B, 0xD9, 0x39, 0x91, 0x08, 0x82}};
constexpr addr::Code kShow{0x1F57EC0, false, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x80, 0x7A, 0x04, 0x00, 0x48, 0x8B,
                                              0xFA, 0x48, 0x8B, 0xD9, 0x0F, 0x84, 0xBF, 0x00, 0x00, 0x00, 0x8B, 0x12, 0x48, 0x89, 0x74, 0x24}};
constexpr u64 kRequestTable = 0x322C010, kRequestKind = 0x2419B0;             // method table of the request; its entry 1 is "return 2"
constexpr unsigned char kReturnTwo[] = {0xB8, 0x02, 0x00, 0x00, 0x00, 0xC3};
constexpr u64 kHandler = 0x1CF31C0, kDropHandler = 0x1CF63A0;                 // message handlers of uGm000 and uGm000_014 (only compared)
constexpr u64 kExeSize = 0x55D3000;

struct Request {
    u64 table, object;
    i32 kind = 0x21, type = 0x1F, category = 8, item = 0, count = 0;
    u8 cannot = 0;
};
struct Shown { i32 type; u8 on; };
static_assert(sizeof(Request) == 0x28 && offsetof(Request, count) == 0x20 && offsetof(Request, cannot) == 0x24 && offsetof(Shown, on) == 4);

void (*gFill)(u64 object, Request*);
void (*gTarget)(u64 controller, Request*);
void (*gBegin)(u64 controller), (*gEnd)(u64 controller), (*gCancel)(u64 controller);
void (*gLoad)(u64 player, i32 type, i32 count);
void (*gShow)(u64 player, const Shown*);

// ---------- the game's data ----------
// hunter
constexpr u64 kPickup = 0x7940, kPickupOwner = 0x7948, kPickupStates = 0x7B70;       // the pickup controller; 5 states of it,
constexpr u64 kPickupState = 0x7B74;                                          // the second one is for ammo
constexpr u64 kPickupObject = 0x7A28, kPickupObjectToo = 0x7AB0, kPickupType = 0x7A34, kPickupCount = 0x7A40;
constexpr u64 kPile = 0x7C30;                                                 // the pile that this hunter dropped last
constexpr u64 kShots = 0x7E20, kMostShots = 0x7E28, kShotsSize = 0x18;        // for each type
constexpr u64 kLoaded = 0x8208, kNetLoaded = 0x8280, kSavedType = 0x8284, kSavedShots = 0x8288;
constexpr u64 kBlocked = 0x8954, kTimingFlags = 0x8948, kTimingBuffs = 0x7D20, kTimingWalk = 0x893C, kTransitions = 0x14F8;
constexpr i32 kRunning = 2, kNoAmmo = 0x1E;                                   // state of a running pickup; the type of an empty slinger
// ammo object (uGm000); the second line only in uGm000_014, which is ammo that was dropped
constexpr u64 kIsAmmo = 0x281, kPointOn = 0x4F8, kFlags = 0x92C, kEnable = 0xBFC, kType = 0xDC0, kItem = 0xDD0, kCount = 0xDD8, kBusy = 0xE14;
constexpr u64 kTimeOnGround = 0x10E0, kMostTime = 0x10E4, kTimerOn = 0x10E8, kDropKind = 0x10C8, kInAir = 0x10F4;
constexpr u32 kBusyBits = 0x2710, kRemoved = 0x800, kButtonOff = 0x2000;
constexpr i32 kFromMonster = 0, kHunterPile = 3;                              // kDropKind
constexpr u32 kActive = 8;                                                    // addr::Unit::kState of an object in normal use

// ---------- settings ----------
constexpr i32 kNamed[] = {0, 1, 2, 3, 9, 10, 12, 13, 14, 15, 16, 17, 26, 27};         // the ammo types with a number in SkipTypes; names: see there
constexpr i32 kBoxTypes[] = {0, 1, 2, 3, 9, 14, 15, 16, 17, 26, 27};                  // the ones with a box in the menu

char gFieldText[1024] = "101, 102, 103, 104, 105, 106, 107, 108, 109, 201, 202, 203, 403, 405, 409, 412, 413, 415, 416, 417";
char gSkipText[256] = "";
char gLanguage[16] = "en";
void State(char* to, int size, bool ja);

#define BOX(name, english, japanese) \
    {.section = "AmmoTypes", .key = name, .flags = kMenuOnly, .value = 1, .en = english, .ja = japanese}
#define RULE(name, on, english, japanese, help) \
    {.section = "Rules", .key = name, .flags = kIniOnly, .value = on, .en = english, .ja = japanese, .helpEn = help}
#define SECONDS(name, normal, from, to, by, english, japanese, help) \
    {.section = "Times", .key = name, .kind = Kind::Float, .flags = kIniOnly, .value = normal, .low = from, .high = to, .step = by, \
     .en = english, .ja = japanese, .helpEn = help}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる",
     .helpEn = "F11 switches it too, and Insert picks up one ammo, unless you changed these keys.",
     .helpJa = "変えていなければ、F11 でも切り替わり、Insert で 1 つ拾います。"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "RangeMeters", .kind = Kind::Float, .value = 15, .low = 1, .high = 30, .step = 1,
     .en = "Pickup range", .ja = "拾う距離", .formatEn = "%.3g m", .formatJa = "%.3g m"},
    {.section = "Settings", .key = "MaxHeightMeters", .kind = Kind::Float, .value = 3, .low = 0.5, .high = 10, .step = 0.5,
     .en = "Height difference", .ja = "高さの差",
     .helpEn = "How far above or below you things may lie.", .helpJa = "上や下に、どれだけ離れた物まで拾うかです。",
     .formatEn = "%.3g m", .formatJa = "%.3g m"},
    {.section = "Settings", .key = "ToggleKey", .kind = Kind::Key, .flags = kIniOnly, .value = VK_F11,
     .en = "Key that switches the automatic pickup on and off", .ja = "自動で拾うかを切り替えるキー",
     .helpEn = "For example F7 or Ctrl+End; none = no key."},
    {.section = "Settings", .key = "PickupKey", .kind = Kind::Key, .flags = kIniOnly, .value = VK_INSERT,
     .en = "Key that loads the nearest ammo once", .ja = "近くの弾を 1 つ拾うキー", .helpEn = "It works while Enabled is 0 too; none = no key."},
    {.section = "Settings", .key = "ShowToggleMessage", .flags = kIniOnly, .value = 1, .en = "Chat lines", .ja = "チャットに知らせる",
     .helpEn = "A line in the chat when the automatic pickup is switched on or off, and when the mod cannot start."},
    {.section = "Settings", .key = "Language", .kind = Kind::Text, .flags = kIniOnly, .en = "Language of the chat lines", .ja = "チャットの言葉",
     .helpEn = "en = English, ja = Japanese.", .text = gLanguage, .textSize = sizeof gLanguage},
    {.section = "AmmoTypes", .key = "Types", .kind = Kind::Heading, .flags = kFold, .en = "Ammo types", .ja = "弾の種類"},
    BOX("Type0", "Stone", "石ころ"),
    BOX("Type1", "Redpit", "ツブテの実"),
    BOX("Type2", "Brightmoss", "ヒカリゴケ"),
    BOX("Type3", "Scatternut", "はじけクルミ"),
    BOX("Type9", "Torch Pod", "スリンガー松明弾"),
    BOX("Type14", "Bomb Pod", "スリンガー爆発弾"),
    BOX("Type15", "Piercing Pod", "スリンガー貫通弾"),
    BOX("Type16", "Thorn Pod", "スリンガー着撃弾"),
    BOX("Type17", "Dragon Pod", "スリンガー滅龍弾"),
    BOX("Type26", "Crystalburst", "ハジケ結晶"),
    BOX("Type27", "Puddle Pod", "スリンガー水流弾"),
    {.section = "AmmoTypes", .key = "PickOtherTypes", .value = 1, .en = "Other", .ja = "そのほか",
     .helpEn = "Ammo types that have no number at SkipTypes in the ini file.", .helpJa = "ini ファイルの SkipTypes の説明に番号のない種類です。"},
    {.section = "AmmoTypes", .key = "SkipTypes", .kind = Kind::Text, .flags = kIniOnly, .en = "Types that are never picked up", .ja = "拾わない種類",
     .helpEn = "Numbers with commas between them, for example 0, 2. 0 Stone, 1 Redpit, 2 Brightmoss, 3 Scatternut, 9 Torch Pod, 10 Dung Pod, "
               "12 Flash Pod, 13 Screamer Pod, 14 Bomb Pod, 15 Piercing Pod, 16 Thorn Pod, 17 Dragon Pod, 26 Crystalburst, 27 Puddle Pod.",
     .text = gSkipText, .textSize = sizeof gSkipText},
    RULE("RespectPickupTiming", 1, "Look at the hunter's action", "動きを見て拾う",
         "Load only when the game allows a pickup in the action of this moment, or when PickWhileDrawn allows it. 0 = at any moment, even during a "
         "slinger shot; this goes past the game's own rule."),
    RULE("PickWhileDrawn", 1, "During other actions too", "攻撃や回避の間も拾う",
         "Load during attacks, dodges, jumps and while taking damage too, but not while firing the slinger, on the clutch claw or using the capture "
         "net. This goes past the game's own rule. 0 = only when the game allows a pickup."),
    RULE("KeyMayChangeType", 1, "The key may change the type", "キーで種類を替えてよい",
         "PickupKey may load another type; the ammo in the slinger is then dropped at your feet, as with a pickup by hand."),
    RULE("AutoMayChangeType", 0, "The automatic pickup may change the type", "自動でも種類を替えてよい",
         "The automatic pickup may do that too. It never takes a dropped pile for it, and waits while a pile that you dropped is on the ground."),
    RULE("AutoOverflow", 1, "Pick up more than fits", "入りきらなくても拾う",
         "The automatic pickup also takes ammo of the loaded type that does not all fit; the rest is dropped as a pile, unless a pile that you "
         "dropped earlier is still on the ground. 0 = only what fits completely."),
    {.section = "Rules", .key = "FieldStages", .kind = Kind::Text, .flags = kIniOnly, .en = "Stages where the mod works", .ja = "働く場所",
     .helpEn = "The numbers of the regions, the Guiding Lands, the arenas and the special stages.",
     .text = gFieldText, .textSize = sizeof gFieldText},
    SECONDS("ScanSeconds", 0.25, 0.05, 5, 0.05, "Search", "探す間隔", "Seconds between two automatic searches."),
    SECONDS("MinSecondsBetweenPickups", 0.5, 0.1, 10, 0.1, "Pause between pickups", "拾う間隔", "Shortest time in seconds between two pickups."),
    SECONDS("SettleSeconds", 3, 0.5, 30, 0.5, "Pause after a stage change", "場所が変わったあと待つ秒数",
            "Seconds after a change of the stage before the mod does anything."),
    {.section = "Settings", .key = "LogNearbyOnKey", .flags = kIniOnly, .en = "Log the ammo nearby", .ja = "近くの弾を記録に書く",
     .helpEn = "With WriteLog=1, PickupKey writes all ammo within 10 m (or RangeMeters, if that is more) to the log."},
};
enum {
    kEnabled, kState, kRange, kHeight, kToggleKey, kPickupKey, kMessages, kLanguage, kTypes, kFirstBox,
    kOther = kFirstBox + static_cast<int>(std::size(kBoxTypes)), kSkip, kTiming, kWhileDrawn, kKeyChanges, kAutoChanges, kOverflow, kStages,
    kScan, kPause, kSettle, kNearby, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

bool gSkipped[kNoAmmo], gField[1000];                      // from SkipTypes and FieldStages

bool IsNamed(i32 type) { return std::find(std::begin(kNamed), std::end(kNamed), type) != std::end(kNamed); }
bool Wanted(i32 type) { return IsNamed(type) ? !gSkipped[type] : gSettings[kOther].On(); }

// Calls use(number) for every number of a list; use says false for one that has no meaning there.
template <class Use> void EachNumber(const Setting& s, Use use) {
    constexpr const char* kBetween = ", \t";
    for (const char* p = s.text + std::strspn(s.text, kBetween); *p; p += std::strspn(p, kBetween)) {
        const std::size_t length = std::strcspn(p, kBetween);
        char* behind;
        const long number = std::strtol(p, &behind, 10);
        if (behind != p + length || !use(number)) Log("%s: \"%.*s\" is ignored", s.key, static_cast<int>(length), p);
        p += length;
    }
}

void ReadStages() {
    static char known[sizeof gFieldText];
    if (!std::strcmp(known, gFieldText)) return;
    std::strcpy(known, gFieldText);
    std::fill(std::begin(gField), std::end(gField), false);
    EachNumber(gSettings[kStages], [](long n) { return n > 0 && n < static_cast<long>(std::size(gField)) && (gField[n] = true); });
}

// The ini file has the list SkipTypes, the menu has a box for each type: the one that was changed counts, the other one follows.
void ReadTypes() {
    static char known[sizeof gSkipText];
    if (std::strcmp(known, gSkipText) != 0) {
        std::fill(std::begin(gSkipped), std::end(gSkipped), false);
        EachNumber(gSettings[kSkip], [](long n) { return n >= 0 && n < kNoAmmo && IsNamed(static_cast<i32>(n)) && (gSkipped[n] = true); });
        for (std::size_t i = 0; i < std::size(kBoxTypes); ++i) gSettings[kFirstBox + i].value = !gSkipped[kBoxTypes[i]];
    } else {
        bool clicked = false;
        for (std::size_t i = 0; i < std::size(kBoxTypes); ++i) {
            bool& skipped = gSkipped[kBoxTypes[i]];
            if (gSettings[kFirstBox + i].On() != skipped) continue;
            skipped = !skipped;
            clicked = true;
        }
        if (!clicked) return;
        if (gSettings[kSkip].cut) return Log("SkipTypes in the ini file is too long to be written again: the boxes count until the game is closed");
        int n = 0;
        gSkipText[0] = 0;
        for (i32 type = 0; type < kNoAmmo; ++type)         // at most 14 short numbers
            if (gSkipped[type]) n += std::snprintf(gSkipText + n, sizeof gSkipText - static_cast<std::size_t>(n), n ? ", %d" : "%d", type);
        SettingChanged();
    }
    std::strcpy(known, gSkipText);
}

// ---------- reading ----------
template <class T> T Get(u64 address, T otherwise) {
    T v;
    return Read(address, v) ? v : otherwise;
}

bool InExe(u64 p) { return p >= Exe() && p < Exe() + kExeSize; }
bool Alive(u64 unit) { return (Get(unit + addr::Unit::kState, 0u) & 0xE) != 0; }
unsigned Short(u64 object) { return static_cast<unsigned>(object & 0xFFFFFFF); }

// ---------- why something is not done ----------
struct Why {
    const char* text = nullptr;                            // null = nothing is in the way
    bool tell = false;                                     // worth a line of its own in the log, or a place in the summary
    bool noRoom = false;
    explicit operator bool() const { return text != nullptr; }
};

struct Tally {                                             // for the log: how often each reason came up
    struct { const char* text; int times; } of[40] = {};
    void Add(const char* text, int times = 1) {
        for (auto& o : of) {
            if (o.text && std::strcmp(o.text, text) != 0) continue;
            o.text = text;
            o.times += times;
            return;
        }
    }
    void Add(const Tally& other) { for (const auto& o : other.of) if (o.text) Add(o.text, o.times); }
    void Write(char* to, int size) const {
        int n = std::snprintf(to, static_cast<std::size_t>(size), of[0].text ? "" : "nothing");
        for (const auto& o : of)
            if (o.text && n < size) n += std::snprintf(to + n, static_cast<std::size_t>(size - n), "%s%s x%d", n ? ", " : "", o.text, o.times);
    }
};

// ---------- the slinger ----------
struct Slinger {
    i32 type = -1, shots = 0, most = 0;
    bool saved = false;            // the game keeps other ammo for the hunter while the capture net or a pod from the pouch is loaded.
                                   // Loading over it would drop it as a pile, or lose it
    bool spent = false;            // no shots left of a type of which the game drops nothing then: as good as empty
    bool Empty() const { return type == kNoAmmo; }
};

// the types that are not made from an item of the pouch
bool DropsNothingAtZero(i32 t) { return (t >= 0 && t <= 3) || t == 9 || (t >= 14 && t <= 17) || (t >= 26 && t <= 29); }

Slinger ReadSlinger(u64 player) {
    Slinger s;
    s.type = Get(player + kLoaded, -1);
    const bool known = s.type >= 0 && s.type < kNoAmmo;
    if (known) {
        const u64 at = static_cast<u64>(s.type) * kShotsSize;
        s.shots = Get(player + kShots + at, 0);
        s.most = Get(player + kMostShots + at, 0);
    }
    const i32 type = Get(player + kSavedType, -1), shots = Get(player + kSavedShots, -1);
    s.saved = (type == -1 && shots == -1) || (type != kNoAmmo && shots > 0 && type != s.type);        // both -1: not readable, so be careful
    s.spent = known && s.shots <= 0 && DropsNothingAtZero(s.type) && Get(player + kNetLoaded, u8{1}) == 0 && !s.saved;
    return s;
}

// The pile that the hunter dropped last is still there for a pickup. One that was picked up lives on, switched off, for up to 2 minutes.
// The game takes this pile away when the hunter drops another one.
bool PileOnGround(u64 player) {
    const u64 pile = Ptr(player + kPile);
    return pile && Alive(pile) && Get(pile + kEnable, 1) == 0 && !(Get(pile + kBusy, ~0u) & kBusyBits) &&
           !(Get(pile + kFlags, ~0u) & (kRemoved | kButtonOff)) && Get(pile + kCount, 0) > 0;
}

// the ammo is of the loaded type, but does not all fit
Why DoesNotFit(bool pile, bool key, bool pileOnGround) {
    if (pile) return {.text = "pile does not fit", .noRoom = true};           // a pile would only become another pile
    if (key) return {};                                                       // as with a pickup by hand
    if (!gSettings[kOverflow].On()) return {.text = "does not fit", .noRoom = true};
    if (pileOnGround) return {.text = "does not fit while a dropped pile is on the ground", .noRoom = true};
    return {};
}

// ---------- the ammo objects ----------
enum Class : u8 { kNotAmmo, kAmmo, kDroppedAmmo };

// one of the two message handlers, or a jump to one of them (uGm000_002, the Brightmoss of the field, has such a jump)
// The place itself is compared first: another mod may have put its own jump over the start of a handler.
bool IsHandler(u64 function) {
    const auto known = [](u64 f) { return f == Exe() + kHandler || f == Exe() + kDropHandler; };
    unsigned char code[5];
    if (known(function)) return true;
    if (!InExe(function) || !Read(function, code) || code[0] != 0xE9) return false;
    i32 distance;
    std::memcpy(&distance, code + 1, 4);
    return known(function + 5 + static_cast<u64>(static_cast<std::int64_t>(distance)));
}

Class LookUp(u64 object, u64 table) {
    if (Get(table + 0x1F8, u64{0}) != Exe() + kFill.rva || !IsHandler(Get(table + 0xA0, u64{0})) || !IsClass(object, "uGm000")) return kNotAmmo;
    return Get(ClassInfo(object) + addr::Dti::kId, 0u) == addr::Dti::IdOf("uGm000_014") ? kDroppedAmmo : kAmmo;
}

// The method table decides, and there are thousands of objects of a few hundred classes: the answers are kept.
Class ClassOf(u64 object, u64 table) {
    static struct { u64 table; Class is; } known[2048];
    if (!InExe(table)) return kNotAmmo;
    for (std::size_t i = table / 8 % std::size(known), tries = 0; tries < 64; i = (i + 1) % std::size(known), ++tries) {
        if (known[i].table == table) return known[i].is;
        if (known[i].table) continue;
        known[i] = {table, LookUp(object, table)};
        return known[i].is;
    }
    return LookUp(object, table);
}

struct UnitHead { u64 table; u32 other, state, more[8]; u64 next; };
static_assert(offsetof(UnitHead, state) == addr::Unit::kState && offsetof(UnitHead, next) == addr::Unit::kNext);

struct Object {
    u64 at = 0;
    u32 state = 0;
    bool dropped = false;                                  // uGm000_014
    float distance2 = 0, height = 0;
    u8 isAmmo = 0, pointOn = 0, inAir = 0, timerOn = 0;
    u32 flags = 0, busy = 0;
    i32 enable = 0, type = 0, item = 0, count = 0, dropKind = -1;
    float time = 0, mostTime = 0;
    bool changesType = false;                              // it would replace other ammo
    bool Pile() const { return dropped && dropKind == kHunterPile; }
};

bool ReadObject(Object& o) {
    if (!Read(o.at + kFlags, o.flags) || !Read(o.at + kEnable, o.enable) || !Read(o.at + kType, o.type) || !Read(o.at + kItem, o.item) ||
        !Read(o.at + kCount, o.count) || !Read(o.at + kBusy, o.busy))
        return false;
    o.isAmmo = Get(o.at + kIsAmmo, u8{0});
    o.pointOn = Get(o.at + kPointOn, u8{0});
    if (!o.dropped) return true;
    o.dropKind = Get(o.at + kDropKind, -1);
    o.inAir = Get(o.at + kInAir, u8{1});
    o.timerOn = Get(o.at + kTimerOn, u8{0});
    o.time = Get(o.at + kTimeOnGround, 0.0f);
    o.mostTime = Get(o.at + kMostTime, 0.0f);
    return true;
}

// Objects that were just picked, or that could not be: only their addresses.
struct Recent { u64 at; double when; };
Recent gRecent[128];                                       // more than one search every 0.05 s can fill in 3 s
constexpr double kNotAgain = 3.0;

void Remember(u64 object, double when) {
    Recent* place = gRecent;
    for (Recent& r : gRecent) {
        if (r.at == object) { place = &r; break; }
        if (r.when < place->when) place = &r;
    }
    *place = {object, when};
}

bool JustPicked(u64 object, double now) {
    return std::any_of(std::begin(gRecent), std::end(gRecent), [&](const Recent& r) { return r.at == object && now - r.when <= kNotAgain; });
}

// ---------- the search ----------
constexpr int kLines = 32;
u32 gLinesSeen;                                            // lines of the game's list of units in which ammo was seen in this stage
int gLineUnits[kLines];                                    // units in each line at the last look
double gNextFullLook;
u64 gTold[60];                                             // log: objects in this stage that got a line because they were not picked
int gToldCount;

struct Search {
    u64 player;
    bool key;
    double now;
    Slinger slinger = {};
    u64 lastPile = 0;
    bool pileOnGround = false;
    float place[3] = {};
    int units = 0, ammo = 0, inRange = 0;                  // for the log
    Tally reasons = {};
};

void ForgetSearch() {
    gLinesSeen = 0;
    gNextFullLook = 0;
    std::fill(std::begin(gLineUnits), std::end(gLineUnits), 0);
    std::fill(std::begin(gRecent), std::end(gRecent), Recent{});
    gToldCount = 0;
}

Why NotAvailable(const Object& o, double now) {
    if (o.state != kActive) return {"not active"};
    if (o.isAmmo != 1) return {"not slinger ammo"};
    if (o.type < 0 || o.type >= kNoAmmo) return {"unknown type"};
    if (!Wanted(o.type)) return {"type switched off"};
    if (o.enable == 1) return {"used", true};
    if (o.enable != 0) return {"not there now", true};     // empty, waiting, coming back
    if (!o.pointOn) return {"pickup point off", true};
    if (o.flags & kRemoved) return {"removed", true};
    if (o.flags & kButtonOff) return {"button off", true};
    if (o.busy & kBusyBits) return {"used up or busy", true};
    if (o.item != 0) return {"an item, not ammo"};
    if (o.count <= 0) return {"empty"};
    if (o.inAir) return {"still flying"};
    if (o.dropped && o.dropKind != kFromMonster && o.dropKind != kHunterPile) return {"another kind of drop"};
    if (o.timerOn && o.mostTime > 0 && o.time >= o.mostTime - 0.5f) return {"about to vanish"};
    if (JustPicked(o.at, now)) return {"just picked"};
    return {};
}

// Does it go into the slinger? Sets changesType.
Why NotForSlinger(const Search& s, Object& o) {
    const Slinger& now = s.slinger;
    if (now.Empty() && now.saved) return {"the game keeps other ammo for you"};
    if (now.Empty() || (now.spent && now.type != o.type)) return {};
    if (now.type == o.type) {
        const i32 room = now.most - now.shots;
        if (room <= 0) return {"slinger full"};
        return room < o.count ? DoesNotFit(o.Pile(), s.key, s.pileOnGround) : Why{};
    }
    const bool may = s.key ? gSettings[kKeyChanges].On() : gSettings[kAutoChanges].On() && !s.pileOnGround;
    if (!may || o.Pile() || o.at == s.lastPile) return {"other type", true};
    o.changesType = true;
    return {};
}

double Metres(const Object& o) { return static_cast<double>(std::sqrt(o.distance2) / 100); }

void Describe(const Object& o, char* to, int size) {
    const int n = std::snprintf(to, static_cast<std::size_t>(size),
                                "%s @%07X at %.1f m (height %.1f), type %d x%d, state %u, enable %d, point %d, flags %X, busy %X",
                                o.dropped ? "dropped ammo" : "field ammo", Short(o.at), Metres(o), static_cast<double>(o.height / 100), o.type,
                                o.count, o.state, o.enable, o.pointOn, o.flags, o.busy);
    if (o.dropped && n < size)
        std::snprintf(to + n, static_cast<std::size_t>(size - n), ", drop kind %d, %.1f of %.1f s", o.dropKind, static_cast<double>(o.time),
                      static_cast<double>(o.mostTime));
}

void Consider(Search& s, Object o, Object& best) {
    float place[3];
    if (!Read(o.at + addr::Unit::kPosition, place)) {
        s.reasons.Add("no position");
        return;
    }
    const float x = place[0] - s.place[0], y = place[1] - s.place[1], z = place[2] - s.place[2];
    const float range = gSettings[kRange].F() * 100, height = gSettings[kHeight].F() * 100, logRange = std::max(1000.0f, range);
    o.distance2 = x * x + y * y + z * z;
    o.height = y;
    const bool inRange = o.distance2 <= range * range && std::fabs(y) <= height;
    const bool list = s.key && gSettings[kNearby].On() && o.distance2 <= logRange * logRange;
    if (!inRange && !list) return;
    if (!ReadObject(o)) {
        if (inRange) s.reasons.Add("unreadable");
        return;
    }
    Why why = NotAvailable(o, s.now);
    if (!why) why = NotForSlinger(s, o);

    char line[300];
    if (list) {
        Describe(o, line, sizeof line);
        Detail("    %s: %s", line, !inRange ? "out of range" : why ? why.text : "good");
    }
    if (!inRange) return;
    ++s.inRange;
    if (why) {
        s.reasons.Add(why.text);
        // once per object and stage: shows a case in which the game would have let the hunter pick it up
        u64* const end = gTold + gToldCount;
        if (!s.key && why.tell && gDetail && end < std::end(gTold) && std::find(gTold, end, o.at) == end) {
            gTold[gToldCount++] = o.at;
            Describe(o, line, sizeof line);
            Detail("not picked: %s; slinger %d:%d/%d: %s", line, s.slinger.type, s.slinger.shots, s.slinger.most, why.text);
        }
        return;
    }
    // the nearest one, but one that changes the type only when there is no other
    if (!best.at || (best.changesType && !o.changesType) || (best.changesType == o.changesType && o.distance2 < best.distance2)) best = o;
}

// Walks through the game's lines of units. All lines: for the key, after a stage change and every minute. Otherwise only the ones in which
// ammo was seen, and those that have more units than at the last look (a new drop).
Object Find(Search& s) {
    using namespace addr;
    Object best;
    const u64 units = Singleton(kSMhUnitPtr);
    if (!units || !Read(s.player + Unit::kPosition, s.place)) {
        s.reasons.Add(units ? "no place of the hunter" : "no list of units");
        return best;
    }
    s.slinger = ReadSlinger(s.player);
    s.lastPile = Ptr(s.player + kPile);
    s.pileOnGround = PileOnGround(s.player);

    const u32 lines = std::min(Get(units + Units::kLineCount, 0u), static_cast<u32>(kLines));
    const bool all = s.key || s.now >= gNextFullLook;
    if (all) gNextFullLook = s.now + 60;
    for (u32 i = 0; i < lines; ++i) {
        const u64 line = units + Units::kFirstLine + i * u64{Units::kLineSize};
        const int count = Get(line + Units::kLineUnits, u16{0});
        const bool look = all || (gLinesSeen >> i & 1) || count > gLineUnits[i];
        gLineUnits[i] = count;
        if (!look) continue;
        UnitHead head;
        u64 unit = Ptr(line + Units::kLineTop);
        for (int n = 0; unit && n < count + 64 && s.units < 20000 && Read(unit, head); ++n, ++s.units) {
            if (const Class is = ClassOf(unit, head.table); is != kNotAmmo) {
                ++s.ammo;
                gLinesSeen |= 1u << i;
                Consider(s, {.at = unit, .state = head.state, .dropped = is == kDroppedAmmo}, best);
            }
            unit = Plausible(head.next) ? head.next : 0;
        }
    }
    return best;
}

// ---------- the action of the moment ----------
// The game's own test whether a pickup of this category may begin now, done again by reading: one of the transitions of the current action
// has to allow it.
bool GameAllows(u64 player, i32 category) {
    const auto anyBuff = [](u64 block) {
        return block && (Get(block + 0x660, u8{1}) || Get(block + 0x661, u8{1}) || Get(block + 0x662, u8{1}));
    };
    const auto free = [](i32 kind) { return kind == 8 || ((static_cast<u32>(kind) - 2) & ~6u) != 0; };
    if (Get(player + kTimingFlags, 0u) >> 5 & 1) return !anyBuff(Ptr(player + kTimingBuffs)) || free(category);

    const u64 list = Ptr(player + kTransitions);
    u64 count = 0;
    if (!list || !Read(list + 0x4E60, count) || count > 10) return false;
    for (u64 i = 0; i < count; ++i) {
        const u64 transition = Ptr(list + 0x4E10 + i * 8), owner = transition ? Ptr(transition + 0x10) : 0;
        const u64 block = owner ? Ptr(owner + kTimingBuffs) : 0;
        if (!block) continue;                              // the game itself would crash without the last one
        const i32 kind = Get(transition + 0x38, -1);
        const bool now = Get(transition + 0x3D, u8{0}) || !(Get(owner + kTimingWalk, ~0u) & 8);
        if ((kind == 8 || kind == category) && now && (!anyBuff(block) || free(kind))) return true;
    }
    return false;
}

// The game's name of the action, "WP_01::IDLE" for example. false = not readable; an action without a name is fine.
bool NameOfAction(u64 player, char (&name)[49]) {
    using namespace addr;
    Action a;
    if (!CurrentAction(player, a) || a.set < 0 || a.set > 3 || a.id < 0) return false;
    const u64 list = player + Hunter::kActions + Actions::kLists + static_cast<u64>(a.set) * Actions::kListSize, actions = Ptr(list);
    const u64 action = actions && a.id < Get(list + Actions::kListCount, 0) ? Ptr(actions + static_cast<u64>(a.id) * 8) : 0;
    const u64 text = action ? Ptr(action + Actions::kActionName) : 0;
    return text && (ReadText(text, name, sizeof name) || !Get(text, '?'));
}

// PickWhileDrawn: every action but those that use the slinger, and the game's own pickup.
bool LeavesSlingerAlone(u64 player, char (&name)[49]) {
    if (!NameOfAction(player, name)) return false;
    char upper[sizeof name];
    std::transform(std::begin(name), std::end(name), upper, [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
    for (const char* word : {"SLINGER", "CLAW", "SHOT", "BUST", "PICK", "POP"}) if (std::strstr(upper, word)) return false;
    return true;
}

// ---------- the pickup ----------
std::atomic<int> gPickups{0};                              // the menu shows it
int gByKey;
double gLastPickup = -100;
Request gRequest;                                          // not on the stack: it stays readable whatever the game keeps of it
struct { u64 player = 0, object = 0; double at = 0; } gLookAgain;     // log: half a second after a pickup

// Empty = it was picked up.
Why PickUp(const Search& s, const Object& o) {
    const u64 player = s.player, controller = player + kPickup;
    UnitHead head;
    if (!Read(o.at, head) || head.state != kActive || ClassOf(o.at, head.table) == kNotAmmo) return {"the object changed"};

    Request& request = gRequest;
    request = {.table = Exe() + kRequestTable, .object = o.at};
    gFill(o.at, &request);
    if (request.type < 0 || request.type >= kNoAmmo || request.count <= 0 || request.item != 0 || request.cannot != 0) return {"the object refused"};

    const Slinger before = ReadSlinger(player);
    if (!s.key && before.Empty() && before.saved) return {"the game keeps other ammo for you"};
    if (!before.Empty() && before.type != request.type && !before.spent) {
        if (!o.changesType) return {"other type"};
        if (!s.key && PileOnGround(player)) return {"other type"};            // that pile would go away
    }
    if (before.type == request.type && before.most - before.shots < request.count)      // this number has the skill bonus, the object's own has not
        if (const Why why = DoesNotFit(o.Pile(), s.key, PileOnGround(player))) return why;

    char action[49] = "";
    const bool allowed = !gSettings[kTiming].On() || GameAllows(player, request.category);
    if (!allowed) {
        if (!gSettings[kWhileDrawn].On()) return {"the action does not allow a pickup"};
        if (!LeavesSlingerAlone(player, action)) return {"the action uses the slinger"};
    }
    if (Get(player + kPickupState, kRunning) == kRunning) return {"a pickup is running"};

    gTarget(controller, &request);
    if (Get(player + kPickupState, -1) != 1 || Ptr(player + kPickupObject) != o.at || Ptr(player + kPickupObjectToo) != o.at)
        return {"the target was not taken"};               // the game sets state 1 back in the hunter's next step
    gBegin(controller);
    if (Get(player + kPickupState, -1) != kRunning) return {"the pickup did not begin"};
    gEnd(controller);
    if (Get(player + kPickupState, -1) != 0) {
        gCancel(controller);
        return {"the pickup did not end; cancelled, nothing loaded"};
    }
    const i32 type = Get(player + kPickupType, -1), count = Get(player + kPickupCount, 0);
    if (type < 0 || type >= kNoAmmo || count <= 0) return {"used up, but type and number are wrong; nothing loaded"};
    gLoad(player, type, count);
    const Shown shown{type, 1};
    gShow(player, &shown);

    const Slinger after = ReadSlinger(player);
    Detail("%s: picked %s @%07X at %.1f m, type %d x%d; slinger %d:%d/%d -> %d:%d/%d; object: enable %d; %s%s", s.key ? "KEY" : "AUTO",
           o.Pile() ? "a pile" : o.dropped ? "dropped ammo" : "field ammo", Short(o.at), Metres(o), type, count, before.type, before.shots,
           before.most, after.type, after.shots, after.most, Get(o.at + kEnable, -1),
           !allowed ? "PickWhileDrawn, during " : gSettings[kTiming].On() ? "the game allows a pickup now" : "the action was not looked at", action);
    return {};
}

// ---------- where and when ----------
int gStage = -2;
u64 gPlayer;
double gStageAt, gPlayerAt, gNextStageLook;
QuestWatch gQuest;
bool gQuestOver;
bool gLoadsAgain;                                          // the same stage is loaded again after a quest
double gGamePickup = -100;                                 // when the game's own pickup was last seen
constexpr double kAfterGamePickup = 1.5;                   // seconds; it loads the ammo a little after the object is used up

// The game loads the stage again in which the hunter is. The number of the stage stays the same then. For one frame the change is pending, after
// that one of the areas is not loaded, for some seconds.
bool SameStageLoads() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    const int stage = Stage();
    if (!area || stage <= 0 || stage != gStage || Get(area + addr::Area::kStageWanted, -1) != stage) return false;
    if (Get(area + addr::Area::kChangePending, u8{0})) return true;
    const int areas = Get(area + addr::Area::kAreaCount, 0);
    for (int i = 0; i < areas && i < 8; ++i) {
        const u64 one = Ptr(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8);
        if (one && !Get(one + addr::Area::kAreaLoaded, u8{1})) return true;
    }
    return false;
}

void WorkAgain(double now, const char* why) {
    gQuestOver = false;
    gStageAt = now;
    ForgetSearch();
    Detail("%s: ammo is loaded again", why);
}

// A quest is over for this mod when it is left, abandoned or returned from, and when its results begin. Alone and online the same: the goal or a
// failure alone does not end it, the hunter can still walk about until the count-down is over. After that nothing is loaded until another stage,
// another quest, or the same stage loaded again without a quest (the hunter stayed there).
void FollowQuest(double now) {
    constexpr int kCountDown = 4;                          // QuestState::phase: 4 = the count-down after the end; the results come after it
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        const char* what = nullptr;
        switch (e) {
        case QuestEvent::Entered: what = "entered"; break;
        case QuestEvent::GoalReached: what = "goal reached"; break;
        case QuestEvent::Failed: what = "failed"; break;
        case QuestEvent::Abandoned: what = "abandoned"; break;
        case QuestEvent::Returned: what = "returned"; break;
        case QuestEvent::Left: what = "left"; break;
        default: continue;
        }
        const bool early = e == QuestEvent::GoalReached || e == QuestEvent::Failed;
        const bool over = e != QuestEvent::Entered && !early;
        gQuestOver |= over;
        Detail("quest %d %s%s", gQuest.id, what, over ? ": nothing more is loaded here" : early ? ": the mod goes on until the results" : "");
        if (e == QuestEvent::Entered && gQuestOver) WorkAgain(now, "a new quest");
    }

    QuestState quest;
    const bool known = GetQuest(quest);
    if (!gQuestOver && known && quest.state > addr::Quest::Running && quest.phase > kCountDown) {
        gQuestOver = true;
        Detail("quest %d: the results begin: nothing more is loaded here", quest.id);
    }
    if (!gQuestOver && !gLoadsAgain) return;
    const bool loads = SameStageLoads();
    if (gQuestOver && loads && known && quest.state <= addr::Quest::Accepted) {
        gLoadsAgain = true;
        WorkAgain(now, "the same stage is loaded again after the quest");
    }
    if (loads && gLoadsAgain) gStageAt = now;              // the wait of SettleSeconds begins when it is loaded
    else if (now - gStageAt >= gSettings[kSettle].value) gLoadsAgain = false;
}

void FollowStage(u64 player, double now) {
    if (now >= gNextStageLook) {
        gNextStageLook = now + 0.25;
        if (const int stage = Stage(); stage != gStage) {
            Detail("stage %d -> %d%s", gStage, stage, stage > 0 && !InTown() && !gField[std::min(stage, 999)] ? " (not in FieldStages)" : "");
            gStage = stage;
            gStageAt = now;
            gQuestOver = false;
            ForgetSearch();
        }
    }
    if (player == gPlayer) return;
    gPlayer = player;
    gPlayerAt = now;
    ForgetSearch();
}

// The hunter is in a quest or an expedition, and nothing is being loaded.
Why NotInField() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    if (StageChanging() || Get(area + addr::Area::kToTitle, u8{1}) || Get(area + addr::Area::kJump, u64{1}))
        return {"the stage is about to change", true};
    if (InTown()) return {"in town"};
    const int stage = Stage();
    if (stage < 0 || stage >= static_cast<int>(std::size(gField)) || !gField[stage]) return {"not a stage of FieldStages"};
    if (!StageLoaded()) return {"the stage is still loading", true};
    return {};
}

Why NotNow(u64 player, double now) {
    if (!player) return {"no hunter", true};
    if (!Alive(player) || Ptr(player + kPickupOwner) != player) return {"the hunter is not ready", true};
    if (gQuestOver) return {"the quest is over", true};
    if (const Why why = NotInField()) return why;
    const double settle = gSettings[kSettle].value;
    if (now - gStageAt < settle || now - gPlayerAt < settle) return {"just arrived"};

    // the game's own conditions for a pickup
    const u64 players = Singleton(addr::kSPlayerPtr);
    if (!players || !(Get(players + 0xB008, 1.0f) <= 0) || (Get(player + kBlocked, ~0u) & 0x7000)) return {"the game blocks pickups", true};
    if (InputLocked()) return {"a menu is open", true};
    float health, most;
    if (!HealthOf(player, false, health, most) || !(health > 0)) return {"the hunter is down", true};
    if (now - gGamePickup < kAfterGamePickup) return {"the game's own pickup runs or just ran", true};
    if (now - gLastPickup < gSettings[kPause].value) return {"too soon after the last pickup"};
    return {};
}

// ---------- chat lines ----------
constexpr const char* kCannotEn =
    "[Slinger Auto Load] Cannot start (stays off): another mod changed a game function it needs. See SlingerAutoLoad.log.";
constexpr const char* kCannotJa =
    "【スリンガー自動装填】動けません（切のまま）：呼ぶ処理がほかの MOD に書き換えられています。わけは SlingerAutoLoad.log に書いてあります";

void Say(const char* en, const char* ja) {
    if (!gSettings[kMessages].On()) return;
    const char* const from = gLanguage + std::strspn(gLanguage, " \t");
    ChatMessage(!_strnicmp(from, "ja", 2) && !from[2 + std::strspn(from + 2, " \t")] ? ja : en);
}

bool gWasOn;
void TakeEnabled() {
    const bool on = gSettings[kEnabled].On();
    if (on == gWasOn) return;
    gWasOn = on;
    ForgetSearch();
    Detail("automatic pickup %s", on ? "ON" : "OFF");
    if (!on) return Say("[Slinger Auto Load] Auto pickup: OFF", "【スリンガー自動装填】自動で拾う：切");
    char en[96], ja[96];
    const double range = std::floor(gSettings[kRange].value * 10 + 0.5) / 10;
    std::snprintf(en, sizeof en, "[Slinger Auto Load] Auto pickup: ON (within %g m)", range);
    std::snprintf(ja, sizeof ja, "【スリンガー自動装填】自動で拾う：入（%g m 以内）", range);
    Say(en, ja);
}

// ---------- when the game's code is not the expected one ----------
std::atomic<bool> gBroken{false};

// Nothing is loaded then. The player is told once in the chat: some seconds after arriving in a quest or an expedition, or when the key is
// pressed. After that the mod stops for good.
void TellBroken(double now) {
    static double since = -1;
    const bool key = KeyPressed(gSettings[kToggleKey].I());
    if (key && gSettings[kEnabled].On()) {                 // it can still be switched off for the next start, but not on
        gSettings[kEnabled].value = 0;
        SettingChanged();
    } else if (!key) {
        if (!gSettings[kEnabled].On() || !gSettings[kMessages].On()) return;
        if (NotInField()) since = -1;
        else if (since < 0) since = now;
        if (since < 0 || now - since < gSettings[kSettle].value) return;
    }
    Say(kCannotEn, kCannotJa);
    StopWorking("a function of the game is not the expected one; another mod may have changed it");
}

// ---------- every frame ----------
Tally gReasons;                                            // for the summary in the log
int gSearches, gFound, gFailed;
double gSearchSeconds, gNextSummary;

void Summary(double now) {
    if (now < gNextSummary) return;
    gNextSummary = now + 30;
    if (gDetail && (gSearches || gReasons.of[0].text)) {
        char reasons[700];
        gReasons.Write(reasons, sizeof reasons);
        Detail("last 30 s: %d searches (%.2f ms each), %d found, %d of them not picked; picked since the start %d (%d with the key); "
               "not done: %s", gSearches, gSearches ? gSearchSeconds * 1000 / gSearches : 0.0, gFound, gFailed, gPickups.load(), gByKey, reasons);
    }
    gReasons = {};
    gSearches = gFound = gFailed = 0;
    gSearchSeconds = 0;
}

void LookAgain(u64 player, double now) {
    if (!gLookAgain.object || now < gLookAgain.at) return;
    if (player && player == gLookAgain.player) {
        const Slinger s = ReadSlinger(player);
        Detail("  half a second later: slinger %d:%d/%d, object @%07X enable %d", s.type, s.shots, s.most, Short(gLookAgain.object),
               Get(gLookAgain.object + kEnable, -1));
    }
    gLookAgain.object = 0;
}

void Work(u64 player, bool key, double now) {
    if (const Why why = NotNow(player, now)) {
        if (key) Detail("KEY: nothing done: %s (stage %d)", why.text, gStage);
        else if (why.tell) gReasons.Add(why.text);
        return;
    }
    Search s{.player = player, .key = key, .now = now};
    const double begin = Seconds();
    const Object o = Find(s);
    ++gSearches;
    gSearchSeconds += Seconds() - begin;
    if (key) {
        char reasons[500];
        s.reasons.Write(reasons, sizeof reasons);
        Detail("KEY: %d units, %d ammo objects, %d in range; left out: %s; slinger %d:%d/%d%s%s", s.units, s.ammo, s.inRange, reasons, s.slinger.type,
               s.slinger.shots, s.slinger.most, s.slinger.spent ? ", as good as empty" : "", s.slinger.saved ? ", other ammo saved" : "");
    }
    if (!o.at) {
        if (key) Detail("KEY: no ammo to pick up");
        gReasons.Add(s.reasons);
        return;
    }
    ++gFound;
    if (const Why why = PickUp(s, o)) {
        ++gFailed;
        if (key) Detail("KEY: not picked: %s", why.text);
        else gReasons.Add(why.text);
        Remember(o.at, why.noRoom ? now : now - (kNotAgain - 1));              // the same object again after about a second
        return;
    }
    Remember(o.at, now);
    gLastPickup = now;
    ++gPickups;
    gByKey += key;
    gLookAgain = {player, o.at, now + 0.5};
}

void Tick() {
    static double nextSearch;
    const double now = Seconds();
    if (gBroken) return TellBroken(now);
    if (KeyPressed(gSettings[kToggleKey].I())) {
        gSettings[kEnabled].value = !gSettings[kEnabled].On();
        SettingChanged();
        TakeEnabled();
    }
    const bool key = KeyPressed(gSettings[kPickupKey].I());

    const u64 player = MainPlayer();
    FollowQuest(now);
    FollowStage(player, now);
    LookAgain(player, now);
    for (u64 i = 0; player && i < 5; ++i) if (Get(player + kPickupStates + i * 4, 0) == kRunning) gGamePickup = now;
    if (!key && (!gSettings[kEnabled].On() || now < nextSearch)) return;
    nextSearch = now + gSettings[kScan].value;
    Work(player, key, now);
    Summary(now);
}

// ---------- the mod ----------
void State(char* to, int size, bool ja) {
    if (gBroken)
        std::snprintf(to, static_cast<std::size_t>(size), "%s", ja ? "動けません。呼ぶ処理が、ほかの MOD に書き換えられています。" :
                      "It cannot work: another mod changed a game function it needs.");
    else std::snprintf(to, static_cast<std::size_t>(size), ja ? "この起動で込めた回数：%d" : "Ammo loaded since the game was started: %d", gPickups.load());
}

void Changed() {
    ReadStages();
    ReadTypes();
    if (gFill && !gBroken) TakeEnabled();
}

template <class F> bool Take(F& function, const addr::Code& code, const char* name) { return (function = GameFunction<F>(code, name)) != nullptr; }

bool RequestAsExpected() {
    unsigned char code[sizeof kReturnTwo];
    if (Get(Exe() + kRequestTable + 8, u64{0}) == Exe() + kRequestKind && Read(Exe() + kRequestKind, code) &&
        !std::memcmp(code, kReturnTwo, sizeof code))
        return true;
    Log("the game's class for a pickup request (exe+0x%llX) is not the expected one", static_cast<unsigned long long>(kRequestTable));
    return false;
}

bool Start() {
    gWasOn = gSettings[kEnabled].On();
    bool good = Take(gFill, kFill, "filling in a pickup request");
    good &= Take(gTarget, kTarget, "target of a pickup");
    good &= Take(gBegin, kBegin, "begin of a pickup");
    good &= Take(gEnd, kEnd, "end of a pickup");
    good &= Take(gCancel, kCancel, "cancelling a pickup");
    good &= Take(gLoad, kLoad, "loading the slinger");
    good &= Take(gShow, kShow, "showing the ammo on the slinger");
    good &= RequestAsExpected();
    gBroken = !good;
    return good || gSettings[kMessages].On();              // with messages: Tick tells the player and stops then
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "SlingerAutoLoad", .version = MOD_VERSION, .splDll = "SlingerAutoLoad.dll",
    .titleEn = "Slinger Auto Load", .titleJa = "スリンガー自動装てん",
    .aboutEn = "Picks up Slinger ammo near you by itself.", .aboutJa = "近くのスリンガーの弾を、自動で拾います。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = nullptr, .changedWhileOff = true};
