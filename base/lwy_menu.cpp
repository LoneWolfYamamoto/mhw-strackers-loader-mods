// lwy_menu.cpp - the menu for all mods of this author: which DLL runs it, its key and ini file, the game's input, notices, and whether a mod
// wants to draw over the game (SetOverlay).
//
// Every DLL contains the menu; the best one (newest menu, then the lowest place in Shared::mods) runs it for all, the others do nothing.
// Nothing of the game is touched before the menu is opened, a notice is to be shown or a mod has an overlay for the first time.
//
// The game's input is stopped with the game's own switch: the byte that Steam's overlay sets while it is open (exe+0x22E58E0 reads it,
// six places call that and only ask "is it 0"). A second byte, set while the window is moved, stops the game from holding the mouse.
// The menu writes 2 into both, not the 1 of the game, so it can always tell its own value from the one of the overlay.
#include "lwy_menu_parts.h"

#include <xinput.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <iterator>

namespace lwy {
namespace menu {
namespace {

constexpr std::uint64_t kApp = 0x51C5320, kWindow = 0x148, kOverlayOpen = 0x2CD9, kWindowMoving = 0x2CD8;
constexpr std::uint64_t kGamesProc = 0x47FD50, kGamesProcNext = 0x4CB8438, kSoundProc = 0x29115C0, kSoundProcNext = 0x51F3E40;
constexpr std::uint8_t kOurs = 2;
constexpr int kFramesBefore = 120;               // so that all DLLs are there when the best one is chosen
constexpr double kNoFrame = 1.0, kRelease = 1.0, kTooOld = 10.0;         // seconds
constexpr ULONGLONG kTakeMs = 1000;

enum class Role { Unknown, Other, Host } gRole = Role::Unknown;
int gFrames;
bool gOpen, gBroken, gGivingBack;                // gGivingBack: closed, but a button that was held then is still down
double gLastFrame, gGiveBackAt;
int gTicksWithoutFrame, gTimesWithoutFrame;
bool gKeyWasDown = true;
bool gOverlays;                                  // a mod draws over the game
bool gDrawnOnce;                                 // the way to the picture has worked

// ---------- LoneWolfMenu.ini ----------
wchar_t gIniPath[MAX_PATH];
Options gOptions{VK_F5, false, 1.0f};

constexpr char kIniStart[] =
    "; The menu of LoneWolfYamamoto's mods for Stracker's Loader. This file is read when the game starts.\r\n"
    "[Menu]\r\n"
    "; The key that opens and closes the menu, for example F5 or Ctrl+F7. Empty: F5, or F6 when SharpPluginLoader is used too.\r\n"
    "Key=\r\n"
    "; en, ja or auto (the language of Windows)\r\n"
    "Language=en\r\n"
    "; Size of the menu, 0.5 to 3\r\n"
    "Scale=1\r\n";

void ReadOptions() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&gOptions), &self);
    DWORD n = GetModuleFileNameW(self, gIniPath, MAX_PATH);
    if (n >= MAX_PATH) n = 0;
    while (n > 0 && gIniPath[n - 1] != L'\\') --n;
    constexpr wchar_t kName[] = L"LoneWolfMenu.ini";
    if (n == 0 || n + std::size(kName) > MAX_PATH) gIniPath[0] = 0;
    else std::memcpy(gIniPath + n, kName, sizeof kName);
    char key[64] = "", scale[64] = "";
    if (gIniPath[0]) {
        HANDLE h = CreateFileW(gIniPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD done;
            WriteFile(h, kIniStart, sizeof kIniStart - 1, &done, nullptr);
            CloseHandle(h);
        }
        IniValue(gIniPath, L"Key", key);
        IniValue(gIniPath, L"Scale", scale);
    }
    const bool spl = GetModuleHandleW(L"coreclr.dll") != nullptr;       // the F5 menu of the SharpPluginLoader versions keeps its key
    gOptions.key = KeyFromName(key);
    if (!gOptions.key) {
        if (key[0]) Log("menu: Key=%s in LoneWolfMenu.ini is not the name of a key", key);
        gOptions.key = spl ? VK_F6 : VK_F5;
    }
    gOptions.ja = ReadLanguage(gIniPath);
    TellLanguage(gOptions.ja);
    const double size = std::atof(scale);
    gOptions.scale = size >= 0.5 && size <= 3 ? static_cast<float>(size) : 1.0f;
    char name[48];
    KeyName(gOptions.key, name, sizeof name);
    Log("menu: this DLL runs the menu for all mods; key %s, language %s, size %g", name, gOptions.ja ? "ja" : "en", static_cast<double>(gOptions.scale));
}

// ---------- the other menu ----------
// The SharpPluginLoader versions have a menu of their own. It is there when SharpPluginLoader runs and one of their DLLs below CSharp has the
// menu built in (its name stands in the DLL). A thread looks for that once, because some megabytes may have to be read.
constexpr char kOtherMenu[] = "EmbeddedModMenu";
constexpr DWORD kLargestDll = 8u << 20;
std::atomic<bool> gOtherMenu{false};
char gOtherKey[24];                              // game thread: as it stands in ModMenuSettings.json, read each time the menu opens

HANDLE OpenToRead(const wchar_t* path) {
    return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
}

bool HasOtherMenu(const wchar_t* path, char* room) {
    HANDLE h = OpenToRead(path);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD size = 0;
    if (!ReadFile(h, room, kLargestDll, &size, nullptr)) size = 0;
    CloseHandle(h);
    return std::search(room, room + size, kOtherMenu, kOtherMenu + sizeof kOtherMenu - 1) != room + size;
}

// all DLLs in one folder, and in the folders in it
bool LookIn(const wchar_t* folder, bool deeper, char* room) {
    wchar_t path[MAX_PATH];
    WIN32_FIND_DATAW f;
    if (_snwprintf_s(path, std::size(path), _TRUNCATE, L"%s\\*", folder) < 0) return false;
    HANDLE h = FindFirstFileW(path, &f);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if (f.cFileName[0] == L'.' || _snwprintf_s(path, std::size(path), _TRUNCATE, L"%s\\%s", folder, f.cFileName) < 0) continue;
        const std::size_t n = std::wcslen(f.cFileName);
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) found = deeper && _wcsicmp(f.cFileName, L"Loader") != 0 && LookIn(path, false, room);
        else if (n > 4 && _wcsicmp(f.cFileName + n - 4, L".dll") == 0) found = HasOtherMenu(path, room);
    } while (!found && FindNextFileW(h, &f));
    FindClose(h);
    return found;
}

bool OtherPath(wchar_t (&to)[MAX_PATH], const wchar_t* rest) {               // below nativePC\plugins
    const wchar_t* name = std::wcsrchr(gIniPath, L'\\');
    return name && _snwprintf_s(to, std::size(to), _TRUNCATE, L"%.*s%s", static_cast<int>(name + 1 - gIniPath), gIniPath, rest) >= 0;
}

DWORD WINAPI LookForOtherMenu(void*) {
    wchar_t folder[MAX_PATH];
    void* room = OtherPath(folder, L"CSharp") ? VirtualAlloc(nullptr, kLargestDll, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) : nullptr;
    if (!room) return 0;
    gOtherMenu.store(LookIn(folder, true, static_cast<char*>(room)));
    VirtualFree(room, 0, MEM_RELEASE);
    return 0;
}

// "MenuKey": "F6" in ModMenuSettings.json. Without a key that can be shown it is F5, as in that menu.
void ReadOtherKey() {
    gOtherKey[0] = 0;
    wchar_t path[MAX_PATH];
    if (!gOtherMenu.load() || !GetModuleHandleW(L"coreclr.dll") || !OtherPath(path, L"CSharp\\ModMenuSettings\\ModMenuSettings.json")) return;
    HANDLE h = OpenToRead(path);
    if (h == INVALID_HANDLE_VALUE) return;
    static char text[32768];
    DWORD size = 0;
    if (!ReadFile(h, text, sizeof text - 1, &size, nullptr)) size = 0;
    CloseHandle(h);
    text[size] = 0;
    char key[sizeof gOtherKey] = "";
    const char* at = std::strstr(text, "\"MenuKey\"");
    if (at) at = std::strchr(at + 9, ':');
    if (at) at += 1 + std::strspn(at + 1, " \t\r\n");
    if (at && *at == '"') {
        const std::size_t n = std::strspn(at + 1, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+");
        if (n && n < sizeof key && at[1 + n] == '"') std::memcpy(key, at + 1, n);
    }
    std::snprintf(gOtherKey, sizeof gOtherKey, "%s", key[0] ? key : "F5");
}

// ---------- the messages of the game's window (window thread) ----------
constexpr unsigned kMessages = 256;
Message gList[kMessages];
unsigned gFirst, gCount;
std::atomic<bool> gLost{false};                  // the list was full, or no frame came for so long that the messages went to the game
SRWLOCK gListLock = SRWLOCK_INIT;
std::atomic<bool> gCollect{false};               // the menu is open
std::atomic<ULONGLONG> gTakeUntil{0};            // messages are kept from the game until then. Every drawn frame moves it on, so if anything
                                                 // goes wrong the game gets its messages again after a second, without anybody's help
HWND gHooked;

// Others put their procedure on the window, too. SharpPluginLoader does it again each time the game makes its picture anew (another size, back to
// the title screen): it takes whoever is on top as its next one and forgets the one it had. That is us, and our next one is SharpPluginLoader, so
// a message would go round until the stack is full. Before a message is passed on, LookBelow() sees to it that this cannot happen.
constexpr int kLookAgain = 8, kTooDeep = 64;     // messages inside of messages
enum : WPARAM { kRound = 1, kHere = 2 };         // of gProbe, a message that means nothing to anybody else
UINT gProbe;
std::atomic<WNDPROC> gNextProc{nullptr};
std::atomic<LONG_PTR> gTopSeen{0};               // who was on top when the way below us was looked at
std::atomic<WNDPROC> gGamesProc{nullptr};        // once it was needed. With it as our next one nothing below can lead back to us
std::atomic<bool> gWentRound{false};             // for the log
std::atomic<LPARAM> gArrived{0};                 // number of the last kHere
std::atomic<WNDPROC> gTakenOver{nullptr}, gWayBefore{nullptr};     // the one KeepWindow() went on top of, and our next one before that
std::atomic<LONG_PTR> gLeaveOnTop{0};            // it does lead to us after all, so it stays where it is
bool gCameBack;                                  // window thread, like gPassing
struct Passing { UINT message; WPARAM w; LPARAM l; int depth; } gPassing;       // what we are passing on now

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM w, LPARAM l);
LONG_PTR OnTop(HWND window) { return GetWindowLongPtrW(window, GWLP_WNDPROC); }

// The first procedure that belongs to the game. It put a second one on its window itself, which asks before the window is closed, and its sound
// part can add a third. Each counts only while it stands directly on the one before.
WNDPROC GamesProc(HWND window) {
    struct { std::uint64_t proc, next, code; std::uint8_t bytes[12]; } const parts[] = {
        {kGamesProc, kGamesProcNext, 0x480519, {0x4C, 0x8D, 0x05, 0x30, 0xF8, 0xFF, 0xFF, 0xBA, 0xFC, 0xFF, 0xFF, 0xFF}},
        {kSoundProc, kSoundProcNext, 0x2911AD9, {0x4C, 0x8D, 0x05, 0xE0, 0xFA, 0xFF, 0xFF, 0xBA, 0xFC, 0xFF, 0xFF, 0xFF}}};
    std::uint64_t proc = GetClassLongPtrW(window, GCLP_WNDPROC), next;
    for (const auto& p : parts) {
        std::uint8_t now[12];
        if (!proc || !Read(Exe() + p.code, now) || std::memcmp(now, p.bytes, 12) != 0 || !Read(Exe() + p.next, next) || next != proc) break;
        proc = Exe() + p.proc;
    }
    return reinterpret_cast<WNDPROC>(proc);
}

// A message of our own goes down from us: does it come back?
bool LeadsBack(HWND window, WNDPROC next) {
    gCameBack = false;
    CallWindowProcW(next, window, gProbe, kRound, 0);
    return gCameBack;
}

// Somebody who took himself off the window may be gone from memory, and another one can bring us back after that.
bool StillThere(WNDPROC proc) {
    const auto at = reinterpret_cast<std::uint64_t>(proc);
    if (at >> 32 == 0xFFFFFFFF || (at >> 32 == 0 && at >> 16 == 0xFFFF)) return true;       // a handle of Windows, for one that uses the A functions
    MEMORY_BASIC_INFORMATION m;
    return VirtualQuery(reinterpret_cast<LPCVOID>(proc), &m, sizeof m) && m.State == MEM_COMMIT &&
           (m.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) && !(m.Protect & PAGE_GUARD);
}

// We went on top of one that kept everything for himself (his own menu was open), and now he passes messages on again, to us. He goes back on top.
bool StepBack(HWND window, WNDPROC next) {
    const LONG_PTR own = reinterpret_cast<LONG_PTR>(&WindowProc), his = reinterpret_cast<LONG_PTR>(next);
    const WNDPROC before = gWayBefore;
    if (next != gTakenOver.exchange(nullptr) || !StillThere(before)) return false;
    gLeaveOnTop = his;
    if (!gNextProc.compare_exchange_strong(next, before)) return false;
    gTopSeen = 0;
    const LONG_PTR was = SetWindowLongPtrW(window, GWLP_WNDPROC, his);
    if (was && was != own) SetWindowLongPtrW(window, GWLP_WNDPROC, was);                // somebody new came in this moment
    return true;
}

// Only looks when somebody new is on top, or when the message may already be going round. A message that the game sends to itself while it handles
// the same one looks like that, too; the probe tells them apart.
// true: this message has to begin again with the one who is on top now.
bool LookBelow(HWND window, UINT message, WPARAM w, LPARAM l) {
    WNDPROC next = gNextProc.load(std::memory_order_acquire);
    if (next == gGamesProc.load(std::memory_order_acquire)) return false;
    const int depth = gPassing.depth;
    const bool again = depth && ((gPassing.message == message && gPassing.w == w && gPassing.l == l) || depth % kLookAgain == 0);
    const LONG_PTR top = OnTop(window);
    if (gTopSeen.exchange(top) == top && !again) return false;
    const bool there = StillThere(next);
    if (there && top != reinterpret_cast<LONG_PTR>(next) && depth < kTooDeep && !LeadsBack(window, next)) return false;
    if (there && top == reinterpret_cast<LONG_PTR>(&WindowProc) && StepBack(window, next)) return !again;
    WNDPROC game = GamesProc(window);
    if (!game) game = DefWindowProcW;
    gGamesProc = game;
    // from now on: they, we, the game. When the window was taken again just now (KeepWindow), that counts
    if (gNextProc.compare_exchange_strong(next, game)) gWentRound = true;
    return false;
}

void Collect(UINT message, WPARAM w, LPARAM l) {
    auto down = [](int key) { return (GetKeyState(key) & 0x8000) != 0; };       // this thread's keyboard: as it was at the message
    const Message m{message, w, l, down(VK_CONTROL), down(VK_SHIFT), down(VK_MENU)};
    AcquireSRWLockExclusive(&gListLock);
    if (gCount < kMessages) gList[(gFirst + gCount++) % kMessages] = m;
    else gLost = true;
    ReleaseSRWLockExclusive(&gListLock);
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == gProbe) {
        if (w == kRound) gCameBack = true;
        if (w == kHere) gArrived = l;
        return 0;
    }
    if (LookBelow(window, message, w, l)) return CallWindowProcW(reinterpret_cast<WNDPROC>(OnTop(window)), window, message, w, l);
    if (GetTickCount64() < gTakeUntil.load(std::memory_order_relaxed)) {
        const bool collect = gCollect.load(std::memory_order_relaxed);
        switch (message) {
        case WM_KEYDOWN: case WM_CHAR: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK:
            if (collect) Collect(message, w, l);
            return 0;
        case WM_MOUSEMOVE: case WM_DEADCHAR:
            return 0;
        // Letting go is passed on as well: nothing that was held when the menu opened stays held for the game or another mod.
        // The keys with Alt (Alt+F4, Alt+Tab) belong to Windows.
        case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP:
            if (collect) Collect(message, w, l);
            break;
        default: break;
        }
    } else if (gCollect.load(std::memory_order_relaxed)) gLost = true;
    const Passing outer = gPassing;
    gPassing = {message, w, l, outer.depth + 1};
    const LRESULT r = CallWindowProcW(gNextProc.load(std::memory_order_acquire), window, message, w, l);
    gPassing = outer;
    return r;
}

// Our procedure goes on top of "below", which does not lead to us.
bool PutOnTop(HWND window, LONG_PTR below) {
    const LONG_PTR own = reinterpret_cast<LONG_PTR>(&WindowProc);
    const WNDPROC before = gNextProc.load();
    gNextProc.store(reinterpret_cast<WNDPROC>(below), std::memory_order_release);       // there before the first message can come
    gTopSeen = 0;
    const LONG_PTR was = SetWindowLongPtrW(window, GWLP_WNDPROC, own);
    if (was == own) gNextProc = before;                                                 // somebody else has just brought us back
    else if (was && was != below) gNextProc = reinterpret_cast<WNDPROC>(was);           // somebody was faster
    gTopSeen = 0;                                                                       // a message may have looked in the meantime
    return was != 0;
}

bool TakeWindow(HWND window) {
    if (gHooked) return gHooked == window;
    DWORD process = 0;
    if (!window || !GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId()) return false;
    gProbe = RegisterWindowMessageW(L"LoneWolfYamamoto.MHW.Menu");
    const LONG_PTR top = OnTop(window);
    if (!gProbe || !top || !PutOnTop(window, top)) return false;
    gHooked = window;                                    // stays for good: somebody else may have put his own on top
    return true;
}

// While the menu is open: when somebody put back what was there before us, no key and no click would come any more. Then we go on top again.
// Not when somebody is only above us and passes everything on: a message to the window tells, once a second.
LONG_PTR gLeadsHere;                             // this one on top passes everything on to us, or it could not be asked
ULONGLONG gAskAgain;
int gTakenAgain;

void KeepWindow() {
    const LONG_PTR top = OnTop(gHooked);
    if (top != gLeaveOnTop) gLeaveOnTop = 0;
    else if (top) return;
    if (!top || top == reinterpret_cast<LONG_PTR>(&WindowProc)) { gLeadsHere = 0; return; }
    if (top == gLeadsHere && GetTickCount64() < gAskAgain) return;
    static LPARAM number;
    DWORD_PTR answer;
    // The window's thread looks for messages all the time. When it is busy, nothing is known and nothing is done
    const bool answered = SendMessageTimeoutW(gHooked, gProbe, kHere, ++number, SMTO_BLOCK | SMTO_ABORTIFHUNG, 20, &answer);
    if (!answered || gArrived == number) {
        gLeadsHere = top;
        gAskAgain = GetTickCount64() + (answered ? 1000 : 250);
        return;
    }
    if (OnTop(gHooked) != top) return;
    gWayBefore = gNextProc.load();
    gTakenOver = reinterpret_cast<WNDPROC>(top);
    if (!PutOnTop(gHooked, top)) return;
    gLost = true;                                        // what was held when the messages stopped is not held for ever
    if (++gTakenAgain <= 3) Log("menu: the window's messages did not come here any more; they do again");
}

// ---------- the two switches in the game ----------
// The window's thread writes one of them too, so each is changed in one step.
struct Switch { std::uint64_t place; std::uint8_t theirs; bool held; };
Switch gSwitches[] = {{kOverlayOpen, 0, false}, {kWindowMoving, 0, false}};

void Hold(Switch& s, std::uint64_t app) {
    std::uint8_t now;
    if (!Read(app + s.place, now)) return;               // only to see that it is there
    now = static_cast<std::uint8_t>(_InterlockedExchange8(reinterpret_cast<volatile char*>(app + s.place), kOurs));
    if (now != kOurs) s.theirs = now;                    // the first time, or the game wrote since: that value comes back at the end
    s.held = true;
}

void GiveBack(Switch& s, std::uint64_t app) {
    if (!s.held) return;
    s.held = false;
    std::uint8_t now;
    if (Read(app + s.place, now)) _InterlockedCompareExchange8(reinterpret_cast<volatile char*>(app + s.place), static_cast<char>(s.theirs), kOurs);
}

// ---------- what was held when the menu was closed ----------
bool gKeyHeld[256], gPadHeld[4];
using PadState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
PadState gPadState;

bool PadButtons(DWORD pad) {
    XINPUT_STATE s{};
    return gPadState && gPadState(pad, &s) == ERROR_SUCCESS && (s.Gamepad.wButtons || s.Gamepad.bLeftTrigger > 30 || s.Gamepad.bRightTrigger > 30);
}

void NoteHeld() {
    for (int i = 1; i < 255; ++i) gKeyHeld[i] = GetAsyncKeyState(i) & 0x8000;
    if (!gPadState)
        for (const wchar_t* name : {L"XINPUT9_1_0.dll", L"xinput1_4.dll", L"xinput1_3.dll"})
            if (HMODULE m = gPadState ? nullptr : GetModuleHandleW(name)) gPadState = reinterpret_cast<PadState>(reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")));
    for (DWORD i = 0; i < 4; ++i) gPadHeld[i] = PadButtons(i);
}

bool StillHeld() {
    bool any = false;
    for (int i = 1; i < 255; ++i) any |= gKeyHeld[i] = gKeyHeld[i] && (GetAsyncKeyState(i) & 0x8000);
    for (DWORD i = 0; i < 4; ++i) any |= gPadHeld[i] = gPadHeld[i] && PadButtons(i);
    return any;
}

void InputTick() {
    if (gGivingBack && (Seconds() > gGiveBackAt || !StillHeld())) {
        gGivingBack = false;
        gTakeUntil.store(0, std::memory_order_relaxed);
    }
    if (!gOpen && !gGivingBack && !gSwitches[0].held && !gSwitches[1].held) return;
    if (const std::uint64_t app = Ptr(Exe() + kApp))
        for (Switch& s : gSwitches) gOpen || gGivingBack ? Hold(s, app) : GiveBack(s, app);
}

// ---------- notices ----------
constexpr int kLines = 6;
NoticeLine gLines[kLines];
int gLineCount;
std::uint32_t gNoticeSeen;                       // number of the last one that was taken over: at first none, so those from the start of the game come, too

void AddLine(const SharedNotice& n, double now) {
    const double seconds = n.seconds >= 0.5f && n.seconds <= 30 ? static_cast<double>(n.seconds) : 3.0;
    for (int i = 0; i < gLineCount; ++i)
        if (!std::strncmp(gLines[i].en, n.en, sizeof n.en) && !std::strncmp(gLines[i].ja, n.ja, sizeof n.ja)) {
            NoticeLine& line = gLines[i];                               // the same again: it stays longer
            line.since = now;
            if (line.until == 0) line.seconds = std::max(line.seconds, seconds);
            else line.until = std::max(line.until, now + seconds);
            return;
        }
    if (gLineCount == kLines) std::memmove(gLines, gLines + 1, sizeof(NoticeLine) * --gLineCount);
    NoticeLine& to = gLines[gLineCount++];
    std::snprintf(to.en, sizeof to.en, "%.*s", static_cast<int>(sizeof n.en - 1), n.en);
    std::snprintf(to.ja, sizeof to.ja, "%.*s", static_cast<int>(sizeof n.ja - 1), n.ja);
    to.seconds = seconds;
    to.until = 0;
    to.since = now;
}

void NoticeTick(Shared* s) {
    const double now = Seconds();
    int kept = 0;
    // one that waits stays: at the start of the game until there is a picture, later only for a while, because it would tell old news
    const auto stays = [&](const NoticeLine& l) { return l.until ? l.until > now : !gDrawnOnce || now - l.since < kTooOld; };
    for (int i = 0; i < gLineCount; ++i) if (stays(gLines[i])) { if (kept != i) gLines[kept] = gLines[i]; ++kept; }
    gLineCount = kept;
    AcquireSRWLockShared(&s->lock);
    const std::uint32_t last = s->noticeCount;
    if (last - gNoticeSeen > std::size(s->notices)) gNoticeSeen = last - static_cast<std::uint32_t>(std::size(s->notices));
    while (gNoticeSeen != last) AddLine(s->notices[++gNoticeSeen % std::size(s->notices)], now);
    ReleaseSRWLockShared(&s->lock);
}

bool NoticeWaits(Shared* s) {
    AcquireSRWLockShared(&s->lock);
    const bool waits = s->noticeCount != gNoticeSeen;
    ReleaseSRWLockShared(&s->lock);
    return waits;
}

// ---------- what the mods draw over the game ----------
bool AnyOverlay(const Shared* s) {
    const std::uint32_t n = s->modCount.load(std::memory_order_acquire);
    for (std::uint32_t i = 0; i < n && i < std::size(s->mods); ++i)
        if (const SharedMod* m = s->mods[i].load(std::memory_order_acquire); SameForm(m) && OverlayOf(*m)) return true;
    return false;
}

// Somebody can take the way to the picture away. With the menu open, MenuTick sees to that.
void OverlayTick() {
    if (gOpen || (!gOverlays && !gLineCount)) return;
    if (++gTicksWithoutFrame <= 10 || Seconds() - gLastFrame < kNoFrame) return;
    if (PutTableBack()) Log("menu: the way to the picture had been taken away; it is there again");
}

// ---------- opening ----------
bool KeyPressed() {
    const int key = gOptions.key;
    auto down = [](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; };
    const bool now = down(key & 0xFF) && (!(key & kCtrl) || down(VK_CONTROL)) && (!(key & kShift) || down(VK_SHIFT)) && (!(key & kAlt) || down(VK_MENU));
    const bool pressed = now && !gKeyWasDown;
    gKeyWasDown = now;
    // a letter as menu key can still be typed into a text field
    return pressed && WindowInFront() && !(gOpen && TypingText() && !(key & (kCtrl | kAlt)) && MapVirtualKeyW(static_cast<UINT>(key & 0xFF), MAPVK_VK_TO_CHAR));
}

bool Prepared() {
    static Drawing result;
    result = Drawing::Never;
    if (!Guarded([] { result = PrepareDrawing(); })) return false;
    if (result == Drawing::Never) Broken("the game's picture cannot be used");
    return result == Drawing::Ready;
}

void OpenMenu(Shared* s) {
    if (gBroken) { Log("menu: it stays closed, see above"); return; }
    if (!Prepared()) { if (!gBroken) Log("menu: the game has no picture yet"); return; }
    if (!TakeWindow(Window())) { Broken("the game's window cannot be used"); return; }
    AcquireSRWLockExclusive(&gListLock);
    gCount = 0;
    gLost = false;
    ReleaseSRWLockExclusive(&gListLock);
    ReadOtherKey();
    gOpen = true;
    gGivingBack = false;
    gLeadsHere = 0;
    gLeaveOnTop = 0;
    gLastFrame = Seconds();
    gTicksWithoutFrame = 0;
    gCollect.store(true, std::memory_order_relaxed);
    gTakeUntil.store(GetTickCount64() + kTakeMs, std::memory_order_relaxed);
    s->menuOpen.store(1, std::memory_order_relaxed);
    Detail("menu: opened");
}

// ---------- who runs the menu ----------
int BestMod(Shared* s) {
    int best = -1;
    std::uint32_t version = 0;
    const std::uint32_t n = s->modCount.load(std::memory_order_acquire);
    for (std::uint32_t i = 0; i < n && i < std::size(s->mods); ++i) {
        const SharedMod* m = s->mods[i].load(std::memory_order_acquire);
        if (!SameForm(m) || (best >= 0 && m->menuVersion <= version)) continue;
        best = static_cast<int>(i);
        version = m->menuVersion;
    }
    return best;
}

void FindRole(Shared* s) {
    ++gFrames;
    const int own = OwnIndex();
    if (own < 0) return;
    if (!s->host.load(std::memory_order_acquire) && gFrames > kFramesBefore && BestMod(s) == own) {
        std::uint32_t none = 0;
        s->host.compare_exchange_strong(none, static_cast<std::uint32_t>(own) + 1);
    }
    const std::uint32_t host = s->host.load(std::memory_order_acquire);
    if (!host) return;
    gRole = host == static_cast<std::uint32_t>(own) + 1 ? Role::Host : Role::Other;
    if (gRole != Role::Host) return;
    ReadOptions();
    if (HANDLE h = CreateThread(nullptr, 0, LookForOtherMenu, nullptr, 0, nullptr)) CloseHandle(h);
    if (!CodeAsExpected()) Broken("the game's program is not as expected");
}

DWORD gFaultCode;
std::uint64_t gFaultAt;                          // of ImGui: the name of the file
int gFaultLine;
constexpr DWORD kImGuiFailed = 0xE04C5759;

int Filter(const EXCEPTION_POINTERS* e) {
    gFaultCode = e->ExceptionRecord->ExceptionCode;
    if (gFaultCode == EXCEPTION_STACK_OVERFLOW || gFaultCode == EXCEPTION_BREAKPOINT || gFaultCode == EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    gFaultAt = reinterpret_cast<std::uint64_t>(e->ExceptionRecord->ExceptionAddress);
    if (gFaultCode == kImGuiFailed) { gFaultAt = e->ExceptionRecord->ExceptionInformation[0]; gFaultLine = static_cast<int>(e->ExceptionRecord->ExceptionInformation[1]); }
    return EXCEPTION_EXECUTE_HANDLER;
}

__attribute__((noinline)) bool Try(void (*work)()) {
    __try { work(); return true; }
    __except (Filter(GetExceptionInformation())) { return false; }
}

}  // namespace

// ---------- for the other parts ----------
void ImGuiFailed(const char* file, int line) {
    const ULONG_PTR about[2] = {reinterpret_cast<ULONG_PTR>(file), static_cast<ULONG_PTR>(line)};
    RaiseException(kImGuiFailed, EXCEPTION_NONCONTINUABLE, 2, about);
    __builtin_trap();
}

bool Guarded(void (*work)()) {
    if (Try(work)) return true;
    char why[160], place[96];
    if (gFaultCode == kImGuiFailed) std::snprintf(why, sizeof why, "a check inside ImGui failed (%s, line %d)", reinterpret_cast<const char*>(gFaultAt), gFaultLine);
    else {
        PlaceName(gFaultAt, place, sizeof place);
        std::snprintf(why, sizeof why, "error 0x%08lX at %s", gFaultCode, place);
    }
    Broken(why);
    return false;
}

bool Survived(void (*work)(), std::uint32_t& error, std::uint64_t& at) {
    if (Try(work)) return true;
    error = gFaultCode ? gFaultCode : 1;
    at = gFaultCode == kImGuiFailed ? reinterpret_cast<std::uint64_t>(&ImGuiFailed) : gFaultAt;
    return false;
}

bool SameForm(const SharedMod* m) { return m && m->protocol == kProtocol && m->size == sizeof(SharedMod) && m->settingSize == sizeof(Setting); }
OverlayFn OverlayOf(const SharedMod& m) {
    const bool works = m.state.load(std::memory_order_relaxed) == Working && !m.overlayError.load(std::memory_order_relaxed);
    return works ? m.overlay.load(std::memory_order_acquire) : nullptr;
}

void Broken(const char* why) {
    if (gBroken) return;
    gBroken = true;
    gLineCount = 0;
    Log("menu: %s. The menu stays off until the next start of the game, and nothing is drawn over the game; the mods work on, their settings are in the ini files.", why);
    CloseMenu("stopped");
}
bool IsBroken() { return gBroken; }

void CloseMenu(const char* why) {
    if (!gOpen) return;
    gOpen = false;
    gCollect.store(false, std::memory_order_relaxed);
    gTakeUntil.store(GetTickCount64() + kTakeMs, std::memory_order_relaxed);
    if (Shared* s = SharedBlock()) s->menuOpen.store(0, std::memory_order_relaxed);
    NoteHeld();                                  // the game must not see a button that belongs to the menu, so the switches stay a moment
    gGivingBack = true;
    gGiveBackAt = Seconds() + kRelease;
    MenuWasClosed();
    Detail("menu: closed (%s)", why);
}
bool MenuOpen() { return gOpen; }
bool AnythingToShow() { return !gBroken && (gOpen || gLineCount > 0 || gOverlays); }

void FrameDrawn() {
    gDrawnOnce = true;
    gLastFrame = Seconds();
    gTicksWithoutFrame = gTimesWithoutFrame = 0;
    for (int i = 0; i < gLineCount; ++i) if (gLines[i].until == 0) gLines[i].until = gLastFrame + gLines[i].seconds;
    if (gOpen) gTakeUntil.store(GetTickCount64() + kTakeMs, std::memory_order_relaxed);
}

bool MessagesLost() {
    if (!gLost.exchange(false)) return false;
    AcquireSRWLockExclusive(&gListLock);
    gCount = 0;
    ReleaseSRWLockExclusive(&gListLock);
    return true;
}

bool NextMessage(Message& m) {
    AcquireSRWLockExclusive(&gListLock);
    const bool any = gCount > 0;
    if (any) {
        m = gList[gFirst];
        gFirst = (gFirst + 1) % kMessages;
        --gCount;
    }
    ReleaseSRWLockExclusive(&gListLock);
    return any;
}

HWND Window() {
    const std::uint64_t app = Ptr(Exe() + kApp);
    std::uint64_t window = 0;
    if (app) Read(app + kWindow, window);
    return reinterpret_cast<HWND>(window);
}
bool WindowInFront() {
    const HWND window = Window();
    return window && GetForegroundWindow() == window;
}

int Notices(const NoticeLine*& lines) { lines = gLines; return gLineCount; }
const char* OtherMenuKey() { return gOtherKey; }

const Options& MenuOptions() { return gOptions; }

void ChooseLanguage(bool ja) {
    gOptions.ja = ja;
    TellLanguage(ja);
    static std::atomic<bool> japanese;
    japanese = ja;
    if (gIniPath[0]) QueueUserWorkItem([](void*) -> DWORD { WritePrivateProfileStringW(L"Menu", L"Language", japanese ? L"ja" : L"en", gIniPath); return 0; }, nullptr, 0);
}

}  // namespace menu

// ---------- once per frame, before the game's own update ----------
void MenuTick() {
    using namespace menu;
    if (gRole == Role::Other) return;
    Shared* s = SharedBlock();
    if (!s) return;
    if (gRole == Role::Unknown) {
        FindRole(s);
        return;
    }
    if (!gBroken && (gLineCount || (NoticeWaits(s) && Prepared()))) NoticeTick(s);      // a new one waits for the picture
    KeyTick();
    if (KeyPressed()) {
        if (gOpen) CloseMenu("key");
        else OpenMenu(s);
    }
    if (gOpen) KeepWindow();
    if (gWentRound.exchange(false)) Log("menu: another program put itself on the game's window again; the messages take the short way to the game now");
    gOverlays = AnyOverlay(s);
    if (AnythingToShow()) Prepared();
    if (!gBroken) OverlayTick();
    if (gOpen && ++gTicksWithoutFrame > 10 && Seconds() - gLastFrame > kNoFrame) {
        Log("menu: closed, because no frame of it came through for a second%s", PutTableBack() ? " (the way to the picture had been taken away; it is there again)" : "");
        CloseMenu("no frame");
        if (++gTimesWithoutFrame == 3) Broken("no frame came through, three times");
    }
    InputTick();
}

}  // namespace lwy
