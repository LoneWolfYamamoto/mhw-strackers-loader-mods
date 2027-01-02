// Stress Free (StressFree), the version for Stracker's Loader.
//
// Gives the own hunter comfort skills without any equipment: Earplugs, Windproof, Tremor Resistance and Flinch Free, and more behind boxes that
// are off at first.
//
// How: every hunter has a list of his skills in memory. The game works it out from the equipment (exe+0x12F82B0) and asks it whenever a skill
// matters. That function is hooked. When the game has worked out the list of the own hunter, the entries that are switched on are raised to the
// highest level of the game's own skill table, and once per frame the list is looked at again. An entry is never lowered, and what the equipment
// gives is remembered: switching a box off gives that back at once. (One exception: with the Insect Glaive the game copies the level of Flinch
// Free to Earplugs, Windproof and Tremor Resistance while all three extracts are active; that copy stays until an extract runs out.)
//
// Status and equipment screens: for these the game puts the equipment of the screen into the same list and then the real one back. The mod
// waits until that is over, so these screens show the equipment's own skills.
//
// With other hunters: every PC works out the lists of all hunters itself, from their equipment, and what happens to its own hunter. Only the
// list of the own hunter is changed. The list is not part of the save data and is not sent to other players. The game's own play statistics for
// its maker do name the skills in it, at quests and when a loadout is put on; the raised skills are among them.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "StressFree"
#define TITLE_EN "Stress Free"
#define TITLE_JA "ストレスフリー"

#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i32 = std::int32_t;

// ---------- the settings ----------
void ShowState(char* to, int size, bool ja);

#define BOX(name, first, english, japanese, help, helpJapanese) \
    {.section = "NotAffectedBy", .key = name, .value = first, .en = english, .ja = japanese, .helpEn = help, .helpJa = helpJapanese}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = ShowState},

    {.section = "NotAffectedBy", .kind = Kind::Heading, .flags = kOpen, .en = "Not affected by", .ja = "受けないもの"},
    BOX("Roars", 1, "Roars", "咆哮", "Earplugs", "耳栓"),
    BOX("Wind", 1, "Wind pressure", "風圧", "Windproof", "風圧耐性"),
    BOX("Tremors", 1, "Tremors", "振動", "Tremor Resistance", "耐震"),
    BOX("Flinching", 1, "Flinching", "ひるみ",
        "Flinch Free: small hits and other hunters' attacks. With an Insect Glaive, switching it off can take until an extract runs out.",
        "ひるみ軽減：小さい攻撃と、ほかのハンターの攻撃。操虫棍では、切っても、エキスが切れるまで続くことがあります。"),
    BOX("Stun", 0, "Stun", "気絶", "Stun Resistance", "気絶耐性"),
    BOX("ParalysisAndSleep", 0, "Paralysis and sleep", "麻痺と睡眠", "Paralysis Resistance, Sleep Resistance", "麻痺耐性、睡眠耐性"),
    BOX("WaterSnowMud", 0, "Water, deep snow and mud", "水場・深い雪・泥", "Aquatic/Polar Mobility, Muck Resistance", "水場・深雪適応、泥耐性"),
    BOX("EffluviaHeatCold", 0, "Effluvia, heat and cold", "瘴気・暑さ・寒さ", "Effluvial Expert, Effluvia Resistance, Heat Guard, Coldproof",
        "瘴気環境適応、瘴気耐性、熱ダメージ無効、寒さ耐性"),
    BOX("Blights", 0, "Blights, bleeding, defense down", "属性やられ・爆破やられ・裂傷・防御力DOWN",
        "Blight, Blast and Bleeding Resistance, Iron Skin", "属性やられ耐性、爆破やられ耐性、裂傷耐性、防御力DOWN耐性"),
    BOX("CarvingAndGathering", 0, "Hits while carving and gathering", "剥ぎ取り・採集中ののけぞり", "Carving Pro, Master Gatherer",
        "剥ぎ取り鉄人、採集の達人"),
};
enum {
    kEnabled, kStateLine, kHeading,
    kRoars, kWind, kTremors, kFlinching, kStun, kParalysis, kTerrain, kClimate, kBlights, kGathering, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

// ---------- the skills of each box; the numbers are the game's own ----------
struct Skill { int id; const char* name; int box; };
constexpr Skill kSkills[] = {
    {11, "Earplugs", kRoars}, {12, "Windproof", kWind}, {13, "Tremor Resistance", kTremors}, {104, "Flinch Free", kFlinching},
    {4, "Stun Resistance", kStun}, {2, "Paralysis Resistance", kParalysis}, {3, "Sleep Resistance", kParalysis},
    {109, "Aquatic/Polar Mobility", kTerrain}, {5, "Muck Resistance", kTerrain},
    {16, "Effluvial Expert", kClimate}, {116, "Effluvia Resistance", kClimate}, {17, "Heat Guard", kClimate}, {207, "Coldproof", kClimate},
    {29, "Blight Resistance", kBlights}, {6, "Blast Resistance", kBlights}, {7, "Bleeding Resistance", kBlights}, {8, "Iron Skin", kBlights},
    {96, "Carving Pro", kGathering}, {94, "Master Gatherer", kGathering},
};
constexpr int kSlots = static_cast<int>(std::size(kSkills));

// ---------- the game's code: the same places as the SharpPluginLoader version checks ----------
struct CodePlace { const char* name; u64 rva; const char* bytes; };
constexpr CodePlace kProofs[] = {
    {"the types of the list", 0x12F7CEE, "48 8D 05 FB 34 F5 01 BA E2 00 00 00 48 89 03 4C 8D 0D C4 34 F5 01 48 8D 43 78"},
    {"the owner of the list", 0x2037EF4, "48 8B 87 D8 26 01 00 48 89 78 60"},
    {"the skill table", 0x12F8680, "48 8B 0D C1 99 D1 03 8B D6 E8 72 A0 16 FF 4C 8B C0 39 78 0C 74 1F"},
    {"the choice of a row", 0x12F8729,
     "41 0F BE 40 0A 3B D0 7C 13 42 3B 44 8C 20 7E 0C 42 89 44 8C 20 41 89 B2 84 00 00 00 FF C6 81 FE F5 01 00 00"},
    {"the equipment tables", 0x1B7C7B9, "80 79 50 00 74 09 80 79 51 00 74 03 B0 01 C3"},
    {"the use of a row", 0x19221AB, "48 8B 89 D8 26 01 00 E8 39 5F 9D FF 85 C0 74 1E 48 8B 0D 86 FE 6E 03"},
    {"the start of a status screen", 0x203F790, "48 8B 86 20 7D 00 00 C6 80 BA 09 00 00 01"},
    {"the end of a status screen", 0x2040278, "C6 80 BA 09 00 00 00"},
    {"the own hunter", 0x1B4203B, "48 39 81 40 AE 00 00"},
};
// The function that works out a list of skills: (the list, the equipment). The first 11 bytes may hold the jump of another mod
constexpr u64 kListFunction = 0x12F82B0;
constexpr int kListCut = 11;
constexpr CodePlace kListRest{"the function of the skill list", kListFunction + kListCut,
                              "4C 8B E2 48 8B D9 48 8B 0D 38 9C D1 03 33 D2 E8 C1 44 88 00 84 C0 0F 84 75 06 00 00"};

// ---------- the game's data ----------
constexpr u64 kPlayerList = 0x126D8, kPlayerNumbers = 0x7D20, kPlayerDamage = 0x7658, kUnitFlags = 0x60;
constexpr u64 kInStatus = 0x9BA;                     // in the numbers of the hunter
constexpr u64 kDamageCode = 0x6C;                    // in his damage part
constexpr u64 kEquipmentTables = 0x5011F00;          // while they are not loaded, the game's function does not touch the list (exe+0x1B7C790)
constexpr u64 kSkillTable = 0x5012048;
// the list: one object per hunter
constexpr u64 kListType = 0x324B1F0, kEntryType = 0x324B1C8, kListOwner = 0x60, kFirstEntry = 0x78;
constexpr int kSkillCount = 0xE2;
struct ListEntry {                                   // the points from the equipment, and the row of the table that is in force (0 = none)
    u64 type;
    std::int8_t level, a[3];
    i32 row;
    u64 mantle;                                      // both once more for a skill mantle
};
static_assert(sizeof(ListEntry) == 0x18 && offsetof(ListEntry, level) == 0x08 && offsetof(ListEntry, row) == 0x0C);
// the table: the game looks at no more than 501 rows when it works out a list
constexpr int kUsedRows = 501;
constexpr u64 kRowCount = 0xB8, kRows = 0xC8;
struct TableRow {
    u8 a[8];
    u16 skill;
    u8 level, b;
    i32 needs[6];                                    // other skills without which the row does not count (a set bonus)
    std::int16_t values[4];
};
static_assert(sizeof(TableRow) == 0x2C && offsetof(TableRow, skill) == 0x08 && offsetof(TableRow, needs) == 0x0C &&
              offsetof(TableRow, values) == 0x24);

struct Entry {
    int level = 0, row = 0;
    bool operator==(const Entry&) const = default;
};

// ---------- small helpers ----------
template <class T> T Get(u64 address) {              // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

template <class T> bool WriteChecked(u64 address, T value) {     // and it stayed
    T now;
    return Write(address, value) && Read(address, now) && now == value;
}

bool Same(const char* a, const char* b) { return a == b || (a && b && !std::strcmp(a, b)); }

template <int N> struct Text {
    char s[N] = {};
    int length = 0;
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(s + length, static_cast<std::size_t>(N - length), format, args);
        va_end(args);
        length = std::min(length + std::max(n, 0), N - 1);
    }
};

// The list of skills and all that is known about it. Held while the game writes the own list, so that a frame on another thread never sees a list
// that is only half worked out. The game's function takes no locks itself and is done in a few microseconds. The same thread may take it again.
SRWLOCK gLock = SRWLOCK_INIT;
std::atomic<DWORD> gLockedBy{0};
struct Lock {
    const DWORD me = GetCurrentThreadId();
    const bool again = gLockedBy.load(std::memory_order_relaxed) == me;
    Lock() {
        if (again) return;
        AcquireSRWLockExclusive(&gLock);
        gLockedBy.store(me, std::memory_order_relaxed);
    }
    ~Lock() {
        if (again) return;
        gLockedBy.store(0, std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&gLock);
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

// ---------- the log: lines wait here, because the hook must not write to a file; the next frame writes them ----------
constexpr int kWaitingLines = 48, kLineSize = 3000;
char gLines[kWaitingLines][kLineSize];
int gFirstLine, gLineCount, gLinesLost;

bool LogOn() { return gDetail.load(std::memory_order_relaxed); }

__attribute__((format(printf, 1, 2))) void Say(const char* format, ...) {
    if (!LogOn()) return;
    Lock lock;
    if (gLineCount == kWaitingLines) {
        ++gLinesLost;
        return;
    }
    va_list args;
    va_start(args, format);
    std::vsnprintf(gLines[(gFirstLine + gLineCount++) % kWaitingLines], kLineSize, format, args);
    va_end(args);
}

void WriteLines() {
    static char line[kLineSize];
    while (true) {
        {
            Lock lock;
            if (!gLineCount) break;
            std::memcpy(line, gLines[gFirstLine], kLineSize);
            gFirstLine = (gFirstLine + 1) % kWaitingLines;
            --gLineCount;
        }
        constexpr int kPart = 980;                   // the log takes a little more than this in one line
        const char* at = line;
        for (int left = static_cast<int>(std::strlen(line)); left > 0; at += kPart, left -= kPart)
            Detail("%s%.*s", at == line ? "" : "  ... ", kPart, at);
    }
}

// ---------- the game's skill table: for every skill the row with the highest level that needs nothing else ----------
struct SkillTable {
    u64 at = 0, rows = 0;                            // at 0 = not read
    int count = 0;
    TableRow row[kUsedRows];
    Entry top[kSkillCount];                          // row 0 = the skill has none
    bool Bound(int i) const { return std::any_of(row[i].needs, row[i].needs + 6, [](i32 n) { return n != 0; }); }
    bool Knows(int skill, int i) const { return i > 0 && i < kUsedRows && row[i].skill == skill; }
} gTable;

// null = it was read; otherwise the reason, and gTable.at is 0
const char* ReadTable() {
    static char why[120];
    static u64 where[kUsedRows];
    SkillTable& t = gTable;
    const u64 at = Get<u64>(Exe() + kSkillTable);
    t.at = 0;
    if (!at || !Read(at + kRowCount, t.count) || !Read(at + kRows, t.rows)) return "the skill table is not there";
    std::snprintf(why, sizeof why, "the skill table has %d rows", t.count);
    if (t.count < kUsedRows || t.count > 0x4000) return why;
    if (!Read(t.rows, where)) return "the rows of the skill table cannot be read";
    std::fill(std::begin(t.top), std::end(t.top), Entry{});
    for (int i = 0; i < kUsedRows; ++i) {
        TableRow& r = t.row[i];
        if (!Read(where[i], r)) return "the rows of the skill table cannot be read";
        if (r.skill >= kSkillCount || r.level > 100) {
            std::snprintf(why, sizeof why, "row %d of the skill table is not as expected (skill %d, level %d)", i, r.skill, r.level);
            return why;
        }
        if (i > 0 && !t.Bound(i) && r.level > t.top[r.skill].level) t.top[r.skill] = {r.level, i};      // the game takes the first of equal rows too
    }
    t.at = at;
    return nullptr;
}

// What the entry should be: the highest level of the table, never less than the equipment gives. A row that is already as high stays (a set bonus
// or a song may have put it there), and an entry with a row that does not belong to the skill is left alone.
Entry Raise(Entry own, int skill) {
    const Entry top = gTable.top[skill];
    if (!top.row || (own.row && !gTable.Knows(skill, own.row))) return own;
    const bool enough = own.row && gTable.row[own.row].level >= top.level;
    return {std::max(own.level, top.level), enough ? own.row : top.row};
}

// ---------- what is known, under the lock ----------
struct Slot {
    Entry own, put;                                  // what the equipment gives; what the mod wrote (only with hasPut)
    bool hasPut;
};
Slot gSlots[kSlots];                                 // as in kSkills
ListEntry gEntries[kSkillCount];                     // the last copy of the list
bool gBoxes[kSettingCount];                          // the switches, for the hook
u64 gHunter;
std::atomic<u64> gList{0};                           // of the slots. They stay when the hunter is gone for a while
bool gPresent;                                       // the own hunter is there now
bool gFresh = true;                                  // the game has written the whole list since the slots were filled
const char *gListProblem, *gTableProblem;
const char* gStopWhy;                                // why nothing is raised any more until the game is restarted
const char* gOffReason;                              // why the mod could not start
double gNextTable;
int gTableTries, gFailed;
DWORD gGameThread;
std::atomic<bool> gReady{false};

// for the summary of the quest
struct Counts { int rebuilt, forScreens, otherThread, written, setBack, updates, updatesNot, waited, lines, notWritten; } gCounts;
char gLastChange[kLineSize];
std::int8_t gOthers[kSkillCount];                    // the points of every skill when the game last wrote the list
bool gOthersKnown;
std::atomic<bool> gInQuest{false};                   // also on an expedition and in the Guiding Lands. Only the log uses it
std::atomic<int> gQuestId{-1}, gStage{-1};

bool Works() { return gReady.load(std::memory_order_relaxed) && gBoxes[kEnabled] && !gStopWhy; }      // something may be raised

void StopRaising(const char* why) {
    if (gStopWhy) return;
    gStopWhy = why;
    Say("STOPPED: %s. Nothing is raised any more until the game is restarted", why);
}

u64 FindHunter() {
    const u64 player = MainPlayer();
    return player && Get<u32>(player + kUnitFlags) & 1 ? player : 0;
}

// The game is working out the numbers of a status or equipment screen. For that it puts the equipment of the screen into this very list and the
// real equipment back afterwards. Nothing may be written meanwhile. Not readable = the same.
bool InStatusScreen(u64 hunter) {
    u64 numbers;
    u8 busy;
    return !Read(hunter + kPlayerNumbers, numbers) || !Read(numbers + kInStatus, busy) || busy;
}

bool TablesLoaded() {
    const u64 tables = Get<u64>(Exe() + kEquipmentTables);
    return tables && Get<u8>(tables + 0x50) && Get<u8>(tables + 0x51);
}

// Copies all entries of the list. Returns why it is not to be touched, or null.
const char* ReadList() {
    static char why[80];
    const u64 list = gList.load(std::memory_order_relaxed);
    u64 type, owner;
    if (!Read(list, type) || type != Exe() + kListType) return "the list of skills is not the expected object";
    if (!Read(list + kListOwner, owner) || owner != gHunter) return "the list of skills belongs to someone else";
    if (!Read(list + kFirstEntry, gEntries)) return "the list of skills cannot be read";
    for (int i = 0; i < kSkillCount; ++i)
        if (gEntries[i].type != Exe() + kEntryType) {
            std::snprintf(why, sizeof why, "entry %d of the list of skills is not as expected", i);
            return why;
        }
    return nullptr;
}

Entry EntryOf(int skill) { return {gEntries[skill].level, gEntries[skill].row}; }

bool Put(int skill, Entry e) {
    const u64 at = gList.load(std::memory_order_relaxed) + kFirstEntry + static_cast<u64>(skill) * sizeof(ListEntry);
    const bool level = WriteChecked(at + offsetof(ListEntry, level), static_cast<std::int8_t>(e.level));
    return WriteChecked(at + offsetof(ListEntry, row), e.row) && level;
}

// ---------- the lines about a change ----------
void SayTable() {
    Say("TABLE at 0x%llX: %d rows, the game uses %d", static_cast<unsigned long long>(gTable.at), gTable.count, kUsedRows);
    for (const Skill& s : kSkills) {
        Text<1500> rows;
        for (int i = 1; i < kUsedRows; ++i) {
            const TableRow& r = gTable.row[i];
            if (r.skill != s.id) continue;
            rows.Add("%slevel %d row %d (%d %d %d %d)%s", rows.length ? ", " : "", r.level, i, r.values[0], r.values[1], r.values[2], r.values[3],
                     gTable.Bound(i) ? " only with another skill" : "");
        }
        Say("TABLE %d %s: highest level %d = row %d; %s", s.id, s.name, gTable.top[s.id].level, gTable.top[s.id].row, rows.s);
    }
}

// Which skills the equipment gives now that it did not give before: the sign of another equipment.
void OtherChanges(Text<1200>& to) {
    int other = 0;
    if (!gOthersKnown) to.Add("; the equipment gives");
    for (int i = 0; i < kSkillCount; ++i) {
        const int before = gOthers[i], now = gOthers[i] = gEntries[i].level;
        if (!gOthersKnown) {
            if (now && ++other) to.Add(" %d:%d", i, now);
        } else if (now != before) {
            if (!other++) to.Add("; the equipment gives something else:");
            if (other <= 12) to.Add(" %d:%d->%d", i, before, now);
            if (other == 13) to.Add(" ...");
        }
    }
    if (!other) to.Add("%s", gOthersKnown ? "; same equipment" : " nothing");
    gOthersKnown = true;
}

void SayChange(const char* why, const char* equipment, const char* what) {
    const bool same = Same(what, gLastChange);
    std::snprintf(gLastChange, sizeof gLastChange, "%s", what);
    if (++gCounts.lines > 200) {
        ++gCounts.notWritten;
        return;
    }
    char quest[16] = "none";
    if (gInQuest.load(std::memory_order_relaxed)) std::snprintf(quest, sizeof quest, "%d", gQuestId.load(std::memory_order_relaxed));
    Say("LIST %s%s | stage %d, quest %s | %s", why, equipment, gStage.load(std::memory_order_relaxed), quest,
        same && gCounts.lines > 1 ? "the same entries as last time" : what);
}

// ---------- the list of the own hunter ----------
// Brings the list to what it should be. First it finds out for every skill what is the equipment's own: all of it when the game has just written
// the list (gFresh), otherwise everything that is not exactly what the mod wrote.
void Apply(const char* why, bool frame) {
    static char kept[80];                            // the reason as it was: ReadList writes the next one over its own
    const char* const bad = ReadList();
    if (!Same(bad, gListProblem)) Say("%s%s", bad ? "nothing is written: " : "the list of skills is as expected", bad ? bad : "");
    if (bad) std::snprintf(kept, sizeof kept, "%s", bad);
    gListProblem = bad ? kept : nullptr;
    if (bad) return;

    const bool works = Works() && gTable.at, log = LogOn();
    const char* fresh = !gFresh ? nullptr : why ? why : "the game had worked the list out for a screen";
    bool all = true, wrote = false;
    static Text<1200> equipment;
    static Text<kLineSize - 200> line;
    equipment = {};
    line = {};
    if (gFresh && log) OtherChanges(equipment);
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = gSlots[i];
        const int id = kSkills[i].id;
        const Entry now = EntryOf(id);
        if (gFresh || !s.hasPut || now != s.put) {
            if (!gFresh && s.hasPut) {
                ++gCounts.setBack;
                if (!fresh) fresh = "something else had changed the list";
            }
            s.own = now;
            s.hasPut = false;
        }
        const Entry want = works && gBoxes[kSkills[i].box] ? Raise(s.own, id) : s.own;
        if (now != want) {
            all = false;
            if (!Put(id, want)) {
                if (++gFailed >= 3) StopRaising("the list of skills cannot be written");
                continue;
            }
            wrote = true;
            if (log) line.Add("%s%s %d/row %d -> %d/row %d%s", line.length ? ", " : "", kSkills[i].name, now.level, now.row, want.level, want.row,
                              want == s.own ? " (the equipment's own)" : "");
        }
        s.hasPut = want != s.own;
        s.put = want;
    }
    if (frame && works) {
        ++gCounts.updates;
        gCounts.updatesNot += !all;
    }
    gFresh = false;
    if (!wrote) return;
    ++gCounts.written;
    if (log) SayChange(fresh ? fresh : why ? why : "a setting was changed", equipment.s, line.s);
}

// Writes the equipment's own values back where the mod's are still there. False when the list is gone. While a screen is worked out the game
// writes the whole list itself, so then there is nothing to give back.
bool GiveBack() {
    const u64 known = gList.load(std::memory_order_relaxed);
    u64 list;
    if (!known || !Read(gHunter + kPlayerList, list) || list != known || ReadList()) return false;
    const bool ours = !gFresh && !InStatusScreen(gHunter);
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = gSlots[i];
        if (ours && s.hasPut && EntryOf(kSkills[i].id) == s.put) Put(kSkills[i].id, s.own);
        s.hasPut = false;
    }
    return true;
}

int Raised() { return static_cast<int>(std::count_if(gSlots, gSlots + kSlots, [](const Slot& s) { return s.hasPut; })); }

void GiveAllBack(const char* why) {
    Lock lock;
    const int had = Raised();
    if (!had) return;
    if (GiveBack()) Say("%d skills given back: %s", had, why);
    else Say("the list is gone, nothing to give back: %s", why);
}

// ---------- the hook: any thread. The game's function is called exactly once, first ----------
using ListFn = u64 (*)(u64 list, u64 equipment);
ListFn gGameList;

// The game has just worked out the list of the own hunter: everything in it is the equipment's own.
void AfterGame(u64 list) {
    if (list != gList.load(std::memory_order_relaxed) || !TablesLoaded()) return;        // without them the game has not touched the list
    ++gCounts.rebuilt;
    gCounts.otherThread += GetCurrentThreadId() != gGameThread;
    gFresh = true;                                   // from here on nothing in the list is the mod's
    if (InStatusScreen(gHunter)) {
        ++gCounts.forScreens;                        // the next frame does it
        return;
    }
    if (Works() && FindHunter() == gHunter) Apply("the game worked the list out again", false);
}

u64 OnList(u64 list, u64 equipment) {
    if (!list || list != gList.load(std::memory_order_acquire)) return gGameList(list, equipment);
    Lock lock;                                       // also while and after Stop() gives the values back: they must not land in a new list
    const u64 result = gGameList(list, equipment);
    AfterGame(list);
    return result;
}

// ---------- every frame ----------
// The table is read when the hunter is there for the first time, and again when the game has another one.
void CheckTable(double now) {
    if (now < gNextTable) return;
    gNextTable = now + 1;
    const u64 at = Get<u64>(Exe() + kSkillTable);
    if (gTable.at && gTable.at == at && Get<u64>(at + kRows) == gTable.rows) return;
    if (!gTable.at && gTableTries >= 30) return;
    ++gTableTries;
    static char before[120];
    const bool had = gTableProblem;
    if (had) std::snprintf(before, sizeof before, "%s", gTableProblem);
    gTableProblem = ReadTable();
    if (!Same(gTableProblem, had ? before : nullptr)) Say("TABLE: %s", gTableProblem ? gTableProblem : "read");
    if (gTableProblem) {
        if (gTableTries == 30) StopRaising(gTableProblem);
        return;
    }
    gTableTries = 0;
    SayTable();
}

// True when a list could be looked at.
bool FollowList(double now) {
    const u64 hunter = FindHunter(), list = hunter ? Get<u64>(hunter + kPlayerList) : 0;
    Lock lock;
    if (gPresent != (list != 0)) {
        gPresent = list != 0;
        Say("the own hunter is %s", gPresent ? "there" : "gone");
    }
    if (!list) return false;
    const char* why = nullptr;
    if (list != gList.load(std::memory_order_relaxed) || hunter != gHunter) {
        if (gList.load(std::memory_order_relaxed)) Say("another list of skills; the old one %s", GiveBack() ? "was given back" : "is gone");
        for (Slot& s : gSlots) s.hasPut = false;
        gHunter = hunter;
        gList.store(list, std::memory_order_release);
        gFresh = true;
        gOthersKnown = false;
        why = "new list";
    }
    CheckTable(now);
    if (InStatusScreen(hunter)) {
        ++gCounts.waited;
        return false;
    }
    Apply(why, true);
    return true;
}

// What the hunter does when something hits him: the code in his damage part, and the action that follows. Only for the log.
struct Reaction { char name[110]; int count; };
constexpr int kMostReactions = 60;
Reaction gReactions[kMostReactions];                 // in the order of their names
int gReactionCount, gLastCode, gCodeFrames = -1;
char gCodeText[150];

void NameActionNow(u64 hunter, char (&to)[110]) {
    Action a;
    char name[97] = "";
    std::snprintf(to, sizeof to, "?");
    if (!CurrentAction(hunter, a)) return;
    ActionName(hunter, a.set, a.id, name, sizeof name);
    std::snprintf(to, sizeof to, "%d:%d %s", a.set, a.id, name);
}

void CountReaction(const char* name) {
    Reaction* const end = gReactions + gReactionCount;
    Reaction* const at = std::find_if(gReactions, end, [name](const Reaction& r) { return std::strcmp(r.name, name) >= 0; });
    if (at != end && !std::strcmp(at->name, name)) {
        ++at->count;
    } else if (gReactionCount < kMostReactions) {
        std::copy_backward(at, end, end + 1);
        std::snprintf(at->name, sizeof at->name, "%s", name);
        at->count = 1;
        ++gReactionCount;
    }
}

void FollowReactions(u64 hunter) {
    const u64 part = Get<u64>(hunter + kPlayerDamage);
    i32 code;
    char action[110];
    if (!part || !Read(part + kDamageCode, code)) return;
    if (gCodeFrames >= 0 && ++gCodeFrames >= 3) {
        NameActionNow(hunter, action);
        Say("REACTION %s -> %s", gCodeText, action);
        CountReaction(action);
        gCodeFrames = -1;
    }
    if (code && code != gLastCode && gCodeFrames < 0) {
        gCodeFrames = 0;
        NameActionNow(hunter, action);
        std::snprintf(gCodeText, sizeof gCodeText, "code 0x%X during %s", static_cast<u32>(code), action);
    }
    gLastCode = code;
}

// ---------- the quest: only for the log ----------
// The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage and treated as a quest without a number. The
// field starts when the loading is over. When a quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on
// an expedition.
constexpr double kAfterQuest = 10.0, kReportEvery = 300.0;
QuestWatch gQuestWatch;
bool gFirstLook = true, gInField, gWasEnabled = true, gLogWas;
double gFieldFrom, gNextLook, gNextSecond, gNextReport;

bool IsField(int stage) { return stage >= 101 && stage <= 109; }             // the open regions, 109 = the Guiding Lands

void Summary(const char* why) {
    if (!LogOn()) return;
    Lock lock;
    const Counts& c = gCounts;
    Text<kLineSize> t;
    t.Add("SUMMARY %s, quest %d | the list was worked out %d times (%d for screens, %d not on the update thread), written %d times, ", why,
          gQuestId.load(std::memory_order_relaxed), c.rebuilt, c.forScreens, c.otherThread, c.written);
    t.Add("changed by something else %d times | updates %d, in %d the list was not yet as wanted, %d waited for a screen | not logged %d", c.setBack,
          c.updates, c.updatesNot, c.waited, c.notWritten + gLinesLost);
    t.Add(" | equipment's own -> now: ");
    const char* between = "";
    for (int i = 0; i < kSlots; ++i) {
        const Slot& s = gSlots[i];
        if (!s.hasPut) continue;
        t.Add("%s%s %d/row %d -> %d/row %d", between, kSkills[i].name, s.own.level, s.own.row, s.put.level, s.put.row);
        between = ", ";
    }
    if (gStopWhy) t.Add(" | STOPPED: %s", gStopWhy);
    t.Add(" | reactions: %s", gReactionCount ? "" : "none");
    for (int i = 0; i < gReactionCount; ++i) t.Add("%s[%s]=%d", i ? ", " : "", gReactions[i].name, gReactions[i].count);
    Say("%s", t.s);
}

void Begin(int quest, bool field) {
    gQuestId = quest;
    gInField = field;
    gInQuest = true;
    if (field) Say("QUEST -1 start (in the field without a quest, stage %d)", gStage.load(std::memory_order_relaxed));
    else Say("QUEST %d start", quest);
    Lock lock;
    gCounts = {};
    gLinesLost = gReactionCount = 0;
    gNextReport = Seconds() + kReportEvery;
}

void End(const char* why) {
    if (!gInQuest.load(std::memory_order_relaxed)) return;
    gInQuest = gInField = false;
    gFieldFrom = Seconds() + kAfterQuest;
    Summary(why);
}

void StepQuest() {
    if (gFirstLook) {
        QuestState q;
        if (!GetQuest(q)) return;
        gFirstLook = false;
        if (q.state == addr::Quest::Running) Begin(q.id, false);
    }
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) {
        if (e == QuestEvent::Entered) {
            End("quest a new quest started");
            Begin(gQuestWatch.id, false);
        } else if (!gInField) {         // in the field these can only be about a quest that was posted there, and the field goes on
            if (e == QuestEvent::Left) End("quest leave");
            if (e == QuestEvent::Returned) End("quest return");
            if (e == QuestEvent::Abandoned) End("quest abandon");
            if (e == QuestEvent::Cancelled) End("quest cancel");
        }
    }
}

void StepField(double now, bool hunter) {
    const int stage = Stage(), before = gStage.load(std::memory_order_relaxed);
    if (stage != before) {
        char why[80];
        std::snprintf(why, sizeof why, "quest field left, stage %d -> %d", before, stage);
        if (gInField) End(why);
        gStage = stage;
        gFieldFrom = now;
    }
    if (!gInQuest.load(std::memory_order_relaxed) && hunter && IsField(stage) && now >= gFieldFrom && StageLoaded()) Begin(-1, true);
}

void Tick() {
    const double now = Seconds();
    gGameThread = GetCurrentThreadId();
    if (LogOn() != gLogWas) {                        // switched on during play: what was found and done so far
        gLogWas = LogOn();
        Lock lock;
        if (gLogWas && gTable.at) SayTable();
        if (gLogWas && gList.load(std::memory_order_relaxed)) {
            Text<kLineSize - 200> t;
            for (int i = 0; i < kSlots; ++i) {
                const Slot& s = gSlots[i];
                t.Add("%s%s %d/row %d", i ? ", " : "", kSkills[i].name, s.own.level, s.own.row);
                if (s.hasPut) t.Add(" -> %d/row %d", s.put.level, s.put.row);
            }
            Say("LIST as it is now: %s", t.s);
        }
    }
    StepQuest();
    if (now >= gNextLook) {
        gNextLook = now + 0.25;
        StepField(now, MainPlayer() != 0);
        const bool enabled = gSettings[kEnabled].On();
        if (enabled != gWasEnabled) {
            gWasEnabled = enabled;
            Say("the mod was turned %s", enabled ? "on" : "off");
            if (!enabled) GiveAllBack("the mod was turned off");
        }
    }
    if (now >= gNextSecond) {
        gNextSecond = now + 1;
        if (gNextReport == 0) gNextReport = now + kReportEvery;
        if (now >= gNextReport) {
            gNextReport = now + kReportEvery;
            if (gInQuest.load(std::memory_order_relaxed)) Summary("so far");
        }
    }
    if (FollowList(now) && LogOn()) FollowReactions(gHunter);
    WriteLines();
    bool over;                                       // it stopped itself, and the equipment's own values are back everywhere
    {
        Lock lock;
        over = gStopWhy && !Raised();
    }
    if (over) StopWorking(gStopWhy);                 // the menu then no longer says that it works; Tick goes on for the log (OffTick)
}

// After StopWorking. Nothing is raised any more, so every entry already is what Apply wants: it writes nothing into the list.
void OffTick() {
    if (!gOffReason) Tick();
}

// ---------- start and stop ----------
bool IsExpected(const CodePlace& place) {
    const auto digit = [](char c) { return c >= 'A' ? c - 'A' + 10 : c - '0'; };
    u64 at = Exe() + place.rva;
    for (const char* p = place.bytes;; p += 3, ++at) {
        u8 now;
        if (!Read(at, now) || now != digit(p[0]) * 16 + digit(p[1])) return false;
        if (!p[2]) return true;
    }
}

const char* StartWorking() {
    static char why[120];
    for (const CodePlace& place : kProofs)
        if (!IsExpected(place)) {
            std::snprintf(why, sizeof why, "the game's code is not as expected (%s)", place.name);
            return why;
        }
    if (!IsExpected(kListRest)) return "the function of the skill list is not as expected";
    // the way back into the game's function leads behind these bytes, whoever was there first: both then run
    constexpr HookSpot kSpot{0, {0x40, 0x53, 0x41, 0x54, 0x48, 0x81, 0xEC, 0xA8, 0x0B, 0x00, 0x00, 0x4C, 0x8B, 0xE2, 0x48, 0x8B}, kListCut};
    HookRequest hook{kSpot, reinterpret_cast<void*>(&OnList), reinterpret_cast<void**>(&gGameList), kListRest.name, HookState::Busy};
    hook.spot.address = Exe() + kListFunction;
    return InstallHooks(&hook, 1) ? nullptr : "the function of the skill list could not be hooked";
}

bool Start() {
    gOffReason = StartWorking();
    if (gOffReason) {
        StopWorking(gOffReason);
        return false;
    }
    gLogWas = LogOn();
    gReady.store(true, std::memory_order_release);
    return true;
}

// The SharpPluginLoader version is here.
void Stop() {
    gReady.store(false, std::memory_order_release);  // the hook raises nothing any more
    GiveAllBack("the SharpPluginLoader version is here");
    Summary("the end");
    WriteLines();
}

void Changed() {
    Lock lock;                                       // the hook reads them
    for (int i = 0; i < kSettingCount; ++i) gBoxes[i] = gSettings[i].On();
}

// The line in the menu. The page itself says it when the mod is switched off.
void ShowState(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    Lock lock;
    const char* const problem = gTableProblem ? gTableProblem : gListProblem;
    const int raised = Raised();
    if (gOffReason) std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", gOffReason);
    else if (!gSettings[kEnabled].On()) to[0] = 0;
    else if (gStopWhy) std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Stopped until the game is restarted: ", gStopWhy);
    else if (!gPresent) std::snprintf(to, n, "%s", ja ? "ハンターを待っています。" : "Waiting for your hunter.");
    else if (problem) std::snprintf(to, n, "%s%s", ja ? "いまは働いていません：" : "Not working now: ", problem);
    else if (ja) std::snprintf(to, n, "スキルを %d 個上げています。", raised);
    else std::snprintf(to, n, "%d skill%s raised.", raised, raised == 1 ? "" : "s");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "The skills you choose are at their highest level, without equipment. The status screen shows only your equipment.",
    .aboutJa = "装備なしで、選んだスキルが最大の段階で付きます。ステータス画面には、装備の分だけが出ます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .offTick = OffTick};
