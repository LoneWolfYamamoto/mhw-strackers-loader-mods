// lwy_base.h - the shared base (version 2) of LoneWolfYamamoto's native plugins for Stracker's Loader (MHW:IB 15.23, build 421810).
//
// What it does for a mod:
//   - DllMain only pins the DLL and starts one worker thread (Stracker's Loader loads plugins from inside a DllMain, so nothing else
//     may happen there).
//   - The worker checks the game build, waits until the game's main object exists, looks for a SharpPluginLoader version of the same
//     mod (then this one stays off), and installs the per-frame call. After that it only reads and writes the ini file.
//   - The per-frame call: the game's main object gets a private copy of its own method table with one entry replaced. No byte of the
//     game's code or read-only data is changed by this part.
//   - One table of settings gives the ini file, its default text, the limits and the page in the F5 menu.
//   - All callbacks of a mod (changed, start, tick, stop, press) run in the game's main thread. A mod needs no locks for its own data,
//     except for data that a hook uses, because the game may call a hooked function from another thread.
//   - Safe reads and writes through ReadProcessMemory / WriteProcessMemory on the own process: a wrong address gives false, not a crash.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace lwy {

// ---------- settings: one table per mod ----------
enum class Kind : std::uint32_t {
    Bool,       // 0 or 1
    Int, Float, // low..high; the menu shows a slider that moves by "step"
    Choice,     // 0..n-1, texts in choicesEn / choicesJa. "low" = the number of the first one in the ini, e.g. 1 for 1..n there
    Key,        // a key, in the ini as text ("Ctrl+End", "" = none); value = virtual key code + kCtrl / kShift / kAlt
                // A key without a name of its own is written with its number: "0xE2"
    Text,       // a text (for lists such as "3:100, 3:101"), any letters but line breaks. In the ini file:
                //   Key=3000-3999; 63000-63999      ; and # belong to the text. Only with a blank or tab before them they begin a comment
                //   Key="[Pouch] Done ; {n} kinds"  between quotes everything counts, also blanks at the ends
                //   Key="one", "two"                when more than a comment stands behind the second quote, all of it is the text, with its quotes
                // The base writes the quotes where they are needed, also in the first file; a " inside such a text becomes '
    Button,     // menu only: press() is called in the next tick
    Status,     // menu only: a line of text that status() writes
    Heading,    // menu only: a heading above the next items. With an empty "en" only a small gap: the next items do not belong to the heading
                // before it any more (its fold or its box for many switches ends there)
    Panel,      // menu only: panel() draws this part of the page itself, with the functions of "Ui" (below)
};
constexpr int kCtrl = 0x100, kShift = 0x200, kAlt = 0x400;
constexpr std::uint32_t kIniOnly = 1;        // Setting::flags: not shown in the menu
constexpr std::uint32_t kAdvanced = 2;       // shown in the menu under "More settings"
constexpr std::uint32_t kNextStart = 4;      // the menu says that a change counts from the next start of the game
constexpr std::uint32_t kFold = 8;           // Heading: the rows below it, up to the next heading, are folded away at first
constexpr std::uint32_t kMenuOnly = 16;      // not in the ini file, e.g. one slider that sets several others. A Bool of this kind may have the value
                                             // kSome: "some of them are on", a filled square. The next click makes it 1
constexpr std::uint32_t kOutsideIsOne = 32;  // Float, a speed: a number outside of the limits in the ini gives 1, not the nearest limit
constexpr std::uint32_t kInPanel = 64;       // in the ini file, but no row of its own: a Panel shows it. "Reset to default" counts for it
constexpr std::uint32_t kSub = 128;           // the row stands a little to the right: it belongs to the one above
// "Reset to default" at the end of the page puts back every setting with a row or in a Panel, but not the switch "Enabled" at the top and not
// WriteLog. As in the C# version of the mod, a setting can be left out, or counted although it is only in the ini file. Nothing to put back: no button
constexpr std::uint32_t kKeep = 256;          // "Reset to default" leaves it as it is, e.g. "Start in first person", a box for the moment
constexpr std::uint32_t kReset = 512;         // together with kIniOnly: "Reset to default" counts for it
constexpr std::uint32_t kOneKey = 1024;       // Key: the menu takes one key without Ctrl, Shift and Alt, and none of these three. The ini file can still name them
constexpr std::uint32_t kOpen = 2048;         // Heading: its many boxes (five or more in a row) are open at first, not folded away
constexpr double kSome = 0.5;
// In the text of a Status: a line that begins with this is orange, a warning. "Works.\n" LWY_WARN "Unknown button: X"
#define LWY_WARN "\x01"

struct Ui;

// Keep the order and the types: the menu of one DLL reads the tables of the others (see kProtocol). A new field takes the place of "spare".
// At most 191 entries in one table, 32 of them Text, each with a buffer of 1 to 1024 bytes. Otherwise the mod does nothing and the log says why.
struct Setting {
    const char* section = "";    // of the ini file
    const char* key = "";        // section + key must be unique in the mod
    Kind kind = Kind::Bool;
    std::uint32_t flags = 0;
    double value = 0;            // the current value (game thread). Give the default here; the base remembers it
    double low = 0, high = 1, step = 1;
    double menuLow = 0, menuHigh = 0, menuStep = 0;     // Int, Float: only for the slider in the menu, when it should cover less than low..high or
                                 // move in other steps. menuLow and menuHigh both 0 = low, high; menuStep 0 = step.
                                 // A value outside of menuLow..menuHigh (from the ini file) stays as it is until the slider is moved
    const char *en = "", *ja = "";              // name in the menu
    const char *helpEn = "", *helpJa = "";      // one or two short sentences: the menu shows them at the (?) next to the name, helpEn is also the comment in the ini
    const char *formatEn = "", *formatJa = "";  // printf format for the number, e.g. "x%.2f"; "" = "%g"
    const char* const* choicesEn = nullptr;     // Choice: ends with nullptr
    const char* const* choicesJa = nullptr;
    char* text = nullptr;        // Text: the mod's own buffer (game thread), holds the default at the start; always ends with 0
    std::uint32_t textSize = 0;
    std::uint32_t reserved = 0;
    void (*press)() = nullptr;                              // Button
    void (*status)(char* to, int size, bool ja) = nullptr;  // Status: UTF-8, one or more lines (LWY_WARN), called while the menu shows the page, also when
                                                            // the mod is off or stopped. Must be quick, reads only
    // filled in by the base
    double standard = 0;                 // the default
    const char* standardText = nullptr;  // the default of a Text
    std::uint32_t pressed = 0;           // raised by the menu; the owner's next tick calls press()
    std::uint32_t panelError = 0;        // written by the menu: the error code of a crash inside of panel(), status() or grey(). Then it is not called
                                         // any more: this row says so, everything else goes on

    // Int, Float: how the menu shows the number. The value itself, its limits and the ini file stay as they are.
    double menuTimes = 0;                       // it shows the value times this: 100 and "%.0f%%" give 50% for 0.5. 0 = 1
    const char *lowEn = "", *lowJa = "";        // shown instead of the number while the value is "low", e.g. "off", "as in the game"
    const char *highEn = "", *highJa = "";      // the same for "high"
    const char *defaultEn = "", *defaultJa = "";    // what stands behind the word "default", when it should not be the number as the slider shows it
    const char* iniHelp = "";                   // the comment in the ini instead of helpEn, e.g. "1 is ..." where the menu says "100% is ..."
    // All kinds with a value, and Button: null = the row can be used. A text = it is grey now and cannot be changed (its value stays and counts), and
    // the text stands below it in orange; "" = only grey, e.g. while the switch that it belongs to is off. A text constant. Called like status()
    const char* (*grey)(bool ja) = nullptr;
    void (*panel)(const Ui& ui) = nullptr;      // Panel
    std::uint32_t cut = 0;                      // Text, written by the base: 1 = the text in the ini file is longer than the buffer, "text" is only its
                                                // beginning. A mod that puts its texts in order must then leave it alone, or the rest of the file's
                                                // text is lost. The menu does not change it either: the row is grey and says so. 0 again when the
                                                // file is right, or after "Reset to default"
    std::uint32_t spare0 = 0;
    std::uint64_t spare[4] = {};
    bool On() const { return value != 0; }
    int I() const { return static_cast<int>(value); }
    float F() const { return static_cast<float>(value); }
};
static_assert(sizeof(Setting) == 320);           // the same in every DLL

// ---------- what a mod gives to the base ----------
struct Mod {
    const char* name;             // file name of the DLL without ".dll"; also the name of the ini and log file
    const char* version;
    const char* splDll;           // file name of the SharpPluginLoader version of the same mod, e.g. "SnsBurstFirst.dll"
    const char *titleEn, *titleJa;
    const char *aboutEn, *aboutJa;               // one or two sentences for the menu
    Setting* settings;            // [Settings] WriteLog is added by the base
    int settingCount;
    void (*changed)();            // the settings were read or changed; also called once before start(). May be null
                                  // Not called any more after stop(). After start() said no or StopWorking(): see changedWhileOff
    bool (*start)();              // once, before the first tick: checks and hooks. false = the mod does nothing (it logs why). May be null
    void (*tick)();               // once per frame, before the game's own update
    void (*stop)();               // once, when a SharpPluginLoader version appears while the game runs: put changed values back. May be null
    void (*offTick)() = nullptr;  // once per frame instead of tick() while the mod does nothing, because start() said no or after StopWorking(). For its
                                  // key: a press can say why nothing happens (KeyPressed, Notice). It changes nothing in the game. May be null
    bool changedWhileOff = false; // changed() goes on while the mod does nothing. For a mod with rows that stand for other settings (kMenuOnly): they
                                  // can still be clicked then, and only changed() brings that into the ini file. It must not touch the game
};
extern const Mod kMod;            // defined by the mod
void StopWorking(const char* why);    // game thread: from now on the mod does nothing until the game is restarted. Logs why, the menu shows it, and
                                      // only status(), grey(), panel(), offTick() and perhaps changed() are called any more. The mod puts changed
                                      // values back before this

// ---------- the game ----------
constexpr std::uint32_t kBuild421810 = 0x66D13CB6;       // PE timestamp of MonsterHunterWorld.exe, build 421810
constexpr std::uint64_t kMainPtr = 0x51C4148;            // -> sMhMain
constexpr std::uint64_t kUnitPtr = 0x51238C8;            // -> sMhUnit (only looked at for the log)
constexpr std::uint64_t kPlayerPtr = 0x500ECA0;          // -> sPlayer
constexpr std::uint64_t kMainTable = 0x33FA9B8;          // sMhMain's method table
constexpr int kMainTableSize = 20, kUpdateSlot = 6;      // entries of the table; entry 6 is the update the game calls every frame
constexpr std::uint64_t kMainDelete = 0x1AEF390, kMainSlot3 = 0x1AF0090, kMainUpdate = 0x1AF2B60;   // entries 0, 3 and 6

std::uint64_t Exe();                                     // base address of the game's exe

// ---------- memory ----------
bool Read(std::uint64_t address, void* to, std::size_t size);
bool Write(std::uint64_t address, const void* from, std::size_t size);       // refuses the exe image
template <class T> bool Read(std::uint64_t address, T& to) { return Read(address, &to, sizeof(T)); }
template <class T> bool Write(std::uint64_t address, const T& from) { return Write(address, &from, sizeof(T)); }
inline bool Plausible(std::uint64_t p) { return p >= 0x10000 && p < 0x7FFFFFFF0000ull && (p & 7) == 0; }
std::uint64_t Ptr(std::uint64_t address);                // the pointer stored there; 0 when unreadable or not a pointer
bool ReadText(std::uint64_t address, char* to, int size);    // printable ASCII, always ends with 0

// ---------- hunter ----------
std::uint64_t MainPlayer();                              // the own hunter, 0 when there is none
std::uint64_t WeaponOf(std::uint64_t player);            // the weapon object in use, 0 when there is none
int WeaponType(std::uint64_t weapon);                    // 0 = Great Sword, 1 = Sword & Shield ... 13 = Light Bowgun, -1 = unknown
struct Action { int set = -1, id = -1; };
bool CurrentAction(std::uint64_t player, Action& a);     // the action that runs now

// ---------- settings ----------
// A change (menu or SettingChanged) is in the ini file about half a second after the last one. Only the values that were changed are written.
// A number outside of low..high in the file gives the nearest one; what is not a number (or not a whole one for Int) gives the default.
// When the file is changed by an editor at the same time, both changes are kept; for the same setting the one made in the game counts.
// A file that cannot take the change (64 KB or more, zero bytes, broken UTF-16) stays as it is: the change counts until the file is saved again.
void SettingChanged();                                   // game thread: the mod itself changed a Setting::value; the ini file gets it, then comes changed()
int KeyFromName(const char* name);                       // "Ctrl+End" -> 0x100 + VK_END; 0 = none or unknown. Also "Ins", "Del", "Control"
void KeyName(int key, char* to, int size);               // the other way round

// ---------- the other mods of this author in the same game ----------
// That mod works now: as native DLL, or as SharpPluginLoader version (also with zeros before its name, 0Name.dll). May be asked in every frame.
// A SharpPluginLoader version that is copied in or taken away while the game runs is noticed after 1 to 2 seconds.
bool ModActive(const char* name);
bool ModSwitchedOn(const char* name);                    // ModActive, and its "Enabled" is on. Of a SharpPluginLoader version only the file can be
                                                         // seen from here, so that counts as on
void Offer(const char* name, void* thing);               // gives something (a function, a struct) to the other DLLs under a fixed name
void* Find(const char* name);                            // what another DLL offered, or null. Names carry a version: "PouchResetKey.Reset.1"
                                                         // Offer keeps the pointer to the name: give a text constant

// A short text on the game's screen, drawn by the DLL that has the menu. One from the start of the game, also from a start() that says no, waits until
// there is a picture to draw on; its seconds count from then on. Later, one that cannot be shown within 10 seconds is dropped.
// ja null = the English text in both languages
void Notice(const char* en, const char* ja, float seconds = 3.0f);
bool MenuIsOpen();
// A row of the menu waits for a key just now, or the key that was chosen there is still held (2 seconds at most, because Windows does not say of
// every key that it was let go: watch for the press yourself). For a mod that asks Windows for its key and wants it to
// work while the menu is open, as in the C# versions: "pressed && !MenuTakesKey()"
bool MenuTakesKey();
bool MenuJapanese();                                     // the language of the menu, right from the start of the game. English unless chosen otherwise

// ---------- drawing over the game's picture ----------
// SetOverlay(Draw) in start() or later (game thread): Draw is called for every picture, with the menu closed or open, until SetOverlay(nullptr).
// It draws below the menu and the notices. Nothing of the game's input is touched. Set it only while there is something to draw, if that is easy
// to know: without any overlay the menu does no work in the game's picture.
//   - Draw runs in the game's main thread, like tick(), never at the same time as another callback, but later in the frame: when the game shows its
//     picture (Present). So it needs no locks for the mod's own data. A picture without a tick before it is possible, so take times from Seconds().
//   - It is drawn by the DLL that has the menu, 120 frames after the start of the game at the earliest. It must be quick and must not wait.
//   - A crash inside of Draw ends the overlay of this mod until the game is restarted (one line in the log); the mod, the menu and the game go on.
//   - It is not called when the mod does not work (start() said no, StopWorking, a SharpPluginLoader version came). When it is switched off is up to
//     the mod: SetOverlay(nullptr), or draw nothing.
// Colors are 0xAABBGGRR (Rgba below), as on a normal screen; with HDR the base converts them. The order of the calls is the order from back to front.
constexpr std::uint32_t Rgba(int r, int g, int b, int a = 255) {
    return static_cast<std::uint32_t>(r | g << 8 | b << 16) | static_cast<std::uint32_t>(a) << 24;
}
struct CanvasPoint { float x, y; std::uint32_t color; };         // x to the right, y down, in pixels of the game's picture
// A FIXED AGREEMENT between separate DLLs: never change what is here. New fields go to the end; a mod that uses one compares "size" first.
struct Canvas {
    std::uint32_t size;          // of this struct in the DLL that draws
    std::uint32_t ja;            // 1 = the menu speaks Japanese now
    float width, height;         // of the game's picture, in pixels
    float unit;                  // 1.0 for a picture of 1080 lines, 2.0 for 2160, never under 0.6: multiply sizes by it
    float textHeight;            // of normal text: 20 pixels at 1080 lines
    // Triangles: every three numbers of "corners" name three of the points. Each point has its own color, between them it changes evenly.
    // At most 65535 points in one call; any number of calls. A triangle with a wrong number or a point that is not a finite number is left out.
    void (*mesh)(const CanvasPoint* points, int pointCount, const std::uint16_t* corners, int cornerCount);
    // One or more lines of UTF-8 (at most 2047 bytes), x and y = upper left corner. shadow = with a dark edge, so that it can be read on any picture
    void (*text)(float x, float y, float height, std::uint32_t color, const char* utf8, bool shadow);
    void (*textSize)(float height, const char* utf8, float* width, float* tall);
    void (*box)(float x0, float y0, float x1, float y1, float round, std::uint32_t color);      // filled; round = radius of its corners
    void (*clip)(float x0, float y0, float x1, float y1);        // what is drawn from now on ends at these borders. All 0 = the whole picture
};
using OverlayFn = void (*)(const Canvas&);
void SetOverlay(OverlayFn draw);

// A text in a dark box, as ImGui windows without a title look in the SharpPluginLoader versions. x, y = the corner of the box;
// middle: x is its middle instead. dark = 0..1, how much the box covers the game
inline void DrawLabel(const Canvas& c, float x, float y, const char* utf8, float dark, bool middle = false) {
    float w = 0, h = 0;
    const float edge = 8 * c.unit;
    c.textSize(c.textHeight, utf8, &w, &h);
    if (middle) x -= w * 0.5f + edge;
    c.box(x, y, x + w + 2 * edge, y + h + 2 * edge, 4 * c.unit, Rgba(15, 15, 15, static_cast<int>(dark * 255)));
    c.text(x + edge, y + edge, c.textHeight, Rgba(255, 255, 255), utf8, false);
}

// ---------- a part of the page in the menu that the mod draws itself (Kind::Panel) ----------
// For what the rows of the table cannot show: lists that change, a name to type, a color. Everything else stays a row; row() shows one in the
// middle of a panel. A small one:
//     void Draw(const Ui& ui) {
//         ui.note(ui.ja ? "食事は 3 つあります。" : "3 meals.");
//         ui.row(&gSettings[kKeep]);                                      // a row of the table that has the flag kInPanel
//         bool on = gMeal == 1;
//         if (ui.check("one", "Meal 1", &on, "Attack Up (L)", true)) { gMeal = on; SettingChanged(); }
//         if (ui.tree("more", "Ingredients")) { ui.text(kUiGreen, "Meat"); ui.end(); }
//     }
//     {.section = "Settings", .key = "Meals", .kind = Kind::Panel, .panel = Draw},
//   - It is called for every picture while the menu shows the page: in the game's main thread, never at the same time as another callback. So it
//     needs no locks and may change the mod's own data. It must be quick; what takes time is prepared in tick(). As with status() it is also called
//     when the mod is off or stopped: then it only shows, and what it wants to be done in the game is noted for tick(), which does not come then.
//   - fold, tree, scroll, indent, id, number and grey: what tree and scroll begin when they give true, and the last four always, ends with one
//     end(). The menu ends the rest itself: a panel may return at any place, and an end() too many does nothing.
//   - A crash inside of it ends this panel until the game is restarted (a line in the log and on the page); the mod, the rest of the page and the
//     menu go on. The functions do nothing outside of the panel's own turn.
//   - Every "id" is a short text that stays the same in both languages, different from the others in the same id(), number() or tree().
//   - Texts are UTF-8, at most 2047 bytes (labels 255), and are shown as they are; only a label of a button, fold or tree ends at a "##". null is an
//     empty one. help = the small (?) behind it.
//   - usable = false: grey, and it cannot be clicked. What gives true or a number did so because the player just did it, and the value is written.
constexpr std::uint32_t kUiGrey = Rgba(168, 173, 184), kUiOrange = Rgba(255, 184, 77), kUiRed = Rgba(255, 115, 115), kUiGreen = Rgba(89, 217, 102);
struct UiColor { std::uint32_t color; const char* name; };
enum : int { kUiChanged = 1, kUiEnter = 2 };                     // what input() gives

// A FIXED AGREEMENT between separate DLLs, like Canvas: never change what is here. New ones go to the end; a mod that uses one compares "size" first.
struct Ui {
    std::uint32_t size;          // of this struct in the DLL that draws
    std::uint32_t ja;            // 1 = the menu speaks Japanese now
    float line;                  // the height of a line of text (20 at 1080 lines and normal size): multiply sizes by it
    float reserved;

    void (*text)(std::uint32_t color, const char* utf8);         // goes on in the next line at the right edge. color 0 = the normal one
    void (*note)(const char* utf8);                              // the same in grey
    void (*warn)(const char* utf8);                              // in orange
    void (*help)(const char* utf8);                              // a small (?) behind the last item, with this text while the mouse is on it
    void (*tip)(const char* utf8);                               // this text while the mouse is on the last item
    void (*heading)(const char* utf8);                           // with a line through the page
    void (*rule)();                                              // only the line
    void (*gap)();                                               // a little more room

    void (*sameLine)();                                          // the next item stands behind the last one
    void (*sameLineIfFits)(float width);                         // ... when there is so much room left
    float (*boxWidth)(const char* label, const char* help);      // of a check or a pick
    float (*textWidth)(const char* utf8);
    float (*room)();                                             // from here to the right edge

    void (*row)(Setting* setting);                               // of the mod's own table, as the menu shows it; it also saves it and calls changed()
    bool (*check)(const char* id, const char* label, bool* on, const char* help, bool usable);
    // One box for several: 0 none, 1 all, 2 some of them. A click gives 0 or 1
    bool (*checkAll)(const char* id, const char* label, int* state, const char* help, bool usable);
    bool (*pick)(const char* id, const char* label, bool picked, const char* help, bool usable);         // one of several round ones
    // A list that opens. names ends with nullptr, at most 64 of them
    bool (*choice)(const char* id, const char* label, int* index, const char* const* names, const char* help, bool usable);
    bool (*button)(const char* id, const char* label, bool usable);
    bool (*smallButton)(const char* id, const char* label, bool usable);                                 // as high as a line of text
    // As the rows of the table: label, slider, "default ...". format = a printf format with one number, or a text without one that is shown instead.
    // step 0 = any number. normal = what stands behind the word "default"; null or "" = nothing
    bool (*slider)(const char* id, const char* label, double* value, double low, double high, double step, const char* format, const char* normal,
                   const char* help, bool usable);
    // One line to type into; no label. size = of the buffer, 2 to 1024. width 0 = to the right edge. kUiChanged: the text is another one now (at
    // every letter), kUiEnter: Enter was pressed. The mod may put another text into the buffer at any time.
    int (*input)(const char* id, char* text, int size, float width, bool usable);
    // A map of colors, the numbers of red, green and blue, and some ready ones. *color as Rgba(r, g, b); its a stays as it is
    bool (*color)(const char* id, const char* label, std::uint32_t* color, const UiColor* ready, int readyCount, const char* help, bool usable);

    bool (*fold)(const char* id, const char* label);             // a heading that opens: what belongs to it is drawn while this gives true. No end()
    bool (*tree)(const char* id, const char* label);             // a small one; what is in it stands a little to the right
    bool (*scroll)(const char* id, float lines);                 // a box as high as so many lines that scrolls, for a long list
    void (*indent)();
    void (*id)(const char* id);                                  // the ids up to its end() count apart from the others, e.g. for one entry of a list
    void (*number)(int number);                                  // the same with a number
    void (*grey)(bool locked);                                   // true: everything up to its end() is grey and cannot be clicked
    void (*end)();
};

// ---------- log: <name>.log next to the DLL, started anew at each game start ----------
extern std::atomic<bool> gDetail;                        // [Settings] WriteLog
void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));       // always
void Detail(const char* format, ...) __attribute__((format(printf, 1, 2)));    // only while gDetail is on

double Seconds();                                        // since the DLL was loaded

}  // namespace lwy
