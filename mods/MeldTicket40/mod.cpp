// Meld Ticket 40 (MeldTicket40), the version for Stracker's Loader.
//
// Melding tickets at the Elder Melder: Decide on a ticket row uses many tickets at once (40, or what the box holds), without the number
// screen. The game's own two Yes/No questions still follow. The results are then put into the item box when all of them fit, and the
// appraisal box is closed.
//
// The tickets: the melding menu (uGUIMaka) calls one function (exe+0x10FB880) when Decide is pressed on a row; it opens the number screen,
// and the number chosen there goes to a second function (exe+0x1100960), which writes it into the row and asks the first question. The hook
// on the first one keeps the press to itself when everything is as expected, and the next per-frame call runs the second one with the
// number. From there on it is the game's own code: questions, tickets, save, draws. A press that is not taken goes to the game unchanged.
// The hook may run on another thread of the game; the number is only ever set from the per-frame call.
//
// A count on ANY row means that a meld is being set up, or that a count was left behind: the game uses the row under the cursor when the
// meld is confirmed, not the row that was written. Such a press goes to the game too.
//
// The appraisal box: only for a meld whose number this mod set. Each step needs a box that has not changed for BoxStableFrames frames and
// BoxStableMs milliseconds, with its animation finished, the menu in front and no window or question waiting:
//   receive   what Yes in the game's "receive all" list runs (exe+0x10FABA0), only when it is proven that every result fits, and only while
//             the cursor is on the buttons: a press of the player on a result would give that result a second time;
//   finish    the box's own Decide (exe+0x10FE780) on the first button, only while all 40 results are 0: then it closes the box;
//   appraise  the same Decide on a box that is not appraised yet, only with BoxSkipAppraisal=0. The results are final before that.
// Nothing is ever sold, no question is answered and no memory of the game is written. The box is left to the player when something does not
// fit, when the hold key is down at any time from the meld to the end, when the player was faster, or when anything looks different.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using i32 = std::int32_t;
using u32 = std::uint32_t;
using i64 = std::int64_t;
using u64 = std::uint64_t;

// ---------- the game's code ----------
constexpr u64 kDecide = 0x10FB880;               // called by the hook:    void(menu, int index, widget)
constexpr u64 kSetCount = 0x1100960;             // called by this mod:    void(menu, int count)
constexpr u64 kItemCount = 0x1896DF0;            //                        int(int item, int 1 = item box)
constexpr u64 kReceiveAll = 0x10FABA0;           //                        void(closure, unused, const int* answer), 0 = Yes
constexpr u64 kBoxDecide = 0x10FE780;            //                        void(menu, u32 index, u64)
constexpr u64 kBoxRoom = 0x1897090;              //                        u32(int item, int 1): room in the item box
constexpr u64 kBoxCategory = 0x1897610;          //                        int(int item): its part of the item box
constexpr u64 kSelectorResult = 0x1E83950;       // only checked: takes the number from the number screen and jumps to kSetCount
constexpr u64 kIsEmpty = 0x1106670, kBoxFinish = 0x1109020, kListOpen = 0x10F80D0, kGiveResults = 0x1106D70, kGiveItem = 0x18951E0;
constexpr u64 kListLambda = 0x10FB090, kMenuUpdate = 0x1111730, kAnimGetter = 0x49F570, kMenuDti = 0x1106430, kListDti = 0x556520;

constexpr u64 kMenuTable = 0x321FA10;            // method tables: uGUIMaka, the melding menu
constexpr u64 kListTable = 0x2FAD8F0;            // uGUIRewardsList, the window of "receive all"
constexpr u64 kReceiveTable = 0x32207C8, kListLambdaTable = 0x3220C48;

// ---------- the melding menu ----------
constexpr u64 kMode = 0x28F0, kModeCopy = 0x28F4, kTicket = 0x28FC, kRow = 0x2904;      // mode 4 = tickets
constexpr u64 kFlags = 0x2910;                   // bytes, see Flag
constexpr u64 kRowId = 0x8800, kRowType = 0x8808, kRowCount = 0x880C, kRowSize = 0x14, kRows = 0x884C;
constexpr u64 kResults = 0x88B4, kDraws = 0xA678;                                        // 40 item ids and their number
constexpr u64 kTicketList = 0x8F90, kBoxGrid = 0x8FB8, kAnimPending = 0xA200;
constexpr u64 kPhase = 0x1D04, kState = 0x2298, kInput = 0x229C, kFocus = 0x22C1;        // of every window; phase 2 = open
constexpr u64 kAnimFlags = 0x370, kAnim = 0x2E0, kAnimFrame = 0x2D4, kAnimTable = 0x2B0;
constexpr u64 kLock = 0x173, kCells = 0x1D8, kCursor = 0x274, kSectionEnds = 0x500;      // of the lists in it
constexpr int kMostRows = 4, kMostResults = 40, kMode4 = 4;
constexpr i32 kTicketIds[kMostRows] = {2686, 2687, 2690, 2691};                          // the row type is the place in this list
constexpr const char* kTicketNames[kMostRows] = {"Steel", "Silver", "Gold", "Astral"};
enum Flag {
    kDrawing = 0x0, kStepA = 0x1, kStepB = 0x2, kStepC = 0x3, kAppraisingA = 0x4, kNotAppraised = 0x7, kAppraisingB = 0x8, kAppraisingC = 0x9,
    kAppraisingD = 0x10, kAppraisingE = 0x11, kSaving = 0x12, kFlagCount = 0x14
};

// ---------- sMhGUI ----------
constexpr u64 kActiveCount = 0x268, kActiveList = 0x278;
constexpr u64 kOpenRequests = 0xBD68, kQuestions = 0x8F60, kMessageBusy = 0x146C0;       // two 8-byte numbers and a byte

// ---------- settings ----------
char gHoldKey[32] = "Shift";
char gLanguage[16] = "en";
const char* BoxOff(bool ja);                     // why the row is grey, null = it is not

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "MaxTickets", .kind = Kind::Int, .value = 40, .low = 1, .high = 40, .step = 1,
     .en = "Tickets per meld", .ja = "1 回に使う枚数", .helpEn = "Fewer when you have fewer.",
     .helpJa = "持っている枚数が少なければ、その枚数です。", .formatEn = "%.0f tickets", .formatJa = "%.0f 枚"},
    {.section = "Settings", .key = "HoldKeyForNormal", .kind = Kind::Text, .flags = kIniOnly,
     .en = "Key for the normal number screen", .ja = "いつもの枚数の画面を出すキー",
     .helpEn = "While this key is held, Decide opens the game's own number screen. Held at any time from the meld until the appraisal box is "
               "closed, it leaves that box to you. Shift, Ctrl, Alt, or another key such as LeftControl or F6. None = no key.",
     .text = gHoldKey, .textSize = sizeof gHoldKey},
    {.section = "AppraisalBox", .key = "BoxAuto", .value = 1, .en = "Collect the results", .ja = "結果を受け取る",
     .helpEn = "Moves them to your item box and closes the appraisal box, but only when everything fits.",
     .helpJa = "全部入るときだけ、アイテムボックスに受け取って、鑑定の箱を閉じます。", .grey = BoxOff},
    {.section = "AppraisalBox", .key = "BoxSkipAppraisal", .flags = kIniOnly, .value = 1, .en = "Without the appraisal", .ja = "鑑定を待たない",
     .helpEn = "1 = receive without appraising: the results are already decided, appraising only changes what is shown. 0 = appraise first."},
    {.section = "AppraisalBox", .key = "BoxStableFrames", .kind = Kind::Int, .flags = kIniOnly, .value = 12, .low = 1, .high = 600, .step = 1,
     .en = "Frames to wait", .ja = "待つフレームの数",
     .helpEn = "Frames the appraisal box must stay unchanged, with its animation finished, before each step."},
    {.section = "AppraisalBox", .key = "BoxStableMs", .kind = Kind::Int, .flags = kIniOnly, .value = 200, .low = 0, .high = 10000, .step = 10,
     .en = "Milliseconds to wait", .ja = "待つミリ秒", .helpEn = "The same in milliseconds. Both must be over."},
    {.section = "AppraisalBox", .key = "BoxDryRun", .flags = kIniOnly, .en = "Only write what it would do", .ja = "何をするかを書くだけ",
     .helpEn = "For testing. 1 = the log says what the mod would do with the box, but nothing is done: you go through it yourself."},
    {.section = "Settings", .key = "ChatMessage", .flags = kAdvanced, .value = 1, .en = "Chat messages", .ja = "チャットで知らせる",
     .helpEn = "The number of tickets, the result, and why it stopped.", .helpJa = "使う枚数、結果、止まったわけを出します。"},
    {.section = "Settings", .key = "Language", .kind = Kind::Text, .flags = kIniOnly, .en = "Language of the chat lines", .ja = "チャットの言葉",
     .helpEn = "en = English, ja = Japanese.", .text = gLanguage, .textSize = sizeof gLanguage},
};
enum { kEnabled, kMaxTickets, kHoldKey, kBoxAuto, kSkipAppraisal, kStableFrames, kStableMs, kDryRun, kMessages, kLanguage, kSettingCount };
static_assert(std::size(gSettings) == kSettingCount);

// What the hook needs of them.
std::atomic<bool> gEnabled{true}, gDryRun{false}, gChatOn{true}, gJapanese{false};
std::atomic<int> gHoldCode{0};                   // virtual key code, 0 = none

bool HoldKeyDown() {
    const int key = gHoldCode.load(std::memory_order_relaxed);
    return key && (GetAsyncKeyState(key) & 0x8000) != 0;
}

// The dry run writes the details also without WriteLog.
bool Telling() { return gDetail.load(std::memory_order_relaxed) || gDryRun.load(std::memory_order_relaxed); }

// ---------- texts ----------
struct Text {
    char s[900] = "";
    int n = 0;
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        const int more = std::vsnprintf(s + n, sizeof s - static_cast<std::size_t>(n), format, args);
        va_end(args);
        n = more < 0 ? n : std::min(n + more, static_cast<int>(sizeof s) - 1);
    }
};

// Puts a reason into "why"; false, so that a check can end with it.
__attribute__((format(printf, 2, 3))) bool No(Text& why, const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vsnprintf(why.s, sizeof why.s, format, args);
    va_end(args);
    why.n = static_cast<int>(std::strlen(why.s));
    return false;
}

__attribute__((format(printf, 1, 2))) void Tell(const char* format, ...) {
    if (!Telling()) return;
    char line[960];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    Log("%s", line);
}

// ---------- what the hook and the per-frame call share ----------
struct Press { int number; u64 menu; i32 row, ticket; i64 frame, ms; };
struct Meld { u64 menu; i32 row, count; i64 ms; };                 // the last number that this mod set

SRWLOCK gLock = SRWLOCK_INIT;                                      // for the next seven
Press gPending;
bool gIsPending;
Meld gLast;
constexpr int kMostChats = 8, kMostNotes = 6;
char gChats[kMostChats][384];
int gChatCount;
char gNotes[kMostNotes][900];                                      // lines of the hook, the per-frame call writes them
int gNoteCount;

struct Turn {
    Turn() { AcquireSRWLockExclusive(&gLock); }
    ~Turn() { ReleaseSRWLockExclusive(&gLock); }
};

std::atomic<bool> gReady{false};
std::atomic<const char*> gBlocked{nullptr};                        // why no press is taken any more until the game is restarted
std::atomic<i64> gFrame{0}, gLastTick{-1};
std::atomic<DWORD> gTickThread{0};
std::atomic<i64> gPassNextUntil{0};                                // after a press was dropped, the next one until then goes to the game
std::atomic<int> gPasses{0};                                       // presses that went to the game
DWORD gFirstThread;

i64 Ms() { return static_cast<i64>(Seconds() * 1000); }

void Chat(const char* en, const char* ja) {
    if (!gChatOn.load(std::memory_order_relaxed)) return;
    const Turn turn;
    if (gChatCount < kMostChats) std::snprintf(gChats[gChatCount++], sizeof gChats[0], "%s", gJapanese.load(std::memory_order_relaxed) ? ja : en);
}

__attribute__((format(printf, 1, 2))) void Note(const char* format, ...) {
    if (!Telling()) return;
    va_list args;
    va_start(args, format);
    {
        const Turn turn;
        if (gNoteCount < kMostNotes) std::vsnprintf(gNotes[gNoteCount++], sizeof gNotes[0], format, args);
    }
    va_end(args);
}

void WriteNotes() {
    static char notes[kMostNotes][sizeof gNotes[0]];
    int n;
    {
        const Turn turn;
        n = gNoteCount;
        std::memcpy(notes, gNotes, static_cast<std::size_t>(n) * sizeof notes[0]);
        gNoteCount = 0;
    }
    for (int i = 0; i < n; ++i) Log("%s", notes[i]);
}

// One line of the chat per frame, so the line about a new number comes in the frame after it was set.
void ShowChat() {
    char line[sizeof gChats[0]];
    {
        const Turn turn;
        if (!gChatCount) return;
        std::memcpy(line, gChats[0], sizeof line);
        --gChatCount;
        std::memmove(gChats[0], gChats[1], static_cast<std::size_t>(gChatCount) * sizeof gChats[0]);
    }
    if (!ChatMessage(line)) Tell("this chat line could not be shown: %s", line);
}

void Drop(const char* why) {
    int number;
    {
        const Turn turn;
        if (!gIsPending) return;
        gIsPending = false;
        number = gPending.number;
    }
    Note("press #%d dropped: %s", number, why);
}

// No press is taken any more; the per-frame call stops the mod as soon as the chat has the line.
void Block(const char* why) {
    const char* none = nullptr;
    if (!gBlocked.compare_exchange_strong(none, why)) return;
    Chat("MeldTicket40 stopped for safety until the game is restarted. Decide opens the normal number selector.",
         "【錬金】MeldTicket40 は安全のため、この起動のあいだ止まりました。いつもの枚数選びになります");
}

// ---------- checks of the game's code ----------
constexpr u8 kDecideStart[] = {0x40, 0x57, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8B, 0xF9, 0x8B, 0x89, 0xFC, 0x28, 0x00, 0x00, 0x85, 0xC9,
                               0x0F, 0x84, 0xB0, 0x00, 0x00, 0x00, 0xBA, 0x01, 0x00, 0x00, 0x00, 0x48, 0x89, 0x5C, 0x24, 0x68, 0xE8,
                               0x4A, 0xB5, 0x79, 0x00, 0x8B, 0xD8, 0xB8, 0x28, 0x00, 0x00, 0x00, 0x3B, 0xD8, 0x0F, 0x47, 0xD8};
constexpr u8 kSetCountStart[] = {0x4C, 0x89, 0x74, 0x24, 0x20, 0x55, 0x48, 0x8D, 0x6C, 0x24, 0xD0, 0x48, 0x81, 0xEC, 0x30, 0x01,
                                 0x00, 0x00, 0x8B, 0x81, 0x04, 0x29, 0x00, 0x00, 0x4C, 0x8B, 0xF1, 0x4C, 0x8D, 0x04, 0x80, 0x42,
                                 0x89, 0x94, 0x81, 0x0C, 0x88, 0x00, 0x00, 0x8B, 0x81, 0x04, 0x29, 0x00, 0x00, 0x48, 0x8D, 0x0C};
constexpr u8 kItemCountStart[] = {0x40, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xF9, 0x83, 0xFA, 0x02, 0x0F, 0x85, 0xA7, 0x00, 0x00, 0x00};
constexpr u8 kSelectorStart[] = {0x48, 0x8B, 0xC1, 0x49, 0x8B, 0x08, 0x48, 0x85, 0xC9, 0x74, 0x0A, 0x8B, 0x50, 0x08, 0xFF, 0xC2};

template <std::size_t N> bool Same(u64 rva, const u8 (&bytes)[N]) {
    u8 now[N];
    return Read(Exe() + rva, now) && !std::memcmp(now, bytes, N);
}

struct Function { const char* name; u64 rva; u32 size; u8 start[20]; };    // the first "size" bytes
constexpr Function kStarts[] = {
    {"room in the item box", kBoxRoom, 20,
     {0x89, 0x4C, 0x24, 0x08, 0x53, 0x55, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x38, 0x8B, 0xDA, 0xE8, 0x6C, 0x05, 0x00, 0x00}},
    {"category of an item", kBoxCategory, 17,
     {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xD9, 0x85, 0xC9, 0x74, 0x30, 0x83, 0xF9, 0xFF, 0x74, 0x2B}},
    {"animation getter", kAnimGetter, 8, {0x48, 0x8B, 0x81, 0xE0, 0x02, 0x00, 0x00, 0xC3}},
    {"closing the box", kBoxFinish, 16, {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x6C, 0x24}},
    {"giving an item", kGiveItem, 16, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57}},
};

// Whole functions that the box part calls or relies on, compared by two sums over their bytes.
struct Whole { const char* name; u64 rva; u32 size; u64 a, b; };
constexpr Whole kWholes[] = {
    {"box Decide", kBoxDecide, 1146, 0xE261A33860EED0E2, 0x0854EC706592767F},
    {"receive all", kReceiveAll, 430, 0x8523A5A9F3C00603, 0x67523C1582FFC1DA},
    {"giving the results", kGiveResults, 446, 0xC4DBD8CD33C1BEFB, 0x3D35192C422663E2},
    {"test for an empty box", kIsEmpty, 106, 0xA4E082AB94EF8A62, 0x6CB0EC9A88A47A89},
    {"test whether a result fits", 0x1106610, 95, 0xD783A6B65B3492E4, 0xD27BC38660CB538C},
    {"update of the menu", kMenuUpdate, 1037, 0x5D370B1D3DF9A278, 0xFC443BBD9414BD94},
    {"list of the results", kListLambda, 185, 0x12FE569689339B05, 0x7B4B50A38DB6A8FB},
    {"section of a place in a list", 0xB78910, 34, 0x7361E68EF159569F, 0x3490C048F786690A},
    {"start of a section", 0xB7CE00, 18, 0xC8392B3724E38678, 0x86463212AEE2281F},
    {"test for the end of an animation", 0x2353C00, 140, 0x533BCAD8FE080023, 0x4D7784D486B64736},
};

bool AsExpected(const Whole& w) {
    u8 part[256];
    u64 a = 0xCBF29CE484222325, b = 0;           // FNV-1a, and a second sum with another factor
    for (u32 at = 0; at < w.size;) {
        const u32 n = std::min<u32>(w.size - at, sizeof part);
        if (!Read(Exe() + w.rva + at, part, n)) return false;
        for (u32 i = 0; i < n; ++i) {
            a = (a ^ part[i]) * 0x100000001B3;
            b = b * 0xD6E8FEB86659FD93 + part[i] + 1;
        }
        at += n;
    }
    return a == w.a && b == w.b;
}

struct Entry { const char* name; u64 at, function; };                      // of a method table
constexpr Entry kEntries[] = {
    {"receive all", kReceiveTable + 0x10, kReceiveAll},
    {"list of the results", kListLambdaTable + 0x10, kListLambda},
    {"update of the menu", kMenuTable + 81 * 8, kMenuUpdate},
    {"animation getter", kMenuTable + 59 * 8, kAnimGetter},
    {"class of the item list", kListTable + 4 * 8, kListDti},
};

struct Reference { const char* name; u64 at; u32 size; u32 code; u64 to; };        // an instruction whose last 4 bytes lead to "to"
constexpr Reference kReferences[] = {
    {"box Decide -> test for an empty box", 0x10FE8AC, 1, 0xE8, kIsEmpty},
    {"box Decide -> closing the box", 0x10FE8B8, 1, 0xE8, kBoxFinish},
    {"box Decide -> item list", 0x10FE9C9, 1, 0xE8, kListOpen},
    {"receive all -> giving the results", 0x10FABDB, 1, 0xE8, kGiveResults},
    {"giving the results -> giving an item", 0x1106DBC, 1, 0xE8, kGiveItem},
    {"menu -> box Decide", 0x1103936, 3, 0x158D48, kBoxDecide},
    {"list of the results -> receive all", 0x10FB0A7, 3, 0x058D48, kReceiveTable},
};
constexpr Reference kTicketReferences[] = {
    {"Decide -> number of an item", kDecide + 0x21, 1, 0xE8, kItemCount},
    {"number screen -> setting the count", kSelectorResult + sizeof kSelectorStart, 1, 0xE9, kSetCount},
    {"Decide -> sMhGUI", kDecide + 0x63, 3, 0x0D8B48, addr::kSMhGUIPtr},
};

bool AsExpected(const Reference& r) {
    u32 code = 0;
    i32 distance;
    const u64 behind = r.at + r.size;
    return Read(Exe() + r.at, &code, r.size) && code == r.code && Read(Exe() + behind, distance) &&
           behind + 4 + static_cast<u64>(static_cast<i64>(distance)) == r.to;
}

bool AsExpected(const Entry& e) {
    u64 function;
    return Read(Exe() + e.at, function) && function == Exe() + e.function;
}

bool AsExpected(const Function& f) {
    u8 now[sizeof f.start] = {};
    return Read(Exe() + f.rva, now, f.size) && !std::memcmp(now, f.start, sizeof now);
}

bool Different(const char* what, u64 rva) {
    Log("the game's code is not the expected one: %s (exe+0x%llX)", what, rva);
    return false;
}

bool TicketCodeAsExpected() {
    bool good = Same(kDecide, kDecideStart) || Different("Decide on a ticket", kDecide);
    good &= Same(kSetCount, kSetCountStart) || Different("setting the count", kSetCount);
    good &= Same(kItemCount, kItemCountStart) || Different("number of an item", kItemCount);
    good &= Same(kSelectorResult, kSelectorStart) || Different("result of the number screen", kSelectorResult);
    for (const Reference& r : kTicketReferences) good &= AsExpected(r) || Different(r.name, r.at);
    const Entry dti{"class of the melding menu", kMenuTable + 4 * 8, kMenuDti};
    return (AsExpected(dti) || Different(dti.name, dti.at)) && good;
}

bool BoxCodeAsExpected() {
    bool good = true;
    for (const Whole& w : kWholes) good &= AsExpected(w) || Different(w.name, w.rva);
    for (const Function& f : kStarts) good &= AsExpected(f) || Different(f.name, f.rva);
    for (const Entry& e : kEntries) good &= AsExpected(e) || Different(e.name, e.at);
    for (const Reference& r : kReferences) good &= AsExpected(r) || Different(r.name, r.at);
    return good;
}

// Another mod may hook a function that this one calls while the game runs. null = no.
const char* TicketCodeChanged() {
    if (!Same(kSetCount, kSetCountStart)) return "another mod changed the game's function that sets the number of tickets";
    if (!Same(kItemCount, kItemCountStart)) return "another mod changed the game's function that counts items";
    return nullptr;
}

// ---------- reading the melding menu ----------
struct Menu {
    u64 table;
    u8 state;
    bool active, first;                          // in the game's list of active windows; the first menu of its kind there
    i32 listed;                                  // how many windows are in that list, -1 = cannot be read
    i32 mode, copy, ticket, row, rows, draws, results;
    u8 flags[kFlagCount];
    i32 id, type, count;                         // of the row under the cursor
    i32 counts[kMostRows];
    bool rowRead, countsRead;
};

// The game itself looks for the melding menu in this list and takes the first one.
void FindActive(u64 menu, Menu& m) {
    const u64 gui = Singleton(addr::kSMhGUIPtr);
    m.listed = -1;
    i32 n;
    if (!gui || !Read(gui + kActiveCount, n) || n <= 0 || n > 4096) return;
    const u64 list = Ptr(gui + kActiveList);
    u64 part[64], table;
    bool earlier = false;
    for (i32 i = 0; i < n; ++i) {
        const unsigned k = static_cast<unsigned>(i) % 64;
        if (!k && !Read(list + static_cast<unsigned>(i) * 8ull, part, static_cast<std::size_t>(std::min(n - i, 64)) * 8)) return;
        if (part[k] == menu) {
            m.active = true;
            m.first = !earlier;
            break;
        }
        earlier |= part[k] && Read(part[k], table) && table == Exe() + kMenuTable;
    }
    m.listed = n;
}

i32 CountOfRow(u64 menu, i32 row) {              // -1 = no such row or not readable
    i32 count;
    return row >= 0 && row < kMostRows && Read(menu + static_cast<unsigned>(row) * kRowSize + kRowCount, count) ? count : -1;
}

bool ReadMenu(u64 menu, Menu& m) {
    m = {};
    if (!Read(menu, m.table) || !Read(menu + 0xC, m.state) || !Read(menu + kMode, m.mode) || !Read(menu + kModeCopy, m.copy) ||
        !Read(menu + kTicket, m.ticket) || !Read(menu + kRow, m.row) || !Read(menu + kFlags, m.flags) || !Read(menu + kRows, m.rows))
        return false;
    Read(menu + kDraws, m.draws);
    Read(menu + kResults + kMostResults * 4, m.results);
    if (m.row >= 0 && m.row < kMostRows) {
        const u64 row = menu + static_cast<unsigned>(m.row) * kRowSize;
        m.rowRead = Read(row + kRowId, m.id) && Read(row + kRowType, m.type) && Read(row + kRowCount, m.count);
    }
    m.countsRead = m.rows >= 1 && m.rows <= kMostRows;
    for (i32 r = 0; m.countsRead && r < m.rows; ++r) m.countsRead = Read(menu + static_cast<unsigned>(r) * kRowSize + kRowCount, m.counts[r]);
    FindActive(menu, m);
    return true;
}

void Describe(const Menu& m, Text& to) {
    to.Add("mode %d/%d, ticket %d, row %d of %d (id %d, type %d), counts", m.mode, m.copy, m.ticket, m.row, m.rows, m.id, m.type);
    for (int r = 0; r < kMostRows; ++r) to.Add(" %d", m.counts[r]);
    to.Add(", saving %d, drawing %d, draws %d, results %d, %s of %d windows", m.flags[kSaving], m.flags[kDrawing], m.draws, m.results,
           m.active ? m.first ? "active" : "active but not first" : "NOT active", m.listed);
}

// The menu itself is there and is the one that the game uses.
bool MenuThere(const Menu& m, Text& why) {
    if (m.table != Exe() + kMenuTable) return No(why, "this is not the melding menu");
    if (!(m.state & 0xE)) return No(why, "the menu is not alive (0x%02X)", m.state);
    if (!m.active) return No(why, m.listed < 0 ? "the list of active windows cannot be read" : "the menu is not among the active windows");
    if (!m.first) return No(why, "another melding menu comes first in the list of active windows");
    return true;
}

int TicketType(i32 ticket) {                     // -1 = no melding ticket
    for (int i = 0; i < kMostRows; ++i) if (kTicketIds[i] == ticket) return i;
    return -1;
}

// May a number be set now? row and ticket: those of the press, -1 and 0 = any.
bool MayMeld(const Menu& m, i32 row, i32 ticket, Text& why) {
    if (!MenuThere(m, why)) return false;
    if (m.mode != kMode4) return No(why, "mode %d is not the ticket list", m.mode);
    if (m.rows < 1 || m.rows > kMostRows) return No(why, "the list has %d rows", m.rows);
    if (m.row < 0 || m.row >= m.rows) return No(why, "row %d of %d", m.row, m.rows);
    if (row >= 0 && m.row != row) return No(why, "the cursor moved from row %d to row %d", row, m.row);
    const int type = TicketType(m.ticket);
    if (type < 0) return No(why, "item %d is not a melding ticket", m.ticket);
    if (ticket && m.ticket != ticket) return No(why, "the ticket changed from %d to %d", ticket, m.ticket);
    if (!m.rowRead) return No(why, "the row cannot be read");
    if (m.id != m.ticket) return No(why, "the row has item %d, the menu %d", m.id, m.ticket);
    if (m.type != type) return No(why, "the row has type %d for ticket %d", m.type, m.ticket);
    if (!m.countsRead) return No(why, "the counts of the rows cannot be read");
    for (int r = 0; r < m.rows; ++r)
        if (m.counts[r]) return No(why, "row %d has the count %d: a meld is being set up, or a count was left behind", r, m.counts[r]);
    if (m.flags[kSaving] || m.flags[kDrawing]) return No(why, "a meld still waits for the save or the draws");
    return true;
}

i32 ItemCount(i32 item) { return reinterpret_cast<i32 (*)(i32, i32)>(Exe() + kItemCount)(item, 1); }

// ---------- the press ----------
using DecideFn = u64 (*)(u64 menu, u64 index, u64 widget, u64 passedOn);
DecideFn gDecide;
enum class Verdict { ToTheGame, Taken, Ignored };

Verdict Pass(int number, const char* why, const Text& menu = {}) {
    Note("DECIDE #%d goes to the game (number screen): %s%s%s", number, why, menu.n ? " | " : "", menu.s);
    return Verdict::ToTheGame;
}

Verdict Judge(u64 menu) {
    static std::atomic<int> presses{0};
    const int number = ++presses;
    const i64 now = Ms(), last = gLastTick.load();
    if (!gReady) return Pass(number, "the mod is not ready");
    if (!gEnabled) return Pass(number, "Enabled is off");
    if (const char* why = gBlocked.load()) return Pass(number, why);
    if (last < 0 || now - last > 500) return Pass(number, "the per-frame call does not run");
    if (HoldKeyDown()) return Pass(number, "the hold key is down");

    Menu m;
    Text seen, why;
    const bool read = ReadMenu(menu, m);
    if (read && Telling()) Describe(m, seen);

    // The own meld is still being set up, saved or drawn. The number screen would open with the number of tickets from before.
    Meld own;
    {
        const Turn turn;
        own = gLast;
    }
    if (read && own.menu && menu == own.menu && now - own.ms < 10000 &&
        (CountOfRow(menu, own.row) != 0 || m.flags[kSaving] || m.flags[kDrawing])) {
        Note("DECIDE #%d ignored: the meld of %d tickets from %lld ms ago still runs | %s", number, own.count, now - own.ms, seen.s);
        return Verdict::Ignored;
    }
    if (!read) return Pass(number, "the menu cannot be read");
    if (!MayMeld(m, -1, 0, why)) return Pass(number, why.s, seen);
    if (const char* changed = TicketCodeChanged()) {
        Block(changed);
        return Pass(number, changed);
    }
    if (now < gPassNextUntil.exchange(0)) return Pass(number, "the press before was dropped");

    const i32 have = ItemCount(m.ticket);
    if (have <= 0 || have > 100000) {
        No(why, "%d of ticket %d in the item box", have, m.ticket);
        return Pass(number, why.s);
    }
    {
        const Turn turn;
        gPending = {number, menu, m.row, m.ticket, gFrame.load(), now};
        gIsPending = true;
    }
    Note("DECIDE #%d taken: %s ticket %d, %d in the item box, thread %lu, per-frame call on %lu | %s", number, kTicketNames[m.type], m.ticket, have,
         GetCurrentThreadId(), gTickThread.load(), seen.s);
    return Verdict::Taken;
}

// The game's callers do not use what this gives back.
u64 OnDecide(u64 menu, u64 index, u64 widget, u64 passedOn) {
    thread_local bool inside;
    if (inside) return gDecide(menu, index, widget, passedOn);
    inside = true;
    const Verdict v = Judge(menu);
    inside = false;
    if (v != Verdict::ToTheGame) return 0;
    ++gPasses;                                   // a meld from the number screen is the game's own: the box part lets go
    Drop("a later press went to the game");
    return gDecide(menu, index, widget, passedOn);
}

// ---------- the appraisal box: reading ----------
struct Box {
    Menu menu;
    bool read;                                   // the fields up to "results"
    i32 phase;
    u32 input;
    u8 focus[2], animPending;
    i32 ids[kMostResults], results;
    bool listRead, gridRead, cursorRead;
    u8 listLock, gridLock;
    i32 cells, ends[2], cursor;                  // the results are section 0 of the grid, the buttons section 1
    i32 rowCount;                                // of the row of the meld

    u8 Is(Flag f) const { return menu.flags[f]; }
    int Left() const { return kMostResults - static_cast<int>(std::count(ids, ids + kMostResults, 0)); }
    bool Empty() const { return menu.copy == kMode4 && !Left(); }          // the same test as the game's
};

bool ReadBox(u64 menu, i32 row, Box& b) {
    b = {};
    if (!ReadMenu(menu, b.menu)) return false;
    b.read = Read(menu + kPhase, b.phase) && Read(menu + kInput, b.input) && Read(menu + kFocus, b.focus) &&
             Read(menu + kAnimPending, b.animPending) && Read(menu + kResults, b.ids) && Read(menu + kResults + sizeof b.ids, b.results);
    const u64 list = Ptr(menu + kTicketList), grid = Ptr(menu + kBoxGrid);
    b.listRead = list && Read(list + kLock, b.listLock);
    b.gridRead = grid && Read(grid + kLock, b.gridLock) && Read(grid + kCells, b.cells) && Read(grid + kSectionEnds, b.ends);
    b.cursorRead = b.gridRead && Read(grid + kCursor, b.cursor);
    b.rowCount = CountOfRow(menu, row);
    return true;
}

bool StillThere(const Box& b, Text& why) { return MenuThere(b.menu, why) && (b.read || No(why, "the box cannot be read")); }

// The box is open and takes input: a ticket meld, nothing waits, the grid is free and the ticket list is locked.
bool Open(const Box& b) {
    return b.menu.mode == kMode4 && b.menu.copy == kMode4 && !b.Is(kDrawing) && !b.Is(kSaving) && b.gridRead && !b.gridLock &&
           b.listRead && b.listLock == 1;
}

// The box Decide takes every place that is not a button for a result.
bool GridAsExpected(const Box& b) {
    return b.gridRead && b.ends[0] == kMostResults && b.ends[1] > kMostResults && b.ends[1] <= b.cells && b.cells > kMostResults && b.cells <= 64;
}

bool CursorOnButtons(const Box& b) { return b.cursorRead && b.cursor >= b.ends[0] && b.cursor < b.ends[1]; }

enum class Phase { Unknown, NotAppraised, Appraising, Appraised, Empty };
constexpr const char* kPhaseNames[] = {"unknown", "not appraised", "appraising", "appraised", "empty"};
Phase PhaseOf(const Box& b) {
    if (b.Empty()) return Phase::Empty;
    if (b.Is(kAppraisingA) || b.Is(kAppraisingB) || b.Is(kAppraisingC) || b.Is(kAppraisingD) || b.Is(kAppraisingE)) return Phase::Appraising;
    return b.Is(kNotAppraised) == 1 ? Phase::NotAppraised : b.Is(kNotAppraised) == 0 ? Phase::Appraised : Phase::Unknown;
}
const char* NameOf(Phase p) { return kPhaseNames[static_cast<int>(p)]; }

void Describe(const Box& b, Text& to) {
    to.Add("%s, %d results left (%d), flags ", NameOf(PhaseOf(b)), b.Left(), b.results);
    for (int i = 0; i < kFlagCount; ++i) if (i < 0xC || i > 0xF) to.Add("%02X", b.menu.flags[i]);        // without the timer, which always changes
    to.Add(", animation waiting %d, locks %d/%d, cursor %d, buttons %d-%d of %d, phase %d, focus %d%d 0x%X", b.animPending, b.gridLock, b.listLock,
           b.cursorRead ? b.cursor : -1, b.ends[0], b.ends[1] - 1, b.cells, b.phase, b.focus[0], b.focus[1], b.input);
}

// The game's own test for the end of the current animation (its code is compared at the start). 1 = over, 0 = it plays, -1 = cannot be read.
int AnimationOver(u64 menu) {
    u8 flags;
    u64 anim, table, entry;
    i32 state;
    u32 number, length;
    float frame;
    if (!Read(menu + kAnimFlags, flags)) return -1;
    if (!(flags & 1)) return 1;
    if (!Read(menu + kAnim, anim)) return -1;
    if (!anim) return 1;
    if (!Read(anim + 4, state)) return -1;
    if (state != 2) return 1;
    if (!Read(anim + 0x18, number) || !Read(menu + kAnimFrame, frame) || !Read(menu + kAnimTable, table) ||
        !Read(table + number * 24ull + 0x10, entry) || !Read(entry + 4, length))
        return -1;
    return static_cast<float>(length) > frame || (!length && (frame == 0 || std::isnan(frame))) ? 0 : 1;
}

// Windows and questions that a step must not run past.
bool NothingWaits(Text& why) {
    const u64 gui = Singleton(addr::kSMhGUIPtr);
    u64 windows, questions;
    u8 message;
    if (!gui || !Read(gui + kOpenRequests, windows) || !Read(gui + kQuestions, questions) || !Read(gui + kMessageBusy, message))
        return No(why, "the waiting windows cannot be read");
    if (windows) return No(why, "%llu windows wait to be opened", windows);
    if (questions) return No(why, "%llu questions or messages wait", questions);
    return !message || No(why, "a message or a question is open");
}

// The game's window with the item list of "receive all". 1 = open, opening or closing, 0 = closed, -1 = not known.
int ItemListBusy() {
    static u64 window;
    static i64 lookedAt = -1000;
    const u64 table = Exe() + kListTable;
    u64 now = 0;
    if (window && !(Read(window, now) && now == table)) window = 0;
    if (!window && gFrame - lookedAt >= 60) {
        lookedAt = gFrame;
        const u64 gui = Singleton(addr::kSMhGUIPtr), list = gui ? Ptr(gui + kActiveList) : 0;
        i32 n;
        u64 one;
        if (list && Read(gui + kActiveCount, n) && n <= 4096)
            for (i32 i = 0; i < n && !window && Read(list + static_cast<unsigned>(i) * 8ull, one); ++i)
                if (Read(one, now) && now == table) window = one;
    }
    i32 phase;
    u32 state;
    if (!window || !Read(window + kPhase, phase) || !Read(window + kState, state) || phase < 0 || phase > 3) return -1;
    return phase || (state & 0x10) ? 1 : 0;      // 0x10: asked to open
}

// ---------- does everything fit into the item box? ----------
struct Slot { u64 table; u32 id; i32 count; };
static_assert(sizeof(Slot) == 16);
struct Shelf { i32 category; u64 place; int first, slots; };               // a part of the item box; first: in gSlots
constexpr Shelf kShelves[] = {{0, 0x38A08, 0, 200}, {1, 0x39688, 200, 200}, {2, 0x3A308, 400, 1250}, {6, 0x3F128, 1650, 500}};
constexpr int kShelfCount = static_cast<int>(std::size(kShelves)), kMostInSlot = 9999;
Slot gSlots[2150];                                                         // a copy, new for every check
bool gShelfRead[kShelfCount];

struct Item { u32 id; int count, shelf; i64 before; };                     // of the results, every id once
struct Items { int count = 0; Item of[kMostResults]; };

const Slot* ReadShelf(int shelf) {
    const Shelf& s = kShelves[shelf];
    if (gShelfRead[shelf]) return gSlots + s.first;
    const u64 data = Singleton(addr::kSUserDataPtr), saves = data ? Ptr(data + addr::Save::kData) : 0;
    i32 save;
    if (!saves || !Read(data + addr::Save::kSlot, save) || save < 0 || save > 2) return nullptr;
    const u64 place = saves + static_cast<unsigned>(save) * addr::Save::kSlotSize + s.place;
    gShelfRead[shelf] = Read(place, gSlots + s.first, static_cast<unsigned>(s.slots) * sizeof(Slot));
    return gShelfRead[shelf] ? gSlots + s.first : nullptr;
}

void ForgetShelves() { std::fill(std::begin(gShelfRead), std::end(gShelfRead), false); }

i64 InItemBox(const Item& item) {                // all slots with it; -1 = cannot be read
    const Slot* s = ReadShelf(item.shelf);
    if (!s) return -1;
    i64 sum = 0;
    for (int i = 0; i < kShelves[item.shelf].slots; ++i) if (s[i].id == item.id) sum += s[i].count;
    return sum;
}

// True only when it is proven: for every item the stack, the game's own answer and the number of free slots allow it.
bool EverythingFits(const Box& b, Items& items, Text& report) {
    items.count = 0;
    for (const i32 result : b.ids) {
        const u32 id = static_cast<u32>(result);
        if (!id) continue;
        if (id == 0xFFFFFFFF) return No(report, "a result has no number");
        int i = 0;
        while (i < items.count && items.of[i].id != id) ++i;
        if (i == items.count) items.of[items.count++] = {id, 0, 0, 0};
        ++items.of[i].count;
    }
    ForgetShelves();
    int added[kShelfCount] = {};
    for (int k = 0; k < items.count; ++k) {
        Item& item = items.of[k];
        const i32 category = reinterpret_cast<i32 (*)(i32)>(Exe() + kBoxCategory)(static_cast<i32>(item.id));
        while (item.shelf < kShelfCount && kShelves[item.shelf].category != category) ++item.shelf;
        if (item.shelf == kShelfCount) return No(report, "item %u: category %d has no place in the item box", item.id, category);
        const Slot* const slots = ReadShelf(item.shelf);
        if (!slots) return No(report, "the item box (category %d) cannot be read", category);
        const Slot* const end = slots + kShelves[item.shelf].slots;
        const Slot* const stack = std::find_if(slots, end, [&](const Slot& s) { return s.id == item.id; });
        const u32 room = static_cast<u32>(reinterpret_cast<u64 (*)(i32, i32)>(Exe() + kBoxRoom)(static_cast<i32>(item.id), 1));
        if (stack != end) {
            const i64 most = std::min<i64>(std::max<i64>(0, i64{kMostInSlot} - stack->count), room);
            if (item.count > most) return No(report, "item %u: %d more, room for %lld (%d are there, the game says %u)", item.id, item.count,
                                             most, stack->count, room);
        } else {
            if (room != kMostInSlot) return No(report, "item %u: %d new ones, the game says room for %u", item.id, item.count, room);
            ++added[item.shelf];
        }
        item.before = InItemBox(item);
    }
    report.Add("%d kinds fit", items.count);
    for (int i = 0; i < kShelfCount; ++i) {
        if (!added[i]) continue;
        const Slot* const slots = ReadShelf(i);
        const int free = static_cast<int>(std::count_if(slots, slots + kShelves[i].slots, [](const Slot& s) { return !s.id; }));
        if (added[i] > free) return No(report, "category %d: %d new kinds, but only %d free slots", kShelves[i].category, added[i], free);
        report.Add(", %d of them new in category %d with %d free slots", added[i], kShelves[i].category, free);
    }
    return true;
}

// ---------- the appraisal box: one meld from its number to the closed box ----------
enum class Stage { Set, Saving, Drawing, Box };
constexpr const char* kStageNames[] = {"set", "saving", "drawing", "box"};
enum class Step { None, Receive, Appraise, Finish, TakenOver };
constexpr const char* kStepNames[] = {"do nothing", "receive", "appraise", "finish", ""};
enum class Left { NoRoom, Hold, Other };

struct Unchanged {                               // what must stay the same for some time before a step
    u8 flags[kFlagCount];
    i32 ids[kMostResults], results, cursor;
    u8 animPending, gridLock, listLock, cursorRead;
};

struct Watched {
    bool on = false;
    u64 menu = 0;
    i32 row = 0;
    int count = 0, passes = 0;
    bool dry = false, skipAppraisal = false;
    Stage stage = Stage::Set;
    i64 setAt = 0, stageAt = 0, openAt = 0, receiveAt = 0;
    int badReads = 0;
    bool opened = false, checked = false, handsOff = false, stopped = false, received = false, appraised = false, finished = false, chatted = false;
    i32 ids[kMostResults] = {};
    int given = 0;
    Unchanged seen = {};
    i64 seenFrame = -1, seenAt = 0;              // since when it is like that
    int animation = -1, stillFrames = 0;         // AnimationOver, and for how many frames it has been 1
    i64 stillAt = 0;
    char waiting[200] = "";                      // the last reason in the log
};
Watched gBox;
bool gBoxWorks;                                  // all checks at the start were good, and none failed since
bool gBoxBroke;                                  // it did work, until another mod changed one of the functions
const char* BoxOff(bool ja) {
    if (gBoxWorks) return nullptr;
    if (gBoxBroke)
        return ja ? "MOD 自身の安全のための確かめで止まりました。ゲームを起動し直すと、また使えます。"
                  : "Stopped by the mod's own safety check. Restart the game to use it again.";
    return ja ? "起動のときの確かめで、この働きは使えませんでした。" : "Not usable in this game start: its startup check failed.";
}
i64 gCalledFrame = -1;                           // one call of the game per frame at most
u8 gHeads[4][16];                                // the first bytes of these functions at the start
constexpr u64 kCalled[4] = {kBoxDecide, kReceiveAll, kBoxRoom, kBoxCategory};
enum Head : unsigned { kHeadDecide = 1, kHeadReceive = 2, kHeadFit = 4 | 8 };

__attribute__((format(printf, 1, 2))) void LetGo(const char* format, ...) {
    gBox.on = false;
    if (!Telling()) return;
    char why[300];
    va_list args;
    va_start(args, format);
    std::vsnprintf(why, sizeof why, format, args);
    va_end(args);
    Tell("BOX: no longer watched, %lld ms after the meld: %s", Ms() - gBox.setAt, why);
}

void BoxChat(const char* en, const char* ja) {   // one line per box at most
    if (gBox.chatted || gBox.dry || !gChatOn) return;
    gBox.chatted = true;
    Chat(en, ja);
}

void LeaveToPlayer(Left kind, const char* why) {
    if (gBox.handsOff) return;
    gBox.handsOff = true;
    Log("the appraisal box is left to the player%s: %s", gBox.dry ? " (dry run)" : "", why);
    char en[128], ja[160];
    if (kind == Left::NoRoom)
        return BoxChat("Appraisal box left to you: not everything fits in the item box", "鑑定BOX はそのままにしました（倉庫に入りきらないため）");
    if (kind == Left::Other)
        return BoxChat("Appraisal box left to you (for safety; see the log)", "鑑定BOX はそのままにしました（安全のため）");
    std::snprintf(en, sizeof en, "Appraisal box left to you (%s was held)", gHoldKey);
    std::snprintf(ja, sizeof ja, "鑑定BOX はそのままにしました（%s を押していたため）", gHoldKey);
    BoxChat(en, ja);
}

void StopBox(const char* why, bool noRoom) {
    if (gBox.stopped) return;
    gBox.stopped = true;
    Log("nothing more is done with this appraisal box: %s", why);
    if (noRoom) BoxChat("Appraisal box: some items did not fit and stay in the box", "鑑定BOX：倉庫に入りきらなかった分が残っています");
    else BoxChat("Appraisal box left to you (for safety; see the log)", "鑑定BOX はそのままにしました（安全のため）");
}

void TellBoxOff() {                              // once
    static bool told;
    if (told) return;
    told = true;
    if (gBoxBroke)
        Chat("MeldTicket40: the appraisal box is no longer gone through automatically until the game is restarted (for safety). "
             "The box works as usual.",
             "【錬金】鑑定BOX の自動は、安全のため、この起動のあいだ止めました。鑑定BOX はいつもどおり手で進められます");
    else
        Chat("MeldTicket40: the appraisal box is not gone through automatically in this game session (a start check failed; see MeldTicket40.log).",
             "【錬金】鑑定BOX の自動は、この起動では切れています（起動したときの確かめが合わなかったため）");
}

// Right before each call: the thread, the first bytes of what is called, the hold key. false = the box was let go or left.
bool CallAllowed(unsigned heads) {
    if (GetCurrentThreadId() != gFirstThread) {
        Block("the per-frame call moved to another thread");
        LetGo("the per-frame call moved to another thread");
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        u8 now[16];
        if (!(heads & (1u << i)) || (Read(Exe() + kCalled[i], now) && !std::memcmp(now, gHeads[i], sizeof now))) continue;
        Different("changed by another mod while the game runs; appraisal boxes are left to the player from now on", kCalled[i]);
        gBoxWorks = false;
        gBoxBroke = true;
        TellBoxOff();
        LetGo("the game's code was changed");
        return false;
    }
    if (!HoldKeyDown()) return true;
    LeaveToPlayer(Left::Hold, "the hold key was down right before a call");
    return false;
}

// Reads the box once more right before a call. false = "why" says what is different, and nothing is called.
bool SameBox(Box& b, Text& why) {
    if (!ReadBox(gBox.menu, gBox.row, b)) return No(why, "the menu cannot be read");
    return StillThere(b, why) && (Open(b) || No(why, "the box is no longer open"));
}

void DescribeResults(const Box& b, Text& to) {
    for (int i = 0; i < kMostResults; ++i) if (b.ids[i]) to.Add(" %d", b.ids[i]);
}

// The steps. false = the last look before the call was not good; true = done, or the box was left, stopped or let go.
bool Receive(Text& why) {
    if (!CallAllowed(kHeadReceive | kHeadFit)) return true;
    Box b;
    if (!SameBox(b, why)) return false;
    const Phase phase = PhaseOf(b);
    if (phase != Phase::NotAppraised && phase != Phase::Appraised) return No(why, "the box is now %s", NameOf(phase));
    if (std::memcmp(b.ids, gBox.ids, sizeof b.ids) != 0) return No(why, "the results changed");
    if (!CursorOnButtons(b)) return No(why, "the cursor is not on a button");
    if (gBox.received) return No(why, "it was done already");
    static Items items{};
    Text report;
    if (!EverythingFits(b, items, report)) {
        LeaveToPlayer(Left::NoRoom, report.s);
        return true;
    }
    const int results = b.Left();
    gBox.receiveAt = Ms();
    gBox.received = true;
    Tell("BOX: %s %d results, %lld ms after it opened, box %s, cursor %d; %s", gBox.dry ? "WOULD receive" : "receive", results,
         gBox.receiveAt - gBox.openAt, NameOf(phase), b.cursor, report.s);
    if (gBox.dry) {
        gBox.given = results;
        return true;
    }

    // what the game's list keeps for its Yes: the method table of the function, and the menu
    alignas(16) u64 closure[8] = {Exe() + kReceiveTable, gBox.menu};
    u32 unused[2] = {};
    i32 answer[2] = {};                          // 0 = Yes
    gCalledFrame = gFrame;
    reinterpret_cast<void (*)(u64*, u32*, i32*)>(Exe() + kReceiveAll)(closure, unused, answer);

    const bool read = ReadBox(gBox.menu, gBox.row, b) && b.read;
    const int left = read ? b.Left() : -1;
    gBox.given = results - std::max(left, 0);
    if (Telling()) {
        Text moved;
        ForgetShelves();
        int arrived = 0;
        for (int i = 0; i < items.count; ++i) {
            const Item& item = items.of[i];
            const i64 after = InItemBox(item);
            arrived += after - item.before == item.count ? item.count : 0;
            moved.Add(" %u: %lld -> %lld%s", item.id, item.before, after,
                      after - item.before == item.count ? "," : " (NOT AS MANY AS EXPECTED),");
        }
        Tell("BOX: %d results left in the box, %d arrived in the item box:%s", left, arrived, moved.s);
    }
    if (left < 0) StopBox("the results cannot be read after receiving them", false);
    if (left > 0) {
        No(why, "%d results are still in it after receiving them", left);
        StopBox(why.s, true);
    }
    return true;
}

void Done() {
    const i64 now = Ms();
    Tell("BOX DONE: %d results put into the item box; open %lld ms after the meld, received after %lld more, closed after %lld more", gBox.given,
         gBox.openAt - gBox.setAt, gBox.receiveAt - gBox.openAt, now - gBox.receiveAt);
    char en[96], ja[96];
    std::snprintf(en, sizeof en, "Melding results: %d items put into the item box", gBox.given);
    std::snprintf(ja, sizeof ja, "錬金の結果 %d 個を倉庫に入れました", gBox.given);
    BoxChat(en, ja);
    gBox.on = false;
}

// The box Decide on the first button. It tests in this order: empty -> close; not appraised -> appraise; otherwise the list or the question
// about selling, so it is called in these two cases only.
void PressFirstButton(const Box& b) {
    gCalledFrame = gFrame;
    reinterpret_cast<void (*)(u64, u32, u64)>(Exe() + kBoxDecide)(gBox.menu, static_cast<u32>(b.ends[0]), 0);
}

bool Finish(Text& why) {
    if (!CallAllowed(kHeadDecide)) return true;
    Box b;
    if (!SameBox(b, why)) return false;
    if (!b.Empty()) return No(why, "the box is not empty");
    if (!GridAsExpected(b)) return No(why, "the grid changed");
    if (!gBox.received || gBox.finished) return No(why, "not received yet, or closed already");
    gBox.finished = true;
    Tell("BOX: %s the empty box, %lld ms after receiving", gBox.dry ? "WOULD close" : "close", Ms() - gBox.receiveAt);
    if (gBox.dry) return true;
    PressFirstButton(b);
    if (ReadBox(gBox.menu, gBox.row, b) && b.gridRead && b.gridLock == 1 && b.listRead && !b.listLock) Done();
    return true;                                 // otherwise the next frame sees whether it is closed
}

bool Appraise(Text& why) {
    if (!CallAllowed(kHeadDecide)) return true;
    Box b;
    if (!SameBox(b, why)) return false;
    if (PhaseOf(b) != Phase::NotAppraised) return No(why, "the box is now %s", NameOf(PhaseOf(b)));
    if (std::memcmp(b.ids, gBox.ids, sizeof b.ids) != 0) return No(why, "the results changed");
    if (!GridAsExpected(b)) return No(why, "the grid changed");
    if (!gBox.checked || gBox.appraised || gBox.received) return No(why, "not checked, or done already");
    gBox.appraised = true;
    Tell("BOX: %s, %lld ms after it opened", gBox.dry ? "WOULD appraise" : "appraise", Ms() - gBox.openAt);
    if (gBox.dry) return true;
    PressFirstButton(b);
    if (ReadBox(gBox.menu, gBox.row, b)) Tell("BOX: the game is now %s", NameOf(PhaseOf(b)));
    return true;
}

// The step that is wanted now. Receive only before the own receiving, finish only after it.
Step Wanted(Phase phase) {
    switch (phase) {
        case Phase::NotAppraised:
            return gBox.received ? Step::None : gBox.skipAppraisal ? Step::Receive : gBox.appraised ? Step::None : Step::Appraise;
        case Phase::Appraised: return gBox.received ? Step::None : Step::Receive;
        case Phase::Empty: return !gBox.received ? Step::TakenOver : gBox.finished ? Step::None : Step::Finish;
        default: return Step::None;
    }
}

// True when the step may be done in this frame.
bool Quiet(const Box& b, Phase phase, Step step, int list, Text& why) {
    const i64 now = Ms(), frames = gSettings[kStableFrames].I(), ms = gSettings[kStableMs].I();
    if (b.animPending) return No(why, "an animation of the box waits");
    if (b.Is(kStepA) || b.Is(kStepB) || b.Is(kStepC)) return No(why, "the menu still has a step to do");
    if (b.phase != 2) return No(why, "the menu is not open (phase %d)", b.phase);
    if ((b.input >> 10 & 1) || !(b.focus[0] || b.focus[1])) return No(why, "the menu is not in front");
    if (list) return No(why, list > 0 ? "the item list is open" : "the window of the item list was not found");
    if (!NothingWaits(why)) return false;
    if (gBox.stillFrames < frames || now - gBox.stillAt < ms)
        return No(why, gBox.stillFrames ? "the animation has just ended" :
                  gBox.animation < 0 ? "the animation cannot be read" : "an animation plays");
    if (gFrame - gBox.seenFrame < frames || now - gBox.seenAt < ms) return No(why, "the box has just changed");
    if (step == Step::Receive && !CursorOnButtons(b)) return No(why, "the cursor is not on a button");
    if ((step == Step::Finish || step == Step::Appraise) && !GridAsExpected(b)) return No(why, "the grid changed");
    if (gCalledFrame == gFrame) return No(why, "one call per frame");
    return step != Step::None || No(why, "nothing to do while the box is %s", NameOf(phase));
}

void Sample(const Box& b) {
    const i64 now = Ms();
    gBox.animation = AnimationOver(gBox.menu);
    if (gBox.animation != 1) gBox.stillFrames = 0;
    else if (!gBox.stillFrames++) gBox.stillAt = now;
    Unchanged u{};
    std::memcpy(u.flags, b.menu.flags, sizeof u.flags);
    std::memcpy(u.ids, b.ids, sizeof u.ids);
    u.results = b.results;
    u.cursor = b.cursor;
    u.animPending = b.animPending;
    u.gridLock = b.gridLock;
    u.listLock = b.listLock;
    u.cursorRead = b.cursorRead;
    if (gBox.seenFrame >= 0 && !std::memcmp(&u, &gBox.seen, sizeof u)) return;
    gBox.seen = u;
    gBox.seenFrame = gFrame;
    gBox.seenAt = now;
}

void BoxOpened(const Box& b) {
    gBox.opened = true;
    gBox.openAt = Ms();
    std::memcpy(gBox.ids, b.ids, sizeof gBox.ids);
    if (Telling()) {
        Text state, results;
        Describe(b, state);
        DescribeResults(b, results);
        Tell("BOX OPEN %lld ms after the meld: %s; results:%s", gBox.openAt - gBox.setAt, state.s, results.s);
    }
    if (gBox.handsOff) return;
    Text why;
    if (gBox.count < 1 || gBox.count > kMostResults || b.results != gBox.count || b.Left() != gBox.count) {
        No(why, "it holds %d results (%d), but %d tickets were used", b.Left(), b.results, gBox.count);
        return LeaveToPlayer(Left::Other, why.s);
    }
    if (!GridAsExpected(b)) {
        No(why, "its grid is not as expected (%d, %d, %d)", b.ends[0], b.ends[1], b.cells);
        return LeaveToPlayer(Left::Other, why.s);
    }
    if (!CallAllowed(kHeadFit)) return;
    static Items items{};
    if (!EverythingFits(b, items, why)) return LeaveToPlayer(Left::NoRoom, why.s);
    gBox.checked = true;
    Tell("BOX: everything fits: %s", why.s);
}

void BoxClosed() {
    if (gBox.finished && !gBox.dry) return Done();
    LetGo("the box was closed%s", gBox.dry ? " (dry run)" : gBox.handsOff ? "; it was left to the player" :
          gBox.stopped ? " after the mod had stopped" : " by hand");
}

void WhileOpen(const Box& b) {
    if (!Open(b)) return BoxClosed();
    if (!gBox.opened) {
        BoxOpened(b);
        if (!gBox.on) return;
    }
    Sample(b);
    const Phase phase = PhaseOf(b);
    const int list = ItemListBusy();
    if (gBox.handsOff || gBox.stopped) return;
    if (gBox.finished && !gBox.dry) return StopBox("it is still open a frame after it was closed", false);

    // the player takes over
    if (HoldKeyDown()) return LeaveToPlayer(Left::Hold, "the hold key was down while it was open");
    if (!gBox.received && std::memcmp(b.ids, gBox.ids, sizeof b.ids) != 0)
        return LeaveToPlayer(Left::Other, "the results changed: one was received, or all were sold, by hand");
    if (list == 1 && !(gBox.dry && gBox.received)) return LeaveToPlayer(Left::Other, "\"receive all\" was pressed by hand");

    const Step step = Wanted(phase);
    if (step == Step::TakenOver) return LeaveToPlayer(Left::Other, "it became empty by hand");
    Text why;
    bool done = Quiet(b, phase, step, list, why);
    if (done) done = step == Step::Receive ? Receive(why) : step == Step::Appraise ? Appraise(why) : Finish(why);
    if (done) why.s[0] = 0;
    if (!std::strncmp(why.s, gBox.waiting, sizeof gBox.waiting - 1)) return;
    std::snprintf(gBox.waiting, sizeof gBox.waiting, "%s", why.s);
    if (done || !Telling()) return;
    Text state;
    Describe(b, state);
    Tell("BOX: wants to %s, waits: %s | %s", kStepNames[static_cast<int>(step)], why.s, state.s);
}

// The stages before the box. Gives the next one, or in "why" the reason to stop watching.
Stage NextStage(const Box& b, i64 since, const char*& why) {
    const bool drawing = b.Is(kDrawing), saving = b.Is(kSaving);
    switch (gBox.stage) {
        case Stage::Set:
            if (drawing) return Stage::Drawing;
            if (saving) return Stage::Saving;
            if (!b.rowCount) why = "the meld was not confirmed (No, or cancelled)";
            else if (since > 30000) why = "the meld was not confirmed within 30 s";
            break;
        case Stage::Saving:
            if (drawing) return Stage::Drawing;
            if (!saving && Open(b)) return Stage::Box;
            if (since > 60000) why = "the save did not lead to the draws within 60 s";
            break;
        case Stage::Drawing:
            if (!drawing && Open(b)) return Stage::Box;
            if (!drawing) why = "there is no box after the draws";
            else if (since > 60000) why = "the draws did not end within 60 s";
            break;
        case Stage::Box: break;
    }
    return gBox.stage;
}

void BoxTick(i64 gap) {
    if (!gBox.on) return;
    if (gap > 2000) return LetGo("the per-frame call did not run for %lld ms", gap);
    if (!gReady || !gEnabled) return LetGo("Enabled is off");
    if (!gSettings[kBoxAuto].On()) return LetGo("BoxAuto is off");
    if (gBlocked.load() || !gBoxWorks) return LetGo("the mod stopped for safety");
    if (gPasses != gBox.passes) return LetGo("a Decide went to the game, that meld is the game's own");
    Box b;
    Text why;
    if (!ReadBox(gBox.menu, gBox.row, b)) return LetGo("the menu cannot be read");
    if (!StillThere(b, why)) return LetGo("%s", why.s);
    if (b.menu.mode != kMode4 || b.menu.copy != kMode4) return LetGo("the ticket list was closed (mode %d/%d)", b.menu.mode, b.menu.copy);
    if (gBox.stage != Stage::Box) {
        if (!gBox.handsOff && HoldKeyDown()) LeaveToPlayer(Left::Hold, "the hold key was down during the meld");
        const char* stop = nullptr;
        const i64 now = Ms();
        const Stage next = NextStage(b, now - gBox.stageAt, stop);
        if (stop) {                              // three times in a row: one look may fall into the middle of a change
            if (++gBox.badReads >= 3) LetGo("%s", stop);
            return;
        }
        gBox.badReads = 0;
        if (next != gBox.stage) {
            Tell("MELD: %s -> %s, %lld ms after the number was set", kStageNames[static_cast<int>(gBox.stage)], kStageNames[static_cast<int>(next)],
                 now - gBox.setAt);
            gBox.stage = next;
            gBox.stageAt = now;
        }
        if (next != Stage::Box) return;
    }
    WhileOpen(b);
}

void WatchBox(const Press& p, i32 count, bool good) {
    if (gBox.on) LetGo("a new meld was set");
    if (!gSettings[kBoxAuto].On()) return Tell("BOX: BoxAuto is off, the box is left to the player");
    if (!gBoxWorks) {
        Tell("BOX: left to the player, because the game's code is not the expected one");
        return TellBoxOff();
    }
    if (!good) return Tell("BOX: left to the player, because the number was not as expected right after it was set");
    gBox = {};
    gBox.on = true;
    gBox.menu = p.menu;
    gBox.row = p.row;
    gBox.count = count;
    gBox.passes = gPasses;
    gBox.dry = gSettings[kDryRun].On();
    gBox.skipAppraisal = gSettings[kSkipAppraisal].On();
    gBox.setAt = gBox.stageAt = Ms();
}

// ---------- every frame ----------
void SetNumber() {
    Press p;
    {
        const Turn turn;
        if (!gIsPending || gFrame <= gPending.frame) return;
        p = gPending;
        gIsPending = false;
    }
    const i64 now = Ms();
    const auto dropped = [&](const char* why, bool passNext) {             // the next press within 10 s opens the number screen
        if (passNext) gPassNextUntil = now + 10000;
        Tell("press #%d dropped after %lld ms, nothing was done: %s", p.number, now - p.ms, why);
    };
    if (gFrame - p.frame > 5 || now - p.ms > 1000) return dropped("it is too old", true);
    if (!gReady || !gEnabled) return dropped("Enabled is off", false);
    if (HoldKeyDown()) return dropped("the hold key is down now", true);
    const char* wrong = GetCurrentThreadId() != gFirstThread ? "the per-frame call moved to another thread" : TicketCodeChanged();
    if (wrong) {
        Block(wrong);
        return dropped(wrong, false);
    }
    Menu m;
    Text why, seen;
    if (!ReadMenu(p.menu, m)) return dropped("the menu cannot be read", true);
    if (!MayMeld(m, p.row, p.ticket, why)) return dropped(why.s, true);
    const i32 have = ItemCount(p.ticket), count = std::min(have, static_cast<i32>(gSettings[kMaxTickets].I()));
    if (count <= 0) return dropped("there is no such ticket in the item box", true);

    gCalledFrame = gFrame;
    {
        const Turn turn;                         // before the call: a press on another thread in this moment belongs to this meld
        gLast = {p.menu, p.row, count, now};
    }
    reinterpret_cast<void (*)(u64, i32)>(Exe() + kSetCount)(p.menu, count);

    const bool good = ReadMenu(p.menu, m) && m.rowRead && m.count == count && m.copy == kMode4;
    Describe(m, seen);
    Tell("MELD: %d of %d tickets %d set %lld ms after press #%d%s | %s", count, have, p.ticket, now - p.ms, p.number,
         good ? "" : " (NOT AS EXPECTED)", seen.s);
    char en[64], ja[96];
    std::snprintf(en, sizeof en, "Using %d melding tickets", count);
    std::snprintf(ja, sizeof ja, "錬金チケットを %d 枚使います", count);
    Chat(en, ja);
    WatchBox(p, count, good);
}

bool gTellOff;                                   // the start failed because another mod is at the same place: the player is told once

void Tick() {
    if (gTellOff) {
        if (!MainPlayer()) return;               // nobody sees the chat before that
        ShowChat();
        return StopWorking("another mod changes the same place of the game");
    }
    const i64 now = Ms(), last = gLastTick.load();
    const DWORD thread = GetCurrentThreadId();
    if (!gFirstThread) gFirstThread = thread;
    ++gFrame;
    gTickThread = thread;
    gLastTick = now;
    WriteNotes();
    ShowChat();
    SetNumber();
    BoxTick(last < 0 ? 0 : now - last);
    bool chats;
    {
        const Turn turn;
        chats = gChatCount != 0;
    }
    if (const char* why = gBlocked.load(); why && !chats) {
        WriteNotes();
        StopWorking(why);
    }
}

// ---------- the mod ----------
void Changed() {
    static char known[sizeof gHoldKey] = "?";
    if (std::strcmp(known, gHoldKey) != 0) {
        std::strcpy(known, gHoldKey);
        int code = KeyFromSplName(known);
        if (!*known || !_stricmp(known, "none") || !_stricmp(known, "off")) code = 0;
        else if (code <= VK_XBUTTON2 || code > 0xFF) {                     // a single key of the keyboard only
            Log("HoldKeyForNormal: \"%s\" is not the name of a single key; Shift is used", known);
            code = VK_SHIFT;
        }
        gHoldCode = code;
    }
    gChatOn = gSettings[kMessages].On();
    gJapanese = !_stricmp(gLanguage, "ja");
    gDryRun = gSettings[kDryRun].On();
    const bool on = gSettings[kEnabled].On();
    if (gEnabled.exchange(on) && !on) Drop("Enabled was switched off");
}

bool Start() {
    if (!TicketCodeAsExpected()) {
        u8 first;
        if (!Read(Exe() + kDecide, first) || (first != 0xE9 && first != 0xFF) || !gChatOn) return false;
        Chat("MeldTicket40 is off (another mod changes the same place of the game).",
             "【錬金】MeldTicket40 は止まっています（ほかの MOD が、ゲームの同じ所を変えています）");
        gTellOff = true;
        return true;
    }
    gBoxWorks = BoxCodeAsExpected();
    for (int i = 0; i < 4; ++i) gBoxWorks &= Read(Exe() + kCalled[i], gHeads[i]);
    if (!gBoxWorks) Log("appraisal boxes are left to the player in this game start; the tickets work as usual");

    HookSpot spot{Exe() + kDecide, {}, 6};
    std::memcpy(spot.start, kDecideStart, sizeof spot.start);
    HookRequest hook{spot, reinterpret_cast<void*>(&OnDecide), reinterpret_cast<void**>(&gDecide), "Decide on a ticket", HookState::Busy};
    // on top of another mod's hook, set in this very moment: like the SharpPluginLoader version, this one does nothing then
    gReady = InstallHooks(&hook, 1) && hook.state == HookState::Ok;
    return gReady;
}

void Stop() {                                    // every press goes to the game from now on
    gReady = false;
    Drop("the mod is stopped");
    if (gBox.on) LetGo("the mod is stopped");
    WriteNotes();
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "MeldTicket40", .version = MOD_VERSION, .splDll = "MeldTicket40.dll",
    .titleEn = "Meld Ticket 40", .titleJa = "錬金チケットをまとめて使う",
    .aboutEn = "Uses many melding tickets at once, without the number screen. Hold Shift to get the game's own screen.",
    .aboutJa = "錬金チケットを、枚数を選ぶ画面なしでまとめて使います。Shift を押している間は、いつもの画面が出ます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
