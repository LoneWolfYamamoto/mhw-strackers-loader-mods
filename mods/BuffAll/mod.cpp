// Seed Combo (BuffAll), the version for Stracker's Loader.
//
// Eat a Might Seed in the game's own way, and the ticked attack effects come with it (Demondrug, Demon Powder). With an Adamant Seed the ticked
// defence effects come (Armorskin, Hardshell Powder). Only the eaten seed is used up; "Use up the other items too" takes the others as well, from
// the pouch first and then from the item box. A key can be chosen too: it uses all ticked items and always uses them up. Powders also reach the
// other hunters and the Palicoes near by.
//
// How it works
//   For every item it calls the game's own function for the effect of an item, without the motion. In the same frame it looks whether exactly the
//   expected buff has changed, and only then one item is taken (if it is to be used up), with the game's own functions. The buffs are never
//   written. With a seed there is one item per frame; with the key a quarter of a second lies between two items, a second between two powders.
//
// The cloud of powder (PlanCloud, StepClouds)
//   With a seed the hunter also gives off the cloud and the sound of the real powder: the Demon Powder's with a Might Seed, the Hardshell Powder's
//   with an Adamant Seed. The motion of a powder asks for effect 500 of the hunter's own list (the smoke, frame 66) and for 501 (the glitter, frame
//   105), and plays sound 631 of his own sounds at frames 67 and 99. The same is done here at the same times, with the game's own functions for the
//   effects and sounds of the hunter. Both effects end by themselves. Only this PC shows and plays it, and nothing has to be put back. When
//   something is not as expected, only this look is left out; when it is the sound, only the sound.
//
// How an eaten seed is seen (LookFor, NotEaten), without a hook
//   Every frame the times of the two seeds and their numbers in the pouch are compared with those at the end of the frame before. The game does
//   the whole use in one function: effect, taking, counting. So all of it is there together: the time jumps up, the item in the hand is the seed,
//   and one is gone from the pouch (or, with Free Meal, the motion of using an item runs and the newest effect is the seed's). Own calls are never
//   seen, because the comparison starts after them. It makes no difference whether this mod looks before or after the game's own update.
//
// The very first use
//   As long as no item has worked yet, a press of the key uses one Might Seed only, alone in the field and standing still. The seed is taken 2.5
//   seconds later, when its time is seen to run down. That is kept in the ini file (Passed), and from the next press on everything is used. With an
//   eaten seed this is not needed. Every item is noted in the file <mod>.trying next to the DLL before its first use and cleared 3 seconds after
//   it: when the game closes in between, that item stays off until "Try again" is clicked. (The base writes the ini file half a second later,
//   which would be too late for this.) The first powder for others is also sent alone. Only this mod changes what is kept there: an older ini file
//   that is saved while the game runs does not. When one of the two files cannot be read at the start, nothing is done and they stay as they are.
//
// When it does nothing
//   In towns, in the first 10 seconds, when the quest is over, while loading, in cutscenes, while saving, during another item (but not the eating
//   of the seed itself), without health. An eaten seed waits up to 11 seconds for its effects. If the game answers differently than expected,
//   nothing more is used until the game is restarted, and the log says where it stopped.
#define MOD_NAME "BuffAll"
#define TITLE_EN "Seed Combo"
#define TITLE_JA "種でバフまとめ"

#include "../../base/lwy_game.h"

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
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i16 = std::int16_t;
using i32 = std::int32_t;

// ---------- settings ----------
enum : int {                     // the order of gSettings
    kEnabled, kState, kBlockedPart, kAttackPart, kMegaDemondrug, kDemondrug, kDemonPowderOn, kDefencePart, kMegaArmorskin, kArmorskin,
    kHardshellPowderOn, kKeyPart, kMightSeedOn, kMightPillOn, kAdamantSeedOn, kAdamantPillOn, kKeyPart2, kDashJuice, kMegaDashJuice, kCoolDrink,
    kHotDrink, kRest, kPowderLook, kLookPart, kUseUpOthers, kUseItemBox, kAtQuestStart, kRepeat, kKey, kPowderPart, kPassed, kTrying, kSettingCount
};
char gPassedText[64] = "", gTryingText[64] = "";
void Status(char* to, int size, bool ja);
void DrawBlocked(const Ui& ui);
void DrawPowders(const Ui& ui);
void DrawLook(const Ui& ui);

constexpr const char *kMegaEn = "When the mega drink is not ticked, or none is left to use up.",
                     *kMegaJa = "グレートを選んでいないときと、減らす分がないときに使います。",
                     *kPillEn = "Instead of the seed: stronger, but short.", *kPillJa = "種の代わりに使います。強い代わりに、短い間だけです。",
                     *kPowderEn = "Powders also help hunters and Palicoes near you.", *kPowderJa = "粉塵は、近くの仲間とオトモにも効きます。",
                     *kAreaEn = "Used in every area, also where it is not needed.", *kAreaJa = "要らない場所でも使います。";

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = Status},
    {.section = "Settings", .key = "Blocked", .kind = Kind::Panel, .panel = DrawBlocked},

    {.section = "Settings", .key = "AttackPart", .kind = Kind::Heading, .en = "With a Might Seed (attack)", .ja = "怪力の種で付く（攻撃）"},
    {.section = "Settings", .key = "MegaDemondrug", .value = 1, .en = "Mega Demondrug", .ja = "鬼人薬グレート"},
    {.section = "Settings", .key = "Demondrug", .value = 1, .en = "Demondrug", .ja = "鬼人薬", .helpEn = kMegaEn, .helpJa = kMegaJa},
    {.section = "Settings", .key = "DemonPowder", .value = 1, .en = "Demon Powder", .ja = "鬼人の粉塵", .helpEn = kPowderEn, .helpJa = kPowderJa},

    {.section = "Settings", .key = "DefencePart", .kind = Kind::Heading, .en = "With an Adamant Seed (defence)", .ja = "忍耐の種で付く（防御）"},
    {.section = "Settings", .key = "MegaArmorskin", .value = 1, .en = "Mega Armorskin", .ja = "硬化薬グレート"},
    {.section = "Settings", .key = "Armorskin", .value = 1, .en = "Armorskin", .ja = "硬化薬", .helpEn = kMegaEn, .helpJa = kMegaJa},
    {.section = "Settings", .key = "HardshellPowder", .value = 1, .en = "Hardshell Powder", .ja = "硬化の粉塵", .helpEn = kPowderEn,
     .helpJa = kPowderJa},

    {.section = "Settings", .key = "KeyPart", .kind = Kind::Heading, .en = "Only with the key, or at the start of a quest",
     .ja = "下のキーと、クエストの初めに使うときだけ"},
    {.section = "Settings", .key = "MightSeed", .value = 1, .en = "Might Seed", .ja = "怪力の種"},
    {.section = "Settings", .key = "MightPill", .value = 0, .en = "Might Pill", .ja = "怪力の丸薬", .helpEn = kPillEn, .helpJa = kPillJa},
    {.section = "Settings", .key = "AdamantSeed", .value = 1, .en = "Adamant Seed", .ja = "忍耐の種"},
    {.section = "Settings", .key = "AdamantPill", .value = 0, .en = "Adamant Pill", .ja = "忍耐の丸薬", .helpEn = kPillEn, .helpJa = kPillJa},
    {.section = "Settings", .key = "KeyPart2", .kind = Kind::Heading},          // five boxes or more would get a button "All": a seed and its pill
    {.section = "Settings", .key = "DashJuice", .value = 0, .en = "Dash Juice", .ja = "強走薬",
     .helpEn = "The mega one is used when there is none of these.", .helpJa = "これがないときは、グレートを使います。"},
    {.section = "Settings", .key = "MegaDashJuice", .value = 0, .en = "Mega Dash Juice", .ja = "強走薬グレート"},
    {.section = "Settings", .key = "CoolDrink", .value = 0, .en = "Cool Drink", .ja = "クーラードリンク", .helpEn = kAreaEn, .helpJa = kAreaJa},
    {.section = "Settings", .key = "HotDrink", .value = 0, .en = "Hot Drink", .ja = "ホットドリンク", .helpEn = kAreaEn, .helpJa = kAreaJa},

    {.section = "Settings", .key = "Rest", .kind = Kind::Heading},
    {.section = "Settings", .key = "PowderLook", .value = 1, .en = "Powder cloud with a seed", .ja = "種を食べたら粉が舞う",
     .helpEn = "Looks and sounds as if you used a Demon Powder (Might Seed) or a Hardshell Powder (Adamant Seed). Only you see it.",
     .helpJa = "怪力の種では鬼人の粉塵、忍耐の種では硬化の粉塵を使ったときと同じ粉と音が出ます。見えるのは自分だけです。"},
    {.section = "Settings", .key = "LookPart", .kind = Kind::Panel, .panel = DrawLook},
    {.section = "Settings", .key = "UseUpOthers", .value = 0, .en = "Use up the other items too", .ja = "ほかの物も減らす",
     .helpEn = "Off: only the seed you eat is used up, and you need none of the others. On: the others are used up too, and what is active or "
               "missing is left out.",
     .helpJa = "切：減るのは食べた種だけです。ほかの物は、持っていなくても効きます。入：ほかの物も減ります。もう効いている物と、持っていない物は使いません。"},
    {.section = "Settings", .key = "UseItemBox", .value = 1, .en = "Also from the item box", .ja = "アイテムボックスからも使う",
     .helpEn = "For what is used up, when the pouch has none. Not in arena quests and quests with a fixed pouch.",
     .helpJa = "減らす物がポーチにないときに使います。闘技場のクエストと、ポーチが決まっているクエストでは使いません。"},
    {.section = "Settings", .key = "AtQuestStart", .value = 0, .en = "Use at quest start", .ja = "クエストの初めに使う",
     .helpEn = "Once, 10 seconds after the quest begins, without a seed. Uses up the items.",
     .helpJa = "始まって 10 秒後に、1 回だけ使います。種は要りません。使った物は減ります。"},
    {.section = "Settings", .key = "Repeat", .value = 0, .en = "Use again when it runs out", .ja = "切れたらまた使う",
     .helpEn = "What was used up in this quest, also after a faint. At most 40 items per quest.",
     .helpJa = "このクエストで減らして使った物が切れたら、また減らして使います。力尽きたあとも使います。1 クエストに 40 個までです。"},
    {.section = "Settings", .key = "Key", .kind = Kind::Key, .flags = kOneKey, .en = "Key without a seed", .ja = "種なしで使うキー",
     .helpEn = "Uses all ticked items and uses them up. PageUp, ScrollLock, XButton1, F1 to F4, NumPad0 to NumPad9, a letter or a digit; the "
               "others belong to other mods. A letter also works while you type in the chat.",
     .helpJa = "選んだ物を全部使い、減らします。使えるのは PageUp、ScrollLock、XButton1、F1〜F4、NumPad0〜9、文字、数字です。"
               "ほかは、ほかの MOD のキーです。文字のキーは、チャットを打つ間も働きます。"},
    {.section = "Settings", .key = "Powders", .kind = Kind::Panel, .panel = DrawPowders},

    {.section = "Settings", .key = "Passed", .kind = Kind::Text, .flags = kIniOnly, .en = "Written by the mod",
     .helpEn = "the items that have worked once (-1 = sending a powder to others, -2 = the cloud of powder, -3 = its sound).", .text = gPassedText,
     .textSize = sizeof gPassedText},
    {.section = "Settings", .key = "Trying", .kind = Kind::Text, .flags = kIniOnly, .en = "Written by the mod",
     .helpEn = "first uses that have not ended yet. When the game closed there, use \"Try again\" in the menu.", .text = gTryingText,
     .textSize = sizeof gTryingText},
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int setting) { return gSettings[setting].On(); }

// ---------- texts ----------
// A short text made like printf. Empty = there is nothing to say.
struct Words {
    char t[320] = "";
    Words() = default;
    __attribute__((format(printf, 2, 3))) Words(const char* format, ...) {
        va_list args;
        va_start(args, format);
        std::vsnprintf(t, sizeof t, format, args);
        va_end(args);
    }
    bool Any() const { return t[0] != 0; }
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        const std::size_t n = std::strlen(t);
        va_list args;
        va_start(args, format);
        std::vsnprintf(t + n, sizeof t - n, format, args);
        va_end(args);
    }
    void List(const char* word) { Add("%s%s", Any() ? ", " : "", word); }
};

struct Num {                     // a number without zeros at the end: 1.5, 180
    char t[48];
    explicit Num(double v, int decimals = 3) {
        std::snprintf(t, sizeof t, "%.*f", decimals, v);
        std::size_t n = std::strlen(t);
        if (!std::strchr(t, '.')) return;
        while (t[n - 1] == '0') t[--n] = 0;
        if (t[n - 1] == '.') t[--n] = 0;
    }
};

// ---------- the items ----------
// What excludes each other. Items of different places add up.
enum Slot : int { kAttack, kDefence, kMight, kAdamant, kDemonDust, kHardshellDust, kDash, kCool, kHot, kSlots };
constexpr const char* kSlotName[kSlots] = {"Attack", "Defence", "Might", "Adamant", "DemonPowder", "HardshellPowder", "Dash", "Cool", "Hot"};
constexpr int kMightSeed = 20, kMightPill = 23, kAdamantSeed = 24, kAdamantPill = 27, kDemonPowder = 30, kHardshellPowder = 31;

struct Item { int id; Slot slot; int better, setting; };      // better: of two items for the same place the higher one is taken first
constexpr Item kItems[] = {                                    // two of the same place: the better one stands first
    {22, kAttack, 2, kMegaDemondrug}, {21, kAttack, 1, kDemondrug}, {26, kDefence, 2, kMegaArmorskin}, {25, kDefence, 1, kArmorskin},
    {kMightSeed, kMight, 2, kMightSeedOn}, {kMightPill, kMight, 1, kMightPillOn}, {kAdamantSeed, kAdamant, 2, kAdamantSeedOn},
    {kAdamantPill, kAdamant, 1, kAdamantPillOn}, {kDemonPowder, kDemonDust, 1, kDemonPowderOn},
    {kHardshellPowder, kHardshellDust, 1, kHardshellPowderOn}, {18, kDash, 2, kDashJuice}, {19, kDash, 1, kMegaDashJuice},
    {13, kCool, 1, kCoolDrink}, {1000, kHot, 1, kHotDrink}};
const char* NameOf(const Item& i, bool ja = false) { return ja ? gSettings[i.setting].ja : gSettings[i.setting].en; }
bool IsPowder(const Item& i) { return i.slot == kDemonDust || i.slot == kHardshellDust; }
bool IsDrink(Slot s) { return s == kAttack || s == kDefence; }
const Item& ItemOf(int id) {
    for (const Item& i : kItems) if (i.id == id) return i;
    return kItems[0];
}

// The chosen items of a place, the one to take first in front. A seed and a pill are never both used: the seed wins.
struct Choice { const Item* item[2]; int count; };
Choice ChosenFor(Slot slot) {
    Choice c{};
    for (const Item& i : kItems) if (i.slot == slot && On(i.setting)) c.item[c.count++] = &i;
    if ((slot == kMight || slot == kAdamant) && c.count > 1) c.count = 1;
    return c;
}

struct SlotList {
    Slot slot[kSlots];
    int count = 0;
    void Add(Slot s) { slot[count++] = s; }
    void Remove(Slot s) {
        int n = 0;
        for (int i = 0; i < count; ++i) if (slot[i] != s) slot[n++] = slot[i];
        count = n;
    }
    Words Text() const {
        Words w;
        for (int i = 0; i < count; ++i) w.List(kSlotName[slot[i]]);
        return w;
    }
};
// The order for a press: one powder first and the other last, as there must be a second between the two.
constexpr Slot kOrder[] = {kDemonDust, kAttack, kDefence, kMight, kAdamant, kDash, kCool, kHot, kHardshellDust};
SlotList AllChosen() {
    SlotList list;
    for (Slot s : kOrder) if (ChosenFor(s).count) list.Add(s);
    return list;
}
// What comes with an eaten seed: only the same kind of effect. The powder last, because the game may still be sending the seed itself to the
// others (the skill Wide-Range).
SlotList ChosenWith(int seed) {
    const bool attack = seed == kMightSeed;
    SlotList list;
    for (Slot s : {attack ? kAttack : kDefence, attack ? kDemonDust : kHardshellDust}) if (ChosenFor(s).count) list.Add(s);
    return list;
}

// ---------- sets of item numbers, as in the ini file ----------
constexpr int kSharing = -1;     // stands in these sets for sending a powder to the others
constexpr int kLook = -2, kLookSound = -3;     // and these for the cloud of powder that is seen, and for the sound that comes with it
constexpr int kIds[] = {kLookSound, kLook, kSharing, 13, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 30, 31, 1000};
struct IdSet {
    u32 bits = 0;
    static u32 Bit(int id) {
        for (std::size_t i = 0; i < std::size(kIds); ++i) if (kIds[i] == id) return 1u << i;
        return 0;
    }
    bool Has(int id) const { return (bits & Bit(id)) != 0; }
    bool Add(int id) {           // true = it was not in there
        const u32 before = bits;
        bits |= Bit(id);
        return bits != before;
    }
    bool Remove(int id) {
        const u32 before = bits;
        bits &= ~Bit(id);
        return bits != before;
    }
    void Read(const char* text) {
        for (; text; text = std::strchr(text, ',')) {
            if (*text == ',') ++text;
            char* end = nullptr;
            const long id = std::strtol(text, &end, 10);
            const char* const after = end + std::strspn(end, " \t\r\n");
            if (end != text && (!*after || *after == ',')) Add(static_cast<int>(id));
        }
    }
    Words Text() const {
        Words w;
        for (int id : kIds) if (Has(id)) w.Add("%s%d", w.Any() ? "," : "", id);
        return w;
    }
};

// What was used, short: two of a pair become one word.
Words NamesOf(IdSet used) {
    static constexpr struct { int a, b; const char* both; } kPairs[] = {
        {22, 26, "mega drinks"}, {21, 25, "drinks"}, {kMightSeed, kAdamantSeed, "seeds"}, {kMightPill, kAdamantPill, "pills"},
        {kDemonPowder, kHardshellPowder, "powders"}};
    Words w;
    for (const auto& p : kPairs) if (used.Has(p.a) && used.Has(p.b)) {
        w.List(p.both);
        used.Remove(p.a);
        used.Remove(p.b);
    }
    for (const Item& i : kItems) if (used.Has(i.id)) w.List(NameOf(i));
    return w;
}

// ---------- the numbers of the items as the game has loaded them. A file in nativePC may have changed them ----------
struct Numbers {
    static constexpr int kStart = 0xB0, kSize = 0xB0;
    u8 b[kSize];
    int Short(int at) const {
        u16 v;
        std::memcpy(&v, b + at - kStart, sizeof v);
        return v;
    }
    Words Problem() const {      // what makes no sense
        for (int at : {0xFC, 0x11C, 0x11E, 0x120, 0x124, 0x128, 0x12C, 0x142, 0x146})
            if (Short(at) < 1 || Short(at) > 36000) return {"the time at +0x%X is %d", static_cast<u32>(at), Short(at)};
        for (int at : {0x122, 0x126, 0x12A})
            if (Short(at) < 1 || Short(at) > 10000) return {"the strength at +0x%X is %d", static_cast<u32>(at), Short(at)};
        return {};
    }
    Words Text() const {
        return {"seeds %d/%d s +%d/+%d, pills %d/%d s, powders %d/%d s, dash %d s, cool %d s, hot %d s", Short(0x120), Short(0x128), Short(0x122),
                Short(0x12A), Short(0x124), Short(0x12C), Short(0x142), Short(0x146), Short(0xFC), Short(0x11C), Short(0x11E)};
    }
    int Seconds(int id) const {  // of an item with a time
        switch (id) {
        case kMightSeed: return Short(0x120);
        case kMightPill: return Short(0x124);
        case kAdamantSeed: return Short(0x128);
        case kAdamantPill: return Short(0x12C);
        case kDemonPowder: return Short(0x142);
        case kHardshellPowder: return Short(0x146);
        case 18: case 19: return Short(0xFC);
        case 13: return Short(0x11C);
        default: return Short(0x11E);
        }
    }
};

// ---------- the buffs of the hunter at one moment: the bytes 0x690 to 0x703 of [hunter+0x7D20], and three more numbers ----------
constexpr int kTimer[kSlots] = {0, 0, 0x6A0, 0x6B0, 0x6C4, 0x6C8, 0x690, 0x6EC, 0x6F0};      // 0: a drink has no time
int KindAt(Slot s) { return s == kAttack ? 0x6D4 : 0x6D8; }                                   // 1 the drink, 2 the mega drink
int PillMark(Slot s) { return s == kMight ? 0x6A8 : 0x6BC; }                                  // 1 there: the time in the seed's place is a pill's

struct Buffs {
    static constexpr int kStart = 0x690, kSize = 0x74;
    u8 b[kSize];
    float otherMight;            // 0x7CC: another buff that counts as the Might Seed's; which one is not known
    u8 runs, suspended;          // 0x9B9: the timers run; 0x9BA: the game leaves the buffs out
    template <class T> T Get(int at) const {
        T v;
        std::memcpy(&v, b + at - kStart, sizeof v);
        return v;
    }
    float F(int at) const { return Get<float>(at); }
    i32 I(int at) const { return Get<i32>(at); }
    u8 Byte(int at) const { return Get<u8>(at); }

    bool Active(Slot s) const {
        if (!kTimer[s]) return I(KindAt(s)) != 0;
        return !(F(kTimer[s]) <= 0) || (s == kMight && !(otherMight <= 0));
    }
    static bool Own(Slot s, int at) {       // may an item of this place change this byte?
        switch (s) {
        case kAttack: return (at >= 0x6D4 && at < 0x6D8) || (at >= 0x6DC && at < 0x6E0);
        case kDefence: return (at >= 0x6D8 && at < 0x6DC) || (at >= 0x6E0 && at < 0x6E4);
        case kMight: return at >= 0x6A0 && at < 0x6B0;
        case kAdamant: return at >= 0x6B0 && at < 0x6C4;
        default: return at >= kTimer[s] && at < kTimer[s] + 4;
        }
    }
    bool SameOwn(const Buffs& other, Slot s) const {
        for (int i = 0; i < kSize; ++i) if (Own(s, kStart + i) && b[i] != other.b[i]) return false;
        return true;
    }
    int Stranger(const Buffs& other, Slot s) const {       // the first place outside of this slot that differs, or 0
        for (int i = 0; i < kSize; ++i) if (!Own(s, kStart + i) && b[i] != other.b[i]) return (kStart + i) & ~3;
        return 0;
    }
    Words Text() const {
        Words w("drinks %d/%d", I(0x6D4), I(0x6D8));
        for (int s = 0; s < kSlots; ++s) if (kTimer[s] && F(kTimer[s]) > 0) w.Add(", %s %s s", kSlotName[s], Num(F(kTimer[s]), 1).t);
        if (F(0x6A0) > 0) w.Add(" (power %d%s)", I(0x6A4), Byte(0x6A8) ? ", pill" : "");
        if (F(0x6B0) > 0) w.Add(" (adamant value %d x%s%s)", I(0x6B4), Num(F(0x6B8), 2).t, Byte(0x6BC) ? ", pill" : "");
        w.Add(", 7CC %s, 9B9 %d, 9BA %d", Num(otherMight, 1).t, runs, suspended);
        return w;
    }
};

// ---------- decisions that need no game ----------
// Empty when the item would do something now, else why not. The game itself takes an item also when it changes nothing.
Words SkipOf(const Item& item, const Buffs& now) {
    if (IsDrink(item.slot)) {
        const int kind = now.I(KindAt(item.slot));
        if (kind < 0 || kind > 2) return {"unknown state %d", kind};
        if (kind >= item.better) return {"active"};
        return {};
    }
    if (!now.Active(item.slot)) return {};
    const float time = now.F(kTimer[item.slot]);
    if (time > 0) return {"active for %.0f s", time};
    return {"something else fills its place"};
}

// Whether the game has just run the whole use of a seed for the own hunter, told by what changed between two frames. Empty = yes, else what
// speaks against it. The time must have jumped up to a seed's, and the item in the hand must be this seed. Then either one is gone from the pouch,
// or (Free Meal, a refill in the same moment, the training area) the hunter is in the motion of using an item and the newest effect is this seed's.
// A seed's effect that comes from another hunter (Wide-Range) has neither.
Words NotEaten(int seed, float before, const Buffs& now, int pouchBefore, int pouchNow, int inHand, int lastEffect, bool itemMotion,
               const Numbers* n) {
    const Slot slot = ItemOf(seed).slot;
    const float time = now.F(kTimer[slot]);
    if (!(time > before + 0.5f)) return {"its time has not jumped up"};
    if (now.Byte(PillMark(slot))) return {"it is a pill"};
    if (!n || n->Problem().Any()) return {"the numbers of the items are not readable"};
    if (!(time >= static_cast<float>(n->Seconds(seed)) * 0.99f)) return {"the time is too short for a seed"};
    if (inHand != seed) return {"the item in the hand is %d", inHand};
    if (pouchBefore > 0 && pouchNow == pouchBefore - 1) return {};
    if (itemMotion && lastEffect == seed) return {};
    return {"none is gone from the pouch (%d -> %d) and no motion of it is running (last effect %d)", pouchBefore, pouchNow, lastEffect};
}

// Empty when the game did exactly what this item should do, else what is different. A skill can make the times longer.
// again: the item may have been active before, so its time may have been full already.
Words ProblemOf(const Item& item, const Buffs& before, const Buffs& after, const Numbers& n, bool again) {
    if (after.SameOwn(before, item.slot) && !(again && before.Active(item.slot))) return {"nothing changed"};
    if (const int stranger = after.Stranger(before, item.slot)) return {"another buff changed too (+0x%X)", static_cast<u32>(stranger)};
    if (IsDrink(item.slot)) {
        const int kind = after.I(KindAt(item.slot));
        if (kind != item.better) return {"the drink is %d, not %d", kind, item.better};
        return {};
    }
    const int seconds = n.Seconds(item.id);
    const float time = after.F(kTimer[item.slot]);
    if (!(time >= static_cast<float>(seconds) * 0.99f && time <= static_cast<float>(seconds) * 3.0f))
        return {"the time is %s s, expected %d s or more", Num(time, 1).t, seconds};
    if (item.slot == kMight) {
        const int power = n.Short(item.id == kMightSeed ? 0x122 : 0x126), pill = after.Byte(0x6A8);
        if (after.I(0x6A4) != power || pill != (item.id == kMightPill)) return {"the power is %d, not %d (pill %d)", after.I(0x6A4), power, pill};
    }
    if (item.slot == kAdamant) {
        const int value = n.Short(0x12A), pill = after.Byte(0x6BC);
        if (item.id == kAdamantSeed && (after.I(0x6B4) != value || pill)) return {"the value is %d, not %d (pill %d)", after.I(0x6B4), value, pill};
        if (item.id == kAdamantPill && !(pill == 1 && after.F(0x6B8) > 1)) return {"not as a pill (%d, x%s)", pill, Num(after.F(0x6B8)).t};
    }
    return {};
}

// ---------- the game's code: it must be exactly this. Every one of these texts stands only once in the exe ----------
//   the effect of an item (hunter, item, index, strength or -1, u8* taken)
//                                without the motion. It looks neither at the pouch nor at what the hunter does, so all of that is looked at first
//   the use of an item (hunter, item, count)
//                                takes items out of the pouch as when they are used (Free Meal included)
//   the item box (item, count, where, 0)
//                                -1 and where = 1: takes one out of the item box
//   the powder for the others (controller of the hunter)
//                                what a thrown powder does for the others: the Palicoes near by, and a message to the other hunters, whose games
//                                then apply it. It takes the item from hunter+0x7C48, which is put back at once
constexpr u64 kApply = 0x1F75920, kUse = 0x1F5A9C0, kGive = 0x18951E0, kShare = 0x119F9D0;
struct Place { const char* name; u64 rva; const char* bytes; };
constexpr Place kCode[] = {
    {"the effect of an item", kApply,
     "48 8B C4 57 41 57 48 83 EC 78 48 89 58 08 40 32 FF 48 89 68 10 48 8B D9 48 89 70 18 8B EA 4C 89 70 E8 41 B7 01 0F 29 70 D8 0F 28 F3 "
     "0F 29 78 C8 0F 57 FF"},
    {"the choice of the effect", 0x1F75998, "0F B6 84 02 3C 69 F7 01 8B 8C 82 68 68 F7 01 48 03 CA FF E1"},
    {"the end of the effect", 0x1F76814, "89 AB 50 7C 00 00 8B 83 48 89 00 00"},
    {"the use of an item", kUse,
     "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 50 8B F2 48 8B F9 48 8B D1 41 8B D8 48 8B 0D BF 42 0B 03 E8 BA 83 BE FF"},
    {"the item box", kGive, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 49 8B F9 41 8B E8 8B F2 8B D9 81 F9"},
    {"the skill that saves items", 0x11BE6FC, "44 6B C2 64 41 8D 51 54 41 2B F8 45 33 C0 E8 81 3A 76 00"},
    {"the Might Seed", 0x11B7724,
     "80 BF A8 06 00 00 00 0F B7 83 20 01 00 00 66 0F 6E C8 0F 5B C9 F3 0F 59 C8 74 0A F3 0F 11 8F A0 06 00 00 EB 1E"},
    {"the Might Seed (power)", 0x11B7783,
     "0F B7 88 22 01 00 00 C6 87 A8 06 00 00 00 66 0F 6E C1 0F 5B C0 F3 0F 59 C1 F3 0F 2C C0 89 87 A4 06 00 00"},
    {"the Adamant Seed", 0x11B80BA,
     "0F B7 83 28 01 00 00 66 0F 6E C8 0F 5B C9 F3 0F 59 C8 F3 0F 11 8F B0 06 00 00 48 8B 05 85 9E E5 03 0F B7 88 2A 01 00 00 C7 87 B8 06 "
     "00 00 00 00 80 3F"},
    {"the Demon Powder", 0x11B79BC,
     "0F B7 83 42 01 00 00 66 0F 6E C8 0F 5B C9 F3 0F 59 C8 0F 2F 8F C4 06 00 00 76 08 F3 0F 11 8F C4 06 00 00"},
    {"the Hardshell Powder", 0x11B7C2C,
     "0F B7 83 46 01 00 00 66 0F 6E C8 0F 5B C9 F3 0F 59 C8 0F 2F 8F C8 06 00 00 76 08 F3 0F 11 8F C8 06 00 00"},
    {"the Dash Juice", 0x11B7D74,
     "0F B7 83 FC 00 00 00 66 0F 6E C8 0F 5B C9 F3 0F 59 C8 F3 0F 59 CE 0F 2F 8F 90 06 00 00 72 08 F3 0F 11 8F 90 06 00 00"},
    {"the Cool Drink", 0x11B7064,
     "0F B7 83 1C 01 00 00 66 0F 6E C8 0F 5B C9 F3 0F 59 CE F3 0F 59 C8 0F 2F 8F EC 06 00 00 76 08 F3 0F 11 8F EC 06 00 00"},
    {"the Hot Drink", 0x11B75F4,
     "0F B7 83 1E 01 00 00 66 0F 6E C8 0F 5B C9 F3 0F 59 CE F3 0F 59 C8 0F 2F 8F F0 06 00 00 76 08 F3 0F 11 8F F0 06 00 00"},
    {"the Mega Armorskin", 0x11B7C9C, "8B 89 D8 06 00 00 85 C9 74 49 83 E9 01 74 10 83 F9 01 75 51"},
    {"the timers", 0x11C5379,
     "F3 0F 10 86 C4 06 00 00 0F 2F C7 76 0D F3 41 0F 5C C1 F3 0F 11 86 C4 06 00 00 F3 0F 10 86 C8 06 00 00 0F 2F C7 76 0D F3 41 0F 5C C1 "
     "F3 0F 11 86 C8 06 00 00"},
};
// Only for the powders of the others. Without it a powder still works for the own hunter.
constexpr Place kShareCode[] = {
    {"the powder for the others", kShare,
     "48 8B C4 53 41 56 48 83 EC 68 4C 8B F1 48 89 68 18 48 8B 89 B0 0D 00 00 4C 8D 48 08 4C 8D 40 10 48 89 70 20 8B 91 48 7C 00 00"},
    {"the powder for the others (end)", 0x119FC30, "49 8B 86 B0 0D 00 00 8B 88 48 7C 00 00 41 89 8E BC 4F 00 00 48 83 C4 68 41 5E 5B"},
    {"the powder for the others (next update)", 0x11A2669, "8B 91 BC 4F 00 00 33 F6 4C 8B F1 85 D2 0F 84 6D 01 00 00"},
};
// Only for the cloud of powder.
//   the search in a list of effects (list, number, 1 << mark)
//                                the entry for this number that has the mark
//   an effect of the hunter (his part for effects, place of the list, entry, 0)
//                                makes it as his motions do: it belongs to him, with his place, its colour and its sound
constexpr u64 kFindEffect = 0x2363680, kHunterEffect = 0x12C6BB0, kPlaySound = 0x1CC42C0;
constexpr Place kLookCode[] = {
    {"the search in a list of effects", kFindEffect,
     "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 41 8B F0 8B EA 48 8B D9 0F 1F 40 00"},
    {"an effect of the hunter", kHunterEffect,
     "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 81 EC 20 01 00 00 48 8B 59 30 4C 8B F1 48 8D 4C 24 30 0F B6 F2 "
     "41 0F B6 F9 49 8B E8"},
    {"the making of an effect", 0x1AC9230, "48 8B C4 48 89 48 08 41 55 41 56 41 57 48 81 EC 30 01 00 00 4D 8B F1 4D 8B F8 4C 8B EA 4D 85 C0"},
    {"the marks of the powders", 0x1787671, "48 8B 81 10 0A 00 00 81 48 70 00 20 00 00 EB 0E 48 8B 81 10 0A 00 00 81 48 70 00 10 00 00"},
};
// Only for the sound that the motion of a powder plays.
//   the playing of a sound (hunter, float place[3], number)
//                                "he plays his sound number n here". False = he has no such sound
constexpr Place kLookSoundCode[] = {
    {"the playing of a sound", kPlaySound,
     "40 55 48 8D 6C 24 A9 48 81 EC B0 00 00 00 F3 0F 10 05 BA A5 31 02 41 8B C0 F3 0F 10 0D B3 A5 31 02 45 33 C0 48 8B 89 18 0A 00 00"},
    {"the way to the sounds", 0x130C940, "48 83 C1 60 E9 47 39 FF 00"},
    {"the search in the sounds", 0x2300290, "4C 8B DC 56 41 54 41 55 41 57 48 83 EC 58 33 C0 40 32 F6 4D 8B E0 44 8B FA 4C 8B E9 89 84 24 98"},
};

template <std::size_t N> Words CodeProblem(const Place (&places)[N]) {
    for (const Place& p : places) {
        const char* text = p.bytes;
        for (u32 at = static_cast<u32>(p.rva); *text; ++at) {
            char* end = nullptr;
            const auto want = static_cast<u8>(std::strtoul(text, &end, 16));
            u8 is = 0;
            const bool there = Read(Exe() + at, is);
            if (!there || is != want)
                return {"the game's code is not as expected, perhaps changed by another mod (%s: %s%02X at +0x%X)", p.name,
                        there ? "" : "not readable, ", is, at};
            text = *end ? end + 1 : end;
        }
    }
    return {};
}

// ---------- what is read from the game ----------
constexpr u64 kAreaAt = 0x51C42B8, kQuestAt = 0x500ED30, kNetworkAt = 0x51C46B8, kMovieAt = 0x500DE70, kFadeAt = 0x500DED0, kUserAt = 0x5013950,
              kItemNumbersAt = 0x5011F60, kSkillRowsAt = 0x5012048, kPlayerTable = 0x34A6D18;
// of the hunter; actions: lower body, upper body
constexpr u64 kHealth = 0x7630, kParts = 0x7D20, kSkills = 0x126D8, kController = 0x14F8, kItemNow = 0x7C48, kItemUsed = 0x7C50, kActions1 = 0x61C8,
              kActions2 = 0x6878;
constexpr u64 kControllerOwner = 0xDB0, kPendingPowder = 0x4FBC;               // of the controller

template <class T> T Get(u64 address) {     // 0 when it is not readable
    T v{};
    return Read(address, v) ? v : T{};
}
bool Readable(u64 address, int count) {
    u8 b[0x80];
    return Read(address, b, static_cast<std::size_t>(count));
}
bool Alive(u64 unit) { return (Get<u8>(unit + 0xC) & 0xE) != 0; }

u64 FindHunter() {
    const u64 hunter = MainPlayer();
    return hunter && Get<u64>(hunter) == Exe() + kPlayerTable ? hunter : 0;
}

// The number of the stage, -1 when it cannot be read. loaded = the hunter is there and the loading is over.
int ReadStage(u64 hunter, bool& loaded) {
    loaded = false;
    const u64 area = Get<u64>(Exe() + kAreaAt);
    i32 stage, before, count;
    u8 change;
    if (!area || !Read(area + 0xD328, stage)) return -1;
    if (!hunter || !Read(area + 0xD334, before) || before != stage) return stage;
    if (!Read(area + 0xD330, change) || change || !Read(area + 0x803C, count) || count < 1 || count > 8) return stage;
    for (int i = 0; i < count; ++i) {
        u64 part;
        u8 done;
        if (!Read(area + 0x8048 + static_cast<u64>(i) * 8, part) || !Read(part + 0x38, done) || !done) return stage;
    }
    loaded = true;
    return stage;
}

// Phase 2 and state 2: the quest runs. Phase 13 and state 0: out in the field without a quest (expeditions, the Guiding Lands). Phase 1: in a
// town, or not begun yet. 3 to 8 and 14 to 18: the end and the results.
struct QuestNow {
    i32 phase = 0, state = 0, id = 0;
    bool Runs() const { return phase == 2 && state == 2; }
    bool Free() const { return phase == 13 && state == 0; }
    bool operator==(const QuestNow&) const = default;
};
bool ReadQuest(QuestNow& q) {
    u64 quest;
    QuestNow now;
    q = {};
    if (!Read(Exe() + kQuestAt, quest) || !Read(quest + 0x38, now.phase) || !Read(quest + 0x54, now.state) || !Read(quest + 0x4C, now.id))
        return false;
    q = now;
    return true;
}

bool ReadHealth(u64 hunter, float& health) {
    u64 h;
    return Read(hunter + kHealth, h) && Read(h + 0x64, health) && std::isfinite(health);
}

bool ReadBuffs(u64 hunter, Buffs& b) {
    u64 c, owner;
    return Read(hunter + kParts, c) && Read(c + 8, owner) && owner == hunter && Read(c + Buffs::kStart, b.b) && Read(c + 0x7CC, b.otherMight) &&
           Read(c + 0x9B9, b.runs) && Read(c + 0x9BA, b.suspended);
}

bool ReadNumbers(Numbers& n) {
    u64 at;
    return Read(Exe() + kItemNumbersAt, at) && Read(at + Numbers::kStart, n.b);
}

struct ActionNow { i32 set = 0, id = 0; bool named = false; char name[97] = ""; };           // named = the game has a name for it
bool ReadAction(u64 hunter, u64 which, ActionNow& a) {        // false = not readable at all
    a = {};
    const u64 c = hunter + which;
    u64 list, action, text;
    u32 count;
    if (!Read(c + 0xAC, a.set) || !Read(c + 0xB0, a.id)) return false;
    if (a.set < 0 || a.set > 3 || a.id < 0) return true;
    const u64 of = c + 0x68 + static_cast<u64>(a.set) * 16, id = static_cast<u64>(a.id);
    if (!Read(of, list) || !Read(of + 8, count) || id >= count || !Read(list + id * 8, action) || !Read(action + 0x20, text)) return true;
    for (u32 got = 0; got < 96 && !a.named && Read(text + got, a.name + got, 16); got += 16) a.named = std::memchr(a.name + got, 0, 16) != nullptr;
    if (!a.named) a.name[0] = 0;       // no end within 96 letters: not a name
    return true;
}

// Every USE_ITEM action. When the upper body's action has no readable name, only standing (1:0) is known to be harmless.
bool IsItemAction(bool upper, const ActionNow& a) {
    if (a.named && std::strstr(a.name, "USE_ITEM")) return true;
    if (!upper) return false;
    if (a.set == 1) for (int id : {8, 13, 15, 16, 17, 18, 44}) if (a.id == id) return true;
    return !a.named && !(a.set == 1 && a.id == 0);
}

// The item actions that run now, upper and lower body: 1000 * set + number, or -1 when it is no item action.
struct Eating {
    int upper = -1, lower = -1;
    bool Any() const { return upper != -1 || lower != -1; }
};
Eating ItemActions(u64 hunter) {
    const auto one = [&](u64 which) {
        ActionNow a;
        return ReadAction(hunter, which, a) && IsItemAction(which == kActions2, a) ? a.set * 1000 + a.id : -1;
    };
    return {one(kActions2), one(kActions1)};
}

int InHand(u64 hunter) { return Get<i32>(hunter + kItemNow); }
int LastUsed(u64 hunter) { return Get<i32>(hunter + kItemUsed); }

// ---------- pouch and box ----------
constexpr u64 kSaveSize = 0x26CC00, kPouch = 0x38080, kBox = 0x38A08, kFixedPouch = 0x2691A0;
struct PouchPlace { u64 other; i32 id, count; };
static_assert(sizeof(PouchPlace) == 16);

u64 SaveData() {
    u64 user, saves;
    i32 slot;
    if (!Read(Exe() + kUserAt, user) || !Read(user + 0xA0, slot) || slot < 0 || slot > 2 || !Read(user + 0xA8, saves) || !saves) return 0;
    return saves + static_cast<u64>(slot) * kSaveSize;
}

template <std::size_t N> int CountIn(const PouchPlace (&places)[N], int id) {
    int all = 0;
    for (const PouchPlace& p : places) {
        if (p.id != id) continue;
        if (p.count < 0 || p.count > 9999) return -1;
        all += p.count;
    }
    return all;
}

struct Stock { int pouch = -1, box = -1; };      // -1 = not readable
Stock StockOf(int id) {
    Stock s;
    PouchPlace pouch[24], box[200];
    const u64 save = SaveData();
    if (save && Read(save + kPouch, pouch)) s.pouch = CountIn(pouch, id);
    if (save && Read(save + kBox, box)) s.box = CountIn(box, id);
    return s;
}

struct SeedCount { int might = -1, adamant = -1; };
SeedCount SeedsInPouch() {
    PouchPlace pouch[24];
    const u64 save = SaveData();
    if (!save || !Read(save + kPouch, pouch)) return {};
    return {CountIn(pouch, kMightSeed), CountIn(pouch, kAdamantSeed)};
}

// Empty when the item box may be used in this quest, else why not: arena quests, and quests that hand out a pouch.
Words BoxProblem(const QuestNow& q) {
    if ((q.id >= 3000 && q.id <= 3999) || (q.id >= 63000 && q.id <= 63999) || q.id == 50910 || q.id == 66851 || q.id == 66852)
        return {"quest %d has fixed equipment or a fixed pouch", q.id};
    const u64 save = SaveData();
    u8 held;
    if (!save || !Read(save + kFixedPouch, held)) return {"the save data is not readable"};
    if (held) return {"the quest has handed out a pouch"};
    return {};
}

// The chance in percent that a used item is not taken (the skill Free Meal), -1 when it cannot be read.
int FreeMeal(u64 hunter) {
    u64 levels, table, rows, numbers;
    u32 row, count;
    i16 chance;
    if (!Read(hunter + kSkills, levels) || !Read(levels + 0x84 + 0x54 * 24, row)) return -1;
    if (!row) return 0;
    if (!Read(Exe() + kSkillRowsAt, table) || !Read(table + 0xB8, count) || row >= count || !Read(table + 0xC8, rows) ||
        !Read(rows + row * 8ull, numbers) || !Read(numbers + 0x24, chance)) return -1;
    return chance;
}

// True = surely nobody else is in the session. What cannot be read counts as "others are there".
bool Alone(u64 hunter, Words& how) {
    u64 players, net;
    how = {"the list of hunters is not readable"};
    if (!Read(Exe() + kPlayerPtr, players)) return false;
    for (u64 i = 0; i < 24; ++i) {
        u64 other;
        if (!Read(players + 0x48 + i * 0x740 + 16, other)) return false;
        if (!other || other == hunter || !Alive(other)) continue;
        how = {"another hunter is there"};
        return false;
    }
    how = {"the session is not readable"};
    if (!Read(Exe() + kNetworkAt, net)) return false;
    for (const auto& [name, at] : {std::pair{"quest", 0x258u}, std::pair{"lobby", 0x260u}}) {
        u64 room, body;
        u8 on, seat;
        int taken = 0;
        how = {"the %s session is not readable", name};
        if (!Read(net + at, room)) return false;
        if (!room) continue;
        if (!Read(room + 0x10, body)) return false;
        if (!body) continue;
        if (!Read(body + 0xBFF0, on)) return false;
        if (!(on & 1)) continue;
        for (u64 i = 0; i < 16; ++i) {
            if (!Read(body + 0x66D0 + i * 0x130, seat)) return false;
            taken += seat != 0;
        }
        if (taken == 1) continue;
        how = {"%d hunters are in the %s session", taken, name};
        return false;
    }
    how = {"alone"};
    return true;
}

// What the called functions use without a check of their own. Empty = everything is there.
Words Missing(u64 hunter) {
    for (u32 at : {0x500ECA0u, 0x51C42B8u, 0x51C4640u, 0x5013950u, 0x5011F60u, 0x5012048u, 0x51C46B8u, 0x5011F58u, 0x5012000u, 0x5012008u, 0x5012060u,
                   0x500EC40u, 0x500CE70u})
        if (!Readable(Get<u64>(Exe() + at), 8)) return {"an object of the game (+0x%X)", at};
    for (u32 part : {0x7630u, 0x7638u, 0x7658u, 0x7D20u, 0x8808u, 0x126D8u})
        if (!Readable(Get<u64>(hunter + part), 0x80)) return {"a part of the hunter (+0x%X)", part};
    return {};
}

// ---------- why nothing is used now ----------
enum class No { None, Stopped, Place, Loading, Cutscene, Soon, Ending, Health, Saving, Busy, Suspended, Unreadable };
struct Refusal {
    No kind = No::None;
    Words log;
    bool Fine() const { return kind == No::None; }
    // passes by itself within seconds, so a press is kept for a while
    bool Short() const { return kind == No::Soon || kind == No::Saving || kind == No::Busy; }
    // for an eaten seed: waiting is of no use
    bool Hopeless() const { return kind == No::Stopped || kind == No::Place || kind == No::Ending || kind == No::Health || kind == No::Unreadable; }
};

struct Reason { const char *en, *ja, *brief; };       // for the menu, and the few words over the game (null = nothing is shown)
Reason ReasonOf(No kind) {
    switch (kind) {
    case No::Place: return {"Works in quests, on expeditions and in the Guiding Lands.", "クエスト、探索、導きの地で使えます。", "only in the field"};
    case No::Loading: return {"Not while loading or before the quest begins.", "読み込みの間と、クエストが始まる前は使えません。", nullptr};
    case No::Cutscene: return {"Not during cutscenes.", "ムービーの間は使えません。", nullptr};
    case No::Soon: return {"Waits 10 seconds after a start or a faint: the game may still clear buffs.",
                           "始まったあとと、力尽きたあとの 10 秒は待ちます。ゲームが効果を消すことがあるためです。", "in a moment"};
    case No::Ending: return {"Not after the quest is over.", "クエストが終わったあとは使えません。", "the quest is over"};
    case No::Health: return {"Not without health.", "力尽きている間は使えません。", nullptr};
    case No::Saving: return {"Not while the game is saving.", "セーブの間は使えません。", nullptr};
    case No::Busy: return {"Not while you use an item.", "アイテムを使っている間は使えません。", nullptr};
    case No::Suspended: return {"The game suspends buffs just now.", "いまは、ゲームが効果を止めています。", "not now"};
    case No::Unreadable: return {"Off: the game is not as expected. The log says more.",
                                 "ゲームの中身が見込みと違うので使えません。記録にわけがあります。", "off, see the settings"};
    default: return {"", "", nullptr};
    }
}

// Everything between the quest and the hunter's hands that must be right. The waiting time after a start is looked at by Gate().
Refusal Ready(u64 hunter) {
    u64 movie, fade, user;
    i32 playing, saving;
    u8 mode;
    float health;
    Buffs buffs;
    if (!Read(Exe() + kMovieAt, movie) || !Read(movie + 0x58, playing)) return {No::Unreadable, {"the state of cutscenes is not readable"}};
    if (playing) return {No::Cutscene, {"a cutscene (state %d)", playing}};
    if (!Read(Exe() + kFadeAt, fade)) return {No::Unreadable, {"the state of the fades is not readable"}};
    for (u32 part : {0x38u, 0x1E8u, 0x398u}) {
        if (!Read(fade + part + 0x1C, mode)) return {No::Unreadable, {"the state of the fades is not readable"}};
        if (mode) return {No::Cutscene, {"the screen is dark or fading (+0x%X, %d)", part, mode}};
    }
    if (!ReadHealth(hunter, health)) return {No::Unreadable, {"the health is not readable"}};
    if (!(health > 0)) return {No::Health, {"no health left"}};
    if (!Read(Exe() + kUserAt, user) || !Read(user + 0x1F8D0, saving)) return {No::Unreadable, {"the saving state is not readable"}};
    if (saving) return {No::Saving, {"the game is saving (%d)", saving}};
    if (!ReadBuffs(hunter, buffs)) return {No::Unreadable, {"the buffs are not readable"}};
    if (!buffs.runs || buffs.suspended) return {No::Suspended, {"the game suspends the buffs (9B9 %d, 9BA %d)", buffs.runs, buffs.suspended}};
    for (u64 which : {kActions2, kActions1}) {
        ActionNow a;
        if (!ReadAction(hunter, which, a)) return {No::Unreadable, {"the action is not readable"}};
        if (IsItemAction(which == kActions2, a)) return {No::Busy, {"an item is being used (%d:%d %s)", a.set, a.id, a.name}};
    }
    return {};
}

// ---------- the state around the hunter, every frame ----------
constexpr double kSettle = 10;                  // seconds after the quest, the stage or the hunter has changed
constexpr double kBetweenItems = 0.25, kBetweenPowders = 1.0, kBetweenPowdersWithSeed = 0.25;
constexpr double kSeedKept = kSettle + 1;       // an eaten seed waits so long for its effects (the longest wait is kSettle)
constexpr double kProofAfter = 2.5;             // the first Might Seed is looked at and paid after this time
constexpr double kPassAfter = 3;                // another item has passed its first use when nothing happened for this time
constexpr double kWipeWithin = 8;               // a buff that is gone again within this time was cleared by the game
constexpr int kMostRepeats = 40;

// The regions, the Guiding Lands, the arenas and the special quest maps. Not the towns (301 to 306), the rooms and the training area (501 to 506).
bool IsField(int stage) { return stage >= 101 && stage < 500 && !(stage >= 300 && stage < 400); }

Words gOffReason, gStopWhy;                     // start() said no; nothing more is used until the game is restarted
Words gShareOff;                                // why powders work only for the own hunter, empty = for the others too

u64 gHunter;
Buffs gBuffs;
bool gHasBuffs, gQuestKnown, gLoaded, gLoadedOnce, gDown, gStartDue;
QuestNow gQuest;
int gStage = -1, gPlaces;                       // gPlaces counts the changes of place, quest and hunter
double gCalmSince, gQuestSince, gBackSince, gStillSince, gNextSecondLook;
float gX, gY, gZ;

struct Seed { int id = 0, place = 0; double at = 0; Eating eating; bool said = false; };
Seed gSeeds[2];                                 // eaten, and their effects are still to come; one after the other, at most one of each kind
int gSeedCount;

enum class By { Key, Start, Repeat, Seed };
constexpr const char* kByName[] = {"Key", "Start", "Repeat", "Seed"};
struct Job {
    By by = By::Key;
    u64 hunter = 0;
    double next = 0, waitsSince = 0;
    Seed seed;                                  // it comes with this seed (by = Seed)
    bool free = false;                          // nothing is used up and nothing need be there
    bool cloud = false;                         // its cloud of powder is planned
    SlotList left;
    IdSet used;
    int active = 0;
    Words none;
    const char* note = nullptr;
};
Job gJob;
bool gHasJob;
struct First { double at; u64 hunter; int stage; float time; bool broken, eaten; Words bad; };
First gFirst;                                   // the first use ever is running
bool gHasFirst;

double gWantUntil, gSaidAt = -99, gLastPowder = -99;       // gWantUntil: a press is waiting until then; 0 = none
int gRuns, gRepeats;
struct { bool is; double at; } gUsedHere[kSlots];          // what was used up in this quest, and when
u32 gEmpty;                                     // 1 << slot: none was left; asked again at the next press
struct Recent { Slot slot; double at; };
Recent gRecent[32];
int gRecentCount;

template <class T, std::size_t N> void Drop(T (&list)[N], int& count, int i) {
    for (--count; i < count; ++i) list[i] = list[i + 1];
}
template <class T, std::size_t N> void Append(T (&list)[N], int& count, const T& one) {        // when it is full, the oldest one goes
    if (count == static_cast<int>(N)) Drop(list, count, 0);
    list[count++] = one;
}

void Chat(const Words& text) { Detail("message%s: %s", ChatMessage(text.t) ? "" : " NOT shown", text.t); }

// The game did not do what was expected: nothing more in this start of the game.
void StopUsing(const char* step, const Words& why) {
    if (gStopWhy.Any()) return;
    gStopWhy = why;
    gHasJob = false;
    gSeedCount = 0;
    gWantUntil = 0;
    Log("STOPPED at the step \"%s\": %s. Nothing more is used until the game is restarted", step, why.t);
    Chat({"Buffs: stopped, see the settings"});
}

Words ActionText() {
    if (!gHunter) return {"none"};
    Words w;
    for (u64 which : {kActions1, kActions2}) {
        ActionNow a;
        if (w.Any()) w.Add(" / ");
        if (ReadAction(gHunter, which, a)) w.Add("%d:%d %s", a.set, a.id, a.name);
        else w.Add("?");
    }
    return w;
}
Words BuffText() { return gHasBuffs ? gBuffs.Text() : Words("not readable"); }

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
Words FromIni(const Setting& s) {
    const auto after = [](const char* p) { return p + std::strspn(p, " \t"); };
    const std::size_t section = std::strlen(s.section), key = std::strlen(s.key);
    Words value;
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
        std::snprintf(value.t, sizeof value.t, "%.*s", static_cast<int>(b - a), a);
        return value;
    }
    return value;
}

// ---------- the first uses, kept in the ini file and in <mod>.trying ----------
IdSet gPassed, gTrying, gBlocked;               // gBlocked: the game closed during their first use
struct Proof { int id; double at; bool counts; };          // counts = false: a powder that was not sent proves nothing
Proof gProofs[32];
int gProofCount;
bool gTryAgain;
u32 gNoted;                                     // the set in <mod>.trying

constexpr ULONGLONG kMostWait = 50;             // milliseconds: another program may hold a file for a moment, and the game waits too
bool gListsRead;                                // at the start of the game
char gKeptPassed[sizeof gPassedText], gKeptTrying[sizeof gTryingText];          // both texts of the ini file as this mod read or wrote them
void Keep() {
    std::memcpy(gKeptPassed, gPassedText, sizeof gKeptPassed);
    std::memcpy(gKeptTrying, gTryingText, sizeof gKeptTrying);
}

HANDLE OpenTrying(bool write, ULONGLONG wait) {
    wchar_t path[MAX_PATH] = L"";
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&gTryAgain),
                       &self);
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    wchar_t* const end = wcsrchr(path, L'\\');
    constexpr wchar_t kName[] = L"" MOD_NAME ".trying";
    if (!n || n >= MAX_PATH || !end || end + 1 + std::size(kName) > path + MAX_PATH) return INVALID_HANDLE_VALUE;
    std::memcpy(end + 1, kName, sizeof kName);
    const DWORD access = write ? GENERIC_WRITE : GENERIC_READ, share = FILE_SHARE_READ | (write ? 0 : FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    for (const ULONGLONG from = GetTickCount64();; Sleep(5)) {
        const HANDLE h = CreateFileW(path, access, share, nullptr, write ? OPEN_ALWAYS : OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL | (write ? FILE_FLAG_WRITE_THROUGH : 0), nullptr);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION || GetTickCount64() - from >= wait) return h;
    }
}

// On the disk before this returns. Always the same length, in one write: there is no moment with an empty file.
void NoteTrying(IdSet set) {
    static bool told;
    char line[sizeof gTryingText + 2];
    if (set.bits == gNoted) return;
    const int n = std::snprintf(line, sizeof line, "%-*s\r\n", static_cast<int>(sizeof gTryingText) - 1, set.Text().t);
    DWORD done = 0;
    const HANDLE h = OpenTrying(true, told ? 0 : kMostWait);
    if (h != INVALID_HANDLE_VALUE) {
        WriteFile(h, line, static_cast<DWORD>(n), &done, nullptr);
        CloseHandle(h);
    }
    if (done == static_cast<DWORD>(n)) gNoted = set.bits;
    else if (!told) Log("the file for the first uses could not be written; a crash in a first use may not be noticed at the next start"), told = true;
}

// False when one of the files is there and cannot be read.
bool ReadLists() {
    char line[sizeof gTryingText + 2] = "";
    DWORD done = 0;
    IdSet noted;
    const HANDLE h = OpenTrying(false, kMostWait);
    if (h != INVALID_HANDLE_VALUE) {
        if (ReadFile(h, line, sizeof line - 1, &done, nullptr)) noted.Read(line);
        CloseHandle(h);
    } else if (GetLastError() == ERROR_SHARING_VIOLATION) return false;
    if (!gPassedText[0] && !gTryingText[0]) {   // or another program held the ini file when the base wanted to read it
        const File file = ReadIni(kMostWait);
        if (file == File::Held) return false;
        if (file == File::Read) {
            std::snprintf(gPassedText, sizeof gPassedText, "%s", FromIni(gSettings[kPassed]).t);
            std::snprintf(gTryingText, sizeof gTryingText, "%s", FromIni(gSettings[kTrying]).t);
        }
    }
    gNoted = noted.bits;
    gPassed.Read(gPassedText);
    gBlocked = noted;
    gBlocked.Read(gTryingText);
    if (gBlocked.bits) Log("the game closed during the first use of %s: off until \"Try again\" is clicked in the menu", gBlocked.Text().t);
    Keep();
    return gListsRead = true;
}

void WriteLists() {
    IdSet trying;
    trying.bits = gBlocked.bits | gTrying.bits;
    NoteTrying(trying);
    std::snprintf(gPassedText, sizeof gPassedText, "%s", gPassed.Text().t);
    std::snprintf(gTryingText, sizeof gTryingText, "%s", trying.Text().t);
    Keep();
    SettingChanged();
}

// Before the first use ever: in the file at once, so that it is there when the game closes.
void BeginTry(int id) {
    if (gPassed.Has(id) || !gTrying.Add(id)) return;
    WriteLists();
    Detail("FIRST USE of %d is noted in the file", id);
}

void EndTry(int id, bool passed) {
    const bool was = gTrying.Remove(id), now = passed && gPassed.Add(id);
    if (!was && !now) return;
    WriteLists();
    Detail("FIRST USE of %d %s", id, passed ? "passed" : "ended without a result");
}

void CheckProofs(double now) {
    for (int i = gProofCount - 1; i >= 0; --i) {
        const Proof p = gProofs[i];
        if (now - p.at < kPassAfter) continue;
        Drop(gProofs, gProofCount, i);
        if (gTrying.Has(p.id)) EndTry(p.id, p.counts && (p.id < 0 || (gHasBuffs && gBuffs.Active(ItemOf(p.id).slot))));
    }
}

// One item at least has worked by a direct call. Until then a press begins with one Might Seed alone.
bool Proven() { return (gPassed.bits & ~(IdSet::Bit(kSharing) | IdSet::Bit(kLook) | IdSet::Bit(kLookSound))) != 0; }

// ---------- following the hunter ----------
void Follow(double now) {
    const u64 hunter = FindHunter();
    const int stage = ReadStage(hunter, gLoaded);
    QuestNow quest;
    gQuestKnown = ReadQuest(quest);
    if (hunter != gHunter || stage != gStage || !(quest == gQuest)) {
        Detail("STATE stage %d -> %d, quest %d -> %d, phase %d -> %d, state %d -> %d%s", gStage, stage, gQuest.id, quest.id, gQuest.phase,
               quest.phase, gQuest.state, quest.state, hunter == gHunter ? "" : !hunter ? ", the hunter is gone" : ", another hunter");
        const bool begins = quest.Runs() && !gQuest.Runs(), newPlace = stage != gStage || quest.id != gQuest.id || hunter != gHunter || begins;
        if (stage != gStage || hunter != gHunter) gLoadedOnce = false;
        if (begins) gQuestSince = now;
        gStartDue = quest.Runs() && (begins || gStartDue);
        gHunter = hunter;
        gStage = stage;
        gQuest = quest;
        gCalmSince = now;
        gRecentCount = 0;
        if (newPlace) {
            for (auto& u : gUsedHere) u.is = false;
            gEmpty = 0;
            gRepeats = 0;
            gDown = false;
            gBackSince = 0;
            ++gPlaces;
        }
    }
    if (gLoaded && !gLoadedOnce) {
        gLoadedOnce = true;
        gCalmSince = now;
    }
    gHasBuffs = gHunter && ReadBuffs(gHunter, gBuffs);

    float health, x, y, z;
    if (!gHunter || !ReadHealth(gHunter, health)) return;
    const bool down = health <= 0;
    if (down != gDown) {
        Detail("%s, buffs: %s", down ? "FAINT" : "HEALTH is back", BuffText().t);
        gDown = down;
        gRecentCount = 0;
        if (!down) gBackSince = now;
    }
    if (Read(gHunter + 0x160, x) && Read(gHunter + 0x164, y) && Read(gHunter + 0x168, z)) {
        if (!(std::fabs(x - gX) + std::fabs(y - gY) + std::fabs(z - gZ) < 1)) gStillSince = now;       // 1 cm between two frames
        gX = x;
        gY = y;
        gZ = z;
    } else gStillSince = now;
}

// Whether something may be used now.
Refusal Gate(double now) {
    if (gStage >= 0 && !IsField(gStage)) return {No::Place, {"stage %d", gStage}};
    if (!gHunter) return {No::Loading, {"no hunter"}};
    if (!gQuestKnown) return {No::Unreadable, {"the state of the quest is not readable"}};
    if (!gLoaded) return {No::Loading, {"stage %d is loading", gStage}};
    if ((gQuest.phase > 2 && gQuest.phase != 13) || gQuest.state > 2) return {No::Ending, {"phase %d, state %d", gQuest.phase, gQuest.state}};
    if (!gQuest.Runs() && !gQuest.Free()) return {No::Loading, {"a quest is about to begin (phase %d, state %d)", gQuest.phase, gQuest.state}};
    if (now - gCalmSince < kSettle) return {No::Soon, {"only %s s since the last change", Num(now - gCalmSince).t}};
    // after a faint the game may clear the buffs once more
    if (gBackSince > 0 && now - gBackSince < kSettle) return {No::Soon, {"only %s s since the faint", Num(now - gBackSince).t}};
    return Ready(gHunter);
}

// Gate, but the motion of eating this very seed is no hindrance. The game runs the whole use of an item in one function (exe+0x1F7BEE0: effect,
// taking, counting), called once by the motion at the moment of the bite, and the motion never looks at the effects again. The seed is seen after
// that function has ended. Another item that is begun afterwards is waited for as always.
Refusal GateWithSeed(const Seed& seed, double now) {
    const Refusal gate = Gate(now);
    if (gate.kind != No::Busy || InHand(gHunter) != seed.id) return gate;
    const Eating e = ItemActions(gHunter);
    if ((e.upper == -1 || e.upper == seed.eating.upper) && (e.lower == -1 || e.lower == seed.eating.lower)) return {};
    return gate;
}

bool BoxAllowed(Words* why = nullptr) {
    const Words bad = On(kUseItemBox) ? BoxProblem(gQuest) : Words("switched off");
    if (why) *why = bad;
    return !bad.Any();
}

// ---------- the calls. All of them in the game's main thread ----------
u8 CallApply(int id) {
    u8 taken = 0;
    reinterpret_cast<void (*)(u64, i32, i32, float, u8*)>(Exe() + kApply)(gHunter, id, 0, -1.0f, &taken);
    return taken;
}

// Takes one item, from the pouch when it is there, else from the box. Empty when exactly one is gone (or a skill saved it).
Words Pay(int id, bool boxAllowed, Words& how) {
    const Stock before = StockOf(id);
    how = {"pouch %d, box %d", before.pouch, before.box};
    if (before.pouch < 0 || before.box < 0) return {"the pouch or the box is not readable"};
    if (!before.pouch && (!boxAllowed || !before.box)) return {"none is left to take"};
    const bool pouch = before.pouch > 0;
    if (pouch) reinterpret_cast<void (*)(u64, i32, i32)>(Exe() + kUse)(gHunter, id, 1);
    else reinterpret_cast<i32 (*)(i32, i32, i32, i32*)>(Exe() + kGive)(id, -1, 1, nullptr);
    const Stock after = StockOf(id);
    how = pouch ? Words("pouch %d -> %d", before.pouch, after.pouch) : Words("box %d -> %d", before.box, after.box);
    const int gone = pouch ? before.pouch - after.pouch : before.box - after.box;
    const bool otherSame = pouch ? after.box == before.box : after.pouch == before.pouch;
    if (gone == 1 && otherSame) return {};
    const int chance = gone == 0 && otherSame && pouch ? FreeMeal(gHunter) : 0;
    if (chance <= 0) return {"not exactly one was taken (%s)", how.t};
    how.Add(" (saved by a skill, %d %%)", chance);
    return {};
}

// Empty when a powder can be sent now. later = it only has to wait for the one before.
Words ShareProblem(bool& later) {
    u64 c, owner;
    i32 pending;
    later = false;
    if (!Read(gHunter + kController, c) || !c || !Read(c + kControllerOwner, owner) || owner != gHunter)
        return {"the hunter's controller is not as expected"};
    if (!Read(c + kPendingPowder, pending)) return {"the hunter's controller is not readable"};
    later = pending != 0;
    if (later) return {"powder %d is still on its way", pending};
    return {};
}

// Sends a powder to the others. Empty when all went as expected, else why nothing may be used any more. sent = a message went out to the online
// session. Without a session the function only looks at the Palicoes near by and ends before the message is made.
Words Share(int id, bool& sent, Words& how) {
    const u64 c = Get<u64>(gHunter + kController), at = gHunter + kItemNow;
    const auto put = [&](i32 v) { return Write(at, v) && Get<i32>(at) == v; };
    i32 old;
    sent = false;
    if (!Read(at, old)) return {"the item number is not readable"};
    if (!put(id)) {
        put(old);
        return {"the item number cannot be set"};
    }
    reinterpret_cast<void (*)(u64)>(Exe() + kShare)(c);
    const i32 during = Get<i32>(at);
    const bool back = put(old);
    const i32 pending = Get<i32>(c + kPendingPowder);      // it was 0 before; the game writes the item here right after the message
    sent = pending == id;
    how = {"item number %d -> %d -> %d, on its way to other hunters: %d%s", old, during, Get<i32>(at), pending,
           sent ? "" : " (nothing went out, as without an online session)"};
    if (!back) return {"the item number could not be put back"};
    if (during != id) return {"the item number was changed to %d while a powder was sent", during};
    return {};
}

// ---------- the cloud of powder that comes with a seed ----------
constexpr int kPowderSound = 631;
// as in the motion of a powder, at 60 frames per second
constexpr double kFirstSound = (67 - 66) / 60.0, kSecondSound = (99 - 66) / 60.0, kSecondPart = (105 - 66) / 60.0, kCloudTakes = (163 - 66) / 60.0;
constexpr double kCloudTooLate = 0.5, kWatchCloud = 20;

enum class Piece { Smoke, Sound, Glitter };
int EffectOf(Piece piece) { return piece == Piece::Glitter ? 501 : 500; }
Words NameOf(Piece piece) { return piece == Piece::Sound ? Words("sound %d", kPowderSound) : Words("effect %d", EffectOf(piece)); }

struct Cloud { double at; int seed; Piece piece; u64 hunter; int place; };       // one piece that is still to be made or played
Cloud gClouds[64];                              // the next one in front. A seed plans four
int gCloudCount;
Words gLookOff, gSoundOff;                      // why there is no cloud, or no sound with it, in this start of the game
double gNextCloud = -99;                        // two clouds follow each other and are never made at once
struct Made { u64 unit, hunter; int number; double at; };
Made gMade[32];                                 // effects that are there now, only for the log
int gMadeCount;
double gNextLookAtMade;

void LookOff(const Words& why) {
    gCloudCount = 0;
    gLookOff = why;
    Log("no cloud of powder in this game start: %s", why.t);
}
void SoundOff(const Words& why) {
    gSoundOff = why;
    Log("the cloud of powder is without sound %d in this game start: %s", kPowderSound, why.t);
}

// The entry for the smoke or the glitter in the hunter's own list of effects. Each number is there once for every kind of powder, in its colour;
// the mark chooses. Empty = it can be made now, else why not. forGood = it will not become better in this start of the game.
Words FindPowder(bool demon, Piece piece, u64& effects, u64& entry, bool& forGood) {
    const bool second = piece == Piece::Glitter;
    const int number = EffectOf(piece), mark = demon ? 12 : 13, id = (demon ? 5 : 7) + second;
    u8 off;
    forGood = false;
    entry = 0;
    effects = Get<u64>(gHunter + 0xA10);
    if (!effects) return {"the hunter's part for effects is not there"};
    if (Get<u64>(effects) != Exe() + 0x3248D78) return forGood = true, Words("the hunter's part for effects is not as expected");
    if (Get<u64>(effects + 0x30) != gHunter) return {"the part for effects belongs to nobody"};
    if (!(Get<u8>(effects + 0x5C) & 1) || !Read(effects + 0x729C, off) || off) return {"the game shows no effects of the hunter now"};
    const u64 list = Get<u64>(effects + 0x60), manager = Get<u64>(Exe() + 0x51C5D48);
    if (!list || list != Get<u64>(gHunter + 0xE6A8)) return {"the hunter's own list of effects is not in its place"};
    if (Get<u64>(list) != Exe() + 0x3518FD8) return forGood = true, Words("the hunter's list of effects is not as expected");
    if (!manager || Get<u64>(manager) != Exe() + 0x33F85E0) return {"the game's effects are not ready"};
    entry = reinterpret_cast<u64 (*)(u64, u32, u32)>(Exe() + kFindEffect)(list, static_cast<u32>(number), 1u << mark);
    forGood = true;
    if (!entry) return {"the hunter's list has no effect %d", number};
    const i32 kind = Get<i32>(entry + 0x2C), has = Get<i32>(entry + 0x3C);
    const u16 group = Get<u16>(entry + 0x2B2), at = Get<u16>(entry + 0x2B0);
    if (kind != 5 || has != mark || Get<i32>(entry + 0x40) != !second || group != 2500 || at != id)          // 0x40: 1 = the motion keeps it
        return {"effect %d is not as expected (kind %d, mark %d, group %d, number %d)", number, kind, has, group, at};
    forGood = false;
    if (!Get<u64>(entry + 8)) return {"the picture of effect %d is not loaded", number};
    return {};
}

// Empty = the hunter's sounds can be played now, else why not.
Words SoundProblem(float (&place)[4], bool& forGood) {
    const u64 part = Get<u64>(gHunter + 0xA18), box = part + 0x60;
    forGood = false;
    if (!part) return {"the hunter's part for sounds is not there"};
    if (Get<u64>(part) != Exe() + 0x324C3E8 || Get<u64>(box) != Exe() + 0x35138F0)
        return forGood = true, Words("the hunter's part for sounds is not as expected");
    const u32 count = Get<u32>(box + 0x10);
    const u64 lists = Get<u64>(box + 0x20);
    if (count < 1 || count > 64) return {"the hunter's sounds are not loaded (%u lists)", count};
    for (u32 i = 0; i < count; ++i) if (!Readable(Get<u64>(lists + i * 8ull), 16)) return {"the hunter's sounds are not loaded"};
    if (!Get<u64>(Exe() + 0x51C5938) || !Get<u64>(Exe() + 0x51CA0A0)) return {"the game's sound is not ready"};
    for (u64 i = 0; i < 3; ++i) if (!Read(gHunter + 0x240 + i * 4, place[i]) || !std::isfinite(place[i])) return {"the place of the hunter is not known"};
    return {};
}

// By reading only: whether this effect of the hunter is still there. Only for the log.
bool EffectThere(u64 unit, u64 hunter) { return Get<u64>(unit) == Exe() + 0x3498318 && Alive(unit) && Get<u64>(unit + 0x138) == hunter; }

// Something came with a seed, or everything of its kind is active already: once for each seed.
void PlanCloud(double now) {
    if (gJob.by != By::Seed || gJob.cloud) return;
    gJob.cloud = true;
    constexpr const char* kClosed = "the game closed during its first use";
    const char* const no = !On(kPowderLook) ? "switched off" : gLookOff.Any() ? gLookOff.t : gBlocked.Has(kLook) ? kClosed : nullptr;
    if (no) return Detail("POWDER LOOK left out: %s", no);
    const char* const quiet = gSoundOff.Any() ? gSoundOff.t : gBlocked.Has(kLookSound) ? kClosed : nullptr;
    if (quiet) Detail("POWDER LOOK without sound %d: %s", kPowderSound, quiet);
    if (gCloudCount + 4 > static_cast<int>(std::size(gClouds))) return;        // so many seeds cannot be eaten in so short a time
    const double at = std::fmax(now, gNextCloud);
    gNextCloud = at + kCloudTakes;
    const auto plan = [&](double after, Piece piece) { gClouds[gCloudCount++] = {at + after, gJob.seed.id, piece, gHunter, gPlaces}; };
    plan(0, Piece::Smoke);
    if (!quiet) {
        plan(kFirstSound, Piece::Sound);
        plan(kSecondSound, Piece::Sound);
    }
    plan(kSecondPart, Piece::Glitter);
}

const char* CloudProblem(const Cloud& cloud, double now) {
    return gStopWhy.Any() ? "the mod has stopped" : !On(kPowderLook) ? "switched off"
         : !gHunter || gHunter != cloud.hunter ? "the hunter has changed" : gPlaces != cloud.place ? "the place has changed"
         : !gLoaded ? "the stage is loading" : gDown ? "no health left" : now - cloud.at > kCloudTooLate ? "the game stood still" : nullptr;
}

void Prove(int id, double now) {                // its first use passes when nothing happens for a while
    for (int i = 0; i < gProofCount; ++i) if (gProofs[i].id == id) return;
    if (gTrying.Has(id)) Append(gProofs, gProofCount, {id, now, true});
}

// The sound that the motion of a powder plays. Without it everything else stays as it is.
void PlayCloud(const Cloud& cloud, double now) {
    if (gSoundOff.Any()) return;
    const char* const seed = NameOf(ItemOf(cloud.seed));
    float place[4] = {};
    bool forGood;
    const Words no = SoundProblem(place, forGood);
    if (no.Any()) {
        if (forGood) SoundOff(no);
        return Detail("POWDER LOOK with the %s: %s left out, %s", seed, NameOf(cloud.piece).t, no.t);
    }
    BeginTry(kLookSound);
    Detail("PLAYING %s", NameOf(cloud.piece).t);
    const bool played = reinterpret_cast<u8 (*)(u64, const float*, i32)>(Exe() + kPlaySound)(gHunter, place, kPowderSound) == 1;
    Detail("POWDER LOOK with the %s: %s %s at %.0f %.0f %.0f", seed, NameOf(cloud.piece).t, played ? "played" : "NOT played, the hunter has no such sound",
           std::round(place[0]), std::round(place[1]), std::round(place[2]));
    if (played) Prove(kLookSound, now);
    else EndTry(kLookSound, false);
}

// Empty = made.
Words MakeCloud(const Cloud& cloud, double now) {
    const bool demon = cloud.seed == kMightSeed;
    const int number = EffectOf(cloud.piece);
    const char* const powder = NameOf(ItemOf(demon ? kDemonPowder : kHardshellPowder));
    u64 effects, entry;
    bool forGood;
    const Words no = FindPowder(demon, cloud.piece, effects, entry, forGood);
    if (no.Any()) {
        if (forGood) LookOff(no);
        return no;
    }
    BeginTry(kLook);
    Detail("MAKING effect %d of the %s", number, powder);
    const u64 made = reinterpret_cast<u64 (*)(u64, u8, u64, u8)>(Exe() + kHunterEffect)(effects, 0, entry, 0), unit = made ? Get<u64>(made + 0x10) : 0;
    if (!unit) {
        EndTry(kLook, false);
        return {"the game did not make it"};
    }
    Detail("POWDER LOOK with the %s: effect %d of the %s made (group %d, number %d, it %s, his sounds %s)", NameOf(ItemOf(cloud.seed)), number, powder,
           Get<u16>(entry + 0x2B2), Get<u16>(entry + 0x2B0), EffectThere(unit, Get<u64>(effects + 0x30)) ? "belongs to the hunter" : "is not seen",
           Get<u64>(effects + 0x72B0) ? "loaded" : "NOT loaded");
    Prove(kLook, now);
    if (gDetail.load(std::memory_order_relaxed)) Append(gMade, gMadeCount, {unit, gHunter, number, now});
    return {};
}

// A line in the log when an effect is gone, which must happen without any doing.
void WatchClouds(double now) {
    if (!gMadeCount || now < gNextLookAtMade) return;
    gNextLookAtMade = now + 0.1;
    for (int i = gMadeCount - 1; i >= 0; --i) {
        const Made m = gMade[i];
        const bool own = m.hunter == gHunter, there = own && EffectThere(m.unit, m.hunter);
        if (there && now - m.at < kWatchCloud) continue;
        Drop(gMade, gMadeCount, i);
        if (own) Detail("POWDER LOOK: effect %d %s after %s s", m.number, there ? "is STILL there" : "ended by itself", Num(now - m.at).t);
    }
}

void StepClouds(double now) {                   // what is due now, one piece per frame
    WatchClouds(now);
    if (!gCloudCount || now < gClouds[0].at) return;
    const Cloud cloud = gClouds[0];
    Drop(gClouds, gCloudCount, 0);
    const char* const problem = CloudProblem(cloud, now);
    if (!problem && cloud.piece == Piece::Sound) return PlayCloud(cloud, now);          // without the sound the cloud goes on
    const Words no = problem ? Words("%s", problem) : MakeCloud(cloud, now);
    if (!no.Any()) return;
    Words what = NameOf(cloud.piece);
    for (; gCloudCount && gClouds[0].piece != Piece::Smoke; Drop(gClouds, gCloudCount, 0)) what.List(NameOf(gClouds[0].piece).t);    // the rest of it
    Detail("POWDER LOOK with the %s: %s left out, %s", NameOf(ItemOf(cloud.seed)), what.t, no.t);
}

// ---------- a run: one item after the other ----------
// A press or a seed that is not followed. brief: for the screen, null = nothing is shown. press = false: it is about a seed, and a press goes on
// waiting.
void Refuse(const char* brief, const Words& why, double now, bool press = true) {
    if (press) gWantUntil = 0;
    Detail("NOT USED: %s", why.t);
    if (!brief || now - gSaidAt < 2) return;
    gSaidAt = now;
    Chat({"Buffs: %s", brief});
}

bool Prepared(Numbers& n) {
    Words bad = ReadNumbers(n) ? n.Problem() : Words("the numbers of the items are not readable");
    if (!bad.Any()) {
        bad = Missing(gHunter);
        if (bad.Any()) bad.Add(" is not there");
    }
    if (bad.Any()) StopUsing("before the first item", bad);
    return !bad.Any();
}

double gActionsUntil;                           // for the log

// The effect, then the look at the buffs. Empty = exactly as expected. changed = the hunter has the effect.
Words Call(const Item& item, const Numbers& numbers, Buffs& after, bool& changed, double now, bool again) {
    Buffs before;
    changed = false;
    if (!ReadBuffs(gHunter, before)) return {"the buffs are not readable"};
    Detail("CALLING the effect of %d %s", item.id, NameOf(item));
    const u8 answer = CallApply(item.id);
    gActionsUntil = now + 3;
    if (!ReadBuffs(gHunter, after)) {
        changed = true;
        after = before;
        return {"the buffs are not readable after the call"};
    }
    changed = !after.SameOwn(before, item.slot);
    const Words bad = ProblemOf(item, before, after, numbers, again);
    Detail("CALL %d %s: %s | before: %s | after: %s | answer %d, last item %d, action %s", item.id, NameOf(item), bad.Any() ? bad.t : "as expected",
           before.Text().t, after.Text().t, answer, LastUsed(gHunter), ActionText().t);
    gBuffs = after;
    gHasBuffs = true;
    return bad;
}

// One item: effect, check, payment, and a powder for the others. False = nothing more is used.
bool UseItem(const Item& item, const Numbers& numbers, bool share, double now) {
    Buffs after{};
    bool changed;
    BeginTry(item.id);
    Words bad = Call(item, numbers, after, changed, now, gJob.free);
    bool used = gJob.free && !bad.Any();
    if (!gJob.free && changed) {
        Words how;
        Detail("PAYING %d", item.id);
        const Words unpaid = Pay(item.id, BoxAllowed(), how);
        Detail("PAID %d: %s", item.id, unpaid.Any() ? unpaid.t : how.t);
        used = !unpaid.Any();
        if (!bad.Any()) bad = unpaid;
    }
    if (used) gJob.used.Add(item.id);
    if (bad.Any()) {
        EndTry(item.id, false);
        StopUsing(NameOf(item), bad);
        return false;
    }
    if (!gJob.free) gUsedHere[item.slot] = {true, now};          // "use again" takes items, so only what was used up is used again
    if (gJob.by == By::Repeat) ++gRepeats;
    if (!kTimer[item.slot] || after.F(kTimer[item.slot]) > kWipeWithin + 2) Append(gRecent, gRecentCount, {item.slot, now});
    Append(gProofs, gProofCount, {item.id, now, changed});
    if (IsPowder(item)) gLastPowder = now;
    if (!share) return true;

    BeginTry(kSharing);                         // only now, so that the file tells a crash in the effect from one in the sending
    bool sent;
    Words went;
    Detail("SENDING %d", item.id);
    const Words wrong = Share(item.id, sent, went);
    Detail("SENT %d to the others: %s", item.id, wrong.Any() ? wrong.t : went.t);
    if (wrong.Any()) {
        EndTry(kSharing, false);
        StopUsing("sending a powder", wrong);
        return false;
    }
    for (int i = gProofCount - 1; i >= 0; --i) if (gProofs[i].id == kSharing && !gProofs[i].counts) Drop(gProofs, gProofCount, i);
    Append(gProofs, gProofCount, {kSharing, now, sent});         // the newer one ends the first try
    return true;
}

// The item to use for a place, or null. later = look again in the next frames.
const Item* ChooseItem(Slot slot, double now, bool& later, bool& share) {
    Job& job = gJob;
    const Choice chosen = ChosenFor(slot);
    const bool box = BoxAllowed();
    bool active = false, allBlocked = true;
    later = share = false;
    for (int i = 0; i < chosen.count; ++i) {
        const Item& item = *chosen.item[i];
        // what comes with a seed and costs nothing: a drink has no time, but a powder starts again
        const Words why = job.free && IsPowder(item) ? Words() : SkipOf(item, gBuffs);
        if (why.Any()) {                        // the weaker one does not help then either
            active = true;
            Detail("SKIP %s: %s", NameOf(item), why.t);
            break;
        }
        if (gBlocked.Has(item.id)) {
            Detail("SKIP %s: the game closed during its first use", NameOf(item));
            if (!job.note) job.note = "see the settings";
            continue;
        }
        allBlocked = false;
        const Stock stock = job.free ? Stock{1, 0} : StockOf(item.id);
        if (stock.pouch <= 0 && (!box || stock.box <= 0)) {
            Detail("SKIP %s: none left (pouch %d, box %d%s)", NameOf(item), stock.pouch, stock.box, box ? "" : ", not used");
            continue;
        }
        if (!IsPowder(item)) return &item;
        if (now - gLastPowder < (job.by == By::Seed ? kBetweenPowdersWithSeed : kBetweenPowders)) {
            later = true;
            return nullptr;
        }
        if (gShareOff.Any() || gBlocked.Has(kSharing)) return &item;
        Words how;
        if (!gPassed.Has(kSharing) && !Alone(gHunter, how)) {
            constexpr const char* kFirst = "the first powder must be sent alone in an online session";
            if (job.free) {
                Detail("%s only for the own hunter: %s (%s)", NameOf(item), kFirst, how.t);
                return &item;
            }
            Detail("SKIP %s: %s (%s)", NameOf(item), kFirst, how.t);
            job.note = "first powder: be alone in an online session";
            return nullptr;
        }
        const Words no = ShareProblem(later);
        if (later) return nullptr;
        if (no.Any()) {
            gShareOff = no;
            Log("powders work only for the own hunter from now on: %s", no.t);
            return &item;
        }
        share = true;
        return &item;
    }
    if (active) ++job.active;
    else if (chosen.count) {
        gEmpty |= 1u << slot;
        if (!allBlocked) job.none.List(NameOf(*chosen.item[chosen.count - 1]));
    }
    return nullptr;
}

void Finish(const Job& job) {
    const Words used = NamesOf(job.used);
    Detail("DONE by %s: used [%s], active already %d, none left [%s]%s%s", kByName[static_cast<int>(job.by)], used.t, job.active, job.none.t,
           job.note ? ", " : "", job.note ? job.note : "");
    if (job.by == By::Repeat && gRepeats >= kMostRepeats) Detail("no more repeats in this quest (%d)", gRepeats);
    // by itself: only a line when something was used
    if (!used.Any() && (job.by == By::Start || job.by == By::Repeat || gStopWhy.Any())) return;
    Words parts;
    const auto part = [&](const char* a, const char* b = "") { parts.Add("%s%s%s", parts.Any() ? "; " : "", a, b); };
    if (used.Any()) part(job.by == By::Seed ? "with the seed: " : "used ", used.t);
    else if (job.active > 0 && !job.none.Any() && !job.note) part("all active");
    if (job.none.Any()) part("none left: ", job.none.t);
    if (job.note) part(job.note);
    Chat({"Buffs: %s", parts.t});
}

void EndRun(const char* brokenOff, double now) {
    gHasJob = false;
    if (brokenOff) {
        Detail("BROKEN OFF: %s; not used: %s", brokenOff, gJob.left.Text().t);
        if (!gJob.note) gJob.note = "broken off";
    } else if (gJob.active > 0) PlanCloud(now);        // nothing new came, but the seed did its work before
    Finish(gJob);
}

void StepJob(double now) {
    Job& job = gJob;
    const bool seed = job.by == By::Seed;
    if (now < job.next) return;
    if (gHunter != job.hunter) return EndRun("the hunter has changed", now);
    if (seed && gPlaces != job.seed.place) return EndRun("the place has changed", now);
    const Refusal gate = seed ? GateWithSeed(job.seed, now) : Gate(now);
    if (!gate.Fine()) {
        if (job.waitsSince == 0) {
            job.waitsSince = now;
            Detail("WAITS: %s", gate.log.t);
        }
        const bool over = seed ? gate.Hopeless() || gDown : !gate.Short() || gate.kind == No::Soon;
        if (over || now - job.waitsSince > 8) EndRun(gate.log.t, now);
        return;
    }
    Numbers numbers;
    const Words bad = ReadNumbers(numbers) ? numbers.Problem() : Words("the numbers of the items are not readable");
    if (bad.Any()) return StopUsing("a run", bad);
    bool waits = false;
    const SlotList all = job.left;
    for (int i = 0; i < all.count; ++i) {
        bool later, share;
        const Item* const item = ChooseItem(all.slot[i], now, later, share);
        if (later) {
            waits = true;
            continue;
        }
        job.left.Remove(all.slot[i]);
        if (!item) continue;
        if (!UseItem(*item, numbers, share, now)) return Finish(job);
        PlanCloud(now);
        job.next = seed ? now : now + kBetweenItems;       // with a seed: one per frame, so all within a tenth of a second
        job.waitsSince = 0;
        if (job.left.count) return;
        break;
    }
    if (!waits) return EndRun(nullptr, now);
    if (job.waitsSince == 0) job.waitsSince = now;
    else if (now - job.waitsSince > 8) EndRun("a powder was still on its way", now);
}

void Begin(By by, const SlotList& slots, double now, const Seed* seed = nullptr) {
    if (!slots.count) {
        const Words why = seed ? Words("nothing is chosen that comes with the %s", NameOf(ItemOf(seed->id))) : Words("no item is chosen");
        return Refuse(by == By::Key ? "nothing is chosen" : nullptr, why, now, !seed);
    }
    Numbers numbers;
    if (!Prepared(numbers)) return;
    ++gRuns;
    Words whyNot, company;
    const bool box = BoxAllowed(&whyNot), free = seed && !On(kUseUpOthers);
    Alone(gHunter, company);
    Detail("RUN %d by %s%s: %s; item box %s%s; %s; numbers of the game: %s; Free Meal %d %%", gRuns, kByName[static_cast<int>(by)],
           free ? ", nothing is used up" : "", slots.Text().t, box ? "used" : "not used: ", whyNot.t, company.t, numbers.Text().t, FreeMeal(gHunter));
    gJob = {};
    gJob.by = by;
    gJob.hunter = gHunter;
    gJob.left = slots;
    gJob.next = now;
    gJob.free = free;
    if (seed) gJob.seed = *seed;
    gHasJob = true;
    StepJob(now);
}

// ---------- the first use ever: one Might Seed, alone, taken when its time is seen to run down ----------
void TryFirst(double now, bool pressed) {
    const Item& item = ItemOf(kMightSeed);
    const Stock stock = StockOf(kMightSeed);
    const Words busy = SkipOf(item, gBuffs);
    Words whyNot, how;
    const bool box = BoxAllowed(&whyNot);
    if (gBlocked.Has(kMightSeed)) return Refuse("off, see the settings", {"the game closed during the first use before"}, now);
    if (!Alone(gHunter, how)) return Refuse("the first use must be alone", {"the first use must be alone: %s", how.t}, now);
    if (busy.Any())
        return Refuse("first wait until the Might Seed ends", {"the first use needs the place of the Might Seed, which is %s", busy.t}, now);
    if (stock.pouch < 0 || stock.box < 0) return Refuse("off, see the settings", {"the pouch or the box is not readable"}, now);
    if (!stock.pouch && (!box || !stock.box))
        return Refuse("the first use needs a Might Seed", {"the first use needs one Might Seed (pouch %d, box %d%s%s)", stock.pouch, stock.box,
                                                           box ? "" : ", not used: ", whyNot.t}, now);
    if (now - gStillSince < 1) {
        if (now >= gWantUntil) Refuse("stand still for the first use", {"the hunter did not stand still for a second"}, now);
        else if (pressed) {
            Detail("WAITS until the hunter stands still");
            Chat({"Buffs: stand still for the first use"});
        }
        return;
    }
    gWantUntil = 0;
    Numbers numbers;
    if (!Prepared(numbers)) return;
    BeginTry(kMightSeed);
    Buffs after{};
    bool changed;
    const Words bad = Call(item, numbers, after, changed, now, false);
    if (!changed) {                             // nothing to pay
        StopUsing("the effect of the first Might Seed", bad);
        return EndTry(kMightSeed, false);
    }
    gFirst = {now, gHunter, gStage, after.F(0x6A0), false, false, bad};
    gHasFirst = true;
}

void StepFirst(double now) {
    First& f = gFirst;
    const double past = now - f.at;
    if (gHunter != f.hunter || gStage != f.stage || gDown || !gHasBuffs || gBuffs.F(0x6A0) <= 0) f.broken = true;
    else if (f.time > 0 && gBuffs.Byte(PillMark(kMight))) f.broken = true;                 // a pill eaten by hand has taken its place
    if (past < kProofAfter) return;
    // Does the time run down as the clock does? Looked at only once.
    if (!f.bad.Any() && !f.broken && f.time > 0) {
        const float ran = f.time - gBuffs.F(0x6A0);
        Detail("FIRST USE: after %s s the Might Seed has run %s s; buffs: %s, action %s", Num(past).t, Num(ran).t, gBuffs.Text().t, ActionText().t);
        if (!(ran > past * 0.5 && ran < past * 1.5)) f.bad = {"the Might Seed ran %s s in %s s", Num(ran).t, Num(past).t};
        f.time = 0;
    }
    // The seed is paid in any case. That can wait for the end of a loading, a cutscene or another item.
    const No no = gHunter && gLoaded ? Ready(gHunter).kind : No::Loading;
    const bool can = no != No::Loading && no != No::Saving && no != No::Busy && no != No::Cutscene && no != No::Unreadable;
    if (!can && past < 120) return;
    const Stock stock = StockOf(kMightSeed);
    const bool lastEaten = can && f.eaten && !stock.pouch && (!stock.box || !BoxAllowed());      // the last one was eaten meanwhile: no malfunction
    Words unpaid, how("nothing, the last one was eaten by hand meanwhile");
    if (!can) unpaid = {"the game was never ready for it"};
    else if (!lastEaten) {
        Detail("PAYING %d", kMightSeed);
        unpaid = gHunter != f.hunter ? Words("another hunter is there") : Missing(gHunter);
        if (!unpaid.Any()) unpaid = Pay(kMightSeed, BoxAllowed(), how);
    }
    if (!unpaid.Any()) Detail("PAID %d: %s", kMightSeed, how.t);
    gHasFirst = false;
    if (unpaid.Any()) StopUsing("taking the first Might Seed", unpaid);
    else if (f.bad.Any()) StopUsing("the first Might Seed", f.bad);
    else if (f.broken) Refuse("broken off, press again", {"the first use was broken off (faint, loading, another hunter or a pill)"}, now);
    EndTry(kMightSeed, !unpaid.Any() && !f.bad.Any() && !f.broken);
    if (!gPassed.Has(kMightSeed)) return;
    gUsedHere[kMight] = {true, f.at};
    Chat({"Buffs: the first Might Seed worked, press again for all"});
}

// ---------- the start of a run ----------
void Want(double now) {
    Detail("PRESS in stage %d, quest %d phase %d state %d, buffs: %s, action %s%s", gStage, gQuest.id, gQuest.phase, gQuest.state, BuffText().t,
           ActionText().t, gSeedCount || gHasJob ? "; the seed goes first" : "");
    gWantUntil = now + kSettle + 2;
    gEmpty = 0;
}

void TryStart(double now, bool pressed) {
    const Refusal gate = Gate(now);
    if (gate.Fine()) {
        if (!Proven()) return TryFirst(now, pressed);
        gWantUntil = 0;
        return Begin(By::Key, AllChosen(), now);
    }
    const char* const brief = ReasonOf(gate.kind).brief;
    if (!gate.Short() || now >= gWantUntil) return Refuse(brief, gate.log, now);
    if (!pressed) return;
    Detail("WAITS: %s", gate.log.t);
    if (brief) Chat({"Buffs: %s", brief});
}

void StartByItself(double now) {
    const Refusal gate = Gate(now);
    if (gStartDue && now - gQuestSince > 60) gStartDue = false;        // switched on in the middle of a quest: not any more
    if (!gate.Fine() || !Proven()) return;
    if (gStartDue) {
        gStartDue = false;
        if (On(kAtQuestStart)) return Begin(By::Start, AllChosen(), now);
    }
    if (!On(kRepeat) || gRepeats >= kMostRepeats) return;
    const SlotList all = AllChosen();
    SlotList ended;
    for (int i = 0; i < all.count; ++i) {
        const Slot s = all.slot[i];
        if (gUsedHere[s].is && now - gUsedHere[s].at > kWipeWithin && !(gEmpty & 1u << s) && !gBuffs.Active(s)) ended.Add(s);
    }
    if (ended.count) Begin(By::Repeat, ended, now);
}

// ---------- a seed that was eaten in the game's own way: what is chosen of the same kind (attack or defence) comes with it ----------
// how it was at the end of the frame before, after everything this mod did itself: so only the game's own changes are ever seen
struct { double at = -99; int place = -1; float might = 0, adamant = 0; SeedCount seeds; } gWas;

void Remember(double now) {
    if (gHasBuffs) gWas = {now, gPlaces, gBuffs.F(0x6A0), gBuffs.F(0x6B0), SeedsInPouch()};
    else gWas.at = -99;
}

void LookFor(int seed, float before, int pouchBefore, double now) {
    const float time = gBuffs.F(kTimer[ItemOf(seed).slot]);
    if (!(time > before + 0.5f)) return;                                       // nearly always
    const SeedCount pouch = SeedsInPouch();
    const int pouchNow = seed == kMightSeed ? pouch.might : pouch.adamant, hand = InHand(gHunter), last = LastUsed(gHunter);
    const Eating eating = ItemActions(gHunter);
    Numbers numbers;
    const Words no = NotEaten(seed, before, gBuffs, pouchBefore, pouchNow, hand, last, eating.Any(), ReadNumbers(numbers) ? &numbers : nullptr);
    Detail("%s: %s%s%s | time %s -> %s s, pouch %d -> %d, in the hand %d, last effect %d, action %s; buffs: %s",
           no.Any() ? "NOT an eaten seed" : "SEED eaten", NameOf(ItemOf(seed)), no.Any() ? ", " : "", no.t, Num(before).t, Num(time).t, pouchBefore,
           pouchNow, hand, last, ActionText().t, BuffText().t);
    if (no.Any()) return;
    for (int i = gSeedCount - 1; i >= 0; --i) if (gSeeds[i].id == seed) Drop(gSeeds, gSeedCount, i);
    gSeeds[gSeedCount++] = {seed, gPlaces, now, eating, false};
    if (seed != kMightSeed || !gHasFirst) return;
    gFirst.eaten = true;
    if (gFirst.time > 0) {                      // the game has set the time again: the look at the clock begins anew
        gFirst.at = now;
        gFirst.time = time;
    }
}

void LookForSeed(double now) {
    if (!gHasBuffs || !On(kEnabled) || gWas.place != gPlaces || now - gWas.at > 1) return;
    LookFor(kMightSeed, gWas.might, gWas.seeds.might, now);
    LookFor(kAdamantSeed, gWas.adamant, gWas.seeds.adamant, now);
}

void StepSeed(double now) {
    if (now <= gSeeds[0].at) return;            // from the next frame on: the game's own update of the seed is over
    const Seed seed = gSeeds[0];
    const Refusal gate = GateWithSeed(seed, now);
    const char* const lost = gPlaces != seed.place ? "the place has changed" : gDown ? "no health left"
                           : !gHasBuffs || !(gBuffs.F(kTimer[ItemOf(seed.id).slot]) > 0) ? "the seed has ended" : nullptr;
    if (!lost && !gate.Fine() && !gate.Hopeless() && now - seed.at < kSeedKept) {
        if (!seed.said) Detail("WAITS with the seed: %s", gate.log.t);
        gSeeds[0].said = true;
        return;
    }
    Drop(gSeeds, gSeedCount, 0);
    if (!lost && gate.Fine()) return Begin(By::Seed, ChosenWith(seed.id), now, &seed);
    const char* const brief = gate.kind == No::Soon ? nullptr : ReasonOf(gate.kind).brief;
    Refuse(Words("nothing came with the seed: %s", lost ? lost : brief ? brief : "not possible now").t,
           lost ? Words("%s", lost) : Words("%s, %s s after the seed", gate.log.t, Num(now - seed.at).t), now, false);
}

// ---------- afterwards ----------
// A buff that is gone seconds after its item was used, without a faint: the game cleared it, and using more would waste items.
void WatchWipes(double now) {
    for (int i = gRecentCount - 1; i >= 0; --i) {
        const Recent r = gRecent[i];
        if (now - r.at > kWipeWithin) {
            Drop(gRecent, gRecentCount, i);
            continue;
        }
        if (!gHasBuffs || !gLoaded || gBuffs.Active(r.slot)) continue;
        gRecentCount = 0;
        return StopUsing("after a use", {"the game cleared %s %s s after it was used", kSlotName[r.slot], Num(now - r.at).t});
    }
}

void WatchLog(double now) {
    static Words actionSeen;
    static u32 activeSeen;
    static double nextLine;
    if (!gDetail.load(std::memory_order_relaxed) || !gHunter) return;
    if (now < gActionsUntil) {
        const Words a = ActionText();
        if (std::strcmp(a.t, actionSeen.t) != 0) Detail("ACTION %s", a.t);
        actionSeen = a;
    }
    if (!gHasBuffs) return;
    u32 active = 0;
    for (Slot s : kOrder) if (gBuffs.Active(s)) active |= 1u << s;
    if (active == activeSeen && (!active || now < nextLine)) return;
    Detail("BUFFS%s: %s", active == activeSeen ? "" : " changed", gBuffs.Text().t);
    activeSeen = active;
    nextLine = now + 30;
}

// ---------- the key ----------
// The keys of the other mods of this author (F5 to F12, Insert, Delete, PageDown, Home, End, Pause, XButton2) cannot be used, nor two keys together.
bool KeyFits(int k) {
    return k == VK_PRIOR || k == VK_SCROLL || k == VK_XBUTTON1 || (k >= VK_NUMPAD0 && k <= VK_NUMPAD9) || (k >= VK_F1 && k <= VK_F4) ||
           (k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9');
}
int gKey, gKeySeen;                             // gKey: the virtual key, 0 = none; gKeySeen: the setting it was made from
bool gKeyWasDown = true;                        // a key that is already held when the game starts is no press
double gMenuKeyAt = -99;                        // when the menu last waited for a key

void UseKey() {
    char name[48];
    gKeySeen = gSettings[kKey].I();
    gKey = KeyFits(gKeySeen) ? gKeySeen : 0;
    gKeyWasDown = true;
    KeyName(gKeySeen, name, sizeof name);
    if (gKeySeen && !gKey) Log("the key \"%s\" cannot be used; choose another one in the menu", name);
}

// The menu takes any key. As in the C# version, one that cannot be used leaves the old one, and Backspace means none. The news of the key can come
// a moment after the menu has stopped waiting. A key in the ini file stays as it is, and the menu says when it cannot be used.
void TakeKeyOfMenu() {
    if (!MenuTakesKey() && Seconds() - gMenuKeyAt > 1) return;
    double& value = gSettings[kKey].value;
    const int key = gSettings[kKey].I(), now = key == VK_BACK ? 0 : !key || KeyFits(key) ? key : gKeySeen;
    char name[48];
    KeyName(now, name, sizeof name);
    Detail("the key is %s %s", now == gKeySeen ? "still" : "now", name);
    if (now == key) return;
    value = now;
    SettingChanged();
}

bool KeyHeld(int key) {
    const auto held = [](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; };
    if (!key || !held(key) || held(VK_CONTROL) || held(VK_MENU)) return false;             // with Ctrl or Alt it means something else
    const HWND window = GetForegroundWindow();
    DWORD process = 0;
    if (window) GetWindowThreadProcessId(window, &process);
    return process == GetCurrentProcessId();
}

bool Pressed() {                                // true in the frame in which the key goes down
    if (MenuTakesKey()) {
        gMenuKeyAt = Seconds();
        gKeyWasDown = true;
        return false;
    }
    const bool down = KeyHeld(gKey), pressed = down && !gKeyWasDown;
    gKeyWasDown = down;
    return pressed && On(kEnabled);
}

// ---------- every frame ----------
void Step(double now) {
    if (gTryAgain) {
        gTryAgain = false;
        gBlocked = {};
        WriteLists();
        Detail("TRY AGAIN was clicked");
    }
    const bool pressed = Pressed();
    Follow(now);
    LookForSeed(now);
    WatchLog(now);
    WatchWipes(now);
    CheckProofs(now);
    if (gHasFirst) StepFirst(now);
    else if (gStopWhy.Any() || !On(kEnabled)) {
        if (pressed || gSeedCount) {
            gSeedCount = 0;
            Refuse("stopped, see the settings", {"stopped: %s", gStopWhy.t}, now);
        }
    } else if (gHasJob) {                       // a seed brings only its own kind, so a press meanwhile is kept and comes after it
        if (pressed && gJob.by == By::Seed) Want(now);
        else if (pressed) Detail("PRESS during a run: nothing more");          // it uses everything anyway
        StepJob(now);
    } else if (gSeedCount) {
        if (pressed) Want(now);
        StepSeed(now);
    } else {
        if (pressed) Want(now);
        if (gWantUntil > 0) TryStart(now, pressed);
        else if (now >= gNextSecondLook) {
            gNextSecondLook = now + 1;
            StartByItself(now);
        }
    }
    StepClouds(now);
    Remember(now);
}

No gGateNow = No::Loading;                      // for the menu, looked at once per second

void Forget(const char* why) {                  // switched off, or the C# version has come: end what is running
    if (gHasJob) Detail("BROKEN OFF: %s", why);
    gHasJob = false;
    gSeedCount = 0;
    gCloudCount = 0;
    gWantUntil = 0;
}

void Tick() {
    static bool wasOn = true;
    static double nextLook, nextSecond;
    const double now = Seconds();
    if (now >= nextLook) {
        nextLook = now + 0.25;
        if (On(kEnabled) != wasOn) {
            wasOn = !wasOn;
            Detail("the mod was turned %s", wasOn ? "on" : "off");
            if (!wasOn) Forget("the mod was turned off");
        }
    }
    if (now >= nextSecond) {
        nextSecond = now + 1;
        gGateNow = gStopWhy.Any() ? No::None : Gate(now).kind;
    }
    Step(now);
    // The menu says that the mod is stopped, but not before the first uses have ended: Stop() must still be able to clear their marks.
    if (gStopWhy.Any() && !gHasFirst && !gProofCount) StopWorking(gStopWhy.t);
}

void OffTick() {                                // stopped by StopUsing: a press still says so, and the log goes on
    if (!gOffReason.Any()) Tick();
}

// ---------- the page in the menu ----------
void Status(char* to, int size, bool ja) {
    const auto say = [&](const char* en, const char* j, const char* more = "") {
        std::snprintf(to, static_cast<std::size_t>(size), "%s%s", ja ? j : en, more);
    };
    char key[48];
    KeyName(gSettings[kKey].I(), key, sizeof key);
    if (gOffReason.Any()) return say(LWY_WARN "Off until the game is restarted: ", LWY_WARN "ゲームを起動し直すまで止まっています：", gOffReason.t);
    if (!On(kEnabled)) return say("Off.", "切ってあります。");
    if (gStopWhy.Any()) return say(LWY_WARN "Stopped until the game is restarted: ", LWY_WARN "ゲームを起動し直すまで止まっています：", gStopWhy.t);
    if (gKeySeen && !gKey)
        return say(LWY_WARN "This key cannot be used, choose another one: ", LWY_WARN "このキーは使えません。ほかのキーを選んでください：", key);
    if (gKey && !Proven() && gBlocked.Has(kMightSeed))
        return say(LWY_WARN "Off: the game closed during the first use.", LWY_WARN "初めて使ったときにゲームが閉じたので、止めてあります。");
    if (gGateNow != No::None) return say(ReasonOf(gGateNow).en, ReasonOf(gGateNow).ja);
    if (!gKey) return say("Ready.", "使えます。");
    const char* const format = Proven() ? (ja ? "使えます。%s で、まだ効いていない物を使います。" : "Ready. %s uses what is not active yet.")
                             : ja ? "使えます。キーの初回は、1 人で、立ち止まって %s を 1 回押します。怪力の種を 1 つ使います。"
                                  : "Ready. First use of the key: press %s once, alone and standing still. It takes one Might Seed.";
    std::snprintf(to, static_cast<std::size_t>(size), format, key);
}

void DrawBlocked(const Ui& ui) {                // only when the game closed right after the first use of something
    if (!gBlocked.bits) return;
    Words what;
    for (int id : kIds)
        if (gBlocked.Has(id))
            what.List(id == kSharing     ? ui.ja ? "粉塵を仲間へ送ること" : "powders for others"
                      : id == kLook      ? ui.ja ? "舞う粉" : "the powder cloud"
                      : id == kLookSound ? ui.ja ? "粉の音" : "the sound of the powder"
                                         : NameOf(ItemOf(id), ui.ja));
    ui.warn(Words("%s%s", ui.ja ? "初めて使った直後にゲームが閉じた物：" : "The game closed right after the first use of: ", what.t).t);
    if (ui.button("again", ui.ja ? "もう一度試す" : "Try again", !gOffReason.Any())) gTryAgain = true;
}

void DrawPowders(const Ui& ui) {
    if (gShareOff.Any()) ui.warn(ui.ja ? "粉塵は自分にだけ効きます。" : "Powders work only for you.");
    else if (Proven() && !gPassed.Has(kSharing) && !gBlocked.Has(kSharing))
        ui.note(ui.ja ? "粉塵が仲間に届くのは、オンラインの集会所に 1 人でいるときに、一度使ったあとからです。"
                      : "Powders reach the others after one was used while you were alone in an online session.");
}

void DrawLook(const Ui& ui) {                   // below its box
    if (!On(kPowderLook)) return;
    if (gLookOff.Any()) ui.warn(ui.ja ? "ゲームを起動し直すまで、粉は出ません。" : "The powder cloud does not work in this game start.");
    else if (gSoundOff.Any())
        ui.warn(ui.ja ? "ゲームを起動し直すまで、粉の音の一部は出ません。" : "A part of the powder's sound does not work in this game start.");
}

// ---------- start, changes, stop ----------
void Changed() {
    // The two lists only change in this mod. A file that was saved while the game runs, perhaps an older one without them, does not count for them.
    if (gListsRead && (std::strcmp(gPassedText, gKeptPassed) != 0 || std::strcmp(gTryingText, gKeptTrying) != 0)) {
        std::memcpy(gPassedText, gKeptPassed, sizeof gKeptPassed);
        std::memcpy(gTryingText, gKeptTrying, sizeof gKeptTrying);
        SettingChanged();
    }
    static bool known, was[kSettingCount];
    static constexpr int kPairs[][2] = {{kMightSeedOn, kMightPillOn}, {kAdamantSeedOn, kAdamantPillOn}};     // a seed or a pill: the newer tick wins
    for (const auto& [a, b] : kPairs) {
        const int old = On(a) && On(b) && known ? (was[a] && !was[b] ? a : was[b] && !was[a] ? b : 0) : 0;
        if (old) {
            gSettings[old].value = 0;
            SettingChanged();
        }
        was[a] = On(a);
        was[b] = On(b);
    }
    known = true;
    if (gSettings[kKey].I() != gKeySeen) TakeKeyOfMenu();
    if (gSettings[kKey].I() != gKeySeen) UseKey();
}

bool Start() {
    if (ReadLists()) gOffReason = CodeProblem(kCode);
    else gOffReason = {"its settings file cannot be read (it is left as it is)"};
    if (gOffReason.Any()) {
        Log("does nothing in this game start: %s", gOffReason.t);
        return false;
    }
    gShareOff = CodeProblem(kShareCode);
    if (gShareOff.Any()) Log("powders work only for the own hunter: %s", gShareOff.t);
    if (const Words bad = CodeProblem(kLookCode); bad.Any()) LookOff(bad);
    if (const Words bad = CodeProblem(kLookSoundCode); bad.Any()) SoundOff(bad);
    return true;
}

// The C# version of this mod has appeared. Nothing was changed that must be put back.
void Stop() {
    Forget("the C# version is there");
    if (gHasFirst) Detail("the first Might Seed was not taken: the C# version is there");
    gHasFirst = false;
    if (!gTrying.bits) return;
    gTrying = {};                               // no sign of a crash
    WriteLists();
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Eat a seed: the ticked effects of the same kind come with it.",
    .aboutJa = "種を食べると、チェックした、同じ系列の効果がいっしょに付きます。",
    .settings = gSettings, .settingCount = kSettingCount,
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .offTick = OffTick, .changedWhileOff = true};
