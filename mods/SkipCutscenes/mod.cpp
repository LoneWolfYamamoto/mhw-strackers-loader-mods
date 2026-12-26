// Skip Unskippable Cutscenes (SkipCutscenes), the version for Stracker's Loader.
//
// Cutscenes. The game runs one "step" function per frame while a cutscene plays (exe+0x1A85840). The hook lets the game do its step first, then
// asks the game itself whether the player can skip this scene anyway; if so, nothing is done at all. Otherwise, when the game's own skip button
// was pressed and all the rules below allow it, the mod does this once:
//   1. it sets the play position of the scene to one second before its end, as the game does when it skips a small scene of its own (in a few
//      scenes this takes some steps, see Stops),
//   2. it calls the sound part of the game's own skip (not in three scenes, see kNoSkipSound),
//   3. it fades out the voices, the effects and the music of the scene that still play.
// The game plays the last second, ends the scene and cleans up by itself, as if the scene had been watched. So the hunter and the monsters stand
// where the scene leaves them, and the story goes on. No scene is ended in the middle: that would leave out the last sounds, the end positions
// and the brightness of the picture. A press that comes too early is kept until the scene is loaded.
// Two things are done differently: the staff rolls are left in the way the game has for it (a mark on the cutscene player), and at the start of
// quest 301 the cart of the quest is moved forward together with the scene.
//
// Guided walks and conversations. The game multiplies the time of every frame with one number (normally 1), which nothing in the game changes.
// While the fast forward is on, the mod raises it and lowers the longest step of one frame, and puts both back in the first frame in which it is
// over. A spoken line that was on the screen for its normal time is cut with the game's own function, and the pages of a conversation turn by
// themselves. Questions are never answered, and nothing is fast while one waits, while a monster is after the hunter or with other hunters.
// In a guided walk the quest script marks the hunter with "must walk" in every frame; the mod takes the mark away right after the script.
//
// The game code that is used is compared first. When something is different, only the part that needs it stays off.
#include "../../base/lwy_game.h"
#include "../../base/lwy_pad.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// Everything below that is not constant is used under this lock: the game may call a hooked function from another thread. The game's hooked
// functions themselves are always called without it.
SRWLOCK gLock = SRWLOCK_INIT;
struct Locked {
    Locked() { AcquireSRWLockExclusive(&gLock); }
    ~Locked() { ReleaseSRWLockExclusive(&gLock); }
};

// ---------- notes for the log ----------
// The hooks do not write to the file. Their lines wait here for the next tick.
struct Note { bool always; char text[420]; } gNotes[48];
int gNoteCount, gNotesLost;

__attribute__((format(printf, 2, 0))) void AddNote(bool always, const char* format, va_list args) {
    if (gNoteCount == static_cast<int>(std::size(gNotes))) {
        ++gNotesLost;
        return;
    }
    Note& n = gNotes[gNoteCount++];
    n.always = always;
    std::vsnprintf(n.text, sizeof n.text, format, args);
}
__attribute__((format(printf, 1, 2))) void Tell(const char* format, ...) {          // always in the log
    va_list args;
    va_start(args, format);
    AddNote(true, format, args);
    va_end(args);
}
__attribute__((format(printf, 1, 2))) void Write(const char* format, ...) {         // only with WriteLog=1
    if (!gDetail.load(std::memory_order_relaxed)) return;
    va_list args;
    va_start(args, format);
    AddNote(false, format, args);
    va_end(args);
}
void WriteNotes() {
    for (int i = 0; i < gNoteCount; ++i) gNotes[i].always ? Log("%s", gNotes[i].text) : Detail("%s", gNotes[i].text);
    if (gNotesLost) Log("%d more lines had no room", gNotesLost);
    gNoteCount = gNotesLost = 0;
}

// Milliseconds. Never small: 0 means "never" in many places, and "long ago" must be possible right after the start.
i64 Now() { return 1000000 + static_cast<i64>(Seconds() * 1000 + 0.5); }

// ---------- settings ----------
char gDemoText[1024], gQuestText[1024], gKeyText[256] = "LeftShift", gPadText[256] = "R1";
char gFastEn[200] = "Fast forward, on/off with Shift / R1", gFastJa[200] = "早送り。押すたびにオン・オフ：Shift / R1";
void StateLine(char* to, int size, bool ja);
void LastLine(char* to, int size, bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = StateLine},
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "AutoSkip", .value = 0, .en = "Skip without the button", .ja = "ボタンなしで飛ばす",
     .helpEn = "Skips as soon as it can. Cutscenes the game itself lets you skip still need the button.",
     .helpJa = "飛ばせるようになったら、すぐ飛ばします。ゲームでも飛ばせるムービーは、いつもどおりボタンで飛ばします。"},
    {.section = "Settings", .key = "ShowHint", .value = 1, .en = "Show a hint", .ja = "案内を出す",
     .helpEn = "A small line on the screen while a cutscene can be skipped.", .helpJa = "ムービーを飛ばせる間、画面に小さく出します。"},

    {.section = "Walks", .key = "Walks", .kind = Kind::Heading, .en = "Guided walks and conversations", .ja = "案内で歩く場面と会話"},
    {.section = "Walks", .key = "FastForward", .value = 1, .en = gFastEn, .ja = gFastJa,
     .helpEn = "Press the button briefly in a guided walk or a conversation. It stays on for the next ones until you press again in such a scene. "
               "The whole game runs faster and the lines go on by themselves. Questions are not answered. Off while other hunters are in the quest.",
     .helpJa = "案内で歩く場面や会話で、ボタンを短く押します。そういう場面でもう一度押すまで、オンのままです。ゲーム全体を速くし、"
               "セリフも自動で進めます。質問には答えません。ほかのハンターがいるクエストでは働きません。"},
    {.section = "Walks", .key = "FastForwardSpeed", .kind = Kind::Float, .value = 3, .low = 2, .high = 5, .step = 0.5, .en = "Speed", .ja = "速さ",
     .helpEn = "Less when the game runs at a low frame rate: at most x3 at 60 fps, x1.5 at 30 fps.",
     .helpJa = "フレームレートが低いと遅くなります（60 fps で 3 倍、30 fps で 1.5 倍まで）。", .formatEn = "x%.1f", .formatJa = "x%.1f",
     .defaultEn = "x3", .defaultJa = "x3"},
    {.section = "Walks", .key = "FastForwardKeys", .kind = Kind::Text, .flags = kIniOnly | kReset, .en = "Keys for the fast forward", .ja = "早送りのキー",
     .helpEn = "One or more, e.g. LeftShift, LeftControl, Tab, F", .text = gKeyText, .textSize = sizeof gKeyText},
    {.section = "Walks", .key = "FastForwardButtons", .kind = Kind::Text, .flags = kIniOnly | kReset, .en = "Controller buttons for the fast forward",
     .ja = "早送りのボタン", .helpEn = "R1, R2, L1, L2, R3, L3, Up, Down, Left, Right, Triangle, Circle, Cross, Square, Share, Options",
     .text = gPadText, .textSize = sizeof gPadText},
    {.section = "Walks", .key = "RunInWalks", .value = 1, .en = "Run in guided walks", .ja = "歩かされる場面でも走れる",
     .helpEn = "The guide still walks, so you may have to wait for them.", .helpJa = "案内役は歩いたままなので、待つことがあります。"},

    // frames in the ini file as in the SharpPluginLoader version, seconds in the menu
    {.section = "Advanced", .key = "MinFrames", .kind = Kind::Int, .flags = kIniOnly, .value = 120, .low = 120, .high = 1200,
     .en = "Earliest skip", .ja = "飛ばせるまでの時間", .helpEn = "A cutscene must have played this many frames before it is skipped, 60 = 1 second."},
    {.section = "Advanced", .key = "EarliestSkip", .kind = Kind::Float, .flags = kMenuOnly | kAdvanced, .value = 2, .low = 2, .high = 20, .step = 0.5,
     .en = "Earliest skip", .ja = "飛ばせるまでの時間", .helpEn = "Raise it when a skip causes trouble.",
     .helpJa = "飛ばして困ったことが起きるときに増やします。", .formatEn = "%.1f s", .formatJa = "%.1f 秒"},
    {.section = "Advanced", .key = "FatalisMinFrames", .kind = Kind::Int, .flags = kIniOnly, .value = 480, .low = 120, .high = 1200,
     .en = "Earliest skip, Fatalis", .ja = "飛ばせるまで：ミラボレアス",
     .helpEn = "The same for the quests The Black Dragon and Dawn's Triumph. The larger of the two numbers counts there."},
    {.section = "Advanced", .key = "EarliestSkipFatalis", .kind = Kind::Float, .flags = kMenuOnly | kAdvanced, .value = 8, .low = 2, .high = 20,
     .step = 0.5, .en = "Earliest skip, Fatalis", .ja = "飛ばせるまで：ミラボレアス",
     .helpEn = "For the two Fatalis quests. The longer of the two times counts there.",
     .helpJa = "ミラボレアスの 2 つのクエストで使います。2 つのうち長いほうが効きます。", .formatEn = "%.1f s", .formatJa = "%.1f 秒"},
    {.section = "Advanced", .key = "BlockedDemoIds", .kind = Kind::Text, .flags = kAdvanced, .en = "Cutscenes never skipped",
     .ja = "飛ばさないムービーの番号", .helpEn = "Add the number of a cutscene that causes trouble. Empty at first.",
     .helpJa = "困ったことが起きるムービーの番号を足します。初めは空です。", .text = gDemoText, .textSize = sizeof gDemoText,
     .iniHelp = "Numbers of cutscenes that cause trouble, with commas between them. At most about 1,000 letters. Empty at first."},
    {.section = "Advanced", .key = "BlockedQuestIds", .kind = Kind::Text, .flags = kAdvanced, .en = "Quests without skipping",
     .ja = "ムービーを飛ばさないクエストの番号", .helpEn = "In these quests no cutscene is skipped. Empty at first.",
     .helpJa = "これらのクエストでは、ムービーを飛ばしません。初めは空です。", .text = gQuestText, .textSize = sizeof gQuestText,
     .iniHelp = "In these quests no cutscene is skipped. Numbers with commas between them, at most about 1,000 letters. Empty at first."},
    {.section = "Advanced", .key = "LastCutscene", .kind = Kind::Status, .flags = kAdvanced, .status = LastLine},
};
enum {
    kState, kEnabled, kAutoSkip, kShowHint, kWalksHeading, kFastForward, kSpeed, kKeys, kButtons, kRun,
    kMinFrames, kMinSlider, kLongFrames, kLongSlider, kDemoIds, kQuestIds, kLast, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

struct Config {
    bool enabled = true, autoSkip = false, showHint = true, fastForward = true, run = true;
    float speed = 3;
    int minFrames = 120, longFrames = 480;
} gConfig;

// numbers from 1 to 99999, sorted
struct Ids {
    static constexpr int kMost = 300;
    int count = 0;
    i32 id[kMost];
    char read[1024] = "", ignored[96] = "";      // the text as it was read last; what was not a number in it
    bool Has(int v) const { return std::binary_search(id, id + count, v); }
} gDemoIds, gQuestIds;

void ReadIds(Setting& s, Ids& list) {
    if (!std::strcmp(list.read, s.text)) return;
    list.count = 0;
    list.ignored[0] = 0;
    const bool cut = s.cut;                      // the line in the ini file is longer: the end may be a part of a number, and the file stays as it is
    int bad = 0;
    for (const char* p = s.text; *(p += std::strspn(p, ", ;\t\r\n"));) {
        const std::size_t n = std::strcspn(p, ", ;\t\r\n"), digits = std::strspn(p, "0123456789");
        if (cut && !p[n]) break;
        const unsigned long v = digits == n ? std::strtoul(p, nullptr, 10) : 0;
        if (v >= 1 && v <= 99999) {
            const i32 one = static_cast<i32>(v);
            i32* at = std::lower_bound(list.id, list.id + list.count, one);
            if ((at == list.id + list.count || *at != one) && list.count < Ids::kMost) {
                std::memmove(at + 1, at, static_cast<std::size_t>(list.id + list.count - at) * sizeof *at);
                *at = one;
                ++list.count;
            }
        } else if (++bad <= 5) {
            const std::size_t have = std::strlen(list.ignored);
            const int shown = static_cast<int>(std::min<std::size_t>(n, 16));
            std::snprintf(list.ignored + have, sizeof list.ignored - have, "%s%.*s", have ? " " : "", shown, p);
        }
        p += n;
    }
    if (bad) Log("%s: not a number from 1 to 99999, ignored: %s", s.key, list.ignored);
    // the numbers in order, as the SharpPluginLoader version writes them
    char text[Ids::kMost * 7 + 1] = "";
    int n = 0;
    for (int i = 0; i < list.count; ++i)
        n += std::snprintf(text + n, sizeof text - static_cast<std::size_t>(n), i ? ", %d" : "%d", static_cast<int>(list.id[i]));
    if (!cut && static_cast<u32>(n) < s.textSize && std::strcmp(s.text, text) != 0) {
        std::snprintf(s.text, s.textSize, "%s", text);
        SettingChanged();
    }
    std::snprintf(list.read, sizeof list.read, "%s", s.text);
}

// ---------- the button of the fast forward ----------
struct Buttons {
    bool known = false;
    int keys[16], keyCount = 0;
    u32 pad = 0;
    char text[160] = "Shift / R1", bad[120] = "", keysRead[256] = "", padRead[256] = "";
} gButtons;

void ReadButtons() {
    Buttons& b = gButtons;
    if (b.known && !std::strcmp(b.keysRead, gKeyText) && !std::strcmp(b.padRead, gPadText)) return;
    std::snprintf(b.keysRead, sizeof b.keysRead, "%s", gKeyText);
    std::snprintf(b.padRead, sizeof b.padRead, "%s", gPadText);
    b.known = true;
    b.keyCount = 0;
    b.pad = 0;
    b.text[0] = b.bad[0] = 0;
    char shown[32][32];
    int shownCount = 0;
    for (const char* list : {gKeyText, gPadText})
        for (const char* p = list; *(p += std::strspn(p, " ,;\t"));) {
            const std::size_t n = std::strcspn(p, ",;");
            char name[32];
            std::snprintf(name, sizeof name, "%.*s", static_cast<int>(std::min<std::size_t>(n, 31)), p);
            for (std::size_t e = std::strlen(name); e && (name[e - 1] == ' ' || name[e - 1] == '\t');) name[--e] = 0;
            p += n;
            bool known;
            if (list == gKeyText) {
                const int key = KeyFromSplName(name);
                known = key != 0;
                if (!known) Log("\"%s\" is not the name of a key", name);
                else if (b.keyCount < static_cast<int>(std::size(b.keys))) b.keys[b.keyCount++] = key;
            } else {
                const u32 bit = PadFromNames(name);
                known = bit != 0;
                b.pad |= bit;
            }
            if (!known) std::snprintf(b.bad + std::strlen(b.bad), sizeof b.bad - std::strlen(b.bad), "%s%s", b.bad[0] ? ", " : "", name);
            const char* nice = name;
            if (!_stricmp(name, "LeftShift")) nice = "Shift";
            if (!_stricmp(name, "LeftControl")) nice = "Ctrl";
            if (!_stricmp(name, "LeftAlt")) nice = "Alt";
            bool twice = shownCount == static_cast<int>(std::size(shown));
            for (int i = 0; i < shownCount; ++i) twice |= !std::strcmp(shown[i], nice);
            if (twice) continue;
            std::snprintf(shown[shownCount++], sizeof shown[0], "%s", nice);
            std::snprintf(b.text + std::strlen(b.text), sizeof b.text - std::strlen(b.text), "%s%s", b.text[0] ? " / " : "", nice);
        }
    if (!b.text[0]) std::snprintf(b.text, sizeof b.text, "-");
    std::snprintf(gFastEn, sizeof gFastEn, "Fast forward, on/off with %s", b.text);
    std::snprintf(gFastJa, sizeof gFastJa, "早送り。押すたびにオン・オフ：%s", b.text);
}

bool ButtonDown() {
    for (int i = 0; i < gButtons.keyCount; ++i) if (KeyDown(gButtons.keys[i])) return true;
    return gButtons.pad && PadDown(gButtons.pad);
}

// The menu shows seconds in steps of a half, the ini file has frames.
void KeepSlider(int frames, int slider, double& shown) {
    Setting &f = gSettings[frames], &s = gSettings[slider];
    if (s.value != shown) {
        f.value = std::clamp(std::nearbyint(s.value * 2) * 30, f.low, f.high);
        SettingChanged();
    }
    s.value = shown = f.value / 60;
}

void Changed() {
    Locked lock;
    static double minShown = 2, longShown = 8;
    KeepSlider(kMinFrames, kMinSlider, minShown);
    KeepSlider(kLongFrames, kLongSlider, longShown);
    Setting& speed = gSettings[kSpeed];
    if (const double half = std::nearbyint(speed.value * 2) / 2; half != speed.value) {
        speed.value = half;
        SettingChanged();
    }
    ReadIds(gSettings[kDemoIds], gDemoIds);
    ReadIds(gSettings[kQuestIds], gQuestIds);
    ReadButtons();
    gConfig = {gSettings[kEnabled].On(), gSettings[kAutoSkip].On(), gSettings[kShowHint].On(), gSettings[kFastForward].On(), gSettings[kRun].On(),
               speed.F(), gSettings[kMinFrames].I(), gSettings[kLongFrames].I()};
}

// ---------- the game's code ----------
constexpr u64 kExeSize = 0x55D3000;
constexpr u64 kStep = 0x1A85840;                 // void(cutscene player): the step of a playing cutscene
constexpr u64 kGameSkips = 0x1A838C0;            // bool(cutscene player): can the player skip this scene?
constexpr u64 kSceneNumber = 0x1A83700;          // int(cutscene player), -1 = none
constexpr u64 kFindScene = 0x1A83680;
constexpr u64 kSkipSound = 0x1B1EB50;            // void(sound object, int cutscene): the sound part of the game's own skip
constexpr u64 kStopSound = 0x230F0F0;            // void(sound object, owner, uint sound, float fade in ms): the newest sound with this id
constexpr u64 kCommandPressed = 0x18BCDC0;       // bool(uint command): pressed on this frame
constexpr u64 kLeaveRoll = 0x1A8A170;            // void(cutscene player): the game's request to leave a staff roll; stops all sounds
constexpr u64 kPromptButton = 0x1A83C60;         // bool(): was a button pressed that opens the game's "hold to skip"?
constexpr u64 kStartMotion = 0x237B440;          // void(motions of a model, uint motion, float blend, float start, float speed, ulong options)
constexpr u64 kScript = 0xB5BED0;                // void(script, float seconds): the script part of the hunter; the seconds drive its timers
constexpr u64 kOwnHunter = 0x1B42010;            // unit(hunters)
constexpr u64 kClearMark = 0x1F5E860;            // void(hunter, uint mark)
constexpr u64 kStopVoice = 0x1B1B960;            // void(voices, uint slot, float fade in ms)

constexpr u64 kPlayer = addr::kSEventDemoPtr, kQuest = addr::kSQuestPtr, kArea = addr::kSMhAreaPtr, kSave = addr::kSUserDataPtr;
constexpr u64 kGui = addr::kSMhGUIPtr, kSounds = addr::kSMhWwiseManagerPtr, kMusic = addr::kSWwiseBgmManagerPtr, kTextures = addr::kSMhResourcePtr;
constexpr u64 kPads = addr::kSMhPadPtr, kKeyboard = addr::kSMhKeyboardPtr, kMovie = addr::kSMoviePtr, kUnits = addr::kSMhUnitPtr;
constexpr u64 kVoices = addr::kSMhSoundPtr, kHunters = addr::kSPlayerPtr, kMain = addr::kSMhMainPtr;
constexpr u64 kCartType = 0x31FEC20, kMotionType = 0x3519C78, kSoundTriggerType = 0x34D8358, kScriptType = 0x30C4320;      // method tables

struct Bytes { const char* name; u64 at; const char* hex; };         // "?" = any
struct Way { const char* name; u64 at, to; };                        // the 32-bit relative operand at "at" leads to "to"
struct Entry { const char* name; u64 table; int number; u64 function; };

// A mod that changes one of these two ends cutscenes on the same button press. They are looked at again for every cutscene.
constexpr Bytes kOwnSkip[] = {
    {"skip request", 0x1A83380, "80 B9 D3 04 00 00 00 74 33 80 B9 F0 04 00 00 00 75 2A"},
    {"skip test", kStep + 0x5D6, "40 38 B3 D3 04 00 00 75 0D 40 38 B3 D1 04 00 00 0F 84 C7 02 00 00"},
};
constexpr const char* kOtherSkipMod = "another mod changes how cutscenes are skipped; remove it and restart the game";

constexpr Bytes kSceneCode[] = {
    {"step", kStep,
     "40 55 53 48 8D 6C 24 F8 48 81 EC 08 01 00 00 48 8B D9 0F 29 B4 24 F0 00 00 00 48 8B 0D ? ? ? ? 45 33 C0 33 D2 E8 ? ? ? ? 48 8B "
     "05 ? ? ? ? BA 01 00 00 00 66 C7 80 1C D3 00 00 01 01"},
    {"own skip check", kGameSkips,
     "40 53 48 83 EC 20 48 8B D9 48 8B 0D ? ? ? ? E8 ? ? ? ? 3D 42 06 00 00 75 46 4C 8B 83 A0 00 00 00 48 8B CB 8B 53 5C E8"},
    {"scene number", kSceneNumber, "48 83 EC 28 80 B9 D3 04 00 00 00 74 0B 8B 81 D8 04 00 00 48 83 C4 28 C3 4C 8B 81 A0 00 00 00 8B 51 5C E8"},
    {"find scene", kFindScene,
     "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 49 8B F8 8B EA 4D 85 C0 74 3C 49 8B 00 49 8B C8 FF 90 90 00 00 00 33 DB 8B "
     "F0 85 C0 74 28 0F 1F 40 00 66 66 0F 1F 84 00 00 00 00 00 4C 8B 07 8B D3 48 8B CF 41 FF 90 88 00 00 00 39 68 08 74 08"},
    {"scene list", 0x19DEA70, "3B 91 B0 00 00 00 72 03 33 C0 C3 8B C2 48 69 C0 98 00 00 00 48 03 81 A8 00 00 00 C3"},
    {"skip sound", kSkipSound,
     "48 89 5C 24 08 57 48 83 EC 40 8B FA C6 44 24 20 00 48 8B D9 44 8B C2 48 8D 15 ? ? ? ? 48 8D 4C 24 20 E8 ? ? ? ? 48 8B 15 ? ? "
     "? ? 48 8D 8B 40 05 00 00 45 33 C9 4C 8D 44 24 20 E8 ? ? ? ? 44 8B C7 48 8D 15 ? ? ? ? 48 8D 4C 24 20 E8 ? ? ? ? 48 8B 0D"},
    {"stop sound", kStopSound,
     "48 89 5C 24 18 55 57 41 57 48 83 EC 30 4C 8B F9 0F 29 74 24 20 48 81 C1 10 01 00 00 0F 28 F3 41 8B F8 48 8B EA FF 15"},
    {"command pressed", kCommandPressed,
     "40 53 48 83 EC 20 8B D9 8B D1 48 8B 0D ? ? ? ? 45 33 C0 E8 ? ? ? ? 84 C0 75 2A 48 8B 0D ? ? ? ? 8B D3 E8 ? ? ? ? 84 C0 "
     "75 18 48 8B 0D ? ? ? ? 8B D3 E8 ? ? ? ? 84 C0 75 06 48 83 C4 20 5B C3 B0 01"},
    // places inside of the step
    {"step: quest", 0x1A85975,
     "48 8B 0D ? ? ? ? E8 ? ? ? ? 84 C0 74 17 48 8B 0D ? ? ? ? E8 ? ? ? ? 8B C8 E8 ? ? ? ? 84 C0 75 78 48 8B 0D ? ? ? "
     "? E8 ? ? ? ? 3D DE C6 00 00"},
    {"step: button", 0x1A859F6,
     "48 8B 0D ? ? ? ? E8 ? ? ? ? 8B D7 48 8B C8 E8 ? ? ? ? 84 C0 0F 84 ? ? ? ? 40 38 B3 D3 04 00 00 0F 85 ? ? ? ? B9 15 "
     "00 00 00 E8 ? ? ? ? 84 C0 74 14 48 8B 05 ? ? ? ? 40 38 B0 CA 46 01 00 75 04 B0 01 EB 02 32 C0 40 38 B3 90 00 00 00 75 62 84 C0 "
     "0F 84"},
    {"step: end", 0x1A85CB7,
     "4C 8B 83 A0 00 00 00 48 8B CB 8B 53 5C E8 ? ? ? ? 48 85 C0 74 14 8B 50 10 83 FA FF 74 0C 48 8B 0D ? ? ? ? E8 ? ? ? ? B2 01 "
     "48 8B CB E8 ? ? ? ? 40 38 B3 90 00 00 00 0F 85 ? ? ? ? 83 7B 58 05"},
    // the game itself moves a timeline to its last frame when a replay in the gallery is skipped
    {"step: move", 0x1A8603A,
     "8D 41 FF 44 3B E0 7D 26 48 8B 53 38 48 39 B2 38 01 00 00 74 19 FF C9 C6 82 8D 01 00 00 01 0F 57 C0 F3 48 0F 2A C1 F3 0F 11 82 78 01 00 "
     "00"},
    // the frame is evaluated when it is not the one of the last time, then it goes on if not paused
    {"timeline step", 0x221EB77,
     "F3 0F 10 83 78 01 00 00 48 8B CB 0F 2E 83 7C 01 00 00 88 83 8A 01 00 00 74 15 B2 01 E8 ? ? ? ? 8B 83 78 01 00 00 89 83 7C 01 00 00 "
     "EB 07 33 D2 E8 ? ? ? ? 33 FF 40 38 BB 88 01 00 00 0F 85"},
    {"timeline unit", 0x221E550, "3B 91 6C 01 00 00 73 12 48 8B 81 48 01 00 00 8B D2 48 8B 04 D0 48 8B 40 08 C3"},
    {"scene is loaded", 0x1A84742, "48 8B 05 ? ? ? ? C6 80 5C 9C 21 00 01 48 8B 05 ? ? ? ? C6 80 5D 9C 21 00 00"},
    {"save slot", 0x1B8DBB0, "48 63 81 A0 00 00 00 48 69 C0 00 CC 26 00 48 03 81 A8 00 00 00 C3"},
    {"story progress", 0x1356800, "40 53 48 83 EC 20 48 8B D9 E8 ? ? ? ? 8B 8B 24 24 10 00 84 C0"},
    {"quest active", 0x1B58A00, "83 B9 F0 2F 01 00 FF 0F 95 C0 C3"},
    {"quest number", 0x1B57A10, "8B 41 4C C3"},
    // the units that start sounds: their method table, their size, and what a sound that plays keeps
    {"sound trigger", 0x2153A49, "4C 8D 25 ? ? ? ? 4C 89 74 24 20 45 8B F0"},
    {"sound trigger size", 0x2153A6F, "4C 89 26 41 B8 00 21 00 00 48 8D 8E 40 01 00 00"},
    {"sound request", 0x22FEFC7,
     "48 89 87 F0 00 00 00 4C 89 BF F8 00 00 00 48 89 BF 00 01 00 00 48 89 77 60 48 8B B4 24 90 00 00 00 48 89 5F 68 4C 89 AC 24 80 00 00 00 "
     "4C 89 B4 24 88 00 00 00 0F B7 06 89 47 10 8B 46 04 89 47 14"},
};
constexpr Way kSceneWays[] = {           // the game's own skip calls exactly these functions with these objects
    {"step: area", kStep + 0x2E, kArea}, {"step: find", 0x1A85CC5, kFindScene}, {"step: sound object", 0x1A85CD9, kSounds},
    {"step: skip sound", 0x1A85CDE, kSkipSound}, {"step: end of the scene", 0x1A85CE8, 0x1A82BB0}, {"step: save", 0x1A859F9, kSave},
    {"step: save slot", 0x1A859FE, 0x1B8DBB0}, {"step: command", 0x1A85A27, kCommandPressed}, {"step: windows", 0x1A85A32, kGui},
    {"step: quest object", 0x1A85978, kQuest}, {"step: quest active", 0x1A8597D, 0x1B58A00}, {"step: quest object 2", 0x1A85988, kQuest},
    {"step: quest number", 0x1A8598D, 0x1B57A10},
    {"command: pad", kCommandPressed + 0x0D, kPads}, {"command: keyboard", kCommandPressed + 0x20, kKeyboard},
    {"own skip check: quest", kGameSkips + 0x0C, kQuest}, {"own skip check: find", kGameSkips + 0x2A, kFindScene},
    {"scene number: find", kSceneNumber + 0x23, kFindScene}, {"skip sound: sound object", kSkipSound + 0x2B, kSounds},
    {"skip sound: music object", kSkipSound + 0x5A, kMusic}, {"scene is loaded: object", 0x1A84745, kTextures},
    {"sound trigger: table", 0x2153A4C, kSoundTriggerType},
};

constexpr Bytes kRollCode[] = {
    {"staff roll: request", kLeaveRoll,
     "80 B9 D0 04 00 00 00 75 2A 48 8B 41 38 F3 48 0F 2C 90 78 01 00 00 8B 41 6C 83 E8 3C 3B D0 7F 13 C6 81 D0 04 00 00 01 48 8B 0D ? ? ? "
     "? E9 ? ? ? ? C3"},
    {"staff roll: prompt buttons", kPromptButton,
     "48 83 EC 28 48 8B 05 ? ? ? ? 80 B8 CA 46 01 00 00 74 07 32 C0 48 83 C4 28 C3 33 C9 E8 ? ? ? ? 84 C0 75 74 B9 01 00 00 00 E8 ? "
     "? ? ? 84 C0 75 66"},
    {"staff roll: step", kStep + 0x6FF, "40 38 B3 F0 04 00 00 75 0D 40 38 B3 D0 04 00 00 0F 84 33 01 00 00 40 38 B3 F2 04 00 00"},
    {"staff roll: clean-up", 0x1A84BFF, "80 BB D1 04 00 00 00 75 09 80 BB D0 04 00 00 00 74 10 66 C7 83 D0 04 00 00 00 00 C6 83 F2 04 00 00 00"},
    {"ending", 0x258291,
     "48 8B 05 ? ? ? ? 83 78 64 03 75 20 48 8B 0D ? ? ? ? 45 33 C0 48 83 C1 38 0F 57 C9 E8 ? ? ? ? C7 87 A0 56 00 00 06 00 00 00"},
    {"ending 2", 0x258701,
     "48 8B 05 ? ? ? ? 83 78 64 03 75 20 48 8B 0D ? ? ? ? 45 33 C0 48 83 C1 38 0F 57 C9 E8 ? ? ? ? C7 87 A0 56 00 00 06 00 00 00"},
    {"credits", 0xAD23E4, "48 8B 05 ? ? ? ? 80 B8 D3 04 00 00 00 74 09 80 B8 F0 04 00 00 00 75 09 80 B8 D0 04 00 00 00 74 0D BA 61 00 00 00"},
    {"credits 2", 0x1EBFE8A,
     "48 8B 05 ? ? ? ? 40 32 FF 40 38 B8 D3 04 00 00 74 09 40 38 B8 F0 04 00 00 75 09 80 B8 D0 04 00 00 00 74 10 BA 61 00 00 00"},
};
constexpr Way kRollWays[] = {
    {"staff roll: sound object", kLeaveRoll + 0x2A, kSounds}, {"staff roll: stop all sounds", kLeaveRoll + 0x2F, 0x1B1EBD0},
    {"staff roll: command", kPromptButton + 0x1E, kCommandPressed}, {"ending: movie", 0x258294, kMovie}, {"ending 2: movie", 0x258704, kMovie},
    {"credits: player", 0xAD23E7, kPlayer}, {"credits 2: player", 0x1EBFE8D, kPlayer},
};

constexpr Bytes kCartCode[] = {
    // it waits for the end of its motion, or starts motion 0x15
    {"cart", 0x100CD12,
     "48 8B CB E8 ? ? ? ? 48 85 C0 0F 84 60 02 00 00 4C 8B 80 60 04 00 00 4D 85 C0 0F 84 50 02 00 00 8B 8B D4 0C 00 00 85 C9 74 43 83 F9 "
     "01 0F 85 3D 02 00 00 49 8D 88 80 00 00 00 E8 ? ? ? ? 84 C0 0F 84 29 02 00 00 33 D2 44 89 B3 E4 0C 00 00 48 8B CB E8 ? ? ? ? 8B "
     "83 C8 0C 00 00 C7 83 C8 0C 00 00 02 00 00 00 E9 F6 01 00 00 48 8B 05 ? ? ? ? 83 78 58 04 0F 82 F2 01 00 00 49 8B 00 0F 57 DB 0F 29 "
     "B4 24 B0 00 00 00 BA 15 00 00 00 F3 0F 10 35 ? ? ? ? 49 8B C8 0F 28 D6 4C 89 74 24 28 F3 44 0F 11 44 24 20 FF 50 78 41 8B FE 48 8D "
     "B3 20 0C 00 00"},
    {"cart: model", 0x1CEA920, "48 8B 81 98 0B 00 00 48 85 C0 74 06 F6 40 0C 0E 75 02 33 C0 C3"},
    {"motion end", 0x23B8BE0, "0F B6 41 0C C0 E8 02 24 01 C3"},
    {"motion start", kStartMotion,
     "48 83 EC 48 48 8B 44 24 78 44 8B C2 F3 0F 10 44 24 70 33 D2 4C 8B 09 48 89 44 24 30 F3 0F 11 44 24 28 F3 0F 11 5C 24 20 0F 28 DA 41 FF "
     "91 80 00 00 00 48 83 C4 48 C3"},
    {"motion frame", 0x237B5CA, "F3 0F 11 B7 E4 00 00 00 F3 41 0F 5D F0 44 39 72 10 7D 08 48 83 8F 98 00 00 00 04 F3 0F 11 B7 DC 00 00 00"},
    {"list of units", 0x2563B1, "48 69 DB F8 00 00 00 48 8B 9C 33 80 00 00 00 48 85 DB 74 44"},
    {"next unit", 0x256400, "48 8B 5B 30 48 85 DB 75 BC"},
};
constexpr Way kCartWays[] = {
    {"cart: model call", 0x100CD16, 0x1CEA920}, {"cart: motion end call", 0x100CD4E, 0x23B8BE0}, {"cart: cutscene player", 0x100CD83, kPlayer}};
constexpr Entry kCartEntries[] = {
    {"cart", kCartType, 50, 0x100CB80}, {"motions", kMotionType, 15, kStartMotion}, {"motions 2", kMotionType, 16, 0x237B480}};

constexpr Bytes kScriptCode[] = {
    {"script", kScript, "40 53 57 41 54 48 83 EC 40 48 8B F9 48 89 6C 24 60 45 33 E4 48 89 74 24 68 41 8B CC 44 39 A7 10 01 00 00"},
    // for every script, "must walk" (+0x19) sets mark 0xF3
    {"script: must walk", 0xB5C200,
     "48 63 C3 48 8D 0C 40 48 8B 87 08 01 00 00 48 C1 E1 06 44 38 64 01 19 74 30 BA F3 00 00 00 48 8B CE E8 ? ? ? ? 48 8B 05 ? ? ? ? "
     "F7 40 7C 00 04 00 00"},
    {"script: seconds given", 0x257A38, "F3 0F 10 88 A0 00 00 00 E8"},
    {"script: seconds taken", 0xB3EB6B, "0F 28 F9"},
    {"own hunter", kOwnHunter,
     "45 33 C9 4C 8D 41 50 66 0F 1F 84 00 00 00 00 00 33 D2 49 8B C0 83 38 00 7D 0D FF C2 48 83 C0 04 83 FA 02 72 F0 EB 0D 49 8B 40 F8 48 39 "
     "81 40 AE 00 00 74 13 41 FF C1 49 81 C0 40 07 00 00 41 83 F9 18 72 CC 33 C0 C3"},
};
constexpr Way kScriptWays[] = {
    {"script: quest object", 0xB5C229, kQuest}, {"script: hunters", 0xB5C256, kHunters}, {"script: own hunter", 0xB5C25B, kOwnHunter}};
constexpr Entry kScriptEntries[] = {{"script", kScriptType, 7, kScript}};

constexpr Bytes kRunCode[] = {
    {"clear mark", kClearMark,
     "8B C2 44 8B D2 48 C1 E8 05 41 83 E2 1F 4C 8D 04 85 00 00 00 00 45 8B 8C 08 38 89 00 00 41 8B C1 44 0F B3 D0 41 89 84 08 38 89 00 00 41 "
     "8B 84 08 68 89 00 00 44 0F B3 D0"},
    {"script moves the hunter", 0xB5E3B0, "40 53 48 83 EC 50 80 B9 9C 01 00 00 00 48 8B D9"},
};
constexpr Bytes kSpeedCode[] = {
    // the time of a frame: the limit, then the speed
    {"time limit", 0x225FFB4, "F3 0F 10 83 9C 00 00 00 0F 28 F1 0F 2F C8 76 0B F3 0F 11 83 94 00 00 00 0F 28 F0"},
    {"time speed", 0x225FFFD, "F3 0F 59 B3 A4 00 00 00 48 8D 4C 24 70 33 D2 F3 0F 11 B3 94 00 00 00 F3 0F 5E F3 F3 0F 11 B3 A0 00 00 00"},
    {"line shown", 0x1ADA35C,
     "48 8B 83 90 40 01 00 48 85 C0 74 20 F6 40 0C 0E 74 1A F7 80 98 22 00 00 11 00 00 80 75 0A 48 83 B8 88 35 00 00 00 76 04 B0 01 EB 02 32 "
     "C0 88 83 D2 46 01 00"},
    {"text window shown", 0x1ADA3C3,
     "48 8B 83 20 3E 01 00 48 85 C0 74 20 F6 40 0C 0E 74 1A F7 80 98 22 00 00 11 00 00 80 75 0A 48 83 B8 20 33 00 00 00 76 04 B0 01 EB 02 32 "
     "C0 88 83 C8 46 01 00"},
    {"question", 0x1ADACE8, "0F B6 88 24 3F 00 00 EB 02 32 C9 88 8B 12 47 01 00"},
    {"village", 0xB5D280, "80 B9 EA D2 00 00 00 74 13"},
    {"hunted", 0xB5BAB5, "F6 80 3A 89 00 00 01 74 13"},
};
constexpr Way kSpeedWays[] = {{"script: area", 0xB5BF3B, kArea}};
constexpr Bytes kLineCode[] = {
    {"line", 0x1D95BC0,
     "48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8D 6C 24 B9 48 81 EC E0 00 00 00 F3 0F 10 49 68 48 8B F1 48 81 C1 88 29 00 00 E8 ? ? ? "
     "? F3 0F 10 4E 68 48 8D 9E 70 29 00 00"},
    {"line: voice", 0x1D95C13,
     "8B 86 60 29 00 00 BA 01 00 00 00 0F 45 CA 44 0F B6 C9 83 F8 FF 0F 84 9B 00 00 00 4C 8B 05 ? ? ? ? 48 69 D0 F0 01 00 00 42 0F B6 84 "
     "02 F8 01 00 00 46 38 B4 02 F9 01 00 00"},
    {"timer", 0x1340B00, "32 C0 38 41 10 74 21 F3 0F 58 49 08 F3 0F 10 41 0C 0F 2F C8 F3 0F 11 49 08"},
    {"stop voice", kStopVoice,
     "48 89 5C 24 08 57 48 83 EC 30 80 79 30 00 48 8B D9 0F 29 74 24 20 0F 28 F2 8B FA 75 09 80 3D ? ? ? ? 00 74 0A 48 83 C1 08 FF 15 ? "
     "? ? ? 48 69 D7 F0 01 00 00 0F 28 CE 48 8D 4B 38 41 B0 01 48 03 CA E8"},
    {"voice plays", 0x137270A, "80 B9 C1 01 00 00 00"},
};
constexpr Way kLineWays[] = {
    {"line: voices", 0x1D95C31, kVoices}, {"line: timer", 0x1D95BEA, 0x1340B00}, {"stop voice: inner call", 0x1B1B9A5, 0x1372700}};
constexpr Bytes kPageCode[] = {
    {"page time", 0x1D9149F, "F3 0F 58 83 4C 3B 00 00 F3 0F 11 83 4C 3B 00 00"},
    {"letters", 0x1D90AF0, "48 8B 83 08 29 00 00 41 0F B6 F6 81 88 00 02 00 00 00 08 00 00"},
    {"page turn", 0x1D90B59, "F3 0F 10 83 B8 3E 00 00 0F 57 F6 0F 2F C6 76 12 0F 2F 83 4C 3B 00 00 77 06"},
};

bool Matches(const Bytes& b) {
    u8 now[320];
    std::size_t n = 0;
    for (const char* p = b.hex; *p; ++p) n += p == b.hex || p[-1] == ' ';
    if (n > sizeof now || !Read(Exe() + b.at, now, n)) return false;
    const char* p = b.hex;
    for (std::size_t i = 0; i < n; ++i, p += std::strcspn(p, " "), p += *p == ' ')
        if (*p != '?' && now[i] != std::strtoul(p, nullptr, 16)) return false;
    return true;
}

// null when everything is as expected, otherwise the name of the first difference
template <std::size_t N> const char* Check(const Bytes (&list)[N]) {
    for (const Bytes& b : list) if (!Matches(b)) return b.name;
    return nullptr;
}
template <std::size_t N> const char* Check(const Way (&list)[N]) {
    for (const Way& w : list) {
        i32 away;
        if (!Read(Exe() + w.at, away) || static_cast<i64>(w.at) + 4 + away != static_cast<i64>(w.to)) return w.name;
    }
    return nullptr;
}
template <std::size_t N> const char* Check(const Entry (&list)[N]) {
    for (const Entry& e : list) {
        u64 function;
        if (!Read(Exe() + e.table + static_cast<u64>(e.number) * 8, function) || function != Exe() + e.function) return e.name;
    }
    return nullptr;
}
template <class First, class... More> const char* CheckAll(const First& first, const More&... more) {
    const char* problem = Check(first);
    if constexpr (sizeof...(more) > 0) if (!problem) problem = CheckAll(more...);
    return problem;
}

template <class R, class... A> R Call(u64 rva, A... a) { return reinterpret_cast<R (*)(A...)>(Exe() + rva)(a...); }

// ---------- reading ----------
// what cannot be read is 0
template <class T> bool Get(u64 address, T& v) {
    if (Read(address, v)) return true;
    v = {};
    return false;
}
bool Alive(u64 unit) {
    u8 life;
    return unit && Read(unit + addr::Unit::kState, life) && (life & 0xE) != 0;
}

constexpr u64 kQuestId = 0x4C, kQuestActive = 0x12FF0, kAreaStage = 0xD328, kAreaHub = 0xD2EA;
constexpr u64 kSaveSlot = 0xA0, kSaveData = 0xA8, kSaveSlotSize = 0x26CC00, kStory = 0x102424;

bool StoryProgress(i32& story) {
    const u64 save = Singleton(kSave), data = save ? Ptr(save + kSaveData) : 0;
    i32 slot;
    return data && Read(save + kSaveSlot, slot) && slot >= 0 && slot <= 9 && Read(data + static_cast<u64>(slot) * kSaveSlotSize + kStory, story);
}
int StageNow() {
    const u64 area = Singleton(kArea);
    i32 stage;
    return area && Read(area + kAreaStage, stage) ? stage : -1;
}

struct PlaceText { char text[96]; };
PlaceText Where() {                      // for the log
    PlaceText t;
    const u64 quest = Singleton(kQuest);
    i32 id = 0, active = -1, story = 0;
    if (quest) Get(quest + kQuestId, id), Get(quest + kQuestActive, active);
    StoryProgress(story);
    std::snprintf(t.text, sizeof t.text, "stage %d, quest %d (%s), story %d", StageNow(), id, active != -1 ? "active" : "not active", story);
    return t;
}

// ---------- cutscenes: the rules ----------
enum class Why {
    Ready,             // everything except the button is fine
    NotPlaying,
    AlreadySkipped,    // this mod already moved this cutscene
    NoTimeline,        // the scene object is missing
    SpecialMode,       // gallery replay, or the game is already ending the scene
    GameHandles,       // the game itself lets the player skip this one
    Unresolved,        // the scene, the quest or the stage could not be read for sure
    BlockedDemo, BlockedQuest,
    StaffRoll,         // the credits of an ending, and the game's way to leave them is not as expected
    Cart,              // the scene of quest 301, and its cart was not found
    TooShort,          // it is over before it may be skipped
    TooLate,           // about to end by itself
    // the rest only waits: a press is kept until the reason is gone
    TooEarly,
    NotLoaded,         // the game is still preparing the pictures of the scene
    InputClosed,       // the game ignores its skip button now, or a message or Yes/No window is open
    MovieWaits,        // the movie of the staff roll has not played for a second yet
    CartWaits,         // the cart of quest 301 does not play the motion of the scene yet
};
constexpr struct { const char *name, *en, *ja; } kWhyText[] = {
    {"Ready", "can be skipped", "飛ばせます"},
    {"NotPlaying", "cannot be skipped", "飛ばせません"},
    {"AlreadySkipped", "skipped, its last second is playing", "飛ばしました"},
    {"NoTimeline", "cannot be skipped", "飛ばせません"},
    {"SpecialMode", "gallery replay, or the game is already ending it", "ゲームが終わらせている途中か、ギャラリーの再生です"},
    {"GameHandles", "the game's own skip works here", "ゲーム自身のスキップが使えます"},
    {"Unresolved", "not skipped: the game's data for this scene could not be read", "どの場面かを確かめられないので飛ばしません"},
    {"BlockedDemo", "on the list of cutscenes that are never skipped", "飛ばさない場面の一覧にあります"},
    {"BlockedQuest", "on the list of quests whose cutscenes are never skipped", "場面を飛ばさないクエストの一覧にあります"},
    {"StaffRoll", "the game's code for the staff roll is not as expected", "ゲームのスタッフロールの処理が、いつもと違います"},
    {"Cart", "the cart of this quest was not found", "クエストの荷車が見つかりません"},
    {"TooShort", "too short: it is over before the earliest moment for a skip", "短い場面なので、飛ばせるようになる前に終わります"},
    {"TooLate", "about to end by itself", "もう終わるところです"},
    {"TooEarly", "only just started", "始まったばかりです"},
    {"NotLoaded", "the game is still loading the scene", "ゲームがまだ準備しています"},
    {"InputClosed", "a message or menu is open", "メッセージやメニューが開いています"},
    {"MovieWaits", "the movie of the staff roll has not started yet", "スタッフロールの映像がまだ始まっていません"},
    {"CartWaits", "waiting for the cart of this quest", "クエストの荷車を待っています"},
};
static_assert(std::size(kWhyText) == static_cast<int>(Why::CartWaits) + 1);
const char* Reason(Why w, bool ja) { return ja ? kWhyText[static_cast<int>(w)].ja : kWhyText[static_cast<int>(w)].en; }
const char* NameOf(Why w) { return kWhyText[static_cast<int>(w)].name; }

template <std::size_t N> constexpr bool In(const int (&list)[N], int v) {
    for (int i : list) if (i == v) return true;
    return false;
}

constexpr int kPlaying = 5;              // the state of the cutscene player: 0 idle, 2-4 starting, 5 playing, 6-7 closing, 8 next part
// Frames are frames of the scene, 60 = 1 second.
constexpr int kLastFrames = 60;          // the last second is left to the game
constexpr int kNoFlagFrames = 300;       // the minimum for the cutscenes in kNoLoadedFlag
constexpr int kLongFrames480 = 480;      // the minimum for the cutscenes in kLongScenes
constexpr int kLoadedAnyway = 1500;      // a safety limit, later than every minimum: 25 seconds without the "loaded" flag

// The staff rolls of the two endings. Their credits are a movie in a window of its own, beside the scene. The game has a complete way to leave
// them early (a mark on the cutscene player: the picture fades out, the scene goes to its end, the ending goes on) but never offers it to the
// player. The ending looks once whether the movie plays, so nothing is done before it has played for a second. The movie is shorter than the
// scene: what has played once counts until the scene is over.
constexpr int kStaffRolls[] = {500, 1300};
constexpr int kMovieFrames = 60, kMovieHasPlayed = 600;      // seen first after so many frames: the movie has played by then

// The start of The Best Kind of Quest (301). The researchers' cart plays a motion of its own beside the scene that is as long as the scene, and
// it obeys the quest only after that. If only the scene were moved, the quest would go on without the cart. So the cart's motion is moved by the
// same amount. When the cart is not found in this state within ten seconds, the scene is left alone.
constexpr int kCartScene = 56, kCartGiveUp = 600;

// The game sets a flag when the pictures of a scene are prepared, also when it found nothing to load. A skip before that would leave the flag set
// in normal play and blur the pictures there. For these four the game never sets it.
constexpr int kNoLoadedFlag[] = {52, 78, 1003, 1006};
// The first Odogaron: another skip mod, which waits for nothing, was reported to crash here and at Fatalis.
constexpr int kLongScenes[] = {19};
constexpr int kLongQuests[] = {51612, 51613};                // The Black Dragon, Dawn's Triumph

// The music of a cutscene has the number 1000 + the cutscene, 20000 + it from cutscene 1000 on. It is one long piece that would play on after a
// skip, so it is stopped, and only it: other music and the sounds of the map belong to what comes next. The music of these goes on in the game
// too: 1 is repeated while the character is made, 78 is repeated in the hub, 1037 is also the music of staff roll 1300.
constexpr int kMusicGoesOn[] = {1, 78, 1037};
constexpr int MusicToStop(int demo) { return In(kMusicGoesOn, demo) ? 0 : demo + (demo < 1000 ? 1000 : 20000); }

// The sound part of the game's own skip would undo what these three have prepared: 2 and 79 choose the music of the quest, 78 starts the music
// that goes on after it.
constexpr int kNoSkipSound[] = {2, 78, 79};

struct DemoView {                        // one reading of the cutscene player
    int state = 0;
    bool alive = false;                  // the timeline plays
    u8 replay = 0, stopping = 0, closing = 0, closing2 = 0, voted = 0, fading = 0;      // all 0 while an ordinary cutscene plays
    bool gameSkips = false;
    const char* unresolved = nullptr;    // what could not be read
    int demo = 0;
    int kind = 0, kindValue = 0;         // what starts the scene: 1 = quest, 4 = end of a quest (value = its number), 3 = hub story step
    int quest = 0, stage = 0;
    bool inputClosed = false, loaded = false;
    float frame = 0;
    int total = 0;
    bool skipped = false;
    bool rollKnown = false;
    int movieSteps = 0;                  // for so many frames of this scene the movie of the staff roll has played
    bool cartKnown = false, cartReady = false;
};

int EarliestFrame(const DemoView& v, const Config& c) {      // the first frame on which this cutscene may be skipped
    int first = In(kLongQuests, v.quest) ? std::max(c.minFrames, c.longFrames) : c.minFrames;
    if (In(kNoLoadedFlag, v.demo)) first = std::max(first, kNoFlagFrames);
    if (In(kLongScenes, v.demo)) first = std::max(first, kLongFrames480);
    return first;
}

Why CheckScene(const DemoView& v) {      // everything that belongs to the cutscene itself
    if (v.state != kPlaying) return Why::NotPlaying;
    if (v.skipped) return Why::AlreadySkipped;
    if (!v.alive) return Why::NoTimeline;
    if (v.replay || v.stopping || v.closing || v.closing2 || v.voted || v.fading) return Why::SpecialMode;
    if (v.gameSkips) return Why::GameHandles;
    if (v.unresolved || v.demo <= 0 || v.stage <= 0) return Why::Unresolved;
    if (gDemoIds.Has(v.demo)) return Why::BlockedDemo;
    if (gQuestIds.Has(v.quest) || ((v.kind == 1 || v.kind == 4) && gQuestIds.Has(v.kindValue))) return Why::BlockedQuest;
    if (In(kStaffRolls, v.demo) && !v.rollKnown) return Why::StaffRoll;
    if (v.demo == kCartScene && (!v.cartKnown || (!v.cartReady && v.frame > static_cast<float>(kCartGiveUp)))) return Why::Cart;
    return Why::Ready;
}

Why CheckMoment(const DemoView& v, const Config& c) {        // the moment, for a cutscene that CheckScene allows
    if (std::isnan(v.frame) || v.total <= 0) return Why::TooLate;
    const int first = EarliestFrame(v, c), last = v.total - kLastFrames;
    if (first >= last) return Why::TooShort;
    if (v.frame >= static_cast<float>(last)) return Why::TooLate;
    if (v.frame < static_cast<float>(first)) return Why::TooEarly;
    if (!v.loaded && v.frame < static_cast<float>(kLoadedAnyway) && !In(kNoLoadedFlag, v.demo)) return Why::NotLoaded;
    if (v.inputClosed) return Why::InputClosed;
    if (In(kStaffRolls, v.demo) && v.movieSteps < kMovieFrames) return Why::MovieWaits;
    if (v.demo == kCartScene && !v.cartReady) return Why::CartWaits;
    return Why::Ready;
}
bool OnlyWaits(Why w) { return w == Why::Ready || w >= Why::TooEarly; }
bool NeverSkipped(Why w) { return w >= Why::Unresolved && w <= Why::Cart; }     // reasons that hold for the whole cutscene

// ---------- cutscenes: the game's list of scenes ----------
// Every quest and every hub story step loads its own list. An entry has a number of its own, which is not the number of the cutscene.
struct Scene { u8 a[8]; i32 entry, type, demo; u8 b[4]; u64 timeline; u8 c[0x10]; i32 kind, kindValue; u8 d[0x60]; };
static_assert(sizeof(Scene) == 0x98 && offsetof(Scene, demo) == 0x10 && offsetof(Scene, kind) == 0x30);

bool FindScene(u64 list, int entry, Scene& e) {              // the first one with this number, as in the game
    e = {};
    u32 count;
    const u64 first = Ptr(list + 0xA8);
    if (!list || entry == -1 || !Read(list + 0xB0, count) || count > 1000 || !first) return false;
    for (u32 i = 0; i < count; ++i) {
        if (!Read(first + i * sizeof(Scene), e)) break;
        if (e.entry == entry) return true;
    }
    e = {};
    return false;
}

// ---------- cutscenes: the play position ----------
// A scene is one timeline: the frame that is played, and tracks with keys. On every frame the game sets each track to its last key up to that
// frame, so after a jump everything stands as if the scene had been watched up to there.
constexpr u64 kFrame = 0x178;

// false = there is no timeline that plays. The game pauses it when it ends the scene; the frame is still told then.
bool TimelinePlays(u64 timeline, float& frame) {
    frame = 0;
    u8 paused;
    return Alive(timeline) && Ptr(timeline + 0x138) && Get(timeline + kFrame, frame) && Read(timeline + 0x188, paused) && !paused;
}
bool MoveTo(u64 timeline, float to) {    // forward only
    float now;
    return TimelinePlays(timeline, now) && now < to && lwy::Write(timeline + kFrame, to);
}

// Where a move has to stop on the way, one step each. For nearly everything only the last key counts. But a monster of the map gets its looks
// from a number, and each number changes only some of its parts: when several of them follow each other, all but the last are stops.
constexpr int kMostStops = 512;          // 11 is the most that was seen in the game's scenes
float gPath[kMostStops + 1];             // the moves still to come
int gPathAt, gPathEnd;

bool Stops(u64 timeline, float from, float to) {             // fills gPath; false = too many
    struct Track { u64 head; u8 a[0x60]; u32 type; u8 b[0xC]; } track;
    static_assert(sizeof track == 0x78 && offsetof(Track, type) == 0x68);
    constexpr char kName[] = "mConditionNo";
    gPathAt = gPathEnd = 0;
    const u64 tracks = Ptr(timeline + 0x140);
    u32 count;
    if (!tracks || !Read(timeline + 0x168, count) || count > 16384) return true;
    for (u32 i = 0; i < count; ++i) {
        u16 keys;
        u64 name, at;
        char text[sizeof kName];
        if (!Read(tracks + i * sizeof track, track) || track.type != 6 || !Read(track.head + 2, keys) || keys < 2 || keys > 4096 ||
            !Read(track.head + 8, name) || !Read(track.head + 0x20, at) || !Read(name, text) || std::memcmp(text, kName, sizeof kName) != 0) continue;
        float last = 0;
        u32 key;
        for (u32 n = 0; n < keys && Read(at + n * 4ull, key); ++n) {
            const float frame = static_cast<float>(key & 0xFFFFFF);
            if (frame <= from) continue;
            if (frame > to) break;
            if (last > 0) {
                float* place = std::lower_bound(gPath, gPath + gPathEnd, last);
                if (place == gPath + gPathEnd || *place != last) {
                    if (gPathEnd == kMostStops) return false;
                    std::memmove(place + 1, place, static_cast<std::size_t>(gPath + gPathEnd - place) * sizeof *place);
                    *place = last;
                    ++gPathEnd;
                }
            }
            last = frame;
        }
    }
    return true;
}

// ---------- the cart of quest 301 ----------
// A unit of the map with a model of its own and three helpers that pull it. All four play a motion of 2012 frames that does not move the unit
// itself, so another start frame changes no position on the map.
constexpr u64 kCartState = 0xCC8, kCartPart = 0xCD4, kCartModel = 0xB98, kHelpers = 0xC20;
constexpr int kCartMotion = 0x15, kHelperMotion = 0x111, kMotionLength = 2011;
u64 gCart;

bool IsCart(u64 unit) {
    u64 type;
    return Alive(unit) && Read(unit, type) && type == Exe() + kCartType;
}
u64 FindCart() {                         // in the game's lists of units
    const u64 units = Singleton(kUnits);
    u32 lines;
    if (!units || !Read(units + 0x3E38, lines)) return 0;
    int left = 20000;
    for (u32 i = 0; i < std::min(lines, 64u); ++i)
        for (u64 u = Ptr(units + i * 0xF8ull + 0x80); u && left-- > 0; u = Ptr(u + 0x30)) if (IsCart(u)) return u;
    return 0;
}
// the motions of a unit, when it plays exactly this one and has not reached its end; otherwise 0
u64 PlaysMotion(u64 unit, int motion, float& frame) {
    const u64 m = Alive(unit) ? Ptr(unit + 0x460) : 0;
    u64 type;
    u16 number, state;
    float last, speed;
    return m && Read(m, type) && type == Exe() + kMotionType && Ptr(m + 0x60) == unit && Read(m + 0x8A, number) && number == motion &&
           Read(m + 0x8C, state) && !(state & 4) && Read(m + 0xE4, last) && last == static_cast<float>(kMotionLength) && Read(m + 0xEC, speed) &&
           speed == 1 && Read(m + 0xDC, frame) && frame >= 0 && frame < last ? m : 0;
}
// Yes when the cart plays the motion it waits for (state 1, part 1), or does not wait any more (2, 3).
bool CartReady() {
    if (!IsCart(gCart)) gCart = FindCart();
    i32 state, part;
    float frame;
    if (!gCart || !Read(gCart + kCartState, state)) return false;
    if (state != 1) return state == 2 || state == 3;
    return Read(gCart + kCartPart, part) && part == 1 && PlaysMotion(Ptr(gCart + kCartModel), kCartMotion, frame);
}
void MoveCart(float ahead) {             // starts the motions again at a later frame, without blending
    for (int i = 0; i < 4; ++i) {
        const int motion = i ? kHelperMotion + i - 1 : kCartMotion;
        float frame;
        const u64 m = PlaysMotion(Ptr(gCart + (i ? kHelpers + static_cast<u64>(i - 1) * 0x18 : kCartModel)), motion, frame);
        if (!m) {
            Write("cart: motion 0x%X is not playing", motion);
            continue;
        }
        const float to = std::min(frame + ahead, static_cast<float>(kMotionLength - 1));
        Call<void>(kStartMotion, m, static_cast<u32>(motion), 0.0f, to, 1.0f, u64{0});
        Write("cart: motion 0x%X from frame %.1f to %.1f", motion, frame, to);
    }
}

// ---------- the sounds of a timeline ----------
// The units of a timeline that start sounds keep four lists each of what still plays. A sound does not end with its scene, so the ids are copied
// here, to be stopped: voices, effects and the scene's own music. Each list is read under its own lock of the game. The lock is released before
// anything is stopped, because the game takes its sound lock first and the lock of a list second.
u32 gSoundIds[512];
struct SoundCount { int units = 0, ids = 0, ownMusic = 0, left = 0, notReadable = 0; };

bool Contains(const char* text, const char* part) {          // without regard to capital letters
    for (const std::size_t n = std::strlen(part); *text; ++text) if (!_strnicmp(text, part, n)) return true;
    return false;
}

// The game holds these locks for a moment only. This gives up after about 50 ms.
bool Enter(CRITICAL_SECTION* section) {
    for (int i = 0; i < 100; ++i) {
        if (TryEnterCriticalSection(section)) return true;
        i < 50 ? static_cast<void>(SwitchToThread()) : Sleep(1);
    }
    return false;
}

bool CopySounds(u64 array, u32 count, int ownMusic, SoundCount& r) {
    if (count > 256 || (count && !array)) return false;
    for (u32 i = 0; i < count; ++i) {
        const u64 sound = Ptr(array + i * 8ull);
        u32 id;
        i32 number;
        if (!sound || !Read(sound + 0x14, id)) continue;
        char name[49] = "";              // of the file with the sounds
        const u64 bank = Ptr(sound + 0x60);
        for (int n = 0; bank && n < 48 && Read(bank + 0xC + static_cast<unsigned>(n), name[n]) && name[n] >= 0x20 && name[n] < 0x7F;) name[++n] = 0;
        for (char& c : name) if (c < 0x20 || c >= 0x7F) c = 0;
        if (Contains(name, "\\env\\")) { ++r.left; continue; }                        // the sounds of the map
        if (Contains(name, "bgm")) {
            if (ownMusic <= 0 || !Read(sound + 0x10, number) || number != ownMusic) { ++r.left; continue; }
            ++r.ownMusic;
        }
        if (r.ids < static_cast<int>(std::size(gSoundIds))) gSoundIds[r.ids++] = id;    // the same id twice = two sounds
    }
    return true;
}

SoundCount CollectSounds(u64 timeline, int ownMusic) {
    SoundCount r;
    u32 count;
    const u64 array = Ptr(timeline + 0x148);
    if (!Read(timeline + 0x16C, count) || count > 8192 || (!array && count)) {
        r.notReadable = 1;
        return r;
    }
    for (u32 i = 0; array && i < count; ++i) {
        const u64 slot = Ptr(array + i * 8ull), unit = slot ? Ptr(slot + 8) : 0;
        u64 type;
        if (!unit || !Read(unit, type) || type != Exe() + kSoundTriggerType) continue;
        ++r.units;
        for (u64 list = unit + 0x148; list < unit + 0x148 + 4 * 0x840; list += 0x840) {
            auto* section = reinterpret_cast<CRITICAL_SECTION*>(list + 0xE8);
            u64 probe;
            if (!Read(list + 0xE8 + 0x20, probe) || !Enter(section)) {
                ++r.notReadable;
                continue;
            }
            u32 playing;
            if (!Read(list + 0xD0, playing) || !CopySounds(Ptr(list + 0xE0), playing, ownMusic, r)) ++r.notReadable;
            LeaveCriticalSection(section);
        }
    }
    return r;
}

// ---------- the game's skip button ----------
constexpr u32 kSkipCommand = 0x15;

struct ButtonName { char text[96]; };
ButtonName SkipButton(bool ja) {         // the key and the pad button that the game uses for it now; empty = not known
    ButtonName b{};
    char key[16] = "";
    const u64 keyboard = Singleton(kKeyboard), codes = keyboard + 0xA50 + kSkipCommand * 0x18;
    i64 count;
    if (keyboard && Read(codes + 0x10, count) && count >= 0 && count <= 4)
        for (i64 i = 0; i < count && !key[0]; ++i) {         // Windows key codes
            static constexpr struct { int code; const char* name; } kNames[] = {
                {0x08, "Backspace"}, {0x09, "Tab"}, {0x0D, "Enter"}, {0x10, "Shift"}, {0x11, "Ctrl"}, {0x12, "Alt"}, {0x14, "Caps Lock"},
                {0x1B, "Esc"}, {0x20, "Space"}, {0x21, "Page Up"}, {0x22, "Page Down"}, {0x23, "End"}, {0x24, "Home"}, {0x25, "Left"}, {0x26, "Up"},
                {0x27, "Right"}, {0x28, "Down"}, {0x2D, "Insert"}, {0x2E, "Delete"}, {0x6A, "Num *"}, {0x6B, "Num +"}, {0x6D, "Num -"},
                {0x6E, "Num ."}, {0x6F, "Num /"}, {0xBB, "+"}, {0xBD, "-"}};
            i32 code;
            if (!Read(codes + static_cast<u64>(i) * 4, code)) continue;
            if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) std::snprintf(key, sizeof key, "%c", code);
            else if (code >= 0x60 && code <= 0x69) std::snprintf(key, sizeof key, "Num %d", code - 0x60);
            else if (code >= 0x70 && code <= 0x7B) std::snprintf(key, sizeof key, "F%d", code - 0x6F);
            else for (const auto& n : kNames) if (n.code == code) std::snprintf(key, sizeof key, "%s", n.name);
        }
    const u64 pads = Singleton(kPads);
    u32 mask = 0;
    if (pads) Get(pads + 0x1000 + kSkipCommand * 4, mask);
    const char* pad = mask == 0x1 ? "SELECT (Share, View)" : mask != 0x8 ? "" : ja ? "START（Options、Menu）" : "START (Options, Menu)";
    std::snprintf(b.text, sizeof b.text, "%s%s%s", key, key[0] && *pad ? " / " : "", pad);
    return b;
}

// ---------- cutscenes ----------
constexpr u64 kPlayerState = 0x58, kPlayerTimeline = 0x38;
constexpr u64 kLeaveMark = 0x4D0, kAllowedMark = 0x4D1;      // staff rolls: "leave this scene", and the step looks at that only while this one is set
constexpr i64 kHintMs = 6000, kRefusedMs = 3000, kStuckMs = 10000, kAfterMs = 30000;
constexpr float kFadeMs = 200;

bool gReady;                             // the game code was found and the hook is on
char gOffReason[160] = "not started yet";
bool gRollKnown, gCartKnown;             // the special ways for the staff rolls and the cart
using StepFn = void (*)(u64);
StepFn gStep;                            // the game's own step

struct {                                 // one playing of one cutscene
    bool started = false, idleSeen = false;
    u64 timeline = 0;
    int entry = 0, leftSeen = 0, number = 0;                 // number: 1, 2, 3 ... in this session
    Scene scene = {};
    int demo = 0;                        // the cutscene number, 0 = not known
    char unresolved[80] = "";            // why it is not known
    int steps = 0;
    float firstFrame = 0, lastFrame = 0;
    int total = 0;
    bool skipped = false;
    float movedTo = 0;                   // the frame of the last move, until the next step has confirmed it (0 = no move)
    bool pressed = false;                // a press that has not been carried out yet
    int presses = 0;
    Why why = Why::NotPlaying;
    i64 hintSince = 0, refusedAt = 0;    // 0 = not yet
    int movieSteps = 0;
} gDemo;
int gLeft;                               // grows on every frame on which no cutscene is playing
u64 gRollTimeline;                       // the staff roll that is being left
char gHintText[160], gHint[160];         // the hint of this scene; the one to draw now, empty = none
i64 gHintAt;                             // when it was last confirmed
struct { bool any, skipped; int demo; Why why; } gLast;      // for the menu
i64 gSkippedAt, gAfterUntil;             // when a cutscene was skipped that has not closed yet; the log follows what comes after a skip
int gSkippedDemo;
struct { int scenes, skips, autoSkips, closed, stuck, played, ended, presses, refused, sounds; } gCount;

void SetHint(const char* text) { std::snprintf(gHint, sizeof gHint, "%s", text); }

// for the rest of the session: the hook only passes the call on
void SwitchOff(const char* reason) {
    std::snprintf(gOffReason, sizeof gOffReason, "%s", reason);
    gReady = false;
    gHint[0] = 0;
    Tell("cutscenes: OFF, nothing is changed: %s", reason);
}

// The number is taken from the list and must be the same as the one the game's own function gives. true = known for sure
bool Resolve(u64 player, int entry, u64 list, Scene& e, char (&problem)[80]) {
    e = {};
    problem[0] = 0;
    u64 type;
    auto no = [&](const char* text) { std::snprintf(problem, sizeof problem, "%s", text); return false; };
    if (!list) return no("no list of scenes");
    // it must look like an object of the game before the game's function is called with it
    if (!Read(list, type) || type < Exe() || type >= Exe() + kExeSize) return no("the list of scenes is not readable");
    if (!FindScene(list, entry, e)) return no("not in the list of scenes");
    if (e.demo <= 0) return no("a number below 1");
    const int number = Call<int>(kSceneNumber, player);
    if (number != e.demo) std::snprintf(problem, sizeof problem, "the list says %d, the game says %d", static_cast<int>(e.demo), number);
    return number == e.demo;
}

// true when this frame belongs to a new playing: the first one, after the player left its playing state, another scene, or a frame counter that
// went back
bool Begin(u64 timeline, int entry, float frame) {
    const bool same = gDemo.started && timeline == gDemo.timeline && entry == gDemo.entry && gLeft == gDemo.leftSeen &&
                      !(frame < gDemo.lastFrame - 5);
    gDemo.leftSeen = gLeft;
    if (same) return false;
    const int number = gDemo.number + 1;
    gDemo = {};
    gDemo.started = true;
    gDemo.number = number;
    gDemo.leftSeen = gLeft;
    gDemo.timeline = timeline;
    gDemo.entry = entry;
    gDemo.firstFrame = gDemo.lastFrame = frame;
    gPathAt = gPathEnd = 0;
    return true;
}

void StartScene(u64 player, int entry, u64 list, int total) {
    ++gCount.scenes;
    gCart = 0;                           // looked for anew in every scene
    gDemo.movieSteps = gDemo.firstFrame > static_cast<float>(kMovieHasPlayed) ? kMovieFrames : 0;
    gDemo.demo = Resolve(player, entry, list, gDemo.scene, gDemo.unresolved) ? gDemo.scene.demo : 0;
    const ButtonName button = SkipButton(false);
    std::snprintf(gHintText, sizeof gHintText, "Fast forward to the end: %s", button.text[0] ? button.text : "the game's cutscene skip button");
    Write("cutscene %d (#%d) began: entry %d%s%s, kind %d/%d, frame %.1f of %d, %s; skip button %s", gDemo.demo, gDemo.number, entry,
          gDemo.unresolved[0] ? " NOT resolved: " : "", gDemo.unresolved, static_cast<int>(gDemo.scene.kind), static_cast<int>(gDemo.scene.kindValue),
          gDemo.firstFrame, total, Where().text, button.text);
}

// The step after a move: has the scene gone there? Then on to the next stop, if there is one.
void MoveOn(u64 timeline, float frame) {
    const bool there = frame >= gDemo.movedTo;
    const float next = there && gPathAt < gPathEnd ? gPath[gPathAt++] : 0;
    // a stop that the scene has passed by itself in the meantime needs no move
    if (next > 0 && (frame >= next || MoveTo(timeline, next))) {
        gDemo.movedTo = next;
        return;
    }
    Write("cutscene %d (#%d): one step after the skip: frame %.1f of %d%s", gDemo.demo, gDemo.number, frame, gDemo.total,
          next > 0 ? ", NOT MOVED on to the next stop" : there ? "" : ", NOT MOVED");
    gDemo.movedTo = 0;
    gPathAt = gPathEnd = 0;
}

void CountSkip(int demo, bool automatic, i64 now) {
    ++gCount.skips;
    gCount.autoSkips += automatic;
    gSkippedDemo = demo;
    gAfterUntil = now + kAfterMs;
    gSkippedAt = now;                    // from here on Watch looks for its end
    gLast = {true, true, demo, Why::AlreadySkipped};
}

// The game's request sets the mark and stops all sounds. The game fades the picture out, moves the scene to its end and goes on with the ending.
void LeaveStaffRoll(u64 player, u64 timeline, const DemoView& v, bool automatic, i64 now) {
    bool done = lwy::Write(player + kAllowedMark, u8{1});
    if (done) {
        Call<void>(kLeaveRoll, player);
        u8 leave;
        done = Read(player + kLeaveMark, leave) && leave;
        if (!done) lwy::Write(player + kAllowedMark, u8{0});
    }
    if (!done) {
        Write("cutscene %d (#%d): left alone at the last moment: the game did not take the request", v.demo, gDemo.number);
        return;
    }
    gRollTimeline = timeline;
    CountSkip(v.demo, automatic, now);
    Tell("staff roll %d left at frame %.0f of %d (%s)", v.demo, v.frame, v.total, automatic ? "auto skip" : "button");
}

// Moves the cutscene to its last second and silences what it was playing. The game does the rest.
void SkipScene(u64 player, int entry, u64 list, u64 timeline, const DemoView& v, i64 now) {
    const bool automatic = !gDemo.pressed, cart = v.demo == kCartScene;
    gDemo.pressed = false;
    gDemo.skipped = true;                // once per cutscene, whatever happens below
    gHint[0] = 0;
    Scene e;
    char text[80];
    i32 state;
    const char* problem = Resolve(player, entry, list, e, text) ? nullptr : text;
    if (!problem && e.demo != v.demo) problem = "it is another one now";
    if (!problem && (!Read(player + kPlayerState, state) || state != kPlaying)) problem = "it is not playing any more";
    if (!problem && In(kStaffRolls, v.demo)) {
        LeaveStaffRoll(player, timeline, v, automatic, now);
        return;
    }
    const float to = static_cast<float>(v.total - kLastFrames);
    if (!problem && cart && !CartReady()) problem = "the cart is not ready any more";
    if (!problem && !Stops(timeline, v.frame, to)) problem = "too many stops on the way";
    if (!problem) {
        gPath[gPathEnd++] = to;
        gDemo.movedTo = gPath[gPathAt++];
        if (!MoveTo(timeline, gDemo.movedTo)) problem = "its play position could not be changed";
    }
    if (problem) {
        gDemo.movedTo = 0;
        gPathAt = gPathEnd = 0;
        Write("cutscene %d (#%d): left alone at the last moment: %s", v.demo, gDemo.number, problem);
        return;
    }
    Tell("cutscene %d (#%d) skipped: frame %.1f to %.0f of %d (%s), stops on the way %d; %s", v.demo, gDemo.number, v.frame, to, v.total,
         automatic ? "auto skip" : "button", gPathEnd - gPathAt, Where().text);
    if (cart) MoveCart(to - v.frame);

    SoundCount sound;
    if (const u64 sounds = Singleton(kSounds)) {
        if (!In(kNoSkipSound, v.demo)) Call<void>(kSkipSound, sounds, v.demo);
        sound = CollectSounds(timeline, MusicToStop(v.demo));                        // every lock is released again here
        for (int i = 0; i < sound.ids; ++i) Call<void>(kStopSound, sounds, sounds, gSoundIds[i], kFadeMs);
    }
    gCount.sounds += sound.ids;
    CountSkip(v.demo, automatic, now);
    Write("cutscene %d (#%d): sounds stopped %d (own music %d), music and map sounds left %d (from %d units, not readable %d)", v.demo, gDemo.number,
          sound.ids, sound.ownMusic, sound.left, sound.units, sound.notReadable);
}

void ReadPlace(DemoView& v) {            // quest, stage, open windows, is the scene loaded
    const u64 quest = Singleton(kQuest), area = Singleton(kArea), gui = Singleton(kGui), textures = Singleton(kTextures);
    i32 active;
    u8 closed, message, loaded;
    if (!quest || !Get(quest + kQuestId, v.quest) || !Read(quest + kQuestActive, active)) v.unresolved = v.unresolved ? v.unresolved : "the quest";
    if (!area || !Get(area + kAreaStage, v.stage)) v.unresolved = v.unresolved ? v.unresolved : "the stage";
    else if (v.stage <= 0) v.unresolved = v.unresolved ? v.unresolved : "no stage is loaded";
    v.inputClosed = !gui || !Read(gui + 0x146CA, closed) || closed || !Read(gui + 0x146C0, message) || message;
    v.loaded = textures && Read(textures + 0x219C5D, loaded) && loaded == 1;
}

void UpdateHint(Why why, i64 now) {
    gHint[0] = 0;
    gHintAt = now;
    if (!gConfig.showHint) return;
    if (!gConfig.autoSkip && why != Why::InputClosed && OnlyWaits(why)) {
        if (!gDemo.hintSince) gDemo.hintSince = now;
        if (gDemo.pressed) SetHint("Fast forward in a moment...");
        else if (now - gDemo.hintSince < kHintMs) SetHint(gHintText);
    } else if (gDemo.refusedAt && now - gDemo.refusedAt < kRefusedMs && NeverSkipped(why))      // pressed in a cutscene that stays
        std::snprintf(gHint, sizeof gHint, "This one can't be skipped: %s", Reason(why, false));
}

void AfterStep(u64 player) {             // after the game's own step of a playing cutscene
    if (!gReady) return;
    if (!gConfig.enabled) {
        gDemo.started = gDemo.pressed = false;
        gHint[0] = 0;
        return;
    }
    if (Singleton(kPlayer) != player) return;
    u8 object[0x6B0];
    if (!Read(player, object)) {
        gHint[0] = 0;
        return;
    }
    auto number = [&](u64 at) { i32 n; std::memcpy(&n, object + at, sizeof n); return n; };
    auto pointer = [&](u64 at) { u64 p; std::memcpy(&p, object + at, sizeof p); return p; };
    const i64 now = Now();
    const u64 timeline = pointer(kPlayerTimeline), list = pointer(0xA0);
    float frame;
    const bool alive = TimelinePlays(timeline, frame);
    const int state = number(kPlayerState), entry = number(0x5C), total = number(0x6C);
    if (state != kPlaying) {             // the game ended the cutscene in this very step
        if (frame > 0) gDemo.lastFrame = frame;
        gHint[0] = 0;
        return;
    }
    if (Begin(timeline, entry, frame)) {
        if (Check(kOwnSkip)) {           // the other mod may have been loaded after this one
            SwitchOff(kOtherSkipMod);
            return;
        }
        StartScene(player, entry, list, total);
    }
    ++gDemo.steps;
    gDemo.lastFrame = frame;
    gDemo.total = total;
    if (gDemo.movedTo > 0) MoveOn(timeline, frame);

    DemoView v;
    v.state = state;
    v.alive = alive;
    v.frame = frame;
    v.total = total;
    v.demo = gDemo.demo;
    v.unresolved = gDemo.unresolved[0] ? gDemo.unresolved : nullptr;
    v.skipped = gDemo.skipped;
    v.kind = gDemo.scene.kind;
    v.kindValue = gDemo.scene.kindValue;
    v.replay = object[0x4D3];
    v.stopping = object[kAllowedMark];
    v.closing = object[kLeaveMark];
    v.closing2 = object[0x4F0];
    v.voted = object[0x90];
    v.fading = object[0x6A8];
    v.gameSkips = alive && Call<u8>(kGameSkips, player);
    if (In(kStaffRolls, v.demo)) {
        v.rollKnown = gRollKnown;
        const u64 movie = Singleton(kMovie);
        i32 playing;
        gDemo.movieSteps += movie && Read(movie + 0x64, playing) && playing == 3;
        v.movieSteps = gDemo.movieSteps;
    }
    if (v.demo == kCartScene && !v.skipped) {
        v.cartKnown = gCartKnown;
        // not searched for any longer than ten seconds: a search that finds nothing goes through every unit of the map
        v.cartReady = gCartKnown && (gCart || frame <= gDemo.firstFrame + static_cast<float>(kCartGiveUp)) && CartReady();
    }
    ReadPlace(v);

    Why why = CheckScene(v);
    if (why == Why::Ready) why = CheckMoment(v, gConfig);
    if (why != gDemo.why || gDemo.steps == 1) {
        gDemo.why = why;
        if (why != Why::AlreadySkipped) gLast = {true, false, v.demo, why};
        Write("cutscene %d (#%d): frame %.1f of %d: %s - %s%s%s", v.demo, gDemo.number, frame, v.total, NameOf(why), Reason(why, false),
              why == Why::Unresolved ? ": " : "", why == Why::Unresolved && v.unresolved ? v.unresolved : "");
    }
    if (why == Why::GameHandles) {       // the game's own skip works here: not even the button is looked at
        gDemo.pressed = false;
        gHint[0] = 0;
        return;
    }

    // Only a press after a frame without one counts, so a button pressed before the cutscene began does nothing.
    const bool down = Call<u8>(kCommandPressed, kSkipCommand) && !v.inputClosed;
    if (!down) gDemo.idleSeen = true;
    else if (gDemo.idleSeen) {
        gDemo.pressed = true;
        ++gDemo.presses;
        ++gCount.presses;
        Write("cutscene %d (#%d): skip button pressed at frame %.1f of %d (%s)", v.demo, gDemo.number, frame, v.total, NameOf(why));
    }
    if (gDemo.pressed && !OnlyWaits(why)) {
        gDemo.pressed = false;
        gDemo.refusedAt = now;
        ++gCount.refused;
        Write("cutscene %d (#%d): the press did nothing here (%s)", v.demo, gDemo.number, NameOf(why));
    }
    if (why == Why::Ready && (gConfig.autoSkip || gDemo.pressed)) SkipScene(player, entry, list, timeline, v, now);
    else UpdateHint(why, now);
}

// While a staff roll is being left, "allowed" also makes the step open the game's "hold to skip" on a button press. true = such a button was
// pressed on this frame, so the step runs once without looking at the marks. This goes on when the mod is switched off in between.
bool HoldRoll(u64 player) {
    i32 state;
    u8 leave;
    if (!gRollTimeline) return false;
    if (!Read(player + kPlayerState, state) || state != kPlaying || Ptr(player + kPlayerTimeline) != gRollTimeline ||
        !Read(player + kLeaveMark, leave) || !leave) {
        gRollTimeline = 0;
        return false;
    }
    return Call<u8>(kPromptButton) && lwy::Write(player + kAllowedMark, u8{0});
}

void OnStep(u64 player) {
    bool held;
    {
        Locked lock;
        held = HoldRoll(player);
    }
    gStep(player);
    Locked lock;
    // the game clears both marks when the scene is over; until then "allowed" is set again
    u8 leave;
    if (held && Read(player + kLeaveMark, leave) && leave) lwy::Write(player + kAllowedMark, u8{1});
    AfterStep(player);
}

void Counters() {
    Write("so far: cutscenes %d, skipped by this mod %d (auto %d), closed cleanly %d, not closed %d, played to the end %d, ended by the game %d, "
          "presses %d, presses that did nothing %d, sounds stopped %d", gCount.scenes, gCount.skips, gCount.autoSkips, gCount.closed, gCount.stuck,
          gCount.played, gCount.ended, gCount.presses, gCount.refused, gCount.sounds);
}

void FollowSkip(i64 now) {               // for the log: what comes after a skip
    static int stage = -1, actions;
    static i32 cart[3];
    static i64 of;
    static ActionWatch watch;
    if (!gDetail.load(std::memory_order_relaxed) || now >= gAfterUntil) {
        stage = StageNow();
        return;
    }
    if (of != gAfterUntil) {
        of = gAfterUntil;
        actions = 0;
        watch.Reset();
    }
    if (const int s = StageNow(); s != stage) {
        Write("after the skip of %d: stage %d to %d", gSkippedDemo, stage, s);
        stage = s;
    }
    if (Action before, after; watch.Poll(MainPlayer(), before, after) && actions < 3) {
        ++actions;
        Write("after the skip of %d: hunter action %d:%d", gSkippedDemo, after.set, after.id);
    }
    i32 c[3] = {};
    if (gSkippedDemo == kCartScene && IsCart(gCart) && Read(gCart + kCartState, c[0]) && Read(gCart + 0xCD0, c[1]) && Read(gCart + kCartPart, c[2]) &&
        std::memcmp(c, cart, sizeof c) != 0) {
        Write("after the skip of %d: cart state %d/%d/%d", gSkippedDemo, c[0], c[1], c[2]);
        std::memcpy(cart, c, sizeof c);
    }
}

void Watch(i64 now) {                    // every frame: the state of the cutscene player between the steps
    static int last = -1;
    const u64 player = Singleton(kPlayer);
    i32 state;
    if (!player || !Read(player + kPlayerState, state)) return;
    if (state != kPlaying) {
        gLeft = static_cast<int>(static_cast<u32>(gLeft) + 1);
        gHint[0] = 0;
    }
    if (state != last) {
        Write("cutscene player: state %d to %d", last, state);
        if (last == kPlaying) {
            if (!gDemo.skipped && gDemo.steps > 0 && gConfig.enabled) {
                const bool played = gDemo.total > 0 && gDemo.lastFrame >= static_cast<float>(gDemo.total - 2);
                ++(played ? gCount.played : gCount.ended);
                Write("cutscene %d (#%d) %s: last frame %.1f of %d, presses %d, last reason %s", gDemo.demo, gDemo.number,
                      played ? "played to its end" : "was ended by the game (its own skip, or it was cut)", gDemo.lastFrame, gDemo.total,
                      gDemo.presses, NameOf(gDemo.why));
            }
            Counters();
        }
        last = state;
    }
    if (gSkippedAt && (state <= 4 || state == 8) && state >= 0) {
        ++gCount.closed;
        Write("cutscene %d: closed %lld ms after the skip (state %d); %s", gSkippedDemo,
              static_cast<long long>(now - gSkippedAt), state, Where().text);
        gSkippedAt = 0;
    } else if (gSkippedAt && now - gSkippedAt > kStuckMs) {
        gSkippedAt = 0;
        ++gCount.stuck;
        Tell("cutscene %d did not close within %d seconds after it was skipped (state %d). Add %d to BlockedDemoIds to watch it from now on.",
             gSkippedDemo, static_cast<int>(kStuckMs / 1000), state, gSkippedDemo);
    }
    FollowSkip(now);
}

// ---------- walks: the rules ----------
enum class Guide { None, Walk, Line, Talk };
constexpr const char* kGuideNames[] = {"None", "Walk", "Line", "Talk"};
struct GuideView {
    bool walk = false;                   // the script makes the hunter walk
    i64 sinceWalk = 0;                   // ms since it last did
    bool inQuest = false;                // or on an expedition
    bool guidedQuest = false;            // it is one of the two first quests
    int story = 0;                       // how far the story is, while no quest runs (0 = not known, or in a quest)
    bool line = false;                   // the guide's lines at the edge of the screen
    bool talk = false;                   // the text window
    i32 talkMode = 0;                    // 0 = pages turned by the player, 1 = goes on by itself, 2 = subtitle of a cutscene
    bool talkFocus = false;              // the text window takes buttons (nothing is open above it)
    bool question = false;               // an answer is wanted
    bool busy = false;                   // a cutscene, a message window or the pause
    bool others = false;                 // other hunters are in the quest
    bool fight = false;                  // a monster is after the hunter
};

constexpr float kLongestStep = 3;        // of one frame, in 60ths of a second (the game itself allows 4)
constexpr i64 kLineAfterWalkMs = 30000;  // in a village, lines count as a part of the walk that long after the last forced walking
constexpr i64 kWalkGapMs = 3000;         // far from the guide the script stops forcing the walk, until they are close again
constexpr i64 kGapMs = 700, kGuidedGapMs = 1500;             // between two lines the speed stays (not in an ordinary quest)
constexpr float kLineSeconds = 3, kPageSeconds = 1;          // game time that a spoken line and a finished page stay at least
// the first tour of Astera, by the number of the story: the walk behind the guide, then more lines without forced walking
constexpr int kTourBegin = 120100, kTourFree = 120600, kTourEnd = 121100;

bool Tour(const GuideView& v) { return !v.inQuest && v.story >= kTourBegin && v.story < kTourEnd; }

Guide KindOf(const GuideView& v) {
    if (v.busy || v.others || v.fight || v.question) return Guide::None;
    if (v.talk && v.talkMode == 2) return Guide::None;
    if (v.talk && v.talkMode == 0) return v.talkFocus ? Guide::Talk : Guide::None;
    const bool tour = Tour(v);
    if (v.walk || (tour && v.story < kTourFree) || (v.guidedQuest && v.sinceWalk <= kWalkGapMs)) return Guide::Walk;
    const bool guided = tour || v.guidedQuest || (!v.inQuest && v.sinceWalk <= kLineAfterWalkMs);
    return guided && (v.line || v.talk) ? Guide::Line : Guide::None;
}

// One press switches the fast forward on, the next one switches it off. While it is switched on, the game is fast whenever KindOf allows it and
// normal in between. The button is also the dash of the hunter. So a press counts only where there is something to fast forward, a button that
// was down from before does not count, and outside the text window (where nobody dashes) only a short press counts.
struct Switch {
    bool wanted = false, on = false;     // switched on; fast on this frame
    bool watching = false, down = false;
    i64 downAt = 0, until = 0;           // the press that waits for its end (0 = none); the end of the gap

    bool Watches(const GuideView& v) const { return on || downAt || KindOf(v) != Guide::None; }       // is the button of interest on this frame?
    void Feed(const GuideView& v, bool isDown, i64 now) {
        const Guide kind = KindOf(v);
        const bool counts = on || kind != Guide::None;
        if (!Watches(v)) watching = false;
        else {
            if (!watching) watching = true;                  // down on the first frame: from before
            else if (isDown && !down && counts) {
                if (kind == Guide::Talk) wanted = !wanted;
                else downAt = now;
            } else if (!isDown && downAt) {                  // switching off also counts when the scene was over before the button was up
                if ((counts || wanted) && now - downAt <= 500) wanted = !wanted;
                downAt = 0;
            }
            down = isDown;
        }
        if (!wanted) {
            on = false;
            until = 0;
        } else if (v.busy || v.others || v.fight || v.question) on = false;
        else if (kind != Guide::None) {
            on = true;
            until = now + (v.guidedQuest || Tour(v) ? kGuidedGapMs : kGapMs);
        } else if ((v.inQuest && !v.guidedQuest) || now >= until) on = false;        // in an ordinary quest a fight may follow at once
    }
    void Stop() {
        wanted = on = watching = false;
        downAt = until = 0;
    }
} gSwitch;

// ---------- the speed of the game ----------
constexpr u64 kTimeLimit = 0x9C, kTimeSeconds = 0xA0, kTimeSpeed = 0xA4;             // of the main object
struct GameSpeed {
    bool set = false;
    u64 main = 0;
    float speed = 1, limit = 0, gameLimit = 0;               // ours, and the game's own limit
    bool foreign = false;                // somebody else changed the speed: hands off until the fast forward is over

    const char* Raise(u64 object, float wanted) {            // null = done, otherwise why not
        float now;
        if (foreign) return "the speed belongs to somebody else";
        if (set && (object != main || !Read(object + kTimeSpeed, now) || now != speed)) {
            PutBack();
            foreign = true;
            return "the speed was changed by somebody else";
        }
        if (!set) {
            float most;
            if (!Read(object + kTimeSpeed, now) || now != 1 || !Read(object + kTimeLimit, most) || !(most >= 1 && most <= 100)) {
                foreign = true;
                return "the speed is not the normal one";
            }
            main = object;
            gameLimit = most;
        } else if (speed == wanted) return nullptr;
        set = true;
        limit = std::min(gameLimit, kLongestStep / wanted);  // the game applies its limit before it multiplies with the speed
        speed = wanted;
        // the limit first: a raised speed is never without it
        if (lwy::Write(main + kTimeLimit, limit) && lwy::Write(main + kTimeSpeed, speed)) return nullptr;
        PutBack();
        foreign = true;
        return "the speed could not be written";
    }
    void Lower() {                       // on every frame that is not fast
        PutBack();
        foreign = false;
    }
    void PutBack() {
        if (!set) return;
        set = false;
        float now;
        if (Read(main + kTimeSpeed, now) && now == speed) lwy::Write(main + kTimeSpeed, 1.0f);
        if (Read(main + kTimeLimit, now) && now == limit) lwy::Write(main + kTimeLimit, gameLimit);
    }
} gSpeed;

// ---------- running where the script makes the hunter walk ----------
constexpr const char* kNotStarted = "not started yet";
const char *gRunProblem = kNotStarted, *gSpeedProblem = kNotStarted, *gLineProblem = kNotStarted, *gPageProblem = kNotStarted;     // null = works
using ScriptFn = void (*)(u64, float);
ScriptFn gScript;                        // the game's own function
i64 gFrameAt, gWalkAt, gWalkFirst;       // the time of this frame; when a script made the hunter walk last, and first
int gRunFrames, gWalkFrames;
bool gStopped;                           // a SharpPluginLoader version took over
constexpr u32 kWalkMark = 0xF3;

u64 OwnHunter() {
    const u64 hunters = Singleton(kHunters);
    return hunters ? Call<u64>(kOwnHunter, hunters) : 0;
}

void AfterScript(u64 self, u64 own, bool had) {
    struct Item { u8 a[0x19], walk, b[0x22], move, c[0x83]; };
    static_assert(sizeof(Item) == 0xC0 && offsetof(Item, walk) == 0x19 && offsetof(Item, move) == 0x3C);
    static Item items[64];
    u64 type;
    i32 count;
    if (gStopped || !gFrameAt || !gConfig.enabled || !Read(self, type) || type != Exe() + kScriptType) return;
    const u64 list = Ptr(self + 0x108);
    if (!list || !Read(self + 0x110, count) || count <= 0 || count > 64 || !Read(list, items, static_cast<std::size_t>(count) * sizeof(Item))) return;
    bool walk = false, moves = false;
    for (int i = 0; i < count; ++i) {
        walk |= items[i].walk != 0;
        moves |= items[i].move != 0;
    }
    if (!walk) return;
    if (gFrameAt - gWalkAt > kWalkGapMs) {
        gWalkFirst = gFrameAt;
        gRunFrames = gWalkFrames = 0;
    }
    gWalkAt = gFrameAt;
    ++gWalkFrames;
    // Not while the script moves the hunter by itself, for a time or until he is there, and not when the mark comes from somewhere else.
    if (!gConfig.run || gRunProblem || had || moves || !own) return;
    u8 still;
    float move;
    const u64 controls = Read(self + 0x19C, still) && still ? Ptr(own + 0x14F8) : 0;
    if (!controls || !Read(controls + 0x4F60, move) || move > 0) return;
    Call<void>(kClearMark, own, kWalkMark);
    ++gRunFrames;
}

void OnScript(u64 self, float seconds) {
    const u64 own = OwnHunter();
    u32 marks;
    // set before the script: it comes from somewhere else (an action, a scene) and stays
    const bool had = own && (!Read(own + 0x8984, marks) || (marks & 1u << (kWalkMark & 31)) != 0);
    gScript(self, seconds);
    Locked lock;
    AfterScript(self, own, had);
}

// ---------- fast forward ----------
struct { char text[200]; i64 at, since; } gWalkHint;         // the line on the screen, when it was confirmed, since when the offer is shown
struct { i64 at; double game; int cut, pages, times; double allGame, allReal; } gFast;       // for the log

u64 Window(u64 at) {                     // a window of the game that is alive, otherwise 0
    const u64 w = Ptr(at);
    return Alive(w) ? w : 0;
}

bool StopVoice(i32 slot) {
    const u64 voices = Singleton(kVoices);
    u8 plays;
    if (slot < 0 || slot >= 2 || !voices || !Read(voices + static_cast<u64>(slot) * 0x1F0 + 0x1F9, plays) || !plays) return false;
    Call<void>(kStopVoice, voices, static_cast<u32>(slot), kFadeMs);
    ++gFast.cut;
    return true;
}

constexpr u64 kWindowState = 0x1D04;     // 2 = open
// The game ends a line when its time is over and its voice has ended. Here only the voice is ended.
void CutLine(u64 gui) {
    const u64 w = gLineProblem ? 0 : Window(gui + 0x14090);
    i32 state, slot;
    float shown, time, limit;
    if (!w || !Read(w + kWindowState, state) || state != 2 || !Read(w + 0x2990, shown) || !(shown >= kLineSeconds)) return;
    if (Read(w + 0x2978, time) && Read(w + 0x297C, limit) && time >= limit && Read(w + 0x2960, slot)) StopVoice(slot);
}
void CutSubtitle(u64 w) {
    i32 state, slot;
    float shown;
    if (gLineProblem || !Read(w + kWindowState, state) || state != 2) return;
    if (Read(w + 0x3B4C, shown) && shown >= kLineSeconds && Read(w + 0x3EB4, slot)) StopVoice(slot);
}

// The text window has a time of its own after which a page turns without a button. It is normally off, and the game writes it anew with every
// message, so only the message on the screen has to be put back.
constexpr u64 kTalkId = 0x28F4, kTalkAuto = 0x3EB8;
struct { u64 window; i32 id; float game; } gPage;

void PutPageBack() {
    const u64 w = gPage.window;
    gPage.window = 0;
    i32 id;
    float now;
    if (w && w == Window(Singleton(kGui) + 0x13E20) && Read(w + kTalkId, id) && id == gPage.id && Read(w + kTalkAuto, now) && now == kPageSeconds)
        lwy::Write(w + kTalkAuto, gPage.game);
}
void TurnPage(u64 w) {
    i32 state, id, typing, flags;
    u8 done;
    float now;
    if (gPageProblem || !Read(w + kWindowState, state) || state != 2 || !Read(w + kTalkId, id) || !Read(w + 0x3F1D, done) || done) return;
    if (gPage.window != w || gPage.id != id) {
        if (!Read(w + kTalkAuto, now)) return;
        gPage = {w, id, now};
        ++gFast.pages;
    }
    if (!(gPage.game > 0 && gPage.game <= kPageSeconds)) lwy::Write(w + kTalkAuto, kPageSeconds);
    const u64 text = Ptr(w + 0x2908);    // all letters at once
    if (text && Read(text + 0x208, typing) && typing == 1 && Read(text + 0x200, flags) && !(flags & 0x800)) lwy::Write(text + 0x200, flags | 0x800);
}

void Ended(i64 now, const char* why) {
    const double real = static_cast<double>(now - gFast.at) / 1000;
    gFast.allReal += real;
    gFast.allGame += gFast.game;
    float speed = 0, limit = 0;          // as they are now
    Get(gSpeed.main + kTimeSpeed, speed);
    Get(gSpeed.main + kTimeLimit, limit);
    Write("fast forward off (%s): speed x%g, longest step %.2f again; it took %.1f s, %.1f s of the game; voices cut %d, messages turned %d; "
          "all in all %d times, %.1f s for %.1f s of the game", why, static_cast<double>(speed), limit, real,
          gFast.game, gFast.cut, gFast.pages, gFast.times, gFast.allReal, gFast.allGame);
}
void End(i64 now, const char* why) {
    const bool was = gSpeed.set;
    gSpeed.Lower();
    PutPageBack();
    if (was) Ended(now, why);
}

// Quests 1 (on Zorah Magdaros) and 2 (the way to Astera) are guided from start to end. Expeditions have no quest number of their own, so
// everything outside the villages and hubs counts as a quest.
bool FirstQuests(bool& inQuest) {
    const u64 quest = Singleton(kQuest), area = Singleton(kArea);
    i32 active, id;
    u8 hub;
    const bool real = !quest || !Read(quest + kQuestActive, active) || active != -1;
    inQuest = real || !area || !Read(area + kAreaHub, hub) || !hub;
    return quest && real && Read(quest + kQuestId, id) && (id == 1 || id == 2);
}
// the mark by which the quest scripts know that a monster is after the hunter; not readable counts as yes
bool Hunted() {
    const u64 own = OwnHunter();
    u32 marks;
    return own && (!Read(own + 0x8938, marks) || (marks & 0x10000));
}
// Another hunter in the quest? The speed would also move what they see: the monsters, and the end of the quest time. Not readable counts as yes.
bool OthersHere() {
    const u64 hunters = Singleton(kHunters);
    if (!hunters) return true;
    const u64 own = Call<u64>(kOwnHunter, hunters);
    for (u64 i = 0; i < 24; ++i) {
        u64 one;
        u8 life;
        if (!Read(hunters + 0x58 + i * 0x740, one)) return true;
        if (one && one != own && (!Read(one + 0xC, life) || (life & 0xE))) return true;
    }
    return false;
}

void LogWalk(bool walk) {
    static bool logged;
    if (walk == logged) return;
    logged = walk;
    if (walk) Write("guided walk began; run in it: %s", gConfig.run && !gRunProblem ? "yes" : "no");
    else Write("guided walk over after %.1f s: %d frames, free to run in %d", static_cast<double>(gWalkAt - gWalkFirst) / 1000,
               gWalkFrames, gRunFrames);
}

void UpdateSpeed(i64 now) {              // before anything of the frame runs
    static i64 storyAt, othersAt;
    static i32 story;
    static bool others, othersLogged;
    static const char* told[4];
    const bool walk = gWalkAt && now - gWalkAt <= 100;
    LogWalk(walk);
    const u64 main = Singleton(kMain), gui = Singleton(kGui);
    if (!gConfig.enabled || !gConfig.fastForward || gSpeedProblem || !main || !gui) {
        gSwitch.Stop();
        End(now, !gConfig.enabled ? "mod switched off" : !gConfig.fastForward ? "switched off in the settings" : "the game's objects are gone");
        gWalkHint.text[0] = 0;
        return;
    }
    GuideView v;
    v.walk = walk;
    v.sinceWalk = gWalkAt ? now - gWalkAt : INT64_MAX;
    u8 paused, step, message, line, shown, q;
    i32 scene;
    const u64 player = Singleton(kPlayer);
    v.busy = !Read(main + 0x8C, paused) || !Read(main + 0x8D, step) || (paused && !step) || !player || !Read(player + kPlayerState, scene) ||
             scene != 0 || !Read(gui + 0x146C0, message) || message;
    v.line = Read(gui + 0x146D2, line) && line;
    const u64 talk = Read(gui + 0x146C8, shown) && shown ? Window(gui + 0x13E20) : 0;
    if (talk) {
        i16 focus, held;
        u32 flags;
        v.talk = Get(talk + 0x3B48, v.talkMode);
        v.talkFocus = Read(talk + 0x22C1, focus) && focus && Read(talk + 0x229C, flags) && !(flags >> 10 & 1);
        v.question = !Read(gui + 0x14712, q) || q || !Read(talk + 0x3F24, held) || held;
    }
    v.guidedQuest = FirstQuests(v.inQuest);
    if (!v.inQuest) {
        if (now - storyAt >= 300) {
            storyAt = now;
            if (!StoryProgress(story)) story = 0;
        }
        v.story = story;
    }
    v.fight = v.inQuest && !v.guidedQuest && Hunted();
    Guide kind = KindOf(v);
    if (kind != Guide::None && v.inQuest) {
        if (now - othersAt > 500) {
            othersAt = now;
            others = OthersHere();
        }
        if (others) {
            v.others = true;
            kind = Guide::None;
            if (!othersLogged) Write("other hunters are in the quest: no fast forward");
        }
        othersLogged = others;
    }

    const bool wanted = gSwitch.wanted;
    gSwitch.Feed(v, gSwitch.Watches(v) && ButtonDown(), now);                        // the button is only looked at when it matters
    if (gSwitch.wanted != wanted) Write("button: fast forward switched %s (%s)", wanted ? "off" : "on", kGuideNames[static_cast<int>(kind)]);
    bool on = gSwitch.on;
    if (on) {
        const bool was = gSpeed.set;
        if (const char* problem = gSpeed.Raise(main, gConfig.speed)) {
            for (const char*& t : told) {
                if (t == problem) break;
                if (t) continue;
                t = problem;
                Tell("no fast forward: %s", problem);
                break;
            }
            on = false;
            if (was) Ended(now, problem);
        } else {
            float seconds;
            if (!was) {
                gFast.at = now;
                gFast.game = 0;
                gFast.cut = gFast.pages = 0;
                ++gFast.times;
                Write("fast forward on (%s): x%g, longest step %.2f (the game's own %.2f), walk %d, line %d, text window %d",
                      kGuideNames[static_cast<int>(kind)], static_cast<double>(gSpeed.speed), gSpeed.limit, gSpeed.gameLimit, walk, v.line,
                      v.talk ? static_cast<int>(v.talkMode) : -1);
            } else if (Read(main + kTimeSeconds, seconds) && seconds > 0 && seconds < 1) gFast.game += static_cast<double>(seconds);
            if (v.line) CutLine(gui);
            if (v.talk && v.talkMode == 1 && kind != Guide::None) CutSubtitle(talk);
            if (kind == Guide::Talk) TurnPage(talk);
        }
    } else End(now, gSwitch.wanted ? "nothing to fast forward" : "button");
    if (kind != Guide::Talk || !on) PutPageBack();

    gWalkHint.at = now;
    gWalkHint.text[0] = 0;
    if (gConfig.showHint && on)
        std::snprintf(gWalkHint.text, sizeof gWalkHint.text, ">> x%g   Stop: %s", static_cast<double>(gConfig.speed), gButtons.text);
    else if (gConfig.showHint && kind == Guide::Walk) {
        if (now - gWalkHint.since > 60000) gWalkHint.since = now;
        if (now - gWalkHint.since < kHintMs) std::snprintf(gWalkHint.text, sizeof gWalkHint.text, "Fast forward (tap): %s", gButtons.text);
    }
}

// ---------- the line over the game ----------
const char* LineToDraw(i64 now) {
    if (gHint[0] && now - gHintAt <= 500) return gHint;
    return gWalkHint.text[0] && now - gWalkHint.at <= 500 ? gWalkHint.text : nullptr;
}
void Draw(const Canvas& c) {
    char text[200] = "";
    {
        Locked lock;
        if (const char* line = LineToDraw(Now())) std::snprintf(text, sizeof text, "%s", line);
    }
    if (text[0]) DrawLabel(c, 24 * c.unit, 24 * c.unit, text, 0.5f);
}

// ---------- the lines in the menu ----------
void StateLine(char* to, int size, bool ja) {
    Locked lock;
    if (gReady) {
        const ButtonName b = SkipButton(ja);
        const char* form = ja ? "ボタン：%s。ムービーの最後の 1 秒まで早送りします。" : "Button: %s. Jumps to the last second of the cutscene.";
        std::snprintf(to, static_cast<std::size_t>(size), form,
                      b.text[0] ? b.text : ja ? "キーボードの X、START（Options、Menu）" : "keyboard X, START (Options, Menu)");
    } else std::snprintf(to, static_cast<std::size_t>(size), LWY_WARN "%s%s", ja ? "止まっています：" : "Off: ", gOffReason);
    auto more = [&](const char* text, const char* what) {
        const std::size_t n = std::strlen(to);
        std::snprintf(to + n, static_cast<std::size_t>(size) - n, "\n" LWY_WARN "%s%s", text, what);
    };
    if (gSpeedProblem || gRunProblem)
        more(ja ? "歩く場面と会話：ゲームの処理がいつもと違うので、使えないものがあります。"
                : "Walks and conversations: not everything works here: the game's code is not as expected.", "");
    if (gButtons.bad[0]) more(ja ? "知らないボタンの名前：" : "Unknown button: ", gButtons.bad);
}
void LastLine(char* to, int size, bool ja) {
    Locked lock;
    to[0] = 0;
    if (gLast.any)
        std::snprintf(to, static_cast<std::size_t>(size), "%s%d, %s", ja ? "最後のムービー：" : "Last cutscene: ", gLast.demo,
                      !gLast.skipped ? Reason(gLast.why, ja) : ja ? "飛ばしました" : "skipped");
    for (const Ids* list : {&gDemoIds, &gQuestIds}) {
        const std::size_t n = std::strlen(to);
        if (list->ignored[0])
            std::snprintf(to + n, static_cast<std::size_t>(size) - n, "%s" LWY_WARN "%s%s", n ? "\n" : "",
                          ja ? "番号ではないので無視しました：" : "Not a number, ignored: ", list->ignored);
    }
}

// ---------- start, every frame, end ----------
bool Start() {
    Locked lock;
    const char* scene = Check(kOwnSkip) ? kOtherSkipMod : CheckAll(kSceneCode, kSceneWays);
    const char* roll = CheckAll(kRollCode, kRollWays);
    const char* cart = CheckAll(kCartCode, kCartWays, kCartEntries);
    const char* script = CheckAll(kScriptCode, kScriptWays, kScriptEntries);
    gRunProblem = script ? script : Check(kRunCode);
    gSpeedProblem = script ? script : CheckAll(kSpeedCode, kSpeedWays);
    gLineProblem = gSpeedProblem ? gSpeedProblem : CheckAll(kLineCode, kLineWays);
    gPageProblem = gSpeedProblem ? gSpeedProblem : Check(kPageCode);
    gRollKnown = !roll;
    gCartKnown = !cart;

    constexpr HookSpot kStepSpot{kStep, {0x40, 0x55, 0x53, 0x48, 0x8D, 0x6C, 0x24, 0xF8, 0x48, 0x81, 0xEC, 0x08, 0x01, 0x00, 0x00, 0x48}, 8};
    constexpr HookSpot kScriptSpot{kScript, {0x40, 0x53, 0x57, 0x41, 0x54, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0xF9, 0x48, 0x89, 0x6C, 0x24}, 9};
    HookRequest hooks[2] = {};
    int count = 0;
    if (!scene) hooks[count++] = {kStepSpot, reinterpret_cast<void*>(&OnStep), reinterpret_cast<void**>(&gStep), "cutscene step", {}};
    if (!script) hooks[count++] = {kScriptSpot, reinterpret_cast<void*>(&OnScript), reinterpret_cast<void**>(&gScript), "quest script", {}};
    for (HookRequest& h : hooks) h.spot.address += Exe();
    if (!InstallHooks(hooks, count) && count > 1) for (HookRequest& h : hooks) InstallHooks(&h, 1);      // the two parts do not need each other
    if (!scene && !gStep) scene = "no hook";
    if (!script && !gScript) gRunProblem = gSpeedProblem = gLineProblem = gPageProblem = "the hook could not be set";

    gReady = !scene;
    if (scene) std::snprintf(gOffReason, sizeof gOffReason, scene == kOtherSkipMod ? "%s" : "the game's code is not as expected (%s)", scene);
    auto text = [](const char* problem) { return problem ? problem : "ok"; };
    Log("cutscenes: %s%s", scene ? "OFF, nothing is changed: " : "ready", scene ? scene : "");
    Log("special scenes: staff rolls %s, cart of quest 301 %s", text(roll), text(cart));
    Log("walks and conversations: run %s, speed %s, lines %s, pages %s", text(gRunProblem), text(gSpeedProblem), text(gLineProblem),
        text(gPageProblem));
    return !scene || !gRunProblem || !gSpeedProblem;
}

void Tick() {
    Locked lock;
    const i64 now = Now();
    gFrameAt = now;
    UpdateSpeed(now);
    if (gReady) Watch(now);
    // what the step of this frame has to say must be drawn in this frame, so the overlay is on for the whole cutscene
    static bool drawing;
    i32 state;
    const u64 player = Singleton(kPlayer);
    const bool scene = gReady && player && Read(player + kPlayerState, state) && state != 0;
    if (const bool draw = gConfig.showHint && (scene || LineToDraw(now)); draw != drawing) {
        drawing = draw;
        SetOverlay(draw ? Draw : nullptr);
    }
    WriteNotes();
}

void Stop() {                            // a SharpPluginLoader version appeared
    Locked lock;
    gStopped = true;
    gReady = false;
    gSpeed.Lower();
    PutPageBack();
    SetOverlay(nullptr);
    Counters();
    WriteNotes();
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "SkipCutscenes", .version = MOD_VERSION, .splDll = "SkipCutscenes.dll",
    .titleEn = "Skip Unskippable Cutscenes", .titleJa = "飛ばせないムービーを飛ばす",
    .aboutEn = "Lets you skip cutscenes the game does not let you skip, with the usual button.",
    .aboutJa = "ゲームでは飛ばせないムービーを、いつものボタンで飛ばせます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .changedWhileOff = true};
