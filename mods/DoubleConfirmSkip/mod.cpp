// Skip Double Confirmations (DoubleConfirmSkip), the version for Stracker's Loader.
//
// Three parts. Each one checks the game code it uses when the game starts and stays off alone when something is different.
//
// 1. Yes/no questions. The game shows all of them through one function (exe+0x1AE2050). The request holds the text and the "answer": a
//    std::function of the game that takes a number and 0 = Yes, 1 = No, 2 = Cancel. A question is known by the class of its answer (the "key",
//    a place in the exe) together with its text without digits and spaces.
//      - A new question is shown. Its answer is exchanged for a small one of this mod while the game copies the request. When the player answers,
//        the mod remembers it and passes the answer on unchanged. No or Cancel: the question is always shown from then on.
//      - A question that was answered Yes once is not shown. A copy of its answer is called with Yes a few frames later, in the game's main
//        thread. This is done even when the mod was switched off in between, because the game waits for the answer.
//      - Questions about save data, the options and re-creating the hunter or the Palico are never answered and never remembered (kNever).
//        Those in AskKeys and with a word of BlockWords are always shown too.
//    The files DoubleConfirmSkip_learned.json and _declined.json next to the DLL have the same form as those of the SharpPluginLoader version.
//
// 2. Quest ticket. The game gives a ticket to its window with exe+0x1EFC350 (Push). The answer in it is exchanged in the same way, and the
//    ticket gets no switch for the Lucky Voucher. When the window shows this ticket and takes input, the mod calls the function that the Accept
//    button calls. The answer that goes on to the game always says "no voucher". Push itself always runs: without it the window would open with
//    an old ticket.
//
// 3. Abandon Quest opens a second list in the start menu. Two updates of the menu later the mod calls what a press on its first line (go back
//    to the base) calls. It is done inside the menu's own update, because the game may update its windows in another thread. All checks of the
//    game still run, and the game's memory is not written.
//
// The answers of the game are copied, called and deleted only with their own functions. A copy is called at most once and then deleted, and no
// lock is held meanwhile. What this mod puts into a request is two plain numbers (its class and an id), so the game may copy and drop it freely.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using i32 = std::int32_t;
using u32 = std::uint32_t;
using i64 = std::int64_t;
using u64 = std::uint64_t;

// ---------- settings ----------
char gHoldText[64] = "Shift";
char gLanguageText[16] = "en";
char gModeText[16] = "auto";
char gAskText[1024] = "exe+0x32209D8, exe+0x3461570, exe+0x347B180, exe+0x2FCD590";
char gBlockText[1024] = "初期, リセット, セーブデータ, 削除, default, reset, initialize, delete, save data";

void State(char* to, int size, bool ja);
const char* QuestionsOff(bool ja);               // why a row is grey, null = it is not
const char* TicketOff(bool ja);
const char* DelayOff(bool ja);
const char* AbandonOff(bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる",
     .iniHelp = "When this is 0 at the start of the game, a 1 counts from the next start."},
    {.section = "Settings", .key = "YesNoEnabled", .value = 1, .en = "Answer yes/no questions", .ja = "はい・いいえに答える",
     .helpEn = "Only questions you have answered with Yes once. Said No before? When it appears, press Shift and hold it while you choose Yes. "
               "Keep holding for the next ones.",
     .helpJa = "一度「はい」と答えた確認にだけ答えます。前に「いいえ」と答えた確認は、出てから Shift を押し、押したまま「はい」を選ぶと覚えます。"
               "続けて出る確認にも、押したままで効きます。",
     .grey = QuestionsOff},
    {.section = "Settings", .key = "Accept", .flags = kMenuOnly, .value = 1, .en = "Accept quest tickets", .ja = "クエストの受注を進める",
     .helpEn = "Presses Accept for your own quests, for quests you join and for SOS. Hold Shift to get the usual ticket.",
     .helpJa = "自分のクエスト、参加するクエスト、救難信号で、「受注する」を押します。Shift を押していれば、いつもの受注の画面が出ます。",
     .grey = TicketOff},
    {.section = "Settings", .key = "RetireEnabled", .value = 1, .en = "Abandon quests in one step", .ja = "リタイアを 1 回で済ませる",
     .helpEn = "After Abandon Quest you go straight back to your base. Hold Shift to get the usual list.",
     .helpJa = "リタイアを選ぶと、2 回目の選択なしで拠点へ戻ります。Shift を押していれば、いつもの選択が出ます。",
     .grey = AbandonOff},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "HoldKeyForNormal", .kind = Kind::Text, .flags = kIniOnly | kNextStart, .en = "Key for the usual screens",
     .ja = "いつもの画面を出すキー",
     .helpEn = "Hold it while you choose a quest or Abandon Quest to get the usual ticket or list. To have a question remembered that you once "
               "answered with No, press it after the question appears and hold it while you choose Yes. Names: Shift, LShift, RShift, Ctrl, LCtrl, "
               "RCtrl, Alt, Space, Tab, CapsLock, F1 to F24, a letter, a digit, or a key code such as 0x10. None = no key.",
     .text = gHoldText, .textSize = sizeof gHoldText},
    {.section = "Settings", .key = "Language", .kind = Kind::Text, .flags = kIniOnly | kNextStart, .en = "Language of the chat lines",
     .ja = "チャットの言葉", .helpEn = "en = English, ja = Japanese.", .text = gLanguageText, .textSize = sizeof gLanguageText},

    {.section = "YesNo", .kind = Kind::Heading, .flags = kIniOnly,
     .helpEn = "What you answered is kept in DoubleConfirmSkip_learned.json (Yes) and DoubleConfirmSkip_declined.json (No or Cancel) next to this "
               "file. Delete both while the game is closed, and every question is new again."},
    {.section = "YesNo", .key = "Mode", .kind = Kind::Text, .flags = kIniOnly, .en = "What to do", .ja = "はたらき",
     .helpEn = "auto = answer the remembered questions with Yes, log = answer and remember nothing, only write the questions to the log (WriteLog).",
     .text = gModeText, .textSize = sizeof gModeText},
    {.section = "YesNo", .key = "AskKeys", .kind = Kind::Text, .flags = kIniOnly | kNextStart, .en = "Questions that are always shown",
     .ja = "いつも出す確認",
     .helpEn = "With commas, at most about 1,000 letters. exe+0x... is every question with this number, exe+0x...&text only those that contain the "
               "text, and a whole name from "
               "DoubleConfirmSkip_learned.json only that one question. At first: selling for zenny, selling from the item box, giving up an item, "
               "Steamworks fuel. Others you may want to add: exe+0x347FF78 selling on the reward screen, exe+0x33B5A80 sending an SOS, "
               "exe+0x3481FA0 and exe+0x34874A0 quitting the game, exe+0x3481F70 back to the title screen, exe+0x3481F40, exe+0x2FAF338 and "
               "exe+0x347FF18 saving, exe+0x348AFD0 Gourmet Voucher, exe+0x346CB68&<STYL MOJI_YELLOW_DEFAULT> upgrades that cannot be rolled back, "
               "exe+0x348B420&<STYL MOJI_RED_DEFAULT> joining a quest with a red warning.",
     .text = gAskText, .textSize = sizeof gAskText},
    {.section = "YesNo", .key = "BlockWords", .kind = Kind::Text, .flags = kIniOnly | kNextStart, .en = "Words of questions that are always shown",
     .ja = "いつも出す確認の言葉",
     .helpEn = "With commas. Capital letters do not matter. To have such a question answered, take the word out here too. "
               "At most about 1,000 letters.",
     .text = gBlockText, .textSize = sizeof gBlockText},
    {.section = "YesNo", .key = "InferUnlearned", .flags = kIniOnly, .value = 0, .en = "Answer questions never seen before", .ja = "初めての確認にも答える",
     .helpEn = "Works when at least 3 questions are remembered and all have the same U in DoubleConfirmSkip_learned.json."},
    {.section = "YesNo", .key = "AutoDelayFrames", .kind = Kind::Int, .flags = kIniOnly, .value = 2, .low = 1, .high = 60,
     .en = "Wait before the answer", .ja = "答えるまでの待ち", .helpEn = "In frames."},
    {.section = "YesNo", .key = "ChatOnLearn", .flags = kIniOnly, .value = 1, .en = "Chat line for new questions", .ja = "覚えたときにチャットに出す",
     .helpEn = "Tells what was remembered, and how to have it remembered after a No. It comes when your hunter walks again."},
    {.section = "YesNo", .key = "ChatOnAuto", .flags = kIniOnly, .value = 0, .en = "Chat line for every answer", .ja = "答えるたびにチャットに出す"},

    {.section = "Ticket", .kind = Kind::Heading, .flags = kIniOnly,
     .helpEn = "The automatic accept never uses a Lucky Voucher. To use one, hold the key while you choose the quest."},
    {.section = "Ticket", .key = "AcceptEnabled", .flags = kIniOnly, .value = 1, .en = "Press Accept on quest tickets", .ja = "受注するを押す"},
    {.section = "Ticket", .key = "AcceptOwn", .flags = kIniOnly, .value = 1, .en = "For your own quests", .ja = "自分のクエスト"},
    {.section = "Ticket", .key = "AcceptJoin", .flags = kIniOnly, .value = 1, .en = "For quests you join and SOS", .ja = "参加するクエストと救難信号"},
    {.section = "Ticket", .key = "AcceptDelayFrames", .kind = Kind::Int, .flags = kAdvanced, .value = 2, .low = 1, .high = 180,
     .en = "Wait before Accept", .ja = "「受注する」までの待ち",
     .helpEn = "Raise it when quests are not accepted. 60 frames are one second at 60 fps.",
     .helpJa = "受注がうまく進まないときに増やします。60 fps なら、60 コマで 1 秒です。", .formatEn = "%.0f frames", .formatJa = "%.0f コマ",
     .grey = DelayOff},
    {.section = "Ticket", .key = "AcceptChat", .flags = kIniOnly, .value = 1, .en = "Chat line after Accept was pressed", .ja = "押したあとチャットに出す"},
};

Setting& Named(const char* key) {
    for (Setting& s : gSettings) if (!std::strcmp(s.key, key)) return s;
    __builtin_trap();
}
Setting &sEnabled = Named("Enabled"), &sYesNo = Named("YesNoEnabled"), &sAcceptBox = Named("Accept"), &sRetire = Named("RetireEnabled"),
        &sInfer = Named("InferUnlearned"), &sDelay = Named("AutoDelayFrames"), &sChatOnLearn = Named("ChatOnLearn"),
        &sChatOnAuto = Named("ChatOnAuto"), &sAccept = Named("AcceptEnabled"), &sOwn = Named("AcceptOwn"), &sJoin = Named("AcceptJoin"),
        &sAcceptDelay = Named("AcceptDelayFrames"), &sAcceptChat = Named("AcceptChat");

// the same for the hooks, which may run in any thread
std::atomic<bool> gEnabled{false}, gYesNo{false}, gAuto{false}, gInfer{false}, gChatOnLearn{false}, gChatOnAuto{false};
std::atomic<bool> gAccept{false}, gOwn{false}, gJoin{false}, gAcceptChat{false}, gRetire{false};

// set in Start(), not changed afterwards
bool gJapanese;
int gHoldKey;                                    // virtual key code, 0 = none
char gHoldName[64];                              // as it stands in the ini file

// ---------- the parts ----------
struct Part {
    const char* en;
    std::atomic<bool> ready{false}, off{false};  // hooked; stays off in this start of the game
};
Part gQuestions{"yes/no questions"}, gTicket{"quest tickets"}, gAbandon{"abandoning quests"};
std::atomic<bool> gWorks{false}, gOffAtStart{false}, gListTooLong{false};
std::atomic<i64> gFrame{0};

const char* WhyOff(const Part& part, bool ja) {
    if (!part.off) return nullptr;
    return ja ? "この部分は、ゲームの起動のときに自分で止まりました。わけは DoubleConfirmSkip.log に出ています。"
              : "This part stopped itself when the game started. DoubleConfirmSkip.log says why.";
}
const char* QuestionsOff(bool ja) { return WhyOff(gQuestions, ja); }
const char* TicketOff(bool ja) { return WhyOff(gTicket, ja); }
const char* DelayOff(bool) { return gTicket.off || !sAccept.On() ? "" : nullptr; }
const char* AbandonOff(bool ja) { return WhyOff(gAbandon, ja); }

bool Working(const Part& part) { return gWorks.load(std::memory_order_acquire) && part.ready.load(std::memory_order_relaxed); }
i64 Milliseconds() { return static_cast<i64>(Seconds() * 1000.0); }

// Everything below that hooks and the game's thread share is read and written under this lock. The game is never called while it is held.
SRWLOCK gLock = SRWLOCK_INIT;
struct Locked {
    Locked() { AcquireSRWLockExclusive(&gLock); }
    ~Locked() { ReleaseSRWLockExclusive(&gLock); }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;
};

// ---------- lines for the log, written there by the next tick ----------
constexpr int kMostNotes = 48;
SRWLOCK gNotesLock = SRWLOCK_INIT;
char gNotes[kMostNotes][960];
int gFirstNote, gNoteCount, gLostNotes;

__attribute__((format(printf, 1, 2))) void Note(const char* format, ...) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    char line[sizeof gNotes[0]];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    AcquireSRWLockExclusive(&gNotesLock);
    if (gNoteCount < kMostNotes) std::memcpy(gNotes[(gFirstNote + gNoteCount++) % kMostNotes], line, sizeof line);
    else ++gLostNotes;
    ReleaseSRWLockExclusive(&gNotesLock);
}

void WriteNotes() {
    for (;;) {
        char line[sizeof gNotes[0]];
        AcquireSRWLockExclusive(&gNotesLock);
        const bool any = gNoteCount > 0;
        const int lost = any ? 0 : gLostNotes;
        if (any) {
            std::memcpy(line, gNotes[gFirstNote], sizeof line);
            gFirstNote = (gFirstNote + 1) % kMostNotes;
            --gNoteCount;
        } else gLostNotes = 0;
        ReleaseSRWLockExclusive(&gNotesLock);
        if (lost) Detail("(%d more lines did not fit)", lost);
        if (!any) return;
        Detail("%s", line);
    }
}

// ---------- text ----------
// The game's texts are UTF-8. They are compared as UTF-16, as in the SharpPluginLoader version, so that both know the same questions.
constexpr int kGameText = 1024;                  // bytes that are read of a question
constexpr int kText = 1120, kFull = kText + 32;  // UTF-16 units: a question; key, "|" and text

bool IsSpace(wchar_t c) {
    return c == 0x20 || (c >= 9 && c <= 13) || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 ||
           c == 0x202F || c == 0x205F || c == 0x3000;
}

bool IsDigit(wchar_t c) {                        // the decimal digits of all scripts, ten in a row each
    constexpr wchar_t kZeros[] = {0x0660, 0x06F0, 0x07C0, 0x0966, 0x09E6, 0x0A66, 0x0AE6, 0x0B66, 0x0BE6, 0x0C66, 0x0CE6, 0x0D66, 0x0DE6,
                                  0x0E50, 0x0ED0, 0x0F20, 0x1040, 0x1090, 0x17E0, 0x1810, 0x1946, 0x19D0, 0x1A80, 0x1A90, 0x1B50, 0x1BB0,
                                  0x1C40, 0x1C50, 0xA620, 0xA8D0, 0xA900, 0xA9D0, 0xA9F0, 0xAA50, 0xABF0, 0xFF10};
    if (c < 0x80) return c >= '0' && c <= '9';
    return std::any_of(std::begin(kZeros), std::end(kZeros), [c](wchar_t zero) { return c >= zero && c < zero + 10; });
}

bool IsHigh(wchar_t c) { return (c & 0xFC00) == 0xD800; }
bool IsLow(wchar_t c) { return (c & 0xFC00) == 0xDC00; }

// one letter from UTF-16 to UTF-8; gives the number of bytes
int NextLetter(const wchar_t*& from, char (&to)[4]) {
    u32 c = *from++;
    if (IsHigh(static_cast<wchar_t>(c)) && IsLow(*from)) c = 0x10000 + ((c & 0x3FF) << 10) + (*from++ & 0x3FF);
    else if ((c & 0xF800) == 0xD800) c = 0xFFFD;
    if (c < 0x80) return to[0] = static_cast<char>(c), 1;
    const int n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (int i = n - 1; i > 0; --i, c >>= 6) to[i] = static_cast<char>(0x80 | (c & 0x3F));
    to[0] = static_cast<char>((n == 2 ? 0xC0 : n == 3 ? 0xE0 : 0xF0) | c);
    return n;
}

struct Utf8 {                                    // for the log and the chat; cut when it is too long, never inside of a letter
    char s[720];
    explicit Utf8(const wchar_t* from) {
        std::size_t n = 0;
        while (*from) {
            char letter[4];
            const auto m = static_cast<std::size_t>(NextLetter(from, letter));
            if (n + m >= sizeof s) break;
            std::memcpy(s + n, letter, m);
            n += m;
        }
        s[n] = 0;
        for (char* p = s; *p; ++p) if (*p == '\r' || *p == '\n') *p = ' ';
    }
};

template <int N> void FromUtf8(const char* from, int bytes, wchar_t (&to)[N]) {
    const int n = bytes > 0 ? MultiByteToWideChar(CP_UTF8, 0, from, bytes, to, N - 1) : 0;
    to[n > 0 ? n : 0] = 0;
}

// The text part of a question's name: without digits and white space. "to" has room for all of it.
void Plain(const wchar_t* from, wchar_t* to) {
    for (; *from; ++from) if (!IsSpace(*from) && !IsDigit(*from)) *to++ = *from;
    *to = 0;
}

// every run of white space becomes one space, none at the ends. "to" may be "from"
void Tidy(const wchar_t* from, wchar_t* to) {
    const wchar_t* const start = to;
    bool space = false;
    for (; *from; ++from) {
        if (IsSpace(*from)) { space = true; continue; }
        const wchar_t c = *from;
        if (space && to != start) *to++ = ' ';
        space = false;
        *to++ = c;
    }
    *to = 0;
}

// without the game's marks for colors and the like: from "<" to the next ">"
void WithoutMarks(const wchar_t* from, wchar_t* to) {
    wchar_t* const start = to;
    for (; *from; ++from) {
        if (*from == '<')
            if (const wchar_t* end = std::wcschr(from, '>')) { from = end; continue; }
        *to++ = *from;
    }
    *to = 0;
    Tidy(start, start);
}

// Up to a zero byte or kGameText bytes.
void ReadGameText(u64 at, wchar_t (&to)[kText]) {
    char b[kGameText + 64];
    int n = 0;
    bool ends = false, lost = false;
    while (at && !ends && !lost && n < kGameText) {
        if (Read(at + static_cast<u64>(n), b + n, 64)) {             // in pieces; near the end of a memory region byte by byte
            const void* zero = std::memchr(b + n, 0, 64);
            ends = zero != nullptr;
            n = zero ? static_cast<int>(static_cast<const char*>(zero) - b) : n + 64;
        } else {
            lost = !Read(at + static_cast<u64>(n), b + n, 1);
            ends = !lost && !b[n];
            if (!lost && !ends) ++n;
        }
    }
    FromUtf8(b, n, to);
    if (!at) std::wcscpy(to, L"(null)");
    if (lost) std::wcscat(to, L"(unreadable)");
}

int Hex4(const wchar_t* at) {                    // the number of four hex digits, -1 = something else
    int v = 0;
    for (int i = 0; i < 4; ++i) {
        const wchar_t c = at[i] | 32;
        if (at[i] >= '0' && at[i] <= '9') v = v * 16 + at[i] - '0';
        else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10;
        else return -1;
    }
    return v;
}

u64 HashOf(const wchar_t* text) {                // never 0
    u64 h = 14695981039346656037ull;
    for (; *text; ++text) h = (h ^ *text) * 1099511628211ull;
    return h ? h : 1;
}

void Now(wchar_t (&to)[24]) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::swprintf(to, std::size(to), L"%04d-%02d-%02d %02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

// ---------- the chat ----------
// One line per frame. Lines that would come right before a menu or a loading screen wait until the hunter has walked one metre; at most 8 of
// them, and the same one twice in a row is kept once.
struct Words { const char *en, *ja; };
constexpr Words kSayLearned{"[Confirm] Auto-Yes from now on: {text}", "【確認】次から自動で「はい」：{text}"};
constexpr Words kSayAuto{"[Confirm] Auto-Yes: {text}", "【確認】自動で「はい」：{text}"};
constexpr Words kSayDeclined{"[Confirm] Not remembered. When it opens, hold {key} + Yes: {text}",
                             "【確認】覚えません。出てから {key} を押しながら「はい」で覚えます：{text}"};
constexpr Words kSayDeclinedNoKey{"[Confirm] Not remembered (see the README): {text}", "【確認】覚えません（覚えさせ方は README）：{text}"};
constexpr Words kSayNoVoucher{"[Quest] No Lucky Voucher used. To use one, hold {key} when choosing the quest.",
                              "【受注】券は使っていません。使うときは {key} を押しながらクエストを選びます"};
constexpr Words kSayNoVoucherNoKey{"[Quest] No Lucky Voucher used (see the README).", "【受注】券は使っていません（使い方は README）"};
constexpr Words kSayStopped{"[Quest] {key} held: auto accept stopped (no Lucky Voucher on this ticket).",
                            "【受注】{key} が押されたので自動の受注を止めました（今回は券を使えません）"};
constexpr Words kSayToggle{"[Quest] Can't use a Lucky Voucher here. To use one, go back and pick again holding {key}.",
                           "【受注】今回は券を使えません。使うときは戻って {key} を押しながら選び直します"};
constexpr Words kSayToggleNoKey{"[Quest] Can't use a Lucky Voucher here (see the README).", "【受注】今回は券を使えません（使い方は README）"};
constexpr Words kSayAccepted{"[Quest] Chose Accept for you.", "クエストの受注を自動で選びました"};
constexpr Words kSayJoined{"[Quest] Chose to join the quest for you.", "クエストへの参加を自動で選びました"};

struct ChatText {
    char s[384] = {};
    ChatText() = default;
    explicit ChatText(const Words& words, const char* text = "") {
        std::size_t n = 0;
        const auto add = [&](const char* what, std::size_t length) {
            if (n + length >= sizeof s) return;
            std::memcpy(s + n, what, length);
            n += length;
        };
        for (const char* p = gJapanese ? words.ja : words.en; *p;) {
            if (!std::strncmp(p, "{key}", 5)) add(gHoldName, std::strlen(gHoldName)), p += 5;
            else if (!std::strncmp(p, "{text}", 6)) add(text, std::strlen(text)), p += 6;
            else add(p++, 1);
        }
        s[n] = 0;
    }
};

// A question in a chat line: without marks, line breaks as spaces, at most this wide (ASCII letters count 1, others 2). A longer line could not
// be read before the chat fades.
constexpr int kChatWidth = 52;

int WidthOf(wchar_t c) { return c < 0x80 ? 1 : 2; }

void NoticeOf(const wchar_t* text, const wchar_t* full, wchar_t (&to)[kFull]) {      // not cut; the key when no text is left
    WithoutMarks(text, to);
    if (*to) return;
    const std::size_t n = std::wcscspn(full, L"|");
    std::wmemcpy(to, full, n);
    to[n] = 0;
}

struct Short : Utf8 {
    Short(const wchar_t* text, const wchar_t* full) : Utf8(L"") {
        wchar_t t[kFull];
        NoticeOf(text, full, t);
        int width = 0, cut = 0, used = 0;
        for (const wchar_t* p = t; *p; ++p) if (!IsLow(*p)) width += WidthOf(*p);
        if (width > kChatWidth) {
            while (t[cut]) {
                const int step = IsHigh(t[cut]) && IsLow(t[cut + 1]) ? 2 : 1;
                if (used + WidthOf(t[cut]) > kChatWidth - 3) break;
                used += WidthOf(t[cut]);
                cut += step;
            }
            while (cut && IsSpace(t[cut - 1])) --cut;
            std::wcscpy(t + cut, L"...");
        }
        static_cast<Utf8&>(*this) = Utf8(t);
    }
};

constexpr int kMostLines = 8;
constexpr double kWalkUnits = 100;               // 1 m
char gChat[kMostLines][sizeof(ChatText)];        // under gLock, as the next ones
int gChatCount;
struct Waiting {
    u32 number;                                  // the remembered questions of this line have it too
    bool learned;                                // says that something is answered from now on
    u64 declined;                                // name (hash) of the declined question that the line is about, 0 = none
    double walked;
    ChatText text;
};
Waiting gWaiting[kMostLines];
int gWaitingCount;
u32 gWaitingNumber;
std::atomic<double> gWalked{0};

void Say(const Words& words) {
    const ChatText line(words);
    const Locked lock;
    if (gChatCount < kMostLines) std::memcpy(gChat[gChatCount++], line.s, sizeof line.s);
}

// under gLock. Gives the number of the line, 0 = 8 lines are waiting already
u32 SayLater(const ChatText& line, bool learned, u64 declined) {
    if (gWaitingCount) {
        const Waiting& last = gWaiting[gWaitingCount - 1];
        if (last.declined == declined && !std::strcmp(last.text.s, line.s)) return last.number;
    }
    if (gWaitingCount >= kMostLines) return 0;
    if (!++gWaitingNumber) ++gWaitingNumber;
    gWaiting[gWaitingCount++] = {gWaitingNumber, learned, declined, gWalked.load(std::memory_order_relaxed), line};
    return gWaitingNumber;
}

// The hunter counts as walking when he moves by small steps, in the same stage and without a jump for the last 90 frames.
void Walk() {
    static u64 hunter;
    static int stage;
    static float last[3];
    static i64 steadyFrom;
    const u64 now = MainPlayer();
    const i64 frame = gFrame.load(std::memory_order_relaxed);
    float at[3];
    if (!now || !PositionOf(now, at)) {
        hunter = 0;
        return;
    }
    const int here = Stage();
    const float x = at[0] - last[0], y = at[1] - last[1], z = at[2] - last[2], step = __builtin_sqrtf(x * x + y * y + z * z);
    std::memcpy(last, at, sizeof last);
    if (now != hunter || here != stage || !(step <= 300.0f)) steadyFrom = frame;     // more than 3 m in a frame is no walking
    else if (frame - steadyFrom >= 90) gWalked.store(gWalked.load(std::memory_order_relaxed) + static_cast<double>(step), std::memory_order_relaxed);
    hunter = now;
    stage = here;
}

// ---------- the hold key ----------
bool HoldKeyDown() { return gHoldKey > 0 && (GetAsyncKeyState(gHoldKey) & 0x8000) != 0; }

bool GameWindowInFront() {                       // any thread
    const HWND front = GetForegroundWindow();
    DWORD process = 0;
    if (front) GetWindowThreadProcessId(front, &process);
    return process == GetCurrentProcessId();
}

int KeyByName(const char* name) {                // -1 = unknown. The names of the SharpPluginLoader version
    constexpr struct { const char* name; int key; } kNames[] = {
        {"", 0}, {"none", 0}, {"off", 0}, {"shift", VK_SHIFT}, {"lshift", VK_LSHIFT}, {"leftshift", VK_LSHIFT}, {"rshift", VK_RSHIFT},
        {"rightshift", VK_RSHIFT}, {"ctrl", VK_CONTROL}, {"control", VK_CONTROL}, {"lctrl", VK_LCONTROL}, {"leftctrl", VK_LCONTROL},
        {"rctrl", VK_RCONTROL}, {"rightctrl", VK_RCONTROL}, {"alt", VK_MENU}, {"space", VK_SPACE}, {"tab", VK_TAB}, {"capslock", VK_CAPITAL}};
    for (const auto& n : kNames) if (!_stricmp(name, n.name)) return n.key;
    const std::size_t n = std::strlen(name);
    const char c = static_cast<char>(name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0]);
    if (n == 1) return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : -1;
    if (c == 'F' && n <= 3 && std::strspn(name + 1, "0123456789") == n - 1) {
        const int f = std::atoi(name + 1);
        return f >= 1 && f <= 24 ? VK_F1 + f - 1 : -1;
    }
    if (c == '0' && (name[1] | 32) == 'x' && n > 2 && std::strspn(name + 2, "0123456789abcdefABCDEF") == n - 2) {
        const unsigned long k = std::strtoul(name + 2, nullptr, 16);
        return k > 0 && k < 256 ? static_cast<int>(k) : -1;
    }
    return -1;
}

// ---------- the game's code ----------
constexpr u64 kExeSize = 0x55D3000;
bool InExe(u64 p) { return p >= Exe() && p < Exe() + kExeSize; }
u64 At(u64 address) {                            // the 8 bytes stored there, 0 when they cannot be read
    u64 v = 0;
    return Read(address, v) ? v : 0;
}

constexpr u64 kDialog = 0x1AE2050;               // sMhGUI, request: shows a yes/no question
constexpr u64 kPush = 0x1EFC350;                 // ticket window, request, 1 = vouchers can be used, 1 = own quest
constexpr u64 kAcceptPress = 0x1EFB850;          // ticket window, button (0 = accept)
constexpr u64 kOptionRun = 0x1ECDC30;            // start menu, number of the option, object
constexpr u64 kMenuUpdate = 0x1ED0810;           // start menu: its step in every frame
constexpr u64 kSecondPress = 0x1ECAEB0;          // start menu, line of the second list, its item
constexpr u64 kQueue = 0x1140250, kOpenTicket = 0x114F4B0, kBuildOwn = 0x1143E20, kBuildJoin = 0x1143FB0, kAssign = 0x1EFB4F0, kThunk = 0x1142AA0;
constexpr u64 kAnswerOwn = 0x1141C40, kAnswerJoin = 0x11415E0, kCallOwn = 0x1142AD0, kCallJoin = 0x1142930;
constexpr u64 kFillSecond = 0x1ED1880, kAbandonQuest = 0x1B71570, kGuiUnit = 0x1FB6A70;
constexpr u64 kCommandTable = 0x3226A00, kOwnTable = 0x32263D0, kJoinTable = 0x3226400, kWindowTable = 0x3486A10, kMenuTable = 0x3481908;
constexpr u64 kRewardSell = 0x347FF78;           // class of the answer of the reward screen's sell question
constexpr u64 kAbandonLines = 0x3FC0EE0, kAbandonRecord = 0x3FC0C40;

struct Bytes { const char* name; u64 at; const char* hex; };
struct Leads { const char* name; u64 at; const char* hex; u64 to; };         // an instruction that ends with a 4-byte distance to "to"
struct Entry { const char* name; u64 table; int number; u64 to; };           // of a method table

constexpr Bytes kDialogBytes[] = {
    {"yes/no question", kDialog, "48 89 5C 24 08 48 89 7C 24 10 55 48 8D AC 24 E0 FE FF FF 48 81 EC 20 02 00 00 48 8B F9"}};

constexpr Bytes kTicketBytes[] = {
    {"ticket: push", kPush, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20"},
    {"ticket: queue", kQueue, "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 41 56 41 57 48 8D 6C 24"},
    {"ticket: open", kOpenTicket, "48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 81 EC 80 00 00 00 8B 02 48"},
    {"ticket: own quest", kBuildOwn, "48 89 5C 24 08 48 89 7C 24 10 55 48 8D 6C 24 A9 48 81 EC 00 01 00 00 8B"},
    {"ticket: joined quest", kBuildJoin, "48 89 5C 24 10 55 48 8D 6C 24 A9 48 81 EC 00 01 00 00 83 B9 5C 36 00 00"},
    {"ticket: answer, own quest", kAnswerOwn, "48 8B C4 48 89 58 10 48 89 78 18 55 48 8D A8 98 FE FF FF 48 81 EC 60 02"},
    {"ticket: answer, joined quest", kAnswerJoin, "40 55 57 41 57 48 8D 6C 24 B9 48 81 EC E0 00 00 00 44 0F B6 FA 48 8B F9"},
    {"ticket: button", kAcceptPress, "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 85 D2 0F 85 D9 00 00 00 C7 81 C8"},
    {"ticket: copy a request", kAssign, "48 89 5C 24 08 48 89 7C 24 10 55 48 8D 6C 24 A9"},
    {"ticket: the copy leaves the request as it is", 0x1EFB526, "4C 8B 42 48 48 89 4D 0F 4D 85 C0 74 13 49 8B 00 48 8D 55 D7 49 8B C8 FF 10"},
    {"ticket: command", kThunk, "44 0F B6 49 61 48 8B C2 44 0F B6 41 60 48 8D 51 10 48 8B 08 E9"},
    {"ticket: call, own quest", kCallOwn, "45 8B 00 48 83 C1 08 0F B6 12 E9"},
    {"ticket: call, joined quest", kCallJoin, "45 8B 00 48 83 C1 08 0F B6 12 E9"},
    {"ticket: update", 0x1EFC2A0, "40 53 48 83 EC 20 F7 81 98 22 00 00 11 00 00 80"},
    {"ticket: next one", 0x1EFC600, "40 53 48 83 EC 20 48 83 B9 B8 2A 00 00 00 48 8B"},
    {"ticket: setup", 0x1EFBA20, "48 83 EC 58 8B 91 28 29 00 00 48 8B 81 08 29 00"},
    {"ticket: push stores whether vouchers can be used", 0x1EFC414, "44 88 B3 C4 2A 00 00"},
    {"ticket: voucher switch", 0x1EFB810, "85 D2 75 3B 53 48 83 EC 20 48 8B D9 38 91 C4 2A 00 00 74 26"},
    {"ticket: voucher stamp", 0x1EFB86F, "38 91 C4 2A 00 00 0F 84 21 01 00 00"},
};
constexpr Leads kTicketLeads[] = {
    {"ticket: command to push", 0x1142AB4, "E9", kPush},
    {"ticket: call to answer, own quest", 0x1142ADA, "E9", kAnswerOwn},
    {"ticket: call to answer, joined quest", 0x114293A, "E9", kAnswerJoin},
    {"ticket: open to queue", 0x114F5F7, "E8", kQueue},
    {"ticket: own quest to open", 0x1143F73, "E8", kOpenTicket},
    {"ticket: joined quest to open", 0x1144160, "E8", kOpenTicket},
    {"ticket: push to copy", 0x1EFC3C6, "E8", kAssign},
    {"ticket: class of the command", 0x1140336, "48 8D 05", kCommandTable},
    {"ticket: class of the answer, own quest", 0x1143E49, "48 8D 05", kOwnTable},
    {"ticket: class of the answer, joined quest", 0x1144020, "48 8D 05", kJoinTable},
    {"ticket: the buttons use the known function", 0x1EFBF88, "48 8D 15", kAcceptPress},
};
constexpr Entry kTicketEntries[] = {
    {"ticket command", kCommandTable, 2, kThunk},
    {"own quest: copy", kOwnTable, 0, 0x11423C0}, {"own quest: move", kOwnTable, 1, 0x11423C0}, {"own quest: call", kOwnTable, 2, kCallOwn},
    {"own quest: type", kOwnTable, 3, 0x1142ED0}, {"own quest: delete", kOwnTable, 4, 0x2AA260}, {"own quest: get", kOwnTable, 5, 0x240700},
    {"joined quest: copy", kJoinTable, 0, 0x1142210}, {"joined quest: move", kJoinTable, 1, 0x1142210},
    {"joined quest: call", kJoinTable, 2, kCallJoin}, {"joined quest: type", kJoinTable, 3, 0x1142E00},
    {"joined quest: delete", kJoinTable, 4, 0x2AA260}, {"joined quest: get", kJoinTable, 5, 0x240700},
    {"ticket window: buttons", kWindowTable, 74, 0x1EFBF40}, {"ticket window: update", kWindowTable, 76, 0x1EFC2A0},
    {"ticket window: next one", kWindowTable, 79, 0x1EFC600}, {"ticket window: setup", kWindowTable, 90, 0x1EFBA20},
    {"ticket window: close", kWindowTable, 91, 0x1EFB9C0},
};

constexpr Bytes kAbandonBytes[] = {
    {"start menu: run an option", kOptionRun,
     "48 89 5C 24 18 55 56 57 48 8D 6C 24 80 48 81 EC 80 01 00 00 48 63 F2 48 8B D9 C7 81 A8 2B 00 00 4C 00 00 00 83 FE 4B"},
    {"start menu: update", kMenuUpdate,
     "4C 8B DC 55 53 57 41 54 49 8D 6B B8 48 81 EC 28 01 00 00 8B 81 98 22 00 00 45 33 E4 48 8B F9 8B C8 A9 11 00 00 80"},
    {"windows: call of the update", 0x1FB7155, "48 8B 03 48 8B CB 40 88 BB C2 22 00 00 C6 83 C1 22 00 00 00 FF 90 60 02 00 00"},
    {"list: may a line be pressed", 0xB74DA6,
     "48 8B 81 E8 01 00 00 48 8B D9 48 63 91 74 02 00 00 4C 8B 04 D0 41 8B 88 28 06 00 00 8B C1 C1 E8 04 A8 01 0F 84 5A 03 00 00 "
     "41 F6 40 5B 01 0F 84 4F 03 00 00 C1 E9 02 F6 C1 01 0F 85 43 03 00 00"},
    {"second list: press", kSecondPress, "40 55 53 41 56 48 8D 6C 24 E0 48 81 EC 20 01 00 00 8B 81 98 22 00 00 4C 8B F1 48 63 DA A9 11 00 00 80"},
    {"second list: fill", kFillSecond, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 33 F6 48 8D B9 20 2A 00 00"},
    {"second list: what the first line does", 0x1ECBE13,
     "BA 05 00 00 00 48 8B 0D 11 2F 14 03 E8 4C 57 CA FF 33 F6 41 C7 86 A8 2B 00 00 4C 00 00 00 41 89 B6 58 29 00 00 41 88 B6 BC 29 00 00 "
     "41 89 B6 B8 29 00 00 49 C7 86 5C 29 00 00 FF FF FF FF"},
    {"second list: open", 0x1ECF0A3, "48 8B 93 00 29 00 00 41 B0 01 48 8B CB E8 DB 69 0E 00 83 BB 60 29 00 00 FF 75"},
    {"list: call of the press", 0xB750AD,
     "4C 8B 8B 28 01 00 00 4D 85 C9 74 28 40 38 AB 73 01 00 00 75 1C 48 63 93 74 02 00 00 4C 8B 83 E8 01 00 00 48 8B 8B 20 01 00 00 4D 8B 04 D0"},
    {"second list: its lines", kAbandonLines,
     "0D 00 00 00 DB 00 00 00 E9 00 00 00 0A 03 00 00 0E 00 00 00 0D 00 00 00 E8 00 00 00 0B 03 00 00 4C 00 00 00"},
    {"start menu: record of Abandon Quest", kAbandonRecord, "0C 00 00 00 0C 00 00 00 E7 00 00 00 DC 02 00 00"},
};
constexpr Leads kAbandonLeads[] = {
    {"start menu: choice to option", 0x1ECC91C, "E8", kOptionRun},
    {"start menu: Abandon Quest to the list", 0x1ECE0C1, "E9", 0x1ECF09B},
    {"second list: open to fill", 0x1ECF09E, "E8", kFillSecond},
    {"second list: abandon", 0x1ECBE1F, "E8", kAbandonQuest},
    {"start menu: lines of Abandon Quest", 0x1ECE0BA, "48 8D 15", kAbandonLines},
    {"second list: uses the known press", 0x1ECD440, "48 8D 15", kSecondPress},
    {"second list: the quest", 0x1ECBE18, "48 8B 0D", addr::kSQuestPtr},
    {"start menu: its class", 0x1EC10A1, "4C 8D 3D", kMenuTable},
};
constexpr Entry kAbandonEntries[] = {
    {"start menu", kMenuTable, 0, 0x1EC69A0}, {"start menu: step", kMenuTable, 9, kGuiUnit}, {"start menu: update", kMenuTable, 76, kMenuUpdate}};

int FromHex(const char* hex, u8 (&to)[96]) {
    int n = 0;
    for (char* end; *hex && n < 96; hex = end) to[n++] = static_cast<u8>(std::strtoul(hex, &end, 16));
    return n;
}

struct Checked {                                 // reads on after a difference, so that the log names all of them
    bool good = true;
    bool Same(const char* name, u64 at, const char* hex, u64 to = 0) {
        u8 want[96], now[96];
        const auto n = static_cast<std::size_t>(FromHex(hex, want));
        i32 distance = 0;
        bool same = Read(Exe() + at, now, n) && !std::memcmp(now, want, n);
        if (to) same = same && Read(Exe() + at + n, distance) && at + n + 4 + static_cast<u64>(i64{distance}) == to;
        return Judge(name, at, same);
    }
    bool Judge(const char* name, u64 at, bool same) {
        good &= same;
        if (!same) Log("the game's code at exe+0x%llX (%s) is not the expected one", static_cast<unsigned long long>(at), name);
        return same;
    }
    template <std::size_t N> Checked& operator()(const Bytes (&list)[N]) {
        for (const Bytes& b : list) Same(b.name, b.at, b.hex);
        return *this;
    }
    template <std::size_t N> Checked& operator()(const Leads (&list)[N]) {
        for (const Leads& l : list) Same(l.name, l.at, l.hex, l.to);
        return *this;
    }
    template <std::size_t N> Checked& operator()(const Entry (&list)[N]) {
        for (const Entry& e : list) {
            const u64 at = e.table + static_cast<u64>(e.number) * 8;
            Judge(e.name, at, At(Exe() + at) == Exe() + e.to);
        }
        return *this;
    }
};

// ---------- the game's answers (std::function) ----------
// The object begins with its table: copy(to), move(to), call(two pointers), type, delete(whether it lies in memory of its own), get.
// In a request there is room for 0x38 bytes of it and then the pointer to it, which leads into this room or to memory of its own.
using CopyFn = u64 (*)(u64 self, void* to);
using CallFn = void (*)(u64 self, const void* first, const i32* answer);
using DeleteFn = void (*)(u64 self, bool ownMemory);
constexpr u64 kObject = 0x38;

struct Methods {
    u64 table = 0, entry[6] = {};
    explicit Methods(u64 object) : table(object ? At(object) : 0) {
        if (!InExe(table) || !Read(table, entry) || !InExe(entry[0]) || !InExe(entry[4])) table = 0;
    }
    bool Good() const { return table && InExe(entry[2]); }
};

struct Answer {                                  // an own copy of one, made, called and deleted with its own functions
    u64 object;
    alignas(16) u8 room[0x60];

    bool CopyOf(u64 other) {
        const Methods m(other);
        object = 0;
        std::memset(room, 0, sizeof room);
        if (m.Good()) object = reinterpret_cast<CopyFn>(m.entry[0])(other, room);
        return object != 0;
    }
    bool Call(const void* first, const i32* answer) const {
        const Methods m(object);
        if (m.Good()) reinterpret_cast<CallFn>(m.entry[2])(object, first, answer);
        return m.Good();
    }
    void Delete() {
        if (const Methods m(object); m.table) reinterpret_cast<DeleteFn>(m.entry[4])(object, object != reinterpret_cast<u64>(room));
        object = 0;
    }
};

// What stands in for the game's answer: the table below and an id. Its tables stay for good, as the DLL does.
struct StandIn { u64 table, id; };
u64 CopyStandIn(const StandIn* self, StandIn* to) {
    if (to) *to = *self;
    return reinterpret_cast<u64>(to);
}
void DeleteStandIn(const StandIn*, bool) {}

struct StandInTable { u64 of, entry[6]; };
constexpr int kMostTables = 512;                 // the game has about 410 places that ask something
StandInTable gTables[kMostTables];               // under gLock; an entry is never changed again
int gTableCount;

u64 StandInFor(u64 table, void* answered) {       // 0 = no room
    const u64 type = At(table + 3 * 8), get = At(table + 5 * 8), call = reinterpret_cast<u64>(answered);
    const Locked lock;
    for (int i = 0; i < gTableCount; ++i) if (gTables[i].of == table && gTables[i].entry[2] == call) return reinterpret_cast<u64>(gTables[i].entry);
    if (gTableCount >= kMostTables) return 0;
    StandInTable& t = gTables[gTableCount++];
    const u64 copy = reinterpret_cast<u64>(&CopyStandIn);
    t = {table, {copy, copy, call, type, reinterpret_cast<u64>(&DeleteStandIn), get}};
    return reinterpret_cast<u64>(t.entry);
}

struct Exchange {                                // the bytes of a request, while the game's function reads it
    u64 place = 0;
    u8 saved[kObject + 8];
    bool Put(u64 where, u64 table, u64 id) {
        if (!table || !Read(where, saved)) return false;
        place = where;
        std::memset(reinterpret_cast<void*>(place), 0, sizeof saved);
        *reinterpret_cast<StandIn*>(place) = {table, id};
        *reinterpret_cast<u64*>(place + kObject) = place;
        return true;
    }
    void Back() const { std::memcpy(reinterpret_cast<void*>(place), saved, sizeof saved); }
};

// ---------- 1. yes/no questions: the rules ----------
// Never answered and never remembered, whatever the settings say. The class of the answer does not depend on the language of the game.
struct Never { u64 key; const char* what; };
constexpr Never kNever[] = {
    // title screen: delete, overwrite, new game and similar, and the notices there
    {0x3487BA8, "save data"}, {0x3487B48, "save data"}, {0x3487B78, "save data"}, {0x3487BD8, "save data"}, {0x3487C08, "save data"},
    {0x3487A28, "save data"}, {0x3487AB8, "save data"}, {0x3487A88, "save data"}, {0x3487B18, "save data"},
    // saving and loading: overwrite, damaged data
    {0x3119820, "save / load"}, {0x3119880, "save / load"}, {0x3119970, "save / load"}, {0x31198E0, "save / load"}, {0x3119850, "save / load"},
    {0x31198B0, "save / load"}, {0x3119910, "save / load"}, {0x3119940, "save / load"},
    {0x347DF98, "options: reset to default"},
    // re-creating the hunter, discarding the changes
    {0x320B868, "character edit"}, {0x320B838, "character edit"}, {0x3463298, "character edit"}, {0x3463358, "character edit"},
    {0x3463328, "character edit"}, {0x3463598, "character edit"}, {0x34635C8, "character edit"}, {0x3463388, "character edit"},
    {0x34634A8, "character edit"}, {0x34632C8, "character edit"}, {0x34632F8, "character edit"}, {0x34634D8, "character edit"},
    // the same for the Palico
    {0x320B8C8, "Palico edit"}, {0x320B898, "Palico edit"}, {0x3222F00, "Palico edit"}, {0x3222EA0, "Palico edit"}, {0x3222FC0, "Palico edit"},
    {0x3222F30, "Palico edit"}, {0x3222ED0, "Palico edit"}, {0x3222F60, "Palico edit"},
};
static_assert(std::size(kNever) == 38);

const char* NeverWhat(u64 key) {
    for (const Never& n : kNever) if (n.key == key) return n.what;
    return nullptr;
}

struct Ask {                                     // an entry of AskKeys. The texts lie in gAskWide / gAskPlain
    u64 key;
    const wchar_t *part, *plain;                 // part: null = every text or the whole one; plain: without digits and spaces, null = every text
};
constexpr int kMostAsk = 160, kMostWords = 520;  // more do not fit in 1024 bytes
wchar_t gAskWide[1024], gAskPlain[2048], gBlockWide[1024];
Ask gAsk[kMostAsk];
const wchar_t* gBlock[kMostWords];
int gAskCount, gBlockCount;

// "exe+0x" and 1 to 16 hex digits, spaces around it do not matter
bool KeyFrom(const wchar_t* from, const wchar_t* to, u64& key) {
    while (from < to && IsSpace(*from)) ++from;
    while (to > from && IsSpace(to[-1])) --to;
    if (to - from < 7 || to - from > 22 || _wcsnicmp(from, L"exe+0x", 6) != 0) return false;
    key = 0;
    for (from += 6; from < to; ++from) {
        const wchar_t c = *from | 32;
        const int digit = *from >= '0' && *from <= '9' ? *from - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) return false;
        key = key * 16 + static_cast<u64>(digit);
    }
    return true;
}

// The key of a name "exe+0x...|text" as this mod writes it; 0 for any other form.
u64 KeyOf(const wchar_t* full) {
    wchar_t same[32];
    u64 key;
    const std::size_t n = std::wcscspn(full, L"|");
    if (n >= std::size(same) || !KeyFrom(full, full + n, key)) return 0;
    std::swprintf(same, std::size(same), L"exe+0x%llX", static_cast<unsigned long long>(key));
    return std::wcslen(same) == n && !std::wmemcmp(same, full, n) ? key : 0;
}

// A name copied from DoubleConfirmSkip_learned.json: there \" stands for ", \\ for \ and \uE001 for a letter.
void WithoutEscapes(wchar_t* text) {
    wchar_t* to = text;
    while (*text) {
        const int letter = *text == '\\' && text[1] == 'u' ? Hex4(text + 2) : -1;
        if (letter > 0) *to++ = static_cast<wchar_t>(letter), text += 6;
        else {
            text += *text == '\\' && (text[1] == '"' || text[1] == '\\');
            *to++ = *text++;
        }
    }
    *to = 0;
}

// An entry or a word may stand between quotes, as in the json files. Gives its start; "to" is its end, where a 0 is written.
wchar_t* WithoutQuotes(wchar_t* from, wchar_t* to) {
    while (to > from && IsSpace(to[-1])) --to;
    while (from < to && IsSpace(*from)) ++from;
    if (to - from >= 2 && *from == '"' && to[-1] == '"') ++from, --to;
    *to = 0;
    return from;
}

// The entries are separated by commas. A text may hold commas too: it goes on until the next comma with "exe+0x" behind it.
void ReadAskKeys() {
    FromUtf8(gAskText, static_cast<int>(std::strlen(gAskText)), gAskWide);
    wchar_t* plain = gAskPlain;
    for (wchar_t *from = gAskWide, *next; *from; from = next) {
        const bool text = from[std::wcscspn(from, L"|&,")] != ',';
        wchar_t* to = from;
        for (;; ++to) {
            to += std::wcscspn(to, L",");
            const wchar_t* behind = to;
            while (*behind && (*behind == ',' || *behind == '"' || IsSpace(*behind))) ++behind;
            if (!*to || !text || !_wcsnicmp(behind, L"exe+0x", 6)) break;
        }
        next = *to ? to + 1 : to;
        from = WithoutQuotes(from, to);
        if (!*from) continue;
        wchar_t* const sign = from + (std::wcschr(from, '|') ? std::wcscspn(from, L"|") : std::wcscspn(from, L"&"));
        Ask ask{0, nullptr, nullptr};
        bool good = KeyFrom(from, sign, ask.key) && gAskCount < kMostAsk;
        if (*sign) {
            wchar_t* part = sign + 1;
            if (*sign == '&') {
                while (IsSpace(*part)) ++part;
                ask.part = part;
                good &= *part != 0;
            } else WithoutEscapes(part);
            Plain(part, plain);
            ask.plain = plain;
            good &= ask.part || *plain;
            plain += std::wcslen(plain) + 1;
        }
        if (good) gAsk[gAskCount++] = ask;
        else Log("AskKeys: \"%s\" is not understood; it is left out", Utf8(from).s);
    }
}

void ReadBlockWords() {
    FromUtf8(gBlockText, static_cast<int>(std::strlen(gBlockText)), gBlockWide);
    for (wchar_t *from = gBlockWide, *next; *from; from = next) {
        wchar_t* const to = from + std::wcscspn(from, L",");
        next = *to ? to + 1 : to;
        from = WithoutQuotes(from, to);
        Tidy(from, from);
        if (*from && gBlockCount < kMostWords) gBlock[gBlockCount++] = from;
    }
}

const Ask* AskFor(u64 key, const wchar_t* text) {
    wchar_t plain[kFull];
    Plain(text, plain);
    for (int i = 0; i < gAskCount; ++i) {
        const Ask& a = gAsk[i];
        if (a.key != key) continue;
        if (!a.plain || (a.part ? std::wcsstr(text, a.part) || std::wcsstr(plain, a.plain) : !std::wcscmp(plain, a.plain))) return &a;
    }
    return nullptr;
}

const wchar_t* BlockedBy(const wchar_t* text) {  // the word, or null
    wchar_t t[kFull];
    WithoutMarks(text, t);
    for (int i = 0; i < gBlockCount; ++i) if (FindStringOrdinal(FIND_FROMSTART, t, -1, gBlock[i], -1, TRUE) >= 0) return gBlock[i];
    return nullptr;
}

// ---------- what was answered before ----------
constexpr int kMostKnown = 4096;
struct Learned {
    wchar_t *full, *text, *when, *notice;        // notice: the question for the chat line, while that line was not shown yet; may be null
    i64 ret;                                     // not used, but kept as it is in the file
    u32 u;                                       // the number that the game gave with the answer
    i32 kind;
    u32 line;                                    // the number of the waiting chat line about it
    bool none;                                   // "null" in the file
};
struct Declined { wchar_t *full, *when; u64 hash; };
Learned gLearned[kMostKnown];                    // under gLock, as the next ones
Declined gDeclined[kMostKnown];
int gLearnedCount, gDeclinedCount;
u64 gHinted[kMostKnown];                         // questions whose "how to have it remembered" was told in this start of the game
int gHintedCount;

void* Room(std::size_t bytes) { return HeapAlloc(GetProcessHeap(), 0, bytes); }
void Free(void* p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
wchar_t* Copy(const wchar_t* text) {
    const std::size_t bytes = (std::wcslen(text) + 1) * sizeof(wchar_t);
    void* p = Room(bytes);
    return p ? static_cast<wchar_t*>(std::memcpy(p, text, bytes)) : nullptr;
}

int FindLearned(const wchar_t* full) {
    for (int i = 0; i < gLearnedCount; ++i) if (!std::wcscmp(gLearned[i].full, full)) return i;
    return -1;
}
int FindDeclined(const wchar_t* full) {
    for (int i = 0; i < gDeclinedCount; ++i) if (!std::wcscmp(gDeclined[i].full, full)) return i;
    return -1;
}
void FreeTexts(Learned& l) { for (wchar_t* p : {l.full, l.text, l.when, l.notice}) Free(p); }

// Takes over the texts; an older entry with this name is replaced. false = no room
bool Keep(const Learned& l) {
    const int at = l.full ? FindLearned(l.full) : -1;
    if (!l.full || (at < 0 && gLearnedCount >= kMostKnown)) {
        Learned lost = l;
        FreeTexts(lost);
        return false;
    }
    if (at >= 0) FreeTexts(gLearned[at]);
    gLearned[at >= 0 ? at : gLearnedCount++] = l;
    return true;
}
bool Keep(const Declined& d) {
    const int at = d.full ? FindDeclined(d.full) : -1;
    if (!d.full || (at < 0 && gDeclinedCount >= kMostKnown)) {
        Free(d.full);
        Free(d.when);
        return false;
    }
    if (at >= 0) {
        Free(gDeclined[at].full);
        Free(gDeclined[at].when);
    }
    gDeclined[at >= 0 ? at : gDeclinedCount++] = d;
    return true;
}
void RemoveDeclined(int at) {
    Free(gDeclined[at].full);
    Free(gDeclined[at].when);
    std::memmove(gDeclined + at, gDeclined + at + 1, static_cast<std::size_t>(--gDeclinedCount - at) * sizeof *gDeclined);
}

// ---------- the two files (JSON) ----------
wchar_t gFolder[MAX_PATH];                       // of this DLL, with a backslash at the end; empty = nothing is kept
SRWLOCK gFileLock = SRWLOCK_INIT;                // one writer at a time; taken before gLock
constexpr const wchar_t *kLearnedFile = L"DoubleConfirmSkip_learned.json", *kDeclinedFile = L"DoubleConfirmSkip_declined.json";

struct Json {                                    // reads a text that ends with 0
    const wchar_t* p;
    void Space() { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p; }
    bool Take(wchar_t c) {
        Space();
        return *p == c && ++p;
    }
    bool Word(const wchar_t* word) {
        Space();
        const std::size_t n = std::wcslen(word);
        if (std::wcsncmp(p, word, n) != 0) return false;
        p += n;
        return true;
    }
    wchar_t* String(bool pairs = true) {         // null = no string. The caller frees it. pairs: a \uD83D without its second half is an error
        if (!Take('"')) return nullptr;
        std::size_t n = 0;
        while (p[n] && p[n] != '"') n += p[n] == '\\' && p[n + 1] ? 2 : 1;
        auto* const s = static_cast<wchar_t*>(Room((n + 1) * sizeof(wchar_t)));
        wchar_t* to = s;
        bool good = s != nullptr;
        for (bool half = false; good && *p != '"';) {          // half: the first of two \u that belong together was read
            wchar_t c = *p++;
            bool second = false;
            good = c >= 0x20;
            if (c == '\\') {
                constexpr wchar_t kLetters[] = L"\"\\/bfnrt", kMeaning[] = L"\"\\/\b\f\n\r\t";
                const wchar_t* const found = *p ? std::wcschr(kLetters, *p) : nullptr;
                const int number = *p == 'u' ? Hex4(p + 1) : -1;
                good = found || number >= 0;
                c = found ? kMeaning[found - kLetters] : static_cast<wchar_t>(number);
                p += found ? 1 : good ? 5 : 0;
                second = !found && good && IsLow(c);
                good &= second == half || !pairs;
                half = pairs && !found && good && IsHigh(c);
            } else good &= !half;
            if (good && half && *p != '\\') good = false;
            *to++ = c;
        }
        if (good) {
            ++p;
            *to = 0;
            return s;
        }
        Free(s);
        return nullptr;
    }
    bool Text(wchar_t*& to) {                    // a string or null
        Free(to);
        to = nullptr;
        return Word(L"null") || (to = String()) != nullptr;
    }
    bool Number(i64& v, i64 low, i64 high) {     // a whole one
        Space();
        const bool minus = *p == '-';
        const wchar_t* from = p + minus;
        const std::size_t n = std::wcsspn(from, L"0123456789");
        if (!n || n > 19 || (n > 1 && *from == '0') || std::wcschr(L".eE", from[n] ? from[n] : ' ')) return false;
        u64 sum = 0;
        for (std::size_t i = 0; i < n; ++i) sum = sum * 10 + static_cast<u64>(from[i] - '0');
        if (sum > (1ull << 63) - !minus) return false;
        v = static_cast<i64>(minus ? 0 - sum : sum);
        p = from + n;
        return v >= low && v <= high && !(minus && !low);
    }
    bool Skip(int depth) {                       // any value
        Space();
        if (*p == '"') {
            wchar_t* const s = String(false);
            Free(s);
            return s != nullptr;
        }
        if (*p == '{' || *p == '[') {
            const bool object = *p++ == '{';
            const wchar_t end = object ? '}' : ']';
            if (depth > 62) return false;
            if (Take(end)) return true;
            do {
                if (object) {
                    wchar_t* const name = String(false);
                    Free(name);
                    if (!name || !Take(':')) return false;
                }
                if (!Skip(depth + 1)) return false;
            } while (Take(','));
            return Take(end);
        }
        if (Word(L"true") || Word(L"false") || Word(L"null")) return true;
        p += *p == '-';
        const std::size_t whole = std::wcsspn(p, L"0123456789");
        if (!whole || (whole > 1 && *p == '0')) return false;
        p += whole;
        if (*p == '.') {
            const std::size_t part = std::wcsspn(++p, L"0123456789");
            if (!part) return false;
            p += part;
        }
        if ((*p | 32) != 'e') return true;
        ++p;
        p += *p == '-' || *p == '+';
        const std::size_t power = std::wcsspn(p, L"0123456789");
        p += power;
        return power != 0;
    }
    template <class F> bool Object(F value) {    // calls value(name) for every entry, which reads it and takes the name over
        if (!Take('{')) return false;
        if (Take('}')) return true;
        do {
            wchar_t* const name = String();
            if (!name) return false;
            if (!Take(':')) {
                Free(name);
                return false;
            }
            if (!value(name)) return false;
        } while (Take(','));
        return Take('}');
    }
};

bool ReadLearned(Json& j, wchar_t* full) {
    Learned l{};
    l.full = full;
    l.none = j.Word(L"null");
    const bool good = l.none || j.Object([&](wchar_t* name) {
        i64 v = 0;
        bool ok;
        if (!std::wcscmp(name, L"U")) ok = j.Number(v, 0, 0xFFFFFFFF), l.u = static_cast<u32>(v);
        else if (!std::wcscmp(name, L"Kind")) ok = j.Number(v, INT32_MIN, INT32_MAX), l.kind = static_cast<i32>(v);
        else if (!std::wcscmp(name, L"Ret")) ok = j.Number(v, INT64_MIN, INT64_MAX), l.ret = v;
        else if (!std::wcscmp(name, L"Text")) ok = j.Text(l.text);
        else if (!std::wcscmp(name, L"When")) ok = j.Text(l.when);
        else if (!std::wcscmp(name, L"Notice")) ok = j.Text(l.notice);
        else ok = j.Skip(2);
        Free(name);
        return ok;
    });
    if (good) Keep(l);
    else FreeTexts(l);
    return good;
}

bool ReadDeclined(Json& j, wchar_t* full) {
    Declined d{full, nullptr, HashOf(full)};
    const bool good = j.Text(d.when);
    if (good) return Keep(d), true;
    Free(full);
    return false;
}

HANDLE Open(const wchar_t* file, bool write, const wchar_t* ending = L"") {
    wchar_t path[MAX_PATH];
    if (!gFolder[0] || _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%ls%ls%ls", gFolder, file, ending) < 0) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(path, write ? GENERIC_WRITE : GENERIC_READ, write ? 0 : FILE_SHARE_READ, nullptr, write ? CREATE_ALWAYS : OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}

// The whole file as UTF-16 with a 0 behind it, or null. "there" = there is such a file.
wchar_t* Load(const wchar_t* file, bool& there) {
    const HANDLE h = Open(file, false);
    there = h != INVALID_HANDLE_VALUE || (GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER size{};
    char* bytes = nullptr;
    wchar_t* text = nullptr;
    DWORD n = 0;
    if (GetFileSizeEx(h, &size) && size.QuadPart < (32 << 20)) bytes = static_cast<char*>(Room(static_cast<std::size_t>(size.QuadPart) + 4));
    if (bytes && ReadFile(h, bytes, static_cast<DWORD>(size.QuadPart), &n, nullptr)) text = static_cast<wchar_t*>(Room((n + 1ull) * sizeof(wchar_t)));
    CloseHandle(h);
    if (text) {
        int m = 0;
        if (n >= 2 && !std::memcmp(bytes, "\xFF\xFE", 2)) {
            m = static_cast<int>((n - 2) / 2);
            std::memcpy(text, bytes + 2, static_cast<std::size_t>(m) * 2);
        } else {
            const DWORD mark = n >= 3 && !std::memcmp(bytes, "\xEF\xBB\xBF", 3) ? 3 : 0;
            if (n > mark) m = MultiByteToWideChar(CP_UTF8, 0, bytes + mark, static_cast<int>(n - mark), text, static_cast<int>(n));
        }
        text[m] = 0;
        if (std::wcslen(text) != static_cast<std::size_t>(m)) text[0] = 0;                 // zeros inside: broken
    }
    Free(bytes);
    return text;
}

template <class F> void LoadFile(const wchar_t* file, F entry, int& count) {
    bool there;
    wchar_t* const text = Load(file, there);
    Json j{text ? text : L""};
    bool good = j.Word(L"null") || j.Object([&](wchar_t* name) { return entry(j, name); });
    j.Space();
    good &= !*j.p;
    if (there && !good) {
        count = 0;                               // the texts of a broken file are few and stay in memory
        Log("%s cannot be read; the mod starts without it", Utf8(file).s);
    }
    Free(text);
}

struct Out {                                     // a UTF-8 text that grows
    char* s = nullptr;
    std::size_t n = 0, size = 0;
    bool good = true;
    void Add(const char* what, std::size_t length) {
        if (good && n + length > size) {
            const std::size_t more = (n + length) * 2 + 4096;
            void* const p = s ? HeapReAlloc(GetProcessHeap(), 0, s, more) : Room(more);
            good = p != nullptr;
            if (good) s = static_cast<char*>(p), size = more;
        }
        if (!good) return;
        std::memcpy(s + n, what, length);
        n += length;
    }
    void Add(const char* what) { Add(what, std::strlen(what)); }
    void Escape(wchar_t c) {
        char code[8];
        Add(code, static_cast<std::size_t>(std::snprintf(code, sizeof code, "\\u%04X", static_cast<unsigned>(c))));
    }
    void Text(const wchar_t* text) {             // with quotation marks, or null
        if (!text) return Add("null");
        Add("\"");
        while (*text) {
            const wchar_t c = *text;
            constexpr wchar_t kPlainly[] = L"\"\\\b\f\n\r\t", kLetters[] = L"\"\\bfnrt";
            if (const wchar_t* found = std::wcschr(kPlainly, c)) {
                const char pair[2] = {'\\', static_cast<char>(kLetters[found - kPlainly])};
                Add(pair, 2);
                ++text;
            } else if (IsHigh(c) && IsLow(text[1])) {
                Escape(c);
                Escape(text[1]);
                text += 2;
            } else if (c < 0x20 || (c >= 0x7F && c < 0xA0) || (c != ' ' && IsSpace(c)) || (c >= 0xE000 && c < 0xF900)) {
                Escape(c);
                ++text;
            } else {
                char letter[4];
                const int bytes = NextLetter(text, letter);
                Add(letter, static_cast<std::size_t>(bytes));
            }
        }
        Add("\"");
    }
};

void WriteOut(Out& out, const wchar_t* file) {   // under gFileLock. A crash in between leaves the old file
    if (!gFolder[0]) return Free(out.s);
    DWORD done = 0, error = 0;
    const HANDLE h = Open(file, true, L".tmp");
    bool good = h != INVALID_HANDLE_VALUE && out.good && WriteFile(h, out.s, static_cast<DWORD>(out.n), &done, nullptr) && done == out.n;
    if (!good) error = GetLastError();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    wchar_t from[MAX_PATH], to[MAX_PATH];
    if (good) {
        _snwprintf_s(from, MAX_PATH, _TRUNCATE, L"%ls%ls.tmp", gFolder, file);
        _snwprintf_s(to, MAX_PATH, _TRUNCATE, L"%ls%ls", gFolder, file);
        good = MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING);
        if (!good) error = GetLastError();
    }
    if (!good) Note("%s could not be written (error %lu); the answers count in this start of the game", Utf8(file).s, error);
    Free(out.s);
}

void SaveLearned() {                             // at once: the game may close right after the answer
    AcquireSRWLockExclusive(&gFileLock);
    Out out;
    {
        const Locked lock;
        out.Add(gLearnedCount ? "{" : "{}");
        for (int i = 0; i < gLearnedCount; ++i) {
            const Learned& l = gLearned[i];
            char numbers[120];
            out.Add(i ? ",\r\n  " : "\r\n  ");
            out.Text(l.full);
            if (l.none) { out.Add(": null"); continue; }
            std::snprintf(numbers, sizeof numbers, ": {\r\n    \"U\": %u,\r\n    \"Ret\": %lld,\r\n    \"Kind\": %d,\r\n    \"Text\": ", l.u,
                          static_cast<long long>(l.ret), l.kind);
            out.Add(numbers);
            out.Text(l.text);
            out.Add(",\r\n    \"When\": ");
            out.Text(l.when);
            if (l.notice) {
                out.Add(",\r\n    \"Notice\": ");
                out.Text(l.notice);
            }
            out.Add("\r\n  }");
        }
        if (gLearnedCount) out.Add("\r\n}");
    }
    WriteOut(out, kLearnedFile);
    ReleaseSRWLockExclusive(&gFileLock);
}

void SaveDeclined() {
    AcquireSRWLockExclusive(&gFileLock);
    Out out;
    {
        const Locked lock;
        out.Add(gDeclinedCount ? "{" : "{}");
        for (int i = 0; i < gDeclinedCount; ++i) {
            out.Add(i ? ",\r\n  " : "\r\n  ");
            out.Text(gDeclined[i].full);
            out.Add(": ");
            out.Text(gDeclined[i].when);
        }
        if (gDeclinedCount) out.Add("\r\n}");
    }
    WriteOut(out, kDeclinedFile);
    ReleaseSRWLockExclusive(&gFileLock);
}

void LoadFiles() {
    LoadFile(kLearnedFile, ReadLearned, gLearnedCount);
    LoadFile(kDeclinedFile, ReadDeclined, gDeclinedCount);
    int left = 0;                                // names without a text are from very old versions
    for (int i = 0; i < gLearnedCount; ++i) {
        if (std::wcschr(gLearned[i].full, '|')) gLearned[left++] = gLearned[i];
        else FreeTexts(gLearned[i]);
    }
    const bool old = left != gLearnedCount;
    gLearnedCount = left;
    if (old) SaveLearned();
}

// ---------- the questions that are open now ----------
struct Question {
    u64 id;                                      // 0 = free
    bool taken;                                  // somebody is busy with it alone: it is being made, answered or thrown away
    bool waiting;                                // not shown; gets its Yes from AnswerWaiting()
    bool wasDeclined;
    // The hold key counts when it was pressed after the question appeared, or when it is still held from the question before it (carried). A
    // Shift held for running must not have a declined question remembered.
    bool heldAtOpen, letGo, carried;
    i64 pressedMs;                               // when it was last seen down after such a press, 0 = never
    i64 frame;
    u32 u;
    i32 kind;
    u64 key;
    Answer answer;
    wchar_t text[kText], full[kFull];
};
constexpr int kMostQuestions = 128;
Question gOpen[kMostQuestions];                  // under gLock; one that is taken belongs to whom took it
std::atomic<int> gOpenCount{0};
u64 gQuestionId;

struct Hold { bool on; i64 ms; double walked; };
Hold gHold;                                      // under gLock: the hold of the key that counted for the last Yes, while it lasts
constexpr i64 kFreshMs = 300, kCarryMs = 10000;

Question* NewQuestion() {                        // taken; null = no room
    const Locked lock;
    for (Question& q : gOpen) {
        if (q.id) continue;
        q.id = ++gQuestionId;
        q.taken = true;
        q.waiting = q.wasDeclined = q.heldAtOpen = q.letGo = q.carried = false;
        q.pressedMs = 0;
        q.answer.object = 0;
        gOpenCount.fetch_add(1, std::memory_order_relaxed);
        return &q;
    }
    return nullptr;
}
Question* TakeQuestion(u64 id) {                 // only one can take it, so it is answered only once
    const Locked lock;
    for (Question& q : gOpen) if (id && q.id == id && !q.taken) return q.taken = true, &q;
    return nullptr;
}
void DropQuestion(Question* q) {
    q->answer.Delete();
    const Locked lock;
    q->id = 0;
    gOpenCount.fetch_sub(1, std::memory_order_relaxed);
}

// Is the hold that counted for the question before this one still the same? Only soon after the answer and before the hunter walked, because
// the key is often the one for running.
bool HoldGoesOn(bool down, i64 now) {
    const i64 since = now - gHold.ms;
    return down && gHold.on && since >= 0 && since <= kCarryMs && gWalked.load(std::memory_order_relaxed) - gHold.walked < kWalkUnits;
}

void WatchHoldKey() {                            // every frame
    if (!gHoldKey) return;
    {
        const Locked lock;
        bool any = gHold.on;
        if (!any && !gOpenCount.load(std::memory_order_relaxed)) return;
        for (const Question& q : gOpen) any |= q.id && !q.taken && !q.waiting;
        if (!any) return;
    }
    const bool down = HoldKeyDown() && GameWindowInFront();
    const i64 now = Milliseconds();
    const Locked lock;
    if (!down) gHold.on = false;
    for (Question& q : gOpen) {
        if (!q.id || q.taken || q.waiting) continue;
        if (!down) {
            q.letGo = true;
            q.carried = false;
        } else if (!q.heldAtOpen || q.letGo) q.pressedMs = std::max<i64>(1, now);
    }
}

// ---------- the player's answer ----------
bool AnswersNow() { return gEnabled && gYesNo && gAuto; }

void Hint(const Question& q) {                   // under gLock: once per question, how to have it remembered
    const u64 hash = HashOf(q.full);
    if (!gChatOnLearn || gHintedCount >= kMostKnown || std::find(gHinted, gHinted + gHintedCount, hash) != gHinted + gHintedCount) return;
    if (SayLater(ChatText(gHoldKey ? kSayDeclined : kSayDeclinedNoKey, Short(q.text, q.full).s), false, hash)) gHinted[gHintedCount++] = hash;
}

void FirstLine(const wchar_t* text, wchar_t (&to)[kText]) {          // up to the line break or the first mark
    wchar_t* p = to;
    for (; *text && *text != '\n' && *text != '<'; ++text) if (*text != '\r') *p++ = *text;
    *p = 0;
}

void Remember(const Question& q, bool hasNumber, u32 u, int answer) {
    enum { Nothing, ShownAlways, StaysDeclined, Known, KnownAfterNo } what = Nothing;
    const bool down = HoldKeyDown();
    const i64 now = Milliseconds();
    const double walked = gWalked.load(std::memory_order_relaxed);
    wchar_t when[24], line[kText], notice[kFull];
    Now(when);
    FirstLine(q.text, line);
    NoticeOf(q.text, q.full, notice);
    bool changedDeclined = false, said = false, kept = true;
    {
        const Locked lock;
        const bool pressed = q.pressedMs > 0 && now - q.pressedMs >= 0 && now - q.pressedMs <= kFreshMs;
        const bool counts = (down && (!q.heldAtOpen || q.letGo || q.carried)) || pressed;
        gHold = {answer == 0 && counts && down, now, walked};
        const int declined = FindDeclined(q.full);
        if (answer != 0) {
            if (declined < 0) {
                what = ShownAlways;
                changedDeclined = kept = Keep(Declined{Copy(q.full), Copy(when), HashOf(q.full)});
                if (kept) Hint(q);
            }
        } else if (hasNumber && declined >= 0 && !(q.wasDeclined && counts)) {
            what = StaysDeclined;
            Hint(q);
        } else if (hasNumber) {
            what = declined >= 0 ? KnownAfterNo : Known;
            if (declined >= 0) RemoveDeclined(declined);
            changedDeclined = declined >= 0;
            const bool tell = gChatOnLearn;
            kept = Keep(Learned{Copy(q.full), Copy(line), Copy(when), tell ? Copy(notice) : nullptr, 0, u, q.kind, 0, false});
            if (kept && tell) {
                const u32 number = SayLater(ChatText(kSayLearned, Short(notice, q.full).s), true, 0);
                gLearned[FindLearned(q.full)].line = number;
                said = number != 0;
            }
        }
    }
    if (changedDeclined) SaveDeclined();
    if (what == Known || what == KnownAfterNo) SaveLearned();
    constexpr const char* kWhat[] = {"nothing new", "DECLINED: always shown from now on", "Yes, but declined before: still always shown",
                                     "LEARNED: answered from now on", "LEARNED with the hold key: answered from now on"};
    Note("ANSWERED by you: key exe+0x%llX, u %u, answer %d (%s) -> %s%s%s; thread %lu", static_cast<unsigned long long>(q.key), u, answer,
         answer == 0 ? "Yes" : answer == 1 ? "No" : answer == 2 ? "Cancel" : "?", kWhat[what], kept ? "" : " (NOT kept: no room)",
         said ? " (chat line waits until you walk)" : "", GetCurrentThreadId());
}

void OnAnswer(const StandIn* self, const u32* number, const i32* answer) {           // the game calls it, in any thread
    Question* const q = TakeQuestion(self->id);
    if (!q) return Note("an answer for a question that is not open was ignored (id %llu)", static_cast<unsigned long long>(self->id));
    if (gWorks.load(std::memory_order_acquire)) Remember(*q, number != nullptr, number ? *number : 0, answer ? *answer : -1);
    if (!q->answer.Call(number, answer)) Note("the answer could not be passed on: its class is not known");
    DropQuestion(q);
}

// ---------- a new question ----------
enum class Verdict { Show, Watch, Yes };         // as the game does it; shown, but the answer is noticed; answered later

// under gLock
Verdict Judge(u64 key, const wchar_t* text, const wchar_t* full, bool& declined, u32& u, const wchar_t*& word, const char*& why) {
    declined = false;
    if (!gAuto) return why = "log only", Verdict::Show;
    if (const char* never = NeverWhat(key)) return why = never, word = L"never answered", Verdict::Show;
    if (gListTooLong) return why = "AskKeys or BlockWords is too long", Verdict::Show;
    if (AskFor(key, text)) return why = "in AskKeys", Verdict::Show;
    if ((word = BlockedBy(text))) return why = "a word of BlockWords", Verdict::Show;
    if (FindDeclined(full) >= 0) return why = "you once said No", declined = true, Verdict::Show;
    if (const int at = FindLearned(full); at >= 0 && !gLearned[at].none) return why = "remembered", u = gLearned[at].u, Verdict::Yes;
    if (gInfer && gLearnedCount >= 3) {
        const Learned* first = nullptr;
        bool same = true;
        for (int i = 0; i < gLearnedCount; ++i) {
            if (gLearned[i].none) continue;
            if (!first) first = &gLearned[i];
            same &= gLearned[i].u == first->u;
        }
        if (first && same) return why = "InferUnlearned", u = first->u, Verdict::Yes;
    }
    return why = "new", Verdict::Watch;
}

Question* Look(u64 request, Verdict& verdict) {
    static std::atomic<int> count{0};
    wchar_t text[kText], full[kFull];
    i32 kind = 0;
    ReadGameText(At(request + 0x08), text);
    Read(request + 0x3C, kind);
    const u64 answer = At(request + 0x80), table = answer ? At(answer) : 0, key = InExe(table) ? table - Exe() : 0;
    const int number = count.fetch_add(1, std::memory_order_relaxed) + 1;
    std::swprintf(full, std::size(full), L"exe+0x%llX|", static_cast<unsigned long long>(key));
    Plain(text, full + std::wcslen(full));

    bool declined = false;
    u32 u = 0;
    const wchar_t* word = nullptr;
    const char* why = "not a question of the game";
    verdict = Verdict::Show;
    if (key) {
        const Locked lock;
        verdict = Judge(key, text, full, declined, u, word, why);
    }
    if (declined && gHoldKey) verdict = Verdict::Watch;
    Question* q = nullptr;
    if (verdict != Verdict::Show) {
        q = NewQuestion();
        if (q && !q->answer.CopyOf(answer)) {
            DropQuestion(q);
            q = nullptr;
        }
        if (!q) verdict = Verdict::Show, why = "its answer could not be copied";
    }
    if (q) {
        q->key = key;
        q->kind = kind;
        q->u = u;
        q->wasDeclined = declined;
        q->frame = gFrame.load(std::memory_order_relaxed);
        std::wcscpy(q->text, text);
        std::wcscpy(q->full, full);
    }
    Note("QUESTION #%d key exe+0x%llX, kind %d, stage %d, thread %lu: \"%s\" -> %s (%s%s%s)", number, static_cast<unsigned long long>(key), kind,
         Stage(), GetCurrentThreadId(), Utf8(text).s, verdict == Verdict::Yes ? "NOT SHOWN, Yes follows" : "shown", why, word ? ": " : "",
         word ? Utf8(word).s : "");
    return q;
}

using DialogFn = u64 (*)(u64 gui, u64 request, u64 c, u64 d);
DialogFn gDialog;
thread_local bool tInDialog, tInPush, tInMenu;   // the functions of an answer could lead back here

u64 OnDialog(u64 gui, u64 request, u64 c, u64 d) {
    if (tInDialog || !Working(gQuestions) || !gEnabled || !gYesNo) return gDialog(gui, request, c, d);
    tInDialog = true;
    Verdict verdict;
    Question* q = Look(request, verdict);
    tInDialog = false;
    if (verdict == Verdict::Yes) {
        const bool tell = gChatOnAuto && q->key != kRewardSell;      // for that one when it is really answered
        {
            const Locked lock;
            if (gWorks.load(std::memory_order_relaxed)) {
                if (tell) SayLater(ChatText(kSayAuto, Short(q->text, q->full).s), false, 0);
                q->waiting = true;
                q->taken = false;
                return 0;                        // the function gives nothing back
            }
        }
        DropQuestion(q);                         // Stop() came in between: nobody would answer it any more, so it is shown
        q = nullptr;
    }
    Exchange exchange;
    const u64 id = q ? q->id : 0;
    if (q) {
        if (exchange.Put(request + 0x48, StandInFor(Exe() + q->key, reinterpret_cast<void*>(&OnAnswer)), id)) {
            const bool held = HoldKeyDown(), front = held && GameWindowInFront();
            const i64 now = Milliseconds();
            const Locked lock;
            q->heldAtOpen = held;
            q->carried = held && HoldGoesOn(front, now);
            q->taken = false;                    // from here on it can be answered
        } else DropQuestion(q);
    }
    const u64 result = gDialog(gui, request, c, d);
    if (exchange.place) exchange.Back();
    return result;
}

// ---------- the automatic Yes, in the game's main thread ----------
// The item pages of the reward screen: the answer of their sell question holds the list, its size and the screen. When the page was left or
// emptied in the meantime, a Yes would move the screen on a second time. The game does not wait for this answer, so it is dropped then.
const char* SellPageGone(u64 answer) {
    const u64 list = At(answer + 0x08), screen = At(answer + 0x18);
    u32 count;
    i32 page;
    if (!Read(answer + 0x10, count) || count == 0 || count > 1000) return "the size of the list looks wrong";
    if (!Read(screen + 0x28F0, page)) return "the reward screen cannot be read";
    const u64 place = page == 2 ? 0x2A70 : page == 5 ? 0xC6B8 : page == 9 ? 0xCCF8 : 0;
    if (!place || list != screen + place) return "the reward screen is no longer on that page";
    bool any = false;
    for (u32 i = 0; i < count; ++i) {
        u32 item[10];
        if (!Read(list + i * sizeof item, item)) return "the list cannot be read";
        any |= item[4] != 0;
    }
    return any ? nullptr : "nothing is left in the list";
}

void AnswerWaiting(bool all) {
    if (!gOpenCount.load(std::memory_order_relaxed)) return;
    u64 due[kMostQuestions];
    int n = 0;
    {
        const Locked lock;
        const i64 before = gFrame.load(std::memory_order_relaxed) - sDelay.I();
        for (const Question& q : gOpen) if (q.id && !q.taken && q.waiting && (all || q.frame <= before)) due[n++] = q.id;
    }
    std::sort(due, due + n);
    for (int i = 0; i < n; ++i) {
        Question* const q = TakeQuestion(due[i]);
        if (!q) continue;
        const u64 key = q->key;
        const char* const gone = key == kRewardSell ? SellPageGone(q->answer.object) : nullptr;
        if (gone) {
            Note("the Yes for exe+0x%llX was dropped: %s", static_cast<unsigned long long>(key), gone);
        } else {
            if (key == kRewardSell && gChatOnAuto) {
                const Locked lock;
                SayLater(ChatText(kSayAuto, Short(q->text, q->full).s), false, 0);
            }
            const u32 number[2] = {q->u, 0};
            const i32 yes[2] = {0, 0};
            const bool called = q->answer.Call(number, yes);
            Note("AUTO YES exe+0x%llX, u %u, %lld frames after the question%s", static_cast<unsigned long long>(key), number[0],
                 static_cast<long long>(gFrame.load(std::memory_order_relaxed) - q->frame), called ? "" : ": FAILED, its class is not known");
        }
        DropQuestion(q);
    }
}

// ---------- the chat: one line per frame ----------
void WriteChat() {
    char line[sizeof(ChatText)];
    u32 number = 0;
    bool learned = false;
    {
        const Locked lock;
        if (gChatCount) {
            std::memcpy(line, gChat[0], sizeof line);
            std::memmove(gChat[0], gChat[1], static_cast<std::size_t>(--gChatCount) * sizeof gChat[0]);
        } else {
            if (!gWaitingCount || gWalked.load(std::memory_order_relaxed) - gWaiting[0].walked < kWalkUnits) return;
            const Waiting w = gWaiting[0];
            std::copy(gWaiting + 1, gWaiting + gWaitingCount--, gWaiting);
            // while questions are not answered (switched off) the line would not be true: it stays in the file for a later start of the game
            if (w.learned && !AnswersNow()) return;
            if (w.declined && std::none_of(gDeclined, gDeclined + gDeclinedCount, [&](const Declined& d) { return d.hash == w.declined; })) return;
            std::memcpy(line, w.text.s, sizeof line);
            number = w.number;
            learned = w.learned;
        }
    }
    const bool shown = ChatMessage(line);
    Note("chat%s: %s", shown ? "" : " (NOT shown)", line);
    if (!shown || !learned) return;
    bool changed = false;
    {
        const Locked lock;
        for (int i = 0; i < gLearnedCount; ++i) {
            Learned& l = gLearned[i];
            if (l.line != number || !l.notice) continue;
            Free(l.notice);
            l.notice = nullptr;
            changed = true;
        }
    }
    if (changed) SaveLearned();
}

// Lines of an earlier start of the game that were never shown wait again, as long as they are still true.
void LinesOfBefore() {
    if (!gChatOnLearn || !AnswersNow() || gListTooLong) return;
    bool changed = false;
    int waiting = 0;
    {
        const Locked lock;
        for (int i = 0; i < gLearnedCount; ++i) {
            Learned& l = gLearned[i];
            if (l.none || !l.notice) continue;
            const u64 key = KeyOf(l.full);
            const wchar_t* const text = std::wcschr(l.full, '|') + 1;
            wchar_t* const own = std::wcslen(l.notice) < kText && std::wcslen(l.full) < kFull ? l.notice : nullptr;        // else written by hand
            if (!own || NeverWhat(key) || AskFor(key, text) || BlockedBy(own) || FindDeclined(l.full) >= 0) {
                Free(l.notice);
                l.notice = nullptr;
                changed = true;
                continue;
            }
            l.line = SayLater(ChatText(kSayLearned, Short(own, l.full).s), true, 0);
            waiting += l.line != 0;
        }
    }
    if (changed) SaveLearned();
    if (waiting) Note("%d chat lines from before wait until you walk", waiting);
}

// ---------- 2. quest ticket ----------
// uGUITicketWindow. It shows one request and holds up to 4 more in a ring.
constexpr u64 kAlive = 0x0C, kPhase = 0x1D04, kInput = 0x229C, kFocus = 0x22C2, kButtons = 0x2908, kButtonLock = 0x173;
constexpr u64 kShownAnswer = 0x2968, kRing = 0x2970, kRingHead = 0x2AB0, kRingCount = 0x2AB8, kRequestSize = 0x50;
constexpr u64 kVoucherSwitch = 0x2AC0, kStamp = 0x2AC5, kTimer = 0x2AC8;
constexpr u64 kRequestType = 0x0C, kRequestAnswer = 0x10;                    // of a request; the pointer to the answer is at +0x48
constexpr u64 kSelectedQuest = 0x292C;                                       // uGUIQuestSelect, only for the log
constexpr int kGiveUp = 600, kAnswerWait = 900, kSweep = 30, kMostMisses = 2;    // frames; and checks that found the ticket nowhere

struct Ticket {
    u64 id;                                      // 0 = free
    bool taken, automatic, stopped, pressed;     // taken: as for a question. automatic: the mod presses, unless it stopped
    u64 table, standIn, window;
    i64 pushed, shown, pressedAt;                // frames, -1 = not yet
    int steady, misses;
    i32 quest;
    Answer answer;
    char wait[64];
};
Ticket gTickets[16];                             // under gLock; the main thread alone steps them
u64 gTicketId;
std::atomic<int> gTicketCount{0};

using PressFn = void (*)(u64 window, i32 button);
using PushFn = void (*)(u64 window, u64 request, u64 vouchers, u64 own);
PressFn gPress;
PushFn gPush;

Ticket* NewTicket() {
    const Locked lock;
    for (Ticket& t : gTickets) {
        if (t.id) continue;
        t = {};
        t.id = ++gTicketId;
        t.taken = true;
        t.shown = -1;
        gTicketCount.fetch_add(1, std::memory_order_relaxed);
        return &t;
    }
    return nullptr;
}
Ticket* TakeTicket(u64 id) {
    const Locked lock;
    for (Ticket& t : gTickets) if (id && t.id == id && !t.taken) return t.taken = true, &t;
    return nullptr;
}
void DropTicket(Ticket* t) {
    t->answer.Delete();
    const Locked lock;
    t->id = 0;
    gTicketCount.fetch_sub(1, std::memory_order_relaxed);
}
void ThrowAway(u64 id) { if (Ticket* t = TakeTicket(id)) DropTicket(t); }            // without calling it, as the game does with its own

void OnTicketAnswer(const StandIn* self, const u8* voucher, const i32* answer) {     // the game calls it, in any thread
    Ticket* const t = TakeTicket(self->id);
    if (!t) return Note("an answer for a ticket that is not open was ignored (id %llu)", static_cast<unsigned long long>(self->id));
    const bool wanted = voucher && *voucher, pressed = t->pressed, joined = t->table == Exe() + kJoinTable;
    const i32 use[2] = {answer ? *answer : 2, 0};
    const u8 never[8] = {};                      // the Lucky Voucher: never
    const bool called = t->answer.Call(never, use);
    Note("TICKET #%llu quest %d: answer %d (%s) by %s, passed on without voucher%s; thread %lu", static_cast<unsigned long long>(t->id), t->quest,
         use[0], use[0] == 0 ? "accept" : use[0] == 1 ? "decline" : use[0] == 2 ? "cancel" : "?", pressed ? "the mod" : "you",
         called ? "" : ": FAILED, its class is not known", GetCurrentThreadId());
    DropTicket(t);
    if (!called) return;
    // a voucher could only be chosen when a later ticket brought the switch back
    if (wanted && use[0] == 0) Say(gHoldKey ? kSayNoVoucher : kSayNoVoucherNoKey);
    // "chose", not "accepted": the game can still refuse
    if (use[0] == 0 && pressed && gAcceptChat) Say(joined ? kSayJoined : kSayAccepted);
}

const char* UsualTicket(u64 window, u64 request, u64 table, u64 own) {       // why the ticket is left to the player; null = the mod presses
    const bool isOwn = table == Exe() + kOwnTable, isJoined = table == Exe() + kJoinTable;
    i32 type = 0;
    Read(request + kRequestType, type);
    if (!gEnabled || !gAccept) return "switched off";
    if (!isOwn && !isJoined) return "not one of the two known kinds";
    if (isOwn && !gOwn) return "AcceptOwn is off";
    if (isJoined && !gJoin) return "AcceptJoin is off";
    if (type != 9) return "another kind of request";
    if (isOwn != (own == 1)) return "the kind of quest does not match";
    if (HoldKeyDown()) return "the key is held";
    {
        const Locked lock;
        for (const Ticket& t : gTickets) if (t.id && t.automatic && !t.stopped) return "another ticket is still in progress";
    }
    if (At(window) != Exe() + kWindowTable) return "not the ticket window";
    // the setting "no voucher" belongs to the window, so it would change a ticket that it still holds
    if (At(window + kShownAnswer) || At(window + kRingCount)) return "the window still holds another ticket";
    return nullptr;
}

bool IsStandIn(const Ticket& t, u64 answer) { return answer && At(answer) == t.standIn && At(answer + 8) == t.id; }

void OnPush(u64 window, u64 request, u64 vouchers, u64 own) {
    if (tInPush || !Working(gTicket)) return gPush(window, request, vouchers, own);
    tInPush = true;
    const u64 answer = At(request + kRequestAnswer + kObject), table = answer ? At(answer) : 0;
    const char* why = UsualTicket(window, request, table, own & 0xFF);
    Ticket* t = nullptr;
    Exchange exchange;
    if (!why) {
        t = NewTicket();
        if (t && t->answer.CopyOf(answer)) {
            t->table = table;
            t->standIn = StandInFor(table, reinterpret_cast<void*>(&OnTicketAnswer));
            t->window = window;
            t->pushed = gFrame.load(std::memory_order_relaxed);
            t->automatic = true;
            Read(At(answer + 8) + kSelectedQuest, t->quest);
        }
        if (!t || !t->answer.object || !exchange.Put(request + kRequestAnswer, t->standIn, t->id)) {
            if (t) DropTicket(t);
            t = nullptr;
            why = "its answer could not be copied";
        }
    }
    tInPush = false;
    if (!t) {
        Note("TICKET left to you: %s; thread %lu", why, GetCurrentThreadId());
        return gPush(window, request, vouchers, own);
    }
    Note("TICKET #%llu: %s, accept will be pressed; thread %lu", static_cast<unsigned long long>(t->id),
         table == Exe() + kJoinTable ? "joined quest" : "own quest", GetCurrentThreadId());
    const Ticket seen = *t;
    {
        const Locked lock;
        t->taken = false;                        // from here on it can be answered
    }
    gPush(window, request, 0, own);              // 0: the window offers no voucher, and a press plays no stamp
    exchange.Back();
    const u64 count = At(window + kRingCount), head = At(window + kRingHead);
    if (count >= 1 && count <= 4 && head <= 3 &&
        IsStandIn(seen, At(window + kRing + ((head + count - 1) & 3) * kRequestSize + kRequestAnswer + kObject))) return;
    const Locked lock;
    if (t->id == seen.id) t->automatic = false;
    Note("TICKET #%llu: the window did not take it as expected; left to you", static_cast<unsigned long long>(seen.id));
}

// 1 = the window shows or holds the ticket, 0 = it does not, -1 = cannot tell. It clears the shown answer only after calling it, or when it is
// closed without an answer.
int Holds(const Ticket& t) {
    if (At(t.window) != Exe() + kWindowTable) return 0;
    if (IsStandIn(t, At(t.window + kShownAnswer))) return 1;
    u64 count, head;
    if (!Read(t.window + kRingCount, count) || !Read(t.window + kRingHead, head) || count > 4 || head > 3) return -1;
    for (u64 i = 0; i < count; ++i) if (IsStandIn(t, At(t.window + kRing + ((head + i) & 3) * kRequestSize + kRequestAnswer + kObject))) return 1;
    return 0;
}
bool Gone(Ticket& t) {
    if (Holds(t) != 0) return t.misses = 0, false;
    return ++t.misses >= kMostMisses;
}

void StopTicket(Ticket& t, const char* why) {
    const Locked lock;
    t.stopped = true;
    Note("TICKET #%llu left to you: %s", static_cast<unsigned long long>(t.id), why);
}

// "not yet"; after 600 frames it is left to the player
void WaitTicket(Ticket& t, i64 frame, const char* why) {
    if (std::strncmp(t.wait, why, sizeof t.wait - 1) != 0) {
        std::snprintf(t.wait, sizeof t.wait, "%s", why);
        Note("TICKET #%llu waits: %s", static_cast<unsigned long long>(t.id), why);
    }
    if (frame - t.pushed > kGiveUp) StopTicket(t, "not ready within 600 frames");
}

void StepTicket(Ticket& t) {
    const i64 frame = gFrame.load(std::memory_order_relaxed);
    const u64 w = t.window;
    if (t.pressed) {
        if (Gone(t)) {
            Note("TICKET #%llu: pressed, but the window closed it without an answer", static_cast<unsigned long long>(t.id));
            ThrowAway(t.id);
        } else if (frame - t.pressedAt > kAnswerWait) StopTicket(t, "pressed 900 frames ago, but there is no answer");
        return;
    }
    if (!gEnabled || !gAccept) return StopTicket(t, "switched off");
    if (HoldKeyDown()) {                         // the last chance to stop it: after the press the game locks the buttons
        StopTicket(t, "the key was pressed");
        return Say(kSayStopped);
    }
    u8 alive, focus = 0, stamp = 0, locked = 0;
    if (At(w) != Exe() + kWindowTable || !Read(w + kAlive, alive) || !(alive & 0xE)) return WaitTicket(t, frame, "the window cannot be read");
    if (!IsStandIn(t, At(w + kShownAnswer))) {
        if (t.shown < 0) return WaitTicket(t, frame, "not shown yet");
        StopTicket(t, "it is no longer shown and was not answered");
        return ThrowAway(t.id);
    }
    if (t.shown < 0) t.shown = frame;
    i32 phase = 0, vouchers = 0;
    u32 input = 0;
    float timer = 0;
    Read(w + kPhase, phase);
    Read(w + kInput, input);
    Read(w + kFocus, focus);
    Read(w + kTimer, timer);
    Read(w + kStamp, stamp);
    Read(w + kVoucherSwitch, vouchers);
    if (phase != 2) {
        t.steady = 0;
        return WaitTicket(t, frame, "the window is still opening");
    }
    if (vouchers != 1) {                         // 1 = off
        StopTicket(t, "the switch for the Lucky Voucher is on");
        return Say(gHoldKey ? kSayToggle : kSayToggleNoKey);
    }
    if (timer > 1.1920929e-07f || stamp || !Read(At(w + kButtons) + kButtonLock, locked) || locked)
        return StopTicket(t, "a button was pressed already, or it cannot be seen");
    if (!focus || (input >> 10 & 1)) {           // whether the window took input in its last step
        t.steady = 0;
        return WaitTicket(t, frame, "the window does not take input yet");
    }
    if (++t.steady < sAcceptDelay.I()) return;
    const u64 id = t.id;
    {
        const Locked lock;
        t.pressed = true;
        t.pressedAt = frame;
    }
    Note("TICKET #%llu PRESSED accept, %lld frames after it was made, %lld after it was shown; thread %lu", static_cast<unsigned long long>(id),
         static_cast<long long>(frame - t.pushed), static_cast<long long>(frame - t.shown), GetCurrentThreadId());
    gPress(w, 0);
}

void StepTickets() {
    if (!gTicketCount.load(std::memory_order_relaxed) || !gTicket.ready) return;
    const bool sweep = gFrame.load(std::memory_order_relaxed) % kSweep == 0;
    u64 ids[std::size(gTickets)];
    {
        const Locked lock;
        for (std::size_t i = 0; i < std::size(gTickets); ++i) ids[i] = gTickets[i].taken ? 0 : gTickets[i].id;
    }
    for (std::size_t i = 0; i < std::size(gTickets); ++i) {
        Ticket& t = gTickets[i];
        if (!ids[i] || t.id != ids[i]) continue;
        if (t.automatic && !t.stopped) StepTicket(t);
        // those that are left to the player are only looked after: the window can drop one without an answer
        if (sweep && t.id == ids[i] && (t.stopped || !t.automatic) && Gone(t)) {
            Note("TICKET #%llu: the window dropped it without an answer", static_cast<unsigned long long>(ids[i]));
            ThrowAway(ids[i]);
        }
    }
}

// ---------- 3. Abandon Quest ----------
// uGUIStartMenu, its second list and the items of that
constexpr u64 kMenuFlags = 0x2298, kSecondList = 0x2900, kMainLine = 0x295C, kSecondLines = 0x2A20;
constexpr u64 kListItems = 0x1E8, kListLine = 0x274, kListOwner = 0x120, kListPress = 0x128, kListLock = 0x173;
constexpr u64 kItemFlags = 0x628, kItemShown = 0x5B;
constexpr u64 kAbandonAllowed = 0x2A353;         // sQuest, byte
constexpr i32 kAbandonOption = 0x0C, kBackToBase = 0x0D;                     // 0x0E, the second line, is never chosen
constexpr int kWaitUpdates = 2, kMostTries = 30, kTooLate = 120;             // updates of the menu, tries, frames

struct Choice {
    u64 id, menu;
    i64 frame;
    i32 mainLine;
    int updates, tries;
    DWORD thread;
    const char* wait;
};
Choice gChoice;                                  // under gLock
std::atomic<u64> gChoiceMenu{0};                 // its menu; 0 = there is no choice to make
u64 gChoiceId;

using OptionFn = u64 (*)(u64 menu, u64 option, u64 object, u64 d);
using UpdateFn = u64 (*)(u64 menu, u64 b, u64 c, u64 d);
using SecondFn = void (*)(u64 menu, i32 line, u64 item);
OptionFn gOption;
UpdateFn gUpdate;
SecondFn gSecond;

int BaseLine(u64 menu) {                         // the line that leads back to the base, -1 = the list is another one
    const u64 record = Exe() + kAbandonLines;
    i32 id;
    for (int i = 0; i < 10; ++i)
        if (At(menu + kSecondLines + static_cast<u64>(i) * 8) == record) return Read(record, id) && id == kBackToBase ? i : -1;
    return -1;
}
bool KnownList(u64 menu, u64 list) { return list && At(list + kListPress) == Exe() + kSecondPress && At(list + kListOwner) == menu; }

const char* UsualList(u64 menu, i32 mainLine) {  // why the list is left to the player; null = the mod chooses
    if (!gEnabled || !gRetire) return "switched off";
    if (At(menu) != Exe() + kMenuTable) return "not the start menu";
    if (BaseLine(menu) != 0) return "the list has other lines";      // it is the first one
    if (mainLine == -1) return "the list is not open";
    if (!KnownList(menu, At(menu + kSecondList))) return "the list works in another way";
    if (HoldKeyDown()) return "the key is held";
    return nullptr;
}

void ForgetChoice(u64 id) {                      // under gLock
    if (gChoice.id != id) return;
    gChoice.id = 0;
    gChoiceMenu.store(0, std::memory_order_release);
}

u64 OnOption(u64 menu, u64 option, u64 object, u64 d) {
    const u64 result = gOption(menu, option, object, d);
    if (static_cast<i32>(option) != kAbandonOption || !Working(gAbandon)) return result;
    i32 mainLine = 0;
    Read(menu + kMainLine, mainLine);
    const char* const why = UsualList(menu, mainLine);
    Note("ABANDON QUEST chosen: %s%s; thread %lu", why ? "the second list is left to you: " : "going back to the base", why ? why : "",
         GetCurrentThreadId());
    const Locked lock;
    if (why) ForgetChoice(gChoice.id);
    else {
        gChoice = {++gChoiceId, menu, gFrame.load(std::memory_order_relaxed), mainLine, 0, 0, GetCurrentThreadId(), nullptr};
        gChoiceMenu.store(menu, std::memory_order_release);
    }
    return result;
}

enum class Can { Yes, NotYet, Never };

Can CanChoose(const Choice& c, int& line, u64& item, const char*& why) {
    const u64 menu = c.menu;
    i32 mainLine, cursor, phase, state;
    u8 allowed, locked, shown;
    u32 flags, itemFlags;
    const auto never = [&](const char* text) { return why = text, Can::Never; };
    const auto notYet = [&](const char* text) { return why = text, Can::NotYet; };
    if (gFrame.load(std::memory_order_relaxed) - c.frame > kTooLate) return never("too late");
    if (!gEnabled || !gRetire) return never("switched off");
    if (HoldKeyDown()) return never("the key is held");
    if (At(menu) != Exe() + kMenuTable || !Read(menu + kMainLine, mainLine)) return never("the start menu is gone");
    if (mainLine == -1) return never("the list was closed");
    if (mainLine != c.mainLine) return never("another line of the menu");
    line = BaseLine(menu);
    if (line < 0) return never("the list has other lines now");
    const u64 list = At(menu + kSecondList);
    if (!KnownList(menu, list)) return never("the list works in another way");
    if (!Read(list + kListLine, cursor) || cursor != line) return never("the cursor is on another line");
    const u64 items = At(list + kListItems);
    item = items ? At(items + static_cast<u64>(line) * 8) : 0;
    if (!item) return never("the line cannot be read");
    const u64 quest = At(Exe() + addr::kSQuestPtr);
    if (!quest || !Read(quest + addr::Quest::kPhase, phase) || !Read(quest + addr::Quest::kState, state) || !Read(quest + kAbandonAllowed, allowed))
        return never("the quest cannot be read");
    if (phase != 2 || state != addr::Quest::Running) return never("the quest is not running");
    if (!allowed) return never("this quest cannot be abandoned now");
    if (!Read(menu + kMenuFlags, flags)) return never("the start menu cannot be read");
    if (!(flags & 0x80000011) || (flags & 0x22)) return notYet("the menu does not take input yet");
    // what the list itself looks at before it takes a press
    if (!Read(list + kListLock, locked) || !Read(item + kItemFlags, itemFlags) || !Read(item + kItemShown, shown))
        return never("the line cannot be read");
    if (locked) return notYet("the list takes no press now");
    if (!(itemFlags & 0x10) || (itemFlags & 0x4) || !(shown & 1)) return notYet("the line takes no press now");
    return Can::Yes;
}

void StepChoice(u64 menu) {
    Choice c;
    {
        const Locked lock;
        if (!gChoice.id || gChoice.menu != menu) return;
        ++gChoice.updates;
        c = gChoice;
    }
    if (c.updates <= kWaitUpdates) return;
    int line = -1;
    u64 item = 0;
    const char* why = nullptr;
    Can can = CanChoose(c, line, item, why);
    if (can == Can::Yes) {
        gSecond(menu, line, item);
        i32 mainLine = 0;
        QuestState q;
        Read(menu + kMainLine, mainLine);
        if (mainLine == -1) {
            GetQuest(q);
            const auto frames = static_cast<long long>(gFrame.load(std::memory_order_relaxed) - c.frame);
            Note("ABANDON QUEST: \"back to the base\" chosen, %d updates of the menu and %lld frames after the list opened, try %d; now "
                 "quest phase %d (4 expected), state %d (6 expected); thread %lu (the entry was chosen in %lu)",
                 c.updates, frames, c.tries + 1, q.phase, q.state, GetCurrentThreadId(), c.thread);
            const Locked lock;
            return ForgetChoice(c.id);
        }
        can = Can::NotYet;
        why = "the game does not take it yet";
    }
    const Locked lock;
    if (gChoice.id != c.id) return;
    if (can == Can::NotYet && ++gChoice.tries < kMostTries) {
        if (gChoice.wait != why) Note("ABANDON QUEST waits: %s", why);
        gChoice.wait = why;
        return;
    }
    Note("ABANDON QUEST: the second list is left to you: %s", why);
    ForgetChoice(c.id);
}

u64 OnMenuUpdate(u64 menu, u64 b, u64 c, u64 d) {        // runs in every frame, perhaps not in the main thread
    const u64 result = gUpdate(menu, b, c, d);
    if (!menu || gChoiceMenu.load(std::memory_order_acquire) != menu || tInMenu || !Working(gAbandon)) return result;
    tInMenu = true;
    StepChoice(menu);
    tInMenu = false;
    return result;
}

// ---------- the game's main thread ----------
void Changed() {
    // The one box in the menu stands for three settings. Without AcceptEnabled the other two do nothing.
    static double shown = 1;
    if (sAcceptBox.value != shown) {             // a click, or "Reset to default"
        sAccept.value = sOwn.value = sJoin.value = sAcceptBox.value;
        SettingChanged();
    }
    shown = !sAccept.On() || (!sOwn.On() && !sJoin.On()) ? 0 : sOwn.On() && sJoin.On() ? 1 : kSome;
    sAcceptBox.value = shown;

    gEnabled = sEnabled.On();
    gYesNo = sYesNo.On();
    gAuto = !_stricmp(gModeText, "auto");
    gInfer = sInfer.On();
    gChatOnLearn = sChatOnLearn.On();
    gChatOnAuto = sChatOnAuto.On();
    gAccept = sAccept.On();
    gOwn = sOwn.On();
    gJoin = sJoin.On();
    gAcceptChat = sAcceptChat.On();
    gRetire = sRetire.On();
}

void Tick() {
    gFrame.fetch_add(1, std::memory_order_relaxed);
    WriteNotes();
    AnswerWaiting(false);
    WatchHoldKey();
    StepTickets();
    Walk();
    WriteChat();
    WriteNotes();
}

// A list that fills its buffer was cut off. Then a question that the player wants to see could be answered, so none is.
bool CutOff(const char* text, std::size_t size) { return std::strlen(text) + 4 >= size; }

void ReadStartSettings() {
    char* key = gHoldText;
    while (*key == ' ') ++key;
    const int found = KeyByName(key);
    gHoldKey = found < 0 ? VK_SHIFT : found;
    std::snprintf(gHoldName, sizeof gHoldName, "%s", found < 0 ? "Shift" : found ? key : "");
    if (found < 0) Log("HoldKeyForNormal=%s is not the name of a key; Shift is used", key);
    gJapanese = !_stricmp(gLanguageText, "ja");
    ReadAskKeys();
    ReadBlockWords();
    gListTooLong = CutOff(gAskText, sizeof gAskText) || CutOff(gBlockText, sizeof gBlockText);
    if (gListTooLong) Log("AskKeys or BlockWords is too long. So that nothing is answered by mistake, all yes/no questions are left to you");
}

void FindFolder() {
    HMODULE own;
    DWORD n = 0;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&FindFolder), &own))
        n = GetModuleFileNameW(own, gFolder, MAX_PATH);
    if (n >= MAX_PATH) n = 0;
    while (n && gFolder[n - 1] != '\\') --n;
    gFolder[n] = 0;
    if (!n) Log("the folder of the mod is not known; the answers count in this start of the game only");
}

HookRequest HookOf(u64 at, const char* hex, void* detour, void** original, const char* name) {
    HookRequest r{{Exe() + at, {}, 5}, detour, original, name, HookState::Busy};
    u8 bytes[96];
    FromHex(hex, bytes);
    std::memcpy(r.spot.start, bytes, sizeof r.spot.start);
    return r;
}

struct Hooks { Part* part; bool good; int count; HookRequest hook[2]; };

// All together, so that the game's threads are stopped once. When one cannot be set, the parts are tried one by one.
void SetHooks(Hooks (&parts)[3]) {
    const auto set = [&](int from, int to) {
        HookRequest all[4];
        int n = 0;
        for (int i = from; i < to; ++i) for (int k = 0; parts[i].good && k < parts[i].count; ++k) all[n++] = parts[i].hook[k];
        // behind another mod's hook the function would not do what was checked
        if (!n || !InstallHooks(all, n)) return false;
        n = 0;
        for (int i = from; i < to; ++i) {
            if (!parts[i].good) continue;
            bool own = true;                     // behind another mod's hook the function would not do what was checked
            for (int k = 0; k < parts[i].count; ++k) own &= all[n++].state == HookState::Ok;
            parts[i].part->ready = own;
        }
        return true;
    };
    if (set(0, 3)) return;
    for (int i = 0; i < 3; ++i) if (parts[i].good) set(i, i + 1);
}

bool Start() {
    if (!sEnabled.On()) {
        gOffAtStart = true;
        Log("Enabled was 0 when the game started: nothing is hooked until the next start with 1");
        return false;
    }
    FindFolder();
    ReadStartSettings();
    LoadFiles();
    gPress = reinterpret_cast<PressFn>(Exe() + kAcceptPress);
    gSecond = reinterpret_cast<SecondFn>(Exe() + kSecondPress);
    Hooks parts[3] = {
        {&gQuestions, Checked()(kDialogBytes).good, 1,
         {HookOf(kDialog, kDialogBytes[0].hex, reinterpret_cast<void*>(&OnDialog), reinterpret_cast<void**>(&gDialog), "yes/no question")}},
        {&gTicket, Checked()(kTicketBytes)(kTicketLeads)(kTicketEntries).good, 1,
         {HookOf(kPush, kTicketBytes[0].hex, reinterpret_cast<void*>(&OnPush), reinterpret_cast<void**>(&gPush), "quest ticket")}},
        {&gAbandon, Checked()(kAbandonBytes)(kAbandonLeads)(kAbandonEntries).good, 2,
         {HookOf(kMenuUpdate, kAbandonBytes[1].hex, reinterpret_cast<void*>(&OnMenuUpdate), reinterpret_cast<void**>(&gUpdate), "start menu update"),
          HookOf(kOptionRun, kAbandonBytes[0].hex, reinterpret_cast<void*>(&OnOption), reinterpret_cast<void**>(&gOption), "start menu option")}},
    };
    SetHooks(parts);
    bool any = false;
    for (const Hooks& h : parts) {
        any |= h.part->ready;
        h.part->off = !h.part->ready;
        Log("%s: %s", h.part->en, h.part->ready ? "ready" : "OFF in this start of the game, see above");
    }
    if (!any) return false;
    Log("%d questions remembered, %d always shown because you said No, %d entries in AskKeys, %d block words, hold key %s", gLearnedCount,
        gDeclinedCount, gAskCount, gBlockCount, gHoldKey ? gHoldName : "none");
    if (gQuestions.ready) LinesOfBefore();
    gWorks.store(true, std::memory_order_release);
    return true;
}

// The hooks then only pass the calls on. Questions that were not shown get their Yes now, because the game waits for it, and what the game
// still holds of this mod goes on to pass the player's answers on.
void Stop() {
    {
        const Locked lock;                       // from here on OnDialog() leaves no question behind for AnswerWaiting()
        gWorks.store(false, std::memory_order_release);
    }
    AnswerWaiting(true);
    WriteNotes();
}

// The line in the menu: only when something does not work. A part that is off says so below its own row.
void State(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    if (gOffAtStart) {
        std::snprintf(to, n, "%s", ja ? "起動のときに切れていました。使うときは、入れてから、ゲームを起動し直してください。"
                                      : "It was off when the game started. To use it, switch it on and restart the game.");
        return;
    }
    if (gListTooLong) {
        std::snprintf(to, n, "%s", ja ? "AskKeys か BlockWords が長すぎるので、はい・いいえには答えません。短くして、ゲームを起動し直してください。"
                                      : "AskKeys or BlockWords is too long, so yes/no questions are not answered. Shorten it and restart the game.");
    } else std::snprintf(to, n, "%s", "");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "DoubleConfirmSkip", .version = MOD_VERSION, .splDll = "DoubleConfirmSkip.dll",
    .titleEn = "Skip Double Confirmations", .titleJa = "二重の確認をなくす",
    .aboutEn = "Answers the questions the game asks again and again.", .aboutJa = "ゲームが何度も出す確認に、代わりに答えます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .changedWhileOff = true};
