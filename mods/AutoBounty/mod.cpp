// Auto Bounties (AutoBounty), the version for Stracker's Loader.
//
// Hands in finished bounties and takes new ones by itself, without a visit to the Resource Center.
//
// How it works
//   In a town, while the hunter stands or walks with no window open, the mod reads the six bounty slots of the save data. For a finished ordinary
//   bounty it calls the game's own functions in the order in which the desk calls them: mark, research points, reward, empty slot, progress 0. For
//   an empty slot it calls the one function that the desk calls to take a bounty from the six that the game offers now. Nothing is hooked.
//
// What it leaves to the player
//   One-time bounties (handing them in unlocks things and opens notices), limited bounties (talking to the desk hands them in, and only that talk
//   draws the next ones), deliveries, and every bounty that is registered already: nothing is cancelled or replaced.
//
// The careful start
//   The save file is copied once. Then ONE bounty is handed in, or one is taken, and that is the last change until the game is restarted. It is read
//   back at once and for ten seconds more, its state is noted at every save of the game, and after the restart the loaded save must hold the same.
//   Only then the ini file remembers that this kind of change works (Proven). The ini file is marked before such a first call (Trying): if the game
//   closes during it, it is not tried again. If the game goes away later, before a save, the change is made once more at the next start, and after a
//   second time it is not tried again.
//   What the mod remembers stands in the part [FirstTests] of the ini file. It is written there at once and read back; only this mod changes it, and
//   an older ini file that is saved while the game runs does not count for it.
//
// The place of the calls
//   The per-frame call comes at the start of the game's main update, on its main thread. All windows run inside that update, and it waits for its
//   four job threads before it ends, so nothing of the game's own desk can run at the same moment. This is tested before each call too.
//
// The time of the calls
//   Auto Meal (another mod of the same author) gives its meal 10 seconds after the arrival in a town, and that is over about a second later. So this
//   mod works from 3 to 8 seconds after the arrival and again from 13 seconds on. It counts from the same moment as Auto Meal: the first look at
//   another stage number, and not from the later moment when the hunter can be read.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "AutoBounty"
#define TITLE_EN "Auto Bounties"
#define TITLE_JA "バウンティの自動の受け渡し"

#include "../../base/lwy_game.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <iterator>

namespace {

using namespace lwy;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
enum : int {                     // the order of gSettings
    kEnabled, kState, kTopPart, kDeliver, kRegister, kOrder, kOrderPart, kChatMessage, kBottomPart, kProven, kRefused, kTrying, kPending, kSavedState,
    kClosedWell, kCrashed, kSaveCopied, kCancelled, kSettingCount
};
constexpr int kTextSize = 1024;
char gOrder[16] = "reward", gInFile[7][kTextSize];       // gInFile: what the base read from the ini file for the seven texts of [FirstTests]
void State(char* to, int size, bool ja);
void DrawTop(const Ui& ui);
void DrawOrder(const Ui& ui);
void DrawBottom(const Ui& ui);

#define REMEMBERED(name, number, english, help) {.section = "FirstTests", .key = name, .kind = Kind::Text, .flags = kIniOnly, .en = english, \
     .helpEn = help, .text = gInFile[number], .textSize = kTextSize}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "Top", .kind = Kind::Panel, .panel = DrawTop},
    {.section = "Settings", .key = "Deliver", .value = 1, .en = "Hand in finished ones", .ja = "終わったものを渡す"},
    {.section = "Settings", .key = "Register", .value = 1, .en = "Take new ones", .ja = "新しく受ける",
     .helpEn = "Only into empty slots. Nothing is cancelled or replaced.",
     .helpJa = "空いた枠にだけ受けます。受けてあるものは、取り消しも入れ替えもしません。"},
    {.section = "Settings", .key = "Order", .kind = Kind::Text, .flags = kInPanel, .en = "Which first", .ja = "選ぶ順",
     .text = gOrder, .textSize = sizeof gOrder, .iniHelp = "reward = most points, easy = few quests needed, such as gathering and small monsters."},
    {.section = "Settings", .key = "OrderPart", .kind = Kind::Panel, .panel = DrawOrder},
    {.section = "Settings", .key = "ChatMessage", .value = 1, .en = "Message when done", .ja = "したことを知らせる",
     .helpEn = "One line in the chat area.", .helpJa = "チャットの欄に 1 行出します。"},
    {.section = "Settings", .key = "Bottom", .kind = Kind::Panel, .panel = DrawBottom},

    // what the mod remembers about its careful first tests; not settings. The same names and texts as in the file of the C# version
    REMEMBERED("Proven", 0, "Tests that passed", "deliver, register. Written by the mod, like all below."),
    REMEMBERED("Refused", 1, "Tests that did not", "The button Try again in the menu empties it."),
    REMEMBERED("Trying", 2, "The test that runs right now", "Still there at the next start: the game closed during it."),
    REMEMBERED("Pending", 3, "The test that waits for the next start", "Kind, start of the game, save slot, bounty slot, bounty, reward."),
    REMEMBERED("SavedState", 4, "The bounties at the last save after that test", "At its start, and at its end when that differs."),
    {.section = "FirstTests", .key = "ClosedWell", .flags = kIniOnly, .en = "The mod was stopped in the usual way after that test"},
    REMEMBERED("Crashed", 5, "The test after which the game was last gone without a save", "The second time in a row it is refused."),
    {.section = "FirstTests", .key = "SaveCopied", .flags = kIniOnly, .en = "The save file was copied",
     .helpEn = "Once. The copy lies in the folder save_copy of this mod."},
    REMEMBERED("Cancelled", 6, "Bounties that you cancelled", "Save slot, its six offers, the bounties. Good while that slot has the same offers."),
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int which) { return gSettings[which].On(); }
bool Easiest() { return !_stricmp(gOrder, "easy"); }

// ---------- texts ----------
template <int N> struct Text {           // stops when it is full, never in the middle of a letter
    char s[N] = {};
    int n = 0;
    void Clear() { s[n = 0] = 0; }
    __attribute__((format(printf, 2, 0))) void AddList(const char* format, va_list args) {
        const int m = std::vsnprintf(s + n, static_cast<std::size_t>(N - n), format, args);
        if (m < 0) return;
        const bool cut = m >= N - n;
        n = cut ? N - 1 : n + m;
        if (cut) while (n && (static_cast<u8>(s[n - 1]) & 0xC0) == 0x80) --n;
        if (cut && n && static_cast<u8>(s[n - 1]) >= 0xC0) --n;
        s[n] = 0;
    }
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        AddList(format, args);
        va_end(args);
    }
    __attribute__((format(printf, 2, 3))) void Set(const char* format, ...) {
        va_list args;
        va_start(args, format);
        n = 0;
        AddList(format, args);
        va_end(args);
    }
};
bool Same(const char* a, const char* b) { return a == b || (a && b && !std::strcmp(a, b)); }
const char* YesNo(bool b) { return b ? "True" : "False"; }

// A reason in both languages of the menu. The log uses the English one.
struct Why {
    const char *en = nullptr, *ja = nullptr;
    explicit operator bool() const { return en != nullptr; }
};

Text<32> Tenth(double v) {               // seconds: one digit behind the point at most
    Text<32> t;
    t.Set("%.1f", std::nearbyint(v * 10) / 10);
    if (t.n > 2 && t.s[t.n - 1] == '0') t.s[t.n -= 2] = 0;
    return t;
}

// ---------- the log ----------
// A line of the log holds about 1000 bytes. A longer one goes on in the next, behind "> ".
bool LogOn() { return gDetail.load(std::memory_order_relaxed); }
void Lines(const char* text, bool always) {
    constexpr std::size_t kMost = 900;
    for (bool more = false;;) {
        std::size_t n = std::strcspn(text, "\n");
        const bool cut = n > kMost;
        if (cut) for (n = kMost; n > 1 && text[n] != ' ';) --n;
        (always ? Log : Detail)("%s%.*s", more ? "     > " : "", static_cast<int>(n), text);
        text += n;
        if (!*text) return;
        ++text;                          // the blank or the end of the line
        more = cut;
    }
}
char gLine[12000];
__attribute__((format(printf, 1, 2))) void Note(const char* format, ...) {               // only with WriteLog
    if (!LogOn()) return;
    va_list args;
    va_start(args, format);
    std::vsnprintf(gLine, sizeof gLine, format, args);
    va_end(args);
    Lines(gLine, false);
}
__attribute__((format(printf, 1, 2))) void Say(const char* format, ...) {                // always
    va_list args;
    va_start(args, format);
    std::vsnprintf(gLine, sizeof gLine, format, args);
    va_end(args);
    Lines(gLine, true);
}

// ---------- the game's code ----------
// The places that this mod stands on, byte for byte. Calls: it is called, and compared again right before every use, because another mod may have
// put a hook there since the start.
struct Proof { const char* name; u64 at; bool calls; const char* bytes; };
constexpr Proof kProofs[] = {
    {"set a bounty slot", 0x1369920, true,
     "48895C240848896C24104889742418574883EC20488BF14863FA4883C108418BE8FF15B996AA01488D4E0889ACBECC271000488B5C2430488B6C2438488B7424404883C4"
     "205F48FF259B96AA01"},
    {"set a bounty's progress", 0x1368F10, true,
     "48895C240848896C2410488974241848897C242041564883EC20488BF14D63F04883C108418BE98BFAFF15C1A0AA0185FF741E83EF01740F83FF01751C4289ACB6542C10"
     "00EB124289ACB6FC271000EB084289ACB6E4271000488D4E08488B5C2430488B6C2438488B742440488B7C24484883C420415E48FF257AA0AA01"},
    {"add research points", 0x1349D10, true,
     "48895C24084889742410574883EC20488BF98BF24883C108FF15D292AC0185F679188BC6F7D83987980000007D0CC7879800000000000000EB4F8B8F98000000B8FFE0F5"
     "0503CE3BC80F47C8898F9800000085F67E1A488D4F08FF159092AC0101B794841400488D4F08FF158892AC0181BF94841400A0860100720DBA17000000488BCFE8C7DD01"
     "00488D4F08488B5C2430488B7424384883C4205F48FF255592AC01"},
    {"the wish list", 0x1896130, true,
     "48895C240848896C2410488974242057415641574883EC304032ED448BF24533FF8BF9418BDF66660F1F840000000000488B0DE9D77703E8447A2F004C8BC044897C2460"
     "4863C34C8D4C246048052E9A00008BD7488D0440498D34C04533C0488BCEE8C9AB69FF84C074574533C033D2488BCEE878A269FF84C07546458BC68BD7488BCEE867A269"
     "FFBA020000008BCF0FB6F0E8280C0000448B4C24604103C6413BC17F1D488B0D946C7703448BC040887424288BD3897C2420E831FC1B0040B501FFC383FB240F8263FFFF"
     "FF488B5C2450400FB6C5488B6C2458488B7424684883C430415F415E5FC3"},
    {"give an item", 0x18951E0, true, "48895C240848896C24104889742418574883EC20498BF9418BE88BF28BD981F936070000"},
    {"give an item, the way of these rewards", 0x1895549, false,
     "85DB743183FBFF742C488B0DA7CA77034885C974208BD3E89BD1BCFE4885C0741483780C05750E8BCBE8594F14FF33C0E99C0000004C8BC78BD68BCB85ED7533E8A20300"
     "00488B0DABF092038BF8C6817347010001488B0D13ED920380B9E9D20000017515488B0D8BF09203E8C6A92400EB07E88F0100008BF83BF7741A85F67E16488B0D7EE377"
     "03E8D9852F00488BC88BD3E86F320000488B0D68E37703E8C3852F00F68077251000017522E885CEDDFF84C07419488B0D4AE37703E8A5852F00488BC8BA780A0000E8D8"
     "8DACFF8BC7488B5C2430488B6C2438488B7424404883C4205FC3"},
    {"put into the box", 0x1895788, false,
     "4D85FF740741C700010000004585F67E16488B0DB0E17703E80B842F00488BC88BD5E8A13000008BCD33F6E8581E0000448BE083F80675364585F67E31488B0D84E17703"
     "48897C2440E8DA832F00488BF8488D4808FF151DD85701834F4802488D4F08FF1517D85701488B7C2440488B0D53E177038BDEE8AC832F00488BC8418BD4E831DDABFF85"
     "C07451488B0D36E17703E891832F00488BC8448BC3418BD4E863DCABFF488BC84885C074128B40083BC574684885F6750685C0480F44F1488B0D02E17703FFC3E85B832F"
     "00488BC8418BD4E8E0DCABFF3BD872AF4585F60F84A00000004885F60F848B0000004585F60F8E8E0000008BD5488BCEE8C7258FFF41B001488BCE4181FE0F2700007F56"
     "418BD6E8809193FF33C0EB6C8B590C41B0014585F67E284103DE81FB0F2700007F0B8BD3E85F9193FF33C0EB4BBA0F270000E8519193FF8D83F1D8FFFFEB3941F7DE412B"
     "DE443B710C7ED733D2E8369193FF8BC3EB22BA0F270000E8289193FF418D86F1D8FFFFEB0F4D85FF740741C70702000000418BC6488B5C2448488B6C2450488B74245848"
     "83C420415F415E415CC3"},
    {"the desk's own delivery", 0x10DC53D, false,
     "488B0D0C74F303E86716AB00488BF8488D4808FF15AA6AD301418BCE48C1E905488D148F418BCE8B82082C100083E11F0FABC8488D4F088982082C1000FF15886AD30148"
     "8B0D7960F303418BD6E8B15A38FF488BF880784401752F488B0DB173F3038B5840E80916AB00488BC88BD3E8BF4A2800488B0D9873F303E8F315AB00488BC88BD3E8291E"
     "2800488B0D8273F3038B5F1CE8DA15AB00488BC88BD3E830D72600488D5F24BE030000000F1F80000000008B0B85C974198B530CE8329B7B008B530C4533C98B0B458D41"
     "01E8D18B7B004883C3044883EE0175D78B9DF02C000085DB7524488B0D2673F303E88115AB008B95F42C0000448D46FF488BC8E8DFD228008B9DF02C0000488B0D0273F3"
     "03E85D15AB00448B85F42C0000488BC84533C98BD3E8A9C82800"},
    {"the desk's own registration", 0x10D9031, false,
     "488B0D18A9F303E8734BAB00488BC88BD3E849C22700488B97F02800008BF0488B0DF9A8F3038B9A74020000E84E4BAB00488BC88BD3E804CE270083F8FF0F85AC010000"
     "488B8FF02800008B9974020000488B0DC7A8F303E8224BAB00488BC8448BC68BD3E885082900"},
    {"the desk's test for a bounty taken twice", 0xF17A20, false,
     "48895C2408574883EC208BF933DB6690488B0D19BF0F04E87461C700488BC88BD3E82AE443003BC77417FFC383FB067CDFB8FFFFFFFF488B5C24304883C4205FC3"},
    {"the offers", 0x1355290, false, "4863C28B8481B4271000C3"},
    {"the slots", 0x1355E70, false, "4863C28B8481CC271000C3"},
    {"the progress", 0x13552B1, false, "4963C08B8481542C1000C34963C08B8481FC271000C34963C08B8481E4271000C3"},
    {"the table of bounties", 0x462040, false, "488BC13B91B8000000720333C0C3488B80C80000008BCA488B04C8C3"},
    {"the goal of a bounty", 0xF1703A, false, "394720"},
    {"which bounties are offered", 0xF18D46, false,
     "8BD6E8F39254FF488B0DFCAB0F04488BE8807844018B783C751EE84B4EC7008BCF8BD748C1E90583E21F8B8488282410000FA3D07230EB62E82D4EC700488BC88BD7E813"
     "6A430084C0744F488B0DB8AB0F048B7D40E8104EC700488BC8E858DA43003BF87234418BFF90488B0D99AB0F04E8F44DC700488BC88BD7E8AAD043003BF07416FFC783FF"
     "067CDF44387D447509FFC34189364983C604FFC6"},
    {"the story progress", 0x134F7C0, false, "3B9F24241000770DB001"},
    {"the Resource Center", 0x1354A20, false, "8B848108271000C3"},
    {"the save data in use", 0x1B8DBB0, false, "486381A00000004869C000CC2600480381A8000000C3"},
    {"the table of items", 0x462700, false, "488BC13B91B8000000720333C0C3488B80C80000004863CA488B04C8"},
    {"the part of the box for an item", 0x1897610, false,
     "40534883EC208BD985C9743083F9FF742B488B0DD8A977034885C9741F8BD3E8CCB0BCFE4885C074138B401883E001740BB8030000004883C4205BC38BCBE87DB4DDFF83"
     "F8FF75728BCBE861590F0083F80375668BCBE8750F00003C01750BB8010000004883C4205BC38BCBE81F0E00003C01750BB8020000004883C4205BC385DB742E83FBFF74"
     "29488B0D60A977034885C9741D8BD3E854B0BCFE4885C0741183780C04750BB8060000004883C4205BC333C04883C4205BC3B80400000048"},
    {"the box", 0x1353490, false,
     "418BC048C1E00485D2750A4805088A03004803C1C383FA01750A4805889603004803C1C383FA06750A480528F103004803C1C3480508A303004803C1C3"},
    {"the box sizes", 0x1353540, false, "85D2741E83EA01741983EA01740E83FA04740333C0C3B8F4010000C3B8E2040000C3B8C8000000C3"},
    {"the list of windows", 0x10D69E0, false, "488B8778020000488B34D8488BCE"},
    {"the number of windows", 0x10D6A04, false, "3B9F68020000"},
    {"the phase of a window", 0x1FB6AC0, false, "8B8B041D0000"},
    {"the flags of a window", 0x1FB6B16, false, "8B8398220000"},
    {"the replace window", 0x1894D20, false, "488B87780200008BCB488B34C8488BCE488B06FF50208B0D48637903"},
    {"the replace window's test", 0x1895195, false, "F7839822000011000080751933D2488B"},
    {"the saving flag", 0x1B8ED06, false, "48C781D0F8010002000000"},
    {"the saving flag's test", 0xCDD21C, false, "488B052D67330483B8D0F80100017417"},
    {"the input lock", 0x11A9356, false, "488B0DFBB101048B81680E0000D1E8A80175468B81880E0000D1E8A801753A"},
    {"the message window", 0x25EA35, false, "488B05045CF6044038B0C04601000F859E020000"},
    {"the in-town flag", 0x1B646E4, false, "488B05CDFB650380B8EAD2000001"},
    {"the main object", 0x225C3D1, false, "48893D707DF602"},
    {"the end of the main update", 0x1AF3992, false,
     "0FB683A9FD0A0084C075F50F1F000FB683AAFD0A0084C075F50F1F4400000FB683ABFD0A0084C075F50F1F4400000FB683ACFD0A0084C075F5"},
    {"the main update calls the windows", 0x1AF328E, false, "488B8B20F80A00488B01FF5030"},
};

constexpr u64 kExeSize = 0x5600000;
// the windows that take bounties or items: a unit stays in the game's list while it is closed, so its phase decides
constexpr u64 kSafariWindow = 0x32115E0;
struct Window { u64 table, getter; Why open; };
constexpr Window kWindows[] = {
    {0x321BD30, 0x10DA790, {"the bounty list is open", "バウンティの画面が開いています"}},
    {0x321C2F0, 0x10DC7B0, {"a bounty is being handed in", "バウンティを渡している途中です"}},
    {kSafariWindow, 0x1090910, {"the safari window is open", "探検隊の画面が開いています"}},
    {0x347AE98, 0x1E7AC50, {"the window to replace an item is open", "アイテムの入れ替えの画面が開いています"}},
};

u8 Digit(char c) { return static_cast<u8>(c <= '9' ? c - '0' : c - 'A' + 10); }
bool AsExpected(const Proof& p, Text<200>& now) {
    u8 there[512];
    const std::size_t n = std::strlen(p.bytes) / 2;
    now.Clear();
    if (n > sizeof there || !Read(Exe() + p.at, there, n)) {
        now.Set("%s at +0x%llX: not readable", p.name, static_cast<unsigned long long>(p.at));
        return false;
    }
    bool same = true;
    for (std::size_t i = 0; i < n; ++i) same &= there[i] == static_cast<u8>(Digit(p.bytes[i * 2]) << 4 | Digit(p.bytes[i * 2 + 1]));
    if (same) return true;
    now.Set("%s at +0x%llX:", p.name, static_cast<unsigned long long>(p.at));
    for (std::size_t i = 0; i < std::min<std::size_t>(n, 16); ++i) now.Add(" %02X", there[i]);
    now.Add(" ...");
    return false;
}
// The first place that is not as expected, null = all are. calls: only the functions that are called, right before a call
const char* CodeProblem(bool calls, Text<200>& now) {
    for (const Proof& p : kProofs) if ((p.calls || !calls) && !AsExpected(p, now)) return p.name;
    return nullptr;
}

// ---------- the game's objects ----------
constexpr u64 kUserAt = 0x5013950, kUserTable = 0x3405570, kAreaAt = 0x51C42B8, kAreaTable = 0x33F8078, kQuestAt = 0x500ED30, kQuestTable = 0x33FEC20,
              kPlayersAt = 0x500ECA0, kPlayersTable = 0x33FE5B0, kHunterTable = 0x34A6D18, kGuiAt = 0x51C4640, kGuiTable = 0x33F9190,
              kPadAt = 0x51C4558, kChatAt = 0x500CE70, kChatTable = 0x33F0830, kBountiesAt = 0x5012600, kItemsAt = 0x5012000,
              kBountyTextAt = 0x5013308, kFacilitiesAt = 0x4F87C30, kFacilitiesTable = 0x31E2128, kExploreTable = 0x2FC6328;

// The loaders and other mods give the game's main object a copy of its table in which one entry, the update of every frame, is their own. So a copy
// counts if at most two of the 20 differ.
bool IsMainTable(u64 table) {
    u64 there[kMainTableSize], own[kMainTableSize];
    if (table == Exe() + kMainTable) return true;
    if (!Plausible(table) || !Read(table, there) || !Read(Exe() + kMainTable, own)) return false;
    int same = 0;
    for (int i = 0; i < kMainTableSize; ++i) same += there[i] == own[i] && own[i];
    return same >= kMainTableSize - 2;
}
// The object at a place, 0 = not there. table: the method table that it must have, 0 = one of the exe
u64 Thing(u64 at, u64 table) {
    const u64 p = Ptr(Exe() + at);
    u64 t;
    if (!p || !Read(p, t)) return 0;
    const bool good = table == kMainTable ? IsMainTable(t) : table ? t == Exe() + table : t > Exe() && t < Exe() + kExeSize;
    return good ? p : 0;
}

struct Place { int stage = -1; bool town = false, quiet = false; };
bool ReadPlace(Place& p) {
    const u64 a = Thing(kAreaAt, kAreaTable);
    u8 town, change, move, title;
    i32 same;
    p = {};
    if (!a || !Read(a + 0xD328, p.stage) || !Read(a + 0xD2EA, town) || !Read(a + 0xD334, same) || !Read(a + 0xD330, change) ||
        !Read(a + 0xD2E8, move) || !Read(a + 0xD314, title)) return false;
    p.town = town == 1;
    p.quiet = !change && !move && !title && same == p.stage;
    return true;
}

bool ReadQuest(int& id, int& state) {
    const u64 q = Thing(kQuestAt, kQuestTable);
    return q && Read(q + 0x4C, id) && Read(q + 0x54, state);
}

u64 Hunter() {                           // the own one, 0 = not there
    const u64 all = Thing(kPlayersAt, kPlayersTable);
    u64 own;
    if (!all || !Read(all + 0xAE40, own)) return 0;
    for (int i = 0; i < 24; ++i) {
        struct { u64 id; i32 used[2]; u64 unit; } e;
        if (!Read(all + 0x48 + static_cast<unsigned>(i) * 0x740ull, e) || (e.used[0] < 0 && e.used[1] < 0) || e.id != own) continue;
        u64 table;
        u8 state;
        return Plausible(e.unit) && Read(e.unit, table) && table == Exe() + kHunterTable && Read(e.unit + 0x0C, state) && (state & 0x0E) ? e.unit : 0;
    }
    return 0;
}

// What the hunter's body does now, such as "Village::IDLE", "" = not known. The names stand in the exe.
void ReadAction(u64 hunter, char (&name)[66], int& set, int& id) {
    const u64 control = hunter + 0x61C8;
    u64 list, action, at;
    i32 count;
    name[0] = 0;
    id = -1;
    if (!Read(control + 0xAC, set)) {
        set = 0;
        return;
    }
    if (!Read(control + 0xB0, id) || set < 0 || set > 3 || id < 0) return;
    const u64 lists = control + 0x68 + static_cast<unsigned>(set) * 16;
    if (!Read(lists, list) || !Read(lists + 8, count) || id >= count || !Read(list + static_cast<unsigned>(id) * 8ull, action) ||
        !Read(action + 0x20, at) || at <= Exe() || at >= Exe() + kExeSize) return;
    if (!ReadText(at, name, sizeof name) || std::strlen(name) > 63) name[0] = 0;
}

// A menu takes the buttons, or a question is on the screen. True also when it can not be read. text: the three values
bool MenuOpen(Text<200>& text) {
    const u64 pad = Thing(kPadAt, 0), gui = Thing(kGuiAt, kGuiTable);
    u32 a = 0, b = 0;
    u8 question = 0;
    const bool readA = pad && Read(pad + 0xE68, a), readB = pad && Read(pad + 0xE88, b), readQ = gui && Read(gui + 0x146C0, question);
    constexpr const char* kNot = "not readable";
    text.Set("pad +E68 ");
    readA ? text.Add("0x%X", a) : text.Add("%s", kNot);
    text.Add(", pad +E88 ");
    readB ? text.Add("0x%X", b) : text.Add("%s", kNot);
    text.Add(" (bit 0x2 blocks), question ");
    readQ ? text.Add("%d", question) : text.Add("%s", kNot);
    return !readA || !readB || !readQ || a & 2 || b & 2 || question;
}

// The number of the first of kWindows that is not closed, -1 = all are closed, -2 = not readable. safari = the unit of the safari window. text = the
// values that say so, or what could not be read; with always, the values of every one of these windows
int OpenWindow(u64& safari, Text<400>& text, bool always = false) {
    static u64 units[4096];
    const u64 gui = Thing(kGuiAt, kGuiTable);
    i32 n;
    safari = 0;
    text.Set("the list of windows is not readable");
    if (!gui || !Read(gui + 0x268, n) || n <= 0 || n > static_cast<int>(std::size(units))) return -2;
    const u64 list = Ptr(gui + 0x278);
    if (!list || !Read(list, units, static_cast<unsigned>(n) * 8ull)) return -2;
    text.Clear();
    int open = -1;
    for (int i = 0; i < n; ++i) {
        u64 table;
        if (!units[i]) continue;
        if (!Read(units[i], table)) {
            text.Set("window %d of %d is not readable", i, n);
            return -2;
        }
        table -= Exe();
        const auto* const w = std::find_if(std::begin(kWindows), std::end(kWindows), [&](const Window& one) { return one.table == table; });
        if (w == std::end(kWindows)) continue;
        i32 phase;
        u32 flags;
        if (!Read(units[i] + 0x1D04, phase) || !Read(units[i] + 0x2298, flags)) {
            text.Set("the phase of window %d of %d (class +0x%llX) is not readable", i, n, static_cast<unsigned long long>(table));
            return -2;
        }
        if (table == kSafariWindow) safari = units[i];
        const bool shown = phase || flags & 0x80000011;
        if (always || (shown && open < 0))
            text.Add("%s+0x%llX phase %d flags 0x%X", text.n ? ", " : "", static_cast<unsigned long long>(table), phase, flags);
        if (shown && open < 0) open = static_cast<int>(w - std::begin(kWindows));
    }
    return open;
}

// True when the four job threads of the game's main update are idle. The update before has waited for all four at its end, so anything else means
// that this was read wrongly, and nothing may be done.
bool JobsIdle(Text<20>& text) {
    const u64 main = Thing(kMainPtr, kMainTable);
    u32 four;
    text.Set("not readable");
    if (!main || !Read(main + 0xAFDA9, four)) return false;
    text.Set("0x%08X", four);
    return !four;
}

// ---------- the save data ----------
constexpr u64 kSaveSize = 0x26CC00, kPointsAt = 0x98, kStoryAt = 0x102424, kMaterialsAt = 0x3A308;
constexpr int kBlockAt = 0x102700, kBlockSize = 0x760, kCenter = 0x102714, kOffers = 0x1027B4, kSlots = 0x1027CC, kProgress = 0x1027E4,
              kDoneAt = 0x102C08, kDoneBits = 576, kMaterialPlaces = 1250, kMostInBox = 9999, kMostPoints = 99999999;

bool ReadSlot(u64& save, int& slot, int& saving) {       // the save slot in use, and whether the game saves right now
    const u64 user = Thing(kUserAt, kUserTable);
    if (!user || !Read(user + 0xA0, slot) || slot < 0 || slot > 2 || !Read(user + 0x1F8D0, saving)) return false;
    const u64 first = Ptr(user + 0xA8);
    save = first + static_cast<unsigned>(slot) * kSaveSize;
    return first != 0;
}
// How the last save or load of the game ended: 1 = good, 2 to 11 = an error, 0 = not known yet, -1 = not readable. The game sets it right before the
// flag for saving goes back to 0 (exe+0x1B8E945).
int SaveResult() {
    const u64 user = Thing(kUserAt, kUserTable);
    i32 result;
    return user && Read(user + 0x1F8D4, result) ? result : -1;
}

struct Desk {                            // the bounties of one save slot at one moment
    u64 save = 0;
    int slot = 0, points = 0, story = 0;
    alignas(4) u8 block[kBlockSize] = {};                // the save data from +0x102700 to +0x102E60

    i32 At(int offset) const {
        i32 v;
        std::memcpy(&v, block + offset - kBlockAt, 4);
        return v;
    }
    void Set(int offset, i32 v) { std::memcpy(block + offset - kBlockAt, &v, 4); }
    int Offer(int i) const { return At(kOffers + i * 4); }
    int Id(int i) const { return At(kSlots + i * 4); }
    int Progress(int i) const { return At(kProgress + i * 4); }
    bool Open() const { return At(kCenter) != 0; }
    bool Done(int id) const { return id >= 0 && id < kDoneBits && (static_cast<u32>(At(kDoneAt + (id >> 5) * 4)) >> (id & 31) & 1); }
    void SetDone(int id) { Set(kDoneAt + (id >> 5) * 4, static_cast<i32>(static_cast<u32>(At(kDoneAt + (id >> 5) * 4)) | 1u << (id & 31))); }
    bool Has(int id) const {
        for (int i = 0; i < 6; ++i) if (Id(i) == id) return true;
        return false;
    }
    bool SameOffers(const Desk& d) const { return !std::memcmp(block + kOffers - kBlockAt, d.block + kOffers - kBlockAt, 6 * 4); }
};
bool ReadDesk(Desk& d) {
    int saving;
    return ReadSlot(d.save, d.slot, saving) && Read(d.save + kBlockAt, d.block) && Read(d.save + kPointsAt, d.points) &&
           Read(d.save + kStoryAt, d.story);
}

struct Box {                             // the part of the item box for materials
    struct { u64 a; i32 item, n; } place[kMaterialPlaces] = {};
    struct { int item, n; } given[3] = {};               // what Add() has put in
    int givenCount = 0, free = 0;

    bool Load(u64 save) {
        givenCount = free = 0;
        if (!Read(save + kMaterialsAt, place)) return false;
        for (const auto& p : place) free += !p.item;
        return true;
    }
    const i32* First(int item) const {   // the first place of an item is the one that the game fills up
        for (int i = 0; i < givenCount; ++i) if (given[i].item == item) return &given[i].n;
        if (item) for (const auto& p : place) if (p.item == item) return &p.n;
        return nullptr;
    }
    bool Has(int item) const { return First(item) != nullptr; }
    int Count(int item) const {
        const i32* const n = First(item);
        return n ? *n : 0;
    }
    int Add(int item, int n) {           // what the game does with a gift. Gives what does not fit, -1 = there is no place for a new item at all
        if (!Has(item) && free-- <= 0) return -1;
        const i64 all = static_cast<i64>(Count(item)) + n;
        int i = 0;
        while (i < givenCount && given[i].item != item) ++i;
        if (i == givenCount) ++givenCount;               // three rewards at most
        given[i] = {item, static_cast<int>(std::min<i64>(all, kMostInBox))};
        return static_cast<int>(std::max<i64>(0, all - kMostInBox));
    }
};

// ---------- the game's tables ----------
u64 Row(u64 table, int id) {
    const u64 t = Ptr(Exe() + table);
    i32 n;
    u64 row;
    if (!t || id < 0 || !Read(t + 0xB8, n) || id >= n) return 0;
    const u64 list = Ptr(t + 0xC8);
    return list && Read(list + static_cast<unsigned>(id) * 8ull, row) ? row : 0;
}
const char* TablesProblem() {
    const auto there = [](u64 at, int least, int most) {
        const u64 t = Ptr(Exe() + at);
        i32 n;
        return t && Read(t + 0xB8, n) && n >= least && n <= most;
    };
    if (!there(kBountiesAt, 1, kDoneBits)) return "the table of bounties is not there";
    return there(kItemsAt, 256, 20000) ? nullptr : "the table of items is not there";
}

struct Bounty {                          // kind 0 = ordinary: it is taken at the desk and handed in there
    int id = -1, name = 0, type = 0, points = 0, goal = 0, unlock = 0, upper = 0, kind = 0;
    i32 item[3] = {}, count[3] = {};
};
bool ReadBounty(int id, Bounty& b) {     // false: not in the table, or not plausible
    u8 r[0x58];
    const u64 row = Row(kBountiesAt, id);
    if (!row || !Read(row, r)) return false;
    const auto at = [&](int offset) {
        i32 v;
        std::memcpy(&v, r + offset, 4);
        return v;
    };
    b = {id, at(8), at(0x10), at(0x1C), at(0x20), at(0x3C), at(0x40), r[0x44], {}, {}};
    bool good = b.points >= 0 && b.points <= 100000 && b.goal > 0 && b.goal <= 10000;
    for (int i = 0; i < 3; ++i) {
        b.item[i] = at(0x24 + i * 4);
        b.count[i] = at(0x30 + i * 4);
        good &= b.item[i] >= 0 && b.count[i] >= 0 && b.count[i] <= 999;
    }
    return good;
}
// An armor sphere, the reward of every ordinary bounty: only for these it is known exactly what a gift does.
bool IsSphere(int item) {
    const u64 r = item >= 220 && item <= 224 ? Row(kItemsAt, item) : 0;
    i32 type;
    u32 flags;
    return r && Read(r + 0xC, type) && type == 1 && Read(r + 0x18, flags) && !(flags & 1);
}

Text<128> NameOf(int id) {               // the game's own name of a bounty, for the log
    Text<128> name;
    Bounty b;
    const u64 file = ReadBounty(id, b) ? Ptr(Exe() + kBountyTextAt) : 0, list = file ? Ptr(file + 0xF8) : 0;
    u32 n;
    u64 at;
    if (!list || !Read(file + 0xD8, n) || b.name < 0 || b.name * 2ll >= n || !Read(list + static_cast<unsigned>(b.name) * 16ull, at)) {
        name.Set("?");
        return name;
    }
    char c, text[121] = "";
    for (int i = 0; i < 120 && Read(at + static_cast<unsigned>(i), c) && c; ++i) text[i] = c;
    if (const std::size_t all = std::strlen(text); all == 120) {         // not half a letter at the end
        std::size_t from = all - 1;
        while (from && (static_cast<u8>(text[from]) & 0xC0) == 0x80) --from;
        const u8 head = static_cast<u8>(text[from]);
        if (head >= 0xC0 && from + (head >= 0xF0 ? 4 : head >= 0xE0 ? 3 : 2) > all) text[from] = 0;
    }
    for (const char* p = text; *p; ++p) if (*p != '\r') name.Add("%c", *p == '\n' ? ' ' : *p);
    return name;
}

// ---------- the ini file ----------
// The base writes a changed setting about half a second later. What the first tests need must be in the file before a function of the game is called,
// so this part writes the values of [FirstTests] itself, while the file is held alone, and reads them back. The base notices the changed file and
// takes them over.
enum : int { kTextProven, kTextRefused, kTextTrying, kTextPending, kTextSavedState, kTextCrashed, kTextCancelled, kTexts };
struct Remembered {
    char text[kTexts][kTextSize] = {};
    bool closedWell = false, saveCopied = false;
};
Remembered gMem;                         // what the mod remembers. The ini file follows it, not the other way round
constexpr int kTextOf[kTexts] = {kProven, kRefused, kTrying, kPending, kSavedState, kCrashed, kCancelled};              // their rows in gSettings
char *const gProven = gMem.text[kTextProven], *const gRefused = gMem.text[kTextRefused], *const gTrying = gMem.text[kTextTrying],
     *const gPending = gMem.text[kTextPending], *const gSavedState = gMem.text[kTextSavedState], *const gCrashed = gMem.text[kTextCrashed],
     *const gCancelledText = gMem.text[kTextCancelled];
__attribute__((format(printf, 2, 3))) void Put(char* to, const char* format, ...) {      // one of the texts above
    va_list args;
    va_start(args, format);
    std::vsnprintf(to, kTextSize, format, args);
    va_end(args);
}

// The folder of the DLL, then the name of the mod (not of the DLL, as in the base), then "more"
bool FileOf(const wchar_t* more, wchar_t (&to)[MAX_PATH]) {
    HMODULE own = nullptr;
    constexpr DWORD kHow = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    GetModuleHandleExW(kHow, reinterpret_cast<LPCWSTR>(&gSettings), &own);
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(own, path, MAX_PATH);
    wchar_t* const end = length && length < MAX_PATH ? std::wcsrchr(path, L'\\') : nullptr;
    if (!end) return false;
    *end = 0;
    return _snwprintf_s(to, MAX_PATH, _TRUNCATE, L"%ls\\" MOD_NAME "%ls", path, more) > 0;
}

// The file as text. It stays in its form, also when an editor has saved it as UTF-16 or with a UTF-8 mark. One at a time.
alignas(2) char gRaw[64 * 1024];         // the base takes no longer file either
char gText[sizeof gRaw / 2 * 3 + (kTexts + 3) * (kTextSize + 40)];
struct IniFile {
    HANDLE h = INVALID_HANDLE_VALUE;
    DWORD error = ERROR_PATH_NOT_FOUND, mark = 0;        // mark: the bytes before the text
    std::size_t n = 0;                   // the length of the text
    bool low = false, high = false;      // UTF-16 with the low or the high byte first
    bool empty = false;                  // nothing in it. The base makes such a file anew, as one that is gone

    IniFile(DWORD access, DWORD share, ULONGLONG wait = 0) {             // waits at most so many milliseconds for a program that holds it
        wchar_t path[MAX_PATH];
        if (!FileOf(L".ini", path)) return;
        for (const ULONGLONG from = GetTickCount64();; Sleep(5)) {
            h = CreateFileW(path, access, share, nullptr, OPEN_EXISTING, 0, nullptr);
            error = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
            if (error != ERROR_SHARING_VIOLATION || GetTickCount64() - from >= wait) return;
        }
    }
    IniFile(const IniFile&) = delete;
    ~IniFile() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    bool Gone() const { return empty || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }
    static void Swap(DWORD size) { for (DWORD i = 0; i + 1 < size; i += 2) std::swap(gRaw[i], gRaw[i + 1]); }

    bool Load() {                        // false: not readable, or not clean text (then nobody writes into it)
        DWORD size = 0;
        n = 0;
        gText[0] = 0;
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
            const int m = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, reinterpret_cast<const wchar_t*>(gRaw + 2),
                                              static_cast<int>(size - 2) / 2, gText, sizeof gRaw / 2 * 3, nullptr, nullptr);
            n = m > 0 && size % 2 == 0 ? static_cast<std::size_t>(m) : 0;
        } else std::memcpy(gText, gRaw + mark, n = size - mark);
        gText[n] = 0;
        empty = size == mark;
        if (n && size < sizeof gRaw && !std::memchr(gText, 0, n)) return true;
        error = ERROR_INVALID_DATA;
        return false;
    }

    static const char* After(const char* p) { return p + std::strspn(p, " \t"); }
    // The value behind "key=" in its section, null = there is no such line. The first one counts, as in the base. section: the place right behind the
    // line of the section, null = there is none
    static char* Find(const Setting& s, char** section = nullptr) {
        const std::size_t name = std::strlen(s.section), key = std::strlen(s.key);
        bool inside = false;
        for (char* p = gText; *p;) {
            char* const next = p + std::strcspn(p, "\r\n") + std::strspn(p + std::strcspn(p, "\r\n"), "\r\n");
            const char* a = After(p);
            if (*a == '[') {
                inside = !_strnicmp(a + 1, s.section, name) && a[1 + name] == ']';
                if (inside && section && !*section) *section = next;
            } else if (inside && !_strnicmp(a, s.key, key) && *After(a + key) == '=') return const_cast<char*>(After(a + key)) + 1;
            p = next;
        }
        return nullptr;
    }
    // Without quotes around it or a comment behind it, "" when there is no such line
    static void Value(const Setting& s, char (&to)[kTextSize]) {
        const char* const from = Find(s);
        to[0] = 0;
        if (!from) return;
        const char *a = After(from), *b = from + std::strcspn(from, "\r\n");
        const void* const quote = *a == '"' ? std::memchr(a + 1, '"', static_cast<std::size_t>(b - a - 1)) : nullptr;
        if (quote) {
            ++a;
            b = static_cast<const char*>(quote);
        } else for (const char* c = from + 1; c < b; ++c) if ((*c == ';' || *c == '#') && (c[-1] == ' ' || c[-1] == '\t')) b = c;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t')) --b;
        if (b > a) std::snprintf(to, kTextSize, "%.*s", static_cast<int>(b - a), a);
        for (char* p = to; *p; ++p) if (*p == '"') *p = '\'';            // as the base writes it
    }
    static bool Yes(const Setting& s) {
        char v[kTextSize];
        Value(s, v);
        v[std::strcspn(v, " \t;#")] = 0;
        return !std::strcmp(v, "1") || !_stricmp(v, "true") || !_stricmp(v, "on") || !_stricmp(v, "yes");
    }
    static void Take(Remembered& m) {
        for (int i = 0; i < kTexts; ++i) Value(gSettings[kTextOf[i]], m.text[i]);
        m.closedWell = Yes(gSettings[kClosedWell]);
        m.saveCopied = Yes(gSettings[kSaveCopied]);
    }
    static bool Holds() {                // everything as this mod remembers it
        static Remembered there;
        Take(there);
        bool same = there.closedWell == gMem.closedWell && there.saveCopied == gMem.saveCopied;
        for (int i = 0; i < kTexts; ++i) same &= !std::strcmp(there.text[i], gMem.text[i]);
        return same;
    }

    void Insert(char* at, char* to, const char* text) {                  // in the place of at..to. gText has room for all lines of [FirstTests]
        const std::size_t length = std::strlen(text);
        std::memmove(at + length, to, static_cast<std::size_t>(gText + n - to) + 1);
        std::memcpy(at, text, length);
        n += length - static_cast<std::size_t>(to - at);
    }
    void PutValue(const Setting& s, const char* value) {
        static Text<kTextSize + 80> line;
        const char* const quote = std::strpbrk(value, ";#") ? "\"" : ""; // or the rest would be a comment
        char* section = nullptr;
        char* at = Find(s, &section);
        if (at) {
            line.Set("%s%s%s", quote, value, quote);
            return Insert(at, at + std::strcspn(at, "\r\n"), line.s);
        }
        if (!section) {
            line.Set("%s[%s]\r\n", n && gText[n - 1] == '\n' ? "\r\n" : "\r\n\r\n", s.section);
            Insert(gText + n, gText + n, line.s);
            section = gText + n;
        }
        const bool whole = section > gText && (section[-1] == '\n' || section[-1] == '\r');              // or the section is the last line
        line.Set("%s%s=%s%s%s\r\n", whole ? "" : "\r\n", s.key, quote, value, quote);
        Insert(section, section, line.s);
    }
    void PutAll() {
        for (int i = kTexts - 1; i >= 0; --i) PutValue(gSettings[kTextOf[i]], gMem.text[i]);
        PutValue(gSettings[kClosedWell], gMem.closedWell ? "1" : "0");
        PutValue(gSettings[kSaveCopied], gMem.saveCopied ? "1" : "0");
    }
    bool Save() {
        DWORD size = mark, done = 0;     // the mark still stands at the front of gRaw
        if (low || high) {
            const int m = MultiByteToWideChar(CP_UTF8, 0, gText, static_cast<int>(n), reinterpret_cast<wchar_t*>(gRaw + 2), sizeof gRaw / 2 - 2);
            if (m > 0) size += static_cast<DWORD>(m) * 2;
            if (high) Swap(size);
        } else if (mark + n < sizeof gRaw) {
            std::memcpy(gRaw + mark, gText, n);
            size += static_cast<DWORD>(n);
        }
        error = ERROR_FILE_TOO_LARGE;
        if (size == mark || SetFilePointer(h, 0, nullptr, FILE_BEGIN) != 0) return false;
        const bool good = WriteFile(h, gRaw, size, &done, nullptr) && done == size && SetEndOfFile(h) &&
                          (!gTrying[0] || FlushFileBuffers(h));      // through to the disk only right before a first call: it takes up to 0.1 s
        error = good ? 0 : GetLastError();
        return good;
    }
};

// The ini file is gone. The base makes a new one, with all settings, as soon as one of them has changed: here by a comma at the end of "Proven"
// for one frame (see Changed), which means nothing.
bool gNudged;
void TextsToBase() {
    for (int i = 0; i < kTexts; ++i) std::memcpy(gInFile[i], gMem.text[i], kTextSize);
    gSettings[kClosedWell].value = gMem.closedWell;
    gSettings[kSaveCopied].value = gMem.saveCopied;
}
void Nudge() {
    static ULONGLONG next;
    if (GetTickCount64() < next) return;
    next = GetTickCount64() + 2000;
    TextsToBase();
    const std::size_t end = std::strlen(gInFile[kTextProven]);
    std::memcpy(gInFile[kTextProven] + std::min<std::size_t>(end, kTextSize - 2), ",", 2);
    gNudged = true;
    SettingChanged();
}

bool gReady;                             // the mod works and the file was read
bool gMustSave;                          // a write failed (another program held the file): it is tried again every second
bool gLookAtFile;                        // the base has read something else than what the mod remembers
int gSaveFails;                          // failed writes in a row
double gNextSave;
Remembered gOnDisk;                      // what the file is known to hold about the first tests
bool gOnDiskKnown;

bool IsOnDisk() {                        // everything about the first tests. What was cancelled is no part of them
    bool same = gOnDiskKnown && gOnDisk.closedWell == gMem.closedWell;
    for (int i = 0; i < kTexts; ++i) same &= i == kTextCancelled || !std::strcmp(gOnDisk.text[i], gMem.text[i]);
    return same;
}

bool SaveAndRead() {
    DWORD error;
    {
        IniFile f(GENERIC_READ | GENERIC_WRITE, 0);
        bool good = f.Load();
        if (good && IniFile::Holds()) return true;
        if (good) f.PutAll();
        good = good && f.Save();
        error = f.error;
        if (f.Gone()) Nudge();
        if (!good) {
            if (gSaveFails++ == 0) Say("%s.ini could not be written (error %lu); it is tried again every second", MOD_NAME, error);
            return false;
        }
    }
    IniFile f(GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    if (f.Load() && IniFile::Holds()) return true;
    if (gSaveFails++ == 0) Note("the settings file does not hold what was just saved (error %lu); it is tried again every second", f.error);
    return false;
}

// Saves now and reads the file back: true only when what the first tests need to remember is really on the disk. One failure is no reason to give up:
// it is tried a few times at once, and then every second (Tick).
bool SaveSurely(int tries = 3) {
    bool kept = false;
    for (int i = 0; i < tries && !kept; ++i) {
        if (i) Sleep(20);
        kept = SaveAndRead();
    }
    if (kept) {
        if (gSaveFails) Say("%s.ini is written again after %d failed tries", MOD_NAME, gSaveFails);
        gOnDisk = gMem;
        gOnDiskKnown = true;
        gSaveFails = 0;
    } else gOnDiskKnown = IsOnDisk();
    gMustSave = !kept;
    return kept;
}

// The settings were read or changed. What the mod remembers does not come from here: when the file holds something else, it is written again.
void Changed() {
    if (const char* const order = Easiest() ? "easy" : "reward"; std::strcmp(gOrder, order) != 0) {
        strcpy_s(gOrder, order);
        SettingChanged();
    }
    if (!gReady) return;
    bool same = On(kClosedWell) == gMem.closedWell && On(kSaveCopied) == gMem.saveCopied;
    for (int i = 0; i < kTexts; ++i) same &= !std::strcmp(gInFile[i], gMem.text[i]);
    gLookAtFile |= !same;
    if (!gNudged) return;                // the comma is on its way to the new file: the right texts follow it, or the base would write it once more
    gNudged = false;
    TextsToBase();
    SettingChanged();
}
// Does the file really hold something else? The base may only have read it a little earlier.
void LookAtFile() {
    static ULONGLONG next;
    if (!gLookAtFile || GetTickCount64() < next) return;
    next = GetTickCount64() + 1000;
    IniFile f(GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    const bool read = f.Load();
    if (!read && !f.Gone()) return;      // another program holds it now: later
    gLookAtFile = false;
    gMustSave |= !read || !IniFile::Holds();
}

// ---------- what the mod remembers ----------
constexpr const char *kDelivery = "deliver", *kRegistration = "register";                // compared by their addresses

bool IsProven(const char* kind) {        // "deliver,register"
    const std::size_t n = std::strlen(kind);
    for (const char* p = gProven;; ++p) {
        const std::size_t length = std::strcspn(p, ",");
        if (length == n && !std::strncmp(p, kind, n)) return true;
        p += length;
        if (!*p) return false;
    }
}
void Prove(const char* kind) {
    if (IsProven(kind)) return;
    const std::size_t n = std::strlen(gProven);
    std::snprintf(gProven + n, kTextSize - n, "%s%s", n ? "," : "", kind);
}
// "deliver: why; register: why"
bool RefusedWhy(const char* kind, Text<400>& why) {
    const std::size_t n = std::strlen(kind);
    why.Clear();
    for (const char* p = gRefused; *p; p += *p == ';') {
        while (*p == ' ') ++p;
        const std::size_t length = std::strcspn(p, ";");
        const char* const end = p + length;
        if (length > n && !std::strncmp(p, kind, n) && p[n] == ':') {
            for (p += n + 1; p < end && *p == ' ';) ++p;
            why.Set("%.*s", static_cast<int>(end - p), p);
            while (why.n && why.s[why.n - 1] == ' ') why.s[--why.n] = 0;
            return true;
        }
        p = end;
    }
    return false;
}
void Refuse(const char* kind, const char* because) {
    static Text<400> known, why;
    static Text<kTextSize> all;
    if (RefusedWhy(kind, known)) return;
    why.Set("%s", because);              // no reason here is as long as this
    std::replace(why.s, why.s + why.n, ';', ',');
    if (std::strlen(gRefused) + std::strlen(kind) + static_cast<unsigned>(why.n) + 5 > kTextSize) {      // somebody else wrote much into the file
        all.Clear();
        for (const char* one : {kDelivery, kRegistration}) if (RefusedWhy(one, known)) all.Add("%s%s: %s", all.n ? "; " : "", one, known.s);
        std::memcpy(gRefused, all.s, kTextSize);
    }
    const std::size_t n = std::strlen(gRefused);
    std::snprintf(gRefused + n, kTextSize - n, "%s%s: %s", n ? "; " : "", kind, why.s);
}

bool Number(const char* from, const char* to, i64 low, i64 high, i64& v) {               // a whole number and nothing else
    const bool minus = from < to && *from == '-';
    if (from < to && (*from == '-' || *from == '+')) ++from;
    if (from >= to || to - from > 19) return false;
    u64 n = 0;
    for (; from < to; ++from) {
        if (*from < '0' || *from > '9') return false;
        n = n * 10 + static_cast<u64>(*from - '0');
    }
    if (n > static_cast<u64>(INT64_MAX)) return false;
    v = minus ? -static_cast<i64>(n) : static_cast<i64>(n);
    return v >= low && v <= high;
}
bool Number(const char* from, const char* to, int& v) {
    i64 n = 0;
    if (!Number(from, to, INT_MIN, INT_MAX, n)) return false;
    v = static_cast<int>(n);
    return true;
}
struct Part { const char *from, *to; };
// The parts of a text between a sign. Gives how many there are, also when there are more than fit
template <int N> int Split(const char* from, const char* to, char sign, Part (&parts)[N]) {
    int n = 0;
    for (const char* p = from;; ++p) {
        if (p < to && *p != sign) continue;
        if (n < N) parts[n] = {from, p};
        ++n;
        if (p >= to) return n;
        from = p + 1;
    }
}

// The first change of a kind, remembered in the ini file until the next start of the game.
struct Trial {
    const char* kind = nullptr;          // null = there is none
    i64 session = 0;
    int saveSlot = 0, slot = 0, id = 0, item = 0;

    void Print() const {
        Put(gPending, "%s %lld %d %d %d %d", kind, static_cast<long long>(session), saveSlot, slot, id, item);
    }
    static Trial Parse(const char* s) {
        Part p[6];
        Trial t;
        if (Split(s, s + std::strlen(s), ' ', p) != 6 || !Number(p[1].from, p[1].to, INT64_MIN, INT64_MAX, t.session) ||
            !Number(p[2].from, p[2].to, t.saveSlot) || !Number(p[3].from, p[3].to, t.slot) || !Number(p[4].from, p[4].to, t.id) ||
            !Number(p[5].from, p[5].to, t.item)) return {};
        for (const char* one : {kDelivery, kRegistration})
            if (std::strlen(one) == static_cast<std::size_t>(p[0].to - p[0].from) && !std::strncmp(p[0].from, one, std::strlen(one))) t.kind = one;
        return t;
    }
};

// What is compared after a restart of the game: the six slots, their progress, the points, the reward and its mark. At most 185 letters.
struct Snap {
    Text<72> ids, progress;
    int points = 0, item = 0, count = 0;
    bool done = false;

    void Of(const Desk& d, const Box& box, int id, int reward) {
        ids.Clear();
        progress.Clear();
        for (int i = 0; i < 6; ++i) {
            ids.Add("%s%d", i ? "," : "", d.Id(i));
            progress.Add("%s%d", i ? "," : "", d.Progress(i));
        }
        points = d.points;
        item = reward;
        count = reward ? box.Count(reward) : 0;
        done = d.Done(id);
    }
    void Print(Text<200>& to) const { to.Set("%s %s %d %d %d %d", ids.s, progress.s, points, item, count, done); }
    bool Parse(const Part& text) {
        Part p[6];
        if (Split(text.from, text.to, ' ', p) != 6 || !Number(p[2].from, p[2].to, points) || !Number(p[3].from, p[3].to, item) ||
            !Number(p[4].from, p[4].to, count)) return false;
        ids.Set("%.*s", static_cast<int>(p[0].to - p[0].from), p[0].from);
        progress.Set("%.*s", static_cast<int>(p[1].to - p[1].from), p[1].from);
        done = p[5].to - p[5].from == 1 && *p[5].from == '1';
        return true;
    }
    // Empty when a loaded save holds what was there at the save. More points or items are no loss.
    void Problem(const Snap& loaded, Text<250>& why) const {
        why.Clear();
        if (std::strcmp(loaded.ids.s, ids.s) != 0) why.Set("the slots are %s and were %s", loaded.ids.s, ids.s);
        else if (std::strcmp(loaded.progress.s, progress.s) != 0) why.Set("the progress is %s and was %s", loaded.progress.s, progress.s);
        else if (done && !loaded.done) why.Set("the mark of the bounty is gone");
        else if (loaded.points < points) why.Set("the points are %d and were %d", loaded.points, points);
        else if (loaded.count < count) why.Set("item %d is there %d times and was there %d times", item, loaded.count, count);
    }
};

// ---------- plain decisions ----------
// Roughly how many quests a bounty needs. Gathering and small monsters go by themselves, elder dragons take longest.
float Effort(const Bounty& b) {
    const auto of = [&] {
        switch (b.type) {
        case 9: case 11: case 12: case 13: case 14: case 15: case 16: return 0.15f;      // small monsters, and what is gathered
        case 7: case 8: return 1.0f;                     // any large monster
        case 17: case 19: return 1.2f;                   // quests in one place, investigations
        case 10: return 2.0f;                            // tempered monsters
        case 4: return 3.0f;                             // elder dragons
        default: return 1.5f;                            // one class of monsters (5, 6), and what is not known
        }
    };
    return static_cast<float>(b.goal) * of();
}
bool Finished(const Desk& d, int slot, int id) { // the bounty in a slot
    Bounty b;
    return ReadBounty(id, b) && !b.kind && d.Progress(slot) >= b.goal;
}

int gCancelled[600];                     // cancelled by the player: not taken again while the offers stay the same. More than the table has
int gCancelledCount;
bool IsCancelled(int id) { return std::find(gCancelled, gCancelled + gCancelledCount, id) != gCancelled + gCancelledCount; }
void Cancel(int id) { if (!IsCancelled(id) && gCancelledCount < static_cast<int>(std::size(gCancelled))) gCancelled[gCancelledCount++] = id; }

// May a bounty on offer be taken? The first tests are the game's own (exe+0xF18D46), the others are the desk's.
bool MayTake(const Desk& d, const Bounty& b) {
    return !b.kind && b.unlock >= 0 && b.unlock <= d.story && b.upper >= d.story && !d.Has(b.id) && !IsCancelled(b.id);
}
bool BestOffer(const Desk& d, Bounty& best) {            // the first one counts where the rest is equal
    bool any = false;
    const bool easiest = Easiest();
    for (int i = 0; i < 6; ++i) {
        Bounty b;
        if (!ReadBounty(d.Offer(i), b) || !MayTake(d, b)) continue;
        const float x = Effort(b), y = Effort(best);
        const bool more = b.points > best.points, equal = b.points == best.points;
        const bool better = easiest ? x < y || (x == y && more) : more || (equal && b.goal < best.goal);
        if (!any || better) best = b;
        any = true;
    }
    return any;
}

// ---------- the one copy of the save file, made by a thread of its own: it is large, and the game must not wait for it ----------
struct {
    std::atomic<int> state{0};           // 0 not begun, 1 runs, 2 made, 3 failed
    Text<120> said;                      // the name of the copy, or what went wrong; read it when the state is 2 or 3
} gCopy;

HANDLE OpenToRead(const wchar_t* path) {
    return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
}
bool StampOf(const wchar_t* path, u64& time, u64& size) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &d) || (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    time = static_cast<u64>(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime;
    size = static_cast<u64>(d.nFileSizeHigh) << 32 | d.nFileSizeLow;
    return true;
}
bool UsersIn(wchar_t (&path)[MAX_PATH]) {                // path: of Steam's folder; then of "userdata" in it
    if (!*path || std::wcslen(path) > MAX_PATH - 12) return false;
    wcscat_s(path, L"\\userdata");
    const DWORD is = GetFileAttributesW(path);
    return is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY);
}
// The game has a file of Steam's own folder loaded. Steam also names the folder to the games it starts. The last guess is the usual place.
bool FindUsers(wchar_t (&path)[MAX_PATH]) {
    path[0] = 0;
    if (const HMODULE steam = GetModuleHandleW(L"steamclient64.dll")) {
        const DWORD n = GetModuleFileNameW(steam, path, MAX_PATH);
        wchar_t* const end = n && n < MAX_PATH ? std::wcsrchr(path, L'\\') : nullptr;
        *(end ? end : path) = 0;
        if (UsersIn(path)) return true;
    }
    const auto named = [&](const wchar_t* variable, const wchar_t* in) {
        const DWORD n = GetEnvironmentVariableW(variable, path, MAX_PATH);
        if (!n || n >= MAX_PATH - 20) path[0] = 0;       // room for the rest
        return *path && wcscat_s(path, in) == 0 && UsersIn(path);
    };
    return named(L"SteamPath", L"") || named(L"ProgramFiles(x86)", L"\\Steam");
}

// Copies the newest save file of this PC's Steam users. Null = made, "name" is the copy; otherwise what went wrong.
const char* CopySave(Text<120>& name) {
    wchar_t users[MAX_PATH], save[MAX_PATH] = L"", folder[MAX_PATH], copy[MAX_PATH], pattern[MAX_PATH];
    if (!FindUsers(users) || _snwprintf_s(pattern, MAX_PATH, _TRUNCATE, L"%ls\\*", users) < 0) return "the Steam folder was not found";
    u64 newest = 0, size = 0;
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileW(pattern, &found);
    for (bool more = search != INVALID_HANDLE_VALUE; more; more = FindNextFileW(search, &found)) {
        wchar_t path[MAX_PATH];
        u64 time, bytes;
        if (found.cFileName[0] == L'.') continue;
        if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%ls\\%ls\\582010\\remote\\SAVEDATA1000", users, found.cFileName) < 0) continue;
        if (!StampOf(path, time, bytes) || (save[0] && time <= newest)) continue;
        newest = time;
        size = bytes;
        wcscpy_s(save, path);
    }
    if (search != INVALID_HANDLE_VALUE) FindClose(search);
    if (!save[0]) return "no save file was found";
    if (size < 0x1000) return "the save file is too small";
    if (size > 0x10000000) return "the save file is too large";

    SYSTEMTIME t;
    GetLocalTime(&t);
    name.Set("SAVEDATA1000_%04d-%02d-%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    if (!FileOf(L"", folder)) return "the folder for the copy cannot be named";
    CreateDirectoryW(folder, nullptr);
    if (wcscat_s(folder, L"\\save_copy") != 0 || _snwprintf_s(copy, MAX_PATH, _TRUNCATE, L"%ls\\%hs", folder, name.s) < 0)
        return "the folder for the copy cannot be named";
    CreateDirectoryW(folder, nullptr);

    const DWORD bytes = static_cast<DWORD>(size);
    u8* const data = static_cast<u8*>(VirtualAlloc(nullptr, bytes * 2ull, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!data) return "no memory for the copy";
    const auto read = [&](const wchar_t* path, u8* to) {                 // all of it, and not one byte more
        const HANDLE file = OpenToRead(path);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD done = 0, more = 0;
        u8 next;
        const bool all = ReadFile(file, to, bytes, &done, nullptr) && done == bytes && ReadFile(file, &next, 1, &more, nullptr) && !more;
        CloseHandle(file);
        return all;
    };
    const auto make = [&]() -> const char* {
        if (!read(save, data)) return "the save file can not be read";
        const HANDLE file = CreateFileW(copy, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return "the copy can not be written";
        DWORD done = 0;
        const bool written = WriteFile(file, data, bytes, &done, nullptr) && done == bytes && FlushFileBuffers(file);
        CloseHandle(file);
        if (!written) return "the copy can not be written";
        u64 time, now;
        if (!StampOf(save, time, now) || now != size || time != newest) return "the game saved during the copy";
        return read(copy, data + bytes) && !std::memcmp(data, data + bytes, bytes) ? nullptr : "the copy is not the same as the save file";
    };
    const char* const wrong = make();
    VirtualFree(data, 0, MEM_RELEASE);
    return wrong;
}
DWORD WINAPI CopyThread(void*) {
    Text<120> name;
    const char* const wrong = CopySave(name);
    gCopy.said.Set("%s", wrong ? wrong : name.s);
    gCopy.state.store(wrong ? 3 : 2, std::memory_order_release);
    return 0;
}

// ---------- the state of the mod ----------
constexpr int kTowns[] = {301, 302, 303, 305, 306, 501, 502, 503, 505, 506};
bool IsTown(int stage) { return std::find(std::begin(kTowns), std::end(kTowns), stage) != std::end(kTowns); }
constexpr const char* kFree[] = {
    "Common::IDLE", "Village::IDLE", "Village::WALK", "Village::WALK_END", "Village::RUN", "Village::RUN_END", "Village::RUN_TURN",
    "Village::RUN_END_TO_TURN", "Village::DASH", "Village::DASH_END", "Village::DASH_TURN",
};
// Seconds after the arrival (see "The time of the calls"). Auto Meal acts at 10.0 s or 4 s after its look at a new hunter, whichever is later, up to
// 0.5 s late because it looks a few times per second; seen in the game: at 10.4 s, done at 11.4 s.
constexpr double kEarlyFrom = 3, kEarlyTo = 8, kLateFrom = 13;
constexpr double kSteady = 7;            // after 8 s: seconds with the same hunter and a loaded town (the 4 s of Auto Meal, and 3 more)
constexpr double kMealOver = 35;         // after an arrival from outside: so long a meal may still come (10 s, and 20 s of waiting for its moment)
constexpr double kCalm = 1;              // seconds without a talk, a window or a save
constexpr double kPause = 0.5;           // seconds between two changes
constexpr double kCheckSeconds = 10;     // so long a change is looked at
constexpr int kSameThread = 300;         // frames

constexpr Why kNoTown{"waiting for a town", "拠点に戻るのを待っています"}, kMoment{"waiting a moment", "少し待っています"},
              kNoFile{"the settings file can not be written, so the first test can not be remembered", "設定ファイルに書けないので、最初の 1 件を始められません"},
              kNoSave{"the save data can not be read", "セーブデータを読めません"};

i64 gSession;                            // the start of this game
Trial gTrial;                            // the first change that waits for the next start of the game
bool TrialIsHere() { return gTrial.kind && gTrial.session == gSession; }
Text<240> gOffReason;                    // why it does nothing until the game is restarted
const char* gOffJa = "";
Text<400> gStop;                         // stopped until the game is restarted
const char* gStopJa = "";

double gNow, gCalmFrom, gNextLook;
int gPlaceStage = -1;                    // the last stage that could be read
double gPlaceAt, gSteadyAt, gOutsideAt = -1e9;           // when it began; the same hunter since; the last arrival from outside
bool gEarly;                             // this arrival has an early time
int gStage = -2, gSlotInUse = -1, gSaving;
u64 gHunter, gSafariUnit;
bool gInTown, gLoaded;
int gWindow = -2, gThreadFrames, gJobsSaid;
DWORD gThread;
char gAction[66];
Text<400> gBehind, gWindowText;          // the values behind "a menu is open" and "a window is open", for the log
Why gWait = kNoTown;                     // why nothing is changed now, for the menu
bool gArrivalSaid;
double gNextFollow, gNextStep;

Desk gDesk;                              // the last look at the bounties
bool gDeskKnown;
Text<2000> gUnsaved;                     // changes of this mod that are not in the save file yet
int gUnsavedCount;
Text<200> gAtSaveStart;                  // "" = not known
bool gRealSave, gOneOnly;
Why gDesks;                              // something the player should know: a finished bounty that is not handed in, a full box
int gLost;                               // reward items that did not fit in this game start
u8 gLeftSaid[kDoneBits];                 // what the log has said about a bounty that stays
struct { const char* kind; bool first, early; Desk want; double at; } gCheck;            // the seconds after a change; kind null = none
struct Done { int delivered, taken, points, lost; double at; } gDone;
Text<160> gLast;                         // for the menu
bool gAgain;                             // the button "Try again"

struct { char text[8][160]; int first, count; } gChat;   // lines that wait for the chat area
void Tell(const char* text) {
    if (gChat.count < 8) std::snprintf(gChat.text[(gChat.first + gChat.count++) % 8], sizeof gChat.text[0], "%s", text);
}

// ---------- texts for the log ----------
Text<160> Named(int id) {
    Text<160> t;
    if (id < 0) t.Set("empty");
    else t.Set("%d \"%s\"", id, NameOf(id).s);
    return t;
}
Text<200> SlotText(const Desk& d, int i) {
    Text<200> t;
    Bounty b;
    if (d.Id(i) < 0) {
        t.Set("%d: empty", i);
        if (d.Progress(i)) t.Add(" (progress %d)", d.Progress(i));
    } else if (ReadBounty(d.Id(i), b)) t.Set("%d: %s %d/%d", i, Named(d.Id(i)).s, d.Progress(i), b.goal);
    else t.Set("%d: %s %d/?", i, Named(d.Id(i)).s, d.Progress(i));
    return t;
}
using AllText = Text<1500>;
AllText Slots(const Desk& d) {
    AllText t;
    for (int i = 0; i < 6; ++i) t.Add("%s%s", i ? " | " : "", SlotText(d, i).s);
    return t;
}
AllText Offers(const Desk& d) {
    AllText t;
    for (int i = 0; i < 6; ++i) {
        Bounty b;
        if (i) t.Add(" | ");
        if (!ReadBounty(d.Offer(i), b)) t.Add("%d", d.Offer(i));
        else t.Add("%s type %d, goal %d, %d points, item %d x%d", Named(b.id).s, b.type, b.goal, b.points, b.item[0], b.count[0]);
    }
    return t;
}

// ---------- the first tests, as the ini file remembers them ----------
// A first test that can not be compared: nothing of it is in the save file, so it is simply made again.
void Forget(const char* why) {
    Say("FIRST TEST [%s] is made again later: %s", gTrial.kind, why);
    gTrial = {};
    gPending[0] = gSavedState[0] = 0;
    SaveSurely();
}

void ReadMemory() {                      // at the start
    if (gTrying[0]) {
        Say("FIRST TEST [%s]: the game closed during it, so it is not tried again", gTrying);
        Refuse(gTrying, "the game closed during it");
        gTrying[0] = gPending[0] = gSavedState[0] = 0;
        SaveSurely();
    }
    gTrial = Trial::Parse(gPending);
    if (!gTrial.kind) {
        gPending[0] = gSavedState[0] = 0;
        if (!IsOnDisk()) SaveSurely();
        return;
    }
    if (gSavedState[0])
        return Note("FIRST TEST [%s] waits for save slot %d to be loaded, to compare with [%s]", gTrial.kind, gTrial.saveSlot, gSavedState);
    if (gMem.closedWell) return Forget("the game was closed without a save after it");
    if (!Same(gCrashed, gTrial.kind)) {
        Put(gCrashed, "%s", gTrial.kind);
        return Forget("the game was gone without a save after it, and was not closed in the usual way. If that happens again, it is not tried any "
                      "more");
    }
    Say("FIRST TEST [%s]: the game was gone twice in a row after it, so it is not tried again", gTrial.kind);
    Refuse(gTrial.kind, "the game closed twice after it without a save");
    gTrial = {};
    gPending[0] = gCrashed[0] = 0;
    SaveSurely();
}

// The button "Try again": failures are forgotten, and a test that waits for a character who is not loaded any more too.
void Again() {
    gAgain = false;
    Note("TRY AGAIN pressed; refused [%s], pending [%s]", gRefused, gPending);
    gRefused[0] = gCrashed[0] = 0;
    if (gTrial.kind && !TrialIsHere()) Forget("you pressed Try again");
    else SaveSurely();
}

// ---------- the chat area ----------
Text<160> DoneText(const Done& d) {
    Text<160> t;
    t.Set("Bounties: ");
    if (d.delivered) t.Add("%d handed in (+%d research points)", d.delivered, d.points);
    if (d.taken) t.Add("%s%d new", d.delivered ? ", " : "", d.taken);
    if (d.lost) t.Add(", item box full");
    return t;
}
void Report() {
    gLast = DoneText(gDone);
    Note("DONE %s", gLast.s);
    gDone = {};
    if (On(kChatMessage)) Tell(gLast.s);
}
// Stopped until the game is restarted: nothing is changed any more. The game's saves are still followed (Tick goes on as offTick).
void Stop(const char* why, const char* ja) {
    if (gStop.n) return;
    gStop.Set("%s", why);
    gStopJa = ja;
    if (gDone.delivered + gDone.taken) Report();         // what went well before comes first
    Say("STOPPED until the game is restarted: %s", why);
    if (On(kChatMessage)) Tell("Auto Bounty stopped. See its settings.");
    StopWorking(why);
}

// ---------- may something be changed now? ----------
Why Busy(const Why& why) {
    gCalmFrom = std::max(gCalmFrom, gNow + kCalm);
    return why;
}

// Changes that a loaded save does not have any more.
void Lost(const char* why) {
    gCheck.kind = nullptr;
    if (!gUnsavedCount) return;
    Say("NOT SAVED, %s: %s", why, gUnsaved.s);
    gUnsaved.Clear();
    gUnsavedCount = 0;
    if (!TrialIsHere() || gSavedState[0]) return;
    gOneOnly = true;                     // still only one first change per game start
    Forget("it was not saved");
}

void Reset(int stage, u64 hunter) {
    if (stage != gStage) {
        Note("PLACE stage %d -> %d", gStage, stage);
        gArrivalSaid = false;
    }
    if (stage == 0 && gStage != 0) {
        Lost("back at the title screen");
        gDeskKnown = false;
        gSlotInUse = -1;
    }
    gStage = stage;
    gHunter = hunter;
    gSteadyAt = gNow;
    gCalmFrom = std::max(gCalmFrom, gNow + kCalm);
}

// Counts from the same moment as Auto Meal: the first look at another stage number. A stage that can not be read for a moment changes nothing.
// The way from one town into another starts no new count in Auto Meal, so its meal of the arrival before may come at any second of the new town:
// no early time then, and none when it is not known where the hunter came from.
void Arrived(int stage) {
    if (stage < 0 || stage == gPlaceStage) return;
    const bool known = gPlaceStage >= 0, fromTown = IsTown(gPlaceStage);
    if (!fromTown) gOutsideAt = gNow;
    gEarly = known && (!fromTown || gNow - gOutsideAt >= kMealOver);
    gPlaceStage = stage;
    gPlaceAt = gNow;
}

// From 3 to 8 seconds after the arrival and again from 13 on. gBehind: why not now, for the log
bool RightTime() {
    const double since = gNow - gPlaceAt;
    gBehind.Clear();
    if (gEarly && since >= kEarlyFrom && since < kEarlyTo) return true;
    if (since >= kLateFrom && gNow - gSteadyAt >= kSteady) return true;
    if (gEarly && since < kEarlyFrom) gBehind.Set("from %g s after the arrival on", kEarlyFrom);
    else gBehind.Set("Auto Meal may act now; again from %g s after the arrival on, %g s with the same hunter", kLateFrom, kSteady);
    return false;
}

// en null = a change may be made in this frame, otherwise why not. fresh = right before a change: nothing is taken from an earlier look.
Why Look(bool fresh) {
    gBehind.Clear();
    if (const DWORD thread = GetCurrentThreadId(); thread != gThread) {
        Note("THREAD the update runs on thread %lu (before: %lu)", thread, gThread);
        gThread = thread;
        gThreadFrames = 0;
    } else if (!fresh) ++gThreadFrames;

    Place place;
    if (!ReadPlace(place)) {
        Reset(-2, 0);
        return {"waiting for the game", "ゲームの準備を待っています"};
    }
    Arrived(place.stage);
    const u64 hunter = Hunter();
    if (place.stage != gStage || hunter != gHunter) Reset(place.stage, hunter);
    gLoaded = place.quiet;
    gInTown = place.town && IsTown(place.stage);
    if (!place.quiet) {
        gSteadyAt = gNow;
        gCalmFrom = std::max(gCalmFrom, gNow + kCalm);
    }
    if (!gInTown) return kNoTown;
    if (!place.quiet) return {"the town is loading", "拠点を読み込んでいます"};
    if (!hunter) return {"your hunter can not be read", "ハンターを読めません"};
    int quest, state, slot, saving, set, id;
    u64 save;
    if (!ReadQuest(quest, state)) return {"the quest can not be read", "クエストを読めません"};
    if (quest != -1 || state != 0) return Busy({"a quest is accepted", "クエストを受けています"});
    if (!ReadSlot(save, slot, saving)) return kNoSave;
    if (saving) return Busy({"the game is saving", "ゲームがセーブしています"});
    ReadAction(hunter, gAction, set, id);
    if ((set == 1 && (id == 58 || id == 59)) || std::strstr(gAction, "TALK")) return Busy({"you are talking to someone", "だれかと話しています"});
    if (std::none_of(std::begin(kFree), std::end(kFree), [](const char* name) { return Same(name, gAction); }))
        return Busy({"your hunter is busy", "ハンターが何かをしています"});
    Text<200> menu;
    if (MenuOpen(menu)) {
        gBehind.Set("%s", menu.s);
        return Busy({"a menu is open", "メニューが開いています"});
    }
    if (fresh || gNow >= gNextLook) {
        gNextLook = gNow + 0.25;
        gWindow = OpenWindow(gSafariUnit, gWindowText);
    }
    if (gWindow != -1) gBehind = gWindowText;
    if (gWindow == -2) return Busy({"the windows can not be read", "画面の一覧を読めません"});
    if (gWindow >= 0) return Busy(kWindows[gWindow].open);
    if (const char* const tables = TablesProblem()) return Busy({tables, "ゲームの表がまだありません"});
    if (!Thing(kChatAt, kChatTable)) return Busy({"the chat is not there yet", "チャットの準備を待っています"});
    if (gNow < gCalmFrom || !RightTime()) return kMoment;
    if (gThreadFrames < kSameThread) return {"the update has just changed its thread", "ゲームの処理の場所が変わったところです"};
    if (Text<20> jobs; !JobsIdle(jobs)) {
        if (gJobsSaid++ < 3) Note("JOBS the game's job threads are not idle: %s", jobs.s);
        return {"the game's other threads are at work", "ゲームのほかの処理が動いています"};
    }
    return {};
}

// ---------- following the slots: arrivals, what the player does, what is saved ----------
// The offers are part of the save data, and the game draws new ones only at the end of a quest. So a bounty that was cancelled is remembered together
// with the offers of its save slot, also over a return to the title screen and a restart of the game: "slot offers bounties|slot offers bounties"
Text<80> SlotAndOffers(const Desk& d) {
    Text<80> t;
    t.Set("%d ", d.slot);
    for (int i = 0; i < 6; ++i) t.Add("%s%d", i ? "," : "", d.Offer(i));
    return t;
}

void ReadCancelled(const Desk& d) {
    const Text<80> own = SlotAndOffers(d);
    static Part part[100], ids[kTextSize / 2];
    gCancelledCount = 0;
    const int parts = std::min<int>(Split(gCancelledText, gCancelledText + std::strlen(gCancelledText), '|', part), std::size(part));
    for (int i = 0; i < parts; ++i) {
        const char *const from = part[i].from + own.n, *const to = part[i].to;
        if (to - part[i].from <= own.n || std::strncmp(part[i].from, own.s, static_cast<std::size_t>(own.n)) != 0 || *from != ' ') continue;
        if (std::find(from + 1, to, ' ') != to) continue;
        const int count = std::min<int>(Split(from + 1, to, ',', ids), std::size(ids));
        for (int k = 0, id; k < count; ++k) if (Number(ids[k].from, ids[k].to, id)) Cancel(id);
    }
    if (!gCancelledCount) return;
    Text<2000> t;
    for (int i = 0; i < gCancelledCount; ++i) t.Add("%s%s", i ? ", " : "", Named(gCancelled[i]).s);
    Note("CANCELLED before, with the same offers, so not taken again: %s", t.s);
}

// The text always fits: when it would be too long, only the cancelled ones that are on offer are kept (no other one can be taken while the offers
// stay the same), and then only the own part, when somebody else wrote much into the file.
void KeepCancelled(const Desk& d) {
    static Text<8000> others, own;
    static Part part[100];
    others.Clear();
    const int parts = std::min<int>(Split(gCancelledText, gCancelledText + std::strlen(gCancelledText), '|', part), std::size(part));
    for (int i = 0; i < parts; ++i) {
        const Part& p = part[i];
        if (p.from == p.to || (p.to - p.from > 1 && p.from[0] == '0' + d.slot && p.from[1] == ' ')) continue;
        others.Add("%.*s|", static_cast<int>(p.to - p.from), p.from);
    }
    const auto list = [&](bool all) {
        bool any = false;
        own.Set("%s ", SlotAndOffers(d).s);
        for (int i = 0; i < gCancelledCount; ++i) {
            bool offered = all;
            for (int k = 0; k < 6; ++k) offered |= d.Offer(k) == gCancelled[i];
            if (!offered) continue;
            own.Add("%s%d", any ? "," : "", gCancelled[i]);
            any = true;
        }
    };
    list(true);
    if (others.n + own.n >= kTextSize) list(false);
    if (others.n + own.n >= kTextSize) others.Clear();
    Put(gCancelledText, "%s%s", others.s, own.s);
    SaveSurely();
}

// After a restart of the game: the loaded save must hold what was there when the game saved.
void Compare(const Desk& d) {
    if (!gTrial.kind || TrialIsHere() || gTrial.saveSlot != d.slot || !gSavedState[0]) return;
    static Box box;
    u64 save;
    int slot, saving;
    if (!box.Load(d.save) || !ReadSlot(save, slot, saving) || saving) return;
    Snap now, saved;
    Text<200> text;
    Text<250> wrong;
    now.Of(d, box, gTrial.id, gTrial.item);
    now.Print(text);
    Part part[8];
    const int parts = std::min<int>(Split(gSavedState, gSavedState + std::strlen(gSavedState), '|', part), std::size(part));
    for (int i = 0; i < parts; ++i) {
        if (saved.Parse(part[i])) saved.Problem(now, wrong);
        else wrong.Set("the settings file was changed");
        if (!wrong.n) break;
    }
    const char* const kind = gTrial.kind;
    Note("COMPARE [%s] saved [%s], loaded [%s]: %s", kind, gSavedState, text.s, wrong.n ? wrong.s : "the same");
    gTrial = {};
    gPending[0] = gSavedState[0] = gCrashed[0] = 0;
    if (wrong.n) {
        Text<300> why;
        why.Set("not the same after a restart: %s", wrong.s);
        Refuse(kind, why.s);
    } else Prove(kind);
    const bool kept = SaveSurely();
    if (wrong.n) Say("FIRST TEST [%s] FAILED after the restart: %s", kind, wrong.s);
    else Say("FIRST TEST [%s] PASSED%s", kind, kept ? "" : ", but it is NOT in the settings file yet: nothing is changed until it is");
}

void Follow() {
    if (gInTown && gLoaded && gChat.count) {
        const char* const line = gChat.text[gChat.first];
        gChat.first = (gChat.first + 1) % 8;
        --gChat.count;
        Note(ChatMessage(line) ? "message: %s" : "message NOT shown: %s", line);
    }
    // the save data is only looked at in a town or out on a map, not on the title screen, where a slot may be half loaded
    static Desk d, p;
    if (gStage <= 0 || !gLoaded || !gHunter || !ReadDesk(d)) {
        gDeskKnown = false;
        return;
    }
    if (d.slot != gSlotInUse) {
        Note("SAVE SLOT %d -> %d", gSlotInUse, d.slot);
        if (gSlotInUse >= 0) Lost("another character was loaded");
        gSlotInUse = d.slot;
        gDeskKnown = false;
        ReadCancelled(d);
        gArrivalSaid = false;
        gCheck.kind = nullptr;
    }
    if (gInTown) Compare(d);
    if (gInTown && !gArrivalSaid) {
        gArrivalSaid = true;
        Text<20> jobs;
        Text<200> menu;
        Text<400> windows;
        u64 safari;
        JobsIdle(jobs);
        MenuOpen(menu);
        OpenWindow(safari, windows, true);
        if (LogOn())
            Note("ARRIVAL stage %d, save slot %d, Resource Center %s, story %d, research points %d, job threads %s, thread %lu\n"
                  "    MENU %s; windows %s\n    SLOTS %s\n    OFFERS %s", gStage, d.slot, d.Open() ? "open" : "NOT open", d.story, d.points, jobs.s,
                  gThread, menu.s, windows.n ? windows.s : "none in the list", Slots(d).s, Offers(d).s);
    }
    const bool known = gDeskKnown;
    p = gDesk;
    gDesk = d;
    gDeskKnown = true;
    if (!known || !std::memcmp(p.block, d.block, kBlockSize)) return;
    if (!p.SameOffers(d)) {
        Note("OFFERS changed: %s", Offers(d).s);
        ReadCancelled(d);
    }
    bool cancelled = false;
    for (int i = 0; i < 6; ++i) {
        const int a = p.Id(i), b = d.Id(i);
        if (a == b) {
            int quest = -9, state;
            if (a < 0 || p.Progress(i) == d.Progress(i)) continue;
            ReadQuest(quest, state);
            Note("COUNT slot %s (before: %d), quest %d", SlotText(d, i).s, p.Progress(i), quest);
            continue;
        }
        const bool finished = Finished(p, i, a);
        if (a >= 0 && !finished) {
            Cancel(a);
            cancelled = true;
        }
        Text<100> how;
        if (a >= 0 && finished) how.Set(", handed in; marked before %s, now %s", YesNo(p.Done(a)), YesNo(d.Done(a)));
        else if (a >= 0) how.Set(", cancelled or replaced: not taken again while it is on offer");
        Note("PLAYER slot %d: %s %d -> %s %d%s; points %d -> %d; [%s]", i, Named(a).s, p.Progress(i), Named(b).s, d.Progress(i), how.s, p.points,
              d.points, gAction);
    }
    if (cancelled) KeepCancelled(d);
}

// ---------- saves of the game ----------
void TakeSnap(Text<200>& to) {           // the state of the first test of this game start, "" = there is none
    static Desk d;
    static Box box;
    Snap now;
    to.Clear();
    if (!TrialIsHere() || !ReadDesk(d) || d.slot != gTrial.saveSlot || !box.Load(d.save)) return;
    now.Of(d, box, gTrial.id, gTrial.item);
    now.Print(to);
}
// True when the first change is not there any more although the player did not touch it: another state was loaded.
bool Undone() {
    static Desk d;
    if (!ReadDesk(d)) return true;
    const int there = d.Id(gTrial.slot);
    return gTrial.kind == kDelivery ? there == gTrial.id && Finished(d, gTrial.slot, there) : there == -1 && !IsCancelled(gTrial.id);
}

void WatchSaving() {
    u64 save;
    int slot, saving;
    if (!ReadSlot(save, slot, saving)) return;
    gRealSave |= saving == 2;
    if ((saving != 0) == (gSaving != 0)) return;
    gSaving = saving;
    if (saving) {
        TakeSnap(gAtSaveStart);
        gRealSave = saving == 2;
        return Note("SAVING %d", saving);
    }
    const Text<200> start = gAtSaveStart;
    gAtSaveStart.Clear();
    // a save of the game goes 0, 2, 1, 0; the title screen only 0, 1, 0
    if (!gRealSave) return Note("SAVING ended, but it was not a save of the character");
    if (const int result = SaveResult(); result != 1) {
        Text<40> says;
        result < 0 ? says.Set("nothing readable") : says.Set("error %d", result);
        return Say("SAVE FAILED: the game reports %s. Not saved yet: [%s]", says.s, gUnsaved.s);
    }
    Text<200> end;
    TakeSnap(end);
    if (end.n && !gSavedState[0] && Undone()) return Lost("the save holds the state from before it");
    if (gUnsavedCount) Say("SAVED: %s", gUnsaved.s);
    else Note("SAVED");
    gUnsaved.Clear();
    gUnsavedCount = 0;
    if (!start.n || !end.n) return;
    if (Same(start.s, end.s)) Put(gSavedState, "%s", start.s);
    else Put(gSavedState, "%s|%s", start.s, end.s);
    gCrashed[0] = 0;
    const bool kept = SaveSurely();
    Note("SAVED the state of the first test: [%s]%s", gSavedState, kept ? "" : ", but the settings file could not be written");
}

// ---------- the two changes ----------
// Everything is the game's own function, in the order in which the desk calls them (exe+0x10DC4E0, 0x10D9010).
constexpr u64 kSetSlot = 0x1369920, kSetProgress = 0x1368F10, kAddPoints = 0x1349D10, kWishList = 0x1896130, kGiveItem = 0x18951E0,
              kEnter = 0x2E13000, kLeave = 0x2E13008;
template <class R, class... A> R Call(u64 rva, A... a) { return reinterpret_cast<R (*)(A...)>(Exe() + rva)(a...); }

// Hands in one ordinary bounty. left: what did not fit into the box, for each of the three rewards
void HandIn(u64 save, int slot, const Bounty& b, int (&left)[3]) {
    const u64 mark = save + kDoneAt + static_cast<unsigned>(b.id >> 5) * 4;
    void (*enter)(u64) = nullptr;        // the lock of the save data, entered as the game does it
    void (*leave)(u64) = nullptr;
    if (!Read(Exe() + kEnter, enter) || !Read(Exe() + kLeave, leave) || !enter || !leave) return;        // the check after it sees it
    u32 bits;
    enter(save + 8);
    const bool marked = Read(mark, bits) && Write(mark, bits | 1u << (b.id & 31));
    leave(save + 8);
    if (!marked) return;
    Call<void>(kAddPoints, save, b.points);
    for (int i = 0; i < 3; ++i) {
        if (!b.item[i]) continue;
        Call<u8>(kWishList, b.item[i], b.count[i]);
        left[i] = Call<i32>(kGiveItem, b.item[i], b.count[i], 1, u64{0});
    }
    Call<void>(kSetSlot, save, slot, -1);
    Call<void>(kSetProgress, save, 0, slot, 0);
}
// Takes one bounty of the offers into an empty slot.
void Take(u64 save, int slot, int id) { Call<void>(kSetSlot, save, slot, id); }

// Empty when everything is there that must be there after a change, and nothing else has changed.
void Difference(const Desk& want, const Desk& now, Text<250>& wrong) {
    if (now.save != want.save) return wrong.Set("another save slot is in use");
    if (now.points != want.points) return wrong.Set("the points are %d and not %d", now.points, want.points);
    for (int at = kBlockAt; at < kBlockAt + kBlockSize; at += 4)
        if (const i32 is = now.At(at), not_ = want.At(at); is != not_)
            return wrong.Set("the save data at +0x%X is %d and not %d", static_cast<unsigned>(at), is, not_);
}

void Failed(const char* kind, bool first, const char* wrong) {
    gCheck.kind = nullptr;
    if (first) {
        gTrial = {};
        gTrying[0] = gPending[0] = gSavedState[0] = 0;
        Refuse(kind, wrong);
        SaveSurely();
    }
    Text<400> why;
    why.Set("%s a bounty did not go as expected (%s)", kind == kDelivery ? "handing in" : "taking", wrong);
    Stop(why.s, "結果が見込みと違いました（わけは記録に）");
}

// en null when something may be changed: the save file was copied once and the ini file can be written.
Why PrepareFirst() {
    static bool told;
    // what the first tests have shown must be in the file before anything else is changed: the next start of the game compares with it
    if (!IsOnDisk()) return kNoFile;
    if (gMem.saveCopied) return {};
    constexpr Why kCopying{"copying the save file once", "セーブデータの控えを 1 回だけ取っています"};
    const int state = gCopy.state.load(std::memory_order_acquire);
    if (state == 0) {
        Note("SAVE COPY starts");
        gCopy.state.store(1);
        if (const HANDLE thread = CreateThread(nullptr, 0, CopyThread, nullptr, 0, nullptr)) CloseHandle(thread);
        else {
            gCopy.said.Set("no thread for it");
            gCopy.state.store(3);
        }
    }
    if (state < 2) return kCopying;
    if (state == 3) {
        if (!told) Say("SAVE COPY failed, so nothing is changed in this game start: %s", gCopy.said.s);
        told = true;
        return {"the save file could not be copied, so it does not start", "セーブデータの控えを取れなかったので、始めません"};
    }
    Say("SAVE COPY made: %s in the folder save_copy of this mod", gCopy.said.s);
    gMem.saveCopied = true;
    return SaveSurely() ? Why{} : kNoFile;
}

constexpr Why kOddReward{"a finished bounty has an unusual reward: hand it in at the desk", "報酬がふつうと違うバウンティがあります。窓口で渡してください"},
              kNoPlace{"no empty place in the item box for a reward: the bounty is not handed in", "アイテムボックスに報酬を入れる空きがないので、渡していません"};
Why CanNotHandIn(const Bounty& b, const Box& box) {      // en null = it can be handed in
    int free = box.free;
    for (int k = 0; k < 3; ++k) {
        if (!b.item[k]) continue;
        if (b.count[k] <= 0 || !IsSphere(b.item[k]))
            return kOddReward;
        const bool before = std::find(b.item, b.item + k, b.item[k]) != b.item + k;
        if (!box.Has(b.item[k]) && !before && --free < 0) return kNoPlace;
    }
    return {};
}

// One change: a bounty is handed in, or taken. en null = it was made.
Why Change(const char* kind, int slot, const Bounty& b) {
    static Desk before, want, after;
    static Box box, had, boxNow;
    const bool first = !IsProven(kind), hand = kind == kDelivery;
    if (const Why ready = PrepareFirst()) return ready;
    if (first) {
        Put(gTrying, "%s", kind);
        if (!SaveSurely()) {             // tried again when the file can be written
            gTrying[0] = 0;
            return kNoFile;
        }
    }
    // everything once more, right before the calls
    Text<600> gone;
    Text<200> code;
    if (const Why busy = Look(true)) {
        gone.Set("%s", busy.en);
        if (gBehind.n) gone.Add(" (%s)", gBehind.s);
    } else if (CodeProblem(true, code)) gone.Set("%s", code.s);
    Bounty now;
    bool same = !gone.n && ReadDesk(before) && box.Load(before.save) && before.slot == gSlotInUse && before.Open() && ReadBounty(b.id, now) &&
                !now.kind;
    if (same && hand) same = before.Id(slot) == b.id && before.Progress(slot) >= b.goal && !CanNotHandIn(b, box);
    else if (same) {
        bool offered = false;
        for (int i = 0; i < 6; ++i) offered |= before.Offer(i) == b.id;
        same = before.Id(slot) == -1 && !before.Progress(slot) && MayTake(before, b) && offered;
    }
    if (!same) {
        Note("GIVEN UP at the last moment [%s] slot %d, bounty %d: %s", kind, slot, b.id, gone.n ? gone.s : "the bounties changed");
        if (first) {
            gTrying[0] = 0;
            SaveSurely();
        }
        if (!gone.n || !CodeProblem(true, code)) return {"something changed at the last moment", "直前に何かが変わりました"};
        Stop("another mod changed a function of the game that is needed", "必要なゲームの処理を、ほかの MOD が変えています");
        return {gStop.s, gStopJa};
    }

    // what must be there afterwards
    int fit[3] = {}, rest[3] = {};
    had = box;
    want = before;
    if (hand) {
        want.SetDone(b.id);
        want.Set(kSlots + slot * 4, -1);
        want.Set(kProgress + slot * 4, 0);
        want.points = static_cast<int>(std::min<i64>(static_cast<i64>(before.points) + b.points, kMostPoints));
        for (int k = 0; k < 3; ++k) if (b.item[k]) fit[k] = box.Add(b.item[k], b.count[k]);
    } else want.Set(kSlots + slot * 4, b.id);
    Text<200> rewards;
    for (int k = 0; k < 3; ++k)
        if (b.item[k]) rewards.Add("%sitem %d x%d (box %d)", rewards.n ? ", " : "", b.item[k], b.count[k], had.Count(b.item[k]));
    Note("%s%s slot %d, %s, progress %d/%d, %d points, %s; points %d, stage %d, %s s after the arrival, thread %lu, [%s]", first ? "FIRST " : "",
          hand ? "DELIVER" : "REGISTER", slot, Named(b.id).s, before.Progress(slot), b.goal, b.points, rewards.s, before.points, gStage,
          Tenth(gNow - gPlaceAt).s, gThread, gAction);
    const double start = Seconds();
    if (hand) HandIn(before.save, slot, b, rest);
    else Take(before.save, slot, b.id);
    const double ms = (Seconds() - start) * 1000;

    const bool readable = ReadDesk(after), known = readable && boxNow.Load(after.save);
    Text<250> wrong;
    if (known) Difference(want, after, wrong);
    else wrong.Set("the save data can not be read afterwards");
    Text<200> boxes;
    int lost = 0;
    for (int k = 0; k < 3; ++k) {
        const int item = b.item[k], there = known ? boxNow.Count(item) : 0;
        lost += rest[k];
        if (!item) continue;
        if (known) boxes.Add("%sitem %d: %d -> %d", boxes.n ? ", " : "", item, had.Count(item), there);
        if (wrong.n || !hand) continue;
        if (there != box.Count(item)) wrong.Set("item %d is there %d times and not %d times", item, there, box.Count(item));
        else if (rest[k] != fit[k]) wrong.Set("%d of item %d did not fit, and not %d", rest[k], item, fit[k]);
    }
    Text<24> points;
    if (readable) points.Set("%d", after.points);
    Note("CHECK %s%s: slot %s, marked %s -> %s, points %d -> %s, box %s, did not fit %d/%d/%d, %.2f ms", wrong.n ? "NOT AS EXPECTED: " : "ok",
          wrong.s, readable ? SlotText(after, slot).s : "?", YesNo(before.Done(b.id)), readable ? YesNo(after.Done(b.id)) : "", before.points,
          points.s, known ? boxes.s : "?", rest[0], rest[1], rest[2], ms);
    gUnsaved.Add("%sbounty %d %s (slot %d)", gUnsavedCount++ ? "; " : "", b.id, hand ? "handed in" : "taken", slot);
    if (readable) gDesk = after;
    if (lost > 0) {
        Text<200> full;
        for (int k = 0; k < 3; ++k) if (rest[k] > 0) full.Add("%s%d of item %d", full.n ? ", " : "", rest[k], b.item[k]);
        Note("BOX FULL: %s did not fit and is lost, as at the desk; the points count", full.s);
    }
    if (wrong.n) {
        Failed(kind, first, wrong.s);
        return {gStop.s, gStopJa};
    }
    if (hand) {
        ++gDone.delivered;
        gDone.points += after.points - before.points;
        gDone.lost += lost;
        gLost += lost;
    } else ++gDone.taken;
    gDone.at = gNow;
    gCheck = {kind, first, false, after, gNow};
    if (first) {
        gTrial = {kind, gSession, before.slot, slot, b.id, 0};
        if (hand) for (int k = 2; k >= 0; --k) if (b.item[k]) gTrial.item = b.item[k];
        gTrial.Print();
        gSavedState[0] = 0;
        gMem.closedWell = false;
        SaveSurely();                    // when it fails it is tried again every second, and nothing more is changed in this game start anyway
    }
    return {};
}

// Hands in one bounty, or takes one. en null = a change was made, otherwise why not.
Why Step() {
    static Desk d;
    static Box box;
    static Text<460> noDelivery, noRegistration;
    if (!ReadDesk(d)) return kNoSave;
    // other offers than at the last look: what was cancelled belongs to the old ones, so that is read first
    if (!gDeskKnown || !d.SameOffers(gDesk)) {
        gNextFollow = gNextStep = 0;
        return kMoment;
    }
    if (!d.Open()) return {"the Resource Center is not open for this character yet", "このキャラクターでは、資源管理所がまだ使えません"};
    Bounty b;
    for (int i = 0; i < 6; ++i) {
        if (d.Id(i) == -1 || ReadBounty(d.Id(i), b)) continue;
        Stop("a bounty slot is not as expected", "バウンティの枠が見込みと違う");
        return {gStop.s, gStopJa};
    }

    Why no, left;
    Text<400> bad;
    if (On(kDeliver)) {
        if (RefusedWhy(kDelivery, bad)) {
            noDelivery.Set("handing in did not work: %s", bad.s);
            no = {noDelivery.s, "渡すのがうまくいきませんでした（わけは記録に）"};
        } else {
            if (!box.Load(d.save)) return {"the item box can not be read", "アイテムボックスを読めません"};
            for (int i = 0; i < 6; ++i) {
                if (!Finished(d, i, d.Id(i)) || !ReadBounty(d.Id(i), b)) continue;
                const Why stays = CanNotHandIn(b, box);
                if (!stays) {
                    gDesks = {};
                    return Change(kDelivery, i, b);
                }
                left = stays;
                u8& said = gLeftSaid[b.id];              // the table has at most kDoneBits rows (TablesProblem)
                const u8 bit = stays.en == kNoPlace.en ? 2 : 1;          // the log says each of the two reasons once for a bounty
                if (!(said & bit)) Note("LEFT slot %s: %s", SlotText(d, i).s, stays.en);
                said |= bit;
            }
        }
    }
    gDesks = left;
    if (On(kRegister)) {
        if (RefusedWhy(kRegistration, bad)) {
            noRegistration.Set("taking new ones did not work: %s", bad.s);
            if (!no) no = {noRegistration.s, "新しく受けるのがうまくいきませんでした（わけは記録に）"};
        } else {
            int empty = 0;
            while (empty < 6 && (d.Id(empty) != -1 || d.Progress(empty))) ++empty;
            if (empty < 6 && BestOffer(d, b)) return Change(kRegistration, empty, b);
            if (empty < 6 && !no) no = {"no new bounty is on offer", "新しいバウンティの候補がありません"};
        }
    }
    return no ? no : Why{"nothing to do", "することはありません"};
}

// ---------- the seconds after a change ----------
void Settle(const char* how) {
    const bool first = gCheck.first;
    const char* const kind = gCheck.kind;
    gCheck.kind = nullptr;
    Note("LATER unchanged %s", how);
    if (!first) return;
    gTrying[0] = 0;
    SaveSurely();
    Say("FIRST TEST [%s] is good so far. It is compared again after a save and a restart of the game; until then nothing more is changed", kind);
}

void StepCheck(const Why& busy) {
    if (!gCheck.kind) return;
    const double age = gNow - gCheck.at;
    Text<200> how;
    // Once the player talks to someone, opens a window or leaves, a difference is his or the game's doing: the look before that counts.
    if (busy && !(busy.en == kMoment.en && age < kCheckSeconds)) {
        how.Set("after %s s (%s)", Tenth(age).s, busy.en);
        return Settle(how.s);
    }
    if (!gDeskKnown) return;
    for (int i = 0; i < 6; ++i) {
        if (gDesk.Id(i) == gCheck.want.Id(i) && gDesk.Progress(i) == gCheck.want.Progress(i)) continue;
        Note("LATER slot %s and was %s", SlotText(gDesk, i).s, SlotText(gCheck.want, i).s);
        how.Set("a slot changed by itself after %s s", Tenth(age).s);
        return Failed(gCheck.kind, gCheck.first, how.s);
    }
    if (!gCheck.early && age >= 1) {
        gCheck.early = true;
        Note("LATER 1 s: %s", Slots(gDesk).s);
    }
    if (age >= kCheckSeconds) Settle("for 10 s");
}

// Why nothing is changed although this is a good moment: a first test that is not finished. en null = go on.
Why Rest() {
    if (gOneOnly) return {"one first change was made in this game start; it goes on after a restart", "この起動では、最初の 1 件を済ませました。次の起動で続けます"};
    if (!gTrial.kind) return {};
    if (!TrialIsHere()) return {"the first change is compared when that character is loaded", "最初の 1 件は、そのキャラクターを読み込んだときに見比べます"};
    if (gSavedState[0])
        return {"one first change was made and saved; it goes on after you restart the game", "最初の 1 件を済ませ、セーブもされました。ゲームを起動し直すと続けます"};
    return {"one first change was made; it goes on after a save and a restart of the game", "最初の 1 件を済ませました。セーブしてゲームを起動し直すと続けます"};
}

// ---------- the Tailraider safari: only written to the log, never touched ----------
// With the log on, every change of its part of the save data is noted in the frame in which it is seen, so that one start and one collection by hand
// show the whole order for a later version.
constexpr int kSafariAt = 0x1034D8, kSafariSize = 0x16F8, kListAt = 0x105028, kListRecord = 0x48, kListCount = 400, kRewards = 25,
              kMostSafariLines = 400;
struct SafariPart { int at, size; const char* name; };
constexpr SafariPart kSafariParts[] = {
    {0x1034DC, 2, "elapsed"}, {0x1034DE, 2, "party"}, {0x1034E0, 2, "map"}, {0x1034E2, 2, "route"}, {0x1034F0, 0x540, "party 0"},
    {0x103A30, 0x540, "party 1"}, {0x103F70, 0x540, "party 2"}, {0x1044B0, 0x540, "party out"}, {0x1049F8, 4, "claimed bits"},
    {0x104A00, 5 * 0x48, "investigation"}, {0x104B70, 4, "investigation mask"}, {0x104B78, 1, "ready"},
};
struct Reward { i32 item, count, a[2]; };
u8 gSafari[2][kSafariSize], gList[2][kListCount][kListRecord];
Reward gRewards[kRewards];
int gSafariNew, gListNew;                // which of the two is the newer look
u64 gSafariSave;
int gSafariPoints, gSafariPhase, gSafariLines;
double gNextList;
Box gSafariBox;
bool gSafariBoxKnown, gRewardsKnown;
Text<7000> gSafariText;

template <class T> T Of(const u8* from) {
    T v;
    std::memcpy(&v, from, sizeof v);
    return v;
}
Text<500> SafariState(const u8* b) {
    const auto whole = [&](int at) { return Of<i32>(b + at - kSafariAt); };
    const auto half = [&](int at) { return Of<i16>(b + at - kSafariAt); };
    Text<500> t;
    t.Set("elapsed %d, party %d, map %d, route %d, claimed 0x%X, investigation mask 0x%X, ready %d, stats", half(0x1034DC), half(0x1034DE),
          half(0x1034E0), half(0x1034E2), static_cast<unsigned>(whole(0x1049F8)), static_cast<unsigned>(whole(0x104B70)), b[0x104B78 - kSafariAt]);
    for (int p = 0, at = 0x1034F0; p < 4; ++p, at += 0x540) {
        constexpr const char* kNames[] = {"0", "1", "2", "out"};
        t.Add(" %s: %d/%d/%d", kNames[p], whole(at + 0xC), whole(at + 0x10), whole(at + 0x14));
    }
    t.Add(", investigations");
    for (int i = 0; i < 5; ++i) t.Add(" %d", whole(0x104A00 + i * 0x48 + 8));
    return t;
}
void SafariChanges(const u8* before, const u8* now) {    // -> gSafariText, at most 120 of them
    int all = 0;
    gSafariText.Clear();
    for (int i = 0; i < kSafariSize; i += 4) {
        const u32 a = Of<u32>(before + i), b = Of<u32>(now + i);
        if (a == b || ++all > 120) continue;
        const int at = kSafariAt + i;
        const SafariPart* part = nullptr;
        for (const SafariPart& p : kSafariParts) if (at + 3 >= p.at && at < p.at + p.size) part = &p;
        gSafariText.Add(" +%X", static_cast<unsigned>(at));
        if (part && part->size > 4) gSafariText.Add(" (%s +%X)", part->name, static_cast<unsigned>(at - part->at));
        else if (part) gSafariText.Add(" (%s)", part->name);
        gSafariText.Add(" %X->%X;", a, b);
    }
    Text<24> count;
    count.Set("%d values:", all);
    std::memmove(gSafariText.s + count.n, gSafariText.s, std::min<std::size_t>(static_cast<unsigned>(gSafariText.n) + 1, sizeof gSafariText.s - 24));
    std::memcpy(gSafariText.s, count.s, static_cast<unsigned>(count.n));
}

void ReadRewards() {
    const u64 all = Thing(kFacilitiesAt, kFacilitiesTable), explore = all ? Ptr(all + 0x98) : 0;
    static Reward now[kRewards];
    u64 table;
    if (!explore || !Read(explore, table) || table != Exe() + kExploreTable || !Read(explore + 0x878, now)) return;
    if (gRewardsKnown && !std::memcmp(now, gRewards, sizeof now)) return;
    gRewardsKnown = true;
    std::memcpy(gRewards, now, sizeof now);
    Text<1000> t;
    for (int i = 0; i < kRewards; ++i)
        if (gRewards[i].item) t.Add("%s[%d] item %d x%d", t.n ? ", " : "", i, gRewards[i].item, gRewards[i].count);
    Note("SAFARI rewards: %s", t.n ? t.s : "all 25 empty");
}

// the 400 investigations of the player: +8 the quest, +0xC a mark that keeps it
void LookAtList(u64 save) {
    const bool first = gNextList == 0 || !gSafariBoxKnown;
    gListNew ^= 1;
    const auto &now = gList[gListNew], &before = gList[gListNew ^ 1];
    if (!Read(save + kListAt, gList[gListNew]) || first || !std::memcmp(now, before, sizeof now)) return;
    Text<2000> t;
    int count = 0;
    for (int i = 0; i < kListCount; ++i) {
        if (!std::memcmp(now[i], before[i], kListRecord) || ++count > 40) continue;
        t.Add("%s[%d] %d -> %d", t.n ? ", " : "", i, Of<i32>(before[i] + 8), Of<i32>(now[i] + 8));
    }
    if (gSafariLines++ < kMostSafariLines) Note("SAFARI investigation list, %d places changed: %s", count, t.s);
}

void WatchSafari() {
    static Box box;
    u64 save = 0;
    int slot, saving, points;
    if (!LogOn() || !gInTown || !gLoaded || !gHunter || !ReadSlot(save, slot, saving)) {
        gSafariSave = 0;
        return;
    }
    const auto &now = gSafari[gSafariNew ^ 1], &before = gSafari[gSafariNew];
    if (!Read(save + kSafariAt, gSafari[gSafariNew ^ 1]) || !Read(save + kPointsAt, points)) return;
    if (save != gSafariSave) {
        gSafariSave = save;
        gSafariPoints = points;
        gRewardsKnown = gSafariBoxKnown = false;
        gNextList = 0;
        std::memcpy(gSafari[gSafariNew], now, sizeof now);
        Note("SAFARI now: %s", SafariState(now).s);
    }
    i32 phase = 0;
    if (gSafariUnit && !Read(gSafariUnit + 0x1D04, phase)) phase = -1;
    if (phase != gSafariPhase) Note("SAFARI window phase %d -> %d", gSafariPhase, phase);
    gSafariPhase = phase;
    ReadRewards();
    if (std::memcmp(now, before, sizeof now) != 0) {
        if (gSafariLines++ < kMostSafariLines) {
            SafariChanges(before, now);
            Note("SAFARI changed, points %d -> %d, window phase %d, [%s]: %s\n    now: %s", gSafariPoints, points, phase, gAction, gSafariText.s,
                  SafariState(now).s);
            if (gSafariBoxKnown && box.Load(save)) {
                Text<1000> t;
                for (int i = 0; i < kRewards; ++i)
                    if (const int item = gRewards[i].item; item > 0)
                        t.Add(" [%d] item %d %d -> %d;", i, item, gSafariBox.Count(item), box.Count(item));
                Note("SAFARI box:%s", t.s);
                gSafariBox = box;
            }
            LookAtList(save);
        }
        gSafariNew ^= 1;
    } else if (points != gSafariPoints && phase) Note("SAFARI points %d -> %d with the window open", gSafariPoints, points);
    gSafariPoints = points;
    if (gNow < gNextList) return;
    gNextList = gNow + 1;
    LookAtList(save);
    gSafariBoxKnown = gSafariBox.Load(save);
}

// ---------- the frame ----------
struct { double sum, most, next; int count; } gCost;
void Summary(const char* why) {
    Note("SUMMARY %s: not saved yet [%s], reward items lost %d, cost %.3f ms per frame, at most %.1f ms", why, gUnsaved.s, gLost,
          gCost.count ? gCost.sum / gCost.count : 0, gCost.most);
    gCost.sum = gCost.most = 0;
    gCost.count = 0;
}

void Tick() {                            // also as offTick: when the mod has stopped itself, the saves of the game are still followed
    static double nextQuarter, nextDetail;
    static bool wasEnabled = true, logged;
    static Text<460> waitLogged;
    static Text<400> detailLogged;
    if (!gReady) return;
    gNow = Seconds();
    if (gNow >= nextQuarter) {
        nextQuarter = gNow + 0.25;
        if (On(kEnabled) != wasEnabled) {
            wasEnabled = On(kEnabled);
            Note("the mod was turned %s", wasEnabled ? "on" : "off");
        }
    }
    if (gAgain) Again();
    LookAtFile();
    if (gMustSave && gNow >= gNextSave) {
        gNextSave = gNow + 1;
        SaveSurely(1);
    }
    const double start = Seconds();
    const Why why = Look(false);
    WatchSaving();
    if (gNow >= gNextFollow || gCheck.kind) {
        gNextFollow = gNow + 0.25;
        Follow();
    }
    WatchSafari();
    StepCheck(why);

    const bool shown = why && !gStop.n && On(kEnabled);
    Why idle = gStop.n ? Why{gStop.s, gStopJa} : !On(kEnabled) ? Why{"off", "切ってあります"} : why ? why : Rest();
    if (!idle && gNow >= gNextStep) {
        gNextStep = gNow + kPause;
        idle = Step();
    } else if (!idle) idle = gWait;
    const char *const now = idle ? idle.en : "working", *const detail = shown ? gBehind.s : "";
    if (!Same(now, logged ? waitLogged.s : nullptr) || (!Same(detail, detailLogged.s) && gNow >= nextDetail)) {
        logged = true;
        waitLogged.Set("%s", now);
        detailLogged.Set("%s", detail);
        nextDetail = gNow + 1;
        Text<500> line;
        line.Set("NOW %s", now);
        if (*detail) line.Add(" (%s)", detail);
        if (why && gAction[0] && gInTown) line.Add(" [%s]", gAction);
        Note("%s", line.s);
    }
    gWait = idle;
    if (gDone.delivered + gDone.taken && (why || gNow >= gDone.at + 2 * kPause + 0.5)) Report();
    const double ms = (Seconds() - start) * 1000;
    gCost.sum += ms;
    gCost.most = std::max(gCost.most, ms);
    ++gCost.count;
    if (gNow < gCost.next) return;
    if (gCost.next > 0) Summary("so far");
    gCost.next = gNow + 300;
}

bool Start() {
    const auto off = [](const char* en, const char* ja) {
        gOffReason.Set("%s", en);
        gOffJa = ja;
        Say("OFF %s does nothing in this game start: %s", MOD_VERSION, en);
        return false;
    };
    {   // the base may not have been able to read the file, when another program holds it. Then nothing is done here, and the file stays as it is
        IniFile f(GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 500);
        if (f.Load()) IniFile::Take(gMem);
        else if (!f.Gone()) return off("its settings file can not be read", "設定ファイルを読めない");
    }
    gOnDisk = gMem;
    gOnDiskKnown = true;
    Say("loaded %s: enabled=%s, deliver=%s, register=%s, order=%s, message=%s, log=%s; proven [%s], refused [%s], trying [%s], pending [%s], "
        "saved [%s], closed well=%s, crashed [%s], save copied=%s, cancelled [%s]", MOD_VERSION, YesNo(On(kEnabled)), YesNo(On(kDeliver)),
        YesNo(On(kRegister)), gOrder, YesNo(On(kChatMessage)), YesNo(LogOn()), gProven, gRefused, gTrying, gPending, gSavedState,
        YesNo(gMem.closedWell), gCrashed, YesNo(gMem.saveCopied), gCancelledText);
    Text<200> now;
    Text<240> why;
    if (const char* const bad = CodeProblem(false, now)) {
        Say("CHECK %s", now.s);
        why.Set("the game's code is not as expected (%s)", bad);
        return off(why.s, "ゲームの中身が見込みと違う（ほかの MOD が変えたのかもしれません）");
    }
    for (const Window& w : kWindows) {
        u64 getter;
        if (Read(Exe() + w.table + 0x20, getter) && getter == Exe() + w.getter) continue;
        Say("CHECK the class of a window at +0x%llX", static_cast<unsigned long long>(w.table));
        return off("the game's code is not as expected (the class of a window)", "ゲームの中身が見込みと違う（ほかの MOD が変えたのかもしれません）");
    }
    Note("CHECK all %d places in the game's code are as expected", static_cast<int>(std::size(kProofs)));
    FILETIME made = {}, a, b, c;
    GetProcessTimes(GetCurrentProcess(), &made, &a, &b, &c);
    // counted as in the C# version: from the year 1, so that a test that waits there goes on here
    gSession = static_cast<i64>(static_cast<u64>(made.dwHighDateTime) << 32 | made.dwLowDateTime) + 504911232000000000;
    gReady = true;
    ReadMemory();
    return true;
}

// The C# version came while the game runs. A first test that is still being looked at is not a crash.
void Stopped() {
    if (gCheck.kind && gCheck.first) {
        gCheck.kind = nullptr;
        gTrying[0] = 0;
    }
    // in the middle of a save: the game finishes that save first. The title screen, which reads the save file, sets the same flag
    if (gSaving && gRealSave && gAtSaveStart.n) {
        Put(gSavedState, "%s", gAtSaveStart.s);
        Note("SAVED at the end, the state of the first test is kept");
    }
    if (TrialIsHere()) gMem.closedWell = true;
    if (gMustSave || !IsOnDisk()) SaveSurely(10);
    Summary("the mod is stopped");
    gWait = {};
    gReady = false;
}

// ---------- the menu ----------
void State(char* to, int size, bool ja) {                // what the page itself says already ("Working.", "Switched off.") is left out
    Text<500> t;
    if (gOffReason.n) t.Set("%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", ja ? gOffJa : gOffReason.s);
    else if (!On(kEnabled)) t.Clear();
    else if (gStop.n) t.Set("%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Stopped until the game is restarted: ", ja ? gStopJa : gStop.s);
    else if (gWait) t.Set(ja ? "いま：%s。" : "Now: %s.", ja ? gWait.ja : gWait.en);
    std::snprintf(to, static_cast<std::size_t>(size), "%s", t.s);
}

void DrawTop(const Ui& ui) {
    const bool ja = ui.ja;
    Text<300> t;
    if ((gRefused[0] || (gTrial.kind && !TrialIsHere())) && ui.button("again", ja ? "もう一度試す" : "Try again", true)) gAgain = true;
    if (gDesks) {
        t.Set(ja ? "%s。" : "%s.", ja ? gDesks.ja : gDesks.en);
        ui.warn(t.s);
    }
    if (gLost > 0) {
        t.Set(ja ? "アイテムボックスがいっぱいで、報酬 %d 個が入りませんでした（窓口でも同じです）。ポイントは入ります。" :
                   "Item box full: %d reward items were lost, as at the desk. The points count.", gLost);
        ui.warn(t.s);
    }
    if (gLast.n) {
        t.Set("%s%s", ja ? "前回：" : "Last: ", gLast.s);
        ui.note(t.s);
    }
    ui.gap();
}

void DrawOrder(const Ui& ui) {           // two round ones, as the menu shows a choice; in the ini file it is a word, as in the C# version
    const bool ja = ui.ja, usable = On(kRegister), easiest = Easiest();
    const char *const most = ja ? "ポイントが多いもの" : "Most points", *const easy = ja ? "楽なもの" : "Easiest";
    ui.text(usable ? 0 : kUiGrey, ja ? "選ぶ順" : "Which first");
    ui.help(ja ? "楽なもの：採取や小型モンスターなど、少ないクエストで終わるものです。" : "Easiest: few quests needed, such as gathering and small monsters.");
    ui.indent();
    const bool a = ui.pick("reward", most, !easiest, "", usable);
    ui.sameLineIfFits(ui.boxWidth(easy, ""));
    const bool b = ui.pick("easy", easy, easiest, "", usable);
    ui.end();
    if (!a && !b) return;
    strcpy_s(gOrder, b ? "easy" : "reward");
    SettingChanged();
}

void DrawBottom(const Ui& ui) {
    const bool ja = ui.ja;
    ui.note(ja ? "窓口に残すもの：1 回だけのバウンティ、期間限定のバウンティ、納品。" :
                 "Left to you at the desk: one-time bounties, limited bounties, deliveries.");
    if (gMustSave && gSaveFails > 5)
        ui.warn(ja ? "いま設定ファイルに書けません。1 秒ごとに書き直しています。" :
                     "The settings file can not be written right now. It is tried again every second.");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Hands in finished bounties and takes new ones by itself, without a visit to the Resource Center.",
    .aboutJa = "資源管理所に行かなくても、終わったバウンティを渡し、新しいバウンティを受けます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stopped, .offTick = Tick, .changedWhileOff = true};
