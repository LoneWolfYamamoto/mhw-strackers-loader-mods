// Quest End Auto (QuestEndAuto), the version for Stracker's Loader.
//
// Goes through the reward screen after a quest without a button press. It only does what the player's own button press would do, with the
// game's own functions. The screen itself gives the zenny, the points and everything else, and its state is never written from here.
//
// What is done in each state of the screen (the game's object uGUIReward):
//   2, 5, 9     the pages with items, Palico items and appraised items. When it is proven that everything fits into the item box: the game's
//               "send all", confirmed. The list must be empty afterwards; if it is not, nothing more is done on this reward screen.
//               When something does not fit and "SellOverflow" is on: what fits is taken with the same calls that "send all" makes, without
//               its message, and the rest is sold on a later frame with the game's own "sell", confirmed. It is sold only when each entry
//               left is a normal item, has no room in the box by the game's own count and has a price. Otherwise the page stays with the
//               player, also when a question or a message opened on the page before.
//   3, 6, 10    the page is empty: "decide", once.
//   8           "decide" once, which starts the appraisal.
//   0xC - 0x2D  zenny, points, gauges, notices: the limit of the last wait becomes 0, as when "decide" is pressed then.
//   0x10, 0x11  the gauges of the hunter and master rank points: the step of the filling becomes what is missing, so that the game's own code
//               reaches the end with its next step. The points were given before; the rank-up is still shown.
//   0x2E, 0x33  the result list and the page of a multiplayer hunt: the game's "next", once.
//
// Before something is called: the screen is shown, open and has the input; its state and the end of the page's animation are some frames and
// milliseconds old; the game's window with the item list is closed; no window, question or message is open or about to open. At most one
// action is done per frame, all in the per-frame call.
//
// When the mod meets a reward screen in the middle (it was switched on there, or the game stood still for more than 2 seconds), it leaves
// the pages with items to the player, because it cannot know what happened on them. A page or a screen that was given up stays given up as
// long as the screen is open, also when the mod is switched off and on again.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
#define INI_SWITCH(name, english, japanese, helpEnglish) \
    {.section = "Settings", .key = name, .flags = kIniOnly, .value = 1, .en = english, .ja = japanese, .helpEn = helpEnglish}

void State(char* to, int size, bool ja);
const char* SellingIsOff(bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "SendAllToBox", .value = 1, .en = "Send rewards to the box", .ja = "報酬をボックスへ送る",
     .helpEn = "All at once, and only when everything fits.", .helpJa = "全部入るときだけ、まとめて送ります。"},
    {.section = "Settings", .key = "SellOverflow", .flags = kSub, .value = 1, .en = "Sell what does not fit", .ja = "入りきらない分は売る",
     .helpEn = "At the game's normal price.", .helpJa = "ゲームのいつもの値段で売ります。",
     .iniHelp = "At the game's normal price. Works only while the rewards are sent to the box.", .grey = SellingIsOff},
    {.section = "Settings", .key = "SkipResults", .flags = kMenuOnly, .value = 1, .en = "Skip result screens", .ja = "結果の画面を進める",
     .helpEn = "Zenny, the HR and MR gauges, the result list and the multiplayer contribution page.",
     .helpJa = "ゼニー、HR と MR のゲージ、結果の一覧、マルチプレイの貢献の画面です。"},

    INI_SWITCH("SkipMoneyScreens", "Skip the zenny screens", "ゼニーなどの画面を進める",
               "Ends the last wait of the zenny, research point, gauge and notice screens, and moves on from the result list."),
    INI_SWITCH("SkipContribution", "Skip the contribution page", "貢献の画面を進める", "Moves on from the contribution page of a multiplayer hunt."),
    INI_SWITCH("FastForwardGauges", "Fill the gauges at once", "ゲージを一度に伸ばす", "Fills the HR and MR gauges at once. A rank-up is still shown."),
    {.section = "Settings", .key = "StableFrames", .kind = Kind::Int, .flags = kIniOnly, .value = 12, .low = 1, .high = 600,
     .en = "Wait in frames", .ja = "待つコマ数", .helpEn = "Frames for which a page must stay as it is before the mod acts."},
    {.section = "Settings", .key = "StableMs", .kind = Kind::Int, .flags = kIniOnly, .value = 200, .low = 0, .high = 10000,
     .en = "Wait in milliseconds", .ja = "待つミリ秒", .helpEn = "Milliseconds for which it must stay so too."},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
};
enum { kEnabled, kSendAllToBox, kSellOverflow, kSkipResults, kSkipMoney, kSkipContribution, kFastGauges, kStableFrames, kStableMs, kStateLine,
       kSettingCount };
static_assert(std::size(gSettings) == kSettingCount);
bool On(int which) { return gSettings[which].On(); }

bool gCanSell, gCanFill;
std::atomic<bool> gChecked;              // the mod works, and the two above are known

const char* SellingIsOff(bool ja) {      // why the row is grey, null = it is not
    if (gChecked && !gCanSell)
        return ja ? "起動のときの確かめで、この働きは使えませんでした。" : "Not usable in this game start: its startup check failed.";
    return On(kSendAllToBox) ? nullptr : "";
}

// The menu has one box for three settings of the ini file. What cannot be used in this start of the game does not count and stays as it is.
void Changed() {
    static double shown = 1;
    Setting& box = gSettings[kSkipResults];
    const int parts[] = {kSkipMoney, kSkipContribution, kFastGauges}, count = gChecked && !gCanFill ? 2 : 3;
    if (box.value != shown) {            // a click, or "Reset to default"
        for (int i = 0; i < count; ++i) gSettings[parts[i]].value = box.value;
        SettingChanged();
    }
    int on = 0;
    for (int i = 0; i < count; ++i) on += On(parts[i]);
    box.value = shown = on == count ? 1 : on ? kSome : 0;
}

// ---------- the game's code ----------
constexpr u64 kRewardTable = 0x347E8D8, kListWindowTable = 0x2FAD8F0;         // method tables: the reward screen, the window with the item list
constexpr u64 kSendAllTable = 0x347FF48, kSellTable = 0x347FF78;              // of the answers to "send all" and to "sell"
constexpr u64 kUpdate = 0x1EB62C0, kSendAll = 0x1E93390, kDecide = 0x1E94060, kNext = 0x1EACE10, kRoomFor = 0x1897090, kCategoryOf = 0x1897610;
constexpr u64 kSell = 0x1E93290, kTakeOne = 0x1EAA730, kAfterTaking = 0x1EAA000, kIsSpecial = 0x1898020, kPriceOf = 0x1897800, kAddZenny = 0x1349990;
constexpr u64 kAnimationOf = 0x49F570, kHrFill = 0x1EA6343, kMrFill = 0x1EA7663, kHrCall = 0x1EB7176, kMrCall = 0x1EB7183;

struct Bytes { const char* name; u64 rva; const char* hex; };
struct Sum { const char* name; u64 rva; u32 size; u64 sum; };                 // FNV-1a, 64 bits, of a longer piece of code
struct Pointer { const char* name; u64 rva, target; };                        // a place in a table that must hold exe + target
struct Jump { const char* name; u64 rva; u32 target; };
struct CallSite { const char* name; u64 rva, target; };

// All of these must be as expected, or the mod does nothing. A function that another mod has hooked counts as different, too.
constexpr Bytes kCode[] = {
    {"send all", kSendAll, "48 8B C4 53 48 81 EC D0 00 00 00 41 83 38 00"},
    {"decide", kDecide, "40 53 48 83 EC 40 8B 81 F0 28 00 00 48 8B D9 83 C0 FE 83 F8 08"},
    {"next", kNext, "40 57 48 83 EC 30 8B 81 F0 28 00 00 48 8B F9 83 F8 3C"},
    {"room in the box", kRoomFor, "89 4C 24 08 53 55 57 41 56 48 83 EC 38 8B DA E8 6C 05 00 00"},
    {"category of an item", kCategoryOf, "40 53 48 83 EC 20 8B D9 85 C9 74 30 83 F9 FF 74 2B"},
    {"update of the reward screen", kUpdate, "40 57 48 81 EC 50 01 00 00 80 B9 FC 28 00 00 00"},
    {"animation of a screen", kAnimationOf, "48 8B 81 E0 02 00 00 C3"},
};
constexpr Sum kAnimationOver[] = {{"end of an animation", 0x2353C00, 140, 0x533BCAD8FE080023}};         // AnimationNow makes the same test
constexpr Pointer kTables[] = {
    {"reward screen: update", kRewardTable + 0x288, kUpdate},
    {"reward screen: class", kRewardTable + 0x20, 0x1E99CF0},
    {"send all: answer", kSendAllTable + 0x10, kSendAll},
    {"list window: class", kListWindowTable + 0x20, 0x556520},
    {"reward screen: animation", kRewardTable + 0x1D8, kAnimationOf},
};

// When one of these differs, only the selling is off.
constexpr Bytes kSellCode[] = {
    {"sell", kSell, "41 57 48 83 EC 30 41 83 38 00 4C 8B F9 0F 85"},
    {"take one", kTakeOne, "40 53 55 56 57 48 83 EC 28 48 8B 7C 24 78 4C 89"},
    {"after taking", kAfterTaking, "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 48"},
    {"special item", kIsSpecial, "48 83 EC 28 85 C9 74 2F 83 F9 FF 74 2A 48 8B 05"},
    {"price", kPriceOf, "48 83 EC 28 8B D1 48 8B 0D F3 A7 77 03 48 85 C9"},
    {"zenny", kAddZenny, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48"},
};
constexpr CallSite kSellCalls[] = {
    {"send all calls take one", 0x1E93419, kTakeOne},   {"send all calls after taking", 0x1E93444, kAfterTaking},
    {"sell calls special item", 0x1E932D6, kIsSpecial}, {"sell calls price", 0x1E932E4, kPriceOf},
    {"sell calls zenny", 0x1E93337, kAddZenny},         {"sell calls next", 0x1E93340, kNext},
};
constexpr Pointer kSellTables[] = {{"sell: answer", kSellTable + 0x10, kSell}};

// When one of these differs, only the gauges are left as they are.
constexpr Sum kGaugeFill[] = {{"filling of the HR gauge", kHrFill, 259, 0xE5B97F77D68CD8C2},
                              {"filling of the MR gauge", kMrFill, 260, 0x5D80318BE22CCAB4}};
constexpr Bytes kGaugeCode[] = {
    {"HR gauge", 0x1EA6060, "4C 8B DC 49 89 5B 10 49 89 6B 18 57 48 81 EC A0 00 00 00 8B 81 F4 28 00 00 48 8B D9"},
    {"MR gauge", 0x1EA7380, "4C 8B DC 49 89 5B 10 49 89 6B 18 57 48 81 EC A0 00 00 00 8B 81 F4 28 00 00 48 8B D9"},
    {"call of the HR gauge", kHrCall, "48 8B CF E8 E2 EE FE FF"},
    {"call of the MR gauge", kMrCall, "48 8B CF E8 F5 01 FF FF"},
    {"save data in use", 0x1B8DBB0, "48 63 81 A0 00 00 00 48 69 C0 00 CC 26 00 48 03 81 A8 00 00 00 C3"},
};
constexpr u64 kUpdateJumps = 0x1EB8E5C, kHrJumps = 0x1EA6954, kMrJumps = 0x1EA7CA4;
constexpr Jump kGaugeJumps[] = {
    {"state 0x10", kUpdateJumps + 0x10 * 4, kHrCall}, {"state 0x11", kUpdateJumps + 0x11 * 4, kMrCall},
    {"step 4 of the HR gauge", kHrJumps + 4 * 4, kHrFill}, {"step 4 of the MR gauge", kMrJumps + 4 * 4, kMrFill},
};

bool AsExpected(const Bytes& b) {
    u8 want[32], now[32];
    std::size_t n = 0;
    for (const char* p = b.hex; *p && n < sizeof want; ++n) {
        char* end;
        want[n] = static_cast<u8>(std::strtoul(p, &end, 16));
        p = end;
    }
    return Read(Exe() + b.rva, now, n) && !std::memcmp(now, want, n);
}
bool AsExpected(const Sum& s) {
    u8 now[260];
    if (s.size > sizeof now || !Read(Exe() + s.rva, now, s.size)) return false;
    u64 sum = 0xCBF29CE484222325;
    for (u32 i = 0; i < s.size; ++i) sum = (sum ^ now[i]) * 0x100000001B3;
    return sum == s.sum;
}
bool AsExpected(const Pointer& p) {
    u64 now;
    return Read(Exe() + p.rva, now) && now == Exe() + p.target;
}
bool AsExpected(const Jump& j) {
    u32 now;
    return Read(Exe() + j.rva, now) && now == j.target;
}
bool AsExpected(const CallSite& c) {
    u8 code;
    i32 distance;
    return Read(Exe() + c.rva, code) && Read(Exe() + c.rva + 1, distance) && code == 0xE8 && c.rva + 5 + static_cast<u64>(i64{distance}) == c.target;
}
template <class T, std::size_t N> bool AllAsExpected(const T (&list)[N]) {
    bool good = true;
    for (const T& t : list) {
        if (AsExpected(t)) continue;
        Log("the game's code at exe+0x%llX (%s) is not the expected one", static_cast<unsigned long long>(t.rva), t.name);
        good = false;
    }
    return good;
}
bool SellOn() { return gCanSell && On(kSellOverflow); }

template <class R, class... A> R Call(u64 rva, A... a) { return reinterpret_cast<R (*)(A...)>(Exe() + rva)(a...); }
u32 RoomFor(u32 id) { return static_cast<u32>(Call<u64>(kRoomFor, static_cast<i32>(id), 1)); }          // in the item box
i32 CategoryOf(u32 id) { return Call<i32>(kCategoryOf, static_cast<i32>(id)); }
bool IsSpecial(u32 id) { return (Call<u64>(kIsSpecial, static_cast<i32>(id)) & 0xFF) != 0; }            // the game keeps these elsewhere
i32 PriceOf(u32 id) { return Call<i32>(kPriceOf, static_cast<i32>(id)); }

template <class T> T Get(u64 address) {  // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

// ---------- places in the reward screen ----------
constexpr u64 kAlive = 0x0C, kPhase = 0x1D04, kFlags = 0x2298, kInputFlags = 0x229C, kFocus1 = 0x22C1, kFocus2 = 0x22C2;       // of every screen
constexpr u64 kState = 0x28F0, kSub = 0x28F4, kHidden = 0x28FC, kPerPage = 0x2A4C, kPage = 0x2A68, kPages = 0x2A6C, kOffered = 0x21AF8;
constexpr u64 kElapsed = 0x16C80, kLimit = 0x16C84, kZenny = 0x17604, kPoints = 0x17678, kHr = 0x17738, kMr = 0x177C8;
constexpr u64 kStep = 0x17600;                                                // what the filling of a gauge adds each time
constexpr u64 kGridCells = 0x1D8;                                             // of the object that shows a page

constexpr u32 kMaxEntries = 1000;
struct Page { const char* name; u64 list; u32 count; u64 grid; u32 type; };
constexpr Page kItems{"items", 0x2A70, 1000, 0x2A08, 0}, kPalico{"Palico items", 0xC6B8, 40, 0x2A10, 1};
constexpr Page kAppraised{"appraised items", 0xCCF8, 1000, 0x2A18, 2};
bool IsItemPage(i32 state) { return state == 2 || state == 5 || state == 9; }
bool IsEmptyPage(i32 state) { return state == 3 || state == 6 || state == 10; }
const Page& PageOf(i32 state) { return state == 2 ? kItems : state == 5 ? kPalico : kAppraised; }

struct Gauge { const char* name; u64 shown, next, save; };                    // points shown, the next level, and the points in the save data
constexpr Gauge kHrGauge{"HR", 0x17750, 0x17748, 0x9C}, kMrGauge{"MR", 0x177E0, 0x177D8, 0xD8};
constexpr u32 kMostPoints = 99'999'999;

struct Snap {                            // the reward screen in this frame
    i32 state = 0, sub = 0, phase = 0, perPage = 0, page = 0, pages = 0, zenny = 0, points = 0, hr = 0, mr = 0;
    u32 inputFlags = 0;
    u8 hidden = 0, focus1 = 0, focus2 = 0, offered = 0;
    float elapsed = 0, limit = 0;

    bool HasFocus() const { return ((inputFlags >> 10) & 1) == 0 && (focus1 || focus2); }
    bool MoneyScreen() const { return state >= 0xC && state <= 0x2D; }
};
bool ReadSnap(u64 gui, Snap& s) {
    s = {};
    if (!Read(gui + kState, s.state) || !Read(gui + kSub, s.sub) || !Read(gui + kHidden, s.hidden) || !Read(gui + kPhase, s.phase) ||
        !Read(gui + kInputFlags, s.inputFlags) || !Read(gui + kFocus1, s.focus1) || !Read(gui + kFocus2, s.focus2) || !Read(gui + kLimit, s.limit) ||
        !Read(gui + kOffered, s.offered)) return false;
    s.perPage = Get<i32>(gui + kPerPage);
    s.page = Get<i32>(gui + kPage);
    s.pages = Get<i32>(gui + kPages);
    s.elapsed = Get<float>(gui + kElapsed);
    s.zenny = Get<i32>(gui + kZenny);
    s.points = Get<i32>(gui + kPoints);
    s.hr = Get<i32>(gui + kHr);
    s.mr = Get<i32>(gui + kMr);
    return true;
}

// ---------- save data ----------
u64 SaveData() {                         // of the hunter in use, 0 = cannot be read
    const u64 user = Singleton(addr::kSUserDataPtr), data = user ? Ptr(user + addr::Save::kData) : 0;
    i32 slot;
    return data && Read(user + addr::Save::kSlot, slot) && slot >= 0 && slot <= 2 ? data + static_cast<u32>(slot) * addr::Save::kSlotSize : 0;
}
constexpr u64 kSavedZenny = 0x94;
struct Wealth {                          // only for the log
    bool known = false;
    i32 zenny = 0, points = 0, hr = 0, mr = 0;
    bool operator==(const Wealth&) const = default;
};
Wealth ReadWealth() {
    Wealth w;
    const u64 save = SaveData();
    w.known = save && Read(save + kSavedZenny, w.zenny) && Read(save + 0x98, w.points) && Read(save + kHrGauge.save, w.hr) &&
              Read(save + kMrGauge.save, w.mr);
    return w;
}

// ---------- the item box ----------
struct BoxPart { i32 category; u32 at, slots; };
constexpr BoxPart kBox[] = {{0, 0x38A08, 200}, {1, 0x39688, 200}, {2, 0x3A308, 1250}, {6, 0x3F128, 500}};
constexpr int kParts = static_cast<int>(std::size(kBox));
struct Slot { u64 a; u32 id; i32 count; };
static_assert(sizeof(Slot) == 0x10);

class BoxCopy {                          // each part is read when it is asked for the first time
public:
    void Forget() { std::fill(std::begin(read_), std::end(read_), false); }
    const Slot* Part(int part) {         // null = cannot be read
        if (!read_[part]) {
            const u64 save = SaveData();
            read_[part] = save && Read(save + kBox[part].at, slots_[part], kBox[part].slots * sizeof(Slot));
        }
        return read_[part] ? slots_[part] : nullptr;
    }
private:
    Slot slots_[kParts][1250];
    bool read_[kParts] = {};
} gBox;

int PartOf(i32 category) {               // -1 = has no place in the item box
    for (int i = 0; i < kParts; ++i) if (kBox[i].category == category) return i;
    return -1;
}

// ---------- the list of a page ----------
struct Entry { u32 index, id; i32 count; };
struct Entries { int count = 0; Entry of[kMaxEntries]; } gEntries, gLeft;     // before and after an action

bool ReadList(u64 list, u32 count, Entries& to) {
    struct Raw { u8 a[0x10]; u32 id; i32 count; u8 b[0x10]; };
    static_assert(sizeof(Raw) == 0x28);
    static Raw raw[kMaxEntries];
    to.count = 0;
    if (!Read(list, raw, count * sizeof(Raw))) return false;
    for (u32 i = 0; i < count; ++i) if (raw[i].id) to.of[to.count++] = {i, raw[i].id, raw[i].count};
    return true;
}
i64 ItemsIn(const Entries& e) {
    i64 n = 0;
    for (int i = 0; i < e.count; ++i) n += e.of[i].count;
    return n;
}
bool Usable(const Entry& e) { return e.id != 0xFFFFFFFF && e.count > 0 && e.count <= 9999; }

struct Kind { u32 id; i32 part; i64 need, before, after; };                   // an item of the list; before and after: in the box, -1 = unknown
struct Kinds { int count = 0; Kind of[kMaxEntries]; } gKinds;

void FillKinds(const Entries& e) {
    gKinds.count = 0;
    for (int i = 0; i < e.count; ++i) {
        int k = 0;
        while (k < gKinds.count && gKinds.of[k].id != e.of[i].id) ++k;
        if (k == gKinds.count) gKinds.of[gKinds.count++] = {e.of[i].id, -1, 0, -1, -1};
        gKinds.of[k].need += e.of[i].count;
    }
}

i64 InBox(const Kind& k) {               // -1 = unknown
    const Slot* slots = k.part >= 0 ? gBox.Part(k.part) : nullptr;
    if (!slots) return -1;
    i64 n = 0;
    for (u32 i = 0; i < kBox[k.part].slots; ++i) if (slots[i].id == k.id) n += slots[i].count;
    return n;
}

// ---------- what is known about the screen that is open ----------
enum class Animation { Unknown, Plays, Over };
struct Screen {
    u64 gui = 0;                         // 0 = none
    i32 quest = 0;
    i64 sinceFrame = 0, sinceMs = 0;
    i32 state = -1, sub = -1, firstState = -1;
    i64 stateFrame = 0, stateMs = 0;
    int stable = 0;                      // frames since the state changed
    bool seen = false;                   // its first state is known
    bool stopped = false;                // nothing more is done on this screen
    bool midway = false;                 // first seen in state 2 or later: the pages with items stay with the player
    int leftPage = -1;                   // the state of a page that stays with the player from before
    bool appraised = false, acted = false;           // done once per screen, once per state
    i64 checkFrame = 0;                  // the page is looked at again in this frame
    bool asked = false, askedBefore = false;         // a question or a message opened on this page; one was open in the last frame
    Animation animation = Animation::Unknown;
    int animationOver = 0;               // frames in a row
    i64 animationMs = 0;
    int timerWrites = 0, stepWrites = 0, actions = 0;
    u64 lastWait = 0, told[8] = {};      // sums of texts that are in the log already
    int toldCount = 0;
    Wealth atStart, wealth;
    Snap last;
} gScreen;

struct HandsOff {                        // a screen or a page that was given up. Kept while the mod is off
    u64 gui = 0;                         // 0 = none
    i32 quest = 0;
    int page = 0;                        // the state of the page; kWhole = the whole screen
} gHandsOff;
constexpr int kWhole = -1;

i64 gFrame, gNow, gLastTick;             // frames and milliseconds
constexpr i64 kGap = 2000;               // milliseconds without a tick after which the screen counts as another one
constexpr i64 kNever = LLONG_MAX;

// ---------- log ----------
u64 SumOf(const char* text) {
    u64 sum = 0xCBF29CE484222325;
    for (; *text; ++text) sum = (sum ^ static_cast<u8>(*text)) * 0x100000001B3;
    return sum;
}

// Something the player may want to know: why a page stays on the screen. Always in the log, once per page.
__attribute__((format(printf, 1, 2))) void Tell(const char* format, ...) {
    char text[400];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    const u64 sum = SumOf(text);
    for (int i = 0; i < gScreen.toldCount; ++i) if (gScreen.told[i] == sum) return;
    if (gScreen.toldCount == static_cast<int>(std::size(gScreen.told))) return;
    gScreen.told[gScreen.toldCount++] = sum;
    Log("state 0x%02X: %s", gScreen.state, text);
}

class List {                             // a long list, in as many lines as it needs
public:
    explicit List(const char* what) : what_(what) {}
    ~List() { Out(); }
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        if (!gDetail.load(std::memory_order_relaxed)) return;
        if (length_ > static_cast<int>(sizeof text_) - 100) Out();
        va_list args;
        va_start(args, format);
        length_ += std::vsnprintf(text_ + length_, sizeof text_ - static_cast<std::size_t>(length_), format, args);
        va_end(args);
        length_ = std::min(length_, static_cast<int>(sizeof text_) - 1);
    }
private:
    void Out() {
        if (length_) Detail("  %s: %s", what_, text_);
        length_ = 0;
    }
    const char* what_;
    char text_[800];
    int length_ = 0;
};
void WriteEntries(const char* what, const Entries& e) {
    List list(what);
    for (int i = 0; i < e.count; ++i) list.Add("%s#%u id %u x%d", i ? ", " : "", e.of[i].index, e.of[i].id, e.of[i].count);
}

// The box is counted before and after an action, and again half a second later (only with WriteLog).
i64 gCountAgain;                         // milliseconds, 0 = no
void CountAgain() {
    if (!gCountAgain) return;
    gCountAgain = 0;
    gBox.Forget();
    int less = 0, known = 0;
    for (int i = 0; i < gKinds.count; ++i) {
        const Kind& k = gKinds.of[i];
        if (k.after < 0) continue;
        ++known;
        less += InBox(k) < k.after;
    }
    Detail("  counted again: %d of these %d kinds are in the box in at least the same number", known - less, known);
}
void CountBefore() {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    gBox.Forget();
    for (int i = 0; i < gKinds.count; ++i) {
        Kind& k = gKinds.of[i];
        if (k.part < 0) k.part = PartOf(CategoryOf(k.id));
        k.before = InBox(k);
    }
}
void CountAfter() {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    gBox.Forget();
    List list("in the box");
    for (int i = 0; i < gKinds.count; ++i) {
        Kind& k = gKinds.of[i];
        k.after = InBox(k);
        if (k.before < 0 || k.after < 0) list.Add("%sid %u ?", i ? ", " : "", k.id);
        else
            list.Add("%sid %u %lld -> %lld%s", i ? ", " : "", k.id, k.before, k.after,
                     k.after - k.before == k.need ? "" : " (not all)");
    }
    gCountAgain = gNow + 500;
}

// ---------- giving up ----------
void KeepHandsOff(int page) {
    if (gHandsOff.gui == gScreen.gui && gHandsOff.quest == gScreen.quest && gHandsOff.page == kWhole) return;
    gHandsOff = {gScreen.gui, gScreen.quest, page};
}

#define LEAVE_PAGE(...) do { gScreen.checkFrame = kNever; Tell(__VA_ARGS__); KeepHandsOff(gScreen.state); } while (0)

// Items are left where none may be left: nothing more on this screen.
void StopHere(const char* page, const char* after, bool read) {
    gScreen.stopped = true;
    KeepHandsOff(kWhole);
    Log("STOPPED: the list of %s %s after %s. Nothing more is done on this reward screen. Take what is still there before you close it.", page,
        read ? "is not empty" : "cannot be read", after);
    if (read) WriteEntries("left", gLeft);
}

// ---------- the other windows of the game ----------
constexpr u64 kScreenCount = 0x268, kScreens = 0x278;                         // sMhGUI: all screens
constexpr u64 kRequests = 0xBD68, kQuestions = 0x8F60, kMessageOpen = 0x146C0;          // sMhGUI: windows and questions that wait, a message

enum class Window { Unknown, Closed, Busy };
struct ListWindow { Window is = Window::Unknown; i32 phase = -1; u32 flags = 0; };
u64 gListWindow;
i64 gLookedFor = -1000;                  // frame

u64 FindListWindow() {
    static u64 screens[4096];
    const u64 all = Singleton(addr::kSMhGUIPtr), list = all ? Ptr(all + kScreens) : 0;
    u32 n;
    if (!list || !Read(all + kScreenCount, n) || !n || n > std::size(screens) || !Read(list, screens, n * sizeof(u64))) return 0;
    for (u32 i = 0; i < n; ++i) if (Plausible(screens[i]) && Get<u64>(screens[i]) == Exe() + kListWindowTable) return screens[i];
    return 0;
}

ListWindow LookAtListWindow() {
    ListWindow w;
    if (gListWindow && Get<u64>(gListWindow) != Exe() + kListWindowTable) gListWindow = 0;
    if (!gListWindow && gFrame - gLookedFor >= 60) {
        gLookedFor = gFrame;
        gListWindow = FindListWindow();
    }
    if (!gListWindow || !Read(gListWindow + kPhase, w.phase) || !Read(gListWindow + kFlags, w.flags) || w.phase < 0 || w.phase > 3) return w;
    w.is = w.phase || (w.flags & 0x10) ? Window::Busy : Window::Closed;       // the flag: it is about to open
    return w;
}

// Something that waits or is open must be answered first, for example the player's own "sell" question. null = there is nothing.
const char* OtherWindow() {
    const u64 all = Singleton(addr::kSMhGUIPtr);
    u64 requests, questions;
    u8 message;
    if (!all || !Read(all + kRequests, requests) || !Read(all + kQuestions, questions) || !Read(all + kMessageOpen, message))
        return "the game's waiting windows cannot be read";
    if (requests) return "a window is about to open";
    return questions ? "a question or a message is about to open" : message ? "a question or a message is open" : nullptr;
}

bool Asking() {
    const u64 all = Singleton(addr::kSMhGUIPtr);
    return all && (Get<u64>(all + kQuestions) || Get<u8>(all + kMessageOpen));
}

// The game's own test whether the animation of a screen is over (exe+0x2353C00): before that it ignores "decide".
Animation AnimationNow(u64 gui) {
    u8 has;
    u64 animation, table, data;
    i32 playing;
    u32 index, length;
    float frame;
    if (!Read(gui + 0x370, has)) return Animation::Unknown;
    if (!(has & 1)) return Animation::Over;
    if (!Read(gui + 0x2E0, animation)) return Animation::Unknown;
    if (!animation) return Animation::Over;
    if (!Read(animation + 4, playing)) return Animation::Unknown;
    if (playing != 2) return Animation::Over;
    if (!Read(animation + 0x18, index) || !Read(gui + 0x2D4, frame) || !Read(gui + 0x2B0, table) || !Read(table + index * 24ull + 0x10, data) ||
        !Read(data + 4, length)) return Animation::Unknown;
    return static_cast<float>(length) > frame || (!length && (frame == 0 || std::isnan(frame))) ? Animation::Plays : Animation::Over;
}

// ---------- does everything fit? ----------
// true only when it is proven: for each item the sum on the page is within the room that the game gives and within 9999 with what is in the
// box, and each new item has an empty slot of its part of the box. why: the reason for "no".
bool EverythingFits(const Entries& e, char (&why)[200]) {
    const auto no = [&](const char* format, auto... a) {
        std::snprintf(why, sizeof why, format, a...);
        return false;
    };
    for (int i = 0; i < e.count; ++i)
        if (!Usable(e.of[i])) return no("entry #%u is id %u x%d", e.of[i].index, e.of[i].id, e.of[i].count);
    FillKinds(e);
    if (!SaveData()) return no("%s", "the save data cannot be read");
    gBox.Forget();
    u32 newKinds[kParts] = {};
    for (int i = 0; i < gKinds.count; ++i) {
        Kind& k = gKinds.of[i];
        const i32 category = CategoryOf(k.id);
        k.part = PartOf(category);
        if (k.part < 0) return no("id %u has no place in the box (category %d)", k.id, category);
        const Slot* slots = gBox.Part(k.part);
        if (!slots) return no("%s", "the box cannot be read");
        const Slot* const end = slots + kBox[k.part].slots;
        const Slot* const stack = std::find_if(slots, end, [&](const Slot& s) { return s.id == k.id; });
        const u32 room = RoomFor(k.id);
        if (stack != end) {
            const i64 most = std::min<i64>(std::max<i64>(0, 9999 - i64{stack->count}), room);
            if (k.need > most)
                return no("id %u x%lld, room for %lld: %d are in the box, the game says %u", k.id, k.need,
                          most, stack->count, room);
        } else {
            if (room != 9999 || k.need > 9999)
                return no("id %u x%lld is not in the box, the game says room for %u", k.id, k.need, room);
            ++newKinds[k.part];
        }
    }
    for (int p = 0; p < kParts; ++p) {
        if (!newKinds[p]) continue;
        const Slot* const slots = gBox.Part(p);
        const auto empty = std::count_if(slots, slots + kBox[p].slots, [](const Slot& s) { return s.id == 0; });
        if (static_cast<i64>(newKinds[p]) > empty)
            return no("%u new kinds, but only %d empty slots (category %d)", newKinds[p], static_cast<int>(empty), kBox[p].category);
    }
    return true;
}

// May the entries be sold? Each a normal item with a price, without room in the box by the game's own count (the test that the game itself
// makes after taking), all together below 2^31, because the game adds them up in 32 bits.
bool MayBeSold(const Entries& e, i64& total, char (&why)[200]) {
    const auto no = [&](const Entry& x, const char* format, auto... a) {
        const int n = std::snprintf(why, sizeof why, "entry #%u, id %u x%d: ", x.index, x.id, x.count);
        std::snprintf(why + n, sizeof why - static_cast<std::size_t>(n), format, a...);
        return false;
    };
    total = 0;
    for (int i = 0; i < e.count; ++i) {
        const Entry& x = e.of[i];
        if (!Usable(x)) return no(x, "%s", "not a usable entry");
        if (IsSpecial(x.id)) return no(x, "%s", "the game keeps this item elsewhere");
        if (const u32 room = RoomFor(x.id)) return no(x, "the box still has room for %u", room);
        const i32 price = PriceOf(x.id);
        if (price <= 0) return no(x, "the price is %d", price);
        total += i64{price} * x.count;
    }
    if (total <= INT_MAX) return true;
    std::snprintf(why, sizeof why, "%lld zenny are too many for one sale", total);
    return false;
}

// ---------- actions ----------
// What the game keeps for the answer to "send all" and to "sell", and hands to the function that is called with the answer.
struct SendAllAnswer { u64 table, list; u32 count, a; u64 grid; u32 type, b; u64 gui, c[2]; };
struct SellAnswer { u64 table, list; u32 count, a; u64 gui, b[4]; };
static_assert(sizeof(SendAllAnswer) == 0x40 && offsetof(SendAllAnswer, grid) == 0x18 && offsetof(SendAllAnswer, type) == 0x20);
static_assert(offsetof(SendAllAnswer, gui) == 0x28 && sizeof(SellAnswer) == 0x40 && offsetof(SellAnswer, gui) == 0x18);

template <class T> void Confirm(u64 function, T& kept) {
    alignas(16) u32 unused[4] = {};
    alignas(16) i32 answer[4] = {};      // 0 = yes
    Call<void>(function, &kept, unused, answer);
}

void ReportState(const char* what) {
    Detail("%s: state 0x%02X step %d -> state 0x%02X step %d", what, gScreen.state, gScreen.sub,
           Get<u32>(gScreen.gui + kState), Get<i32>(gScreen.gui + kSub));
}

void Decide() {
    (gScreen.state == 8 ? gScreen.appraised : gScreen.acted) = true;
    ++gScreen.actions;
    Call<void>(kDecide, gScreen.gui, 0u, u64{0});
    ReportState("decide");
}

void Next() {
    gScreen.acted = true;
    ++gScreen.actions;
    Call<void>(kNext, gScreen.gui);
    ReportState("next");
}

// Some of it fits and some does not: the calls that the game's "send all" makes, in the same order, but without its message.
void TakeWhatFits(const Snap& s, const Page& p, u64 list, u64 grid, u32 cells, const char* why) {
    gScreen.checkFrame = kNever;         // once per page
    for (int i = 0; i < gEntries.count; ++i) {
        const Entry& e = gEntries.of[i];
        if (Usable(e)) continue;
        LEAVE_PAGE("%s: not everything fits and entry #%u is id %u x%d. This page is yours.", p.name, e.index, e.id, e.count);
        return;
    }
    const u64 gui = gScreen.gui;
    u32 perPage, page;
    if (!Read(gui + kPerPage, perPage) || !Read(gui + kPage, page) || !perPage || perPage > cells || (p.type == 1 && cells < p.count)) {
        LEAVE_PAGE("%s: the page does not look as expected (%d per page, %u places). This page is yours.", p.name, s.perPage, cells);
        return;
    }
    FillKinds(gEntries);
    CountBefore();
    Detail("not everything fits (%s): taking what fits of %d entries, %lld items (%s, page %d of %d)", why, gEntries.count,
           ItemsIn(gEntries), p.name, s.page + 1, s.pages);
    WriteEntries("list", gEntries);
    ++gScreen.actions;
    const u32 first = page * perPage;
    for (u32 i = 0; i < p.count; ++i) {
        const u32 cell = p.type == 1 ? i : first <= i && i < first + perPage ? i - first : 0xFFFF;      // 0xFFFF = not on this page
        Call<void>(kTakeOne, gui, cell, u64{i}, list, p.count, grid, p.type);
    }
    const bool goOn = (Call<u64>(kAfterTaking, gui, list, p.count, grid, p.type, u8{0}) & 0xFF) != 0;

    const bool read = ReadList(list, p.count, gLeft);
    Detail("  taken: %d entries left, the game says: %s", read ? gLeft.count : -1, goOn ? "go on" : "the rest fits nowhere");
    CountAfter();
    if (!read) {
        LEAVE_PAGE("%s: the list cannot be read after taking. This page is yours.", p.name);
    } else if (goOn && gLeft.count) {    // "send all" would go on here, and the items would be lost
        LEAVE_PAGE("%s: the game would go on, but %d entries are still in the list. This page is yours.", p.name, gLeft.count);
        WriteEntries("left", gLeft);
    } else if (goOn) {
        Call<void>(kNext, gui);
        ReportState("next, as \"send all\" does it");
    } else if (gLeft.count) {            // sold in a later frame, when everything was checked again and the page stands still again
        gScreen.checkFrame = gFrame + 1;
        gScreen.animationOver = 0;
    }
}

void SendAll(const Snap& s) {
    const Page& p = PageOf(s.state);
    const u64 gui = gScreen.gui, list = gui + p.list, grid = Ptr(gui + p.grid);
    u32 cells = 0;
    if (!grid || !Read(grid + kGridCells, cells) || !cells || cells > 1000 || cells < (p.type == 1 ? 40 : static_cast<u32>(std::max(1, s.perPage)))) {
        LEAVE_PAGE("%s: the page does not look as expected (%d per page, %u places). This page is yours.", p.name, s.perPage, cells);
        return;
    }
    if (!ReadList(list, p.count, gEntries)) {
        LEAVE_PAGE("%s: the list cannot be read. This page is yours.", p.name);
        return;
    }
    if (!gEntries.count) {
        gScreen.checkFrame = kNever;
        Detail("%s: the list is empty already", p.name);
        return;
    }
    CountAgain();                        // of the page before
    char why[200];
    if (!EverythingFits(gEntries, why)) {
        if (!SellOn()) LEAVE_PAGE("%s: not everything fits into the box (%s). This page is yours.", p.name, why);
        else if (gScreen.asked)
            LEAVE_PAGE("%s: not everything fits into the box (%s) and a question or a message was open. This page is yours.", p.name, why);
        else TakeWhatFits(s, p, list, grid, cells, why);
        return;
    }
    CountBefore();
    Detail("everything fits: sending %d entries, %lld items to the box (%s, page %d of %d)", gEntries.count, ItemsIn(gEntries),
           p.name, s.page + 1, s.pages);
    WriteEntries("list", gEntries);
    alignas(16) SendAllAnswer kept{Exe() + kSendAllTable, list, p.count, 0, grid, p.type, 0, gui, {}};
    ++gScreen.actions;
    Confirm(kSendAll, kept);

    const bool read = ReadList(list, p.count, gLeft);
    ReportState("sent");
    CountAfter();
    if (!read || gLeft.count) StopHere(p.name, "sending", read);
}

// Nothing of the page fits any more.
void SellRest(const Snap& s) {
    gScreen.checkFrame = kNever;         // once per page
    const Page& p = PageOf(s.state);
    const u64 gui = gScreen.gui, list = gui + p.list;
    if (!ReadList(list, p.count, gEntries)) {
        LEAVE_PAGE("%s: the list cannot be read. This page is yours.", p.name);
        return;
    }
    if (!gEntries.count) {
        Detail("%s: the list is empty, nothing to sell", p.name);
        return;
    }
    char why[200];
    i64 total;
    if (!MayBeSold(gEntries, total, why)) {
        LEAVE_PAGE("%s: nothing fits into the box, but it is not sold (%s). This page is yours.", p.name, why);
        return;
    }
    const i32 before = ReadWealth().zenny;
    alignas(16) SellAnswer kept{Exe() + kSellTable, list, p.count, 0, gui, {}};
    ++gScreen.actions;
    Confirm(kSell, kept);

    const bool read = ReadList(list, p.count, gLeft);
    Log("sold what did not fit into the box (%s): %d entries, %lld items, %lld zenny", p.name, gEntries.count, ItemsIn(gEntries),
        total);
    WriteEntries("sold", gEntries);
    ReportState("sold");
    Detail("  zenny %d -> %d (the game stops at 99999999)", before, ReadWealth().zenny);
    if (!read || gLeft.count) StopHere(p.name, "selling", read);
}

// ---------- what to do in this frame ----------
enum class Want { Nothing, SendAll, SellRest, Decide, Next };
constexpr const char* kWantText[] = {"nothing", "send", "sell", "decide", "next"};

Want Wanted(const Snap& s) {
    const auto once = [](bool on) { return on && !gScreen.acted ? Want::Next : Want::Nothing; };
    if (IsEmptyPage(s.state)) return gScreen.acted ? Want::Nothing : Want::Decide;
    if (s.state == 8) return s.sub == 0 && !gScreen.appraised ? Want::Decide : Want::Nothing;
    if (s.state == 0x2E) return once(On(kSkipMoney));
    if (s.state == 0x33) return once(On(kSkipContribution));
    if (!IsItemPage(s.state) || !On(kSendAllToBox)) return Want::Nothing;
    if (gScreen.midway) {
        Tell("this reward screen was already open (state 0x%02X) when the mod first saw it. Its pages with items are yours.", gScreen.firstState);
        return Want::Nothing;
    }
    if (s.state == gScreen.leftPage) {
        Tell("this page was left to you before. It stays yours.");
        return Want::Nothing;
    }
    if (!s.offered && !SellOn()) {
        Tell("nothing of what is left fits into the box. This page is yours.");
        return Want::Nothing;
    }
    if (gFrame < gScreen.checkFrame) return Want::Nothing;
    return s.offered ? Want::SendAll : Want::SellRest;
}

const char* NotShown(const Snap& s) {
    if (s.hidden) return "the screen is hidden";
    return s.phase != 2 ? "the screen is not open" : !s.HasFocus() ? "the screen does not have the input" : nullptr;
}

const char* WaitFor(const Snap& s, Window list) {
    if (const char* why = NotShown(s)) return why;
    const bool page = s.state >= 2 && s.state <= 10;
    if ((IsItemPage(s.state) || s.state == 8) &&
        (gScreen.animationOver < gSettings[kStableFrames].I() || gNow - gScreen.animationMs < gSettings[kStableMs].I()))
        return gScreen.animationOver ? "the page has just come to rest" :
               gScreen.animation == Animation::Plays ? "the page still moves" : "the page's animation cannot be read";
    if (list == Window::Busy) return "the item list window is open";
    if (list == Window::Unknown && page) {
        Tell("the game's item list window cannot be looked at. Nothing is done on this page until it can.");
        return "the item list window cannot be looked at";
    }
    return page ? OtherWindow() : nullptr;
}

bool Waits(const char* why, const char* what) {
    const u64 sum = why ? SumOf(why) : 0;
    if (why && sum != gScreen.lastWait) Detail("state 0x%02X step %d, %s waits: %s", gScreen.state, gScreen.sub, what, why);
    gScreen.lastWait = sum;
    return why != nullptr;
}

// ---------- zenny, points, gauges, notices ----------
// The step with which the game's next filling reaches the points of the save data. 0 = nothing to do.
i32 GaugeStep(const Snap& s, const Gauge& g) {
    const u64 save = SaveData();
    u32 shown, target;
    i32 step;
    if (!save || !Read(gScreen.gui + g.shown, shown) || !Read(save + g.save, target) || !Read(gScreen.gui + kStep, step) || target <= shown) return 0;
    if (target > kMostPoints) {
        Tell("%u %s points are more than the game's limit. The gauge is left as it is.", target, g.name);
        return 0;
    }
    const i32 missing = static_cast<i32>(target - shown);
    if (step == missing) return 0;
    if (gDetail.load(std::memory_order_relaxed) && !NotShown(s))
        Detail("%s gauge: %u points shown, %u in the save data, next level at %u: step %d -> %d", g.name, shown, target,
               Get<u32>(gScreen.gui + g.next), step, missing);
    return missing;
}

// Two numbers that the game's own code gets to anyway, so there is no wait for the page to rest, and both may be written in one frame.
void MoneyScreen(const Snap& s) {
    // Only in step 4: there is always a frame between its beginning and the first filling. Before that the points shown may not be set yet.
    const bool gauge = gCanFill && On(kFastGauges) && (s.state == 0x10 || s.state == 0x11) && s.sub == 4;
    const i32 step = gauge ? GaugeStep(s, s.state == 0x10 ? kHrGauge : kMrGauge) : 0;
    const bool timer = On(kSkipMoney) && s.limit != 0;
    if ((!step && !timer) || Waits(NotShown(s), "the screen")) return;
    if (step && Write(gScreen.gui + kStep, step)) {
        ++gScreen.actions;
        ++gScreen.stepWrites;
    }
    if (timer && Write(gScreen.gui + kLimit, 0.0f)) {
        ++gScreen.actions;
        if (++gScreen.timerWrites <= 20)
            Detail("state 0x%02X step %d: wait %.3g s -> 0 (%.3g s of it were over)", s.state, s.sub, static_cast<double>(s.limit),
                   static_cast<double>(s.elapsed));
    }
}

void Act(const Snap& s, Window list) {
    if (s.MoneyScreen()) {
        MoneyScreen(s);
        return;
    }
    if (SellOn() && IsItemPage(s.state)) {       // one that was open when the page came is not the player's
        const bool asking = Asking();
        if (asking && !gScreen.askedBefore && !gScreen.asked) {
            gScreen.asked = true;
            Detail("a question or a message opened on this page: nothing is sold here");
        }
        gScreen.askedBefore = asking;
    }
    const Want want = Wanted(s);
    if (want == Want::SellRest && gScreen.asked) {
        LEAVE_PAGE("%s: a question or a message was open on this page (your own \"sell\"?), so nothing is sold. This page is yours.",
                   PageOf(s.state).name);
        return;
    }
    if (want == Want::Nothing || gScreen.stable < gSettings[kStableFrames].I() || gNow - gScreen.stateMs < gSettings[kStableMs].I()) return;
    if (Waits(WaitFor(s, list), kWantText[static_cast<int>(want)])) return;
    switch (want) {
        case Want::SendAll: SendAll(s); break;
        case Want::SellRest: SellRest(s); break;
        case Want::Decide: Decide(); break;
        case Want::Next: Next(); break;
        case Want::Nothing: break;
    }
}

// ---------- every frame ----------
void ScreenFound(u64 gui, u64 quest) {
    gScreen = {};
    gScreen.gui = gui;
    gScreen.quest = Get<i32>(quest + addr::Quest::kId);
    gScreen.sinceFrame = gScreen.stateFrame = gFrame;
    gScreen.sinceMs = gScreen.stateMs = gNow;
    gScreen.atStart = gScreen.wealth = ReadWealth();
    Detail("reward screen of quest %d", gScreen.quest);
    if (!gHandsOff.gui) return;
    if (gHandsOff.gui != gui || gHandsOff.quest != gScreen.quest) {
        gHandsOff = {};
        return;
    }
    if (gHandsOff.page == kWhole) gScreen.stopped = true;
    else gScreen.leftPage = gHandsOff.page;
    Detail("%s was given up before and stays so", gScreen.stopped ? "this screen" : "a page of this screen");
}

void ScreenOver(const char* why) {
    CountAgain();
    const Wealth now = ReadWealth(), &was = gScreen.atStart;
    const Snap& s = gScreen.last;
    Detail("reward screen over (%s) after %lld frames, %lld ms: states 0x%02X - 0x%02X, %d actions, gauges filled %d times%s", why,
           gFrame - gScreen.sinceFrame, gNow - gScreen.sinceMs, gScreen.firstState, gScreen.state, gScreen.actions, gScreen.stepWrites,
           gScreen.stopped ? ", it was given up" : "");
    if (now.known && was.known)
        Detail("  save data (in brackets what the screen showed): zenny %+d (%d), research points %+d (%d), HR points %+d (%d), MR points %+d (%d)",
               now.zenny - was.zenny, s.zenny, now.points - was.points, s.points, now.hr - was.hr, s.hr, now.mr - was.mr, s.mr);
    gScreen.gui = 0;
}

void NewState(const Snap& s) {
    if (gScreen.timerWrites > 20) Detail("the wait of this screen was ended %d times", gScreen.timerWrites);
    if (!gScreen.seen) Detail("first state 0x%02X", s.state);
    else
        Detail("state 0x%02X -> 0x%02X after %lld frames, %lld ms%s", gScreen.state, s.state,
               gFrame - gScreen.stateFrame, gNow - gScreen.stateMs,
               !IsItemPage(s.state) ? "" : s.offered ? ", \"send all\" is offered" : ", \"send all\" is not offered");
    gScreen.state = s.state;
    gScreen.sub = s.sub;
    gScreen.stateFrame = gFrame;
    gScreen.stateMs = gNow;
    gScreen.stable = gScreen.animationOver = gScreen.timerWrites = 0;
    gScreen.acted = gScreen.asked = false;
    gScreen.askedBefore = Asking();
    gScreen.checkFrame = 0;
    gScreen.lastWait = 0;
    gScreen.toldCount = 0;
    if (gScreen.seen) return;

    // A screen normally begins with state 0. Later: it is not known what was done on it before.
    gScreen.seen = true;
    gScreen.firstState = s.state;
    if (s.state < 2) return;
    gScreen.midway = gScreen.acted = true;
    gScreen.appraised = s.state >= 8;
    Detail("first seen in the middle: the pages with items stay with the player, and the one action of this state is not done");
}

void WatchAnimation(const Snap& s) {
    if (!IsItemPage(s.state) && !(s.state == 8 && s.sub == 0)) {
        gScreen.animationOver = 0;
        return;
    }
    gScreen.animation = AnimationNow(gScreen.gui);
    if (gScreen.animation != Animation::Over) gScreen.animationOver = 0;
    else if (gScreen.animationOver++ == 0) gScreen.animationMs = gNow;
}

void Watch() {
    const u64 quest = Singleton(addr::kSQuestPtr), gui = quest ? Ptr(quest + addr::Quest::kRewardGui) : 0;
    u8 alive;
    if (!gui || Get<u64>(gui) != Exe() + kRewardTable || !Read(gui + kAlive, alive) || !(alive & 0xE)) {
        if (gScreen.gui) ScreenOver("closed");
        gHandsOff = {};
        return;
    }
    if (gui != gScreen.gui) {
        if (gScreen.gui) {
            ScreenOver("another one came");
            gHandsOff = {};
        }
        ScreenFound(gui, quest);
    }
    Snap s;
    if (!ReadSnap(gui, s)) return;
    if (gDetail.load(std::memory_order_relaxed)) {
        const Wealth now = ReadWealth(), &was = gScreen.wealth;
        if (now.known && was.known && now != was)
            Detail("save data in state 0x%02X: zenny %d -> %d, research points %d -> %d, HR points %d -> %d, MR points %d -> %d", s.state,
                   was.zenny, now.zenny, was.points, now.points,
                   was.hr, now.hr, was.mr, now.mr);
        if (now.known) gScreen.wealth = now;
        if (gCountAgain && gNow >= gCountAgain) CountAgain();
    }
    const ListWindow list = LookAtListWindow();
    if (s.state != gScreen.state) NewState(s);
    else {
        ++gScreen.stable;
        if (s.sub != gScreen.sub) {
            gScreen.sub = s.sub;
            gScreen.animationOver = 0;
        }
    }
    WatchAnimation(s);
    gScreen.last = s;
    if (!gScreen.stopped) Act(s, list.is);
}

void Tick() {
    ++gFrame;
    gNow = static_cast<i64>(Seconds() * 1000);
    const i64 gap = gLastTick ? gNow - gLastTick : 0;
    gLastTick = gNow;
    // Another screen may be at the same address by now, and the player may have done something on it.
    if (gap > kGap && gScreen.gui) ScreenOver("no frame for more than 2 seconds");
    if (On(kEnabled)) Watch();
    else if (gScreen.gui) ScreenOver("switched off");
}

bool Start() {
    const bool good = AllAsExpected(kCode) && AllAsExpected(kAnimationOver) && AllAsExpected(kTables);
    gCanFill = good && AllAsExpected(kGaugeFill) && AllAsExpected(kGaugeCode) && AllAsExpected(kGaugeJumps);
    gCanSell = good && AllAsExpected(kSellCode) && AllAsExpected(kSellCalls) && AllAsExpected(kSellTables);
    if (good && !gCanFill) Log("FastForwardGauges does not work in this game start");
    if (good && !gCanSell) Log("SellOverflow does not work in this game start: pages with items that do not fit stay with you");
    gChecked.store(good, std::memory_order_release);
    Changed();                           // the box in the menu stands for the parts that can be used
    return good;
}

// The menu says by itself when the whole mod is off, and the row "Sell what does not fit" when that part is. The gauges have no row of their own.
void State(char* to, int size, bool ja) {
    if (!gChecked.load(std::memory_order_acquire) || gCanFill) return;
    std::snprintf(to, static_cast<std::size_t>(size), "%s", ja ? "今回の起動では働かない部分：HR と MR のゲージ。わけは QuestEndAuto.log に出ています。" :
                  "Not working in this start of the game: the HR and MR gauges. QuestEndAuto.log says why.");
}

void Stop() {
    if (gScreen.gui) ScreenOver("this version stops");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "QuestEndAuto", .version = MOD_VERSION, .splDll = "QuestEndAuto.dll",
    .titleEn = "Quest End Auto", .titleJa = "クエストのあとを飛ばす",
    .aboutEn = "Goes through the screens after a quest for you.",
    .aboutJa = "クエストのあとの画面を、代わりに進めます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .changedWhileOff = true};
