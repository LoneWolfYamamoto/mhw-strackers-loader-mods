// Auto Meal (AutoMeal), the version for Stracker's Loader.
//
// Eats a canteen meal every time the hunter comes back to town from a quest or an expedition, and once right after the game was started, and pays
// with one Gourmet Voucher, or the canteen's price when there is none (the setting PayWith; in zenny or research points, the setting Currency), as
// if it had been ordered at the canteen. The Palico gets its part as well.
//
// What is eaten: the meal that is ticked in the menu (a set meal of the canteen, one of the game's My Sets, a meal eaten before, or one put
// together in the menu); with nothing ticked, the last meal eaten by hand that can be ordered now. Every meal eaten by hand is remembered. Before
// anything was eaten or ticked it is a set meal, the one with Attack Up when it is served, and the chat says so.
//
// When: about 10 seconds after coming into a town from a quest or an expedition, or into the first town after loading a save (at most once until
// the game is started again, also when another save is loaded). Only when no meal is active, no voucher of the player's own is in use at the
// canteen, and it can be paid for. When the ticked meal cannot be ordered now, nothing is eaten and the chat says why.
//
// Without a Gourmet Voucher: the meal is what the canteen gives now without one (fresh and used ingredients, skills by chance), worked out by
// canteen.h and compared with the game's own functions right before it is eaten; a meal eaten before is cooked again. The price is the game's own.
// Nothing is eaten while the canteen is closed, while a voucher of the party is in use (the canteen is free then), with too little of the chosen
// currency (the other one is never used instead), or when a save has never used the counter and nothing was chosen.
//
// How: the game's own functions do the work: the one that gives a hunter a meal (it also tells the other players), the one that gives the Palico
// its part, the ones that take an item or the price, and the one that closes the canteen after a meal. The meal is looked at again a second later
// and only then paid for. A meal is paid for once or not at all: it is taken off the list before the item is used, and when the number of vouchers
// does not go down by exactly one, the automatic meal stops until the game is started again. The same without a voucher; the game's
// functions leave 0 when there is too little, so the balance is looked at before the meal and again right before it is paid. Every payment is
// announced in the chat.
//
// canteen.h has the canteen's rules, meals.h the list of meals and its files, words.h the texts. This file: the settings, when to act, choosing,
// eating and paying, and the page in the menu.
#include "meals.h"

#include <initializer_list>

namespace {

// ---------- settings ----------
char gLanguage[16] = "en";
char gSayEaten[1024] = "", gSayReminder[1024] = "";
void DrawPage(const Ui& ui);
const char* IfAutoEat(bool);
const char* IfNotify(bool);
const char* IfPaying(bool);
enum { kOnlyVouchers, kVouchersFirst, kAlwaysPay };      // PayWith
constexpr const char* kPayEn[] = {"Gourmet Vouchers only", "Pay when I have no voucher", "Always pay", nullptr};
constexpr const char* kPayJa[] = {"高級お食事券だけ", "券がなければ払う", "いつも払う", nullptr};
constexpr const char* kCurrencyEn[] = {"Zenny", "Research points", nullptr};
constexpr const char* kCurrencyJa[] = {"ゼニー", "調査ポイント", nullptr};

enum { sEnabled, sAutoEat, sEatOnStart, sPayWith, sCurrency, sNotify, sPage, sNotifyFirst, sLanguage, sSayEaten, sSayReminder, sCount };
Setting gSettings[] = {                  // kKeep: the page has no "Reset to default", as in the C# version
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "AutoEat", .flags = kInPanel | kKeep, .value = 1, .en = "Eat after every quest", .ja = "クエストのあとに食べる",
     .helpEn = "How it is paid is set below. Off: only the reminder stays.",
     .helpJa = "払い方は下で選べます。切ると、知らせるだけになります。",
     .iniHelp = "How it is paid is set with PayWith. Off: only the reminder stays."},
    {.section = "Settings", .key = "AutoEatOnStart", .flags = kInPanel | kKeep, .value = 1, .en = "Eat after starting the game",
     .ja = "ゲームを始めたときも食べる", .helpEn = "In the first town you enter, once per game start.",
     .helpJa = "最初に入った町で、ゲームを始めるたびに 1 回食べます。",
     .iniHelp = "In the first town you enter, once per game start. Only while AutoEat is on.", .grey = IfAutoEat},
    {.section = "Settings", .key = "PayWith", .kind = Kind::Choice, .flags = kInPanel | kKeep, .value = kVouchersFirst, .en = "Payment",
     .ja = "支払い",
     .helpEn = "When you cannot pay enough, or while the canteen is closed, nothing is eaten. Always pay leaves your vouchers alone, so it "
               "eats nothing then even if you have some. New ingredients are used once you have opened the canteen.",
     .helpJa = "払う分が足りないときと、食事場が閉まっている間は食べません。いつも払う設定では券を使わないので、券があっても足りなければ食べません。"
               "新しく増えた食材は、食事場を一度開くと使われます。",
     .choicesEn = kPayEn, .choicesJa = kPayJa, .grey = IfAutoEat},
    {.section = "Settings", .key = "Currency", .kind = Kind::Choice, .flags = kInPanel | kKeep, .value = kZenny, .en = "Currency", .ja = "払うもの",
     .helpEn = "The canteen's own price: usually 100 to 300 zenny or 50 to 150 research points, by canteen level. Half on days when the canteen is "
               "half price. The other one is never used instead.",
     .helpJa = "食事場と同じ代金です。ふだんは食事場の段階で、ゼニーなら 100〜300、調査ポイントなら 50〜150 です。食事場が半額の日は半額です。"
               "足りなくても、もう片方では払いません。",
     .choicesEn = kCurrencyEn, .choicesJa = kCurrencyJa, .grey = IfPaying},
    {.section = "Settings", .key = "Notify", .flags = kInPanel | kKeep, .value = 1, .en = "Remind me in the chat", .ja = "チャットで知らせる",
     .helpEn = "When you are in town and no meal is active.", .helpJa = "町にいて、食事の効果がないときに知らせます。"},
    {.section = "Settings", .key = "Page", .kind = Kind::Panel, .panel = DrawPage},
    {.section = "Settings", .key = "NotifyOnFirstLoad", .flags = kAdvanced | kKeep, .value = 1, .en = "Remind me after starting the game",
     .ja = "ゲームを始めたときも知らせる", .helpEn = "The chat reminder also comes in the first town you enter.",
     .helpJa = "最初に入った町でも、チャットで知らせます。", .grey = IfNotify},
    {.section = "Settings", .key = "Language", .kind = Kind::Text, .flags = kIniOnly, .en = "Language of the chat lines", .ja = "チャットの言葉",
     .helpEn = "en = English, ja = Japanese. Follows the language of the F5 menu.", .text = gLanguage,
     .textSize = sizeof gLanguage},
    {.section = "Messages", .key = "MessageEaten", .kind = Kind::Text, .flags = kIniOnly, .en = "Chat line after a meal", .ja = "食べたときの文",
     .helpEn = "Your own text. {name}, {gourmet}, {voucher}, {paid}, {zenny} and {points} are filled in. For meals without a voucher it is used "
               "only when it has {paid}, or {zenny} or {points}, whichever was paid. Empty: the built-in text.",
     .text = gSayEaten, .textSize = sizeof gSayEaten},
    {.section = "Messages", .key = "MessageReminder", .kind = Kind::Text, .flags = kIniOnly, .en = "Chat line of the reminder", .ja = "知らせの文",
     .helpEn = "The same for the reminder, with {name}, {gourmet} and {voucher}.", .text = gSayReminder, .textSize = sizeof gSayReminder},
};
static_assert(std::size(gSettings) == sCount);
const Setting &gEnabled = gSettings[sEnabled], &gAutoEat = gSettings[sAutoEat], &gEatOnStart = gSettings[sEatOnStart],
              &gPayWith = gSettings[sPayWith], &gCurrency = gSettings[sCurrency],
              &gNotify = gSettings[sNotify], &gNotifyFirst = gSettings[sNotifyFirst];
const char* IfAutoEat(bool) { return gAutoEat.On() ? nullptr : ""; }
const char* IfPaying(bool) { return gAutoEat.On() && gPayWith.I() != kOnlyVouchers ? nullptr : ""; }
const char* IfNotify(bool) { return gNotify.On() ? nullptr : ""; }

bool Ja() {                              // the chat and the lists
    const char* const from = gLanguage + std::strspn(gLanguage, " \t");
    return !_strnicmp(from, "ja", 2) && !from[2 + std::strspn(from + 2, " \t")];
}

void SpeakJapanese(bool ja) {            // the chat follows the language of the menu, as in the C# version
    if (ja == Ja()) return;
    std::strcpy(gLanguage, ja ? "ja" : "en");
    SettingChanged();
}
void LanguageStep() {                    // at the start, and when the menu is or was open
    static bool follow = true;
    if (MenuIsOpen()) follow = true;
    else if (!follow) return;
    else follow = false;
    SpeakJapanese(MenuJapanese());
}

// ---------- the state of this mod (game thread, unless it says otherwise) ----------
std::atomic<bool> gReady{false};         // every place in the game was found; also read by the hook
std::atomic<bool> gOn{false};            // the setting Enabled, for the hook
std::atomic<DWORD> gApplying{0};         // the thread in which this mod itself gives a meal now
std::atomic<bool> gEatenByHand{false};   // since the last meal that this mod gave
Text<200> gOff;                          // why the mod is off
double gNow;                             // Seconds() of this tick

MealBook gBook;                          // of the save slot in use
double gMealsChangedAt;                  // the file is written a second later
double gNextScreen;                      // when the lists in the menu are made again

Tables gTables;
bool gTablesRead;
Text<160> gTablesProblem;
double gNextTables;

enum class Rules { NotCompared, Same, Different };
Rules gRules = Rules::NotCompared;       // whether canteen.h gives what the game gives

bool gStopped;                           // something did not add up: no automatic meal until the next start
int gArrivals, gAutoMeals, gPaid, gHandMeals, gReminders, gChats;
int gPaidMeals[2], gPaidSum[2];          // [Currency] meals without a voucher, and how much was paid for them

// ---------- the save and the hunter ----------
constexpr u64 kSaveSize = 0x26CC00, kSaving = 0x1F8D0;
constexpr i32 kGourmetVoucher = 1003, kVoucher = 571;

int CurrentSlot() {                      // 0-2, -1 = none
    const u64 data = Singleton(addr::kSUserDataPtr);
    i32 slot;
    return data && Read(data + addr::Save::kSlot, slot) && slot >= 0 && slot <= 2 && Raw(data + addr::Save::kData) ? slot : -1;
}

u64 SaveData() {                         // of the slot in use, 0 = none or not of the expected size
    static u64 size;
    u32 v;
    if (!size)
        if (const u64 info = FindClass("cUserData"); info && Read(info + addr::Dti::kSize, v)) size = (v & 0x7FFFFFu) * 4ull;
    const int slot = CurrentSlot();
    return size != kSaveSize || slot < 0 ? 0 : Raw(Singleton(addr::kSUserDataPtr) + addr::Save::kData) + static_cast<unsigned>(slot) * kSaveSize;
}

bool Saving() {                          // also when it cannot be told
    const u64 data = Singleton(addr::kSUserDataPtr);
    i32 state;
    return !data || !Read(data + kSaving, state) || state != 0;
}

bool AreaByte(int place, u8 wanted) {    // false also when it cannot be read
    const u64 area = Singleton(addr::kSMhAreaPtr);
    u8 v;
    return area && Read(area + static_cast<unsigned>(place), v) && v == wanted;
}
bool Loading() { return !AreaByte(addr::Area::kChangePending, 0); }
bool TownNotReady() { return Loading() || !AreaByte(addr::Area::kTown, 1); }

u64 MealRecord() {                       // the meal the own hunter has now
    const u64 player = MainPlayer(), effects = player ? Raw(player + 0x7D20) : 0;
    return effects ? Raw(effects + 0x18) : 0;
}
bool ReadMeal(Meal& meal) {
    const u64 record = MealRecord();
    return record && In(record + 8, meal);
}

struct Vouchers { int gourmet = -1, voucher = -1; };     // -1 = the lists cannot be read or do not look as expected
Vouchers CountVouchers() {
    // every list of the save an item can lie in: pouches and box
    static constexpr struct { u32 at; int places; } kLists[] = {{0x38080, 24},  {0x38200, 24},  {0x38380, 24},   {0x38500, 5},
                                                                {0x38A08, 200}, {0x39688, 200}, {0x3A308, 1250}, {0x3F128, 500}};
    static struct { u64 type; i32 id, count; } slots[1250];
    const u64 save = SaveData();
    if (!save) return {};
    i64 gourmet = 0, voucher = 0;
    for (const auto& list : kLists) {
        if (!Read(save + list.at, slots, static_cast<std::size_t>(list.places) * sizeof slots[0])) return {};
        for (int i = 0; i < list.places; ++i) {
            const i32 id = slots[i].id, n = slots[i].count;
            if (id < 0 || id > 20000 || n < 0 || n > 100000) return {};
            if (id == kGourmetVoucher) gourmet += n;
            if (id == kVoucher) voucher += n;
        }
    }
    return {static_cast<int>(std::min<i64>(gourmet, 999999)), static_cast<int>(std::min<i64>(voucher, 999999))};
}

// ---------- without a voucher ----------
enum class Pay { Voucher, Zenny, Points };
Currency Of(Pay pay) { return pay == Pay::Points ? kPoints : kZenny; }
constexpr const char* kMoney[] = {"zenny", "research points"};
const char* MoneyIn(bool ja, Pay pay) { return ja ? kCurrencyJa[Of(pay)] : kMoney[Of(pay)]; }

int Balance(Currency c) {                // of the slot in use, -1 = cannot be read or is no amount the game can have
    const u64 save = SaveData();
    i32 v;
    return save && Read(save + kBalance[c], v) && v >= 0 && v <= 99999999 ? v : -1;
}

// What a meal costs now, by the game's own function. It does not check what it reads, so everything it needs is looked at first. -1 = not known
int MealPrice(Currency c) {
    constexpr u64 kEvents = 0x416DE0, kEventsKnown = 0x41EE90;       // the list of events, 24 bytes each, and a mark behind it
    const u64 online = Raw(gGame.online), data = online ? Raw(online + 0x561A0) : 0;
    u32 events;
    u8 known;
    if (!gPay[c].price || !SaveData() || !Raw(gGame.quest) || !Singleton(addr::kSMhAreaPtr)) return -1;
    if (!Plausible(data) || !In(data + kEventsKnown, known) || !In(data + kEvents - 12, events)) return -1;
    if (events > (kEventsKnown - kEvents) / 24) return -1;
    const int price = reinterpret_cast<int (*)()>(gPay[c].price)();
    return price >= 0 && price <= 9999 ? price : -1;
}

Currency Chosen() { return gCurrency.I() == kPoints ? kPoints : kZenny; }

// How the next meal is paid; gourmet = the number of Gourmet Vouchers, -1 = cannot be counted. Never the other currency instead of the chosen one
Pay PayFor(int gourmet) {
    const Currency c = Chosen();
    if (gPayWith.I() != kAlwaysPay && (gPayWith.I() != kVouchersFirst || gourmet != 0 || !gPay[c].add)) return Pay::Voucher;
    return c == kPoints ? Pay::Points : Pay::Zenny;
}

// ---------- names from the game ----------
struct GameName { bool there; Name text; };
GameName gFoodNames[kMostRecords], gSkillNames[kMostRecords], gDishNames[kMostRecords];
i32 gDishNameIds[kMostRecords];
int gDishNameCount;

const char* NameFrom(GameName* cached, u64 place, i64 id, const char* otherwise, int number) {
    static Name fresh;
    if (cached && cached->there) return cached->text.s;
    fresh = GameLine(place, id);
    if (!fresh.n) return Say("%s %d", otherwise, number);
    if (!cached) return Say("%s", fresh.s);
    *cached = {true, fresh};
    return cached->text.s;
}
const char* FoodName(int id) {
    return NameFrom(id >= 0 && id < kMostRecords ? &gFoodNames[id] : nullptr, gGame.foodText, id * 2ll, "Ingredient", id);
}
const char* SkillName(int id) {
    return NameFrom(id >= 0 && id < kMostRecords ? &gSkillNames[id] : nullptr, gGame.skillText, id * 2ll, "Skill", id);
}
const char* DishName(const Dish& d) {
    int i = 0;
    while (i < gDishNameCount && gDishNameIds[i] != d.nameId) ++i;
    if (i == gDishNameCount && i < kMostRecords) {
        gDishNameIds[gDishNameCount++] = d.nameId;
        gDishNames[i].there = false;
    }
    return NameFrom(i < kMostRecords ? &gDishNames[i] : nullptr, gGame.menuText, d.nameId, "Dish", d.nameId);
}
void ForgetNames() {
    for (GameName* list : {gFoodNames, gSkillNames}) for (int i = 0; i < kMostRecords; ++i) list[i].there = false;
    gDishNameCount = 0;
}

// ---------- texts ----------
const char* In(bool ja, const char* english, const char* japanese) { return ja ? japanese : english; }
const char* Tag() { return In(Ja(), "[Meal] ", "【食事】"); }

const char* Level(bool ja, int v) {
    return v == 1 ? In(ja, " (S)", "【小】") : v == 2 ? In(ja, " (M)", "【中】") : In(ja, " (L)", "【大】");
}

// "Attack Up (L), Defense Up (S)"; empty = none of the three
const char* Boosts(bool ja, const Meal& m) {
    Text<200> t;
    const auto add = [&](int v, const char* english, const char* japanese) {
        if (v > 0) t.Add("%s%s%s", t.n ? In(ja, ", ", "、") : "", In(ja, english, japanese), Level(ja, v));
    };
    add(m.attack, "Attack Up", "攻撃力UP");
    add(m.defence, "Defense Up", "防御力UP");
    add(m.resistance, "Elemental Resistance Up", "属性耐性UP");
    return Say("%s", t.s);
}

// a name for a meal that has none: "Attack L, Defense S meal"
const char* NameFor(bool ja, const Meal* m) {
    Text<200> t;
    if (m && ja) t.Put(Boosts(ja, *m));
    const auto add = [&](int v, const char* name) {
        if (v > 0) t.Add("%s%s %c", t.n ? ", " : "", name, v == 1 ? 'S' : v == 2 ? 'M' : 'L');
    };
    if (m && !ja) {
        add(m->attack, "Attack");
        add(m->defence, "Defense");
        add(m->resistance, "Resistance");
    }
    return t.n ? Say("%s%s", t.s, In(ja, " meal", "の食事")) : In(ja, "Own meal", "自分の料理");
}
const char* NameOf(const SavedMeal& m) { return m.name.n ? m.name.s : NameFor(Ja(), m.hasResult ? &m.result : nullptr); }

const char* TextOf(bool ja, Problem p) {
    switch (p) {
    case Problem::None: return "";
    case Problem::NotServed: return In(ja, "not on the menu here now", "いまここでは出していない料理です");
    case Problem::PlacesEmpty: return In(ja, "it has empty ingredient places", "食材の欄が空いています");
    case Problem::WrongNumber:
        return In(ja, "it has the wrong number of ingredients for your canteen", "いまの食事場の食材の数と合いません");
    case Problem::Locked: return In(ja, "it has ingredients you have not unlocked", "まだ手に入れていない食材が入っています");
    case Problem::NotAMeal: return In(ja, "it is not a meal the canteen can make", "食事場で出せる料理ではありません");
    case Problem::TooFew: return In(ja, "too few ingredients are left at the canteen", "食事場で使える食材が足りません");
    default: return In(ja, "it could not be compared with the canteen", "食事場の決まりと照らし合わせられませんでした");
    }
}

// ---------- chat ----------
void* gChatCode;                         // the game's function, null = its bytes are not the expected ones
bool ChatWorks() {
    const u64 chat = Singleton(addr::kSChatPtr);
    return gChatCode && chat && Raw(chat) == Exe() + addr::ksChatTable && Singleton(addr::kSMhGUIPtr);
}

void Chat(const char* text) {
    constexpr int kMost = 250;           // texts of the player's own can be any length
    const char *p = text, *const end = text + std::strlen(text), *to = text;
    for (int units = 0; p < end;) {
        units += NextLetter(p, end) > 0xFFFF ? 2 : 1;
        if (units > kMost) break;
        to = p;
    }
    const char* const line = Say("%.*s", static_cast<int>(to - text), text);
    if (!*line) return;
    if (!ChatMessage(line)) return Detail("chat NOT shown: %s", line);
    ++gChats;
    Detail("chat: %s", line);
}

using Long = Text<24 << 10>;             // room for 1023 bytes full of {name}
void Replace(Long& text, const char* what, const char* with) {
    static Long old;
    old = text;
    text.Clear();
    for (const char* p = old.s;;) {
        const char* const at = std::strstr(p, what);
        if (!at) return text.Put(p);
        text.Put(p, static_cast<int>(at - p));
        text.Put(with);
        p = at + std::strlen(what);
    }
}

bool OnlyBlanks(const char* text) {
    for (const char *p = text, *end = text + std::strlen(text); p < end;) if (!IsBlank(NextLetter(p, end))) return false;
    return true;
}

const char* Number(int n) { return n < 0 ? "?" : Say("%d", n); }

// the player's own text when there is one, with the numbers filled in; paid = null: a line about no payment
void ChatWith(const char* own, const char* builtIn, const char* name, const Vouchers& v, const char* paid = nullptr) {
    static Long text;
    text.Set(OnlyBlanks(own) ? builtIn : own);
    Replace(text, "{name}", CleanName(name).s);
    Replace(text, "{gourmet}", Number(v.gourmet));
    Replace(text, "{voucher}", Number(v.voucher));
    if (paid) {
        Replace(text, "{paid}", paid);
        Replace(text, "{zenny}", Number(Balance(kZenny)));
        Replace(text, "{points}", Number(Balance(kPoints)));
    }
    Chat(text.s);
}

void StopEating(const char* why) {
    if (gStopped) return;
    gStopped = true;
    Log("the automatic meal is off until the game is started again: %s", why);
    Chat(Say("%s%s", Tag(), In(Ja(), "Something did not work as expected: no automatic meal until the game is restarted",
                               "思ったとおりに動かなかったので、ゲームを起動し直すまで、自動の食事を止めました")));
}

// ---------- coming into a town ----------
// Where the hunter came from: out in the field, the title screen, or not known (the mod was switched on in a town).
enum class From { Quest, Title, Unknown };

template <std::size_t N> bool OneOf(const int (&list)[N], int v) { return std::find(list, list + N, v) != list + N; }
constexpr int kTowns[] = {301, 302, 303, 305, 306, 501, 502, 503, 505, 506};
constexpr int kFields[] = {101, 102, 103, 104, 105, 106, 107, 108, 109, 201, 202, 403, 405, 409, 412, 413, 415, 416, 417};
constexpr int kTitle = 0;                // the stage on the title screen, also while a save is chosen and loaded

// Follows the stage and the hunter, and tells once when he stands in a town after coming from elsewhere.
class TownWatch {
public:
    int Stage() const { return stage_; }
    bool InTown() const { return OneOf(kTowns, stage_); }
    double SinceStage() const { return gNow - stageAt_; }

    // the game was started, a save was chosen on the title screen, or the mod was switched on again
    void Reset(bool saveChosen) {
        field_ = seenTown_ = pending_ = false;
        title_ = saveChosen;
        stage_ = -2;
    }
    void QuestStarted() { field_ = true; }

    bool Step(int stage, u64 player, From& from) {       // a few times per second; true once per arrival
        if (stage >= 0 && stage != stage_) {
            const bool fromTown = InTown();
            stage_ = stage;
            field_ |= OneOf(kFields, stage);
            title_ |= stage == kTitle;
            if (!InTown()) {
                pending_ = false;
            } else if (!fromTown && (field_ || !seenTown_)) {
                pending_ = seenTown_ = true;
                from_ = field_ ? From::Quest : title_ ? From::Title : From::Unknown;
                field_ = title_ = false;
                stageAt_ = gNow;
                player_ = player;
                sameSince_ = -1;
            }
        }
        if (!pending_) return false;
        if (!player || player != player_) {
            player_ = player;
            sameSince_ = player ? gNow : -1;
        } else if (sameSince_ < 0) {
            sameSince_ = gNow;
        }
        if (!player || gNow - sameSince_ < kSteady || gNow - stageAt_ < kWait) return false;
        pending_ = false;
        from = from_;
        return true;
    }

private:
    // The game takes the old meal away up to 2 seconds after the change into the town, so a meal must not come right away: seconds since the
    // stage change, and with the same hunter object.
    static constexpr double kWait = 10, kSteady = 4;
    bool field_ = false, title_ = false, seenTown_ = false, pending_ = false;
    From from_ = From::Unknown;
    u64 player_ = 0;
    double stageAt_ = 0, sameSince_ = 0;
    int stage_ = -2;
};
TownWatch gTown;

// Whether the voucher in use at the canteen is the player's own. The game keeps one such state for the whole party: a voucher another hunter uses
// sets it too, but only the player's own takes one out of his box or pouch.
class VoucherWatch {
public:
    bool Own() const { return own_; }
    void Reset() { *this = VoucherWatch{}; }
    void Step(int state, const Vouchers& now) {          // state = the canteen's voucher state, 0 = none in use
        if (state == 0) own_ = false;
        if (now.gourmet < 0 || now.voucher < 0) return;
        if (state == 0) before_ = now;
        else if (before_.gourmet < 0 || now.gourmet < before_.gourmet || now.voucher < before_.voucher) own_ = true;     // not known = his own
    }
    void Paid(const Vouchers& now) { if (now.gourmet >= 0) before_ = now; }      // this mod has paid with one
private:
    Vouchers before_;                    // counted while no voucher was in use
    bool own_ = false;
};
VoucherWatch gVoucherWatch;

enum class Step { Eat, Wait, Remind, Nothing };
enum class Why {
    Ready,
    MealActive,                          // nothing to do
    // a reminder at most (FirstTown = not back from a quest, and no meal is due after loading)
    AutoOff, FirstTown, StoppedForSession, NothingChosen, VoucherInUse, NoVoucher, CannotOrder, NoChat,
    NoPrice, PartyVoucher, Closed, NotEnough,            // the same, only for a meal without a voucher
    NotReadable, StageChanging, Saving, PlayerUnclear,   // may pass
};
constexpr const char* kStepNames[] = {"Eat", "Wait", "Remind", "Nothing"};
constexpr const char* kWhyNames[] = {"Ready", "MealActive", "AutoOff", "FirstTown", "StoppedForSession", "NothingChosen", "VoucherInUse", "NoVoucher",
                                     "CannotOrder", "NoChat", "NoPrice", "PartyVoucher", "Closed", "NotEnough", "NotReadable", "StageChanging",
                                     "Saving", "PlayerUnclear"};
constexpr const char* kFromNames[] = {"Quest", "Title", "Unknown"};

struct Facts {
    From from = From::Unknown;
    bool startMealDone = false;          // the meal after loading was already given since the game was started
    bool stopped = false, chatWorks = false, stageChanging = false, saving = false;
    bool mealReadable = false, mealActive = false;
    bool stateReadable = false;          // the canteen and the save
    bool ownVoucher = false;             // the player himself has used a voucher at the canteen
    int vouchers = -1;                   // Gourmet Vouchers, -1 = cannot be counted
    bool hasMeal = false;
    Problem order = Problem::None;
    bool playerFound = false;            // the player's own place in the hunter list
    Pay pay = Pay::Voucher;
    // only for a meal without a voucher
    bool canPay = false;                 // the game's two functions were found, and price and balance make sense
    int voucherState = 0;                // at the canteen, 0 = none in use
    bool open = false;                   // the canteen
    int price = -1, balance = -1;        // in the chosen currency
};
struct Decision { Step step; Why why; };
Decision Decide(const Facts& f) {
    if (f.stageChanging) return {Step::Wait, Why::StageChanging};
    if (!f.mealReadable) return {Step::Wait, Why::NotReadable};
    if (f.mealActive) return {Step::Nothing, Why::MealActive};
    if (!gAutoEat.On()) return {Step::Remind, Why::AutoOff};
    if (f.from != From::Quest && !(f.from == From::Title && gEatOnStart.On() && !f.startMealDone)) return {Step::Remind, Why::FirstTown};
    if (f.stopped) return {Step::Remind, Why::StoppedForSession};
    if (!f.stateReadable || f.vouchers < 0) return {Step::Wait, Why::NotReadable};
    if (!f.hasMeal) return {Step::Remind, Why::NothingChosen};
    if (f.pay != Pay::Voucher) {
        if (!f.canPay) return {Step::Remind, Why::NoPrice};
        if (f.voucherState != 0) return {Step::Remind, f.ownVoucher ? Why::VoucherInUse : Why::PartyVoucher};
        if (!f.open) return {Step::Remind, Why::Closed};
        if (f.order != Problem::None) return {Step::Remind, Why::CannotOrder};
        if (f.balance < f.price) return {Step::Remind, Why::NotEnough};
    } else {
        if (f.ownVoucher) return {Step::Remind, Why::VoucherInUse};
        if (f.vouchers == 0) return {Step::Remind, Why::NoVoucher};
        if (f.order != Problem::None) return {Step::Remind, Why::CannotOrder};
    }
    if (!f.playerFound) return {Step::Wait, Why::PlayerUnclear};
    if (!f.chatWorks) return {Step::Remind, Why::NoChat};
    if (f.saving) return {Step::Wait, Why::Saving};
    return {Step::Eat, Why::Ready};
}

// ---------- the canteen's rules against the game ----------
bool TablesReady() {                     // read once; false while the game has not loaded them
    if (gTablesRead || gNow < gNextTables) return gTablesRead;
    gNextTables = gNow + 1;
    const char* const problem = ReadTables(gTables);
    gTablesRead = !problem;
    if (problem && !gTablesProblem.Is(problem)) Detail("canteen tables: %s", problem);
    if (!problem) Detail("canteen tables read: %d ingredients, %d skills, %d dishes", gTables.foodCount, gTables.skillCount, gTables.rowCount);
    gTablesProblem.Set(problem ? problem : "");
    return gTablesRead;
}

struct Order {
    Key key;
    Name name;
    Problem problem = Problem::NotServed;
    Foods foods;
    Meal meal;
    int fixedSkills = 0;                 // how many of the skills are certain, -1 = all of them
    bool fallback = false;               // nothing was chosen
    int row = -1;                        // the line of the menu it was worked out with, -1 = none
    bool mixed = false;                  // not the ingredients the canteen puts into that line
    bool festival = false;               // the festival dish: it uses up nothing
};

constexpr int kOrderMeal = 0xA8, kOrderSize = 0xF8;      // the canteen's order; the meal is a part of it
bool gDiffers;

// Lets the game work out its whole menu into memory of our own and compares it with canteen.h. The three functions only read the game's data; they
// write into the two blocks given to them. own = an order that must be the same as well. null = everything is the same.
const char* SelfCheck(const Order* own = nullptr) {
    constexpr int kPlaces = 0x4588, kPerCategory = 0x45A4;
    alignas(16) static u8 gui[0x4800];
    alignas(16) static struct { u64 dish; i32 foods[6]; u8 other0[0x78]; u32 seed; i32 tier, fresh; u8 other1[0x15C]; } order;
    static_assert(offsetof(decltype(order), seed) == 0x98 && sizeof order == 0x200);
    static Canteen s;
    static Menu menu;
    gDiffers = false;
    if (!TablesReady()) return Say("the tables are not there: %s", gTablesProblem.s);
    if (!Raw(gGame.foodData) || !Raw(gGame.skillData)) return "the ingredient list is not there now";        // the game's functions need it
    const int stage = Stage();
    if (const char* problem = ReadCanteen(SaveData(), stage, s)) return problem;
    const Tables& t = gTables;
    MakeMenu(t, s, menu);

    std::memset(gui, 0, sizeof gui);
    const i32 places = s.Places();
    const Counts perCategory = PerCategory(t, s);
    std::memcpy(gui + kPlaces, &places, sizeof places);
    std::memcpy(gui + kPerCategory, &perCategory, sizeof perCategory);
    const auto chooseSize = reinterpret_cast<u8 (*)(void*, void*, u64)>(gGame.chooseSize);
    const auto pickFoods = reinterpret_cast<void (*)(void*, void*)>(gGame.pickFoods);
    const auto cook = reinterpret_cast<void (*)(void*)>(gGame.cook);
    u8* const bytes = reinterpret_cast<u8*>(&order);
    const auto choose = [&](int row, u32 seed) {
        std::memset(&order, 0, sizeof order);
        std::fill(order.foods, order.foods + 6, -1);
        std::memset(bytes + kOrderMeal + 0x1C, 0xFF, 12);        // no skills, the hunter's and the Palico's
        std::memset(bytes + 0xE8, 0xFF, 12);
        order.seed = seed;
        return chooseSize(gui, &order, t.rows[row].address) == 1;
    };
    const auto cooked = [&] {
        cook(&order);
        Meal meal;
        std::memcpy(&meal, bytes + kOrderMeal + 8, sizeof meal);
        return meal;
    };

    gDiffers = true;
    for (int i = 0; i < t.rowCount; ++i) {
        const Served* const mine = menu.Row(i);
        const bool served = choose(i, mine ? mine->seed : SeedsOf(s.daySeed).of[0]);
        if (served != (mine != nullptr)) return Say("dish %d is %son the menu", i, served ? "" : "not ");
        if (!served) continue;
        if (order.dish != t.rows[i].list + static_cast<unsigned>(mine->size) * sizeof(Dish)) return Say("dish %d has another size", i);
        pickFoods(gui, &order);
        Foods foods;
        foods.n = 6;
        std::copy(order.foods, order.foods + 6, foods.of);
        if (foods != mine->foods) return Say("dish %d has the ingredients %s, not %s", i, TextOf(foods), TextOf(mine->foods));
        const auto unknown = [&](i32 f) { return f < -1 || f >= t.foodCount; };
        if (std::any_of(foods.of, foods.of + 6, unknown)) return Say("dish %d has an unknown ingredient", i);
        Meal meal = cooked();
        if (meal != mine->cooked.meal || order.tier != mine->cooked.tier || order.fresh != mine->cooked.fresh)
            return Say("dish %d gives %s, not %s", i, TextOf(meal), TextOf(mine->cooked.meal));
        if (!own || own->row != i) continue;
        if (own->mixed) {
            choose(i, mine->seed);
            std::copy(own->foods.of, own->foods.of + 6, order.foods);
            meal = cooked();
        }
        if (meal != own->meal) return Say("the ingredients %s give %s, not %s", TextOf(own->foods), TextOf(meal), TextOf(own->meal));
    }
    gDiffers = false;
    if (own && !menu.Row(own->row)) return "the meal is not on the menu";
    Detail("  %d dishes compared (level %d, voucher state %d, festival %d, stage %d, skills of the day %d,%d,%d)", menu.n, s.level, s.voucher,
           s.festival, stage, s.daily[0], s.daily[1], s.daily[2]);
    return nullptr;
}

void RulesDiffer(const char* problem) {
    gRules = Rules::Different;
    Log("the canteen does not work as expected (%s); set meals, My Sets and your own meals are off, meals eaten before still work with a Gourmet "
        "Voucher", problem);
}

int gRulesTries;
double gNextRules;
bool RulesDecided() {                    // false = try again in a moment
    if (gRules != Rules::NotCompared || gRulesTries >= 3) return true;
    if (gNow < gNextRules) return false;
    gNextRules = gNow + 1;
    ++gRulesTries;
    const char* const problem = SelfCheck();
    Detail("check of the canteen rules, try %d: %s", gRulesTries, problem ? problem : "every dish is the same as in the game");
    if (!problem) {
        gRules = Rules::Same;
        return true;
    }
    if (gRulesTries < 3) return false;
    if (gDiffers) RulesDiffer(problem);
    return true;                         // when it could only not be read, the next arrival tries again
}

// ---------- which meal ----------
bool IsSetMeal(const DishRow& row) { return row.Kind() != kMySet && row.Kind() != kChoose; }

// makes "o" an order of this line of the menu, as the canteen serves it
void TakeServed(Order& o, const Served& dish, const Canteen& s, Pay pay) {
    const Tables& t = gTables;
    const int kind = t.rows[dish.row].Kind();
    const auto has = [&](i32 f) { return pay != Pay::Voucher ? s.CanUse(f) : s.unlocked.Has(f); };    // else also the party's
    o.row = dish.row;
    o.festival = kind == kFestivalDish;
    o.foods = Filled(dish.foods);
    o.meal = dish.cooked.meal;
    o.fixedSkills = dish.cooked.fixedSkills;
    if (!o.foods.n) o.problem = Problem::PlacesEmpty;
    else if (kind == kFestivalDish) o.problem = Problem::None;
    else if (kind == kMySet) o.problem = CanOrder(t, s, dish.foods);
    else o.problem = std::all_of(o.foods.of, o.foods.of + o.foods.n, has) ? Problem::None : Problem::Locked;
    if (pay != Pay::Voucher && !EnoughFoods(s)) o.problem = Problem::TooFew;
}

// s = the canteen as this meal finds it: after paying with a Gourmet Voucher, or as it is now without one. "menu" is the one of s
Order OrderFor(const Key& key, const Canteen& s, Pay pay, const Menu& menu) {
    const Tables& t = gTables;
    Order o;
    o.key = key;
    o.name.Set("?");
    if (IsEaten(key) || IsOwn(key)) {
        const SavedMeal* const m = gBook.list.Find(key);
        const bool cook = IsOwn(key) || pay != Pay::Voucher;       // a meal eaten before comes as it was, but only with a Gourmet Voucher
        if (cook && gRules != Rules::Same) o.problem = Problem::NotChecked;
        if (!m) return o;
        o.name.Set(NameOf(*m));
        o.foods = m->foods;
        const DishRow* const row = m->dish >= 0 && m->dish < t.rowCount ? &t.rows[m->dish] : nullptr;
        if (cook) {
            if (gRules != Rules::Same) return o;
            if (IsEaten(key) && row && IsSetMeal(*row)) {        // the same set meal, with the ingredients of today
                if (const Served* const dish = menu.Row(m->dish)) TakeServed(o, *dish, s, pay);
                return o;
            }
            o.problem = CanOrder(t, s, o.foods);
            if (o.problem == Problem::NotAMeal) return o;
            const Served* const choose = menu.Kind(t, kChoose);
            if (!choose) {
                o.problem = Problem::NotServed;
                return o;
            }
            const Cooked cooked = Cook(t, s, kChoose, o.foods, choose->seed);
            o.meal = cooked.meal;
            o.fixedSkills = cooked.fixedSkills;
            o.row = choose->row;
            o.mixed = true;
            if (pay != Pay::Voucher && !EnoughFoods(s)) o.problem = Problem::TooFew;
            return o;
        }
        o.meal = m->result;
        o.fixedSkills = -1;
        bool served = row && row->Kind() == kFestivalDish && s.festival == row->Param();
        for (int i = 0; i < o.foods.n && served; ++i) {
            const i32* const list = t.festival[row->Param()];
            served = std::find(list, list + 6, o.foods.of[i]) != list + 6;
        }
        o.problem = CanRepeat(t, s, o.foods, served, o.meal);
        return o;
    }

    if (gRules != Rules::Same) o.problem = Problem::NotChecked;
    const bool mySet = Starts(key, "myset:");
    i32 number;
    if ((!mySet && !Starts(key, "set:")) || !ReadNumber(std::strchr(key.s, ':') + 1, number) || number < 0) return o;
    int line = -1;
    if (!mySet && number < t.rowCount && IsSetMeal(t.rows[number])) line = number;
    for (int i = 0; i < t.rowCount && mySet && line < 0; ++i) if (t.rows[i].Kind() == kMySet && t.rows[i].Param() == number) line = i;
    if (line < 0) return o;
    const DishRow& row = t.rows[line];
    const Served* const dish = menu.Row(line);
    if (mySet && s.mySetNames[number].n) o.name = s.mySetNames[number];
    else o.name.Set(DishName(row.sizes[dish ? dish->size : row.n - 1]));
    if (gRules == Rules::Same && dish) TakeServed(o, *dish, s, pay);
    return o;
}

Key SetKey(const char* kind, int number) {
    Key key;
    key.Add("%s%d", kind, number);
    return key;
}

// The meal to eat: the ticked one; with nothing ticked, the last one eaten by hand that can be ordered now; else a set meal of the canteen, the
// attack one if it is served. false = there is nothing to eat. s, pay, menu: as for OrderFor
bool NextMeal(const Canteen& s, Pay pay, const Menu& menu, Order& next) {
    if (!gBook.open) return false;
    if (gBook.list.ticked.n) {
        next = OrderFor(gBook.list.ticked, s, pay, menu);
        return true;
    }
    bool any = false;
    const auto possible = [&](const Key& id) {
        const Order o = OrderFor(id, s, pay, menu);
        if (!any || o.problem == Problem::None) next = o;
        any = true;
        return o.problem == Problem::None;
    };
    MealList& list = gBook.list;
    int newest[MealList::kRoom];
    const int count = list.NewestFirst(newest);
    if (list.Find(list.lastEaten) && possible(list.lastEaten)) return true;      // the very last one, whatever its time says
    for (int i = 0; i < count; ++i) {
        const Key& id = list.of[newest[i]].id;
        if (IsEaten(id) && !id.Is(list.lastEaten.s) && possible(id)) return true;
    }
    // nothing is paid, and the canteen not closed, for a new hunter who has not used it yet
    if (pay != Pay::Voucher && !any && !s.visited) return false;
    for (int attack = 1; attack >= 0; --attack) {
        for (int i = 0; i < gTables.rowCount; ++i) {
            const DishRow& row = gTables.rows[i];
            if (!IsSetMeal(row) || row.Kind() == kFestivalDish || (row.Kind() == kBlock && row.Param() == 0) != (attack == 1)) continue;
            Order o = OrderFor(SetKey("set:", i), s, pay, menu);
            if (o.problem != Problem::None) continue;
            o.fallback = true;
            next = o;
            return true;
        }
    }
    return any;                          // says why it is not possible
}

// ---------- meals eaten by hand ----------
// The game's function that gives a hunter a meal: (hunter list, the hunter's key, the meal, 1 = the player himself). It may be called from any
// thread.
using SetMealFn = u64 (*)(u64, u64, u64, u8);
SetMealFn gOriginalSetMeal;

struct HandMeal {
    Meal meal;
    u8 order[kOrderSize] = {};
    bool hasOrder = false, hasState = false;
    Canteen state;                       // before the order: it is paid for and the canteen closed after this
    int balance[2] = {-1, -1}, timesEaten = -1;
    int stage = -1;
    SYSTEMTIME at = {};
};
int TimesEaten() {                       // counted by the canteen since the last quest, -1 = cannot be read
    const u64 canteen = CanteenObject();
    i32 v;
    return canteen && Read(canteen + 0xE0, v) ? v : -1;
}
HandMeal gHandQueue[20];
int gHandQueued;
SRWLOCK gHandLock = SRWLOCK_INIT;

void SeeMeal(u64 hunters, u64 key, u64 meal) {
    u64 own = 0;
    Read(hunters + addr::Players::kOwnId, own);
    if (key != own) return;              // another hunter's meal
    gEatenByHand = true;
    HandMeal seen;
    if (!gOn || !In(meal + 8, seen.meal)) return;
    seen.stage = Stage();
    GetLocalTime(&seen.at);
    seen.hasOrder = In(meal - kOrderMeal, seen.order);
    seen.hasState = !ReadCanteen(SaveData(), seen.stage, seen.state);
    for (const Currency c : {kZenny, kPoints}) seen.balance[c] = Balance(c);
    seen.timesEaten = TimesEaten();
    AcquireSRWLockExclusive(&gHandLock);
    if (gHandQueued < static_cast<int>(std::size(gHandQueue))) gHandQueue[gHandQueued++] = seen;
    ReleaseSRWLockExclusive(&gHandLock);
}

u64 OnSetMeal(u64 hunters, u64 key, u64 meal, u8 own) {
    if (own == 1 && gReady && gApplying != GetCurrentThreadId()) SeeMeal(hunters, key, meal);
    return gOriginalSetMeal(hunters, key, meal, own);
}

struct CanteenOrder { int row = -1, size = 0; u32 seed = 0; Foods foods; };
bool OrderOf(const u8* bytes, CanteenOrder& o) {         // the canteen's order around a meal; false when it is something else
    u64 dish;
    std::memcpy(&dish, bytes, sizeof dish);
    std::memcpy(o.foods.of, bytes + 8, sizeof o.foods.of);
    std::memcpy(&o.seed, bytes + 0x98, sizeof o.seed);
    o.foods.n = 6;
    for (int i = 0; i < gTables.rowCount && o.row < 0; ++i) {
        const DishRow& row = gTables.rows[i];
        const u64 at = dish - row.list;
        if (dish < row.list || at % sizeof(Dish) || at / sizeof(Dish) >= static_cast<unsigned>(row.n)) continue;
        o.row = i;
        o.size = static_cast<int>(at / sizeof(Dish));
    }
    const bool good = std::all_of(o.foods.of, o.foods.of + 6, [](i32 f) { return f >= -1 && f < kFoods; });
    return o.row >= 0 && good && Filled(o.foods).n > 0;
}

// for the log: whether canteen.h gives the same as the canteen did
const char* Compare(const HandMeal& e, const CanteenOrder& order) {
    static Menu menu;
    if (!e.hasState) return "not compared (the canteen's state could not be read)";
    MakeMenu(gTables, e.state, menu);
    const Meal mine = Cook(gTables, e.state, gTables.rows[order.row].Kind(), order.foods, order.seed).meal;
    const Served* const dish = menu.Row(order.row);
    const char* const seed = !dish ? "the dish is not on the calculated menu" : dish->seed == order.seed ? "same menu place" : "ANOTHER menu place";
    return mine == e.meal ? Say("the calculation gives the SAME, %s", seed) : Say("the calculation gives %s: DIFFERENT, %s", TextOf(mine), seed);
}

const char* TextOf(const Bits& b) { return Say("%08X,%08X,%08X,%08X", b.w[0], b.w[1], b.w[2], b.w[3]); }

// for the log: what the counter itself did after it gave the meal, to be compared with the lines of a meal that this mod paid for
void DetailHandOrder(const HandMeal& e) {
    static Canteen now;
    if (!gDetail || !e.hasState || ReadCanteen(SaveData(), Stage(), now)) return;
    Detail("HAND ORDER: zenny %d -> %d, game price %d, research points %d -> %d, game price %d, times eaten %d -> %d, "
           "used %s -> %s, voucher state %d -> %d, open %d -> %d", e.balance[kZenny], Balance(kZenny), MealPrice(kZenny),
           e.balance[kPoints], Balance(kPoints), MealPrice(kPoints), e.timesEaten, TimesEaten(), TextOf(e.state.used), TextOf(now.used),
           e.state.voucher, now.voucher, e.state.open, now.open);
}

void Learn(const HandMeal& e) {
    ++gHandMeals;
    CanteenOrder order;
    const bool known = TablesReady() && e.hasOrder && OrderOf(e.order, order);
    const Foods foods = Filled(order.foods);
    const char* no = !gBook.open ? "no save slot" : e.meal.Empty() ? "it gives nothing" : !known ? "it is not an order of the canteen" : nullptr;
    // without a voucher the canteen can put the same ingredient in twice when only a few are unlocked; such a meal is not repeated
    if (!no && e.hasState && CanRepeat(gTables, e.state, foods, true, e.meal) == Problem::NotAMeal) no = "it is not a meal that can be repeated";
    if (no) {
        Detail("HAND MEAL %d at stage %d: ingredients %s: %s; not remembered (%s)", gHandMeals, e.stage, known ? TextOf(order.foods) : "?",
               TextOf(e.meal), no);
        return DetailHandOrder(e);
    }
    const DishRow& row = gTables.rows[order.row];
    if (gDetail)
        Detail("HAND MEAL %d at stage %d: dish %d, ingredients %s, voucher state %d: %s; %s", gHandMeals, e.stage, order.row, TextOf(order.foods),
               e.hasState ? e.state.voucher : -1, TextOf(e.meal), Compare(e, order));
    DetailHandOrder(e);

    const char* name = DishName(row.sizes[order.size]);
    if (row.Kind() == kChoose) name = "";                // named after what it gives
    if (row.Kind() == kMySet && e.hasState && e.state.mySetNames[row.Param()].n) name = e.state.mySetNames[row.Param()].s;
    const Key lastBefore = gBook.list.lastEaten;
    const char* const when = Say("%04d-%02d-%02d %02d:%02d", e.at.wYear, e.at.wMonth, e.at.wDay, e.at.wHour, e.at.wMinute);
    const SavedMeal* const m = gBook.Learn(name, order.row, foods, e.meal, when);
    if (!m) return Detail("not remembered: the list is full");
    gMealsChangedAt = gNow;
    gNextScreen = 0;
    Detail("remembered as %s", m->id.s);
    // nothing is promised for a meal with ingredients that only the party brought, nor when it could not be paid for
    const Pay pay = PayFor(CountVouchers().gourmet);
    const Currency currency = Chosen();
    const auto unlocked = [&](i32 f) { return e.state.unlocked.Has(f); };
    const bool again = pay != Pay::Voucher ? gPay[currency].add && (!e.hasState || std::all_of(m->foods.of, m->foods.of + m->foods.n, unlocked))
                             : !e.hasState || CanRepeat(gTables, e.state.WithGourmet(false), m->foods, false, e.meal) == Problem::None;
    if (!again || !gAutoEat.On() || gStopped || gBook.list.ticked.n || m->id.Is(lastBefore.s)) return;
    const Name shown = CleanName(NameOf(*m));
    const bool ja = Ja();
    const char* const money = ja ? kCurrencyJa[currency] : kMoney[currency];
    const char* const cost = gPayWith.I() == kAlwaysPay ? Say(In(ja, "paid with %s each time", "毎回、%sで払います"), money)
        : gPayWith.I() == kVouchersFirst && gPay[currency].add ? Say(In(ja, "1 Gourmet Voucher each time, or %s when you have none",
                                                                       "毎回、高級お食事券を 1 枚使います。なければ%sで払います"), money)
        : In(ja, "1 Gourmet Voucher each time", "毎回、高級お食事券を 1 枚使います");
    Chat(ja ? Say("%sこれからはクエストのあと、「%s」を自動で食べます（%s）", Tag(), shown.s, cost)
            : Say("%s\"%s\" will be eaten automatically after every quest (%s)", Tag(), shown.s, cost));
}

void LearnStep() {
    static HandMeal meals[std::size(gHandQueue)];
    AcquireSRWLockExclusive(&gHandLock);
    const int n = gHandQueued;
    std::copy(gHandQueue, gHandQueue + n, meals);
    gHandQueued = 0;
    ReleaseSRWLockExclusive(&gHandLock);
    for (int i = 0; i < n; ++i) Learn(meals[i]);
}

// ---------- reminders ----------
bool gToldNoVoucher, gToldSetMeal;
void TellSetMeal(const char* name) {     // once per save: which meal is used while nothing was chosen
    if (gToldSetMeal) return;
    gToldSetMeal = true;
    const Name shown = CleanName(name);
    Chat(Ja() ? Say("%s料理を選ぶまでは、クエストのあとに食事場の定食「%s」を食べます。この MOD の設定で変えられます", Tag(), shown.s)
              : Say("%sUntil you choose a meal, the set meal \"%s\" is eaten after every quest. You can change it in this mod's settings", Tag(),
                    shown.s));
}

void Remind(Why why, From from, const Order* order, const Vouchers& v, const Facts& f = {}) {
    if (!gNotify.On() || (from != From::Quest && !gNotifyFirst.On())) return;
    const bool ja = Ja();
    ++gReminders;
    if (why == Why::NoVoucher && !gToldNoVoucher) {
        gToldNoVoucher = true;
        return Chat(Say("%s%s", Tag(), In(ja, "No meal is active. No Gourmet Voucher left, so nothing is eaten automatically",
                                          "食事の効果がありません。高級お食事券がないので、自動では食べません")));
    }
    ChatWith(gSayReminder, Say("%s%s", Tag(), In(ja, "No meal is active. Gourmet Vouchers: {gourmet}, Vouchers: {voucher}",
                                                 "食事の効果がありません。高級お食事券 {gourmet} 枚、お食事券 {voucher} 枚")),
             order ? order->name.s : "", v);
    // a second line that says why nothing was eaten
    const char* more = nullptr;
    switch (why) {
    case Why::NothingChosen:
        more = In(ja, "Eat once at the canteen, or check a meal in this mod's settings, and it is eaten for you after every quest",
                  "食事場で一度食べるか、この MOD の設定で料理を選ぶと、クエストのあとに自動で食べます");
        break;
    case Why::CannotOrder:
        more = Say(ja ? "「%s」は自動で食べませんでした：%s" : "\"%s\" was not eaten automatically: %s", CleanName(order->name.s).s, TextOf(ja, order->problem));
        break;
    case Why::VoucherInUse:
        more = In(ja, "You have already used a voucher at the canteen, so nothing is eaten automatically",
                  "食事場でお食事券を使ってあるので、自動では食べません");
        break;
    case Why::PartyVoucher:
        more = In(ja, "A party member's voucher is active, so nothing was eaten automatically. Order at the canteen: it is free now",
                  "仲間のお食事券が使われているので、自動では食べませんでした。いまは食事場で頼むと無料です");
        break;
    case Why::Closed:
        more = In(ja, "The canteen is closed right now, so nothing was eaten. It opens again after your next quest",
                  "食事場がいま閉まっているので、食べませんでした。次のクエストのあとに開きます");
        break;
    case Why::NotEnough:
        more = Say(In(ja, "Not enough %s, so nothing was eaten: a meal costs %d, you have %d",
                      "%sが足りないので、食べませんでした（代金 %d、いま %d）"), MoneyIn(ja, f.pay), f.price, f.balance);
        break;
    case Why::NoPrice:
        more = Say(In(ja, "Paying with %s does not work right now, so nothing was eaten", "いまは%sで払えないので、食べませんでした"),
                   MoneyIn(ja, f.pay));
        break;
    case Why::Saving: case Why::PlayerUnclear: case Why::NotReadable:
        more = In(ja, "It could not be eaten automatically this time", "いまは自動で食べられませんでした");
        break;
    default: break;
    }
    if (more) Chat(Say("%s%s", Tag(), more));
    if (why == Why::FirstTown && order && order->fallback) TellSetMeal(order->name.s);
}

// ---------- eating and paying ----------
// a meal the hunter was given and that is not paid for yet
struct Unpaid {
    bool there = false, seen = false, fallback = false;
    Meal meal;
    Name name;
    From from = From::Unknown;
    int slot = -1, empty = 0;
    double next = 0, giveUp = 0;
    Text<48> waiting;
    // settled when it was eaten; what is changed in the second before the payment does not count
    Pay pay = Pay::Voucher;
    int price = 0;
    Foods foods;
    bool festival = false;
};
Unpaid gUnpaid;
Meal gLastPaid;
bool gStartMealDone;                     // at most one meal after loading a save, until the game is started again

// The player's own place in the game's list of hunters: the first one with his key, as the game finds it, if it holds his own meal record.
bool OwnPlace(u64& hunters, u64& key) {
    using namespace addr;
    hunters = Singleton(kSPlayerPtr);
    const u64 player = MainPlayer(), record = MealRecord();
    u64 ofPlayer;
    if (!hunters || !player || !Read(hunters + Players::kOwnId, key) || !Read(player + 0x12600, ofPlayer) || key != ofPlayer) return false;
    for (int i = 0; i < Players::kPlaces; ++i) {
        const u64 at = hunters + Players::kFirst + static_cast<unsigned>(i) * static_cast<u64>(Players::kPlaceSize);
        struct { u64 key; i32 session[2]; } place;       // session numbers: -1 = not in use
        if (!Read(at + Players::kPlaceId, place)) return false;
        if ((place.session[0] >= 0 || place.session[1] >= 0) && place.key == key) return record && record == at + 0x3A0;
    }
    return false;
}

// The Palico's part of the order, as at the counter: the hunter's meal without the stamina. The game's function does nothing when there is no Palico.
void GivePalicoMeal(u8* room, const Meal& m) {
    const u64 palicos = Raw(gGame.palicos);
    if (!palicos || !InExe(Raw(palicos))) return Detail("no Palico meal: the game's Palicos cannot be read");
    const i32 part[] = {m.health, m.attack, m.defence, m.resistance, m.skill[0], m.skill[1], m.skill[2]};
    std::memcpy(room + 8, part, sizeof part);
    reinterpret_cast<void (*)(u64, void*)>(gGame.setPalicoMeal)(palicos, room);
}

void GiveMeal(const Facts& f, const Order& order, u64 hunters, u64 key) {
    alignas(16) static u8 room[0x40];
    std::memset(room, 0, sizeof room);
    reinterpret_cast<u64 (*)(void*)>(gGame.newMeal)(room);
    u64 type;
    std::memcpy(&type, room, sizeof type);
    if (!InExe(type)) return StopEating("the game's empty meal is not as expected");
    std::memcpy(room + 8, &order.meal, sizeof order.meal);
    if (f.from == From::Title) gStartMealDone = true;
    gEatenByHand = false;
    gApplying = GetCurrentThreadId();
    reinterpret_cast<SetMealFn>(gGame.setMeal)(hunters, key, reinterpret_cast<u64>(room), 1);
    gApplying = 0;
    GivePalicoMeal(room, order.meal);

    gUnpaid = Unpaid{};
    gUnpaid.there = true;
    gUnpaid.fallback = order.fallback;
    gUnpaid.meal = order.meal;
    gUnpaid.name = order.name;
    gUnpaid.from = f.from;
    gUnpaid.slot = gBook.open ? gBook.slot : -1;
    gUnpaid.next = gNow + 1;
    gUnpaid.giveUp = gNow + 60;
    gUnpaid.pay = f.pay;
    gUnpaid.price = f.price;
    gUnpaid.foods = order.foods;
    gUnpaid.festival = order.festival;
    ++gAutoMeals;
    Detail("GIVEN: %s, ingredients %s: %s; %s", order.key.s, TextOf(order.foods), TextOf(order.meal),
           f.pay != Pay::Voucher ? Say("price %d, %s %d", f.price, MoneyIn(false, f.pay), f.balance) : Say("Gourmet Vouchers %d", f.vouchers));
}

// Closed as after a meal at the counter; the game opens the canteen again by itself after the next quest.
const char* CloseCanteen(u64 canteen) {
    reinterpret_cast<void (*)(u64, u8)>(gGame.setCanteenOpen)(canteen, 0);
    u8 open;
    return !Read(canteen + 0xE8, open) ? "not readable" : open ? "NO" : "yes";
}

// What the counter does after an order without a voucher: the ingredients are used up until the next quest is over, the meal is counted, and the
// canteen closes.
void FinishOrder(const Foods& foods, bool festival) {
    const u64 canteen = CanteenObject();
    if (!canteen) return Detail("canteen after the meal: not there");
    Bits before, used;
    const int times = TimesEaten();
    if (Read(canteen + 0xF8, before) && !festival) {
        used = before;
        for (int i = 0; i < foods.n; ++i) if (const i32 id = foods.of[i]; id >= 0 && id < 128) used.w[id >> 5] |= 1u << (id & 31);
        Write(canteen + 0xF8, used);
    }
    if (times >= 0) Write(canteen + 0xE0, times + 1);
    const char* const closed = CloseCanteen(canteen);
    if (!gDetail) return;
    if (!Read(canteen + 0xF8, used)) used = {};
    Detail("canteen after the meal: closed %s, times eaten %d -> %d, used %s -> %s", closed, times, TimesEaten(), TextOf(before), TextOf(used));
}

// before = the balance right now. The meal is already off the list of unpaid ones.
void PayPrice(const Unpaid& u, int before) {
    const bool ja = Ja();
    const Currency c = Of(u.pay);
    const char *const money = MoneyIn(ja, u.pay), *const name = MoneyIn(false, u.pay);
    // the game's function would take what is there and leave 0
    if (before < u.price) return StopEating(Say("the %s were gone before the meal was paid for", name));
    if (u.price > 0) reinterpret_cast<void (*)(u64, int)>(gPay[c].add)(SaveData(), -u.price);
    const int after = Balance(c);
    const bool right = after == before - u.price;
    ++gPaidMeals[c];
    gPaidSum[c] += before - std::max(after, 0);
    gLastPaid = u.meal;
    Detail("PAID: %s %d -> %d (%d)%s", name, before, after, u.price, right ? "" : Say("  (NOT %d less)", u.price));
    FinishOrder(u.foods, u.festival);

    if (right) {
        // a text of the player's own may say that a voucher was used, so it must show that it knows about this way to pay
        const char* const left = c == kPoints ? "{points}" : "{zenny}";
        const char* const own = std::strstr(gSayEaten, "{paid}") || std::strstr(gSayEaten, left) ? gSayEaten : "";
        ChatWith(own, Say(In(ja, "%sAte \"{name}\" automatically. Paid {paid}, %s left",
                             "%s{name} を自動で食べました。代金 {paid}を払いました（残り %s %s）"), Tag(), left, money), u.name.s, CountVouchers(),
                 Say("%d %s", u.price, money));
        if (u.fallback) TellSetMeal(u.name.s);
        return;
    }
    Chat(ja ? Say("%s自動で食べましたが、%sが %d から %d になりました（%d 減るはずでした）", Tag(), money, before, after, u.price)
            : Say("%sAte automatically, but your %s went from %d to %d instead of %d less", Tag(), money, before, after, u.price));
    StopEating(Say("the %s went from %d to %d instead of %d less", name, before, after, u.price));
}

void PayStep() {
    Unpaid& u = gUnpaid;
    if (!u.there || gNow < u.next) return;
    u.next = gNow + 0.25;
    const int slot = CurrentSlot();
    const char* const never = gEatenByHand ? "a meal was eaten by hand meanwhile" : slot >= 0 && slot != u.slot ? "another save is in use" : nullptr;
    if (never) {
        u.there = false;
        return Detail("NOT paid: %s", never);
    }

    const char* wait = nullptr;
    if (slot < 0) wait = "no save";
    else if (!MainPlayer() || Loading()) wait = "a stage change";
    else if (!u.seen) {
        Meal active;
        if (!ReadMeal(active)) wait = "the meal cannot be read";
        else if (active == u.meal) {
            u.seen = true;
            Detail("the meal is active");
        } else if (active.Empty() && ++u.empty < 20) wait = "the meal is not there yet";         // 5 seconds
        else {
            u.there = false;
            Detail("NOT paid: the hunter's meal is %s, not the one given", active.Empty() ? "empty" : TextOf(active));
            if (active.Empty()) Remind(Why::NotReadable, u.from, nullptr, CountVouchers());
            return;
        }
    }
    if (!wait && Saving()) wait = "the game is saving";
    const bool voucher = u.pay == Pay::Voucher;
    const Vouchers before = wait || !voucher ? Vouchers{} : CountVouchers();
    const int balance = wait || voucher ? -1 : Balance(Of(u.pay));
    if (!wait && voucher && before.gourmet < 0) wait = "the vouchers cannot be counted";
    if (!wait && !voucher && balance < 0) wait = u.pay == Pay::Points ? "the research points cannot be read" : "the zenny cannot be read";
    if (wait) {
        if (!u.waiting.Is(wait)) Detail("payment waits: %s", wait);
        u.waiting.Set(wait);
        if (gNow < u.giveUp) return;
        u.there = false;
        return StopEating(Say("a meal could not be paid for: %s", wait));
    }

    u.there = false;                     // from here on it is paid for or not, but never again
    if (!voucher) return PayPrice(u, balance);
    if (before.gourmet == 0) return StopEating("the Gourmet Vouchers were gone before the meal was paid for");
    reinterpret_cast<u64 (*)(int, int, int, int)>(gGame.useItem)(kGourmetVoucher, 1, 0, 1);
    const Vouchers after = CountVouchers();
    const bool right = after.gourmet == before.gourmet - 1;
    ++gPaid;
    gVoucherWatch.Paid(after);
    gLastPaid = u.meal;
    Detail("PAID: Gourmet Vouchers %d -> %d%s", before.gourmet, after.gourmet, right ? "" : "  (NOT one less)");

    if (const u64 canteen = CanteenObject()) {
        const char* const closed = CloseCanteen(canteen);
        Detail("canteen closed as after a meal: %s", closed);
    }
    if (right) {
        ChatWith(gSayEaten, Say("%s%s", Tag(), In(Ja(), "Ate \"{name}\" automatically. 1 Gourmet Voucher used, {gourmet} left",
                                                  "「{name}」を自動で食べました。高級お食事券を 1 枚使いました（残り {gourmet} 枚）")), u.name.s, after,
                 In(Ja(), "1 Gourmet Voucher", "高級お食事券 1 枚"));
        if (u.fallback) TellSetMeal(u.name.s);
        return;
    }
    Chat(Ja() ? Say("%s自動で食べましたが、高級お食事券が %d 枚から %d 枚になりました（1 枚減るはずでした）", Tag(), before.gourmet, after.gourmet)
              : Say("%sAte automatically, but the Gourmet Vouchers went from %d to %d instead of one less", Tag(), before.gourmet, after.gourmet));
    StopEating(Say("the Gourmet Vouchers went from %d to %d", before.gourmet, after.gourmet));
}

// ---------- back in town ----------
struct Arrival {
    bool there = false;
    From from = From::Unknown;
    double since = 0, until = 0;
    Why lastWait = Why::Ready;
};
Arrival gArrival;

// for the log: what counts for a meal without a voucher
const char* TextOf(const Facts& f, const Canteen& s) {
    return Say("pay=%s (PayWith=%d, Currency=%d), price=%d, zenny=%d, research points=%d, canteen open=%d, times eaten=%d, used=%s, "
               "canteen used before=%d", f.pay == Pay::Voucher ? "voucher" : MoneyIn(false, f.pay), gPayWith.I(), gCurrency.I(), f.price,
               Balance(kZenny), Balance(kPoints), f.open, TimesEaten(), TextOf(s.used), s.visited);
}

void ArrivalStep() {
    static Canteen state, atMeal;        // as it is now; as the meal finds it
    static Menu menu;
    Arrival& r = gArrival;
    const bool late = gNow >= r.until;
    if (!RulesDecided() && !late) return;

    Facts f;
    f.from = r.from;
    f.startMealDone = gStartMealDone;
    f.stopped = gStopped || gUnpaid.there;
    f.chatWorks = ChatWorks();
    f.stageChanging = TownNotReady();
    f.saving = Saving();
    Meal active;
    f.mealReadable = ReadMeal(active);
    f.mealActive = f.mealReadable && !active.Empty();
    const Vouchers vouchers = CountVouchers();
    f.vouchers = vouchers.gourmet;
    f.pay = PayFor(vouchers.gourmet);
    const bool voucher = f.pay == Pay::Voucher;
    Order order;
    const bool tables = TablesReady();
    const char* const problem = ReadCanteen(SaveData(), Stage(), state);
    f.stateReadable = !problem && tables;
    if (f.stateReadable) {
        f.ownVoucher = state.voucher != 0 && gVoucherWatch.Own();
        f.voucherState = state.voucher;
        f.open = state.open;
        if (!voucher) {
            f.price = MealPrice(Of(f.pay));
            f.balance = Balance(Of(f.pay));
        }
        f.canPay = gPay[Of(f.pay)].add && f.price >= 0 && f.balance >= 0;
        atMeal = voucher ? state.WithGourmet() : state;
        MakeMenu(gTables, atMeal, menu);
        f.hasMeal = NextMeal(atMeal, f.pay, menu, order);
        f.order = f.hasMeal ? order.problem : Problem::None;
    }
    u64 hunters = 0, key = 0;
    f.playerFound = OwnPlace(hunters, key);

    Decision d = Decide(f);
    if (d.step == Step::Wait && !late) {
        if (d.why != r.lastWait) Detail("waiting: %s %s", kWhyNames[static_cast<int>(d.why)], d.why == Why::NotReadable && problem ? problem : "");
        r.lastWait = d.why;
        return;
    }
    r.there = false;
    if (d.step == Step::Eat && !voucher) {      // what is given now comes from canteen.h alone, so it is compared with the game every time
        const char* const wrong = SelfCheck(&order);
        Detail("check before a meal without a voucher: %s%s", wrong ? wrong : "every dish is the same as in the game",
               order.mixed && !wrong ? ", own ingredients too" : "");
        if (wrong) {
            if (gDiffers) RulesDiffer(wrong);
            f.order = order.problem = Problem::NotChecked;
            d = {Step::Remind, Why::CannotOrder};
        }
    }
    if (gDetail)
        Detail("ARRIVAL %d: %s (%s) after %.1f s; from=%s, meal now=%s, Gourmet Vouchers=%d, Vouchers=%d, voucher in use=%d%s, to eat=%s%s "
               "(%s; ingredients %s), own place found=%d, saving=%d, %s", gArrivals, kStepNames[static_cast<int>(d.step)],
               kWhyNames[static_cast<int>(d.why)], gNow - r.since, kFromNames[static_cast<int>(f.from)],
               !f.mealReadable ? "not readable" : f.mealActive ? TextOf(active) : "none", vouchers.gourmet, vouchers.voucher,
               f.stateReadable ? state.voucher : -1, f.ownVoucher ? " (own)" : "", f.hasMeal ? order.key.s : "nothing",
               order.fallback ? " (nothing chosen)" : "", f.order == Problem::None ? "possible" : TextOf(false, f.order), TextOf(order.foods),
               f.playerFound, f.saving, f.stateReadable ? TextOf(f, state) : "?");
    if (d.step == Step::Eat) return GiveMeal(f, order, hunters, key);
    if (d.step == Step::Nothing || !f.mealReadable || f.mealActive) return;
    if (d.why == Why::FirstTown && f.stateReadable && !f.hasMeal) d.why = Why::NothingChosen;
    Remind(d.why, r.from, f.hasMeal ? &order : nullptr, vouchers, f);
}

// ---------- the list of meals ----------
void SaveMeals() {
    if (!gBook.open || !gBook.dirty) return;
    const Text<64> problem = gBook.Save();
    if (problem.n) Log("the meals of save slot %d could not be written: %s", gBook.slot + 1, problem.s);
    Detail("meals of slot %d %s: %d meals, ticked=%s, last eaten=%s", gBook.slot + 1, problem.n || gBook.broken.n ? "NOT saved" : "saved",
           gBook.list.n, gBook.list.ticked.s, gBook.list.lastEaten.s);
}

void ForgetScreen();
void OpenBook(int slot) {                // -1 = none
    SaveMeals();
    gBook.open = false;
    gVoucherWatch.Reset();
    ForgetScreen();                      // its lists and what was clicked belong to the other save
    AcquireSRWLockExclusive(&gHandLock);
    gHandQueued = 0;
    ReleaseSRWLockExclusive(&gHandLock);
    if (slot < 0) return;
    gBook.Load(slot);
    Detail("save slot %d: %d meals, ticked=%s, last eaten=%s", slot + 1, gBook.list.n, gBook.list.ticked.s, gBook.list.lastEaten.s);
    if (gBook.broken.n)
        Log("AutoMeal_meals_slot%d.json cannot be used and is not overwritten; changes last until the game is closed: %s", slot + 1, gBook.broken.s);
}

void StartOver(const char* why) {
    Detail("%s: starting over", why);
    if (gUnpaid.there) Detail("NOTE: the last meal was not paid for yet; nothing is paid for it");
    gUnpaid.there = false;
    OpenBook(-1);
    gArrival.there = false;
    gTown.Reset(true);
    ForgetNames();
    gToldSetMeal = false;
}

// A save can only be chosen on the title screen, and the stage is 0 there. (The game writes its number at two places: for a change to a stage,
// exe+0x1AC27EF, and as 0 when it leaves the playing part, exe+0x1AC138B.) So both ends of stage 0 count as "a save was chosen": at the first one a
// meal that is not paid for yet is forgotten, at the second one everything belongs to the save that comes in. The stage is also 0 for a while when
// a new hunter is made (401 -> 0 -> 401 in the logs of the C# version). There is nothing to forget then.
void TitleStep() {
    static bool title;
    const int stage = Stage();
    if (stage < 0 || (stage == kTitle) == title) return;
    title = stage == kTitle;
    StartOver(title ? "on the title screen" : "a save was loaded");
}

void Poll() {
    static double next;
    if (gNow < next) return;
    next = gNow + 0.25;
    if (const int slot = CurrentSlot(); slot != (gBook.open ? gBook.slot : -1)) OpenBook(slot);
    i32 voucherState;
    const u64 canteen = gBook.open ? CanteenObject() : 0;
    if (canteen && Read(canteen + 0xEC, voucherState)) gVoucherWatch.Step(voucherState, CountVouchers());

    const int before = gTown.Stage();
    From from = From::Unknown;
    const bool arrived = gTown.Step(Stage(), MainPlayer(), from);
    if (gTown.Stage() != before) Detail("stage %d -> %d", before, gTown.Stage());
    if (arrived) {
        ++gArrivals;
        gArrival = {true, from, gNow, gNow + 20, Why::Ready};
        gRulesTries = 0;
        Detail("in town %d, %.1f s after the stage change, %s", gTown.Stage(), gTown.SinceStage(),
               from == From::Quest ? "after a quest or an expedition" : from == From::Title ? "first town after loading a save" :
               "the mod was switched on here");
    }
    if (!gArrival.there) return;
    if (gTown.InTown()) return ArrivalStep();
    gArrival.there = false;
    Detail("left the town before anything was done");
}

// ---------- the lists for the menu: made about once per second while the page is shown ----------
struct MealLine {
    Key key;
    Name name;
    Text<800> gives, made;               // empty = not known
    const char* problem;                 // null = it can be ordered
    bool keep;
};
struct Lines { int from = 0, n = 0; };
struct FoodGroup {
    Text<640> title;
    Text<900> note;
    int category;
};
struct Screen {
    bool made = false;                   // false: nothing to show yet
    bool stopped = false, broken = false;            // gStopped; the file with the meals cannot be used
    const char *problem = nullptr, *rulesNote = nullptr;         // problem = why there are no lists
    Key ticked;
    bool hasNext = false, canCompose = false;
    Name next;
    const char* nextProblem = nullptr;
    int gourmet = 0, places = 0;
    Pay pay = Pay::Voucher;
    const char* payOff = nullptr;        // the currency that is wanted when the game's functions for it were not found
    int price = -1, balance = -1;
    Lines eaten, sets, mySets, own;
    int groupCount = 0;
    u32 seed = 0;                        // of a meal that is put together
    Canteen canteen;
};
Screen gScreen;
MealLine gLines[MealList::kRoom + kMostRows];
FoodGroup gGroups[9];
double gDrawnAt = -1e9;                  // when the page was shown last

// "Attack Up (L). Skills: A, B, 1 skill of the day"; certain = how many skills come from the ingredients, -1 = all
template <int N> void PutGives(Text<N>& to, bool ja, const Meal& m, int certain) {
    const char *boosts = Boosts(ja, m), *comma = In(ja, ", ", "・");
    to.Clear();
    if (*boosts) to.Add("%s%s", boosts, In(ja, ". ", "。"));
    to.Put(In(ja, "Skills: ", "スキル："));
    int named = 0, open = 0;
    for (const i32 skill : m.skill) {
        if (skill < 0) continue;
        if (certain >= 0 && named >= certain) ++open;
        else to.Add("%s%s", named++ ? comma : "", SkillName(skill));
    }
    if (open) to.Add(ja ? "%s日替わりのスキル %d つ" : open == 1 ? "%s%d skill of the day" : "%s%d skills of the day", named ? comma : "", open);
    if (!named && !open) to.Put(In(ja, "none", "なし"));
    if (m.health != 5) to.Add(ja ? "。体力 %d/5" : ". Health %d of 5", m.health);
}

void AddLine(Lines& to, const Key& key, bool keep, const Menu& menu) {
    const bool ja = Ja();
    const Order o = OrderFor(key, gScreen.canteen, gScreen.pay, menu);
    MealLine& l = gLines[to.from + to.n++];
    l.key = key;
    l.name = o.name;
    l.keep = keep;
    l.problem = o.problem == Problem::None ? nullptr : TextOf(ja, o.problem);
    l.gives.Clear();
    l.made.Clear();
    if ((o.problem == Problem::None || o.problem == Problem::Locked) && o.foods.n) PutGives(l.gives, ja, o.meal, o.fixedSkills);
    for (int i = 0; i < o.foods.n; ++i) l.made.Add("%s%s", i ? In(ja, ", ", "・") : "", FoodName(o.foods.of[i]));
}

// one group of ingredients for each skill that they give, with what 2, 4 and 6 of them give
void MakeGroups(const Canteen& s) {
    const bool ja = Ja();
    gScreen.groupCount = 0;
    for (int category = 0; category < 9; ++category) {
        bool any = false;
        for (int id = 0; id < kFoods; ++id) any |= gTables.food[id].category == category && s.unlocked.Has(id);
        if (!any) continue;
        FoodGroup& g = gGroups[gScreen.groupCount++];
        g.category = category;
        g.title.Clear();
        g.note.Set(In(ja, "Number of these ingredients: skill.  ", "この仲間の食材の数：スキル　"));
        for (int grade = 1, n = 0; grade <= 3 && grade * 2 <= s.Places(); ++grade) {
            const int skill = gTables.SkillOf(category, grade);
            if (skill < 0) continue;
            g.title.Add("%s%s", n ? " / " : "", SkillName(skill));
            g.note.Add("%s%d: %s", n++ ? In(ja, ",  ", "　") : "", grade * 2, SkillName(skill));
        }
    }
}

void MakeScreen() {
    static Canteen now;
    static Menu menu;
    static Order next;
    const bool ja = Ja();
    Screen& d = gScreen;
    d = Screen{};
    d.made = true;
    d.stopped = gStopped;
    d.broken = gBook.open && gBook.broken.n;
    if (!gBook.open) {
        d.problem = In(ja, "Load a save to see your meals.", "セーブを読み込むと、料理が出ます。");
        return;
    }
    if (!TablesReady() || ReadCanteen(SaveData(), Stage(), now)) {
        d.problem = In(ja, "The canteen's data cannot be read right now.", "いまは食事場のデータを読めません。");
        return;
    }
    d.gourmet = CountVouchers().gourmet;
    d.pay = PayFor(d.gourmet);
    const bool voucher = d.pay == Pay::Voucher;
    const Currency currency = Chosen();
    if (gPayWith.I() != kOnlyVouchers && !gPay[currency].add) d.payOff = ja ? kCurrencyJa[currency] : kMoney[currency];
    if (!voucher) {
        d.price = MealPrice(currency);
        d.balance = Balance(currency);
    }
    if (gRules == Rules::NotCompared)
        d.rulesNote = In(ja, "Go to a town once to pick set meals, My Sets and your own mixes.", "定食・マイセット・自分で組んだ料理は、一度町に入ると選べます。");
    if (gRules == Rules::Different)
        d.rulesNote = !voucher ? In(ja, "Nothing is eaten without a Gourmet Voucher: the canteen does not work as expected.",
                                    "食事場の動きが思ったものと違うので、高級お食事券なしでは食べられません。")
                            : In(ja, "Only meals you ate before can be used: the canteen does not work as expected.",
                                 "食事場の動きが思ったものと違うので、前に食べた食事だけが使えます。");

    const Tables& t = gTables;
    d.canteen = voucher ? now.WithGourmet() : now.NextTime();
    MakeMenu(t, d.canteen, menu);
    MealList& list = gBook.list;
    d.ticked = list.ticked;
    int order[MealList::kRoom];
    const int count = list.NewestFirst(order);
    for (int i = 0; i < count; ++i) if (const SavedMeal& m = list.of[order[i]]; IsEaten(m.id)) AddLine(d.eaten, m.id, m.keep, menu);
    d.own.from = d.eaten.n;
    for (int i = 0; i < count; ++i) if (const SavedMeal& m = list.of[order[i]]; IsOwn(m.id)) AddLine(d.own, m.id, false, menu);
    d.sets.from = d.own.from + d.own.n;
    for (int i = 0; i < t.rowCount; ++i) {
        const DishRow& row = t.rows[i];
        const Key key = SetKey("set:", i);
        if (!IsSetMeal(row) || (row.Kind() == kFestivalDish && row.Param() != d.canteen.festival && !d.ticked.Is(key.s))) continue;
        AddLine(d.sets, key, false, menu);
    }
    d.mySets.from = d.sets.from + d.sets.n;
    for (int i = 0; i < t.rowCount; ++i) if (t.rows[i].Kind() == kMySet) AddLine(d.mySets, SetKey("myset:", t.rows[i].Param()), false, menu);

    d.hasNext = NextMeal(d.canteen, d.pay, menu, next);
    if (d.hasNext) d.next = next.name;
    if (d.hasNext && next.problem != Problem::None) d.nextProblem = TextOf(ja, next.problem);

    const Served* const choose = menu.Kind(t, kChoose);
    d.canCompose = gRules == Rules::Same && choose;
    if (!d.canCompose) return;
    d.seed = choose->seed;
    d.places = d.canteen.Places();
    MakeGroups(d.canteen);
}

void ForgetScreen() {
    gScreen.made = false;
    gNextScreen = 0;
}
void ScreenStep() {
    static int chosen = -1;
    if (const int now = gPayWith.I() * 2 + gCurrency.I(); chosen != now) {
        chosen = now;
        gNextScreen = 0;                 // the lines below the two choices follow them at once
    }
    if (gNow < gNextScreen || gNow - gDrawnAt > 2) return;
    gNextScreen = gNow + 1;
    MakeScreen();
}
void MealsChanged() {
    gMealsChangedAt = Seconds();
    gNextScreen = 0;
}

// ---------- the page ----------
Key gEditing, gRenaming, gRemoving;      // the meal whose buttons are shown / whose name is edited / that is about to be removed
char gRenameText[kNameBytes];
Foods gPicked;                           // the ingredients of the meal that is put together
char gPickedName[kNameBytes];
bool gListFull;

const char* Of(const Ui& ui, const char* english, const char* japanese) { return ui.ja ? japanese : english; }

void DrawButtons(const Ui& ui, const MealLine& l, bool eaten) {
    if (gRenaming.Is(l.key.s)) {
        const int typed = ui.input("name", gRenameText, sizeof gRenameText, ui.line * 13, true);
        ui.sameLine();
        const bool ok = ui.smallButton("ok", "OK", true) || (typed & kUiEnter);
        ui.sameLine();
        if (ui.smallButton("cancel", Of(ui, "Cancel", "やめる"), true)) {
            gRenaming.Clear();
        } else if (ok) {
            gRenaming.Clear();
            gBook.Rename(l.key, gRenameText);
            MealsChanged();
            Detail("renamed in the menu: %s", l.key.s);
        }
        return;
    }
    if (eaten) {
        bool keep = l.keep;
        if (ui.check("keep", Of(ui, "Keep", "残す"), &keep, nullptr, true)) {
            gBook.Keep(l.key, keep);
            MealsChanged();
            Detail("keep=%d in the menu: %s", keep, l.key.s);
        }
        ui.sameLine();
    }
    if (ui.smallButton("rename", Of(ui, "Rename", "名前を変える"), true)) {
        gRenaming = l.key;
        Text<kNameBytes> name;
        name.Set(l.name.s);
        std::memcpy(gRenameText, name.s, sizeof gRenameText);
    }
    ui.sameLine();
    const bool sure = gRemoving.Is(l.key.s);
    if (!ui.smallButton("remove", sure ? Of(ui, "Click again to remove", "もう一度押すと消えます") : Of(ui, "Remove", "消す"), true)) return;
    gRemoving = l.key;
    if (!sure) return;
    gRemoving.Clear();
    gBook.Remove(l.key);
    MealsChanged();
    Detail("removed in the menu: %s", l.key.s);
}

void DrawMeal(const Ui& ui, const MealLine& l, bool eaten, bool own) {
    ui.id(l.key.s);
    bool on = gScreen.ticked.Is(l.key.s);
    Text<900> made;
    if (l.made.n) made.Add("%s%s", Of(ui, "Ingredients: ", "食材："), l.made.s);
    if (ui.check("check", l.name.s, &on, made.s, !l.problem || on)) {
        gBook.Tick(on ? l.key : Key{});
        MealsChanged();
        Detail("ticked in the menu: %s", on ? l.key.s : "(none)");
    }
    if (eaten || own) {
        ui.sameLine();
        if (ui.smallButton("edit", Of(ui, "Edit", "直す"), true)) {
            if (gEditing.Is(l.key.s)) gEditing.Clear();
            else gEditing = l.key;
            gRenaming.Clear();
            gRemoving.Clear();
        }
    }
    ui.indent();
    if (l.gives.n) ui.note(l.gives.s);
    if (l.problem) ui.warn(Say("%s%s", Of(ui, "Not now: ", "いまは食べられません："), l.problem));
    if ((eaten || own) && gEditing.Is(l.key.s)) DrawButtons(ui, l, eaten);
    ui.end();
    ui.end();
}

void DrawList(const Ui& ui, const Lines& lines, bool eaten, bool own) {
    const bool box = lines.n > 5 && &lines != &gScreen.mySets;       // a long list gets a box of its own that scrolls; there are always six My Sets
    if (box && !ui.scroll("list", 18)) return;
    for (int i = 0; i < lines.n; ++i) DrawMeal(ui, gLines[lines.from + i], eaten, own);
    if (box) ui.end();
}

void DrawComposer(const Ui& ui) {
    const Screen& d = gScreen;
    const bool ja = Ja();
    ui.heading(Say(Of(ui, "New mix: pick %d ingredients", "新しい料理：食材を %d 品選ぶ"), d.places));
    Foods kept;                          // what is still there after a change of the save or of the canteen's level
    for (int i = 0; i < gPicked.n && kept.n < d.places; ++i) if (d.canteen.unlocked.Has(gPicked.of[i])) kept.of[kept.n++] = gPicked.of[i];
    gPicked = kept;
    Text<1300> picked;
    picked.Add(Of(ui, "Picked %d of %d: ", "選んだ食材 %d/%d："), gPicked.n, d.places);
    for (int i = 0; i < gPicked.n; ++i) picked.Add("%s%s", i ? In(ja, ", ", "・") : "", FoodName(gPicked.of[i]));
    if (!gPicked.n) picked.Put("-");
    ui.note(picked.s);

    const Cooked cooked = Cook(gTables, d.canteen, kChoose, gPicked, d.seed);
    if (gPicked.n) {
        Text<800> gives;
        PutGives(gives, ja, cooked.meal, cooked.fixedSkills);
        ui.text(kUiGreen, gives.s);
    }

    ui.text(0, Of(ui, "Name", "名前"));
    ui.sameLine();
    ui.input("newname", gPickedName, sizeof gPickedName, ui.line * 13, true);
    const bool wasFull = gListFull;
    if (ui.button("add", Of(ui, "Add this mix", "この料理を足して選ぶ"), gPicked.n == d.places)) {
        const SavedMeal* const m = gBook.AddOwn(CleanName(gPickedName).n ? gPickedName : NameFor(ja, &cooked.meal), gPicked);
        Detail("put together in the menu: %s, ingredients %s", m ? m->id.s : "the list is full", TextOf(gPicked));
        gListFull = !m;
        if (m) gBook.Tick(Key(m->id));
        MealsChanged();
        gPicked = Foods{};
        gPickedName[0] = 0;
    }
    if (wasFull) ui.warn(Of(ui, "The list is full. Remove a meal first.", "一覧がいっぱいです。先にどれかを消してください。"));

    ui.note(Of(ui, "Only ingredients you have unlocked are listed.", "手に入れた食材だけが並びます。"));
    ui.help(Of(ui, "More ingredients of the same type raise that boost.", "同じ種類の食材が多いほど、その効果が大きくなります。"));
    static constexpr const char* kTypes[2][4] = {{" (attack)", " (defense)", " (resistance)", ""}, {"（攻撃）", "（防御）", "（耐性）", ""}};
    for (int i = 0; i < d.groupCount; ++i) {
        const FoodGroup& g = gGroups[i];
        if (!ui.tree(Say("group%d", i), g.title.s)) continue;
        ui.note(g.note.s);
        for (int id = 0; id < kFoods; ++id) {
            if (gTables.food[id].category != g.category || !d.canteen.unlocked.Has(id)) continue;
            i32* const at = std::find(gPicked.of, gPicked.of + gPicked.n, id);
            bool on = at != gPicked.of + gPicked.n;
            const char* const label = Say("%s%s", FoodName(id), kTypes[ja][gTables.food[id].type]);
            if (!ui.check(Say("food%d", id), label, &on, nullptr, on || gPicked.n < d.places)) continue;
            if (on && gPicked.n < d.places) {
                gPicked.of[gPicked.n++] = id;
            } else if (!on) {
                std::move(at + 1, gPicked.of + gPicked.n, at);
                gPicked.of[--gPicked.n] = -1;
            }
        }
        ui.end();
    }
}

void DrawSection(const Ui& ui, const char* id, const char* title, const Lines& lines, bool eaten, bool own) {
    if (!ui.fold(id, Say("%s: %d", title, lines.n))) return;
    ui.id(id);
    ui.indent();
    if (eaten) {
        ui.note(lines.n && gScreen.pay != Pay::Voucher ? Of(ui, "Without a Gourmet Voucher they are cooked again, so the skills can differ.",
                                                          "高級お食事券なしでは作り直すので、スキルが変わることがあります。")
                : lines.n ? Of(ui, "They always give the skills of the day you ate them.", "食べた日のスキルが、いつも付きます。")
                          : Of(ui, "Every meal you eat by hand appears here.", "手で食べた食事が、ここに並びます。"));
        if (lines.n) ui.help(Of(ui, "Old meals drop out of the list unless you keep them with Edit.", "「直す」で「残す」を付けない古い食事は、一覧から消えます。"));
    }
    DrawList(ui, lines, eaten, own);
    if (own && gScreen.canCompose) DrawComposer(ui);
    ui.end();
    ui.end();
    ui.gap();
}

void DrawPage(const Ui& ui) {
    if (!gReady) {
        if (gOff.n) ui.warn(Say("%s%s", Of(ui, "Off, nothing is changed: ", "止まっていて、何も変えていません："), gOff.s));
        return;
    }
    gDrawnAt = Seconds();
    if ((ui.ja != 0) != Ja()) gNextScreen = 0;
    SpeakJapanese(ui.ja != 0);
    if (!gEnabled.On()) return;
    ui.row(&gSettings[sAutoEat]);
    ui.row(&gSettings[sEatOnStart]);
    ui.row(&gSettings[sPayWith]);
    ui.row(&gSettings[sCurrency]);
    ui.row(&gSettings[sNotify]);
    ui.gap();
    const Screen& d = gScreen;
    if (!d.made) return ui.note("...");
    if (d.stopped) ui.warn(Of(ui, "It stopped itself. Restart the game to use it again.", "自分で止まりました。ゲームを起動し直すと、また使えます。"));
    if (d.broken)
        ui.warn(Of(ui, "The file with your meals cannot be used, so changes are lost when you close the game.",
                   "料理のファイルが使えないので、変えた所はゲームを閉じるまでです。"));
    if (d.problem) return ui.note(d.problem);

    const char* const nothing = Of(ui, "nothing yet. Tick a meal below, or eat once at the canteen.", "まだありません。下で選ぶか、食事場で一度食べてください。");
    ui.text(d.nextProblem ? kUiOrange : kUiGreen,
            Say("%s%s%s%s", Of(ui, "Next meal: ", "次の食事："), d.hasNext ? d.next.s : nothing,
                d.nextProblem ? Of(ui, ", but not now: ", "。いまは食べられません：") : "", d.nextProblem ? d.nextProblem : ""));
    ui.help(Of(ui, "Tick one meal. With nothing ticked, the last meal you ate by hand is eaten, or a set meal.",
               "1 つだけ選べます。何も選ばなければ、最後に手で食べた食事か、食事場の定食を食べます。"));
    if (d.pay != Pay::Voucher && !d.payOff) {
        const char* const money = MoneyIn(ui.ja != 0, d.pay);
        const char* const line = ui.ja
            ? Say("高級お食事券：%s 枚。次の食事は %s %sです（いま %s）。", Number(d.gourmet), Number(d.price), money, Number(d.balance))
            : Say("Gourmet Vouchers: %s. The next meal costs %s %s (you have %s).", Number(d.gourmet), Number(d.price), money, Number(d.balance));
        if (d.balance < d.price) ui.warn(line);
        else ui.note(line);
        ui.note(Of(ui, "Without a Gourmet Voucher, health and skills depend on the fresh ingredients and change after every quest.",
                   "高級お食事券なしでは、体力とスキルは新鮮な食材で決まり、クエストのたびに変わります。"));
    } else {
        ui.note(Say(Of(ui, "Gourmet Vouchers: %s", "高級お食事券：%s 枚"), Number(d.gourmet)));
    }
    if (d.payOff)
        ui.warn(Say(Of(ui, "Paying with %s is off: the game's code is not as expected. Another mod may have changed it.",
                       "ゲームの中身が思ったものと違うので、%sで払う働きは止まっています。ほかの MOD が変えているのかもしれません。"), d.payOff));
    if (d.rulesNote) ui.warn(d.rulesNote);
    ui.gap();
    DrawSection(ui, "eaten", Of(ui, "Meals you ate", "前に食べた食事"), d.eaten, true, false);
    DrawSection(ui, "sets", Of(ui, "Set meals", "食事場の定食"), d.sets, false, false);
    DrawSection(ui, "mysets", Of(ui, "My Sets", "マイセット"), d.mySets, false, false);
    DrawSection(ui, "own", Of(ui, "Your own mixes", "自分で組んだ料理"), d.own, false, true);
}

// ---------- the base's callbacks ----------
QuestWatch gQuests;
bool Start() {
    if (const char* wrong = FindPlaces(gGame)) {
        gOff.Set(wrong);
        Log("off, nothing is changed: %s", wrong);
        return false;
    }
    HookRequest hook{{gGame.setMeal, {}, 10}, reinterpret_cast<void*>(&OnSetMeal), reinterpret_cast<void**>(&gOriginalSetMeal), "a meal is given",
                     HookState::Busy};
    if (!Read(gGame.setMeal, hook.spot.start) || !InstallHooks(&hook, 1)) {
        gOff.Set("the hook could not be made");
        return false;
    }
    gChatCode = GameCode(addr::kChatMessage, "chat line");
    if (!gChatCode) Log("messages cannot be shown in the chat, so no meal is eaten automatically");
    for (const Currency c : {kZenny, kPoints}) {
        if (const char* wrong = FindPayPlaces(c, gPay[c])) Log("paying with %s: OFF (%s)", kMoney[c], wrong);
        else Detail("paying with %s: ready", kMoney[c]);
    }
    gReady = true;
    return true;
}

void Tick() {
    static bool wasOn;
    gNow = Seconds();
    gOn = gEnabled.On();
    LanguageStep();
    for (QuestEvent e = gQuests.Poll(); e != QuestEvent::None; e = gQuests.Poll()) {
        if (e != QuestEvent::Entered) continue;
        gTown.QuestStarted();
        Meal m;
        Detail("quest %d starts; meal: %s; the last automatic one was %s", gQuests.id, !ReadMeal(m) ? "not readable" : m.Empty() ? "none" : TextOf(m),
               gPaid + gPaidMeals[kZenny] + gPaidMeals[kPoints] ? TextOf(gLastPaid) : "none");
    }
    TitleStep();
    PayStep();                           // a meal already eaten is paid for even when the mod was just switched off
    if (!gOn) {
        if (wasOn) Detail("switched off; arrivals %d, automatic meals %d, vouchers used %d, zenny meals %d, zenny paid %d, points meals %d, "
                          "points paid %d, meals by hand %d, reminders %d, chat lines %d", gArrivals, gAutoMeals, gPaid, gPaidMeals[kZenny],
                          gPaidSum[kZenny], gPaidMeals[kPoints], gPaidSum[kPoints], gHandMeals, gReminders, gChats);
        wasOn = gArrival.there = false;
        return;
    }
    if (!wasOn) gTown.Reset(false);
    if (!wasOn) gArrival.there = false;
    wasOn = true;
    Poll();
    LearnStep();
    ScreenStep();
    if (gNow - gMealsChangedAt >= 1) SaveMeals();
}

void Stop() {                            // the hook only passes the calls on from now on
    gReady = false;
    gOff.Clear();
    SaveMeals();
    if (gUnpaid.there) Detail("stopped before the last meal was paid for: nothing is paid for it");
}

}  // namespace

const Mod lwy::kMod = {.name = "AutoMeal", .version = MOD_VERSION, .splDll = "AutoMeal.dll", .titleEn = "Auto Meal", .titleJa = "オート食事",
                       .aboutEn = "Eats a canteen meal for you after every quest and when you start the game. Pays with a Gourmet Voucher, or "
                                  "the canteen's price in zenny or research points when you have none.",
                       .aboutJa = "クエストから帰ったときと、ゲームを始めたときに、代わりに食事をします。高級お食事券を 1 枚使い、なければ食事場の代金を"
                                  "ゼニーか調査ポイントで払います。",
                       .settings = gSettings, .settingCount = sCount, .changed = nullptr, .start = Start, .tick = Tick, .stop = Stop};
