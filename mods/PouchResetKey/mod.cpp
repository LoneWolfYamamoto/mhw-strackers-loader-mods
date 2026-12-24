// Pouch Reset Key (PouchResetKey), the version for Stracker's Loader.
//
// One key (PageDown) puts the item pouch and the ammo pouch back to what they held when the hunter set out: what is too much goes to the item
// box, what was used up is taken from the box. Counts are per item over the whole pouch. Supply items and the items that the game always keeps
// in the pouch are left alone. Ctrl + the key remembers the pouch as it is now instead. Three more things use the same checks:
//   - materials: when the material pouch is nearly full, or when Pickup All asks, its materials go to the box, as the game does it itself at the
//     end of a quest;
//   - the reset in town (off at first): the same reset by itself after coming home;
//   - room for pickups (off at first): what was picked up in this outing goes to the box before the item pouch is full.
// The first and the last of them stop when a quest has failed, was given up or left, or its results begin. They go on when the hunter stays in the
// same stage after a quest that reached its goal and the stage has been loaded again.
//
// How items are kept safe:
//   - The save data are checked before every use (save slot, size of the class, every slot of both pouches and both sections of the box).
//   - A reset is worked out on a copy. It is only written when no item was lost or made on the copy, and read back afterwards. When something
//     could not be written, everything is put back. Only id and count of a slot are written, all within one call in the game's main thread.
//   - Materials are moved with the game's own function (exe+0x18951E0), first into the box, then out of the pouch by what the box took. The
//     counts are read after every step. When they do not fit, the difference is put right in the box, and no more is sent until a restart.
//   - Nothing is done while the game saves, and not in quests that hand out a pouch of their own: the game puts the hunter's own pouch back
//     after those, so items stored meanwhile would be doubled and items taken from the box would be lost.
//
// An "outing" begins when the stage changes from a town (or a room) to a field or an arena. The pouch does not change in the loading screen,
// so its contents are remembered there, two seconds after the stage number changed.
#include "../../base/lwy_game.h"
#include "../../base/lwy_links.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>

namespace {

using namespace lwy;
using i32 = std::int32_t;
using u32 = std::uint32_t;
using i64 = std::int64_t;
using u64 = std::uint64_t;

// ---------- settings ----------
char gFieldText[1024] = "101, 102, 103, 104, 105, 106, 107, 108, 109, 203, 403, 405, 406, 409, 411, 412, 413, 415, 416, 417";
char gArenaText[1024] = "201, 202";
char gBlockedText[1024] = "3000-3999, 63000-63999";
char gFromText[1024] = "101, 102, 103, 104, 105, 106, 107, 108, 109, 201, 202, 203, 403, 405, 406, 409, 412, 413, 415, 416, 417";
char gTownText[1024] = "301, 302, 303, 305, 306";
char gKeepText[1024] = "494";
char gSayDone[384] = "[Pouch] Back to the starting contents: {stored} kinds to the box, {taken} kinds from the box.";
char gSayShort[384] = " {short} kinds could not be refilled (box short or no free pouch slot).";
char gSayKept[384] = " {kept} kinds did not fit in the box and stay in the pouch.";
char gSaySame[384] = "[Pouch] The pouch already holds the starting contents.";
char gSayRemembered[384] = "[Pouch] Remembered the current contents. The key now puts the pouch back to these.";
char gSayNotYet[384] = "[Pouch] The starting contents are not remembered yet. Wait a moment and press again.";
char gSayNotHere[384] = "[Pouch] Does not work here (only in quest and expedition areas).";
char gSayNotNow[384] = "[Pouch] Does not work now ({why}).";
char gSayHome[384] = "[Pouch] Back home, pouch put back: {stored} kinds to the box, {taken} kinds from the box.";
char gSayHomeNot[384] = "[Pouch] Back home, the pouch was NOT put back ({why}). Apply an item loadout if you need to.";
char gSayHomeNotOut[384] = "[Pouch] The pouch was NOT put back after the last outing ({why}); this outing starts from it. "
                           "After applying an item loadout, press Ctrl+{key} to remember it.";
char gSayRoom[384] = "[Pouch] Room for more: {kinds} kinds of picked-up items to the box.";
char gSayMaterials[384] = "[Pouch] Materials to the box: {kinds} kinds.";

enum HomeChat { kWhenChanged, kOnlyProblems, kNever };
constexpr const char* kHomeChatEn[] = {"When something moved or it was not done", "Only for problems", "Never", nullptr};
constexpr const char* kHomeChatJa[] = {"動いた物があるか、戻せなかったとき", "足りない・入らない・戻せないときだけ", "出さない", nullptr};

// A choice under "Advanced". The menu of the C# version does not show these, so its "Reset to default" leaves them as they are
constexpr std::uint32_t kMore = kAdvanced | kKeep;

#define TEXT_SETTING(part, name, buffer, english, help) \
    {.section = part, .key = name, .kind = Kind::Text, .flags = kIniOnly, .en = english, .helpEn = help, .text = buffer, .textSize = sizeof buffer}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "Key", .kind = Kind::Key, .flags = kMore | kOneKey, .value = VK_NEXT, .en = "Key", .ja = "キー",
     .helpEn = "One key alone: Ctrl + this key remembers what you carry now. It also works while the chat or a menu of the game is open, so do not "
               "take a key you type with.",
     .helpJa = "ほかのキーと組み合わせず、1 つだけ選びます（Ctrl と一緒に押すと、いまの中身を覚えます）。チャットやゲームのメニューが開いている間も効くので、"
               "文字を打つキーは避けてください。"},
    {.section = "Settings", .key = "Refill", .flags = kMore, .value = 1, .en = "Refill used-up items", .ja = "減った物を補う",
     .helpEn = "Takes used-up items back from the item box, up to the count at the start.", .helpJa = "使った分を、出発したときの数までアイテムボックスから補います。"},
    {.section = "Settings", .key = "SendExtras", .flags = kMore, .value = 1, .en = "Send extra counts too", .ja = "増えた分も送る",
     .helpEn = "Sends counts above the start to the item box. Items that were not there at the start always go.",
     .helpJa = "出発したときより増えた分もアイテムボックスへ送ります。出発したときに持っていなかった物は、切でも送ります。"},
    {.section = "Settings", .key = "Ammo", .flags = kMore, .value = 1, .en = "Ammo and coatings too", .ja = "弾とビンも戻す",
     .helpEn = "Off: only the item pouch is put back.", .helpJa = "切にすると、アイテムポーチだけを戻します。"},
    {.section = "Settings", .key = "Chat", .flags = kMore, .value = 1, .en = "Chat line after the key", .ja = "キーのあとチャットに出す",
     .helpEn = "Also after a reset for Pickup All.", .helpJa = "PickupAll に頼まれて戻したときも同じです。"},
    {.section = "Settings", .key = "SettleSeconds", .kind = Kind::Float, .flags = kIniOnly, .value = 2, .low = 0.5, .high = 600, .step = 0.5,
     .en = "Waiting time", .ja = "落ち着くまでの秒数",
     .helpEn = "Seconds that the stage and your hunter must stay the same before the contents are remembered or anything works."},

    {.section = "Town", .key = "AutoRestore", .value = 0, .en = "Reset in town too", .ja = "拠点に戻ったら戻す",
     .helpEn = "Does the same by itself when you are back from a quest, an expedition or the Guiding Lands.",
     .helpJa = "クエスト、探索、導きの地から拠点に戻ると、キーと同じことを自動でします。"},
    {.section = "Town", .key = "AutoRestoreAfterExpeditions", .flags = kMore, .value = 1, .en = "Reset in town: after expeditions too",
     .ja = "拠点で戻す：探索のあとも", .helpEn = "Off: only after quests.", .helpJa = "切にすると、クエストのあとだけになります。"},
    {.section = "Town", .key = "AutoRestoreDelaySeconds", .kind = Kind::Float, .flags = kMore, .value = 1, .low = 0, .high = 30, .step = 0.5,
     .en = "Reset in town: wait", .ja = "拠点で戻す：待つ秒数", .helpEn = "Seconds once the town is ready.",
     .helpJa = "拠点に着いて動けるようになってから待つ時間です。", .formatEn = "%.1f s", .formatJa = "%.1f 秒"},
    {.section = "Town", .key = "AutoRestoreChat", .kind = Kind::Choice, .flags = kMore, .value = kWhenChanged, .en = "Reset in town: chat line",
     .ja = "拠点で戻す：チャット", .choicesEn = kHomeChatEn, .choicesJa = kHomeChatJa},
    {.section = "Town", .key = "AutoRestoreLogOnly", .flags = kIniOnly, .value = 0, .en = "Log only",
     .helpEn = "The reset in town is only worked out and written to the log (WriteLog). Nothing changes."},

    {.section = "Pickups", .key = "MakeRoomForPickups", .value = 0, .en = "Make room for pickups", .ja = "拾う物の空きを作る",
     .helpEn = "Before the item pouch is full, items you picked up go to the item box. What you set out with, crafted or took from the box stays.",
     .helpJa = "アイテムポーチがいっぱいになる前に、拾ったアイテムをアイテムボックスへ送ります。持って出た物、調合した物、ボックスから出した物は残ります。"},
    {.section = "Pickups", .key = "MakeRoomAtFreeSlots", .kind = Kind::Int, .flags = kMore, .value = 3, .low = 0, .high = 24,
     .en = "Make room: at this many free slots", .ja = "拾う物の空き：この空き枠から",
     .helpEn = "Works with this many free slots of the item pouch or fewer. An item near its carry limit goes too.",
     .helpJa = "アイテムポーチの空き枠がこの数以下になったら送ります。持てる数の上限に近い物も送ります。"},
    {.section = "Pickups", .key = "MakeRoomChat", .flags = kMore, .value = 1, .en = "Make room: chat line", .ja = "拾う物の空き：チャットに出す"},

    {.section = "Materials", .key = "SendMaterials", .flags = kMore, .value = 1, .en = "Send materials to the box", .ja = "素材をボックスへ送る",
     .helpEn = "When the material pouch is nearly full, or when Pickup All asks. The game does the same at the end of a quest. Items that are "
               "appraised after the quest stay.",
     .helpJa = "素材ポーチがいっぱいに近いときと、PickupAll に頼まれたときに送ります。クエストの終わりにゲームがすることを、先にするだけです。"
               "クエストのあとで鑑定する物は残します。"},
    {.section = "Materials", .key = "SendMaterialsAtFreeSlots", .kind = Kind::Int, .flags = kMore, .value = 6, .low = 0, .high = 24,
     .en = "Materials: at this many free slots", .ja = "素材：この空き枠から",
     .helpEn = "Works with this many free slots of the material pouch or fewer, or when a material is near its carry limit. "
               "0: only when Pickup All asks.",
     .helpJa = "素材ポーチの空き枠がこの数以下になるか、持てる数の上限に近い素材があると送ります。0 なら、PickupAll に頼まれたときだけです。"},
    {.section = "Materials", .key = "SendMaterialsChat", .flags = kMore, .value = 1, .en = "Materials: chat line", .ja = "素材：チャットに出す"},
    {.section = "Materials", .key = "SendMaterialsLogOnly", .flags = kIniOnly, .value = 0, .en = "Log only",
     .helpEn = "What would be sent is only worked out and written to the log (WriteLog). Nothing changes."},
    TEXT_SETTING("Materials", "MaterialKeepIds", gKeepText, "Materials that stay",
                 "Item numbers of the game, with commas. 494 (Bazelgeuse Talon) is the only material used for crafting in the field."),

    {.section = "Places", .kind = Kind::Heading, .flags = kIniOnly,
     .helpEn = "Stage and quest numbers, with commas. After a change here press Ctrl + the key or set out again."},
    TEXT_SETTING("Places", "FieldStages", gFieldText, "Fields",
                 "Where the mod works: 101-105 the regions, 106-107 the Great Ravine, 108 Hoarfrost Reach, 109 the Guiding Lands, "
                 "203 and 411 the sieges, 403-417 special maps."),
    TEXT_SETTING("Places", "ArenaKeyStages", gArenaText, "Arenas",
                 "Where the key works too, but not in the quests of the next line. Empty: in no arena."),
    TEXT_SETTING("Places", "ArenaKeyBlockedQuests", gBlockedText, "Quests with fixed equipment",
                 "Numbers or ranges, with commas between them. The pouch of these quests is not your own, so keep them here. When an entry cannot be read, nothing works in the arenas."),
    TEXT_SETTING("Places", "AutoRestoreFrom", gFromText, "Reset in town: coming from", "The stages after which AutoRestore works."),
    TEXT_SETTING("Places", "TownStages", gTownText, "Towns",
                 "301 Astera, 302 its Gathering Hub, 303 Research Base, 305 Seliana, 306 its Gathering Hub."),

    {.section = "Messages", .kind = Kind::Heading, .flags = kIniOnly,
     .helpEn = "The chat lines, in any language. Words in { } are replaced. Quotes around a text keep its semicolons, number signs and "
               "the blanks at its ends. An empty one is not shown."},
    TEXT_SETTING("Messages", "MessageDone", gSayDone, "After a reset", ""),
    TEXT_SETTING("Messages", "MessageShort", gSayShort, "Added when the box had too few", ""),
    TEXT_SETTING("Messages", "MessageKept", gSayKept, "Added when the box had no room", ""),
    TEXT_SETTING("Messages", "MessageSame", gSaySame, "Nothing to change", ""),
    TEXT_SETTING("Messages", "MessageRemembered", gSayRemembered, "After Ctrl + the key", ""),
    TEXT_SETTING("Messages", "MessageNoSnapshot", gSayNotYet, "Contents not remembered yet", ""),
    TEXT_SETTING("Messages", "MessageNotHere", gSayNotHere, "Not in this place", ""),
    TEXT_SETTING("Messages", "MessageNotNow", gSayNotNow, "Not now", ""),
    TEXT_SETTING("Messages", "MessageAuto", gSayHome, "After the reset in town", ""),
    TEXT_SETTING("Messages", "MessageAutoNotDone", gSayHomeNot, "The reset in town was not done", ""),
    TEXT_SETTING("Messages", "MessageAutoNotDoneOut", gSayHomeNotOut, "The same, when you are out again", ""),
    TEXT_SETTING("Messages", "MessageMadeRoom", gSayRoom, "After making room", ""),
    TEXT_SETTING("Messages", "MessageMaterials", gSayMaterials, "After sending materials", ""),
};

const Setting& Named(const char* key) {
    for (const Setting& s : gSettings) if (!std::strcmp(s.key, key)) return s;
    __builtin_trap();
}
const Setting &gEnabled = Named("Enabled"), &gKeySetting = Named("Key"), &gRefill = Named("Refill"), &gExtras = Named("SendExtras"),
              &gAmmo = Named("Ammo"), &gChat = Named("Chat"), &gSettle = Named("SettleSeconds"), &gHome = Named("AutoRestore"),
              &gHomeExpeditions = Named("AutoRestoreAfterExpeditions"), &gHomeDelay = Named("AutoRestoreDelaySeconds"),
              &gHomeChat = Named("AutoRestoreChat"), &gHomeLogOnly = Named("AutoRestoreLogOnly"), &gRoom = Named("MakeRoomForPickups"),
              &gRoomAt = Named("MakeRoomAtFreeSlots"), &gRoomChat = Named("MakeRoomChat"), &gMaterials = Named("SendMaterials"),
              &gMaterialsAt = Named("SendMaterialsAtFreeSlots"), &gMaterialsChat = Named("SendMaterialsChat"),
              &gMaterialsLogOnly = Named("SendMaterialsLogOnly");

double gNow;                             // Seconds() of this tick or of this call from another mod

// ---------- text ----------
template <int N> struct Line {           // a text that grows and stops when it is full
    char s[N] = {};
    int n = 0;
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        const int m = std::vsnprintf(s + n, static_cast<std::size_t>(N - n), format, args);
        va_end(args);
        if (m > 0) n = std::min(n + m, N - 1);
    }
};

// A short text that stays good for the next 15 calls.
__attribute__((format(printf, 1, 2))) const char* Say(const char* format, ...) {
    static char text[16][512];
    static unsigned next;
    char* const to = text[next++ % 16];
    va_list args;
    va_start(args, format);
    std::vsnprintf(to, sizeof text[0], format, args);
    va_end(args);
    return to;
}

template <int N> bool Note(char (&to)[N], const char* text) {        // true when it is another text than before
    if (!std::strncmp(to, text, N - 1)) return false;
    std::snprintf(to, N, "%s", text);
    return true;
}

struct Word { const char* name; const char* value; };
template <int N> void Fill(Line<N>& to, const char* text, std::initializer_list<Word> words) {       // puts the values in the place of the {names}
    while (*text) {
        const Word* found = nullptr;
        for (const Word& w : words) if (!std::strncmp(text, w.name, std::strlen(w.name))) found = &w;
        if (found) to.Add("%s", found->value);
        else to.Add("%c", *text);
        text += found ? std::strlen(found->name) : 1;
    }
}

void ChatLine(const char* text) {
    if (*text && ChatMessage(text)) Detail("chat: %s", text);
}
void KeyChat(const char* text) { if (gChat.On()) ChatLine(text); }
void HomeLine(const char* text) { if (gHomeChat.I() != kNever) ChatLine(text); }

// ---------- lists of numbers ----------
constexpr int kMostNumbers = 512;        // as many as fit in a text of 1024 bytes
struct Numbers {
    int n = 0;
    i32 of[kMostNumbers] = {};
    bool Has(i32 v) const { return std::find(of, of + n, v) != of + n; }
    bool operator==(const Numbers&) const = default;
};
struct Ranges {
    bool good = true;                    // every entry could be read
    int n = 0;
    struct Range { i32 low, high; bool operator==(const Range&) const = default; } of[kMostNumbers] = {};
    bool Has(i32 v) const { return std::any_of(of, of + n, [&](const Range& r) { return v >= r.low && v <= r.high; }); }
    bool operator==(const Ranges&) const = default;
};

void Trim(const char*& from, const char*& to) {
    while (from < to && *from == ' ') ++from;
    while (to > from && to[-1] == ' ') --to;
}

bool ReadNumber(const char* from, const char* to, i32& v) {
    Trim(from, to);
    const bool minus = from < to && *from == '-';
    if (from < to && (*from == '-' || *from == '+')) ++from;
    if (from == to || to - from > 10) return false;
    i64 sum = 0;
    for (; from < to; ++from) {
        if (*from < '0' || *from > '9') return false;
        sum = sum * 10 + (*from - '0');
    }
    if (minus) sum = -sum;
    v = static_cast<i32>(sum);
    return v == sum;
}

// calls entry(from, to) for every entry between commas, but not for an empty one
template <class F> void ForEntries(const char* text, F entry) {
    while (*text) {
        const char *from = text, *to = text + std::strcspn(text, ",");
        text = *to ? to + 1 : to;
        Trim(from, to);
        if (from < to) entry(from, to);
    }
}

Numbers ReadNumbers(const char* text, const char* name) {
    Numbers list;
    ForEntries(text, [&](const char* from, const char* to) {
        i32 v;
        if (ReadNumber(from, to, v) && list.n < kMostNumbers) list.of[list.n++] = v;
        else Log("%s: \"%.*s\" is not a number; it is left out", name, static_cast<int>(to - from), from);
    });
    return list;
}

// "3001" or "3000-3999", the two ends in either order. One entry that cannot be read makes the list bad: a quest with a pouch of its own must
// not get through because of a typing error. So does a text that fills its buffer, because its end was cut off.
Ranges ReadRanges(const char* text, std::size_t size) {
    Ranges list;
    list.good = std::strlen(text) + 1 < size;
    ForEntries(text, [&](const char* from, const char* to) {
        const char* const dash = std::find(from + 1, to, '-');
        i32 a = -1, b = -1;
        const bool read = dash < to ? ReadNumber(from, dash, a) && ReadNumber(dash + 1, to, b) : ReadNumber(from, to, a);
        if (dash == to) b = a;
        if (read && a >= 0 && b >= 0 && list.n < kMostNumbers) list.of[list.n++] = {std::min(a, b), std::max(a, b)};
        else list.good = false;
    });
    return list;
}

struct Places {
    Numbers fields, arenas, from, towns;
    Ranges blocked;
    bool operator==(const Places&) const = default;
};
Places gPlaces;
Numbers gKeep;                           // materials that stay in the pouch
int gKey;                                // virtual key code, 0 = none

bool IsField(int stage) { return gPlaces.fields.Has(stage); }
bool IsArena(int stage) { return gPlaces.blocked.good && gPlaces.arenas.Has(stage) && !IsField(stage); }     // where the key works
bool IsOut(int stage) { return IsField(stage) || IsArena(stage) || gPlaces.from.Has(stage); }
bool IsTown(int stage) { return gPlaces.towns.Has(stage) && !IsOut(stage); }

// ---------- the game's data ----------
struct Slot {
    u64 table;                           // the class, never written
    i32 id, count;
};
constexpr int kItemSlots = 24, kAmmoSlots = 16, kBoxSlots = 200, kMaterialSlots = 24, kMaterialBoxSlots = 1250;
constexpr int kMostInBox = 9999, kHighestId = 10000;
struct Pouches {
    Slot item[kItemSlots], ammo[kAmmoSlots];
};
struct Stock {                           // the part of the save data that a reset uses
    Pouches pouch;
    unsigned char other[0x708];          // the material pouch and more
    Slot itemBox[kBoxSlots], ammoBox[kBoxSlots];
};
constexpr u64 kStock = 0x38080, kMaterialPouch = 0x38380, kMaterialBox = 0x3A308;        // in cUserData
static_assert(offsetof(Stock, pouch.ammo) == 0x38200 - kStock && offsetof(Stock, itemBox) == 0x38A08 - kStock &&
              offsetof(Stock, ammoBox) == 0x39688 - kStock && sizeof(Stock) == kMaterialBox - kStock);
constexpr u64 kPouchHeld = 0x2691A0;     // cUserData, byte: the game keeps a copy of the own pouches, to give them back after the quest
constexpr u64 kSaving = 0x1F8D0;         // sUserData, int: 2 while the save data are written, else 0

// the items: flags +0x18: 0x1 a pouch of its own, 0x2 supply, 0x10 appraised after the quest, 0x20 never leaves the pouch, 0x2000 set for dummies
constexpr u64 kItemCount = 0xB8, kItemList = 0xC8, kItemType = 0x0C, kItemLimit = 0x12, kItemFlags = 0x18;
// supply items: the game takes them away after the quest
constexpr i32 kSupply[] = {181, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192, 193, 194, 195, 196, 197, 198, 199, 200, 201, 202, 203, 204,
                           1454, 1781, 2677, 2683, 2684, 2685};
// items that the game never lets out of the pouch: Normal Ammo 1, Close-range Coating, Whetstone, Capture Net, mantles, gadgets ...
constexpr i32 kFixed[] = {114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137,
                          173, 843, 844, 845, 846, 847, 848, 849, 850, 851, 852, 853, 854, 855, 856, 857, 858, 956, 957, 999, 1004, 1005, 1021,
                          1022, 1023, 1024, 1025, 1026, 1027, 1782, 1964};
// quests that hand out a pouch and give the own one back at the end
constexpr i32 kPouchQuests[] = {50910, 66851, 66852};
template <std::size_t N> bool In(const i32 (&list)[N], i32 v) { return std::find(list, list + N, v) != list + N; }
bool Untouchable(i32 id) { return In(kSupply, id) || In(kFixed, id); }           // never moved, refilled or counted

bool ByteAt(u64 address, int& v) {
    unsigned char b;
    if (!Read(address, b)) return false;
    v = b;
    return true;
}

u64 UserDataSize() {                     // from the game's own description of the class
    static u64 size;
    u32 v;
    if (!size)
        if (const u64 info = FindClass("cUserData"); info && Read(info + addr::Dti::kSize, v)) size = (v & 0x7FFFFFu) * 4ull;
    return size;
}

// The save data in use; 0 when there are none (title screen) or a check fails.
u64 UserData() {
    const u64 all = Singleton(addr::kSUserDataPtr), size = UserDataSize();
    i32 slot;
    if (!all || size <= 0x40000 || !Read(all + addr::Save::kSlot, slot) || slot < 0 || slot > 2) return 0;
    const u64 first = Ptr(all + addr::Save::kData);
    return first ? first + static_cast<unsigned>(slot) * size : 0;
}

bool Saving() {                          // also when it cannot be read
    const u64 all = Singleton(addr::kSUserDataPtr);
    i32 state;
    return !all || !Read(all + kSaving, state) || state != 0;
}

const char* SlotsWrong(const Slot* slots, int n, const char* name, u64* table) {        // table: all slots must be of one class. null = right
    for (int i = 0; i < n; ++i) {
        const Slot& s = slots[i];
        if (table && (!s.table || (*table && s.table != *table))) return Say("%s [%d] is not a slot", name, i);
        if (table) *table = s.table;
        if (s.id < 0 || s.id > kHighestId || s.count < 0 || s.count > kMostInBox)
            return Say("%s [%d] holds item %d, count %d", name, i, s.id, s.count);
    }
    return nullptr;
}

// Reads the pouches and the box and checks every slot. null = right, else what is wrong.
const char* ReadStock(u64 data, Stock& s) {
    if (!data) return "no save data";
    if (!Read(data + kStock, s)) return "the pouch and the box cannot be read";
    u64 table = 0;
    const char* wrong = SlotsWrong(s.itemBox, kBoxSlots, "item box", nullptr);
    if (!wrong) wrong = SlotsWrong(s.ammoBox, kBoxSlots, "ammo box", nullptr);
    if (!wrong) wrong = SlotsWrong(s.pouch.item, kItemSlots, "item pouch", &table);
    return wrong ? wrong : SlotsWrong(s.pouch.ammo, kAmmoSlots, "ammo pouch", &table);
}

// -3 no save data, -2 they are smaller than expected, -1 not readable, else the byte: 0 = the pouches are the hunter's own
int PouchHeld(u64 data) {
    int v;
    if (!data) return -3;
    if (UserDataSize() < kPouchHeld + 1) return -2;
    return ByteAt(data + kPouchHeld, v) ? v : -1;
}

const char* ActionText() {
    Action a;
    const u64 player = MainPlayer();
    return player && CurrentAction(player, a) ? Say("%d:%d", a.set, a.id) : "?";
}

const char* Contents(const Slot* slots, int n) {
    Line<480> t;
    for (int i = 0; i < n; ++i) if (slots[i].id) t.Add(" [%d]%dx%d", i, slots[i].id, slots[i].count);
    return Say("%s", t.n ? t.s : " (empty)");
}

// ---------- writing pouch and box ----------
constexpr struct { std::size_t at; int slots; } kParts[] = {{offsetof(Stock, pouch.item), kItemSlots}, {offsetof(Stock, pouch.ammo), kAmmoSlots},
                                                            {offsetof(Stock, itemBox), kBoxSlots}, {offsetof(Stock, ammoBox), kBoxSlots}};
template <class F> void ForChanges(const Stock& a, const Stock& b, F change) {           // change(place in the stock, slot of b)
    for (const auto& part : kParts) {
        for (int i = 0; i < part.slots; ++i) {
            const std::size_t at = part.at + static_cast<std::size_t>(i) * sizeof(Slot);
            Slot x, y;
            std::memcpy(&x, reinterpret_cast<const char*>(&a) + at, sizeof x);
            std::memcpy(&y, reinterpret_cast<const char*>(&b) + at, sizeof y);
            if (x.id != y.id || x.count != y.count) change(at, y);
        }
    }
}
bool SameStock(const Stock& a, const Stock& b) {
    bool same = true;
    ForChanges(a, b, [&](std::size_t, const Slot&) { same = false; });
    return same;
}
bool WriteChanges(u64 data, const Stock& from, const Stock& to) {
    bool good = true;
    ForChanges(from, to, [&](std::size_t at, const Slot& s) {
        const i32 now[2] = {s.id, s.count};              // both in one piece
        good &= Write(data + kStock + at + offsetof(Slot, id), now);
    });
    return good;
}

// Is every item still there, in the pouch or in its section of the box?
bool NothingLost(const Slot* pouchA, const Slot* boxA, const Slot* pouchB, const Slot* boxB, int slots) {
    static i64 sum[kHighestId + 1];
    auto each = [&](auto&& step) {
        for (int i = 0; i < slots + kBoxSlots; ++i) {
            const Slot &a = i < slots ? pouchA[i] : boxA[i - slots], &b = i < slots ? pouchB[i] : boxB[i - slots];
            if (a.id > 0) step(a, 1);
            if (b.id > 0) step(b, -1);
        }
    };
    bool good = true;
    each([](const Slot& s, int sign) { sum[s.id] += sign * s.count; });
    each([&](const Slot& s, int) { good &= sum[s.id] == 0 && s.count >= 0 && s.count <= kMostInBox; });
    each([](const Slot& s, int) { sum[s.id] = 0; });
    return good;
}

// Makes "after" out of "before" in the game, or changes nothing.
bool Commit(u64 data, const Stock& before, const Stock& after) {
    static Stock now;
    if (!NothingLost(before.pouch.item, before.itemBox, after.pouch.item, after.itemBox, kItemSlots) ||
        !NothingLost(before.pouch.ammo, before.ammoBox, after.pouch.ammo, after.ammoBox, kAmmoSlots)) {
        Log("the counts of pouch and box do not add up; nothing was changed");
        return false;
    }
    if (WriteChanges(data, before, after) && Read(data + kStock, now) && SameStock(now, after)) return true;
    WriteChanges(data, after, before);
    const bool back = Read(data + kStock, now) && SameStock(now, before);
    Log("the pouch or the box could not be written; %s", back ? "everything was put back" : "not everything could be put back");
    return false;
}

// ---------- the reset, on a copy ----------
int BoxFind(const Slot* box, i32 id, int n = kBoxSlots) {
    for (int i = 0; i < n; ++i) if (box[i].id == id) return i;
    return -1;
}
int BoxCount(const Slot* box, i32 id, int n = kBoxSlots) {               // of the first slot that holds it, as the game does it
    const int i = BoxFind(box, id, n);
    return i < 0 ? 0 : box[i].count;
}
int BoxPlace(const Slot* box, i32 id) {                  // the slot that takes it, -1 = none
    int i = BoxFind(box, id);
    if (i < 0) i = BoxFind(box, 0);
    return id <= 0 || Untouchable(id) || i < 0 || (!box[i].id && box[i].count) ? -1 : i;
}
int BoxRoom(const Slot* box, i32 id) {                   // how many more of it go in
    const int i = BoxPlace(box, id);
    return i < 0 ? 0 : std::max(0, kMostInBox - box[i].count);
}
int BoxAdd(Slot* box, i32 id, int count) {               // how many went in
    const int i = BoxPlace(box, id), moved = std::min(count, BoxRoom(box, id));
    if (moved <= 0) return 0;
    box[i].id = id;
    box[i].count += moved;
    return moved;
}
int BoxTake(Slot* box, i32 id, int count) {              // how many came out
    const int i = BoxFind(box, id);
    if (id <= 0 || count <= 0 || Untouchable(id) || i < 0) return 0;
    const int moved = std::min(count, box[i].count);
    box[i].count -= moved;
    if (moved && !box[i].count) box[i].id = 0;
    return moved;
}

struct Counts {                          // item -> count, sorted by item or in the order they came
    int n = 0;
    struct { i32 id; int count; } of[kItemSlots + kAmmoSlots + 8] = {};
    int Find(i32 id) const {
        for (int i = 0; i < n; ++i) if (of[i].id == id) return i;
        return -1;
    }
    int Of(i32 id) const {
        const int i = Find(id);
        return i < 0 ? 0 : of[i].count;
    }
    void Add(i32 id, int count, bool sorted = false) {
        int i = Find(id);
        if (i < 0) {
            if (n == static_cast<int>(std::size(of))) return;
            i = n++;
            for (; sorted && i > 0 && of[i - 1].id > id; --i) of[i] = of[i - 1];
            of[i] = {id, 0};
        }
        of[i].count += count;
    }
    void Remove(int i) {
        --n;
        for (; i < n; ++i) of[i] = of[i + 1];
    }
};
Counts Movable(const Slot* slots, int n, bool sorted) {  // without what a reset never moves
    Counts c;
    for (int i = 0; i < n; ++i) if (slots[i].id > 0 && slots[i].count > 0 && !Untouchable(slots[i].id)) c.Add(slots[i].id, slots[i].count, sorted);
    return c;
}

struct Result {
    Counts stored, taken, missing, kept;                 // the kinds; their counts do not matter
    bool Nothing() const { return !stored.n && !taken.n && !missing.n && !kept.n; }
};
const char* Ids(const Counts& c) {
    Line<300> t;
    for (int i = 0; i < c.n; ++i) t.Add(i ? ",%d" : "%d", c.of[i].id);
    return Say("%s", t.s);
}
const char* ResultText(const Result& r) {
    return Say("stored %d kinds, taken %d, short [%s], kept [%s]", r.stored.n, r.taken.n, Ids(r.missing), Ids(r.kept));
}

void ResetPouch(Slot* pouch, const Slot* start, int n, Slot* box, const char* name, Result& r) {
    const Counts want = Movable(start, n, false);

    // To the box: what was not there at the start, and what is more than at the start. The slots that held the same item at the start keep
    // theirs first.
    Counts keptSoFar;
    for (const bool sameSlot : {true, false}) {
        for (int i = 0; i < n; ++i) {
            Slot& s = pouch[i];
            if (s.id <= 0 || (s.id == start[i].id) != sameSlot) continue;
            if (s.count <= 0) {
                s.id = 0;
                continue;
            }
            const i32 id = s.id;
            const int count = s.count;
            if (Untouchable(id)) continue;
            int keep = 0;
            if (want.Find(id) >= 0) keep = gExtras.On() ? std::min(count, std::max(0, want.Of(id) - keptSoFar.Of(id))) : count;
            if (count > keep) {
                const int moved = BoxAdd(box, id, count - keep);
                if (moved) r.stored.Add(id, moved);
                if (moved < count - keep) r.kept.Add(id, count - keep - moved);
                s.count = keep = count - moved;
                if (!keep) s.id = 0;
                Detail("%s[%d] %dx%d: %d to the box, %d stay", name, i, id, count, moved, keep);
            }
            if (keep) keptSoFar.Add(id, keep);
        }
    }
    if (!gRefill.On()) return;

    // From the box: every item up to its count at the start. It goes to a slot that has it already (the one from the start first), else to its
    // slot from the start, else to a slot that was empty at the start, else to any empty one.
    for (int k = 0; k < want.n; ++k) {
        const i32 id = want.of[k].id;
        const int need = want.of[k].count;
        int have = 0, first = -1, at = -1;
        for (int i = 0; i < n; ++i) if (pouch[i].id == id) have += pouch[i].count;
        if (have >= need) continue;
        for (int i = n - 1; i >= 0; --i) if (start[i].id == id) first = i;
        if (pouch[first].id == id) at = first;
        for (int i = 0; i < n && at < 0; ++i) if (pouch[i].id == id) at = i;
        if (at < 0 && !pouch[first].id) at = first;
        for (int i = 0; i < n && at < 0; ++i) if (!pouch[i].id && !start[i].id) at = i;
        for (int i = 0; i < n && at < 0; ++i) if (!pouch[i].id) at = i;
        if (at < 0) {
            r.missing.Add(id, need - have);
            Detail("%s %d: no free slot", name, id);
            continue;
        }
        const int got = BoxTake(box, id, need - have);
        if (got) {
            pouch[at].count = (pouch[at].id == id ? pouch[at].count : 0) + got;
            pouch[at].id = id;
            r.taken.Add(id, got);
        }
        if (have + got < need) r.missing.Add(id, need - have - got);
        Detail("%s[%d] %d: had %d, start %d, %d from the box (it holds %d now)", name, at, id, have, need, got, BoxCount(box, id));
    }
}

// ---------- where the hunter is ----------
int gStage = -2;                         // -1 = no area data
int gLastStage = -2;                     // the same without the numbers below 0
double gStageSince, gPlayerSince, gNextLook;
u64 gPlayer;
bool gStartDue;                          // the contents have to be remembered
int gOuting;                             // number of the outing. A mark such as gQuestOver is the number of the outing it belongs to, -1 = none
double gOutingAt = -1, gQuestAt = -1;
int gQuestId = -1;                       // the quest that was entered last, at gQuestAt
int gQuestOver = -1;                     // a quest ended: no materials and no room for pickups any more
bool gGoal;                              // that quest had reached its goal
bool gLoadsAgain;                        // the same stage is loaded again after it
double gLoadedAt = -100;                 // when that was last seen
int gHeld = -1;                          // the game held a copy of the own pouches
int gHeldLast = -9;
QuestWatch gQuest;
SaveWatch gSave;

struct {
    bool known = false;
    Pouches is;
    int outing = -1;
    char why[40] = "";
} gStart;                                // the contents to go back to

bool Settled() { return gPlayer && gNow - gPlayerSince >= gSettle.value && gNow - gStageSince >= gSettle.value; }

int QuestNow() {
    QuestState q;
    return GetQuest(q) ? q.id : -1;
}
int OutingQuest() { return gQuestAt >= gOutingAt ? gQuestId : -1; }      // the quest that was entered in this outing

const char* PouchQuestWhy(int now, int outing) {
    for (const int q : {now, outing}) if (In(kPouchQuests, q)) return Say("quest %d hands out a fixed pouch", q);
    return nullptr;
}
const char* HeldWhy(int held) {
    if (held > 0) return Say("the game holds a pouch backup (a quest with a fixed pouch; byte %d)", held);
    if (held == -1) return "the pouch backup flag is not readable";
    return !held ? nullptr : held == -3 ? "no save data" : "the save data object is smaller than expected";
}
// Why the pouch must not be touched, because it may not be the hunter's own; null = it may. brief = the same for the chat.
const char* NotOwnPouch(int questNow, int questOuting, int held, bool heldBefore, const char*& brief) {
    brief = "a quest with a fixed pouch";
    if (const char* why = PouchQuestWhy(questNow, questOuting)) return why;
    if (const char* why = HeldWhy(held)) {
        if (held < 0) brief = "the save data could not be checked";
        return why;
    }
    return heldBefore ? "the game held a pouch backup earlier in this outing" : nullptr;
}
const char* NotOwnPouchNow(u64 data, const char*& brief) { return NotOwnPouch(QuestNow(), OutingQuest(), PouchHeld(data), gHeld == gOuting, brief); }

const char* ArenaWhy(const char*& brief) {               // why the key does not work in this arena now, null = it does
    const int in = OutingQuest(), now = QuestNow();
    if (in < 0) return brief = "the quest has not started yet";
    if (gPlaces.blocked.Has(in)) return brief = "a quest with fixed equipment";
    if (now >= 0 && now != in) return brief = "the quest is not known";
    return gStart.outing != gOuting ? brief = "the starting contents of this arena quest are not known" : nullptr;
}

// ---------- the reset in town: what it knows about the outing ----------
int gBad = -1;                           // no reset in town after this outing; why, and the same for the chat
char gBadWhy[400];
const char* gBadBrief;
int gDepartGood = -1;                    // the contents were the same before and after setting out, or were chosen with Ctrl + the key
int gLeft = -1;                          // the quest was left
double gLeftAt, gOutingEnd;

struct Seen { bool there = false; double at = 0; };
Stock gFieldCopies[2];                   // of the last two frames of an outing
Stock *gField = &gFieldCopies[0], *gFieldNext = &gFieldCopies[1];
Seen gFieldSeen, gLeaveSeen, gTownSeen, gDepartSeen;
int gFieldOuting = -1;
Stock gLeave;                            // as gField was when the quest was left
Pouches gTown, gDepart;                  // the last frame in town; the one before setting out
bool gFrozen, gDeparting;                // the quest is departing: gTown stays as it is
double gFrozenAt, gWatchTownUntil;
u64 gArea, gData;                        // looked up four times a second; gData = 0 when nothing has to be watched

bool gDue;                               // the reset waits for the town
double gDueAt, gReadyAt = -1, gMenuAt = -100;
int gDueFrom, gDueOuting;
bool gDueNever;                          // it was an expedition, and after those it is switched off
bool gMenuWasShut;                       // the input was free since the hunter is in this town: a lock after that is a menu he opened
char gWaitWhy[96];
const char* gTellBrief;                  // a chat line that waits: why the reset was not done
int gTold = -1;

// room for pickups: what was picked up in this outing
Counts gPicked;
struct { i32 id; int count; double at; } gMaybe[64];     // counts that grew a moment ago
int gMaybeCount;
Slot gBoxBefore[kBoxSlots];              // the item box at the last look, four times a second
bool gBoxSeen;

void ForgetPicked() { gPicked.n = gMaybeCount = 0; }

void MarkBad(const char* why, const char* brief) {
    if (gBad == gOuting) return;
    gBad = gOuting;
    std::snprintf(gBadWhy, sizeof gBadWhy, "%s", why);
    gBadBrief = brief;
    Detail("outing %d: %s; no reset in town after it", gOuting, why);
}

// The items whose counts differ, "" = none.
const char* Differences(const Pouches& a, const Pouches& b, int* kinds = nullptr) {
    Line<400> t;
    int n = 0;
    auto compare = [&](const Slot* x, const Slot* y, int slots, const char* name) {
        const Counts was = Movable(x, slots, true), is = Movable(y, slots, true);
        Counts all = was;
        for (int i = 0; i < is.n; ++i) all.Add(is.of[i].id, 0, true);
        for (int i = 0; i < all.n; ++i) {
            const i32 id = all.of[i].id;
            if (was.Of(id) != is.Of(id) && n++ < 8) t.Add("%s%s %d: %d->%d", t.n ? " " : "", name, id, was.Of(id), is.Of(id));
        }
    };
    compare(a.item, b.item, kItemSlots, "item");
    compare(a.ammo, b.ammo, kAmmoSlots, "ammo");
    if (n > 8) t.Add(" (and %d more)", n - 8);
    if (kinds) *kinds = n;
    return Say("%s", t.s);
}

bool Remember(const char* why) {
    static Stock now;
    if (const char* wrong = ReadStock(UserData(), now)) {
        Detail("the contents are not remembered (%s): %s", why, wrong);
        return false;
    }
    gStart.known = true;
    gStart.is = now.pouch;
    gStart.outing = gOuting;
    Note(gStart.why, why);
    ForgetPicked();
    Detail("REMEMBERED (%s, outing %d, quest %d) items:%s", why, gOuting, QuestNow(), Contents(now.pouch.item, kItemSlots));
    Detail("REMEMBERED ammo:%s", Contents(now.pouch.ammo, kAmmoSlots));
    return true;
}
void ForgetStart() {
    gStart.known = gStartDue = false;
    gStart.outing = -1;
}

// Nothing that was read before counts any more: another hunter, or the mod was off.
void ForgetCopies() {
    gDue = gFrozen = gBoxSeen = false;
    gFieldSeen.there = gTownSeen.there = gDepartSeen.there = gLeaveSeen.there = false;
    gFieldOuting = gLeft = gDepartGood = -1;
    gTellBrief = nullptr;
    gHeldLast = -9;
    ForgetPicked();
}

// After this mod wrote the pouch: so that the next frame does not take it for a change by something else.
void OwnWrite() {
    if (gFieldSeen.there && gFieldOuting == gOuting && gData && !Read(gData + kStock, *gField)) gFieldOuting = -1;
}

// ---------- the key ----------
void SayNotNow(const char* why) {
    Line<512> t;
    Fill(t, gSayNotNow, {{"{why}", why}});
    KeyChat(t.s);
}
void Compose(Line<800>& t, const char* head, const Result& r) {
    char n[4][12];
    int i = 0;
    for (const Counts* c : {&r.stored, &r.taken, &r.missing, &r.kept}) std::snprintf(n[i++], sizeof n[0], "%d", c->n);
    const std::initializer_list<Word> words = {{"{stored}", n[0]}, {"{taken}", n[1]}, {"{short}", n[2]}, {"{kept}", n[3]}};
    Fill(t, head, words);
    if (r.missing.n) Fill(t, gSayShort, words);
    if (r.kept.n) Fill(t, gSayKept, words);
}

void ResetBoth(Stock& s, Result& r, const char* items, const char* ammo) {
    ResetPouch(s.pouch.item, gStart.is.item, kItemSlots, s.itemBox, items, r);
    if (gAmmo.On()) ResetPouch(s.pouch.ammo, gStart.is.ammo, kAmmoSlots, s.ammoBox, ammo, r);
}

// Puts the pouches back. false = nothing was done.
bool Reset(bool quiet, const char* by, char* said, int size) {
    static Stock before, after;
    auto no = [&](const char* why, const char* chat = nullptr) {
        if (chat && !quiet) KeyChat(chat);
        Detail("%s: %s, nothing done", by, why);
        return false;
    };
    auto notNow = [&](const char* why, const char* brief) {
        if (!quiet) SayNotNow(brief);
        return no(why);
    };
    const bool arena = IsArena(gStage);
    const char* brief;
    if (!IsField(gStage) && !arena) return no(Say("stage %d is not a field", gStage), gSayNotHere);
    if (!Settled()) return no("not settled yet (loading?)");
    if (!gStart.known || gStartDue) return no("the contents are not remembered yet", gSayNotYet);
    if (Saving()) return notNow("the game is writing the save data", "the game is saving");
    const u64 data = UserData();
    if (const char* wrong = ReadStock(data, before)) return no(wrong);
    if (const char* why = NotOwnPouchNow(data, brief)) return notNow(why, brief);
    if (arena) if (const char* why = ArenaWhy(brief)) return notNow(why, brief);

    Detail("RESET by %s to the contents of \"%s\", stage %d, action %s", by, gStart.why, gStage, ActionText());
    Detail("before items:%s", Contents(before.pouch.item, kItemSlots));
    Detail("before ammo:%s", Contents(before.pouch.ammo, kAmmoSlots));
    after = before;
    Result r;
    ResetBoth(after, r, "item", "ammo");
    if (!Commit(data, before, after)) return notNow("the pouch was left as it was", "the pouch could not be written");
    Detail("after items:%s", Contents(after.pouch.item, kItemSlots));
    Detail("after ammo:%s", Contents(after.pouch.ammo, kAmmoSlots));
    OwnWrite();
    ForgetPicked();
    const char* const result = ResultText(r);
    Detail("%s", result);
    if (said) std::snprintf(said, static_cast<std::size_t>(size), "%s", result);
    if (quiet) return true;
    Line<800> t;
    if (r.Nothing()) t.Add("%s", gSaySame);
    else Compose(t, gSayDone, r);
    KeyChat(t.s);
    return true;
}

void RememberNow() {                     // Ctrl + the key
    const char* brief;
    if (!IsField(gStage)) {
        KeyChat(gSayNotHere);
        Detail("Ctrl + key: stage %d is not a field", gStage);
    } else if (!Settled()) {
        Detail("Ctrl + key: not settled yet");
    } else if (Saving()) {
        SayNotNow("the game is saving");
        Detail("Ctrl + key: the game is writing the save data, not remembered");
    } else if (const char* why = NotOwnPouchNow(UserData(), brief)) {        // a pouch that the game handed out is never remembered
        SayNotNow(brief);
        Detail("Ctrl + key: %s, not remembered", why);
    } else if (Remember("Ctrl + key")) {
        KeyChat(gSayRemembered);
        gDepartGood = gOuting;           // chosen by the player: the check on the way out does not matter any more
        if (gBad == gOuting) gBad = -1;
    }
}

// Asked from Windows, so that it also works while the chat or a menu has the keyboard, the F5 menu too. Only not while a key is chosen there.
void LookAtKey() {
    static bool wasDown;
    const bool down = gKey && GameInFront() && (GetAsyncKeyState(gKey) & 0x8000);
    const bool pressed = down && !wasDown && !MenuTakesKey();
    wasDown = down;
    if (!pressed) return;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) RememberNow();
    else Reset(false, "key", nullptr, 0);
}

// ---------- materials ----------
// The game's function: (item, amount, where, null). where 0 = its pouch, else its section of the box; amount below 0 takes out. It gives the
// part of the amount that was not done.
using GiveItem = int (*)(int id, int amount, int where, int* status);
using PouchKind = int (*)(int id);       // 0 item pouch, 1 ammo, 2 materials, 3 special, 4 tools, 6 decorations
constexpr u64 kGiveItem = 0x18951E0, kPouchKind = 0x1897610, kReplaceTable = 0x347AE98;
constexpr unsigned char kGiveItemStart[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48,
                                            0x83, 0xEC, 0x20, 0x49, 0x8B, 0xF9, 0x41, 0x8B, 0xE8, 0x8B, 0xF2, 0x8B, 0xD9, 0x81, 0xF9, 0x36, 0x07,
                                            0x00, 0x00};
constexpr unsigned char kPouchKindStart[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xD9, 0x85, 0xC9, 0x74, 0x30,
                                             0x83, 0xF9, 0xFF, 0x74, 0x2B, 0x48, 0x8B, 0x0D, 0xD8, 0xA9, 0x77, 0x03};
// where the game finds the window "replace an item", and its test whether the window is open: the mod does both in the same way
constexpr u64 kFindWindow = 0x1894D20, kWindowTest = 0x1895195;
constexpr unsigned char kFindWindowCode[] = {0x48, 0x8B, 0x87, 0x78, 0x02, 0x00, 0x00, 0x8B, 0xCB, 0x48, 0x8B, 0x34, 0xC8, 0x48,
                                             0x8B, 0xCE, 0x48, 0x8B, 0x06, 0xFF, 0x50, 0x20, 0x8B, 0x0D, 0x48, 0x63, 0x79, 0x03};
constexpr unsigned char kWindowTestCode[] = {0xF7, 0x83, 0x98, 0x22, 0x00, 0x00, 0x11, 0x00, 0x00, 0x80, 0x75, 0x19, 0x33, 0xD2, 0x48, 0x8B};
constexpr u64 kGuiCount = 0x268, kGuiList = 0x278, kWindowFlags = 0x2298;
constexpr u32 kWindowOpen = 0x80000011;
constexpr u64 kPickupStates = 0x7B70;    // hunter: five numbers, 2 = the game picks something up

template <std::size_t N> bool CodeIs(u64 place, const unsigned char (&code)[N]) {
    unsigned char now[N];
    return Read(Exe() + place, now) && !std::memcmp(now, code, N);
}

enum class Check { NotYet, Good, Off };
Check gMoving = Check::NotYet, gWindow = Check::NotYet;  // moving with the game's functions; looking at the window
char gMovingOff[400] = "the item data are not loaded yet";
double gWindowClear = -1, gWindowLook = -100, gGamePicked = -100;
double gMaterialsNext, gMaterialsSameUntil;
char gMaterialsWhy[200];
bool gMaterialsSame;                     // nothing could be sent in this stage with these kinds in the pouch:
i32 gMaterialsKinds[kMaterialSlots + 1];

void MovingOff(const char* why) {
    gMoving = Check::Off;
    Note(gMovingOff, why);
    Log("materials to the box and room for pickups are off until the game is restarted: %s", why);
}

bool ItemDataThere() { return Singleton(addr::kItemData) && Singleton(addr::kItemData2) && Singleton(addr::kItemData3); }

// The list of the items that have this flag must be the known one: then the flags are where they are expected.
template <std::size_t N> const char* FlagsWrong(const u32* flags, int n, u32 flag, const i32 (&list)[N]) {
    if (list[N - 1] >= n) return "the item data are too short";
    for (int id = 0; id < n; ++id)
        if (((flags[id] & flag) != 0) != In(list, id)) return Say("flag 0x%X of item %d is not as expected", flag, id);
    return nullptr;
}

// Once per game start, when the item data are loaded.
void CheckMoving() {
    static u64 list[kHighestId];
    static u32 flags[kHighestId];
    const u64 items = ItemDataThere() ? Singleton(addr::kItemData) : 0;
    i32 n;
    if (!items || !Read(items + kItemCount, n) || n < 1000 || n > kHighestId) return;
    if (!CodeIs(kPouchKind, kPouchKindStart)) return MovingOff("the game's function for the kind of pouch is not the expected one");
    if (!CodeIs(kGiveItem, kGiveItemStart))
        return MovingOff("the game's function for giving items is not the expected one, or another mod changed it");
    const u64 at = Ptr(items + kItemList);
    if (!at || !Read(at, list, static_cast<std::size_t>(n) * sizeof list[0])) return MovingOff("the item data cannot be read");
    int unread = 0;
    for (int id = 0; id < n; ++id) {
        flags[id] = 0;
        if (!list[id] || !Read(list[id] + kItemFlags, flags[id])) ++unread;
    }
    const char* wrong = FlagsWrong(flags, n, 0x2, kSupply);
    if (!wrong) wrong = FlagsWrong(flags, n, 0x20, kFixed);
    if (wrong) return MovingOff(wrong);
    gMoving = Check::Good;
    Detail("materials to the box: the checks are passed (%d items, %d not readable)", n, unread);
}

struct ItemFacts { int kind = -1, type = -1, limit = -1; i64 flags = -1; };      // -1 = not readable
ItemFacts FactsOf(i32 id) {
    ItemFacts f;
    const u64 items = Singleton(addr::kItemData);
    i32 n;
    if (!items || id <= 0 || !Read(items + kItemCount, n) || id >= n) return f;
    const u64 list = Ptr(items + kItemList), item = list ? Ptr(list + static_cast<unsigned>(id) * 8ull) : 0;
    unsigned char data[kItemFlags + 4];
    if (item && Read(item, data)) {
        u32 flags;
        std::memcpy(&f.type, data + kItemType, 4);
        std::memcpy(&flags, data + kItemFlags, 4);
        f.flags = flags;
        f.limit = static_cast<signed char>(data[kItemLimit]);
    }
    if (gMoving == Check::Good && ItemDataThere()) f.kind = reinterpret_cast<PouchKind>(Exe() + kPouchKind)(id);
    return f;
}

// One more pickup may not fit: a fifth of the limit or less is left (99: from 80, 10: from 8, below 5: the limit itself).
bool NearLimit(int count, int limit) { return limit > 0 && count >= limit - limit / 5; }

const char* MaterialStays(const Slot& s, const ItemFacts& f, bool twice) {       // why it stays in the pouch, null = it may go
    if (f.type < 0 || f.flags < 0) return "unreadable";
    if (f.kind != 2) return Say("kind %d", f.kind);
    if (f.type == 2) return "account item";
    if (f.type != 1) return Say("type %d", f.type);
    if (f.flags & 0x10) return "appraisal";
    if (f.flags & 0x23) return Say("flags 0x%X", static_cast<u32>(f.flags));
    if (f.flags & 0x2000) return "flag 0x2000";
    if (Untouchable(s.id)) return "supply or fixed";
    if (gKeep.Has(s.id)) return "keep list";
    return twice ? "duplicate" : nullptr;
}

// The material pouch and its section of the box: the game's own, or for "log only" a copy that answers in the same way as the game.
struct MaterialCopy { Slot pouch[kMaterialSlots], box[kMaterialBoxSlots]; };
class MaterialStore {
public:
    MaterialStore(u64 data, MaterialCopy* copy) : data_(data), copy_(copy) {}
    const char* ReadPouch(Slot (&to)[kMaterialSlots]) const {
        u64 table = 0;
        if (copy_) std::memcpy(to, copy_->pouch, sizeof to);
        else if (!data_ || !Read(data_ + kMaterialPouch, to)) return "the material pouch cannot be read";
        return SlotsWrong(to, kMaterialSlots, "material pouch", &table);
    }
    int InBox(i32 id) const {            // -1 = not readable
        static Slot box[kMaterialBoxSlots];
        if (!copy_ && !Read(data_ + kMaterialBox, box)) return -1;
        return BoxCount(copy_ ? copy_->box : box, id, kMaterialBoxSlots);
    }
    int ToBox(i32 id, int amount) const { return copy_ ? CopyBox(id, amount) : Give(id, amount, 1); }
    int ToPouch(i32 id, int amount) const { return copy_ ? CopyPouch(id, amount) : Give(id, amount, 0); }

private:
    static int Give(i32 id, int amount, int where) { return reinterpret_cast<GiveItem>(Exe() + kGiveItem)(id, amount, where, nullptr); }
    int CopyBox(i32 id, int amount) const {
        int i = BoxFind(copy_->box, id, kMaterialBoxSlots);
        if (i < 0 && amount > 0) i = BoxFind(copy_->box, 0, kMaterialBoxSlots);
        if (i < 0) return amount;
        Slot& s = copy_->box[i];
        const int all = (s.id ? s.count : 0) + amount;
        s.count = std::clamp(all, 0, kMostInBox);
        s.id = s.count ? id : 0;
        return all - s.count;
    }
    int CopyPouch(i32 id, int amount) const {            // only takes out; the slots behind an empty one move up
        Slot* const p = copy_->pouch;
        int i = kMaterialSlots - 1;
        while (i >= 0 && p[i].id != id) --i;
        if (i < 0 || amount > 0) return amount;
        const int left = p[i].count + amount;
        p[i].count = left;
        if (left > 0) return 0;
        for (; i < kMaterialSlots - 1 && p[i + 1].id; ++i) p[i] = p[i + 1];
        p[i].id = p[i].count = 0;
        return left;
    }
    u64 data_;
    MaterialCopy* copy_;
};

struct Sent {
    int kinds = 0, items = 0;
    Line<800> kept;                      // "id why, ..."
    char stop[300] = "";                 // why it ended early
};

// Sends every material that may go, one after the other: into the box first, then out of the pouch by what the box took. The game moves the
// slots of the pouch together, so they are read anew each time. Pouch and box must hold as many together as before; when not, the difference is
// put right in the box, and that was the last one.
Sent MoveMaterials(const MaterialStore& store, const char* tag) {
    Sent r;
    Numbers done;
    Slot slots[kMaterialSlots];
    auto keep = [&](i32 id, const char* why) { r.kept.Add("%s%d %s", r.kept.n ? ", " : "", id, why); };
    auto countOf = [&](i32 id) {         // in the pouch, -1 = not readable
        int n = 0;
        if (store.ReadPouch(slots)) return -1;
        for (const Slot& s : slots) if (s.id == id) n += s.count;
        return n;
    };
    while (!r.stop[0]) {
        if (const char* wrong = store.ReadPouch(slots)) {
            Note(r.stop, wrong);
            break;
        }
        i32 id = 0;
        int n = 0;
        for (const Slot& s : slots) {
            if (id || s.id <= 0 || done.Has(s.id)) continue;
            done.of[done.n++] = s.id;
            const ItemFacts f = FactsOf(s.id);
            const bool twice = std::count_if(slots, slots + kMaterialSlots, [&](const Slot& o) { return o.id == s.id; }) > 1;
            if (const char* why = s.count <= 0 ? "empty" : MaterialStays(s, f, twice)) {
                keep(s.id, why);
                Detail("%s: %dx%d stays (kind %d, type %d, flags 0x%llX): %s", tag, s.id, s.count, f.kind, f.type,
                       static_cast<unsigned long long>(f.flags), why);
                continue;
            }
            id = s.id;
            n = s.count;
        }
        if (!id) break;

        const int boxBefore = store.InBox(id);
        if (boxBefore < 0) {
            Note(r.stop, "the box cannot be read");
            break;
        }
        const int left = store.ToBox(id, n), boxFilled = store.InBox(id);
        int moved = n - left, answer = 0;
        const bool filled = left >= 0 && left <= n && boxFilled == boxBefore + moved;
        if (!filled) Note(r.stop, Say("the box answered %d for %dx%d and holds %d after %d", left, id, n, boxFilled, boxBefore));
        else if (!moved) {
            keep(id, "box full");
            continue;
        } else {                         // nothing leaves the pouch before the box shows what it took
            answer = store.ToPouch(id, -moved);
            if (answer > 0 || answer < -moved) Note(r.stop, Say("the pouch answered %d when %d of %d were taken out", answer, moved, id));
            else if (answer) {
                const int back = store.ToBox(id, answer);
                Detail("%s: the pouch gave only %d of %dx%d; the others were taken back out of the box", tag, moved + answer, id, moved);
                if (back) Note(r.stop, Say("the box answered %d when %d of %d were taken back", back, -answer, id));
                moved += answer;
            }
        }
        int pouchNow = countOf(id), boxNow = store.InBox(id);
        const int more = pouchNow + boxNow - (n + boxBefore);
        if (pouchNow < 0 || boxNow < 0) Note(r.stop, Say("the counts of %d cannot be read any more", id));
        else if (more || pouchNow != n - (filled ? moved : 0)) {
            if (!r.stop[0]) Note(r.stop, Say("the counts of %d do not fit: pouch %d -> %d, box %d -> %d", id, n, pouchNow, boxBefore, boxNow));
            if (more && pouchNow <= n && n + boxBefore - pouchNow <= kMostInBox) {
                store.ToBox(id, -more);
                boxNow = store.InBox(id);
                Detail("%s: %d of %d put right in the box, it holds %d now", tag, -more, id, boxNow);
            }
        }
        if (boxNow >= 0) moved = std::clamp(boxNow - boxBefore, 0, n);
        Detail("%s: %dx%d: %d to the box; pouch now %d, box %d -> %d", tag, id, n, moved, pouchNow, boxBefore, boxNow);
        if (moved) {
            ++r.kinds;
            r.items += moved;
        }
        if (filled && left) keep(id, Say("box full (%d left)", left));
        else if (filled && moved < n) keep(id, Say("pouch short (%d left)", n - moved));
    }
    return r;
}

const char* MoveNotNow(u64& data, int quest) {           // for materials and for the room; null = now
    static Stock stock;
    if (gMoving != Check::Good) return Say("not usable (%s)", gMovingOff);
    const int in = OutingQuest();
    int stage, pending;
    if (gStage == 201 || gStage == 202 || IsArena(gStage)) {
        if (!IsArena(gStage)) return Say("arena %d is not in ArenaKeyStages", gStage);
        if (in < 0) return "arena: no quest entered in this outing yet";
        if (gPlaces.blocked.Has(in)) return Say("arena: quest %d is in ArenaKeyBlockedQuests", in);
        if (quest >= 0 && quest != in) return Say("arena: the current quest %d is not the quest %d of this outing", quest, in);
        if (gHeld == gOuting) return "arena: the game held a copy of the pouches earlier in this outing";
    } else if (!IsField(gStage)) {
        return Say("stage %d is not a field", gStage);
    }
    if (!Settled()) return "not settled yet (loading?)";
    const u64 area = Singleton(addr::kSMhAreaPtr);
    if (!area || !Read(area + addr::Area::kStage, stage) || stage != gStage) return "the stage number changed";
    if (!ByteAt(area + addr::Area::kChangePending, pending) || pending) return "a change of the stage is pending";
    if (gQuestOver == gOuting) return "a quest ended in this outing";
    if (gNow - gLoadedAt < gSettle.value) return "the stage was loaded again a moment ago";
    if (const char* why = PouchQuestWhy(quest, in)) return why;
    if (Saving()) return "the game is writing the save data";
    if (!Singleton(addr::kSMhGUIPtr) || !ItemDataThere()) return "not everything that the game's function uses is there";
    data = UserData();
    if (const char* wrong = ReadStock(data, stock)) return wrong;
    return HeldWhy(PouchHeld(data));
}

const char* MaterialText(const MaterialStore& store) {
    Slot slots[kMaterialSlots];
    if (const char* wrong = store.ReadPouch(slots)) return wrong;
    return Contents(slots, kMaterialSlots);
}

bool SendMaterials(bool quiet, const char* by, char* said, int size) {
    static MaterialCopy copy;
    const bool test = gMaterialsLogOnly.On();
    const char* const tag = test ? "MATERIALS (log only)" : "MATERIALS";
    u64 data = 0;
    const int quest = QuestNow();
    const char* why = !gMaterials.On() ? "SendMaterials is off" : MoveNotNow(data, quest);
    if (!why) why = MaterialStore(data, nullptr).ReadPouch(copy.pouch);
    if (!why && !Read(data + kMaterialBox, copy.box)) why = "the material box cannot be read";
    if (!why) why = SlotsWrong(copy.box, kMaterialBoxSlots, "material box", nullptr);
    if (why) {
        Detail("MATERIALS by %s: %s; nothing done", by, why);
        return false;
    }
    const MaterialStore store(data, test ? &copy : nullptr);
    Detail("%s by %s, stage %d, quest %d, action %s: before%s", tag, by, gStage, quest, ActionText(), MaterialText(store));
    const Sent r = MoveMaterials(store, tag);
    Detail("%s: after%s", tag, MaterialText(store));
    if (r.stop[0] && !test) MovingOff(Say("stopped after an answer of the game that was not expected: %s", r.stop));
    if (!r.kinds) {
        Detail("%s by %s: nothing sent; kept [%s]", tag, by, r.kept.s);
        return false;
    }
    Line<1000> t;
    t.Add("%s %d kinds (%d items) to the box; kept [%s]%s%s", test ? "log only: would send" : "sent", r.kinds, r.items, r.kept.s,
          r.stop[0] ? "; stopped: " : "", r.stop);
    Detail("%s by %s: %s", tag, by, t.s);
    if (said) std::snprintf(said, static_cast<std::size_t>(size), "%s", t.s);
    if (quiet || !gMaterialsChat.On()) return true;
    char kinds[12];
    std::snprintf(kinds, sizeof kinds, "%d", r.kinds);
    Line<512> line;
    Fill(line, test ? "[Pouch] Log only: would send {kinds} kinds of materials to the box." : gSayMaterials, {{"{kinds}", kinds}});
    ChatLine(line.s);
    return true;
}

// ---------- waiting for a good moment ----------
bool WantsMoving() { return gRoom.On() || (gMaterials.On() && gMaterialsAt.I() > 0); }

void LookAtGamePickup() {                // every frame: the game's own pickup. One that cannot be read counts as running
    i32 state[5];
    if (gMoving != Check::Good || !IsField(gLastStage) || !WantsMoving()) return;
    const u64 player = MainPlayer();
    if (player && (!Read(player + kPickupStates, state) || std::count(state, state + 5, 2))) gGamePicked = gNow;
}

// The game's window to give up or replace an item. Its confirmation removes whatever is in the chosen slot then, so nothing may move meanwhile.
const char* WindowOpen() {
    const u64 gui = Singleton(addr::kSMhGUIPtr);
    i32 n;
    if (!gui || !Read(gui + kGuiCount, n) || n < 0 || n > 4096) return "the list of windows cannot be read";
    const u64 list = Ptr(gui + kGuiList);
    if (n && !list) return "the list of windows cannot be read";
    for (int i = 0; i < n; ++i) {
        const u64 window = Ptr(list + static_cast<unsigned>(i) * 8ull);
        u64 table;
        u32 flags;
        if (!window || !Read(window, table) || table != Exe() + kReplaceTable) continue;
        if (!Read(window + kWindowFlags, flags)) return "the window \"replace an item\" cannot be read";
        return flags & kWindowOpen ? "the window \"replace an item\" is open or about to open" : nullptr;
    }
    return nullptr;
}
const char* WindowWhy() {                // it must be closed at two looks in a row
    const char* why = WindowOpen();
    const bool pause = gNow - gWindowLook > 0.4;
    gWindowLook = gNow;
    if (why) {
        gWindowClear = -1;
    } else if (gWindowClear < 0 || pause) {
        gWindowClear = gNow;
        why = "the window \"replace an item\" is closed since this look";
    } else if (gNow - gWindowClear < 0.2) {
        why = "the window \"replace an item\" was closed a moment ago";
    }
    return why;
}
const char* BusyWhy() {
    if (InputLocked()) return "a menu has the input";
    if (!MainPlayer()) return "no hunter";
    LookAtGamePickup();
    return gNow - gGamePicked < 2 ? "the game picks something up or just did" : nullptr;
}

bool WindowCanBeSeen() {                 // checked once per game start
    if (gWindow == Check::NotYet) {
        const u64 first = Ptr(Exe() + kReplaceTable);
        const bool good = CodeIs(kFindWindow, kFindWindowCode) && CodeIs(kWindowTest, kWindowTestCode) && first >= Exe() && first < Exe() + 0x8000000;
        gWindow = good ? Check::Good : Check::Off;
        if (!good)
            Log("the game's code for the window \"replace an item\" is not the expected one: nothing goes to the box without the key or Pickup All");
    }
    return gWindow == Check::Good;
}

bool InFieldNow() { return IsField(gStage) && gStage != 201 && gStage != 202 && gStage == gLastStage && Settled(); }

// Four times a second: sends the materials when the material pouch is nearly full. When nothing could go, only again after 60 seconds, with
// another kind in the pouch or in another stage.
void MaterialsBySelf() {
    if (gMaterialsAt.I() <= 0 || !gMaterials.On() || gMoving != Check::Good || gNow < gMaterialsNext || !WindowCanBeSeen()) return;
    if (!InFieldNow()) {
        gMaterialsSame = false;
        gMaterialsWhy[0] = 0;
        gWindowClear = -1;
        return;
    }
    Slot slots[kMaterialSlots];
    if (MaterialStore(UserData(), nullptr).ReadPouch(slots)) return;
    const int free = static_cast<int>(std::count_if(slots, slots + kMaterialSlots, [](const Slot& s) { return !s.id; }));
    const char* trigger = free <= gMaterialsAt.I() ? Say("%d free slots", free) : nullptr;
    for (int i = 0; i < kMaterialSlots && !trigger; ++i) {
        const Slot& s = slots[i];
        if (s.id <= 0) continue;
        const ItemFacts f = FactsOf(s.id);
        const bool twice = std::count_if(slots, slots + kMaterialSlots, [&](const Slot& o) { return o.id == s.id; }) > 1;
        if (NearLimit(s.count, f.limit) && !MaterialStays(s, f, twice)) trigger = Say("%d %d/%d near its carry limit", s.id, s.count, f.limit);
    }
    if (!trigger) {
        gMaterialsSame = false;
        gMaterialsWhy[0] = 0;
        return;
    }
    i32 kinds[kMaterialSlots + 1] = {gStage};
    for (int i = 0; i < kMaterialSlots; ++i) kinds[i + 1] = slots[i].id;
    std::sort(kinds + 1, std::end(kinds));
    if (gMaterialsSame && gNow < gMaterialsSameUntil && !std::memcmp(kinds, gMaterialsKinds, sizeof kinds)) return;
    u64 data;
    const char* why = WindowWhy();
    if (!why) why = BusyWhy();
    if (!why) why = MoveNotNow(data, QuestNow());
    if (why) {
        if (Note(gMaterialsWhy, why)) Detail("MATERIALS by itself (%s): not now: %s", trigger, why);
        return;
    }
    gMaterialsWhy[0] = 0;
    char by[120];                        // not Say(): a text of it does not last until the end, with a reason for every kind that stays
    std::snprintf(by, sizeof by, "itself, %s", trigger);
    const bool logOnly = gMaterialsLogOnly.On(), sent = SendMaterials(logOnly, by, nullptr, 0);
    if (!sent || logOnly) {
        gMaterialsSame = true;
        std::memcpy(gMaterialsKinds, kinds, sizeof kinds);
        gMaterialsSameUntil = gNow + (logOnly ? 30 : 60);
    }
    if (sent || logOnly) gMaterialsNext = gNow + (logOnly ? 30 : 3);
}

// ---------- room for pickups ----------
double gLocked = -100;                   // a menu had the input
double gUsed = -100;                     // something in the pouch went down
double gBoxNext, gRoomNext, gRoomSameUntil;
Counts gRoomSame;                        // could not be sent
char gRoomWhy[200];
bool gRoomOff;

void TrimPicked(const Slot* items) {     // never more than the pouch holds
    const Counts have = Movable(items, kItemSlots, true);
    for (int i = gPicked.n - 1; i >= 0; --i) {
        gPicked.of[i].count = std::min(gPicked.of[i].count, have.Of(gPicked.of[i].id));
        if (gPicked.of[i].count <= 0) gPicked.Remove(i);
    }
}

// Nothing went down in the 0.15 s after it: it was picked up. The rest waits on.
void SettlePicked() {
    int left = 0;
    for (int i = 0; i < gMaybeCount; ++i) {
        if (gNow - gMaybe[i].at < 0.15) gMaybe[left++] = gMaybe[i];
        else gPicked.Add(gMaybe[i].id, gMaybe[i].count, true);
    }
    gMaybeCount = left;
}

// Two frames in a row. What went up was picked up, unless something went down at the same time (crafted), a menu had the input a moment ago, or
// the box holds fewer of it (taken out at a camp). In doubt it does not count and stays in the pouch.
void NotePicked(const Slot* was, const Stock& now) {
    Counts d;
    for (int i = 0; i < kItemSlots; ++i) if (now.pouch.item[i].id > 0) d.Add(now.pouch.item[i].id, now.pouch.item[i].count);
    for (int i = 0; i < kItemSlots; ++i) if (was[i].id > 0) d.Add(was[i].id, -was[i].count);
    bool used = false;
    for (int i = 0; i < d.n; ++i) used |= d.of[i].count < 0;
    if (used) {
        gUsed = gNow;
        SettlePicked();                                  // what waited long enough was picked up, whatever goes down now
        gMaybeCount = 0;
    } else if (gNow - gUsed >= 0.15 && gNow - gLocked >= 0.5 && gBoxSeen) {
        for (int i = 0; i < d.n; ++i) {
            const auto [id, count] = d.of[i];
            if (count > 0 && !Untouchable(id) && BoxCount(now.itemBox, id) >= BoxCount(gBoxBefore, id) &&
                gMaybeCount < static_cast<int>(std::size(gMaybe)))
                gMaybe[gMaybeCount++] = {id, count, gNow};
        }
    }
    TrimPicked(now.pouch.item);
}

// What goes: kinds that were not there at the start and were all picked up (each one frees a slot), when few slots are free; and what was picked
// up of an item near its carry limit, down to the count at the start. Never more than the box can take.
Counts RoomPlan(const Slot* items, const Slot* box, const char*& trigger) {
    const Counts have = Movable(items, kItemSlots, true), start = Movable(gStart.is.item, kItemSlots, true);
    const int free = static_cast<int>(std::count_if(items, items + kItemSlots, [](const Slot& s) { return !s.id; }));
    Counts plan;
    Line<200> why;
    for (int i = 0; i < gPicked.n; ++i) {
        const i32 id = gPicked.of[i].id;
        const int h = have.Of(id), st = start.Of(id), n = std::min({gPicked.of[i].count, h - st, BoxRoom(box, id)});
        if (n <= 0 || (st > 0 && !gExtras.On())) continue;
        const int limit = FactsOf(id).limit;
        const bool full = NearLimit(h, limit), slot = free <= gRoomAt.I() && !st && n == h;
        if (!full && !slot) continue;
        plan.Add(id, n, true);
        if (full) why.Add("%d %d/%d near its carry limit, ", id, h, limit);
    }
    trigger = Say("%s%d free slots", why.s, free);
    return plan;
}

int ToBox(Stock& s, i32 id, int n) {     // first from the slots that did not hold it at the start, from the back. Gives how many went
    int moved = 0;
    for (const bool startSlots : {false, true}) {
        for (int i = kItemSlots - 1; i >= 0 && moved < n; --i) {
            Slot& p = s.pouch.item[i];
            if (p.id != id || p.count <= 0 || (gStart.is.item[i].id == id) != startSlots) continue;
            const int part = BoxAdd(s.itemBox, id, std::min(p.count, n - moved));
            if (part <= 0) return moved;
            p.count -= part;
            if (!p.count) p.id = 0;
            moved += part;
        }
    }
    return moved;
}

bool SendPicked(u64 data, const Counts& plan, const char* trigger) {             // true when something went
    static Stock before, after;
    if (const char* wrong = ReadStock(data, before)) {
        Detail("ROOM: %s", wrong);
        return false;
    }
    Detail("ROOM (%s), stage %d, action %s: before%s", trigger, gStage, ActionText(), Contents(before.pouch.item, kItemSlots));
    int kinds = 0;
    for (int i = 0; i < plan.n; ++i) {
        const auto [id, n] = plan.of[i];
        const int picked = gPicked.Find(id);
        const ItemFacts f = FactsOf(id);
        if (f.kind != 0 || f.type != 0 || f.flags < 0 || (f.flags & 0x2023) || Untouchable(id)) {        // only plain items of the item pouch
            Detail("ROOM: %dx%d stays (kind %d, type %d, flags 0x%llX)", id, n, f.kind, f.type, static_cast<unsigned long long>(f.flags));
            gPicked.Remove(picked);
            continue;
        }
        after = before;
        const int moved = ToBox(after, id, n);
        if (moved && !Commit(data, before, after)) {
            gRoomOff = true;
            Log("room for pickups is off until the game is restarted");
            break;
        }
        before = after;
        Detail("ROOM: %dx%d: %d to the box (it holds %d now)", id, n, moved, BoxCount(after.itemBox, id));
        kinds += moved > 0;
        if (gPicked.of[picked].count <= moved) gPicked.Remove(picked);
        else gPicked.of[picked].count -= moved;
    }
    Detail("ROOM: after%s", Contents(before.pouch.item, kItemSlots));
    OwnWrite();
    if (kinds && gRoomChat.On()) {
        char number[12];
        std::snprintf(number, sizeof number, "%d", kinds);
        Line<512> t;
        Fill(t, gSayRoom, {{"{kinds}", number}});
        ChatLine(t.s);
    }
    return kinds > 0;
}

void RoomBySelf() {                      // four times a second
    if (!gRoom.On() || gRoomOff || gMoving != Check::Good || !gData) return;
    SettlePicked();
    if (!gPicked.n || gNow < gRoomNext) return;
    if (!InFieldNow() || !gStart.known || gStartDue || gStart.outing != gOuting || !WindowCanBeSeen()) return;
    Slot items[kItemSlots];
    static Slot box[kBoxSlots];
    if (!Read(gData + kStock, items) || !Read(gData + kStock + offsetof(Stock, itemBox), box)) return;
    TrimPicked(items);
    const char* trigger;
    const Counts plan = RoomPlan(items, box, trigger);
    if (!plan.n) {
        gRoomSame.n = 0;
        gRoomWhy[0] = 0;
        return;
    }
    if (gNow < gRoomSameUntil && plan.n == gRoomSame.n &&
        !std::memcmp(plan.of, gRoomSame.of, static_cast<std::size_t>(plan.n) * sizeof plan.of[0]))
        return;
    u64 data = 0;
    const char *brief, *why = WindowWhy();
    if (!why) why = BusyWhy();
    if (!why) why = MoveNotNow(data, QuestNow());
    if (!why) why = NotOwnPouchNow(data, brief);
    if (why) {
        if (Note(gRoomWhy, why)) Detail("ROOM (%s): not now: %s", trigger, why);
        return;
    }
    gRoomWhy[0] = 0;
    gRoomSame = plan;
    if (SendPicked(data, plan, trigger)) gRoomSame.n = 0;
    gRoomNext = gNow + 3;
    gRoomSameUntil = gNow + 60;
}

// ---------- outings, and coming home ----------
void NotDone(int outing, const char* brief) {            // one chat line per outing at most; brief null = none, because the settings wanted it so
    if (gHomeLogOnly.On() || gHomeChat.I() == kNever || !brief || gTold == outing) return;
    gTold = outing;
    gTellBrief = brief;
}

void StageChanged(int from, int to) {
    const bool out = IsOut(to), wasOut = IsOut(from);
    if (out && !wasOut) {
        ++gOuting;
        gOutingAt = gNow;
        gStartDue = true;
        gDepartSeen.there = gTownSeen.there && gNow - gTownSeen.at < 10;
        gDepart = gTown;
        gFrozen = false;
        Detail("outing %d begins in stage %d", gOuting, to);
    }
    if (!out) gStartDue = false;
    if (gDue && !out && IsTown(to)) {    // another town before the reset ran: it waits for this one
        gDueAt = gNow;
        gReadyAt = -1;
        gMenuWasShut = false;
        gWaitWhy[0] = 0;
        Detail("town: still due, the hunter went on to %d", to);
    } else if (gDue) {
        gDue = false;
        Detail("the reset in town was not done: the stage changed to %d before it ran (it waited: %s)", to, gWaitWhy);
        NotDone(gDueOuting, gDueNever ? nullptr : out ? "you left town before it ran" : "the area changed before it ran");
    }
    if (!wasOut || out) return;
    ForgetPicked();
    gOutingEnd = gNow;
    Detail("outing %d ends in stage %d%s", gOuting, to,
           !IsTown(to) ? ", not a town" : !gPlaces.from.Has(from) ? ", but the last stage is not in AutoRestoreFrom" : "");
    if (!IsTown(to) || !gPlaces.from.Has(from) || !gHome.On()) return;
    gDue = true;
    gDueAt = gNow;
    gReadyAt = -1;
    gMenuWasShut = false;
    gWaitWhy[0] = 0;
    gDueFrom = from;
    gDueOuting = gOuting;
    gDueNever = !gHomeExpeditions.On() && gQuestAt < gOutingAt;
}

// The pouch must be the same as in town: otherwise the game handed out another one.
void CheckDeparture() {
    if (!gDepartSeen.there) return MarkBad("the pouch in town before leaving was not read", "the pouch was not checked before leaving");
    const char* const d = Differences(gDepart, gStart.is);
    if (*d) return MarkBad(Say("the pouch changed on the way out (%s)", d), "the pouch changed on the way out");
    gDepartGood = gOuting;
    Detail("outing %d: the contents are those from town", gOuting);
}

// Two frames in a row. In an arena there is no box and no gathering, and crafting changes 3 kinds at most: 4 or more mean another pouch.
void ComparePouch(const Pouches& was, const Pouches& is, bool town) {
    int kinds;
    const char* const d = Differences(was, is, &kinds);
    if (!kinds) return;
    Detail("the pouch changed in stage %d: %s", gLastStage, d);
    if (kinds >= 4 && !town && !IsField(gLastStage))
        MarkBad(Say("the pouch was replaced in stage %d (%d item kinds at once: %s)", gLastStage, kinds, d),
                "the pouch was replaced during the quest");
}

// Every frame, while no change of the stage is pending: keeps the pouch as it is now.
void Watch() {
    int stage, pending;
    if ((!gHome.On() && !gRoom.On()) || !gArea || !gData) return;
    if (gRoom.On() && InputLocked()) gLocked = gNow;
    if (!Read(gArea + addr::Area::kStage, stage) || stage != gLastStage || !ByteAt(gArea + addr::Area::kChangePending, pending) || pending) return;
    if (IsOut(gLastStage)) {
        if (gStart.outing != gOuting || !Read(gData + kStock, *gFieldNext)) return;
        if (gFieldSeen.there && gFieldOuting == gOuting && std::memcmp(&gField->pouch, &gFieldNext->pouch, sizeof(Pouches)) != 0) {
            ComparePouch(gField->pouch, gFieldNext->pouch, false);
            if (gRoom.On()) NotePicked(gField->pouch.item, *gFieldNext);
        }
        if (gRoom.On() && gNow >= gBoxNext) {            // after the comparison, which needs the box from before
            gBoxNext = gNow + 0.25;
            std::memcpy(gBoxBefore, gFieldNext->itemBox, sizeof gBoxBefore);
            gBoxSeen = true;
        }
        std::swap(gField, gFieldNext);
        gFieldOuting = gOuting;
        gFieldSeen = {true, gNow};
    } else if (gHome.On() && gLastStage > 0) {
        if (gFrozen && gNow - gFrozenAt < 30) return;
        gFrozen = false;
        Pouches now;
        if (!Read(gData + kStock, now)) return;
        if (gTownSeen.there && gNow < gWatchTownUntil && std::memcmp(&gTown, &now, sizeof now) != 0) ComparePouch(gTown, now, true);
        gTown = now;
        gTownSeen = {true, gNow};
    }
}

const char* AreaNotReady(u64 area) {     // null = the stage and all its areas are loaded
    int b, n;
    u64 jump;
    if (!area) return "no area data";
    if (!ByteAt(area + addr::Area::kChangePending, b) || b) return "a change of the stage is pending";
    if (!Read(area + addr::Area::kJump, jump) || jump) return "a jump is pending";
    if (!ByteAt(area + addr::Area::kRebuild, b) || b) return "the areas are being rebuilt";
    if (!Read(area + addr::Area::kAreaCount, n) || n < 1 || n > 8) return "the number of areas is not known";
    for (int i = 0; i < n; ++i) {
        const u64 one = Ptr(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8ull);
        if (!one || !ByteAt(one + addr::Area::kAreaLoaded, b) || !b) return "an area is still loading";
    }
    return nullptr;
}
const char* TownNotReady() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    int town;
    if (const char* why = AreaNotReady(area)) return why;
    if (!ByteAt(area + addr::Area::kTown, town) || town != 1) return "this is no town yet";
    if (!Settled()) return "the hunter is not there yet";
    if (gFrozen) return "the hunter is departing";
    return Saving() ? "the game is writing the save data" : nullptr;
}

const char* QuestWhy(int quest, bool fromArena, const char*& brief) {            // why the contents of this outing may be a pouch that was handed out
    if (quest >= 0 && gPlaces.blocked.Has(quest)) {
        brief = "a quest with fixed equipment";
        return Say("quest %d of this outing is in ArenaKeyBlockedQuests", quest);
    }
    if (!fromArena) return nullptr;
    if (!gPlaces.blocked.good) return brief = "ArenaKeyBlockedQuests cannot be read";
    if (quest >= 0) return nullptr;
    brief = "the quest is not known";
    return "the quest of this arena outing is not known";
}

// The hunter is home: puts the pouches back, unless they were changed by something else than the hunter's own use.
void ResetInTown() {
    static Stock now, after;
    const bool test = gHomeLogOnly.On();
    const u64 data = UserData();
    const int quest = OutingQuest(), held = PouchHeld(data);
    const char* const tag = test ? "TOWN (log only)" : "TOWN";
    Detail("%s: from stage %d to %d, %.1f s after the change (contents of \"%s\", outing %d, quest %d, pouch flag %d)", tag, gDueFrom, gLastStage,
           gNow - gDueAt, gStart.why, gDueOuting, quest, held);

    // the pouch at the end of the outing: as the quest was left, when the hunter went home right after that, else the last frame there
    const bool asLeft = gLeft == gDueOuting && gOutingEnd - gLeftAt <= 3 && gLeaveSeen.there;
    const Stock& end = asLeft ? gLeave : *gField;
    const char *why = nullptr, *brief = nullptr, *changed = "";          // brief null = no chat line
    bool atStart = false;
    if (gDueNever) {
        why = "no quest was started in this outing (AutoRestoreAfterExpeditions is off)";
    } else if ((why = NotOwnPouch(-1, quest, held, gHeld == gDueOuting, brief)) || (why = QuestWhy(quest, !IsField(gDueFrom), brief))) {
        // (the quest that the game has now is one for the next outing)
    } else if (!gStart.known || gStart.outing != gDueOuting) {
        why = "the start contents of this outing were not remembered";
        brief = "the starting contents were not remembered";
    } else if (gBad == gDueOuting) {
        why = gBadWhy;
        brief = gBadBrief;
    } else if (gDepartGood != gDueOuting) {
        why = "the start contents were not checked on the way out (AutoRestore was turned on during this outing?)";
        brief = "it was turned on during this outing";
    } else if (const char* wrong = ReadStock(data, now)) {
        why = wrong;
        brief = "the pouch data could not be checked";
    } else if (!gFieldSeen.there || gFieldOuting != gDueOuting) {
        why = "the pouch at the end of the outing was not read";
        brief = "the pouch was not checked at the end of the outing";
    } else {
        Detail("at the end of the outing (%.2f s ago%s) items:%s", gNow - (asLeft ? gLeaveSeen.at : gFieldSeen.at),
               asLeft ? ", as the quest was left" : "", Contents(end.pouch.item, kItemSlots));
        Detail("at the end of the outing ammo:%s", Contents(end.pouch.ammo, kAmmoSlots));
        Detail("now items:%s", Contents(now.pouch.item, kItemSlots));
        Detail("now ammo:%s", Contents(now.pouch.ammo, kAmmoSlots));
        changed = Differences(end.pouch, now.pouch);
        if (*changed) {                  // the game or another mod put something back: nothing to say when it holds the contents from the start
            Pouches start = gStart.is;
            if (!gAmmo.On()) std::memcpy(start.ammo, now.pouch.ammo, sizeof start.ammo);
            atStart = !*Differences(start, now.pouch);
            why = Say("the pouch changed on the way home (%s)", changed);
            brief = atStart ? nullptr : "the pouch changed on the way home";
        }
    }
    if (why) {
        Detail("%s: nothing done: %s%s", tag, why, atStart ? "; it holds the contents from the start already" : "");
        if (test && *changed) {          // what it would have done with the pouch from the end of the outing
            Result r;
            after = end;
            ResetBoth(after, r, "copy item", "copy ammo");
            const char* const same = Differences(after.pouch, now.pouch);
            Detail("%s: from the end of the outing it would have done: %s; the pouch now %s%s", tag, ResultText(r),
                   *same ? "differs from that: " : "is the same", same);
        }
        if (test) HomeLine(Say("[Pouch] Log only: the automatic put-back would do nothing (%s).", why));
        else NotDone(gDueOuting, brief);
        return;
    }

    after = now;
    Result r;
    ResetBoth(after, r, test ? "copy item" : "item", test ? "copy ammo" : "ammo");
    if (!test && !Commit(data, now, after)) return NotDone(gDueOuting, "the pouch could not be written");
    Detail("%s: after items:%s", tag, Contents(after.pouch.item, kItemSlots));
    Detail("%s: after ammo:%s", tag, Contents(after.pouch.ammo, kAmmoSlots));
    Detail("%s: %s", tag, r.Nothing() ? "the pouch held the contents from the start already" : ResultText(r));
    if (!test) {                         // so that this change is not taken for one by something else
        gTown = after.pouch;
        gTownSeen = {true, gNow};
    }
    if (gHomeChat.I() == kWhenChanged ? r.Nothing() : !r.missing.n && !r.kept.n) return;
    Line<800> t;
    if (!test) Compose(t, gSayHome, r);
    else {
        t.Add("[Pouch] Log only, nothing was changed. It would send %d kinds to the box and take %d kinds from the box", r.stored.n, r.taken.n);
        if (r.missing.n) t.Add("; %d kinds would be short.", r.missing.n);
        else t.Add(".");
    }
    HomeLine(t.s);
}

void WaitForTown() {                     // four times a second while the reset is due
    if (!gHome.On()) {
        gDue = false;
        Detail("the reset in town was switched off while it waited");
        return;
    }
    const double most = 90 + gSettle.value + gHomeDelay.value;
    // A menu that the player opened here (the item box, a loadout) is waited for, however long it takes. Input that was never free since the
    // arrival is waited for 10 seconds only.
    const bool locked = InputLocked();
    if (!locked && Settled()) gMenuWasShut = true;
    if (gReadyAt >= 0 && locked && (gMenuWasShut || gNow - gReadyAt < 10)) {
        if (Note(gWaitWhy, "a menu is open")) Detail("town: waiting: a menu is open");
        gMenuAt = gNow;
        return;
    }
    if (gNow - std::max(gDueAt, gMenuAt) > most) {
        gDue = false;
        Detail("the reset in town was given up: the town was not ready in %.0f s (%s)", most, gWaitWhy);
        NotDone(gDueOuting, gDueNever ? nullptr : "the town was not ready in time");
        return;
    }
    if (const char* why = TownNotReady()) {
        if (Note(gWaitWhy, why)) Detail("town: waiting: %s (%.2f s after the change)", why, gNow - gDueAt);
        gReadyAt = -1;
        return;
    }
    if (gReadyAt < 0) {
        gReadyAt = gNow;
        Note(gWaitWhy, "ready");
        Detail("town: ready %.2f s after the change", gNow - gDueAt);
        if (locked) return;
    }
    if (gNow - std::max(gReadyAt, gMenuAt) < gHomeDelay.value) return;
    gDue = false;
    gWatchTownUntil = gNow + 30;
    ResetInTown();
}

// The line that waits is shown once the hunter stands in a loaded stage, or after 30 seconds without a change of the stage.
void TellNotDone() {
    if (!gTellBrief || gStage <= 0 || gStage != gLastStage || !Settled()) return;
    const u64 area = Singleton(addr::kSMhAreaPtr);
    int pending;
    if (AreaNotReady(area) && !(gNow - gStageSince >= 30 && area && ByteAt(area + addr::Area::kChangePending, pending) && !pending)) return;
    char key[32];
    KeyName(gKey, key, sizeof key);
    Line<800> t;
    Fill(t, IsOut(gStage) ? gSayHomeNotOut : gSayHomeNot, {{"{why}", gTellBrief}, {"{key}", key}});
    gTellBrief = nullptr;
    if (!gHomeLogOnly.On()) HomeLine(t.s);
}

// ---------- every frame ----------
bool gWorks;                             // between start and stop
bool gWasOff;                            // switched off, or the lists of places were changed

// The game loads the stage again in which the hunter is. The number of the stage stays the same then. For one frame the change is pending, after
// that one of the areas is not loaded, for some seconds.
bool SameStageLoads() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    int stage, wanted, n, b;
    if (!area || !Read(area + addr::Area::kStage, stage) || stage != gLastStage || !Read(area + addr::Area::kStageWanted, wanted) || wanted != stage)
        return false;
    if (ByteAt(area + addr::Area::kChangePending, b) && b) return true;
    if (!Read(area + addr::Area::kAreaCount, n)) return false;
    for (int i = 0; i < n && i < 8; ++i) {
        const u64 one = Ptr(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8ull);
        if (one && ByteAt(one + addr::Area::kAreaLoaded, b) && !b) return true;
    }
    return false;
}

// Only in a field, and only after a quest that reached its goal: the game takes pouch and box back to the departure when a quest is given up,
// and when it does that is not known.
bool MayWorkAgain() { return gQuestOver == gOuting && gGoal && IsField(gLastStage) && gLastStage != 201 && gLastStage != 202; }
void WorkAgain(const char* why) {
    gQuestOver = -1;
    gLoadedAt = gNow;
    Detail("%s in stage %d (outing %d): materials and room for pickups go on", why, gLastStage, gOuting);
}

// After the goal the hunter can still walk about until the count-down is over, alone and online. The results come after it.
void QuestPlace() {
    constexpr int kCountDown = 4;        // QuestState::phase: 4 = the count-down after the end of a quest
    QuestState quest;
    const bool known = GetQuest(quest);
    if (known && quest.state > addr::Quest::Running && quest.phase > kCountDown && gQuestOver != gOuting && IsOut(gLastStage)) {
        gQuestOver = gOuting;
        Detail("quest %d: the results begin in stage %d (outing %d)", quest.id, gLastStage, gOuting);
    }
    if (!MayWorkAgain() && !gLoadsAgain) return;
    const bool loads = SameStageLoads();
    if (MayWorkAgain() && loads && known && quest.state <= addr::Quest::Accepted) {
        gLoadsAgain = true;
        WorkAgain("the stage is loaded again after the quest");
    }
    if (loads && gLoadsAgain) gLoadedAt = gNow;
    else if (gNow - gLoadedAt >= gSettle.value) gLoadsAgain = false;
}

// Quest events of the last frame, also while the mod is switched off.
void QuestEvents() {
    // On a quest: the copy of the pouch in town stays as it is, so that a pouch the game hands out now is noticed. The game asks for the change of
    // the stage first and hands out the pouch in the same call.
    int wanted;
    const u64 area = Singleton(addr::kSMhAreaPtr);
    const bool departing = QuestDeparting() && Read(area + addr::Area::kStageWanted, wanted) && IsOut(wanted);
    if (departing && !gDeparting && gEnabled.On() && !IsOut(gLastStage)) {
        gFrozen = true;
        gFrozenAt = gNow;
        Detail("the quest departs from stage %d to %d", gLastStage, wanted);
    }
    gDeparting = departing;

    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        if (e == QuestEvent::Accepted || e == QuestEvent::Cancelled) continue;
        if (e == QuestEvent::Entered) {
            gQuestAt = gNow;
            gQuestId = gQuest.id;
            Detail("quest %d entered (outing %d)", gQuest.id, gOuting);
            if (MayWorkAgain()) WorkAgain("a new quest");
            gGoal = false;
            continue;
        }
        const bool out = IsOut(gLastStage);
        if (e == QuestEvent::Left && out) {              // the last copy is from before the game gives a pouch back
            gLeft = gOuting;
            gLeftAt = gNow;
            gLeaveSeen = gFieldSeen;
            gLeaveSeen.there &= gFieldOuting == gOuting;
            if (gLeaveSeen.there) gLeave = *gField;
        }
        if (e == QuestEvent::GoalReached) gGoal = gQuestOver != gOuting;
        else if (e != QuestEvent::Left) gGoal = false;
        if (out && e != QuestEvent::GoalReached) gQuestOver = gOuting;
        Detail("quest %d %s in stage %d (outing %d)", gQuest.id,
               e == QuestEvent::Left ? "left" : e == QuestEvent::GoalReached ? "reached its goal" : "over", gLastStage, gOuting);
    }
    QuestPlace();
}

// Switched on again: nothing was watched meanwhile. The contents may be a pouch that was handed out, so they are forgotten, and the quest may be
// over. A mark for a quest with its own pouch stays.
void BackAgain() {
    const int stage = Stage();
    if (stage < 0) return;               // no area data yet: again in the next frame
    gWasOff = false;
    const bool held = gHeld == gOuting;
    ++gOuting;
    gOutingAt = gGamePicked = gStageSince = gNow;
    gStage = gLastStage = stage;
    if (held) gHeld = gOuting;
    gGoal = gLoadsAgain = false;
    if (IsField(stage)) gQuestOver = gOuting;
    ForgetCopies();
    ForgetStart();
    Detail("on again in stage %d: the contents are not known until the next outing or Ctrl + the key, and no materials go before it", stage);
}

void LookAtPouchFlag() {
    const int held = PouchHeld(gData);
    if (held != gHeldLast) Detail("pouch flag %d -> %d in stage %d (outing %d)", gHeldLast, held, gLastStage, gOuting);
    gHeldLast = held;
    if (held <= 0 || !IsOut(gLastStage)) return;
    gHeld = gOuting;
    if (gHome.On()) MarkBad(Say("the game held a pouch backup in stage %d (byte %d: a fixed pouch)", gLastStage, held), "a quest with a fixed pouch");
}

void Look() {                            // four times a second
    gArea = Singleton(addr::kSMhAreaPtr);
    const int stage = Stage();
    if (stage != gStage) {
        Detail("stage %d -> %d", gStage, stage);
        if (stage >= 0 && stage != gLastStage) {
            StageChanged(gLastStage, stage);
            gLastStage = stage;
        }
        gStage = stage;
        gStageSince = gNow;
    }
    if (const u64 player = MainPlayer(); player != gPlayer) {
        gPlayer = player;
        gPlayerSince = gNow;
    }
    if (gStartDue && IsOut(gStage) && Settled()) {
        gStartDue = false;
        if (!Remember(Say("stage %d", gStage))) ForgetStart();
        else if (gHome.On()) CheckDeparture();
    }
    gData = IsOut(gLastStage) || (gHome.On() && gLastStage > 0) ? UserData() : 0;
    if (gData) LookAtPouchFlag();
    if (gDue) WaitForTown();
    if (gTellBrief) TellNotDone();
    if ((gMaterials.On() || gRoom.On()) && gMoving == Check::NotYet) CheckMoving();
    MaterialsBySelf();
    RoomBySelf();
}

void Tick() {
    gNow = Seconds();
    if (gSave.Poll()) {                  // another hunter. An outing that began since the title screen is his: it still counts
        const bool due = gStartDue;
        ForgetStart();
        gStartDue = due;
        ForgetCopies();
        gHeld = -1;
        Detail("save slot %d: the contents are forgotten", SaveSlot());
    }
    QuestEvents();
    if (!gEnabled.On()) {
        gWasOff = true;
        return;
    }
    if (gWasOff) BackAgain();
    if (gNow >= gNextLook) {
        gNextLook = gNow + 0.25;
        Look();
    }
    Watch();
    LookAtGamePickup();
    LookAtKey();
}

// ---------- for Pickup All, in the game's main thread ----------
bool Ready() {
    const char* brief;
    gNow = Seconds();
    return gWorks && gEnabled.On() && !gWasOff && gKey && IsField(gStage) && Settled() && gStart.known && !gStartDue && !Saving() &&
           !NotOwnPouchNow(UserData(), brief);
}

int StartCount(int item) {
    static Stock now;
    if (!Ready() || Untouchable(item)) return -1;        // -1 also when a reset would not make it fewer
    if (ReadStock(UserData(), now) || !BoxRoom(now.itemBox, item)) return -1;
    int n = 0;
    for (const Slot& s : gStart.is.item) if (s.id == item) n += s.count;
    return n && !gExtras.On() ? -1 : n;
}

// Slots with an item that was not there at the start become free when the box can take all of it. The refill takes a slot for every item of the start
// that has none now and is in the box.
bool FreesSlot() {
    static Stock now;
    if (!Ready() || ReadStock(UserData(), now)) return false;
    const Counts start = Movable(gStart.is.item, kItemSlots, true), all = Movable(now.pouch.item, kItemSlots, true);
    Counts have;
    int free = 0;
    for (const Slot& s : now.pouch.item) {
        if (s.id <= 0 || s.count <= 0) continue;
        have.Add(s.id, 1);
        free += !Untouchable(s.id) && start.Find(s.id) < 0 && BoxRoom(now.itemBox, s.id) >= all.Of(s.id);
    }
    for (int i = 0; i < start.n && gRefill.On(); ++i) free -= have.Find(start.of[i].id) < 0 && BoxCount(now.itemBox, start.of[i].id) > 0;
    return free > 0;
}

bool ResetNow(bool quiet, const char* by, char* said, int size) {
    if (said && size > 0) said[0] = 0;
    return Ready() && Reset(quiet, by && *by ? by : "another mod", size > 0 ? said : nullptr, size);
}

bool SendMaterialsNow(bool quiet, const char* by, char* said, int size) {
    if (said && size > 0) said[0] = 0;
    gNow = Seconds();
    return gWorks && gEnabled.On() && !gWasOff && SendMaterials(quiet, by && *by ? by : "another mod", size > 0 ? said : nullptr, size);
}

links::Pouch gOffer{StartCount, FreesSlot, ResetNow, SendMaterialsNow};

// ---------- start, settings ----------
void ReadLists() {
    static char last[6][1024];
    static Places next;
    bool other = !gWorks;
    int i = 0;
    for (const char* text : {gFieldText, gArenaText, gFromText, gTownText, gBlockedText, gKeepText}) other |= Note(last[i++], text);
    if (!other) return;
    next = {ReadNumbers(gFieldText, "FieldStages"), ReadNumbers(gArenaText, "ArenaKeyStages"), ReadNumbers(gFromText, "AutoRestoreFrom"),
            ReadNumbers(gTownText, "TownStages"), ReadRanges(gBlockedText, sizeof gBlockedText)};
    if (!(next == gPlaces)) {
        gPlaces = next;
        if (gWorks) gWasOff = true;
        if (!next.blocked.good && next.arenas.n) Log("ArenaKeyBlockedQuests cannot be read completely: nothing works in the arenas");
        if (gHome.On() && !next.towns.n) Log("TownStages is empty: the reset in town never runs");
    }
    gKeep = ReadNumbers(gKeepText, "MaterialKeepIds");
}

void Changed() {
    ReadLists();
    // together with Ctrl the key has another meaning, so a combination cannot be used. The menu does not take one, but the file can have it
    const int key = gKeySetting.I(), before = gKey;
    gKey = key & (kCtrl | kShift | kAlt) ? 0 : key;
    if (!gKey && (before || !gWorks))
        Log("there is no single key in the setting Key: the key and the reset for Pickup All do nothing, the rest works");
}

bool Start() {
    gWorks = true;
    Offer(links::kPouch, &gOffer);
    return true;
}

void Stop() { gWorks = false; }

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "PouchResetKey", .version = MOD_VERSION, .splDll = "PouchResetKey.dll", .titleEn = "Pouch Reset Key", .titleJa = "ポーチを戻すキー",
    .aboutEn = "One key puts your pouches back to what you set out with. It is PageDown unless you changed it. Ctrl + the key remembers what you "
               "carry now instead. After turning the mod off and on, do that once or set out again.",
    .aboutJa = "キー 1 つで、ポーチを出発したときの中身に戻します。変えていなければ PageDown です。Ctrl を押しながらキーを押すと、いまの中身を覚えます。"
               "この MOD を切って入れ直したときは、それを 1 回するか、出発し直してください。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
