// Auto Sharpen (AutoSharpen), the version for Stracker's Loader.
//
// Put your weapon away for a moment and it is sharpened to its best by itself: no whetstone, no animation, no button. The blade shines and sounds
// as after a whetstone, and the skills that a whetstone starts begin (Protective Polish and the set skills that work like it).
//
// The game's own function that fills the sharpness is called for the weapon in use when
//   - it has been put away for the chosen time without a break,
//   - it has lost any sharpness at all (or, if chosen, only when its color is worse than its best one),
//   - no skill is on that wants a dull blade (Bludgeoner, Diablos Power, Diablos Mastery), unless that is allowed,
//   - the hunter is in a quest, on an expedition or in the Guiding Lands.
// While a skill of the whetstone runs, no sharpness is lost. When its time is over and the weapon is put away, it is started again, as a hunter
// with a whetstone would do it. Nothing is hooked, and nothing has to be put back.
//
// Shine and sound: in the game both belong to the motion that ends the whetstone. It asks for effect 5999 of the weapon's own list of effects, and
// sound 25099 hangs on it. The effect has two parts: a light that runs over the whole surface of the weapon, and a small streak along the blade that
// ends in a sparkle. The light only works when the effect belongs to the hunter: it then takes the weapon that he carries, in his hand or on his back.
// So the first glint belongs to the hunter, hangs on the joint of his body that carries the weapon, and is turned like the blade. Two or three more,
// which belong to the weapon and only bring the streak and the sparkle, follow from the grip to the tip. The other blade of the Dual Blades gets two
// of them, a shield gets one: five at most, the last one 0.3 seconds after the first. Every one plays once and ends by itself. What has not been made
// yet is dropped as soon as the weapon is drawn or changed, the quest or the stage ends, or the game stands still for a moment. The sound is asked
// for separately at the place of the weapon. Only this PC shows and plays them.
//
// The first use of shine, sound and skills is noted in the ini file before the game's function is called, and the note is taken out again two
// seconds later. If the game ends in between, that part is off at the next start. This DLL is not told how the game ends, so it is the same when the
// game is closed in the normal way within these two seconds (the C# version takes the note out then). Only this mod changes these notes: an older ini
// file that is saved while the game runs does not. When the ini file cannot be read at the start, nothing is done and it stays as it is.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "AutoSharpen"
#define TITLE_EN "Auto Sharpen"
#define TITLE_JA "納刀で自動研ぎ"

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
using i32 = std::int32_t;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
void State(char* to, int size, bool ja);

enum { kEnabled, kStateLine, kDelay, kOnlyColor, kKeepDull, kStartSkills, kSound, kShine, kMessage, kPassed, kTrying, kSettingCount };
char gPassedText[64], gTryingText[64];

#define NOTE(name, buffer, english, help) \
    {.section = "State", .key = name, .kind = Kind::Text, .flags = kIniOnly, .en = english, .helpEn = help, .text = buffer, .textSize = sizeof buffer}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "DelaySeconds", .kind = Kind::Float, .value = 1, .low = 0.5, .high = 10, .step = 0.1,
     .en = "Wait after sheathing", .ja = "納刀してから待つ時間",
     .helpEn = "How long the weapon must stay sheathed.", .helpJa = "納刀したままこの時間がたつと、研ぎます。",
     .formatEn = "%.1f s", .formatJa = "%.1f 秒", .defaultEn = "1 s", .defaultJa = "1 秒",
     .iniHelp = "How long the weapon must stay sheathed, in seconds."},
    {.section = "Settings", .key = "OnlyWhenColorDrops", .value = 0, .en = "Only when the color drops", .ja = "色が落ちたときだけ",
     .helpEn = "Off: sharpens as soon as any sharpness is lost.", .helpJa = "切ると、斬れ味が少しでも減っていれば研ぎます。"},
    {.section = "Settings", .key = "KeepDullForBludgeoner", .value = 1, .en = "Not with Bludgeoner", .ja = "鈍器使いのときは研がない",
     .helpEn = "Also with Diablos Power and Diablos Mastery: these skills want a dull blade.",
     .helpJa = "斬れ味が低いほど強くなるスキルが付いているとき（角竜の覇気・角竜の奥義も）は、そのままにします。"},
    {.section = "Settings", .key = "StartSkills", .value = 1, .en = "Start sharpening skills", .ja = "研ぐと始まるスキル",
     .helpEn = "Protective Polish starts as with a whetstone, and again when it is over and the weapon is sheathed.",
     .helpJa = "砥石と同じように、剛刃研磨が始まります。効果が切れたあとは、納刀しているともう一度始まります。"},
    {.section = "Settings", .key = "Sound", .value = 1, .en = "Sound", .ja = "研いだ音",
     .helpEn = "The sound of a finished whetstone. Only you hear it.", .helpJa = "砥石で研ぎ終えたときの音です。ほかの人には聞こえません。"},
    {.section = "Settings", .key = "Shine", .value = 1, .en = "Shine", .ja = "武器の輝き",
     .helpEn = "The weapon glints as after a whetstone. Only you see it.",
     .helpJa = "砥石で研ぎ終えたときのように、武器が光ります。ほかの人には見えません。"},
    {.section = "Settings", .key = "ShowMessage", .value = 0, .en = "Show a message", .ja = "研いだら知らせる",
     .helpEn = "Shows \"Sharpened\" in the chat area. Only you see it.", .helpJa = "チャットの所に Sharpened と出します。ほかの人には見えません。"},
    NOTE("Passed", gPassedText, "Written by the mod", "Parts (skills, sound, shine) that have worked once."),
    NOTE("Trying", gTryingText, "Written by the mod", "Parts whose first use has not ended yet. If the game ends then, they are off after it."),
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int which) { return gSettings[which].On(); }

// ---------- text and memory ----------
// A short text that stays good for the next 15 calls.
__attribute__((format(printf, 1, 2))) const char* Say(const char* format, ...) {
    static char text[16][256];
    static unsigned next;
    char* const to = text[next++ % 16];
    va_list args;
    va_start(args, format);
    std::vsnprintf(to, sizeof text[0], format, args);
    va_end(args);
    return to;
}

// At most three digits behind the point, no zeros at the end.
const char* Short(double v) {
    const char* const text = Say("%.3f", v);
    char* end = const_cast<char*>(text) + std::strlen(text);
    if (!std::strchr(text, '.')) return text;
    while (end[-1] == '0') --end;
    if (end[-1] == '.') --end;
    *end = 0;
    return text;
}

template <class T> T Get(u64 address) {              // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

// The game's bytes at a place: they must be exactly these, because other bytes mean another game or a hook of another mod.
// null = they are, otherwise what is wrong
struct Code { const char* name; u64 rva; const char* hex; };
const char* Problem(const Code& c) {
    u8 want[64], now[64];
    std::size_t n = 0;
    for (const char* p = c.hex; *p && n < sizeof want; ++n) {
        char* end;
        want[n] = static_cast<u8>(std::strtoul(p, &end, 16));
        p = end;
    }
    const bool read = Read(Exe() + c.rva, now, n);
    if (read && !std::memcmp(now, want, n)) return nullptr;
    if (!read) return Say("the start of %s was changed, probably by another plugin (not readable)", c.name);
    return Say("the start of %s was changed, probably by another plugin (%02X %02X %02X %02X %02X %02X %02X %02X ...)", c.name,
               now[0], now[1], now[2], now[3], now[4], now[5], now[6], now[7]);
}

template <class R, class... A> R Call(u64 rva, A... a) { return reinterpret_cast<R (*)(A...)>(Exe() + rva)(a...); }

// ---------- the ini file, read and written by this mod itself ----------
// The base reads it before the first frame. When another program holds it then, the base goes on with the first values and reads it later, and the
// notes would look as if they had never been there. It is read here in every form that the base reads, and stays in that form. One at a time.
constexpr ULONGLONG kMostWait = 50;                      // milliseconds: the base or an editor may hold the file for a moment, and the game waits too
alignas(2) char gRaw[64 * 1024];                         // the base takes no longer file either
char gText[sizeof gRaw / 2 * 3 + 1024];                  // the same as UTF-8, with room for both notes

struct IniFile {
    HANDLE h = INVALID_HANDLE_VALUE;
    DWORD error = ERROR_PATH_NOT_FOUND, mark = 0;        // mark: the bytes before the text
    std::size_t n = 0;                                   // the length of the text
    bool low = false, high = false;                      // UTF-16 with the low or the high byte first
    bool empty = false;                                  // nothing in it. The base makes such a file anew, as one that is gone

    IniFile(DWORD access, DWORD share, ULONGLONG wait) {
        wchar_t path[MAX_PATH];
        HMODULE own = nullptr;
        constexpr DWORD kHow = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
        if (!GetModuleHandleExW(kHow, reinterpret_cast<LPCWSTR>(&gRaw), &own)) return;
        const DWORD length = GetModuleFileNameW(own, path, MAX_PATH);
        wchar_t* const name = length && length < MAX_PATH ? wcsrchr(path, L'\\') : nullptr;
        constexpr wchar_t kFile[] = L"\\" MOD_NAME ".ini";
        if (!name || static_cast<std::size_t>(name - path) + std::size(kFile) > MAX_PATH) return;
        std::memcpy(name, kFile, sizeof kFile);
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

    bool Load() {                                        // false: not readable (then error says why), or not clean text
        DWORD size = 0;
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
            const auto* const wide = reinterpret_cast<const wchar_t*>(gRaw + 2);
            const int length = static_cast<int>(size - 2) / 2;
            const int m = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, length, gText, sizeof gRaw / 2 * 3, nullptr, nullptr);
            n = m > 0 && size % 2 == 0 ? static_cast<std::size_t>(m) : 0;
        } else std::memcpy(gText, gRaw + mark, n = size - mark);
        gText[n] = 0;
        empty = size == mark;
        return n && size < sizeof gRaw && !std::memchr(gText, 0, n);
    }

    // The value in the line "key=" in its section, up to the end of the line. null = there is no such line
    static char* Find(const Setting& s, char*& to) {
        const std::size_t section = std::strlen(s.section), key = std::strlen(s.key);
        bool inside = false;
        for (char* p = gText; *p;) {
            char* const end = p + std::strcspn(p, "\r\n");
            while (*p == ' ' || *p == '\t') ++p;
            if (*p == '[') inside = !_strnicmp(p + 1, s.section, section) && p[1 + section] == ']';
            else if (inside && !_strnicmp(p, s.key, key)) {
                char* q = p + key;
                while (*q == ' ' || *q == '\t') ++q;
                if (*q == '=') {
                    to = end;
                    return q + 1;
                }
            }
            p = end + std::strspn(end, "\r\n");
        }
        return nullptr;
    }

    static void Get(const Setting& s) {                  // into s.text, without quotes or a comment
        char* b = nullptr;
        char* a = Find(s, b);
        if (!a) return;
        for (const char* p = a + 1; p < b; ++p) if ((*p == ';' || *p == '#') && (p[-1] == ' ' || p[-1] == '\t')) b = const_cast<char*>(p);
        while (a < b && std::strchr(" \t\"", *a)) ++a;
        while (b > a && std::strchr(" \t\"", b[-1])) --b;
        std::snprintf(s.text, s.textSize, "%.*s", static_cast<int>(b - a), a);
    }

    void Put(const Setting& s) {
        char line[200];
        char* const end = gText + n;
        char* to = nullptr;
        char* from = Find(s, to);
        const char* const quote = std::strpbrk(s.text, ";#") ? "\"" : "";                // or the rest would be a comment
        if (from) std::snprintf(line, sizeof line, "%s%s%s", quote, s.text, quote);
        else {                                           // the line is gone: a section can stand there twice
            from = to = end;
            std::snprintf(line, sizeof line, "\r\n[%s]\r\n%s=%s%s%s\r\n", s.section, s.key, quote, s.text, quote);
        }
        const std::size_t text = std::strlen(line), rest = static_cast<std::size_t>(end - to);
        std::memmove(from + text, to, rest);
        std::memcpy(from, line, text);
        n = static_cast<std::size_t>(from - gText) + text + rest;
        gText[n] = 0;
    }

    bool Save() {
        DWORD size = mark, done = 0;                     // the mark still stands at the front of gRaw
        if (low || high) {
            const int m = MultiByteToWideChar(CP_UTF8, 0, gText, static_cast<int>(n), reinterpret_cast<wchar_t*>(gRaw + 2), sizeof gRaw / 2 - 2);
            if (m <= 0) return false;
            size += static_cast<DWORD>(m) * 2;
            if (high) Swap(size);
        } else {
            if (mark + n >= sizeof gRaw) return false;
            std::memcpy(gRaw + mark, gText, n);
            size += static_cast<DWORD>(n);
        }
        return SetFilePointer(h, 0, nullptr, FILE_BEGIN) == 0 && WriteFile(h, gRaw, size, &done, nullptr) && done == size && SetEndOfFile(h) &&
               FlushFileBuffers(h);
    }
};
constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

// ---------- the two notes ----------
// The base saves a changed setting about half a second later. The note of a first use must be in the file before the game's function is called,
// because it tells the next start that the game ended there. So it is written here, while the file is held alone; the base gets it as any change.
char gKeptPassed[sizeof gPassedText], gKeptTrying[sizeof gTryingText];                   // both notes as this mod read or wrote them
bool gNotesRead;

void Remember() {
    std::memcpy(gKeptPassed, gPassedText, sizeof gKeptPassed);
    std::memcpy(gKeptTrying, gTryingText, sizeof gKeptTrying);
}
void Keep() {
    Remember();
    SettingChanged();
}

bool WriteNow() {
    static bool held;                    // somebody holds the file for longer: the game does not wait for it again
    IniFile f(GENERIC_READ | GENERIC_WRITE, 0, held ? 0 : kMostWait);
    held = f.error == ERROR_SHARING_VIOLATION;
    if (!f.Load()) return false;
    f.Put(gSettings[kPassed]);
    f.Put(gSettings[kTrying]);
    return f.Save();
}

void Save() {
    static bool told;
    const bool good = WriteNow();
    if (!good && !told) Log("the ini file could not be written at once; the note of a first use comes into it a little later");
    told |= !good;
    Keep();
}

// False when there is a file that cannot be read. At the start of the game.
bool ReadNotes() {
    if (!gPassedText[0] && !gTryingText[0]) {            // or another program held the file when the base wanted to read it
        IniFile f(GENERIC_READ, kShareAll, kMostWait);
        if (f.Load()) {
            IniFile::Get(gSettings[kPassed]);
            IniFile::Get(gSettings[kTrying]);
        } else if (f.error && !f.Gone()) return false;
    }
    Remember();
    return gNotesRead = true;
}

// The notes only change in this mod. A file that was saved while the game runs, perhaps with older ones, does not count for them.
void Changed() {
    if (!gNotesRead || (!std::strcmp(gPassedText, gKeptPassed) && !std::strcmp(gTryingText, gKeptTrying))) return;
    std::memcpy(gPassedText, gKeptPassed, sizeof gKeptPassed);
    std::memcpy(gTryingText, gKeptTrying, sizeof gKeptTrying);
    SettingChanged();
}

// ---------- the game's functions ----------
constexpr u64 kFill = 0x2115640, kHighest = 0x2117380, kColourOf = 0x21170C0, kWantsDull = 0x11CAB80;
constexpr Code kNeeded[] = {
    {"fill the sharpness", kFill, "40 53 48 83 EC 20 48 8B D9 E8 32 1D 00 00 8B D0 48 8B CB 48 83 C4 20 5B E9 13 2B 00 00 CC CC CC"},
    {"set the sharpness", 0x2118170, "48 89 5C 24 20 57 41 56 41 57 48 83 EC 30 8B DA 48 8B F9 E8 F8 F1 FF FF 44 8B BF F8 20 00 00 44"},
    {"highest sharpness", kHighest, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8B 1D EA AC EF 02 48 8B F9 E8 A2 FC FF FF 8B D0"},
    {"colour of a sharpness", kColourOf, "48 89 5C 24 08 57 48 83 EC 20 48 8B 1D AF AF EF 02 8B FA E8 68 FF FF FF 8B D0 48 8B CB E8 1E B6"},
    {"skills for a dull blade", kWantsDull, "40 53 48 83 EC 20 45 33 C0 BA 81 00 00 00 48 8B D9 E8 5A 76 75 00 84 C0 75 2E 45 33 C0 BA 88 00"},
};
constexpr u64 kInitEffect = 0x232B0B0, kFindEffectOf = 0x2363680, kMakeEffect = 0x1AC9230, kPlaySound = 0x1CC42C0;
constexpr u64 kStartTheSkills = 0x11B8650, kSkillTime = 0x11CADE0;
enum Part { Skills, Sound, Shine, kParts };
constexpr const char* kPartNames[kParts] = {"skills", "sound", "shine"};
constexpr const char* kPartNotes[kParts] = {"skills", "sound", "shine2"};       // the words for the first use: the shine is made in another way than in 0.3
constexpr struct { Part part; Code code; } kPartCode[] = {               // a part whose code differs is left out; the sharpening does not need it
    {Shine, {"+0x232B0B0", kInitEffect, "33 D2 48 8D 05 FF D4 0C 01 48 89 01 89 51 1C 89 51 2C 89 51 5C 89 91 8C 00 00 00 66 89 91 90 00"}},
    {Shine, {"+0x2363680", kFindEffectOf, "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 41 8B F0 8B EA 48 8B D9 0F 1F 40 00"}},
    {Shine, {"+0x1AC9230", kMakeEffect, "48 8B C4 48 89 48 08 41 55 41 56 41 57 48 81 EC 30 01 00 00 4D 8B F1 4D 8B F8 4C 8B EA 4D 85 C0"}},
    {Sound, {"+0x1CC42C0", kPlaySound,
             "40 55 48 8D 6C 24 A9 48 81 EC B0 00 00 00 F3 0F 10 05 BA A5 31 02 41 8B C0 F3 0F 10 0D B3 A5 31 02 45 33 C0 48 8B 89 18 0A 00 00"}},
    {Sound, {"+0x130C940", 0x130C940, "48 83 C1 60 E9 47 39 FF 00"}},
    {Sound, {"+0x2300290", 0x2300290, "4C 8B DC 56 41 54 41 55 41 57 48 83 EC 58 33 C0 40 32 F6 4D 8B E0 44 8B FA 4C 8B E9 89 84 24 98"}},
    {Skills, {"+0x11B8650", kStartTheSkills, "40 53 48 83 EC 30 F3 0F 10 1D FA 77 C9 01 45 33 C0 48 8B D9 0F 29 74 24 20 48 8B 49 08 41 8D 50 53"}},
    {Skills, {"+0x11CADE0", kSkillTime, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 45 33 C9 45 33 C0 BA C0 00 00 00 48 8B F1 E8 8E 73"}},
};

// ---------- where things are ----------
constexpr u64 kObjectState = 0x0C;                       // of any game object: one of the bits 0xE is set while it is in use
constexpr u64 kPlayerWeapon = 0x76B0, kPlayerDrawn = 0x76A8, kPlayerHealth = 0x7630, kHealthNow = 0x64, kPlayerAction = 0x6274;
constexpr u64 kPlayerFlags = 0x1262C, kKeptSharp = 1 << 1;                               // the game itself keeps the blade sharp
constexpr u64 kPlayerSkills = 0x7D20, kPolishSeconds = 0x76C;
constexpr u64 kWeaponOwner = 0x9B0, kWeaponType = 0x9F8, kSharpness = 0x20F8;
constexpr int kLastMelee = 10;                           // 11 to 13: bow and bowguns
constexpr int kLowestMaximum = 50, kHighestMaximum = 500;                                // a maximum outside is not a number this mod knows

// The hunter's part for effects. Place 1 of its lists is the weapon in use, place 0 the hunter.
constexpr u64 kPlayerEffects = 0xA10, kEffectLists = 0x60, kEffectLine = 0x74, kEffectGroup = 0x775C, kWeaponPlace = 1;
constexpr u64 kSoundSets = 0x72B0, kSoundSetSize = 0x198, kSoundSetBox = 8;
// the method tables of cpMhEffect, rEffectProvider and cWwiseContainer
constexpr u64 kEffectsTable = 0x3248D78, kEffectListTable = 0x3518FD8, kSoundBoxTable = 0x35138F0;
constexpr int kGlintNumber = 5999, kGlintSound = 25099;
constexpr u64 kEntryKind = 0x2C, kEntryRepeats = 0x40, kEntryParts = 0x58, kEntrySize = 0xB4;      // one entry of a list of effects
constexpr int kKindByNumber = 5;
constexpr u64 kRequestSize = 0x100, kRequestPlace = 0x10, kRequestTurn = 0x20, kRequestJoint = 0x60, kRequestFlags = 0x64, kRequestLine = 0x68;
constexpr u64 kRequestUnit = 0x70, kRequestGroup = 0xBC, kRequestScale = 0xE8;
constexpr i32 kTurnInDegrees = 2;                        // the turn is three angles (Z, then X, then Y), not a direction
constexpr u64 kRequestTable = 0x2F189B0, kEffectInfo = 0x502CE18, kEffectManagerTable = 0x33F85E0;
// The joints of a thing: a table of 512 numbers leads to blocks of 0xC0 bytes with the place in the world.
constexpr u64 kUnitJointList = 0x4A8, kUnitJoints = 0x4B0, kJointSize = 0xC0, kJointWorld = 0x20;
constexpr int kGripJoint = 1, kTipJoint = 200;           // every weapon model has the first one at its grip; most have the second one at the tip
// How the hunter carries the weapon (exe+0x210B8F0): 0 = as the line of a table says, that is on his back, 1 and 2 = in a hand.
constexpr u64 kCarried = 0xA40, kOwnLine = 0x20E8, kCarryTable = 0x3FD5590, kCarrySize = 0x130, kCarryLine = 0x90;
constexpr int kOneHand = 0x2F, kOtherHand = 0x1E;
constexpr u64 kSeconds = 0x2208, kSecondCount = 0x2250;  // the other blade, the shield
constexpr u64 kFolded = 0x2390;                          // Dual Blades: some looks are put away as one thing of their own (exe+0x210E660)
constexpr u64 kSurfaceLights = 0x10AA8, kLightList = 0x58, kLightSize = 0x28;            // the things whose surface is lit up now; only read, for the log
constexpr int kLightCount = 0x20;
constexpr u64 kUnitLine = 0x10, kUnitPlace = 0x240, kUnitSounds = 0xA18, kSoundBox = 0x60;

// ---------- the parts: shine, sound, skills ----------
char gPartOff[kParts][256];              // why a part cannot be used in this game start, "" = it can
double gPassAt;                          // the first uses in Trying are over at this time, 0 = there are none

void PartOff(Part part, const char* why) {
    std::snprintf(gPartOff[part], sizeof gPartOff[part], "%s", why);
    Log("%s: off in this game start, %s", kPartNames[part], why);
}

bool HasWord(const char* text, const char* word) {
    const std::size_t n = std::strlen(word);
    for (const char* p = text; (p = std::strstr(p, word)); p += n) if ((p == text || p[-1] == ' ') && (!p[n] || p[n] == ' ')) return true;
    return false;
}
void AddWord(char (&text)[64], const char* word) {
    const std::size_t n = std::strlen(text);
    if (!HasWord(text, word)) std::snprintf(text + n, sizeof text - n, "%s%s", n ? " " : "", word);
}

void DropWord(char (&text)[64], const char* word) {
    const std::size_t n = std::strlen(word);
    if (!HasWord(text, word)) return;
    char* p = text;
    while (std::strncmp(p, word, n) != 0 || (p != text && p[-1] != ' ') || (p[n] && p[n] != ' ')) ++p;
    char* const rest = p + n + (p[n] == ' ');
    if (!*rest && p != text) --p;
    std::memmove(p, rest, std::strlen(rest) + 1);
}
bool Noted(Part part) { return HasWord(gPassedText, kPartNotes[part]) || HasWord(gTryingText, kPartNotes[part]); }

// The ini file is gone: a first use cannot be noted. The base makes a new one, with all settings, as soon as one of them differs from its first
// value, so a word is put into Passed. True while that file may still come; the C# version would write it at once.
constexpr const char* kNewFile = "new-file";
bool FileComes() {
    static ULONGLONG asked;              // milliseconds of the real clock, 0 = the file is there
    IniFile f(GENERIC_READ, kShareAll, 0);
    if (f.Load() || !f.Gone()) {
        asked = 0;
        return false;
    }
    if (!asked) {
        asked = GetTickCount64();
        Log("the ini file is gone; it is made anew before the next first use");
        AddWord(gPassedText, kNewFile);
        Keep();
    }
    return GetTickCount64() - asked < 3000;
}

// Before a part is used: its first use is noted in the ini file first.
void BeforeUse(Part part, double now) {
    if (Noted(part)) return;
    AddWord(gTryingText, kPartNotes[part]);
    gPassAt = now + 2;
    Save();
}

// The first uses went well: two seconds have passed, or the mod is switched off.
void FirstUsesOver() {
    if (gPassAt == 0) return;
    gPassAt = 0;
    DropWord(gPassedText, kNewFile);
    for (const char* name : kPartNotes) if (HasWord(gTryingText, name)) AddWord(gPassedText, name);
    gTryingText[0] = 0;
    Save();
}

void StartParts() {
    constexpr int kSwitch[kParts] = {kStartSkills, kSound, kShine};
    for (const auto& c : kPartCode)
        if (!gPartOff[c.part][0]) if (const char* bad = Problem(c.code)) PartOff(c.part, bad);
    if (!gTryingText[std::strspn(gTryingText, " ")]) return;
    for (int part = 0; part < kParts; ++part) {
        if (!HasWord(gTryingText, kPartNames[part]) && !HasWord(gTryingText, kPartNotes[part])) continue;
        PartOff(static_cast<Part>(part), "the game ended during its first use");
        gSettings[kSwitch[part]].value = 0;
    }
    gTryingText[0] = 0;
    Keep();                              // not Save(): the switches and the note go into the file in one step, until then the note stays there
}

bool HasTable(u64 thing, u64 table) { return thing && Get<u64>(thing) == Exe() + table; }

// The hunter's part for effects, with the list of the weapon in use. null = both are there, otherwise what is wrong
const char* WeaponEffects(u64 player, u64& effects, u64& list) {
    effects = Get<u64>(player + kPlayerEffects);
    if (!HasTable(effects, kEffectsTable)) return "the hunter's effects are not as expected";
    list = Get<u64>(effects + kEffectLists + kWeaponPlace * 8);
    return HasTable(list, kEffectListTable) ? nullptr : "the weapon's effects are not loaded";
}

// Plays the sound of a finished whetstone at the weapon. null = done, otherwise why not
const char* PlaySound(u64 player, u64 weapon, double now) {
    if (gPartOff[Sound][0]) return gPartOff[Sound];
    u64 effects, list;
    if (const char* bad = WeaponEffects(player, effects, list)) return bad;
    constexpr const char* kNotLoaded = "the weapon's sounds are not loaded";
    const u64 set = effects + kSoundSets + kWeaponPlace * kSoundSetSize, box = set + kSoundSetBox;
    if (!Get<u64>(set) || !HasTable(box, kSoundBoxTable)) return kNotLoaded;
    const u32 count = Get<u32>(box + 0x10);
    const u64 lists = Get<u64>(box + 0x20);
    if (count < 1 || count > 64) return kNotLoaded;
    u8 one[16];
    for (u32 i = 0; i < count; ++i) if (!Read(Get<u64>(lists + i * 8ull), one)) return kNotLoaded;
    if (!Get<u64>(Exe() + addr::kSWwiseManagerPtr) || !Get<u64>(Exe() + addr::kSWwiseDriverPtr)) return "the game's sound is not ready";
    alignas(16) float place[4] = {};
    if (!Read(weapon + kUnitPlace, place, 3 * sizeof(float)) || !std::isfinite(place[0] + place[1] + place[2]))
        return "the place of the weapon is not known";

    // "This thing plays its sound number n here": the function takes nothing from the thing but its part for sounds, and the weapon's sounds sit in
    // the hunter's part for effects. So it gets a thing of one field that leads there.
    alignas(16) static u64 thing[2];
    thing[0] = box - kSoundBox;
    BeforeUse(Sound, now);
    const u8 played = Call<u8>(kPlaySound, reinterpret_cast<u64>(thing) - kUnitSounds, static_cast<const float*>(place), i32{kGlintSound});
    return played == 1 ? nullptr : "this weapon has no such sound";
}

// The game's functions for the sharpness and the skills use this part of the hunter without a look.
bool SkillsThere(u64 player) {
    const u64 skills = Get<u64>(player + kPlayerSkills);
    return skills && Get<u64>(skills + 8) == player;
}

float Polish(u64 player) { return Get<float>(Get<u64>(player + kPlayerSkills) + kPolishSeconds); }

// For how long a whetstone would start a skill now, in seconds, without the skill that prolongs items. 0 = no such skill
int SkillSeconds(u64 player) {
    if (!On(kStartSkills) || gPartOff[Skills][0]) return 0;
    float left;
    if (!SkillsThere(player) || !Read(Get<u64>(player + kPlayerSkills) + kPolishSeconds, left) || !std::isfinite(left)) return 0;
    const int seconds = Call<int>(kSkillTime, player);
    return seconds > 0 && seconds <= 3600 ? seconds : 0;
}

void StartSkills(u64 player, double now) {
    BeforeUse(Skills, now);
    Call<void>(kStartTheSkills, Get<u64>(player + kPlayerSkills));
    if (!(Polish(player) > 0)) PartOff(Skills, "the skill did not start");
}

// ---------- quest and place ----------
QuestWatch gQuest;
bool gFirstLook = true, gInQuest, gInField;              // gInQuest: in a quest, on an expedition or in the Guiding Lands
int gQuestId = -1, gStage = -1;
double gFieldFrom;
int gFills, gStarts;                                     // in this quest
// While the weapon stays put away, the skills are not started again without a sharpening before this time.
double gStartAgainAt;

struct Reason { char text[96]; int times; } gReasons[12];

void Count(const char* what) {           // for the line at the end of a quest
    if (!gDetail.load(std::memory_order_relaxed)) return;
    for (Reason& r : gReasons) {
        if (r.times && std::strcmp(r.text, what) != 0) continue;
        std::snprintf(r.text, sizeof r.text, "%s", what);
        ++r.times;
        return;
    }
}
void ClearCounts() { for (Reason& r : gReasons) r = {}; }

void Summary(const char* why) {
    char counts[900] = "";
    std::sort(std::begin(gReasons), std::end(gReasons), [](const Reason& a, const Reason& b) {
        return a.times && b.times ? std::strcmp(a.text, b.text) < 0 : a.times > b.times;
    });
    for (std::size_t i = 0, at = 0; i < std::size(gReasons) && gReasons[i].times && at < sizeof counts - 120; ++i)
        at += static_cast<std::size_t>(std::snprintf(counts + at, sizeof counts - at, " [not sharpened: %s]=%d", gReasons[i].text,
                                                     gReasons[i].times));
    Detail("SUMMARY %s, quest %d | sharpened %d times, skills started %d times | counts:%s", why, gQuestId, gFills, gStarts,
           *counts ? counts : " none");
    ClearCounts();
}

void BeginQuest(int id, const char* noticed = nullptr) {
    gQuestId = id;
    gInField = false;
    ClearCounts();
    gInQuest = true;
    if (noticed) Detail("QUEST %d start (%s)", id, noticed);
    else Detail("QUEST %d start", id);
    gFills = gStarts = 0;
    gStartAgainAt = 0;
}

void EndQuest(const char* why, double now) {
    if (!gInQuest) return;
    gInQuest = gInField = false;
    gFieldFrom = now + 10;
    Summary(Say("quest %s", why));
}

void WatchQuest(double now) {
    if (gFirstLook) {                    // a quest that runs already is told by no event
        gFirstLook = false;
        QuestState q;
        if (GetQuest(q) && q.state == addr::Quest::Running) BeginQuest(q.id, "it was running already");
    }
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        const char* const over = e == QuestEvent::Left ? "leave" : e == QuestEvent::Returned ? "return" : e == QuestEvent::Abandoned ? "abandon" :
                                 e == QuestEvent::Cancelled ? "cancel" : nullptr;
        if (e == QuestEvent::Entered) {
            EndQuest("a new quest started", now);
            BeginQuest(gQuest.id);
        } else if (over && !gInField) EndQuest(over, now);               // in the field without a quest it is only about one that was posted there
    }
}

// The number of the stage, -1 when it cannot be read. loaded = the hunter is there and the loading is over
int ReadStage(u64 player, bool& loaded) {
    loaded = false;
    const u64 area = Singleton(addr::kSMhAreaPtr);
    i32 stage, before, count;
    u8 change;
    if (!area || !Read(area + addr::Area::kStage, stage)) return -1;
    if (!player || !Read(area + addr::Area::kStageBefore, before) || before != stage || !Read(area + addr::Area::kChangePending, change) || change ||
        !Read(area + addr::Area::kAreaCount, count) || count < 1 || count > 8)
        return stage;
    for (int i = 0; i < count; ++i)
        if (!Get<u8>(Get<u64>(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8) + addr::Area::kAreaLoaded)) return stage;
    loaded = true;
    return stage;
}

// Expeditions and the Guiding Lands (109) are not quests: they are noticed by the number of the stage and count as a quest without a number. When a
// quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on an expedition.
bool IsField(int stage) { return stage >= 101 && stage <= 109; }

void StepField(double now, int stage, bool loaded) {
    if (stage != gStage) {
        if (gInField) EndQuest(Say("field left, stage %d -> %d", gStage, stage), now);
        gStage = stage;
        gFieldFrom = now;
    }
    if (gInQuest || !loaded || !IsField(stage) || now < gFieldFrom) return;
    BeginQuest(-1, Say("in the field without a quest, stage %d", stage));
    gInField = true;
}

// ---------- the sharpening ----------
double gNextLook, gNextTry;
u64 gSeenPlayer, gSeenWeapon;            // looked at last; also for the shine
double gWeaponSince, gAwaySince;         // since when the weapon is the same one, and put away
bool gDrawn = true;
int gSharpness = -1;                     // as seen last
char gSkipped[96];                       // why it was not sharpened, already in the log
double gCheckAt, gFilledAt;              // look again after a sharpening at this time, 0 = nothing to check
int gFilledTo, gFellBack;
bool gToldAway;                          // the skills were started without a sharpening since the weapon was put away
char gOffReason[256];                    // why the mod does nothing until the game is restarted

void TurnOff(const char* why) {
    if (gOffReason[0]) return;
    std::snprintf(gOffReason, sizeof gOffReason, "%s", why);
    if (gInQuest) Summary("turned off");
    StopWorking(gOffReason);
}

bool InUse(u64 thing) { return (Get<u8>(thing + kObjectState) & 0xE) != 0; }

// ---------- the shine: where the weapon is ----------
struct Vec { double x = 0, y = 0, z = 0; };
Vec operator+(const Vec& a, const Vec& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(const Vec& a, const Vec& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(const Vec& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double Length(const Vec& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
Vec Cross(const Vec& a, const Vec& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// The own directions of a thing in the world, one unit long, and its place.
struct Frame { Vec x, y, z, at; };
Vec Turned(const Vec& v, const Frame& f) { return f.x * v.x + f.y * v.y + f.z * v.z; }
Vec Placed(const Vec& v, const Frame& f) { return Turned(v, f) + f.at; }                 // from the thing's own directions into the world
Frame Then(const Frame& a, const Frame& b) { return {Turned(a.x, b), Turned(a.y, b), Turned(a.z, b), Placed(a.at, b)}; }
bool Back(const Frame& f, Frame& to) {               // the way from the world into the thing's own directions
    const Vec a = Cross(f.y, f.z), b = Cross(f.z, f.x), c = Cross(f.x, f.y);
    const double size = f.x.x * a.x + f.x.y * a.y + f.x.z * a.z;
    if (!(std::fabs(size) > 1e-6)) return false;     // no thing of three dimensions
    to = {{a.x / size, b.x / size, c.x / size}, {a.y / size, b.y / size, c.y / size}, {a.z / size, b.z / size, c.z / size}, {}};
    to.at = Turned(f.at, to) * -1;
    return true;
}

// The place and the turn of a joint in the world, as the game's own function exe+0x5A3650 finds it. Many weapons are drawn smaller on the back (0.8 or
// 0.9); the game takes the place of an effect in full cm all the same, so the size is taken out here.
bool Joint(u64 unit, int number, Frame& to) {
    u8 at;
    float m[4][4];
    if (number < 0 || number > 0x1FF || !Read(Get<u64>(unit + kUnitJoints) + static_cast<u64>(number), at) || at == 0xFF) return false;
    if (!Read(Get<u64>(unit + kUnitJointList) + at * kJointSize + kJointWorld, m)) return false;
    Vec* const rows[] = {&to.x, &to.y, &to.z};
    for (int i = 0; i < 3; ++i) {
        const Vec v{m[i][0], m[i][1], m[i][2]};
        const double length = Length(v);
        if (!(length > 0.1 && length < 10)) return false;
        *rows[i] = v * (1 / length);
    }
    to.at = {m[3][0], m[3][1], m[3][2]};
    Frame back;
    return std::isfinite(to.at.x + to.at.y + to.at.z) && Back(to, back);
}

// The way from the grip to the tip as the weapon itself sees it. Blades point along Z, a folded weapon in any direction.
Vec Tip(u64 weapon, int type) {
    constexpr double kUsual[kLastMelee + 1] = {160, 100, 90, 184, 128, 136, 225, 144, 185, 195, 156};       // cm, for a model without a joint at its tip
    constexpr double kShortest = 40, kLongest = 400;
    Frame grip, tip, back;
    if (Joint(weapon, kGripJoint, grip) && Joint(weapon, kTipJoint, tip) && Back(grip, back)) {
        const Vec way = Placed(tip.at, back);
        if (Length(way) >= kShortest && Length(way) <= kLongest) return way;
    }
    return {0, 0, kUsual[std::clamp(type, 0, kLastMelee)]};
}

// The other blade of the Dual Blades or the shield, as far as there is one. The scabbard of the Long Sword does not count.
u64 Second(u64 weapon, int type) {
    const u32 count = Get<u32>(weapon + kSecondCount);
    if ((type != 1 && type != 2 && type != 6 && type != 7 && type != 9) || count < 1 || count > 4) return 0;
    const u64 second = Get<u64>(weapon + kSeconds);
    Frame grip;
    return second && InUse(second) && Joint(second, kGripJoint, grip) ? second : 0;
}

int CarryingJoint(u64 weapon) {                      // the joint of the hunter's body that carries the weapon now, or -1
    i32 how, joint;
    if (!Read(weapon + kCarried, how)) return -1;
    if (how == 1) return kOneHand;
    if (how == 2) return kOtherHand;
    u64 line = Get<u64>(weapon + kOwnLine);
    if (!line) line = Get<u64>(Exe() + kCarryTable + static_cast<u64>(Get<i32>(weapon + kWeaponType)) * kCarrySize + kCarryLine);
    return how == 0 && Read(line, joint) ? joint : -1;
}

// The turn of a thing as the three angles of a request, in degrees (the game's order number 4: Z, then X, then Y).
Vec Angles(const Frame& f) {
    constexpr double kHalf = 3.14159265358979323846 / 2;
    const Vec a = std::fabs(f.z.y) < 0.9999 ? Vec{-std::asin(f.z.y), std::atan2(f.z.x, f.z.z), std::atan2(f.x.y, f.y.y)} :
                                              Vec{f.z.y > 0 ? -kHalf : kHalf, 0, std::atan2(-f.y.x, f.x.x)};
    return a * (90 / kHalf);
}

// Whether the game's list of lit things has the weapon. For Dual Blades that are put away as one folded thing the game lights up that thing
// (exe+0x211F620). Being in the list does not say how bright the light is.
bool LitUp(u64 weapon) {
    if (!weapon) return false;
    u64 folded = Get<i32>(weapon + kWeaponType) == 2 ? Get<u64>(weapon + kFolded) : 0;
    if (!folded || !InUse(folded)) folded = weapon;
    const u64 list = Get<u64>(Get<u64>(Exe() + addr::kSMhEffectPtr) + kSurfaceLights) + kLightList;
    for (int i = 0; i < kLightCount; ++i) {
        const u64 lit = Get<u64>(list + static_cast<u64>(i) * kLightSize);
        if (lit == weapon || lit == folded) return true;
    }
    return false;
}

// ---------- the shine: one glint ----------
struct Glint {                                       // hunter: it belongs to him and lights up the weapon. way: 0 = the grip, 1 = the tip
    double at = 0;
    bool hunter = false, second = false;
    double way = 0;
};
constexpr int kMostGlints = 6;
Glint gGlints[kMostGlints];
int gGlintNext, gGlintPlan;                          // the next one to be made; how many there are. The same = nothing is left to be made
char gGlintText[600];                                // those that were made, for the log
int gGlintsMade;
double gShineFrom, gShineTo;                         // the times of the first and the last one
bool gLitBefore;                                     // something else had lit up the weapon already

// null = done, otherwise why not
const char* MakeGlint(u64 player, u64 weapon, const Glint& glint, double now) {
    u64 effects, list;
    if (const char* bad = WeaponEffects(player, effects, list)) return bad;
    const u64 manager = Get<u64>(Exe() + addr::kSMhEffectPtr);
    if (!HasTable(manager, kEffectManagerTable) || Get<u64>(Get<u64>(manager) + 0xF8) != Exe() + kMakeEffect)
        return "the game's effects are not ready";
    const u64 entry = Call<u64>(kFindEffectOf, list, u32{kGlintNumber}, 0u);
    if (!entry) return "this weapon has no glint";
    // only an effect that plays once and ends by itself: nobody would end another one
    i32 repeats;
    if (Get<i32>(entry + kEntryKind) != kKindByNumber || !Read(entry + kEntryRepeats, repeats) || repeats != 0) return "the glint is not as expected";

    const int type = Get<i32>(weapon + kWeaponType);
    u64 unit = glint.second ? Second(weapon, type) : weapon;
    Frame grip;
    if (!unit || !Joint(unit, kGripJoint, grip)) return "the weapon has no joint at its grip";
    const Vec way = Tip(unit, type) * glint.way;
    const u32 parts = Get<u32>(entry + kEntryParts);                     // which streak it has: how far ahead of its own place it begins, along the blade
    Vec place = way - Vec{0, 0, parts & 5 ? 80.0 : parts & 2 ? 50.0 : 0.0}, turn;
    int joint = kGripJoint;
    if (glint.hunter) {
        joint = CarryingJoint(weapon);
        Frame body, back;
        if (!Joint(player, joint, body) || !Back(body, back)) return Say("the hunter has no joint %d that carries the weapon", joint);
        const Frame seen = Then(grip, back);
        place = Placed(place, seen);
        turn = Angles(seen);
        unit = player;
    }
    float at[3] = {static_cast<float>(place.x), static_cast<float>(place.y), static_cast<float>(place.z)};
    const float turned[3] = {static_cast<float>(turn.x), static_cast<float>(turn.y), static_cast<float>(turn.z)};
    if (at[0] == 0 && at[1] == 0 && at[2] == 0) at[2] = 0.01f;           // for the game exactly 0 means "the place in the entry", which is made for the hand

    alignas(16) static u8 request[kRequestSize];         // the game only reads it
    std::memset(request, 0, sizeof request);
    const auto put = [](u64 to, const auto& value) { std::memcpy(request + to, &value, sizeof value); };
    Call<u64>(kInitEffect, reinterpret_cast<u64>(request));
    put(0, Exe() + kRequestTable);
    put(kRequestPlace, at);
    put(kRequestTurn, turned);
    put(kRequestFlags, kTurnInDegrees);
    put(kRequestJoint, joint);
    put(kRequestLine, std::max(Get<i32>(effects + kEffectLine), Get<i32>(unit + kUnitLine) + 1));        // moved after the thing it belongs to
    put(kRequestUnit, unit);
    put(kRequestGroup, Get<i32>(effects + kEffectGroup));
    put(kRequestScale, 1.0f);                            // its list of sounds stays empty: the sound is asked for on its own
    BeforeUse(Shine, now);
    // The last one is the thing whose place the game would work out anew first. The game often gives none, and here the places of the last frame are
    // right: they are the ones that were read above.
    if (!Call<u64>(kMakeEffect, manager, Exe() + kEffectInfo, list, entry, reinterpret_cast<u64>(request), u64{0})) return "the game did not make it";
    gShineTo = now;
    const std::size_t n = std::strlen(gGlintText);
    std::snprintf(gGlintText + n, sizeof gGlintText - n, "%s%s joint %d, %s cm from the grip, size %s", gGlintsMade++ ? "; " : "",
                  glint.hunter ? "hunter" : glint.second ? "second" : "weapon", joint, Short(std::nearbyint(Length(way))),
                  Short(std::nearbyint(static_cast<double>(Get<float>(entry + kEntrySize)) * 100) / 100));
    return nullptr;
}

// ---------- the shine: what is made, and when ----------
void TellShine(const char* why) {                    // why: it was stopped, or null
    Detail("SHINE %d of %d glints in %s s%s%s: %s. The game lights up the weapon: %s (before: %s)", gGlintsMade, gGlintPlan, Short(gShineTo - gShineFrom),
           why ? ", stopped: " : "", why ? why : "", gGlintText, LitUp(gSeenWeapon) ? "yes" : "no", gLitBefore ? "yes" : "no");
}

// The glints that have not been made yet are dropped. Those that were made end by themselves.
void StopShine(const char* why) {
    if (gGlintNext == gGlintPlan) return;
    gGlintNext = gGlintPlan;
    TellShine(why);
}

// A look comes every 0.05 seconds: one glint at each second look, those of the second thing in between.
void PlanShine(u64 weapon, double now) {
    constexpr double kStep = 0.09, kSecondStep = 0.045, kLongBlade = 150;
    constexpr double kShort[] = {0.25, 0.6, 0.95}, kLong[] = {0.2, 0.45, 0.7, 0.95}, kOther[] = {0.25, 0.95}, kShield[] = {0};
    const int type = Get<i32>(weapon + kWeaponType);
    gGlintNext = gGlintPlan = 0;
    const auto add = [&](const auto& ways, double from, bool second) {
        for (int i = 0; const double way : ways) {
            gGlints[gGlintPlan++] = {from + i * kStep, !second && i == 0, second, way};
            ++i;
        }
    };
    if (Length(Tip(weapon, type)) < kLongBlade) add(kShort, now, false);
    else add(kLong, now, false);
    if (Second(weapon, type)) {
        if (type == 2) add(kOther, now + kSecondStep, true);
        else add(kShield, now + kSecondStep, true);
    }
    std::sort(gGlints, gGlints + gGlintPlan, [](const Glint& a, const Glint& b) { return a.at < b.at; });
}

// Makes the first glint of a finished whetstone and plans the others. null = done, otherwise why not
const char* StartShine(u64 player, u64 weapon, double now) {
    StopShine("the next one begins");
    if (gPartOff[Shine][0]) return gPartOff[Shine];
    PlanShine(weapon, now);
    gGlintText[0] = 0;
    gGlintsMade = 0;
    gShineFrom = gShineTo = now;
    gLitBefore = LitUp(weapon);
    const char* const bad = MakeGlint(player, weapon, gGlints[gGlintNext++], now);
    if (bad) gGlintNext = gGlintPlan;
    return bad;
}

// The next glint when its time has come. Called at every look while the weapon stays put away.
void StepShine(u64 player, u64 weapon, double now) {
    constexpr double kTooLate = 0.3;
    if (gGlintNext == gGlintPlan || now < gGlints[gGlintNext].at) return;
    bool loaded;
    ReadStage(player, loaded);
    const char* bad = !On(kShine) ? "it was switched off" : !loaded ? "the stage is loading" : now - gGlints[gGlintNext].at > kTooLate ? "the game stood still" : nullptr;
    if (!bad) bad = MakeGlint(player, weapon, gGlints[gGlintNext], now);
    if (bad) return StopShine(bad);
    if (++gGlintNext == gGlintPlan) TellShine(nullptr);
}

// ---------- the sharpening itself ----------
// The own hunter and the melee weapon he carries, both in use right now and belonging together.
bool Current(u64& player, u64& weapon) {
    player = MainPlayer();
    if (!player || !InUse(player)) return false;
    weapon = Get<u64>(player + kPlayerWeapon);
    i32 type;
    return weapon && InUse(weapon) && Get<u64>(weapon + kWeaponOwner) == player && Read(weapon + kWeaponType, type) && type >= 0 &&
           type <= kLastMelee;
}

const char* ActionText(u64 player) { return Say("action %d:%d", Get<i32>(player + kPlayerAction), Get<i32>(player + kPlayerAction + 4)); }
const char* ColourName(int colour) {
    constexpr const char* kNames[] = {"red", "orange", "yellow", "green", "blue", "white", "purple"};
    return colour >= 0 && colour <= 6 ? kNames[colour] : Say("%d", colour);
}

// Sharpens if there is something to do. Gives why not when something stands against it, otherwise null.
const char* Sharpen(u64 player, u64 weapon, int before, double now) {
    bool loaded;
    ReadStage(player, loaded);
    if (!loaded) return "the stage is still loading";
    if (!(Get<float>(Get<u64>(player + kPlayerHealth) + kHealthNow) > 0)) {
        gStartAgainAt = 0;                               // a faint clears the timer of the skill: start it at the camp
        return "no health";
    }
    if (Get<u32>(player + kPlayerFlags) & kKeptSharp) return "the game keeps it sharp by itself";
    if (!SkillsThere(player)) return "the skills of the hunter are not there yet";
    const int highest = Call<int>(kHighest, weapon);
    if (highest < kLowestMaximum || highest > kHighestMaximum || before < 0 || before > highest)
        return Say("numbers not as expected, highest %d", highest);
    const int colour = Call<int>(kColourOf, weapon, before), best = Call<int>(kColourOf, weapon, highest);
    const bool dull = before < highest && (!On(kOnlyColor) || colour < best);
    // A skill that a whetstone starts is over: a hunter would take the whetstone again, also with a sharp blade.
    const float polish = Polish(player);
    const int seconds = SkillSeconds(player);
    const bool over = seconds > 0 && !(polish > 0) && now >= gStartAgainAt;
    if (!dull && !over) return nullptr;
    if (On(kKeepDull) && Call<u8>(kWantsDull, player)) return "a skill wants a dull blade";
    // As long as the weapon stays put away, only the first start without a sharpening is told: no sound every minute on a long way.
    const bool tell = dull || !gToldAway;
    const auto comes = [](Part part, int which) { return On(which) && !gPartOff[part][0] && !Noted(part); };
    if (((seconds > 0 && !Noted(Skills)) || (tell && (comes(Sound, kSound) || comes(Shine, kShine)))) && FileComes())
        return "the settings file is being made anew";
    gNextTry = now + 1;
    int after = before;
    if (before < highest) {
        Call<void>(kFill, weapon);
        after = Get<i32>(weapon + kSharpness);
        if (after != highest) {
            TurnOff(Say("the sharpness is %d after the sharpening, not %d", after, highest));
            return nullptr;
        }
        gSharpness = gFilledTo = after;
        gFilledAt = now;
        gCheckAt = now + 1;
        ++gFills;
    }
    if (seconds > 0) {
        StartSkills(player, now);
        gStartAgainAt = now + std::max(5.0, seconds / 2.0);              // should something end it at once, it is not started over and over
        ++gStarts;
    }
    const char *sound = tell ? "off" : "not again", *shine = sound;
    const auto done = [](const char* bad, const char* good) { return bad ? bad : good; };
    if (!dull) gToldAway = true;
    if (tell && On(kSound)) sound = done(PlaySound(player, weapon, now), "played");
    if (tell && On(kShine)) shine = done(StartShine(player, weapon, now), "made");
    Detail("%s %d -> %d of %d, colour %s -> %s, %s s after it was put away, %s, skill of %d s: %s -> %s s, sound: %s, shine: %s, weapon type %d",
           after > before ? "SHARPENED" : "SKILL AGAIN", before, after, highest, ColourName(colour), ColourName(Call<int>(kColourOf, weapon, after)),
           Short(now - gAwaySince), ActionText(player), seconds, Short(static_cast<double>(polish)), Short(static_cast<double>(Polish(player))),
           sound, shine, Get<i32>(weapon + kWeaponType));
    if (tell && On(kMessage)) Detail("message%s: Sharpened", ChatMessage("Sharpened") ? "" : " NOT shown");
    if (gFills == 1 && after > before) Log("sharpened for the first time: %d -> %d", before, after);
    return nullptr;
}

// Does the sharpness stay? Says nothing when the weapon was out in between (it may have hit something) or when its maximum is lower now (a skill or
// another weapon). When it falls back three times in a row, something else works against this mod.
void CheckLater(u64 player, u64 weapon, int sharpness) {
    gCheckAt = 0;
    if (gDrawn || gAwaySince > gFilledAt || !SkillsThere(player) || Call<int>(kHighest, weapon) < gFilledTo) return;
    const bool fell = sharpness < gFilledTo;
    Detail("one second later: %d%s", sharpness, fell ? Say(", it was %d", gFilledTo) : "");
    gFellBack = fell ? gFellBack + 1 : 0;
    if (gFellBack >= 3) TurnOff("the sharpness keeps falling again without a hit");
}

void Look(double now) {
    if (now < gNextLook) return;
    gNextLook = now + 0.05;
    if (gPassAt != 0 && now >= gPassAt) FirstUsesOver();
    u64 player, weapon;
    if (!On(kEnabled) || !gInQuest || !Current(player, weapon)) {
        StopShine("no weapon in a quest");
        gSeenPlayer = gSeenWeapon = 0;
        gCheckAt = 0;
        return;
    }
    if (player != gSeenPlayer || weapon != gSeenWeapon) {
        StopShine("another weapon or hunter");
        gSeenPlayer = player;
        gSeenWeapon = weapon;
        gWeaponSince = gAwaySince = now;
        gDrawn = true;                                   // looked at anew below
        gSharpness = -1;
        gSkipped[0] = 0;
        gCheckAt = 0;
        gToldAway = false;
    }
    u8 drawn;
    i32 sharpness;
    if (!Read(player + kPlayerDrawn, drawn) || !Read(weapon + kSharpness, sharpness)) return;
    if (gSharpness >= 0 && sharpness > gSharpness) Detail("ROSE without this mod: %d -> %d, %s", gSharpness, sharpness, ActionText(player));
    gSharpness = sharpness;
    if ((drawn != 0) != gDrawn) {
        gDrawn = drawn != 0;
        gAwaySince = now;
        gSkipped[0] = 0;
        gToldAway = false;
        gStartAgainAt = 0;                               // also after a new hunter or weapon, see gDrawn above
        if (gDrawn) StopShine("the weapon was drawn");
        Detail("%s sharpness %d, %s", gDrawn ? "DRAWN" : "AWAY", sharpness, ActionText(player));
    }
    StepShine(player, weapon, now);
    if (gCheckAt != 0 && now >= gCheckAt) CheckLater(player, weapon, sharpness);
    if (gDrawn || now < gNextTry || now - gAwaySince < static_cast<double>(gSettings[kDelay].F()) || now - gWeaponSince < 1) return;
    gNextTry = now + 0.25;
    const char* const why = Sharpen(player, weapon, sharpness, now);
    if (!why || !std::strcmp(why, gSkipped)) return;
    std::snprintf(gSkipped, sizeof gSkipped, "%s", why);
    Count(why);
    Detail("NOT sharpened (%s): sharpness %d", why, sharpness);
}

// ---------- every frame ----------
void Tick() {
    static double nextPlace;
    static bool wasEnabled = true;
    const double now = Seconds();
    WatchQuest(now);
    if (now >= nextPlace) {
        nextPlace = now + 0.25;
        bool loaded;
        const int stage = ReadStage(MainPlayer(), loaded);
        StepField(now, stage, loaded);
        if (On(kEnabled) != wasEnabled) {
            wasEnabled = On(kEnabled);
            Detail("the mod was turned %s", wasEnabled ? "on" : "off");
            if (!wasEnabled) {
                StopShine("the mod was turned off");
                FirstUsesOver();
            }
        }
    }
    Look(now);
}

// The mod has turned itself off: a first use just before that still gets its two seconds. No more glints.
void OffTick() {
    StopShine("the mod has stopped");
    if (gPassAt != 0 && Seconds() >= gPassAt) FirstUsesOver();
}

bool Start() {
    if (!ReadNotes()) {
        TurnOff("its settings file cannot be read (it is left as it is)");
        return false;
    }
    for (const Code& c : kNeeded)
        if (const char* bad = Problem(c)) {
            TurnOff(bad);
            return false;
        }
    StartParts();
    return true;
}

// The C# version is here now: nothing in the game has to be put back, only the note in the ini file.
void Stop() {
    StopShine("the plugin is unloaded");
    FirstUsesOver();
    Summary("unload");
}

// The lines in the menu. The page itself says it when the mod is switched off.
void State(char* to, int size, bool ja) {
    int n = 0;
    to[0] = 0;
    const auto add = [&]<class... A>(const char* format, A... a) {
        if (n >= 0 && n < size - 1) n += std::snprintf(to + n, static_cast<std::size_t>(size - n), format, a...);
    };
    if (gOffReason[0]) {
        add("%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", gOffReason);
        return;
    }
    if (On(kEnabled) && !gInQuest) add("%s", ja ? "クエスト、探索、導きの地で働きます。" : "Works in quests, on expeditions and in the Guiding Lands.");
    else if (On(kEnabled)) add(ja ? "このクエストで %d 回研ぎました。" : "Sharpened %d times in this quest.", gFills);
    constexpr const char* kJapanese[kParts] = {"研ぐと始まるスキル", "研いだ音", "武器の輝き"};
    for (int part = 0; part < kParts; ++part)
        if (gPartOff[part][0])
            add("%s%s%s", n ? "\n" : "", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ",
                ja ? kJapanese[part] : kPartNames[part]);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Put your weapon away for a moment and it is sharpened, with the sound and the shine of a whetstone.",
    .aboutJa = "武器をしまって少しすると、砥石を使わずに研ぎ終わります。研いだ音と輝きも出ます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .offTick = OffTick, .changedWhileOff = true};
