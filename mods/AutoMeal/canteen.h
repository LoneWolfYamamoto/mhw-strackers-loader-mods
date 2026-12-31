// canteen.h - the canteen's own rules as plain calculations, and where the game keeps what they need.
//
// Which dishes are on the menu, which ingredients a set meal is made of, and what a list of ingredients gives, worked out from the tables
// inside the game and the state of the save. Everything here only reads, so the page in the menu can show a meal before it is ordered. mod.cpp
// compares these results with the game's own functions once per start before they are used, and again before every meal without a voucher
// (SelfCheck).
//
// The random parts (which skills of the day a meal gets) follow the game's own random numbers, which start from a number in the save that
// changes after every quest.
#pragma once
#include "words.h"

namespace {

// ---------- reading ----------
template <class T> bool In(u64 at, T& to) { return at >= 0x10000 && Read(at, to); }
inline u64 Raw(u64 at) {                 // the 8 bytes there, 0 when they cannot be read. (Ptr would refuse pointers to texts and lists)
    u64 v;
    return In(at, v) ? v : 0;
}

// ---------- where things are ----------
// Found by the bytes of the game's code around them; when one place looks different, the mod stays off.
struct Places {
    u64 setMeal, newMeal, setPalicoMeal, useItem, setCanteenOpen;       // functions
    u64 chooseSize, pickFoods, cook;
    u64 canteen, palicos, foodData, skillData, quest, online, foodText, skillText, menuText;        // places that hold a pointer
    u64 rows, boost, skillWeights, blockPicks, categoryPicks, oneOfEachPicks, freshPicks, festivalFoods;    // tables
};
Places gGame;
constexpr u64 kExeSize = 0x55D3000;
inline bool InExe(u64 at) { return at >= Exe() && at < Exe() + kExeSize; }

inline bool Matches(u64 at, const char* pattern) {       // "48 8B ?? 05": hexadecimal bytes, ?? = any
    u8 code[64];
    if (!In(at, code)) return false;
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
    for (int i = 0; *pattern; ++i, pattern += pattern[2] ? 3 : 2)
        if (*pattern != '?' && code[i] != digit(pattern[0]) * 16 + digit(pattern[1])) return false;
    return true;
}

// null = everything was found, else what was not
inline const char* FindPlaces(Places& to) {
    enum { kSetMeal, kNewMeal, kPalicoMeal, kUseItem, kSetOpen, kMenu, kChooseSize, kPickFoods, kCook, kFestival, kSkillText, kFoodText, kMenuText,
           kCount };
    static constexpr struct { u64 rva; const char *name, *bytes; } kCode[kCount] = {
        {0x1B45FA0, "set meal", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 55 41 56 41 57 48 83 EC 50 33 DB 48 8D 71 50 "
                                "8B FB 4C 8B DE 4D 8B F8 4C 8B F2"},
        {0xCD42D0, "new meal", "33 D2 48 8D 05 ?? ?? ?? ?? 48 89 01 48 8D 41 20 48 89 51 08 48 89 51 10 89 51 18"},
        {0x10C6F81, "Palico meal", "48 8B 0D ?? ?? ?? ?? 48 81 C2 D0 00 00 00 E8"},         // where the canteen gives the Palico its part
        {0x18991C0, "use item", "48 89 5C 24 08 57 48 83 EC 20 41 8B F9 F7 DA 45 33 C9 8B D9 E8"},
        {0xF99BD0, "canteen open", "88 91 E8 00 00 00 80 FA 01 75 12 0F 57 C0 88 91 F2 00 00 00"},
        {0x10CA600, "menu", "48 89 5C 24 10 48 89 6C 24 18 56 57 41 54 41 56 41 57 48 83 EC 20 48 8B F1 E8 ?? ?? ?? ?? 83 E8 01 74 22"},
        {0x10C9D80, "dish size", "48 89 4C 24 08 53 56 41 54 41 55 41 56 48 83 EC 30 49 8B 00 33 F6 4D 8B E0 4C 8B EA 48 8B D9 83 38 FF"},
        {0x10CA120, "ingredients", "40 53 55 56 41 54 41 55 48 83 EC 30 33 ED 48 8B D9 48 89 A9 70 45 00 00"},
        {0x61E190, "cooking", "40 53 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 58 48 8B F9 E8 ?? ?? ?? ?? C7 47 20 FF FF FF FF 4C 8D 67 20"},
        {0x18AC5E0, "festival", "48 8B 05 ?? ?? ?? ?? 48 05 80 51 05 00 74 56 48 8B 80 20 10 00 00 48 85 C0 74 4A 48 05 ?? ?? ?? 00 74 42 "
                                "8B 00 83 F8 0A 77 3B 84 C9"},
        {0xED17A0, "skill text", "8B D1 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 07 03 D2 E9"},
        {0x10CDC94, "ingredient text", "41 83 FE FF 74 ?? 48 8B 0D ?? ?? ?? ?? 43 8D 14 36 E8 ?? ?? ?? ?? 48 8B D0 48 8B CB E8"},
        {0x10C95BD, "menu text", "49 8B 06 48 8B 0D ?? ?? ?? ?? 8B 10 E8 ?? ?? ?? ?? 48 8B D0 48 8B CE E8"}};
    for (const auto& c : kCode) if (!Matches(Exe() + c.rva, c.bytes)) return Say("%s: the game's code is not as expected", c.name);

    // the address that an instruction refers to: counted from its end, or from the start of the exe
    const char* wrong = nullptr;
    const auto target = [&](const char* name, u64 at, const char* opcode, bool fromExe = false) -> u64 {
        const u64 number = at + (std::strlen(opcode) + 1) / 3;
        i32 d;
        if (wrong) return 0;
        if (!Matches(at, opcode) || !In(number, d)) { wrong = Say("%s: the game's code is not as expected", name); return 0; }
        const u64 to_ = (fromExe ? Exe() : number + 4) + static_cast<u64>(static_cast<i64>(d));
        if (!InExe(to_)) wrong = Say("%s: outside of the game", name);
        return to_;
    };
    const auto code = [](int i) { return Exe() + kCode[i].rva; };
    const u64 cook = code(kCook), pick = code(kPickFoods);
    to.setMeal = code(kSetMeal);
    to.newMeal = code(kNewMeal);
    to.useItem = code(kUseItem);
    to.setCanteenOpen = code(kSetOpen);
    to.chooseSize = code(kChooseSize);
    to.pickFoods = pick;
    to.cook = cook;
    to.palicos = target("Palicos", code(kPalicoMeal), "48 8B 0D");
    to.setPalicoMeal = target("Palico meal", code(kPalicoMeal) + 14, "E8");
    if (!wrong && !Matches(to.setPalicoMeal, "48 89 5C 24 10 57 48 83 EC 20 48 8B 05")) return "Palico meal: the game's code is not as expected";
    to.canteen = target("canteen", cook + 0xFC, "48 8B 0D");
    to.foodData = target("ingredient data", cook + 0x172, "48 8B 0D");
    to.boost = target("boost table", cook + 0x1B1, "48 8D 05");
    to.skillWeights = target("skill weights", cook + 0x284, "48 8D 0D");
    to.skillData = target("skill data", cook + 0x3C4, "48 8B 0D");
    const u64 level = target("canteen level", cook + 0x14, "E8"), level2 = target("canteen level", level + 0x13, "E8");
    to.quest = target("quest", level2 + 4, "48 8B 05");
    to.rows = target("dishes", code(kMenu) + 0x12E, "48 8D 3D");
    to.blockPicks = target("ingredient order 0", pick + 0x53, "4C 8B BC C2", true);
    to.categoryPicks = target("ingredient order 1", pick + 0x14E, "4C 8B B4 C2", true);
    to.oneOfEachPicks = target("ingredient order 2", pick + 0x241, "4C 8D 3D");
    to.freshPicks = target("ingredient order 5", pick + 0x321, "4C 8D 3D");
    to.festivalFoods = target("festival dishes", pick + 0x47E, "48 8B 94 C2", true);
    to.online = target("event data", code(kFestival), "48 8B 05");
    to.skillText = target("skill names", code(kSkillText) + 2, "48 8B 0D");
    to.foodText = target("ingredient names", code(kFoodText) + 6, "48 8B 0D");
    to.menuText = target("dish names", code(kMenuText) + 3, "48 8B 0D");
    return wrong;
}

// Only for a meal without a voucher, which is paid in zenny or in research points. The game has two functions for each, and those for the points
// are the same code with other numbers in it, so these numbers are looked at, too. When one looks different (another mod may have changed it),
// just this way to pay is off.
enum Currency { kZenny, kPoints };
struct PayPlaces {
    u64 price;                           // what a meal costs now, by the canteen's level; half of it while an event says so
    u64 add;                             // (the save, the amount). When there is too little it leaves 0 and says nothing
};
PayPlaces gPay[2];                       // [Currency], 0 = not found
constexpr u32 kBalance[2] = {0x94, 0x98};        // the place in the save

inline const char* FindPayPlaces(Currency c, PayPlaces& to) {     // null = both were found, else what was not
    constexpr const char* kPrice = "40 53 48 83 EC 20 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 85 C0 B9 01 00 00 00 0F 44 C1 "
                                   "48 8D 0D";
    constexpr const char* kAdd = "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 8B F2 48 83 C1 08 FF 15 ?? ?? ?? ?? 85 F6 79 18 8B C6 F7 D8 "
                                 "39 87";
    constexpr u64 kPriceAt[2] = {0xF15C80, 0xF15CE0}, kAddAt[2] = {0x1349990, 0x1349D10};
    constexpr u64 kTable[2] = {0x31CABC8, 0x31CABD8};        // 100, 200, 300 zenny and 50, 100, 150 points
    const u64 price = Exe() + kPriceAt[c], add = Exe() + kAddAt[c];
    i32 way, first, second;              // to the table; the place in the save, where it is compared and where it is set to 0
    to = {};
    if (!Matches(price, kPrice) || !In(price + 0x27, way) || price + 0x2B + static_cast<u64>(static_cast<i64>(way)) != Exe() + kTable[c])
        return "meal price: the game's code is not as expected";
    if (!Matches(add, kAdd) || !Matches(add + 0x2C, "7D 0C C7 87") || !In(add + 0x28, first) || !In(add + 0x30, second) ||
        first != static_cast<i32>(kBalance[c]) || second != first) return "paying: the game's code is not as expected";
    to = {price, add};
    return nullptr;
}

// ---------- meals ----------
// What a meal gives. The levels are the game's own: attack, defence and resistance 0-3 (none, S, M, L), health 0-5, stamina 0-2; a skill of -1 is
// an empty place. In this order they stand in the game's meal, from +8 on.
struct Meal {
    i32 health = 0, stamina = 0, attack = 0, defence = 0, resistance = 0, skill[3] = {0, 0, 0};
    bool operator==(const Meal&) const = default;
    bool Empty() const { return *this == Meal{0, 0, 0, 0, 0, {-1, -1, -1}}; }
};
static_assert(sizeof(Meal) == 0x20);
inline const char* TextOf(const Meal& m) {
    return Say("health=%d stamina=%d attack=%d defence=%d resistance=%d skills=%d,%d,%d", m.health, m.stamina, m.attack, m.defence, m.resistance,
               m.skill[0], m.skill[1], m.skill[2]);
}

struct Foods {                           // up to six ingredients; -1 = an empty place
    i32 of[6] = {-1, -1, -1, -1, -1, -1};
    int n = 0;                           // so many places count
    bool operator==(const Foods&) const = default;
};
inline const char* TextOf(const Foods& f) {
    Text<96> t;
    for (int i = 0; i < f.n; ++i) t.Add("%s%d", i ? "," : "", f.of[i]);
    return Say("%s", t.s);
}
inline Foods Filled(const Foods& f) {    // without the empty places
    Foods r;
    for (int i = 0; i < f.n; ++i) if (f.of[i] >= 0) r.of[r.n++] = f.of[i];
    return r;
}

// ---------- the tables of the game: they do not change while it runs ----------
enum DishKind { kBlock, kCategory, kOneOfEach, kMySet, kChoose, kFreshFoods, kFestivalDish };
constexpr int kFoods = 114;              // ingredient ids 0-113
constexpr int kMostRecords = 128, kMostRows = 63, kMostSizes = 15, kMostPicks = 600, kEndMark = 4;

struct Food { i32 type, category; };     // type 0 = attack, 1 = defence, 2 = resistance, 3 = none (drinks)
struct FoodSkill { i32 category, grade; };       // category -1 = one of the skills of the day
struct Pick { i32 a, b; bool fresh; };
struct Picks { Pick of[kMostPicks]; int n; };
struct Dish { i32 nameId, minLevel, kind, param, needed; };              // one size of a dish: the last one whose conditions are met is offered
struct DishRow {
    u64 address, list;                   // its place in the game's list, and the place of its sizes
    Dish sizes[kMostSizes];
    int n;
    int Kind() const { return sizes[0].kind; }
    int Param() const { return sizes[0].param; }
};

struct Tables {
    Food food[kMostRecords];
    FoodSkill skill[kMostRecords];
    int foodCount, skillCount, rowCount;
    DishRow rows[kMostRows];
    i32 boost[28];                       // [level * 7 + ingredients of one type]
    i32 skillWeights[28];                // [fresh ingredients * 4 + tier]
    Picks block[3], category[9], oneOfEach, fresh;
    i32 festival[11][6];                 // [1-10]
    int RowOf(const DishRow& row) const { return static_cast<int>(&row - rows); }
    int SkillOf(int category_, int grade) const {        // -1 = there is none
        for (int i = 0; i < skillCount; ++i) if (skill[i].category == category_ && skill[i].grade == grade) return i;
        return -1;
    }
};

// a resource with a list of records: the count at +0xB8, the record pointers at +0xC8. -1 when they cannot be read
template <int N> int ReadRecords(u64 place, int least, i32 (&to)[kMostRecords][N]) {
    const u64 resource = Raw(place);
    i32 n;
    if (!resource || !In(resource + 0xB8, n) || n < least || n > kMostRecords) return -1;
    const u64 list = Raw(resource + 0xC8);
    for (int i = 0; i < n; ++i) if (!list || !In(Raw(list + static_cast<unsigned>(i) * 8ull), to[i])) return -1;
    return n;
}

// The records up to the end mark, which stands in the block field: the first one, or the second one in the lists of the category dishes. Those
// run on into the lists behind them, as in the game.
inline bool ReadPicks(u64 at, bool blockFirst, Picks& to) {
    to.n = 0;
    for (int i = 0; at && i < kMostPicks; ++i) {
        i32 v[3];
        if (!In(at + static_cast<unsigned>(i) * 12ull, v)) return false;
        if (v[blockFirst ? 0 : 1] == kEndMark) return true;
        const u8 fresh = static_cast<u8>(v[2]);
        if (fresh <= 1) to.of[to.n++] = {v[0], v[1], fresh == 1};        // any other number fits no ingredient
    }
    return false;
}

inline const char* ReadRows(Tables& t) {
    for (t.rowCount = 0;; ++t.rowCount) {
        const int i = t.rowCount;
        const u64 at = gGame.rows + static_cast<unsigned>(i) * 16ull;
        u64 list;
        if (!In(at, list)) return "the dish list cannot be read";
        if (!list) return i ? nullptr : "the dish list is empty";
        if (i == kMostRows) return "the dish list has no end";
        DishRow& row = t.rows[i];
        row.address = at;
        row.list = list;
        for (row.n = 0;; ++row.n) {
            Dish d;
            if (!In(list + static_cast<unsigned>(row.n) * 20ull, d)) return Say("dish %d cannot be read", i);
            if (d.nameId == -1) break;
            if (row.n == kMostSizes) return Say("dish %d has no end", i);
            const int params = d.kind == kBlock ? 3 : d.kind == kCategory ? 9 : d.kind == kMySet ? 6 : d.kind == kFestivalDish ? 11 : 1;
            if (d.nameId < 0 || d.kind < 0 || d.kind > kFestivalDish || d.param < 0 || d.param >= params) return Say("dish %d is not as expected", i);
            row.sizes[row.n] = d;
        }
        if (!row.n) return Say("dish %d is empty", i);
    }
}

// null = all tables were read, else what is wrong
inline const char* ReadTables(Tables& t) {
    static i32 foods[kMostRecords][4], skills[kMostRecords][6];
    t.foodCount = ReadRecords(gGame.foodData, kFoods, foods);
    if (t.foodCount < 0) return "the ingredient list cannot be read";
    for (int i = 0; i < t.foodCount; ++i) {
        const Food f = t.food[i] = {foods[i][2], foods[i][3]};
        if (f.type < 0 || f.type > 3 || f.category < 0 || f.category > 8) return Say("ingredient %d is not as expected", i);
    }
    t.skillCount = ReadRecords(gGame.skillData, 0x33, skills);
    if (t.skillCount < 0) return "the food skill list cannot be read";
    for (int i = 0; i < t.skillCount; ++i) {
        const FoodSkill s = t.skill[i] = {skills[i][4], skills[i][5]};
        if (s.category < -1 || s.category > 8 || s.grade < 0 || s.grade > 9) return Say("food skill %d is not as expected", i);
    }

    if (!In(gGame.boost, t.boost) || !In(gGame.skillWeights, t.skillWeights)) return "the level tables cannot be read";
    for (i32 v : t.boost) if (v < 0 || v > 3) return "the boost table is not as expected";
    for (i32 v : t.skillWeights) if (v < 0 || v > 1000) return "the skill weight table is not as expected";
    if (const char* wrong = ReadRows(t)) return wrong;

    bool read = ReadPicks(gGame.oneOfEachPicks, true, t.oneOfEach) && ReadPicks(gGame.freshPicks, true, t.fresh);
    for (unsigned i = 0; i < 3; ++i) read = read && ReadPicks(Raw(gGame.blockPicks + i * 8), true, t.block[i]);
    for (unsigned i = 0; i < 9; ++i) read = read && ReadPicks(Raw(gGame.categoryPicks + i * 8), false, t.category[i]);
    if (!read) return "an ingredient order cannot be read";
    for (unsigned i = 1; i <= 10; ++i) {
        if (!In(Raw(gGame.festivalFoods + i * 8), t.festival[i])) return "a festival dish cannot be read";
        for (i32 id : t.festival[i]) if (id < -1 || id >= t.foodCount) return "a festival dish is not as expected";
    }
    return nullptr;
}

// ---------- the canteen at one moment ----------
constexpr int kGourmet = 2;              // the voucher state: 0 = none used, 1 = Voucher, 2 = Gourmet Voucher
struct Bits {
    u32 w[4] = {};
    bool Has(int id) const { return id >= 0 && id < 128 && (w[id >> 5] >> (id & 31) & 1) != 0; }
};

struct Canteen {
    int level = 1;                       // 1-3: meals have 2, 4 or 6 ingredients
    u32 daySeed = 0;
    int voucher = 0, stamina = 0;
    Bits used, fresh, unlocked, shared, party;       // party: see WithGourmet
    i32 daily[3] = {-1, -1, -1};         // the three skills of the day
    i32 mySets[36] = {};                 // [set + 6 * place], -1 = empty
    Name mySetNames[6];
    int festival = 0;                    // the festival dish served in this place, 0 = none
    bool open = false;                   // closed = from a meal until the next quest is over
    bool visited = false;                // an ingredient was looked at or ordered in this save: the counter was used at least once

    int Places() const { return 2 * level; }
    // unlocked in this save, or brought by the party right now
    bool CanUse(int id) const { return unlocked.Has(id) || shared.Has(id) || party.Has(id); }
    bool Available(int id) const { return (voucher == kGourmet || !used.Has(id)) && (unlocked.Has(id) || shared.Has(id)); }
    bool IsFresh(int id) const { return voucher == kGourmet || fresh.Has(id); }

    // The same canteen after paying with a Gourmet Voucher. Set meals are made of the player's own ingredients only, so they are the same with and
    // without a party; withParty = a chosen meal may have ingredients that the party brings right now.
    Canteen WithGourmet(bool withParty = true) const {
        Canteen c = *this;
        c.voucher = kGourmet;
        c.used = {};
        c.party = withParty ? shared : Bits{};
        c.shared = {};
        return c;
    }
    // The same canteen at the next meal without a voucher: the game clears what was used up when the hunter comes back.
    Canteen NextTime() const {
        Canteen c = *this;
        c.voucher = 0;
        c.used = {};
        return c;
    }
};

constexpr int kHubStage = 302, kSeliaHubStage = 306;

inline u64 CanteenObject() {             // the canteen's own object, 0 when it is not there
    const u64 c = Raw(gGame.canteen);
    return c && InExe(Raw(c)) ? c : 0;
}

inline int FestivalAt(int stage) {       // the festival dish served in the two gathering hubs, 0 = none
    if (stage != kHubStage && stage != kSeliaHubStage) return 0;
    const u64 online = Raw(gGame.online), data = online ? Raw(online + 0x561A0) : 0;
    u32 v;
    if (!data || !In(data + 0x416DD0, v) || v > 10) return 0;
    constexpr u8 kInHub[11] = {0, 1, 2, 3, 4, 5, 4, 5, 1, 2, 3};
    return stage == kSeliaHubStage ? static_cast<int>(v) : kInHub[v];
}

// save = the current save slot. null = read, else what cannot be read or is not as expected. Any thread.
inline const char* ReadCanteen(u64 save, int stage, Canteen& s) {
    if (!save) return "no save";
    const u64 c = CanteenObject(), quest = Raw(gGame.quest);
    if (!c) return "no canteen";
    u8 fixedGear;
    if (!quest || !In(quest + 0x4D3, fixedGear)) return "the quest data cannot be read";
    if (fixedGear == 1) return "a quest with fixed gear";        // its canteen level is not the save's

    struct { i32 open, voucher, other, stamina; } head;          // +0xE8
    struct { Bits used, fresh, shared; i32 daily[3]; } today;    // +0xF8
    char names[6][0x20];
    Bits looked;                         // ingredients that the player has seen
    if (!In(c + 0xE8, head) || !In(c + 0xF8, today) || !In(save + 0x102E60, s.unlocked) || !In(save + 0x102E70, looked) ||
        !In(save + 0x102E80, s.mySets) || !In(save + 0x102F10, names) || !In(save + 0x102710, s.level) || !In(save + 0x102760, s.daySeed))
        return "the canteen data cannot be read";
    if (s.level == 0) s.level = 1;
    if (s.level < 1 || s.level > 3) return "the canteen level is not as expected";
    s.open = (head.open & 0xFF) == 1;    // one byte
    s.visited = looked.w[0] || looked.w[1] || looked.w[2] || looked.w[3];
    s.voucher = head.voucher;
    s.stamina = head.stamina;
    if (s.voucher < 0 || s.voucher > 2 || s.stamina < 0 || s.stamina > 2) return "the voucher state is not as expected";
    s.used = today.used;
    s.fresh = today.fresh;
    s.shared = today.shared;
    s.party = {};
    std::copy(today.daily, today.daily + 3, s.daily);
    for (i32 id : s.mySets) if (id < -1 || id >= kFoods) return "a My Set is not as expected";
    for (int i = 0; i < 6; ++i) s.mySetNames[i] = PlainText(names[i], static_cast<int>(strnlen(names[i], sizeof names[i])));
    s.festival = FestivalAt(stage);
    return nullptr;
}

// One line of a text file of the game, empty when there is none.
inline Name GameLine(u64 place, i64 id) {
    const u64 resource = Raw(place);
    i32 count;
    if (!resource || id < 0 || !In(resource + 0xD8, count) || id >= count) return {};
    const u64 list = Raw(resource + 0xF8), text = list ? Raw(list + static_cast<u64>(id) * 8) : 0;
    char all[192];
    int n = 0;
    while (text && n < static_cast<int>(sizeof all)) {
        char part[32];
        const u64 at = text + static_cast<unsigned>(n);
        int got = sizeof part;
        if (n + got > static_cast<int>(sizeof all) || !In(at, part)) {       // close to the end of the readable memory
            got = 1;
            if (!In(at, part[0])) break;
        }
        const int letters = static_cast<int>(strnlen(part, static_cast<std::size_t>(got)));
        std::memcpy(all + n, part, static_cast<std::size_t>(letters));
        n += letters;
        if (letters < got) break;
    }
    return PlainText(all, n);
}

// ---------- the rules ----------
class GameRandom {                       // the game's random numbers
public:
    explicit GameRandom(u32 seed) {
        const u32 m = seed ^ 0x665926CA;
        a_ = 123456789u * m;
        b_ = 362436069u * m;
        c_ = 521288629u * m;
        d_ = 88675123u * m;
    }
    u32 Next() {
        const u32 t = a_ ^ (a_ << 15);
        a_ = b_;
        b_ = c_;
        c_ = d_;
        return d_ = (((d_ >> 17) ^ t) >> 4) ^ d_ ^ t;
    }
private:
    u32 a_, b_, c_, d_;
};

struct Range { int first, last; };
inline Range BlockRange(int block) {
    return block == 0 ? Range{0, 29} : block == 1 ? Range{30, 59} : block == 2 ? Range{60, 89} : block == 3 ? Range{90, 113} : Range{0, 113};
}

struct Counts { int of[9]; };
inline Counts PerCategory(const Tables& t, const Canteen& s) {
    Counts r = {};
    for (int id = 0; id < kFoods; ++id) if (s.Available(id)) ++r.of[t.food[id].category];
    return r;
}

// the size of a dish that is offered, -1 = the dish is not on the menu
inline int ChooseSize(const Canteen& s, const DishRow& row, const Counts& perCategory) {
    for (int i = row.n - 1; i >= 0; --i) {
        const Dish& d = row.sizes[i];
        if (d.minLevel > s.level) continue;
        int n = 0;
        switch (d.kind) {
        case kBlock: {
            const Range r = BlockRange(d.param);
            for (int id = r.first; id <= r.last; ++id) n += s.Available(id);
            break;
        }
        case kCategory: n = perCategory.of[d.param]; break;
        case kFreshFoods:
            for (int id = 0; id <= kFoods; ++id) n += s.IsFresh(id) && s.Available(id);
            break;
        case kFestivalDish:
            if (s.festival != 0 && s.festival == d.param) return i;
            continue;
        default: return i;
        }
        if (n >= d.needed) return i;
    }
    return -1;
}

inline Foods MySetFoods(const Canteen& s, int set) {
    Foods f;
    f.n = 6;
    for (int i = 0; i < 6; ++i) f.of[i] = s.mySets[set + 6 * i];
    return f;
}

// The ingredients the canteen puts into a dish. An order is a list of rules, each with a block of ids and a category (-1 = any), for fresh
// ingredients or for the others; the ingredients that a rule allows come in the order of their ids.
inline Foods PickFoods(const Tables& t, const Canteen& s, const Dish& d) {
    if (d.kind == kMySet) return MySetFoods(s, d.param);
    Foods foods;
    foods.n = 6;
    const int places = std::min(s.Places(), 6);
    if (d.kind == kFestivalDish) std::copy(t.festival[d.param], t.festival[d.param] + places, foods.of);
    const Picks* const picks = d.kind == kBlock ? &t.block[d.param] : d.kind == kCategory ? &t.category[d.param] :
                               d.kind == kOneOfEach ? &t.oneOfEach : d.kind == kFreshFoods ? &t.fresh : nullptr;
    int n = 0;
    u32 seen = 0;                        // bits of the categories, or in a category dish of the types, that have a fresh ingredient
    for (int i = 0; picks && i < picks->n; ++i) {
        const Pick& p = picks->of[i];
        const Range r = BlockRange(d.kind == kCategory ? p.b : p.a);
        for (int id = r.first; id <= r.last; ++id) {
            if (!s.Available(id) || s.IsFresh(id) != p.fresh) continue;
            const int category = t.food[id].category, group = d.kind == kCategory ? t.food[id].type : category;
            const bool known = (seen >> group & 1) != 0;
            bool fits;
            switch (d.kind) {
            case kBlock: fits = (p.b == -1 || category == p.b) && (p.fresh || p.b == -1 || known); break;
            case kCategory: fits = (p.a == -1 || category == p.a) && (p.fresh || p.b == -1 || known); break;
            case kOneOfEach: fits = p.b == -1 || (category == p.b && !known); break;
            default: fits = std::find(foods.of, foods.of + 6, id) == foods.of + 6 && (p.b == -1 ? known : category == p.b); break;
            }
            if (!fits) continue;
            if (p.fresh || d.kind == kOneOfEach) seen |= 1u << group;
            foods.of[n++] = id;
            if (n >= places) return foods;
        }
    }
    return foods;
}

struct Cooked {
    Meal meal;
    int tier, fresh, fixedSkills;        // fixedSkills = how many of the skills come from the ingredients; the others are skills of the day
};

// what a list of ingredients gives
inline Cooked Cook(const Tables& t, const Canteen& s, int kind, const Foods& foods, u32 seed) {
    int category[6] = {}, count[6] = {}, categories = 0, fresh = 0, types[4] = {};
    for (int i = 0; i < foods.n; ++i) {
        const int id = foods.of[i];
        if (id < 0 || id >= t.foodCount) continue;
        fresh += kind == kFestivalDish || s.IsFresh(id);
        ++types[t.food[id].type];
        int k = 0;
        while (k < categories && category[k] != t.food[id].category) ++k;
        if (k == categories) category[categories++] = t.food[id].category;
        ++count[k];
    }

    GameRandom random(seed);
    u32 r = random.Next();
    int tier = 3;
    if (s.voucher == 0) {
        const i32* const weights = t.skillWeights + fresh * 4;
        u32 sum = 0;
        for (int i = 0; i < 4; ++i) sum += static_cast<u32>(weights[i]);
        r = sum ? r % sum : 0;
        for (; tier > 0 && r >= static_cast<u32>(weights[tier]); --tier) r -= static_cast<u32>(weights[tier]);
    }
    const int lucky = static_cast<int>(random.Next() % 3);
    const auto active = [&](int place) { return tier == 0 ? false : tier == 1 ? place == lucky : tier == 2 ? place != lucky : true; };

    Cooked c = {{}, tier, fresh, 0};
    std::fill(c.meal.skill, c.meal.skill + 3, -1);
    int given = 0, place = 0;
    bool insurance = false;
    for (int i = 0; i < categories && place <= 2; ++i) {
        if (count[i] < 2) continue;
        const int skill = t.SkillOf(category[i], count[i] == 6 ? 3 : count[i] >= 4 ? 2 : 1);
        insurance |= skill == 0x32;
        if (active(place)) c.meal.skill[given++] = skill;
        ++place;
    }
    c.fixedSkills = given;

    int at = static_cast<int>(random.Next() % 3);
    const int step = random.Next() & 1 ? 1 : 2;
    for (int i = 0; i < 3 && place <= 2; ++i, at = (at + step) % 3) {
        const int skill = s.daily[at];
        if (insurance && skill == 0x2B) continue;        // the two insurance skills do not come together
        if (active(place)) c.meal.skill[given++] = skill;
        ++place;
    }

    const i32* const boost = t.boost + s.level * 7;
    c.meal.health = std::min(fresh, 5);
    c.meal.stamina = s.stamina;
    c.meal.attack = boost[types[0]];
    c.meal.defence = boost[types[1]];
    c.meal.resistance = boost[types[2]];
    return c;
}

// ---------- the menu ----------
constexpr int kMenuPlaces = 24;
struct MenuSeeds { u32 of[kMenuPlaces]; };
inline MenuSeeds SeedsOf(u32 daySeed) {
    MenuSeeds r;
    GameRandom random(daySeed);
    for (u32& v : r.of) v = random.Next();
    return r;
}

struct Served {                          // a dish that is on the menu, with its ingredients and what it gives
    int row = 0, size = 0, position = 0;
    u32 seed = 0;
    Foods foods;
    Cooked cooked = {};
};
struct Menu {                            // in the order of the canteen
    Served of[kMenuPlaces] = {};
    int n = 0;
    const Served* Row(int row) const {
        for (int i = 0; i < n; ++i) if (of[i].row == row) return &of[i];
        return nullptr;
    }
    const Served* Kind(const Tables& t, int kind) const {
        for (int i = 0; i < n; ++i) if (t.rows[of[i].row].Kind() == kind) return &of[i];
        return nullptr;
    }
};
inline void MakeMenu(const Tables& t, const Canteen& s, Menu& menu) {
    const MenuSeeds seeds = SeedsOf(s.daySeed);
    const Counts perCategory = PerCategory(t, s);
    int position = 0;
    bool beforeMySets = true;
    menu.n = 0;
    for (int i = 0; i < t.rowCount; ++i) {
        const DishRow& row = t.rows[i];
        if (beforeMySets && row.Kind() == kMySet) {
            beforeMySets = false;
            position = (position + 5) / 6 * 6;           // the My Sets start a page of their own
        }
        const int size = ChooseSize(s, row, perCategory);
        if (size < 0) continue;
        if (position >= kMenuPlaces) break;              // does not happen: the menu has room for all of them
        Served& d = menu.of[menu.n++];
        d = {i, size, position, seeds.of[position], PickFoods(t, s, row.sizes[size]), {}};
        d.cooked = Cook(t, s, row.sizes[size].kind, d.foods, d.seed);
        ++position;
    }
}

// ---------- what can be ordered ----------
enum class Problem { None, NotServed, PlacesEmpty, WrongNumber, Locked, NotAMeal, NotChecked, TooFew };

inline bool IsFood(const Tables& t, int id) { return id >= 0 && id < kFoods && id < t.foodCount; }
inline bool Before(const Foods& f, int i) { return std::find(f.of, f.of + i, f.of[i]) != f.of + i; }       // the same one stands before it

// The counter takes no order without a Gourmet Voucher when fewer ingredients than places are left.
inline bool EnoughFoods(const Canteen& s) {
    int n = 0;
    for (int id = 0; id < kFoods; ++id) n += s.Available(id);
    return n >= s.Places();
}

// Whether these ingredients can be ordered as a meal of one's own: as many as the canteen asks for, all different, all unlocked in this save (or
// brought by the party), and none of them used up. (With a Gourmet Voucher nothing is used up.)
inline Problem CanOrder(const Tables& t, const Canteen& s, const Foods& foods) {
    int n = 0;
    for (int i = 0; i < foods.n; ++i) {
        if (foods.of[i] == -1) continue;
        if (!IsFood(t, foods.of[i]) || Before(foods, i)) return Problem::NotAMeal;
        ++n;
    }
    if (n == 0) return Problem::PlacesEmpty;
    if (n != s.Places()) return n < s.Places() ? Problem::PlacesEmpty : Problem::WrongNumber;
    for (int i = 0; i < foods.n; ++i) if (foods.of[i] != -1 && !s.CanUse(foods.of[i])) return Problem::Locked;
    for (int i = 0; i < foods.n; ++i) if (s.voucher != kGourmet && s.used.Has(foods.of[i])) return Problem::TooFew;
    return Problem::None;
}

// Whether a remembered meal is one these ingredients can really give in this save (a changed file cannot bring anything else).
inline Problem CanRepeat(const Tables& t, const Canteen& s, const Foods& foods, bool festivalNow, const Meal& meal) {
    int types[4] = {}, categories[9] = {};
    for (int i = 0; i < foods.n; ++i) {
        if (!IsFood(t, foods.of[i]) || Before(foods, i)) return Problem::NotAMeal;
        ++types[t.food[foods.of[i]].type];
        ++categories[t.food[foods.of[i]].category];
    }
    if (foods.n < 1 || meal.health < 0 || meal.health > std::min(foods.n, 5) || meal.stamina < 0 || meal.stamina > 2) return Problem::NotAMeal;

    bool fits = false;
    for (int level = 1; level <= s.level && !fits; ++level) {
        const i32* const boost = t.boost + level * 7;
        fits = meal.attack == boost[types[0]] && meal.defence == boost[types[1]] && meal.resistance == boost[types[2]];
    }
    if (!fits) return Problem::NotAMeal;

    for (int i = 0; i < 3; ++i) {
        const int k = meal.skill[i];
        if (k == -1) continue;
        if (k < 0 || k >= t.skillCount || (i > 0 && meal.skill[i - 1] == -1)) return Problem::NotAMeal;
        if (std::find(meal.skill, meal.skill + i, k) != meal.skill + i) return Problem::NotAMeal;
        const FoodSkill& skill = t.skill[k];
        if (skill.category == -1) continue;              // a skill of the day
        const int c = categories[skill.category];
        if (c < 2 || skill.grade != (c == 6 ? 3 : c >= 4 ? 2 : 1)) return Problem::NotAMeal;
    }

    if (foods.n > s.Places()) return Problem::WrongNumber;
    for (int i = 0; i < foods.n && !festivalNow; ++i) if (!s.CanUse(foods.of[i])) return Problem::Locked;
    return Problem::None;
}

}  // namespace
