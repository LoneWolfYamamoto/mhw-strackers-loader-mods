// Fast Load (FastLoad), the version for Stracker's Loader.
//
// Shorter loading screens, in two parts:
//
//   1. V-Sync off while loading. While the game waits for the next screen refresh it holds a lock that it also needs to make a new texture. So
//      with V-Sync on it often gets only one new texture per refresh. While an area is loading, this mod sets the renderer's V-Sync number (the
//      one that the game's own option sets) to 0. Half a second after the loading the player's number comes back, at the latest after 90 seconds.
//      The file with the game's options is not touched. With V-Sync off in the options there is nothing to do.
//   2. No departure wait when alone. Online, the loader of a field sets a timer to 2 seconds in its step 14 and counts it down in step 15. When
//      the own hunter is the only one in the quest session, the timer is set to 0. With others, or when anything cannot be read, it stays: they
//      get the message that this player has loaded just before it.
//
// The SharpPluginLoader version has two more parts, which make SharpPluginLoader itself and its mods start faster. Without it there is nothing
// to make faster, so they are not here.
//
// Nothing of the game is called or hooked. At the start the code that uses the places below is compared with the expected bytes; a part that does
// not find them stays off and says so in the menu.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

void DrawLastLoading(const Ui& ui);
const char* VsyncOff(bool ja);                   // why the row is grey, null = it is not
const char* WaitOff(bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "LastLoading", .kind = Kind::Panel, .panel = DrawLastLoading},
    {.section = "Settings", .key = "VsyncOffWhileLoading", .value = 1, .en = "V-Sync off while loading", .ja = "読み込み中は V-Sync を切る",
     .helpEn = "It comes back when the loading is done. The game's own setting is not changed.",
     .helpJa = "読み込みが終わると元に戻ります。ゲームの設定は変わりません。", .grey = VsyncOff},
    {.section = "Settings", .key = "CutDepartWait", .value = 1, .en = "No departure wait when alone", .ja = "1 人のとき、出発の待ちを省く",
     .helpEn = "The 2 seconds at the end of the loading into a quest. They stay while other hunters are in the quest.",
     .helpJa = "クエストに向かう読み込みの最後の 2 秒の待ちです。ほかのハンターがいるときは省きません。", .grey = WaitOff},
};
enum { kEnabled, kLastLoading, kVsync, kWait, kSettingCount };
static_assert(std::size(gSettings) == kSettingCount);

bool On(int part) { return gSettings[kEnabled].On() && gSettings[part].On(); }

// A short text that grows; what does not fit is left out.
template <int kRoom> struct Line {
    char text[kRoom] = {};
    bool Empty() const { return !text[0]; }
    void Clear() { text[0] = 0; }
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        const std::size_t n = std::strlen(text);
        va_list values;
        va_start(values, format);
        std::vsnprintf(text + n, kRoom - n, format, values);
        va_end(values);
    }
    void AddBytes(const u8* bytes, int count) { for (int i = 0; i < count; ++i) Add(" %02X", bytes[i]); }
};

template <class T> T Get(u64 address, T otherwise) {
    T v{};
    return address && Read(address, v) ? v : otherwise;
}

// ---------- what is checked at the start ----------
Line<200> gVsyncProblem, gWaitProblem;           // empty = the part works, else why it does not

template <class T> T At(const u8* code, int place) {
    T v;
    std::memcpy(&v, code + place, sizeof v);
    return v;
}
bool Has(const u8* code, int place, std::initializer_list<u8> bytes) { return std::equal(bytes.begin(), bytes.end(), code + place); }

constexpr u64 kVsyncOption = 0x440160, kVsyncSetter = 0x229C3B0;             // what the option calls, and the function that this one jumps to
constexpr u64 kVsyncNumber = 0x1F51C;            // of the renderer: 0 = V-Sync off, 1..3 = every 1..3 screen refreshes

void CheckVsync(Line<200>& problem) {
    u8 option[15];                               // movzx edx, cl; mov rcx, [the renderer]; jmp the setter
    if (!Read(Exe() + kVsyncOption, option)) return problem.Add("V-Sync option code differs: unreadable");
    if (!Has(option, 0, {0x0F, 0xB6, 0xD1, 0x48, 0x8B, 0x0D}) || option[10] != 0xE9) {
        problem.Add("V-Sync option code differs:");
        return problem.AddBytes(option, sizeof option);
    }
    if (kVsyncOption + 10 + static_cast<u64>(static_cast<std::int64_t>(At<int>(option, 6))) != addr::kSMhRenderPtr)
        return problem.Add("the V-Sync option uses another object");
    if (kVsyncOption + 15 + static_cast<u64>(static_cast<std::int64_t>(At<int>(option, 11))) != kVsyncSetter)
        return problem.Add("the V-Sync option calls another setter");

    // eax = edx below 4 ? edx : 0; when it is another number than the one at +0x1F51C, it goes there; ret
    constexpr u8 kSetter[] = {0x33, 0xC0, 0x83, 0xFA, 0x04, 0x0F, 0x42, 0xC2, 0x39, 0x81, 0x1C, 0xF5,
                              0x01, 0x00, 0x74, 0x06, 0x89, 0x81, 0x1C, 0xF5, 0x01, 0x00, 0xC3};
    u8 setter[sizeof kSetter];
    if (!Read(Exe() + kVsyncSetter, setter)) return problem.Add("V-Sync setter differs: unreadable");
    if (std::memcmp(setter, kSetter, sizeof setter) == 0) return;
    problem.Add("V-Sync setter differs:");
    problem.AddBytes(setter, sizeof setter);
}

constexpr u64 kFieldLoader = 0x24AE70;           // the function with the steps of the area class aStage
constexpr int kLoadStep = 0x08, kLoadTimer = 0xE54;          // in an aStage: byte, float
constexpr int kQuestSession = 0x258, kLobbySession = 0x260;  // of the network object: two pointers
constexpr int kSessionData = 0x10, kSessionPlaces = 0x380;   // of a session: pointer, int
constexpr int kDataOnline = 0xBFF0, kDataMembers = 0x66D0, kMemberSize = 0x130;          // of its data; the first byte of a member is 0 = nobody

void CheckWait(Line<200>& problem) {
    // movss xmm0, [a constant]; movss [rdi+0xE54], xmm0: with the constant 2.0 it must be there exactly once
    static u8 code[0x1000];
    if (!Read(Exe() + kFieldLoader, code)) return problem.Add("aStage step function not readable");
    int found = 0;
    for (int i = 0; i + 16 <= static_cast<int>(sizeof code); ++i) {
        if (!Has(code, i, {0xF3, 0x0F, 0x10, 0x05}) || !Has(code, i + 8, {0xF3, 0x0F, 0x11, 0x87}) || At<int>(code, i + 12) != kLoadTimer) continue;
        const u64 constant = Exe() + kFieldLoader + static_cast<u64>(static_cast<std::int64_t>(i) + 8 + At<int>(code, i + 4));
        found += Get(constant, 0.0f) == 2.0f;
    }
    if (found != 1) return problem.Add("the 2.0 s store at +0xE54 was found %d times (expected 1)", found);

    // the game's own test whether a session is online uses the same places
    u8 online[84];
    if (!Read(Exe() + addr::kNetInSession.rva, online)) return problem.Add("online check not readable");
    if (!Has(online, 0, {0x81, 0xFA}) || !Has(online, 19, {0x4C, 0x8B, 0x05})) return problem.Add("online check bytes differ");
    if (!Has(online, 28, {0x49, 0x8B, 0x88}) || At<int>(online, 31) != kQuestSession) return problem.Add("online check: 0x258 not found");
    if (!Has(online, 48, {0x4D, 0x8B, 0x80}) || At<int>(online, 51) != kLobbySession) return problem.Add("online check: 0x260 not found");
    if (!Has(online, 74, {0x0F, 0xB6, 0x80}) || At<int>(online, 77) != kDataOnline) return problem.Add("online check: 0xBFF0 not found");
    if (addr::kNetInSession.rva + 26 + static_cast<u64>(static_cast<std::int64_t>(At<int>(online, 22))) != addr::kSMhNetworkPtr)
        problem.Add("the network object is somewhere else");
}

// ---------- V-Sync ----------
bool ReadNumber(u32& v) {
    const u64 renderer = Ptr(Exe() + addr::kSMhRenderPtr);
    return renderer && Read(renderer + kVsyncNumber, v);
}
bool WriteNumber(u32 v) {
    const u64 renderer = Ptr(Exe() + addr::kSMhRenderPtr);
    return renderer && Write(renderer + kVsyncNumber, v);
}

// Decides in every frame whether the number has to be 0 (loading) or the player's own one.
class VsyncGate {
public:
    bool Held() const { return held_; }          // V-Sync is off because of this mod
    u32 Own() const { return own_; }

    bool Step(bool loading, double now) {        // gives Held()
        if (!loading) since_ = -1;
        else if (since_ < 0) since_ = now;
        const bool stuck = loading && now - since_ > kMostSeconds;
        if (loading && !stuck) last_ = now;
        const bool wanted = !stuck && now - last_ <= kLonger;
        u32 number;
        if (!ReadNumber(number)) return held_;
        if (!wanted) GiveBack(number);
        else if (number >= 1 && number <= 3 && WriteNumber(0)) {     // 0 = off, by the player or by this mod; anything else is no V-Sync number
            own_ = number;
            held_ = true;
        }
        return held_;
    }
    void Release() {
        u32 number;
        if (held_ && ReadNumber(number)) GiveBack(number);
    }
private:
    static constexpr double kLonger = 0.5;       // s, after a loading: the way to the hub is several of them in a row
    static constexpr double kMostSeconds = 90;   // a "loading" that never ends: V-Sync comes back, until the next one

    void GiveBack(u32 number) {                  // when it is not 0 any more, the player or the game has set it in the meantime: that stays
        if (held_ && (number != 0 || WriteNumber(own_))) held_ = false;
    }
    u32 own_ = 0;
    bool held_ = false;
    double since_ = -1, last_ = -1e9;
};
VsyncGate gGate;

// ---------- the departure wait ----------
// The network object has two sessions. The one at +0x258 is the quest's: not online in the hub, 1 to 4 members in a quest. The one at +0x260 is
// the lobby's: online from the title screen on. The game's own test (exe+0x1B02720) shows which is which.
constexpr int kOffline = -1, kUnreadable = -2;

int Members(u64 network, int session) {          // how many hunters are in it, or one of the two above
    u64 s, data;
    u8 online;
    int places;
    if (!Read(network + static_cast<u64>(session), s)) return kUnreadable;
    if (!s) return kOffline;
    if (!Read(s + kSessionData, data)) return kUnreadable;
    if (!data) return kOffline;
    if (!Read(data + kDataOnline, online)) return kUnreadable;
    if (!(online & 1)) return kOffline;
    if (!Read(s + kSessionPlaces, places) || places < 1 || places > 16) return kUnreadable;
    static u8 members[16 * kMemberSize];
    if (!Read(data + kDataMembers, members, static_cast<std::size_t>(places) * kMemberSize)) return kUnreadable;
    int count = 0;
    for (int i = 0; i < places; ++i) count += members[i * kMemberSize] != 0;
    return count;
}

void AddMembers(Line<80>& to, const char* name, int members) {
    if (members >= 0) to.Add("%s %d", name, members);
    else to.Add("%s %s", name, members == kOffline ? "offline" : "not readable");
}

// True only when the quest session is online and has exactly one hunter in it. Else "why" says why the wait stays.
bool Alone(Line<80>& why, Line<80>& sessions) {
    const u64 network = Ptr(Exe() + addr::kSMhNetworkPtr);
    if (!network) {
        why.Add("network object not readable");
        sessions.Add("-");
        return false;
    }
    const int quest = Members(network, kQuestSession);
    AddMembers(sessions, "quest session", quest);
    AddMembers(sessions, ", lobby", Members(network, kLobbySession));
    if (quest == 1) return true;
    if (quest == kOffline) why.Add("the quest session is not online");
    else if (quest == kUnreadable) why.Add("the quest session could not be read");
    else if (quest == 0) why.Add("nobody in the quest session yet");
    else why.Add("%d hunters in the quest session", quest);
    return false;
}

constexpr int kWaitStep = 15;
constexpr float kLongestWait = 2.5f;             // the game's own is 2 s; another number is not this wait
u64 gField;                                      // the aStage that is loading, 0 = none
Line<240> gWaitTold;                             // what was done with its wait, empty = it did not come yet
int gCuts;                                       // how often 0 was written into its timer

void CutWait(u64 areas, u64 field) {
    if (field != gField) {
        gField = field;
        if (field) {
            gWaitTold.Clear();
            gCuts = 0;
        }
    }
    float left;
    if (!field || Get(field + kLoadStep, u8{0}) != kWaitStep || !Read(field + kLoadTimer, left)) return;
    const double seconds = static_cast<double>(left);
    Line<80> why, sessions;
    if (gWaitTold.Empty()) {
        const int stage = Get(areas + addr::Area::kStage, 0);
        if (!(left > 0 && left <= kLongestWait)) gWaitTold.Add("no wait (%.3f)", seconds);
        else if (stage >= 300 && stage < 400) gWaitTold.Add("kept %.2f s (hub %d)", seconds, stage);
        else if (!Alone(why, sessions)) gWaitTold.Add("kept %.2f s (%s; %s)", seconds, why.text, sessions.text);
        else if (!Write(field + kLoadTimer, 0.0f)) gWaitTold.Add("the timer could not be written");
        else {
            gCuts = 1;
            gWaitTold.Add("CUT %.2f s (%s)", seconds, sessions.text);
        }
    } else if (gCuts > 0 && gCuts < 4 && left > 0.05f && Alone(why, sessions) && Write(field + kLoadTimer, 0.0f)) {
        ++gCuts;
        gWaitTold.Add(", again at %.2f s", seconds);
    }
}

// ---------- the time of a loading ----------
// From the first area that is not ready until all of them have been ready for a second.
struct Loading {
    bool is = false;
    double since = 0, readyAt = 0;               // readyAt 0 = not ready
    int frames = 0, framesOff = 0, from = 0;
} gLoading;
double gLastSeconds;                             // of the last one, 0 = there was none

void Follow(u64 areas, bool loading, bool vsyncOff, double now) {
    constexpr int kStageFrom = 0xD324;
    Loading& l = gLoading;
    if (loading && !l.is) {
        l = {.is = true, .since = now, .from = Get(areas + kStageFrom, 0)};
        if (!gField) gWaitTold.Clear();
    }
    if (!l.is) return;
    if (loading) {
        l.readyAt = 0;
        ++l.frames;
        l.framesOff += vsyncOff;
        return;
    }
    if (l.readyAt == 0) l.readyAt = now;
    if (now - l.readyAt < 1) return;
    l.is = false;
    gLastSeconds = l.readyAt - l.since;

    Line<120> vsync;
    u32 number;
    if (!gVsyncProblem.Empty() || !gSettings[kVsync].On()) vsync.Add(" (part off)");
    else if (gGate.Held()) vsync.Add(" and STILL OFF");
    if (!ReadNumber(number)) vsync.Add(", number not readable");
    else if (l.framesOff) vsync.Add(", number now %u, yours %u", number, gGate.Own());
    else vsync.Add(", number now %u", number);
    Detail("LOAD %d -> %d: %.3f s, %d frames (%.0f per s), V-Sync off in %d of them%s; departure wait: %s", l.from,
           Get(areas + addr::Area::kStage, 0), gLastSeconds, l.frames, gLastSeconds > 0 ? l.frames / gLastSeconds : 0.0, l.framesOff, vsync.text,
           gWaitTold.Empty() ? "none" : gWaitTold.text);
    gWaitTold.Clear();
}

// ---------- the menu ----------
void DrawLastLoading(const Ui& ui) {
    Line<80> line;
    line.Add(ui.ja ? "直前の読み込み：%.1f 秒" : "Last loading: %.1f s", gLastSeconds);
    if (gLastSeconds > 0) ui.text(kUiGreen, line.text);
    ui.gap();
}

const char* Why(const Line<200>& problem, Line<280>& to, bool ja) {
    if (problem.Empty()) return nullptr;
    to.Clear();
    to.Add("%s%s", ja ? "いまは使えません：" : "Not possible now: ", problem.text);
    return to.text;
}
const char* VsyncOff(bool ja) {
    static Line<280> text;
    return Why(gVsyncProblem, text, ja);
}
const char* WaitOff(bool ja) {
    static Line<280> text;
    return Why(gWaitProblem, text, ja);
}

// ---------- once per frame ----------
bool IsField(u64 area) {                         // the class aStage itself: the areas of the hubs have classes that are made from it
    const u64 info = ClassInfo(area);
    char name[16];
    return info && ReadText(Get(info + addr::Dti::kName, u64{0}), name, sizeof name) && !std::strcmp(name, "aStage");
}

bool gAreasKnown, gAreaSeen;
int gStrangeFrames;

bool KnowAreas(u64 areas) {                      // the object at this place has to be the game's area manager
    if (gAreasKnown) return true;
    gAreasKnown = IsClass(areas, "sMhArea");
    if (gAreasKnown || ++gStrangeFrames < 300) return gAreasKnown;
    constexpr const char* kWhy = "the object that loads the areas is not the expected one";
    if (gVsyncProblem.Empty()) gVsyncProblem.Add("%s", kWhy);
    if (gWaitProblem.Empty()) gWaitProblem.Add("%s", kWhy);
    StopWorking(kWhy);                           // nothing was changed yet
    return false;
}

void Tick() {
    const u64 areas = Ptr(Exe() + addr::kSMhAreaPtr);
    if (!areas || !KnowAreas(areas)) return;
    const double now = Seconds();

    const int count = std::clamp(Get(areas + addr::Area::kAreaCount, 0), 0, 8);
    bool loading = false;
    u64 field = 0;
    for (int i = 0; i < count; ++i) {
        const u64 area = Ptr(areas + addr::Area::kAreas + static_cast<u64>(i) * 8);
        u8 ready;
        if (!area || !Read(area + addr::Area::kAreaLoaded, ready)) continue;
        gAreaSeen = true;
        if (ready) continue;
        loading = true;
        if (!field && IsField(area)) field = area;
    }
    if (!gAreaSeen) loading = true;              // the first frames of the game, before the area of the logo is there

    const bool off = gVsyncProblem.Empty() && gGate.Step(loading && On(kVsync), now);
    if (On(kWait) && gWaitProblem.Empty()) CutWait(areas, field);
    Follow(areas, loading, off, now);
}

bool Start() {
    CheckVsync(gVsyncProblem);
    CheckWait(gWaitProblem);
    const auto say = [](const Line<200>& problem) { return problem.Empty() ? "ready" : problem.text; };
    Log("V-Sync part: %s; departure wait part: %s", say(gVsyncProblem), say(gWaitProblem));
    return gVsyncProblem.Empty() || gWaitProblem.Empty();
}

void Stop() {                                    // the SharpPluginLoader version has come
    if (!gGate.Held()) return;
    gGate.Release();
    Log("V-Sync was off for a loading: %s", gGate.Held() ? "it could NOT be given back" : "it is as it was");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "FastLoad",
    .version = MOD_VERSION,
    .splDll = "0FastLoad.dll",                   // with a 0, so that SharpPluginLoader loads it first
    .titleEn = "Fast Load",
    .titleJa = "読み込みを速く",                       // the C# version, which also makes the start of the game faster, has a longer one
    .aboutEn = "Shorter loading screens: V-Sync is off while an area is loading, and the 2-second wait at the end of a departure is skipped "
               "when you are alone.",
    .aboutJa = "読み込みの待ち時間を短くします。読み込み中だけ V-Sync を切り、1 人のときは出発の最後の 2 秒の待ちを省きます。",
    .settings = gSettings,
    .settingCount = kSettingCount,
    .changed = nullptr,
    .start = Start,
    .tick = Tick,
    .stop = Stop,
};
