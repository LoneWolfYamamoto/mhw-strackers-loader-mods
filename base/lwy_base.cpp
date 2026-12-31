// lwy_base.cpp - see lwy_base.h.
#include "lwy_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <locale.h>

namespace lwy {

std::atomic<bool> gDetail{false};

namespace {

HMODULE gModule;
wchar_t gGame[MAX_PATH];                 // folder of MonsterHunterWorld.exe, with a backslash at the end
wchar_t gIni[MAX_PATH], gLogPath[MAX_PATH];
HANDLE gLog = INVALID_HANDLE_VALUE;
SRWLOCK gLogLock = SRWLOCK_INIT;
DWORD gLogBytes;
constexpr DWORD kLogLimit = 2u << 20;    // a log never grows beyond 2 MB
LARGE_INTEGER gStart, gFrequency;
std::uint64_t gExe, gExeEnd;
std::uint64_t gMainAtLoad, gUnitAtLoad;  // what existed when Stracker's Loader loaded this DLL

using UpdateFn = std::uint64_t (*)(void*, void*, void*, void*);
UpdateFn gOriginal;
alignas(16) std::uint64_t gTable[kMainTableSize];     // the private method table
std::uint64_t gBelow;                    // the table that the object had before ours: the game's own, or a copy of another mod
std::uint64_t gNow, gOwners;             // its entry kUpdateSlot: as it is called now, and as the owner of that table made it (0 = not known)
int gInside;                             // game thread: calls of Update() that have not come back
bool gFirstFrame = true, gStarted, gOff, gStopped;       // game thread
std::atomic<bool> gStop{false};          // set once by the worker

SharedMod gRecord;                       // what the other DLLs see of this one
int gIndex = -1;

// ---------- log ----------
void WriteLine(const char* format, va_list args) {
    char line[1024];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = std::snprintf(line, sizeof line, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    int m = std::vsnprintf(line + n, sizeof line - n - 2, format, args);
    if (m < 0) return;
    n += m < static_cast<int>(sizeof line) - n - 2 ? m : static_cast<int>(sizeof line) - n - 3;
    line[n++] = '\r';
    line[n++] = '\n';
    AcquireSRWLockExclusive(&gLogLock);
    if (gLog != INVALID_HANDLE_VALUE && gLogBytes < kLogLimit) {
        DWORD done = 0;
        WriteFile(gLog, line, static_cast<DWORD>(n), &done, nullptr);
        gLogBytes += done;
        if (gLogBytes >= kLogLimit) {
            constexpr char kFull[] = "The log is full (2 MB): nothing more is written until the game is started again.\r\n";
            WriteFile(gLog, kFull, sizeof kFull - 1, &done, nullptr);
        }
    }
    ReleaseSRWLockExclusive(&gLogLock);
}

// ---------- paths ----------
// Folder part of a module's path, with the backslash. false when the path does not fit.
bool FolderOf(HMODULE module, wchar_t (&to)[MAX_PATH]) {
    DWORD n = GetModuleFileNameW(module, to, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) { to[0] = 0; return false; }
    while (n > 0 && to[n - 1] != L'\\') --n;
    to[n] = 0;
    return n > 0;
}

bool Join(wchar_t (&to)[MAX_PATH], const wchar_t* folder, const char* name, const char* end) {
    std::size_t n = wcslen(folder), a = std::strlen(name), b = std::strlen(end);
    if (n + a + b >= MAX_PATH) { to[0] = 0; return false; }
    wmemcpy(to, folder, n);
    for (const char* p = name; *p; ++p) to[n++] = static_cast<unsigned char>(*p);
    for (const char* p = end; *p; ++p) to[n++] = static_cast<unsigned char>(*p);
    to[n] = 0;
    return true;
}

// ---------- the SharpPluginLoader version of the same mod ----------
// true for a .NET program file: its header has the entry for the .NET part. (This DLL itself, copied into the wrong folder, has none.)
bool IsDotNet(const wchar_t* path) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)                      // a link to nowhere does not count; anything else that cannot be looked at does,
        return GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND;     // so that never both versions work
    alignas(8) unsigned char b[4096] = {};
    DWORD n = 0;
    const bool read = ReadFile(h, b, sizeof b, &n, nullptr);
    CloseHandle(h);
    if (!read) return true;
    std::uint32_t pe;
    std::memcpy(&pe, b + 0x3C, 4);
    if (n < 0x200 || b[0] != 'M' || b[1] != 'Z' || pe > n - 0x100 || std::memcmp(b + pe, "PE\0\0", 4) != 0) return false;
    std::uint16_t magic;
    std::memcpy(&magic, b + pe + 24, 2);
    std::uint32_t clr;                                  // data directory 14, behind the 32-bit or the 64-bit optional header
    std::memcpy(&clr, b + pe + 24 + (magic == 0x20B ? 112 : 96) + 14 * 8, 4);
    return clr != 0;
}

// SharpPluginLoader looks through all folders below CSharp, linked ones too. It skips files that lie directly in a folder named "Loader"
// and files whose ending is not exactly ".dll". The depth limit only stops links that lead in a circle.
// One walk looks for all the names at once. A plugin may have zeros before its name, so that SharpPluginLoader loads it first: 0Name.dll.
struct Wanted { wchar_t name[64]; wchar_t found[MAX_PATH]; };       // found: where it is, empty = not there

const wchar_t* AfterZeros(const wchar_t* name) {
    while (*name == L'0') ++name;
    return name;
}

void FindPlugins(const wchar_t* folder, int depth, Wanted* wanted, int count, int& left) {
    wchar_t path[MAX_PATH];
    if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%ls\\*", folder) < 0) return;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileExW(path, FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    const std::size_t n = wcslen(folder);
    const bool skipFiles = n >= 7 && !wcscmp(folder + n - 7, L"\\Loader");
    do {
        const std::size_t length = wcslen(d.cFileName);
        const bool isFolder = d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
        if (!isFolder && (skipFiles || length < 4 || wcscmp(d.cFileName + length - 4, L".dll") != 0)) continue;
        if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%ls\\%ls", folder, d.cFileName) < 0) continue;
        if (isFolder) {
            if (depth > 0) FindPlugins(path, depth - 1, wanted, count, left);
            continue;
        }
        for (int i = 0; i < count; ++i) {
            if (wanted[i].found[0] || _wcsicmp(AfterZeros(d.cFileName), AfterZeros(wanted[i].name)) != 0 || !IsDotNet(path)) continue;
            wcscpy_s(wanted[i].found, path);
            --left;
        }
    } while (left > 0 && FindNextFileW(h, &d));
    FindClose(h);
}

// SharpPluginLoader runs its plugins in the .NET runtime (coreclr.dll). Without the runtime a left-over file does nothing.
void LookForSpl(Wanted* wanted, int count) {
    wchar_t folder[MAX_PATH];
    for (int i = 0; i < count; ++i) wanted[i].found[0] = 0;
    if (GetModuleHandleW(L"coreclr.dll") && Join(folder, gGame, "nativePC\\plugins\\CSharp", "")) FindPlugins(folder, 12, wanted, count, count);
}

void SetName(Wanted& w, const char* dll) { _snwprintf_s(w.name, _TRUNCATE, L"%hs", dll); }

bool SplVersionActive() {
    static Wanted own;                                  // worker thread
    SetName(own, kMod.splDll);
    LookForSpl(&own, 1);
    if (!own.found[0]) return false;
    char shown[MAX_PATH * 3] = "";                      // the log shows the place inside the game folder only
    WideCharToMultiByte(CP_UTF8, 0, own.found + wcslen(gGame), -1, shown, sizeof shown, nullptr, nullptr);
    Log("a SharpPluginLoader version of this mod is installed too: %s. So that they do not both work, this one stays off. "
        "To use this one, close the game and remove that file.", shown);
    return true;
}

// ---------- what ModActive() was asked for ----------
struct Asked { char name[48]; std::atomic<bool> spl; };
constexpr int kMaxAsked = 16;
Asked gAsked[kMaxAsked];
std::atomic<int> gAskedCount{0};

void SetAsked(Wanted& w, const char* name) {
    char dll[64];
    std::snprintf(dll, sizeof dll, "%.59s.dll", name);
    SetName(w, dll);
}

bool SplHas(const char* name) {
    Wanted w;
    SetAsked(w, name);
    LookForSpl(&w, 1);
    return w.found[0] != 0;
}

// Worker thread: looks again after one to two seconds, and less often when that takes long (a slow disk, very many files): at most a hundredth of
// the time goes into it.
void AskedAgain() {
    static Wanted wanted[kMaxAsked];
    static double next;
    const int n = gAskedCount.load(std::memory_order_acquire);
    const double from = Seconds();
    if (!n || from < next) return;
    for (int i = 0; i < n; ++i) SetAsked(wanted[i], gAsked[i].name);
    LookForSpl(wanted, n);
    for (int i = 0; i < n; ++i) gAsked[i].spl.store(wanted[i].found[0] != 0, std::memory_order_relaxed);
    const double now = Seconds();
    next = now + std::clamp((now - from) * 100, 1.2, 10.0);
}

// ---------- settings ----------
// The worker thread owns the file. The game thread owns Setting::value and Setting::text. In between, under gSetLock:
//   gRead    what the worker read from the file; the next frame takes it over
//   gSave    what the game thread wants in the file
//   gUnsaved which of them were changed in the game and are not in the file yet: only these are written, and gRead does not replace them.
//            So a change in the game and a change in the file at the same time are both kept; for the same setting the one in the game counts.
constexpr int kMaxSettings = 192, kMaxTexts = 32;        // these limits stand in lwy_base.h too
constexpr std::uint32_t kTextSize = 1024;
struct Values { double value[kMaxSettings]; char text[kMaxTexts][kTextSize]; bool cut[kMaxTexts]; };      // cut: see Setting::cut
Values gRead, gSave, gFile, gKnown;                     // gFile: worker only. gKnown: game thread only, the values at the last look
bool gUnsaved[kMaxSettings];
SRWLOCK gSetLock = SRWLOCK_INIT;
std::atomic<bool> gReadNew{false};
bool gReadTell;                                         // under gSetLock: call changed() even when no value differs
std::atomic<std::uint32_t> gSaveWanted{0};              // GetTickCount() | 1 of the last change; 0 = nothing to save
std::atomic<bool> gChangedByMod{false};
const char* gSettingsWrong;                              // what is wrong with the mod's table; null = nothing

Setting gExtra[1];                                       // [Settings] WriteLog
int SettingCount() { return kMod.settingCount + 1; }
Setting& SettingAt(int i) { return i < kMod.settingCount ? kMod.settings[i] : gExtra[i - kMod.settingCount]; }
bool InFile(const Setting& s) { return s.kind < Kind::Button && !(s.flags & kMenuOnly); }

bool Blank(char c) { return c == ' ' || c == '\t'; }

struct Found {
    const char *from, *to;       // the value
    const char *all, *allEnd;    // its place in the line: with the quotes around it
    const char *lost, *lostEnd;  // of a Text: what stands behind it and is not read; null = nothing that has to be told
    bool alone;                  // of a Text: nothing but blanks and a comment behind it, so a new value may stand there without quotes
    bool list;                   // of a Text: it begins with a quote, and the quotes belong to it: "one", "two"
    const char* behind;          // when there is no such value: the place for a new line at the end of the section (null = no such section)
};

// The value of a Text in from..end: see Kind::Text in lwy_base.h.
void FindText(const char* from, const char* end, Found& f) {
    const auto sign = [&](const char* p) { return p < end && (*p == ';' || *p == '#'); };
    const auto quote = [&](const char* p) { return static_cast<const char*>(std::memchr(p, '"', static_cast<std::size_t>(end - p))); };
    const char* a = from;
    while (a < end && Blank(*a)) ++a;
    const char* const close = a < end && *a == '"' ? quote(a + 1) : nullptr;
    const char* rest = close ? close + 1 : end;
    while (rest < end && Blank(*rest)) ++rest;
    f.list = close && rest < end && !sign(rest);
    if (close && !f.list) {
        f.from = a + 1;
        f.to = close;
        f.all = a;
        f.allEnd = close + 1;
    } else {
        const char* to = from;
        while (to < end && !(to > from && sign(to) && Blank(to[-1]))) {
            if (const char* second = f.list && *to == '"' ? quote(to + 1) : nullptr) to = second;      // no comment begins between two quotes
            ++to;
        }
        while (to > from && Blank(to[-1])) --to;
        f.from = f.all = a < to ? a : from;
        f.to = f.allEnd = to;
    }
    rest = f.allEnd;
    while (rest < end && Blank(*rest)) ++rest;
    f.alone = rest == end || (rest > f.allEnd && sign(rest));
    if (close && sign(rest) && (!f.list || f.to[-1] == '"')) return;      // behind quotes a comment is meant as one
    while (sign(rest) || (rest < end && Blank(*rest))) ++rest;
    while (end > rest && Blank(end[-1])) --end;
    if (rest < end) {
        f.lost = rest;
        f.lostEnd = end;
    }
}

// A list of texts between quotes, which is read again as it is: "one", "two"
bool IsQuotedList(const char* text) {
    const char* const end = text + std::strlen(text);
    Found f{};
    FindText(text, end, f);
    return f.list && f.from == text && f.to == end;
}

// A text that has to stand between quotes in the file, or it would not be read again as it is.
bool NeedsQuotes(const char* text) {
    if (text[0] == '"') return !IsQuotedList(text);
    return text[0] && (std::strpbrk(text, ";#") || Blank(text[0]) || Blank(text[std::strlen(text) - 1]));
}

// A line break would end a text in the file, and a quote the text between quotes.
void CleanText(const Setting& s) {
    s.text[s.textSize - 1] = 0;
    for (char* p = s.text; *p; ++p) if (*p == '\r' || *p == '\n') *p = ' ';
    if (NeedsQuotes(s.text)) for (char* p = s.text; *p; ++p) if (*p == '"') *p = '\'';
}

// Numbers in the file always have a decimal point, also when another plugin has set the locale of a country with a decimal comma.
_locale_t gPlainLocale;

void PrepareSettings() {
    gPlainLocale = _create_locale(LC_ALL, "C");
    Setting& log = gExtra[0];
    log.section = "Settings";
    log.key = "WriteLog";
    log.en = "Write a log file";
    log.ja = "記録のファイルを書く";
    log.helpEn = "For reporting a problem.";
    log.helpJa = "不具合を知らせるときに使います。";
    log.flags = kAdvanced | kKeep;                       // "Reset to default" never stops a log, as in the C# versions
    int texts = 0, inFile = 0;
    for (int i = 0; i < SettingCount(); ++i) {
        Setting& s = SettingAt(i);
        s.standard = s.value;
        if (i < kMaxSettings) gKnown.value[i] = s.value;
        if (s.kind != Kind::Text) continue;
        ++texts;
        if (texts > kMaxTexts) gSettingsWrong = "too many texts";
        else if (!s.text || !s.textSize || s.textSize > kTextSize) gSettingsWrong = "a text without a buffer of 1 to 1024 bytes";
        else {
            CleanText(s);
            if (InFile(s)) strcpy_s(gKnown.text[inFile++], s.text);
            const std::size_t n = std::strlen(s.text) + 1;
            char* copy = static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, n));
            if (copy) std::memcpy(copy, s.text, n);
            s.standardText = copy ? copy : "";
        }
    }
    if (SettingCount() > kMaxSettings) gSettingsWrong = "too many settings";
}

constexpr DWORD kIniLimit = 64 * 1024;
enum class Form { Plain, Marked, Low, High };            // as it is; with a UTF-8 mark; UTF-16 with the low or the high byte first
alignas(2) unsigned char gIniBytes[kIniLimit];           // the bytes of the file. This and the next ones: worker thread only
char gIniText[3 * kIniLimit];                            // the text, as it is or (from UTF-16) as UTF-8
std::size_t gIniSize;
Form gIniForm;
bool gIniWhole, gIniBroken;                              // was read to its end; is not clean text (zeros, half UTF-16 letters): writing would change it

void SwapBytes(DWORD n) {
    for (DWORD i = 0; i + 1 < n; i += 2) {
        const unsigned char c = gIniBytes[i];
        gIniBytes[i] = gIniBytes[i + 1];
        gIniBytes[i + 1] = c;
    }
}

// Reads the file into gIniText. An editor may have saved it with a byte order mark or as UTF-16.
// false (and nothing is changed) when the file cannot be read, for example because another program holds it.
bool LoadIni() {
    HANDLE h = CreateFileW(gIni, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const unsigned char* raw = gIniBytes;
    DWORD n = 0;
    const bool read = ReadFile(h, gIniBytes, sizeof gIniBytes, &n, nullptr);
    CloseHandle(h);
    if (!read) return false;
    gIniWhole = n < sizeof gIniBytes;
    gIniForm = n >= 2 && raw[0] == 0xFF && raw[1] == 0xFE ? Form::Low : n >= 2 && raw[0] == 0xFE && raw[1] == 0xFF ? Form::High :
               n >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF ? Form::Marked : Form::Plain;
    bool broken = false;
    if (gIniForm == Form::Low || gIniForm == Form::High) {
        if (gIniForm == Form::High) SwapBytes(n);
        const auto convert = [&](DWORD flags) {
            return WideCharToMultiByte(CP_UTF8, flags, reinterpret_cast<const wchar_t*>(raw + 2), static_cast<int>((n - 2) / 2), gIniText,
                                       static_cast<int>(sizeof gIniText - 1), nullptr, nullptr);
        };
        int m = convert(WC_ERR_INVALID_CHARS);
        broken = m <= 0 || n % 2 != 0;
        if (m <= 0) m = convert(0);
        gIniSize = m > 0 ? static_cast<std::size_t>(m) : 0;
    } else {
        const DWORD mark = gIniForm == Form::Marked ? 3 : 0;
        gIniSize = n - mark;
        std::memcpy(gIniText, raw + mark, gIniSize);
    }
    if (!gIniWhole) while (gIniSize && gIniText[gIniSize - 1] != '\n' && gIniText[gIniSize - 1] != '\r') --gIniSize;     // not half a line
    std::size_t zeros = 0;
    for (std::size_t i = 0; i < gIniSize; ++i) if (!gIniText[i]) { gIniText[i] = '?'; ++zeros; }
    if (zeros == gIniSize) gIniSize = 0;        // empty, or only zeros (that is what a power failure can leave)
    gIniBroken = (zeros || broken) && gIniSize;
    gIniText[gIniSize] = 0;
    return true;
}

// gIniText -> gIniBytes, in the form the file had. Gives the number of bytes; 0 when it is too long.
DWORD EncodeIni() {
    const DWORD mark = gIniForm == Form::Plain ? 0 : gIniForm == Form::Marked ? 3 : 2;
    std::memcpy(gIniBytes, gIniForm == Form::Marked ? "\xEF\xBB\xBF" : "\xFF\xFE", mark);
    DWORD n = mark;
    if (gIniForm == Form::Low || gIniForm == Form::High) {
        const int m = MultiByteToWideChar(CP_UTF8, 0, gIniText, static_cast<int>(gIniSize), reinterpret_cast<wchar_t*>(gIniBytes + 2), (kIniLimit - 2) / 2);
        if (m <= 0) return 0;
        n += static_cast<DWORD>(m) * 2;
        if (gIniForm == Form::High) SwapBytes(n);
    } else {
        if (gIniSize + mark >= kIniLimit) return 0;
        std::memcpy(gIniBytes + mark, gIniText, gIniSize);
        n += static_cast<DWORD>(gIniSize);
    }
    return n < kIniLimit ? n : 0;
}

// The length of a text that has to be cut to at most "most" bytes: never in the middle of a UTF-8 letter.
std::size_t CutLength(const char* text, std::size_t length, std::size_t most) {
    if (length <= most) return length;
    std::size_t n = most;
    while (n && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
    return n;
}

const char* Trim(const char* from, const char*& to) {
    while (from < to && (*from == ' ' || *from == '\t')) ++from;
    while (to > from && (to[-1] == ' ' || to[-1] == '\t')) --to;
    return from;
}

bool Same(const char* from, const char* to, const char* word) {
    const std::size_t n = std::strlen(word);
    return static_cast<std::size_t>(to - from) == n && _strnicmp(from, word, n) == 0;
}

// The first "key=value" in the section, without a comment behind it.
bool FindValue(const char* section, const char* key, bool text, Found& f) {
    bool inside = false;
    f = {};
    f.alone = true;
    for (const char* line = gIniText; *line;) {
        const char* end = line + std::strcspn(line, "\r\n");
        const char* next = end;
        if (*next == '\r') ++next;
        if (*next == '\n') ++next;
        const char* stop = line;
        while (stop < end && *stop != ';' && *stop != '#') ++stop;
        const char* b = stop;
        const char* a = Trim(line, b);
        if (a < b && *a == '[') {
            inside = b[-1] == ']' && Same(a + 1, b - 1, section);
            if (inside) f.behind = next;
        } else if (inside && a < b) {
            f.behind = next;
            const char* equals = a;
            while (equals < b && *equals != '=') ++equals;
            const char* keyEnd = equals;
            const char* k = Trim(a, keyEnd);
            if (equals < b && Same(k, keyEnd, key)) {
                if (text) FindText(equals + 1, end, f);
                else {
                    f.to = b;
                    f.from = f.all = Trim(equals + 1, f.to);
                    f.allEnd = f.to;
                }
                return true;
            }
        }
        line = next;
    }
    return false;
}

bool IniText(const Setting& s, char* to, int size) {
    Found f;
    if (!FindValue(s.section, s.key, s.kind == Kind::Text, f)) return false;
    const std::size_t n = CutLength(f.from, static_cast<std::size_t>(f.to - f.from), static_cast<std::size_t>(size - 1));
    std::memcpy(to, f.from, n);
    to[n] = 0;
    return true;
}

bool Replace(std::size_t at, std::size_t old, const char* text) {
    const std::size_t n = std::strlen(text);
    if (gIniSize - old + n >= sizeof gIniText) return false;
    std::memmove(gIniText + at + n, gIniText + at + old, gIniSize - at - old + 1);
    std::memcpy(gIniText + at, text, n);
    gIniSize += n - old;
    return true;
}

// A text as it stands in the file.
struct Quoted {
    char text[kTextSize + 2];
    Quoted(const char* value, bool quotes) {
        std::snprintf(text, sizeof text, quotes ? "\"%s\"" : "%s", value);
        if (quotes) for (char* p = text + 1; p[0] && p[1]; ++p) if (*p == '"') *p = '\'';
    }
};

bool PutValue(const Setting& s, const char* value) {
    Found f;
    const bool text = s.kind == Kind::Text, there = FindValue(s.section, s.key, text, f);
    // A list whose last quote is missing would go on into a comment with a quote in it: then it stands between quotes as any other text
    const auto quotes = [](const char* from, const char* to) { return std::count(from, to, '"'); };
    const bool whole = !there || quotes(value, value + std::strlen(value)) % 2 == 0 || !quotes(f.allEnd, f.allEnd + std::strcspn(f.allEnd, "\r\n"));
    const bool list = text && whole && IsQuotedList(value);
    Quoted q(value, text && !list && (!whole || NeedsQuotes(value) || !f.alone));
    if (list && !f.alone) strcat_s(q.text, " ");             // or the comment right behind it would become a part of it
    if (there) return Replace(static_cast<std::size_t>(f.all - gIniText), static_cast<std::size_t>(f.allEnd - f.all), q.text);
    char line[kTextSize + 160];
    const std::size_t at = f.behind ? static_cast<std::size_t>(f.behind - gIniText) : gIniSize;
    const char* start = at && gIniText[at - 1] != '\n' && gIniText[at - 1] != '\r' ? "\r\n" : "";
    if (f.behind) std::snprintf(line, sizeof line, "%s%s=%s\r\n", start, s.key, q.text);
    else std::snprintf(line, sizeof line, "%s\r\n[%s]\r\n%s=%s\r\n", start, s.section, s.key, q.text);
    return Replace(at, 0, line);
}

double Clamped(const Setting& s, double v) {
    if (!(v == v)) return s.standard;
    if (s.kind == Kind::Bool) return v != 0;
    if (s.kind == Kind::Int || s.kind == Kind::Choice) v = std::floor(v + 0.5);
    if (s.kind == Kind::Key) return v > 0 && v < 0x800 && (static_cast<int>(v) & 0xFF) ? std::floor(v) : 0;
    double high = s.high;
    if (s.kind == Kind::Choice) for (high = -1; s.choicesEn && s.choicesEn[static_cast<int>(high) + 1];) ++high;
    const double low = s.kind == Kind::Choice ? 0 : s.low;
    return v < low ? low : v > high ? high : v;
}

int FirstChoice(const Setting& s) { return s.kind == Kind::Choice ? static_cast<int>(s.low) : 0; }     // the number of the first choice in the file

// as it stands in the file
void ValueText(const Setting& s, double v, char* to, int size) {
    if (s.kind == Kind::Key) KeyName(static_cast<int>(v), to, size);
    else if (s.kind == Kind::Float) _snprintf_l(to, static_cast<std::size_t>(size), std::fabs(v) < 1e5 ? "%.6g" : "%.15g", gPlainLocale, v);
    else std::snprintf(to, static_cast<std::size_t>(size), "%d", static_cast<int>(v) + FirstChoice(s));
}

// one value of the text gIniText; a number outside of the limits gives the nearest one, a missing or wrong value the default
double ReadValue(const Setting& s, bool complain) {
    char v[96];
    if (!IniText(s, v, sizeof v) || (!v[0] && s.kind != Kind::Key)) return s.standard;
    if (s.kind == Kind::Bool) {
        for (const char* yes : {"1", "true", "on", "yes"}) if (!_stricmp(v, yes)) return 1;
        for (const char* no : {"0", "false", "off", "no"}) if (!_stricmp(v, no)) return 0;
        if (complain) Log("ini: [%s] %s=%s is neither 1 nor 0; %d is used", s.section, s.key, v, s.standard != 0);
        return s.standard;
    }
    if (s.kind == Kind::Key) {
        const int k = KeyFromName(v);
        if (!k && v[0] && _stricmp(v, "none") != 0) {
            if (complain) Log("ini: [%s] %s=%s is not the name of a key; no key is used", s.section, s.key, v);
        }
        return k;
    }
    char* end = nullptr;
    const double first = FirstChoice(s), d = _strtod_l(v, &end, gPlainLocale) - first, c = Clamped(s, d);
    const bool number = end != v && !*end && std::isfinite(d) && (s.kind == Kind::Float || std::floor(d) == d);
    // a limit such as 0.1f (0.100000001...) stands in the file with 6 digits, which can be a little outside of the limits: nothing to tell
    const bool outside = std::fabs(c - d) > 1e-5 * std::fabs(c);
    const double use = !number ? s.standard : outside && (s.flags & kOutsideIsOne) ? 1 : c;
    if (complain && (!number || outside))
        Log("ini: [%s] %s=%s is not a number from %g to %g; %g is used", s.section, s.key, v, Clamped(s, -1e300) + first, Clamped(s, 1e300) + first, use + first);
    return use;
}

// under gSetLock: these values are dealt with. Those that were changed again in the meantime stay marked.
void Settled(const Values& saved) {
    for (int i = 0, t = 0; i < SettingCount(); ++i) {
        const Setting& s = SettingAt(i);
        if (!InFile(s)) continue;
        const bool same = s.kind == Kind::Text ? !std::strcmp(saved.text[t], gSave.text[t]) : saved.value[i] == gSave.value[i];
        if (s.kind == Kind::Text) ++t;
        if (same) gUnsaved[i] = false;
    }
}

// gIniText -> gFile -> gRead. "saved" (after a save): the values that are in the file now.
void ReadSettings(const Values* saved = nullptr) {
    for (int i = 0, t = 0; i < SettingCount(); ++i) {
        const Setting& s = SettingAt(i);
        if (!InFile(s)) continue;
        if (s.kind == Kind::Text) {
            if (!IniText(s, gFile.text[t], static_cast<int>(s.textSize))) std::snprintf(gFile.text[t], s.textSize, "%s", s.standardText);
            Found f;
            const bool there = FindValue(s.section, s.key, true, f), tell = !saved && there;
            gFile.cut[t] = there && f.to - f.from >= static_cast<std::ptrdiff_t>(s.textSize);
            if (tell && gFile.cut[t])
                Log("ini: [%s] %s is longer than %u bytes; the rest is ignored", s.section, s.key, s.textSize - 1);
            if (tell && f.lost)
                Log("ini: [%s] %s: \"%.*s\" at the end is not read. If it belongs to the text, put all of it between quotes: %s=\"...\"", s.section, s.key,
                    static_cast<int>(CutLength(f.lost, static_cast<std::size_t>(f.lostEnd - f.lost), 200)), f.lost, s.key);
            ++t;
        } else gFile.value[i] = ReadValue(s, !saved);
    }
    AcquireSRWLockExclusive(&gSetLock);
    if (saved) Settled(*saved);
    gRead = gFile;
    gReadTell |= !saved;
    gReadNew.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&gSetLock);
}

// game thread. true when changed() has to be called
bool TakeRead() {
    if (!gReadNew.load(std::memory_order_acquire)) return false;
    AcquireSRWLockExclusive(&gSetLock);
    bool tell = gReadTell;
    gReadTell = false;
    gReadNew.store(false, std::memory_order_relaxed);
    for (int i = 0, t = 0; i < SettingCount(); ++i) {
        Setting& s = SettingAt(i);
        if (!InFile(s)) continue;
        const int text = s.kind == Kind::Text ? t++ : -1;
        if (gUnsaved[i]) continue;
        if (text >= 0) {
            s.cut = gRead.cut[text];
            if (!std::strcmp(s.text, gRead.text[text])) continue;
            strcpy_s(s.text, s.textSize, gRead.text[text]);
            strcpy_s(gKnown.text[text], s.text);
        } else {
            if (s.value == gRead.value[i]) continue;
            s.value = gKnown.value[i] = gRead.value[i];
        }
        tell = true;
    }
    ReleaseSRWLockExclusive(&gSetLock);
    return tell;
}

// game thread: looks which values the menu or the mod changed and hands them to the worker
void WantSave() {
    bool any = false;
    AcquireSRWLockExclusive(&gSetLock);
    for (int i = 0, t = 0; i < SettingCount(); ++i) {
        Setting& s = SettingAt(i);
        if (!InFile(s)) continue;
        bool differs;
        if (s.kind == Kind::Text) {
            s.text[s.textSize - 1] = 0;
            differs = std::strcmp(s.text, gKnown.text[t]) != 0;
            if (differs) {                       // not when it is as it was read: an odd text of the file must not count as a change
                CleanText(s);
                s.cut = 0;
            }
            strcpy_s(gKnown.text[t], s.text);
            strcpy_s(gSave.text[t++], s.text);
        } else {
            // the menu may change it in this very moment, from its own thread: then its number stays, and it raises "changed" once more
            std::atomic_ref<double> value(s.value);
            double seen = value.load(std::memory_order_relaxed);
            const double use = Clamped(s, seen);
            if (std::memcmp(&use, &seen, sizeof use) != 0) value.compare_exchange_strong(seen, use, std::memory_order_relaxed);
            differs = use != gKnown.value[i];
            gSave.value[i] = gKnown.value[i] = use;
        }
        gUnsaved[i] |= differs;
        any |= differs;
    }
    if (any) gSaveWanted.store(GetTickCount() | 1, std::memory_order_release);
    ReleaseSRWLockExclusive(&gSetLock);
}

// One line for the log: every setting that is not at its default. A mod whose switch in the menu is only for this start of the game (kMenuOnly) has
// another "Enabled" in the ini file, for the start: the line says which one is which.
void LogSettings() {
    char line[900];
    int n = std::snprintf(line, sizeof line, "settings:"), other = 0;
    const auto isNow = [](const Setting& s) { return s.kind == Kind::Bool && (s.flags & kMenuOnly) && !std::strcmp(s.key, "Enabled"); };
    bool two = false;
    for (int i = 0; i < SettingCount(); ++i) two |= isNow(SettingAt(i));
    for (int i = 0; i < SettingCount(); ++i) {
        const Setting& s = SettingAt(i);
        const bool now = isNow(s), text = s.kind == Kind::Text, enabled = !std::strcmp(s.key, "Enabled");
        if (!InFile(s) && !(now && gStarted)) continue;         // before the start it has no value of its own yet
        if (!enabled && (text ? !std::strcmp(s.text, s.standardText) : s.value == s.standard)) { ++other; continue; }
        char v[120];
        if (text) std::snprintf(v, sizeof v, "\"%.100s\"", s.text);
        else ValueText(s, s.value, v, sizeof v);
        const char* const which = !two || !enabled ? "" : now ? " now" : " at the start of the game";
        if (n < static_cast<int>(sizeof line) - 200) n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), " %s%s=%s", s.key, which, v);
    }
    Log("%s (%d at the default)", line, other);
}

double gLogSettingsAt;                                   // game thread; 0 = not wanted

void Changed(bool now) {
    gDetail.store(gExtra[0].On(), std::memory_order_relaxed);
    gLogSettingsAt = now ? 0 : Seconds() + 1;           // a slider that moves changes the value in every frame: one line when it rests
    if (now) LogSettings();
    if (kMod.changed && !gStopped && (!gOff || kMod.changedWhileOff)) kMod.changed();
}

// the text of a new ini file goes to gIniText
void DefaultIni() {
    gIniSize = 0;
    gIniText[0] = 0;
    gIniForm = Form::Plain;
    gIniWhole = true;
    gIniBroken = false;
    char line[1400], value[64];
    auto add = [&] { Replace(gIniSize, 0, line); };
    std::snprintf(line, sizeof line, "; %s %s - settings. Save this file while the game runs and the change is used about a second later.\r\n"
                  "; The most important ones are also in the menu in the game: F5, or F6 if F5 opens another menu.\r\n", kMod.titleEn, kMod.version);
    add();
    for (int i = 0; i < SettingCount(); ++i) {
        const char* section = SettingAt(i).section;
        if (!InFile(SettingAt(i))) continue;
        bool before = false;
        for (int j = 0; j < i; ++j) before |= InFile(SettingAt(j)) && !_stricmp(SettingAt(j).section, section);
        if (before) continue;
        std::snprintf(line, sizeof line, "\r\n[%s]\r\n", section);
        add();
        for (int j = 0; j < SettingCount(); ++j) {
            const Setting& s = SettingAt(j);
            if (_stricmp(s.section, section) != 0) continue;
            if (s.kind == Kind::Heading) {
                if (s.helpEn[0]) { std::snprintf(line, sizeof line, "; %s\r\n", s.helpEn); add(); }
                continue;
            }
            if (!InFile(s)) continue;
            const bool plain = s.kind == Kind::Bool && !s.helpEn[0] && !s.iniHelp[0] && !(s.flags & kIniOnly);     // the menu shows its name
            if (!plain) {
                const char* const help = s.iniHelp[0] ? s.iniHelp : s.helpEn;
                int n = std::snprintf(line, sizeof line, "; %s%s%s", s.en, help[0] ? ": " : "", help);
                auto more = [&](const char* a, const char* b = "", const char* c = "", const char* d = "") {
                    if (n > 0 && n < static_cast<int>(sizeof line) - 1) n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), "%s%s%s%s", a, b, c, d);
                };
                if (s.kind == Kind::Bool) more(" (1 = on, 0 = off)");
                if (s.kind == Kind::Int || s.kind == Kind::Float) {
                    char high[64];
                    ValueText(s, s.low, value, sizeof value);
                    ValueText(s, s.high, high, sizeof high);
                    more(" (", value, " to ", high);
                    more(")");
                }
                if (s.kind == Kind::Choice) {
                    for (int c = 0; s.choicesEn && s.choicesEn[c]; ++c) {
                        std::snprintf(value, sizeof value, "%d = ", c + FirstChoice(s));
                        more(c ? ", " : " (", value, s.choicesEn[c]);
                    }
                    more(")");
                }
                if (s.flags & kNextStart) more(" Counts from the next start of the game.");
                add();
                std::snprintf(line, sizeof line, "\r\n");
                add();
            }
            if (s.kind == Kind::Text) std::snprintf(line, sizeof line, "%s=%s\r\n", s.key, Quoted(s.standardText, NeedsQuotes(s.standardText)).text);
            else {
                ValueText(s, s.standard, value, sizeof value);
                std::snprintf(line, sizeof line, "%s=%s\r\n", s.key, value);
            }
            add();
        }
    }
}

bool WriteAll(HANDLE h, DWORD size) {
    DWORD done = 0;
    return WriteFile(h, gIniBytes, size, &done, nullptr) && done == size && FlushFileBuffers(h);
}

void WriteDefaultIni() {
    if (!gIni[0]) return;
    HANDLE h = CreateFileW(gIni, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_EXISTS) Log("could not create the ini file (error %lu); the default settings are used", GetLastError());
        return;
    }
    DefaultIni();
    const DWORD size = EncodeIni();
    const bool ok = size && WriteAll(h, size);
    CloseHandle(h);
    if (ok) Log("the ini file was created with the default settings");
    else Log("the ini file could not be written completely");
}

// Changes whenever the file is saved; 0 when there is no file.
std::uint64_t IniStamp(const wchar_t* file = gIni) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!file[0] || !GetFileAttributesExW(file, GetFileExInfoStandard, &d)) return 0;
    return ((static_cast<std::uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime) * 31 + d.nFileSizeLow + 1;
}

// Puts the values that were changed in the game into the file; everything else in the file stays as it is, byte for byte.
// The new file is written next to the old one and then takes its place, so a crash in between leaves the old one.
// Later: somebody holds the file or just saved it. Never: this file cannot take the change, which then counts only until the file is saved again.
// "seen" becomes the stamp of the file as it is known now: a save by an editor after that is noticed.
enum class Saved { Yes, Later, Never };
DWORD gSaveError;
constexpr auto kRenameInfoEx = static_cast<FILE_INFO_BY_HANDLE_CLASS>(22);     // FileRenameInfoEx, Windows 10 1709 and later

// Puts the new file in the place of the ini file, unless that one is not the one with this stamp any more.
bool TakePlace(const wchar_t* other, std::uint64_t stamp) {
    // While the old file is held here, no editor can write to it, so nothing gets lost between the look at the stamp and the exchange.
    HANDLE hold = CreateFileW(gIni, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    const bool old = hold != INVALID_HANDLE_VALUE;             // no old file: then one that appears now is not replaced
    if (!old && (stamp || GetLastError() != ERROR_FILE_NOT_FOUND)) { gSaveError = GetLastError(); return false; }
    bool same = IniStamp() == stamp, ok = false;
    if (same) {
        // the kind of rename that can replace a file that is open: 1 = replace, 2 = POSIX
        struct { DWORD flags; HANDLE root; DWORD bytes; wchar_t name[MAX_PATH]; } to = {old ? 3u : 2u, nullptr, static_cast<DWORD>(wcslen(gIni) * sizeof(wchar_t)), {}};
        wcscpy_s(to.name, gIni);
        HANDLE h = CreateFileW(other, DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        ok = h != INVALID_HANDLE_VALUE && SetFileInformationByHandle(h, kRenameInfoEx, &to, sizeof to);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    if (old) CloseHandle(hold);
    if (ok || !same) return ok;
    // an older Windows, Wine or another file system: the usual way, with a very short gap after the look at the stamp
    ok = IniStamp() == stamp && MoveFileExW(other, gIni, (old ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH);
    if (!ok) gSaveError = GetLastError();
    return ok;
}

Saved TrySave(std::uint64_t& seen, const Values& save, const bool* unsaved) {
    if (!gIni[0]) return Saved::Never;
    const std::uint64_t stamp = IniStamp();
    bool fresh = false;                         // no file, or nothing in it: write all settings
    if (LoadIni()) fresh = gIniSize == 0;
    else {
        gSaveError = GetLastError();
        if (stamp) return Saved::Later;
        fresh = true;
    }
    if (fresh) DefaultIni();
    if (gIniBroken) { Log("the ini file is not clean text (zero bytes or half letters); the change is not saved"); return Saved::Never; }
    if (!gIniWhole) { Log("the ini file is too long; the change is not saved"); return Saved::Never; }
    int count = 0;
    for (int i = 0, t = 0; i < SettingCount(); ++i) {
        const Setting& s = SettingAt(i);
        if (!InFile(s)) continue;
        const int text = s.kind == Kind::Text ? t++ : -1;
        if (!unsaved[i] && !fresh) continue;
        char now[kTextSize], want[kTextSize];
        const bool there = IniText(s, now, sizeof now);
        if (text >= 0) {
            strcpy_s(want, save.text[text]);
            if (there ? !std::strcmp(now, want) : !std::strcmp(want, s.standardText)) continue;
        } else {
            char a[64];
            ValueText(s, save.value[i], want, sizeof want);
            ValueText(s, ReadValue(s, false), a, sizeof a);
            if (!std::strcmp(a, want) && (there || save.value[i] == s.standard)) continue;
        }
        if (!PutValue(s, want)) { Log("the ini file is too long; the change is not saved"); return Saved::Never; }
        ++count;
    }
    if (count) {
        const DWORD size = EncodeIni(), attributes = GetFileAttributesW(gIni);
        if (!size) { Log("the ini file is too long; the change is not saved"); return Saved::Never; }
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY)) { gSaveError = ERROR_ACCESS_DENIED; return Saved::Later; }
        wchar_t other[MAX_PATH];
        if (_snwprintf_s(other, MAX_PATH, _TRUNCATE, L"%ls.new", gIni) < 0) return Saved::Never;
        HANDLE h = CreateFileW(other, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) { gSaveError = GetLastError(); return Saved::Later; }
        bool ok = WriteAll(h, size);
        if (!ok) gSaveError = GetLastError();
        CloseHandle(h);
        const std::uint64_t mine = IniStamp(other);
        if (!ok || !TakePlace(other, stamp)) { DeleteFileW(other); return Saved::Later; }
        seen = mine;
        Detail("%d changed setting(s) saved to the ini file", count);
    } else seen = stamp;
    ReadSettings(&save);                        // also takes over what an editor changed in the file since the last look
    return Saved::Yes;
}

Saved SaveIni(std::uint64_t& seen) {
    static Values save;
    static bool unsaved[kMaxSettings];
    AcquireSRWLockShared(&gSetLock);
    save = gSave;
    std::memcpy(unsaved, gUnsaved, sizeof unsaved);
    ReleaseSRWLockShared(&gSetLock);
    const Saved result = TrySave(seen, save, unsaved);
    if (result == Saved::Never) {               // the log says so; from now on the next save of the file counts for these settings too
        AcquireSRWLockExclusive(&gSetLock);
        Settled(save);
        ReleaseSRWLockExclusive(&gSetLock);
    }
    return result;
}

// ---------- the per-frame call ----------
void Register() {
    Shared* s = SharedBlock();
    if (!s) return;
    gRecord.size = sizeof gRecord;
    gRecord.protocol = kProtocol;
    gRecord.menuVersion = kMenuVersion;
    gRecord.settingSize = sizeof(Setting);
    gRecord.name = kMod.name;
    gRecord.version = kMod.version;
    gRecord.titleEn = kMod.titleEn;
    gRecord.titleJa = kMod.titleJa;
    gRecord.aboutEn = kMod.aboutEn;
    gRecord.aboutJa = kMod.aboutJa;
    gRecord.settings = kMod.settings;
    gRecord.settingCount = static_cast<std::uint32_t>(kMod.settingCount);
    gRecord.extra = gExtra;
    gRecord.extraCount = 1;
    AcquireSRWLockExclusive(&s->lock);
    const std::uint32_t n = s->modCount.load(std::memory_order_relaxed);
    if (n < 128) {
        s->mods[n].store(&gRecord, std::memory_order_release);
        s->modCount.store(n + 1, std::memory_order_release);
        gIndex = static_cast<int>(n);
    }
    ReleaseSRWLockExclusive(&s->lock);
    if (gIndex < 0) Log("no room in the list of mods: this one is not in the menu");
}

void Frame() {
    // first what was changed in the game, so that a value read from the file at the same time does not replace it
    const bool changed = gRecord.changed.exchange(0, std::memory_order_acquire) | static_cast<std::uint32_t>(gChangedByMod.exchange(false));
    if (changed) WantSave();
    const bool read = TakeRead();
    if (read || changed) Changed(read);
    if (gLogSettingsAt && Seconds() > gLogSettingsAt) {
        gLogSettingsAt = 0;
        LogSettings();
    }
    if (gStopped) return;
    if (gOff) {                          // not together with a SharpPluginLoader version: that one says it itself
        if (kMod.offTick && !gStop.load(std::memory_order_acquire)) kMod.offTick();
        return;
    }
    if (gStop.load(std::memory_order_acquire)) {
        gStopped = true;
        gRecord.state = StoppedForSpl;
        if (gStarted && kMod.stop) kMod.stop();
        Log("stopped");
        return;
    }
    if (!gStarted) {
        gStarted = true;
        for (int i = 0; i < kMod.settingCount; ++i) if (!std::strcmp(kMod.settings[i].key, "Enabled")) {
            gRecord.offAtStart = !kMod.settings[i].On();
            break;
        }
        if (kMod.start && !kMod.start()) {
            if (!gOff) Log("the mod does nothing in this game start");
            gOff = true;
        }
        if (gOff) {                      // also after StopWorking()
            gRecord.state = Off;
            return;
        }
        gRecord.state = Working;
    }
    for (int i = 0; i < kMod.settingCount; ++i) {
        Setting& s = kMod.settings[i];
        if (!s.pressed) continue;
        s.pressed = 0;
        if (s.press) s.press();
        if (gOff) return;
    }
    if (kMod.tick) kMod.tick();
}

}  // namespace

void SetOverlay(OverlayFn draw) { gRecord.overlay.store(draw, std::memory_order_release); }

void PlaceName(std::uint64_t address, char* to, int size) {
    HMODULE m = nullptr;
    char file[MAX_PATH] = "";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(address), &m))
        GetModuleFileNameA(m, file, MAX_PATH);
    const char* name = std::strrchr(file, '\\');
    std::snprintf(to, static_cast<std::size_t>(size), "%.60s+0x%llX", name ? name + 1 : "?",
                  static_cast<unsigned long long>(address - reinterpret_cast<std::uint64_t>(m)));
}

void StopWorking(const char* why) {
    if (gOff) return;
    gOff = true;
    gRecord.state = Off;
    Log("nothing is done until the game is restarted: %s", why);
}

namespace {

// Code can run there: in the exe, in a DLL, or in memory that a mod made for a jump of its own
bool Runs(std::uint64_t address) {
    MEMORY_BASIC_INFORMATION m;
    return address && VirtualQuery(reinterpret_cast<LPCVOID>(address), &m, sizeof m) && m.State == MEM_COMMIT && !(m.Protect & PAGE_GUARD) &&
           (m.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

// The update that belongs to the table itself: of the game, or of the DLL in which that copy lies
bool IsOwners(std::uint64_t update) {
    if (gBelow == gExe + kMainTable) return update == gExe + kMainUpdate;
    HMODULE a = nullptr, b = nullptr;
    constexpr DWORD kHow = GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS;
    return GetModuleHandleExW(kHow, reinterpret_cast<LPCWSTR>(gBelow), &a) && GetModuleHandleExW(kHow, reinterpret_cast<LPCWSTR>(update), &b) && a == b;
}

// What would be called without us. Some mods write their own update into the game's table, or into the one that the object has at that time. The
// object uses neither any more once a DLL of ours has put its copy on top. So each of them asks the table below its own in every frame: a mod that
// comes later is called, too, and one that takes itself out is not called any more.
// The later one may have found our update in the object's table and call that as the one before: then we are inside already, and go on with what was
// there before it.
// What this cannot do: (1) When a DLL with a base from before 2026-12-30 stands directly in front of the game's table, a mod that comes later and
// writes there is not called, as before. (2) Two later mods, and the second one takes the update before it from the object but writes into the
// game's table: the first of the two is not called any more.
UpdateFn Next() {
    if (gInside > 1) {
        const std::uint64_t before = reinterpret_cast<std::uint64_t>(gOriginal);
        if (gInside == 2 && before != gNow && Runs(before)) return gOriginal;
        return reinterpret_cast<UpdateFn>(gOwners ? gOwners : gExe + kMainUpdate);
    }
    static std::uint64_t left;
    static int told;
    std::uint64_t now;
    if (!Read(gBelow + kUpdateSlot * 8, now) || now == gNow) left = 0;
    else if (const bool runs = Runs(now); runs || now != left) {
        if (++told <= 6) {
            char place[96];
            PlaceName(now, place, sizeof place);
            Log("another mod changed the table %s: the update of every frame there is now %s (0x%llX); %s", gBelow == gExe + kMainTable ? "of the game" : "below ours",
                place, static_cast<unsigned long long>(now), runs ? "it is called" : "no code can run there, so the one before is called");
        }
        (runs ? gNow : left) = now;
        if (runs && IsOwners(now)) gOriginal = reinterpret_cast<UpdateFn>(gOwners = now);      // the one from before us has gone, maybe its DLL, too
    }
    return reinterpret_cast<UpdateFn>(gNow);
}

std::uint64_t Update(void* self, void* a, void* b, void* c) {
    ++gInside;
    if (gInside > 1) {                   // a second time in the same frame, see Next()
        const std::uint64_t r = Next()(self, a, b, c);
        --gInside;
        return r;
    }
    if (gFirstFrame) {
        gFirstFrame = false;
        Log("the per-frame call works (first frame %.1f s after the DLL was loaded)", Seconds());
        Register();
    }
    gRecord.ticks.fetch_add(1, std::memory_order_relaxed);
    static bool told;
    if (const std::uint32_t error = told ? 0 : gRecord.overlayError.load(std::memory_order_acquire)) {
        told = true;
        char place[96];
        PlaceName(gRecord.overlayErrorAt, place, sizeof place);
        Log("what this mod draws over the game crashed (error 0x%08X at %s). It is not drawn any more until the game is restarted; the rest goes on.", error, place);
    }
    if (const std::uint32_t error = gRecord.panelError.exchange(0, std::memory_order_acquire)) {
        char place[96];
        PlaceName(gRecord.panelErrorAt, place, sizeof place);
        Log("the page of this mod in the menu crashed (error 0x%08X at %s). That part is not shown any more until the game is restarted; the rest goes on.",
            error, place);
    }
    Frame();
    MenuTick();
    const std::uint64_t r = Next()(self, a, b, c);
    --gInside;
    return r;
}

enum class Hooked { No, Yes, Refused };

Hooked InstallUpdate() {
    const std::uint64_t main = Ptr(gExe + kMainPtr);
    if (!main) return Hooked::No;
    const std::uint64_t table = Ptr(main);
    std::uint64_t entries[kMainTableSize];
    if (!table || !Read(table, entries, sizeof entries)) return Hooked::No;
    const bool games = table == gExe + kMainTable;
    // while the base class is still being built the object has another table; another mod of this kind leaves a copy outside the exe
    if (!games && table >= gExe && table < gExeEnd) return Hooked::No;
    if (entries[0] != gExe + kMainDelete || entries[3] != gExe + kMainSlot3) {
        Log("the game's main object does not look as expected (table 0x%llX: %llX %llX %llX); the mod does nothing",
            static_cast<unsigned long long>(table), static_cast<unsigned long long>(entries[0]), static_cast<unsigned long long>(entries[3]),
            static_cast<unsigned long long>(entries[kUpdateSlot]));
        return Hooked::Refused;
    }
    char place[96];
    PlaceName(entries[kUpdateSlot], place, sizeof place);
    if (!Runs(entries[kUpdateSlot])) {           // somebody may be at work there: a few seconds
        static int tries;
        if (++tries < 200) return Hooked::No;
        Log("the update of every frame in table 0x%llX is %s (0x%llX), where no code can run; the mod does nothing",
            static_cast<unsigned long long>(table), place, static_cast<unsigned long long>(entries[kUpdateSlot]));
        return Hooked::Refused;
    }
    const bool taken = games && entries[kUpdateSlot] != gExe + kMainUpdate;
    gBelow = table;
    gNow = entries[kUpdateSlot];
    gOwners = games ? gExe + kMainUpdate : IsOwners(gNow) ? gNow : 0;
    std::memcpy(gTable, entries, sizeof gTable);
    gOriginal = reinterpret_cast<UpdateFn>(entries[kUpdateSlot]);
    gTable[kUpdateSlot] = reinterpret_cast<std::uint64_t>(&Update);
    // one aligned 8-byte exchange: the game sees either the old table or the complete new one
    if (InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(main), reinterpret_cast<LONG64>(gTable), static_cast<LONG64>(table)) !=
        static_cast<LONG64>(table))
        return Hooked::No;      // another mod was faster: read its table in the next round
    if (taken) Log("per-frame call installed (in front of %s, which another mod wrote into the game's table; it is called as before)", place);
    else Log("per-frame call installed (%s)", games ? "directly on the game's table" : "on top of another mod's table");
    return Hooked::Yes;
}

// ---------- worker thread ----------
DWORD WINAPI Worker(void*) {
    wchar_t folder[MAX_PATH];
    if (FolderOf(gModule, folder)) {
        Join(gIni, folder, kMod.name, ".ini");
        Join(gLogPath, folder, kMod.name, ".log");
    }
    FolderOf(nullptr, gGame);

    // the same mod twice in one game (a renamed copy of the DLL): the first one works, and keeps its log
    char mutex[128];
    std::snprintf(mutex, sizeof mutex, "Local\\LoneWolfYamamoto.MHW.%s.%lu", kMod.name, GetCurrentProcessId());
    HANDLE only = CreateMutexA(nullptr, FALSE, mutex);
    if (only && GetLastError() == ERROR_ALREADY_EXISTS) return 0;       // the handle stays open on purpose, also below

    if (gLogPath[0])
        gLog = CreateFileW(gLogPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    Log("%s %s for Stracker's Loader, %04d-%02d-%02d", kMod.name, kMod.version, t.wYear, t.wMonth, t.wDay);

    std::uint32_t lfanew = 0, signature = 0, stamp = 0, size = 0;
    if (!Read(gExe + 0x3C, lfanew) || lfanew >= 0x1000 || !Read(gExe + lfanew, signature) || signature != 0x4550 ||
        !Read(gExe + lfanew + 8, stamp) || !Read(gExe + lfanew + 0x50, size) || stamp != kBuild421810) {
        Log("this is not game version 15.23 (build 421810): timestamp 0x%08X. The mod does nothing.", stamp);
        return 0;
    }
    gExeEnd = gExe + size;
    Log("game build 421810; when this DLL was loaded: main object %s, unit manager %s, SharpPluginLoader's runtime %s",
        gMainAtLoad ? "there" : "not yet", gUnitAtLoad ? "there" : "not yet", GetModuleHandleW(L"coreclr.dll") ? "there now" : "not there now");

    PrepareSettings();
    if (gSettingsWrong) {
        Log("the table of settings is wrong (%s); the mod does nothing", gSettingsWrong);
        return 0;
    }
    WriteDefaultIni();
    std::uint64_t seen = IniStamp();
    bool iniOk = LoadIni() || seen == 0;
    if (!iniOk) Log("the ini file cannot be read now; the default settings are used until it can");
    ReadSettings();

    while (!Ptr(gExe + kMainPtr)) Sleep(50);
    // SharpPluginLoader starts before the game's main object is made, so by now its runtime is there if it is used at all
    if (SplVersionActive()) return 0;
    for (;;) {
        const Hooked h = InstallUpdate();
        if (h == Hooked::Refused) return 0;
        if (h == Hooked::Yes) break;
        Sleep(20);
    }
    int failures = 0;
    for (int round = 1;; ++round) {
        Sleep(250);
        const std::uint32_t wanted = gSaveWanted.load(std::memory_order_acquire);
        // when the slider rests; if the file cannot be written for 10 seconds, only every 5 seconds
        if (wanted && GetTickCount() - wanted > 400 && GetTickCount() - wanted < 0x80000000u && (failures < 40 || round % 20 == 0)) {
            const Saved saved = SaveIni(seen);
            if (saved == Saved::Later) {
                if (++failures == 40) Log("the ini file could not be written (error %lu); the changes count in this game, trying again every 5 seconds", gSaveError);
            } else {
                if (failures >= 40 && saved == Saved::Yes) Log("the ini file could be written now");
                failures = 0;
                std::uint32_t same = wanted;
                gSaveWanted.compare_exchange_strong(same, 0);        // changed again in the meantime: once more
                if (saved == Saved::Yes) iniOk = true;
            }
        }
        AskedAgain();
        if (round % 4 != 0) continue;
        // SharpPluginLoader also takes plugins that are copied in while the game runs
        if (round % 40 == 0 && !gStop.load(std::memory_order_relaxed) && SplVersionActive()) gStop.store(true, std::memory_order_release);
        const std::uint64_t now = IniStamp();
        if (now == 0 || (now == seen && iniOk)) continue;
        Sleep(200);
        if (IniStamp() != now) continue;        // the editor has not finished: look again in the next round
        const bool ok = LoadIni();
        if (!ok && (iniOk || now != seen)) Log("the ini file was saved but cannot be read now; the settings stay as they are, trying again");
        seen = now;
        iniOk = ok;
        if (!ok) continue;
        Log("the ini file was saved; reading it again");
        ReadSettings();
    }
}

}  // namespace

// ---------- shared functions ----------
std::uint64_t Exe() { return gExe; }

bool Read(std::uint64_t address, void* to, std::size_t size) {
    if (address < 0x10000 || address >= 0x7FFFFFFF0000ull) return false;
    SIZE_T done = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), to, size, &done) && done == size;
}

bool Write(std::uint64_t address, const void* from, std::size_t size) {
    if (address < 0x10000 || address >= 0x7FFFFFFF0000ull) return false;
    if (!gExeEnd || (address + size > gExe && address < gExeEnd)) return false;     // never into the exe image
    SIZE_T done = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), from, size, &done) && done == size;
}

std::uint64_t Ptr(std::uint64_t address) {
    std::uint64_t p = 0;
    return Read(address, p) && Plausible(p) ? p : 0;
}

bool ReadText(std::uint64_t address, char* to, int size) {
    for (int i = 0; i < size; ++i) to[i] = 0;
    // in one piece if possible; near the end of a memory region byte by byte
    if (!Read(address, to, static_cast<std::size_t>(size - 1)))
        for (int i = 0; i < size - 1; ++i) {
            if (!Read(address + i, to + i, 1)) { to[0] = 0; return false; }
            if (!to[i]) break;
        }
    for (int i = 0; to[i]; ++i)
        if (to[i] < 0x20 || to[i] > 0x7E) { to[0] = 0; return false; }
    return to[0] != 0;
}

// The way the game itself finds the own hunter (exe+0x1B42010): sPlayer has 24 places of 0x740 bytes; a place counts when one of its two
// numbers at +0x50 is not negative, and the own one is the place whose id (+0x48) equals the id at sPlayer+0xAE40.
std::uint64_t MainPlayer() {
    const std::uint64_t list = Ptr(gExe + kPlayerPtr);
    std::uint64_t own;
    if (!list || !Read(list + 0xAE40, own)) return 0;
    for (int i = 0; i < 24; ++i) {
        struct { std::uint64_t id; std::int32_t used[2]; std::uint64_t unit; } place;
        if (!Read(list + 0x48 + i * 0x740ull, place)) return 0;
        if ((place.used[0] < 0 && place.used[1] < 0) || place.id != own) continue;
        std::uint32_t state;
        if (!Plausible(place.unit) || !Read(place.unit + 0xC, state) || !(state & 0xE)) return 0;
        return place.unit;
    }
    return 0;
}

std::uint64_t WeaponOf(std::uint64_t player) {
    const std::uint64_t weapon = Ptr(player + 0x76B0);
    std::uint32_t state;
    return weapon && Read(weapon + 0xC, state) && (state & 0xE) ? weapon : 0;
}

int WeaponType(std::uint64_t weapon) {
    std::int32_t type;
    return weapon && Read(weapon + 0x9F8, type) && type >= 0 && type < 14 ? type : -1;
}

bool CurrentAction(std::uint64_t player, Action& a) {
    std::int32_t v[2];
    if (!Read(player + 0x6274, v)) return false;
    a.set = v[0];
    a.id = v[1];
    return true;
}

void SettingChanged() { gChangedByMod.store(true, std::memory_order_release); }

// ---------- names of keys ----------
namespace {
struct Named { const char* name; int key; };
constexpr Named kKeys[] = {
    {"Backspace", VK_BACK}, {"Tab", VK_TAB}, {"Enter", VK_RETURN}, {"Pause", VK_PAUSE}, {"CapsLock", VK_CAPITAL}, {"Escape", VK_ESCAPE}, {"Esc", VK_ESCAPE},
    {"Space", VK_SPACE}, {"PageUp", VK_PRIOR}, {"PageDown", VK_NEXT}, {"End", VK_END}, {"Home", VK_HOME}, {"Left", VK_LEFT}, {"Up", VK_UP},
    {"Right", VK_RIGHT}, {"Down", VK_DOWN}, {"PrintScreen", VK_SNAPSHOT}, {"Insert", VK_INSERT}, {"Ins", VK_INSERT},
    {"Delete", VK_DELETE}, {"Del", VK_DELETE},
    {"Multiply", VK_MULTIPLY}, {"Add", VK_ADD}, {"Subtract", VK_SUBTRACT}, {"Decimal", VK_DECIMAL}, {"Divide", VK_DIVIDE},
    {"ScrollLock", VK_SCROLL}, {"Semicolon", VK_OEM_1}, {"Plus", VK_OEM_PLUS}, {"Comma", VK_OEM_COMMA}, {"Minus", VK_OEM_MINUS},
    {"Period", VK_OEM_PERIOD}, {"Slash", VK_OEM_2}, {"Backquote", VK_OEM_3}, {"LeftBracket", VK_OEM_4}, {"Backslash", VK_OEM_5},
    {"RightBracket", VK_OEM_6}, {"Quote", VK_OEM_7}, {"MiddleMouse", VK_MBUTTON}, {"XButton1", VK_XBUTTON1}, {"XButton2", VK_XBUTTON2},
    {"Mouse4", VK_XBUTTON1}, {"Mouse5", VK_XBUTTON2},        // other names of the same two; KeyName gives the first one
    {"LeftMouse", VK_LBUTTON}, {"RightMouse", VK_RBUTTON}, {"Shift", VK_SHIFT}, {"Ctrl", VK_CONTROL}, {"Control", VK_CONTROL},
    {"Alt", VK_MENU}, {"LeftShift", VK_LSHIFT}, {"RightShift", VK_RSHIFT}, {"LeftCtrl", VK_LCONTROL}, {"RightCtrl", VK_RCONTROL}, {"LeftAlt", VK_LMENU},
    {"RightAlt", VK_RMENU}, {"NumLock", VK_NUMLOCK}, {"Apps", VK_APPS}, {"Oem102", VK_OEM_102}, {"Convert", VK_CONVERT}, {"NonConvert", VK_NONCONVERT}};
}  // namespace

int KeyFromName(const char* name) {
    int flags = 0;
    for (bool more = true; more;) {
        more = false;
        while (*name == ' ') ++name;
        for (const Named& m : {Named{"Ctrl", kCtrl}, Named{"Control", kCtrl}, Named{"Shift", kShift}, Named{"Alt", kAlt}}) {
            const std::size_t n = std::strlen(m.name);
            const char* p = name + n;
            if (_strnicmp(name, m.name, n) != 0) continue;
            while (*p == ' ') ++p;
            if (*p != '+') continue;
            flags |= m.key;
            name = p + 1;
            more = true;
            break;
        }
    }
    const std::size_t n = std::strlen(name);
    if (n == 1 && ((*name >= '0' && *name <= '9') || (*name >= 'A' && *name <= 'Z'))) return flags | *name;
    if (n == 1 && *name >= 'a' && *name <= 'z') return flags | (*name - 32);
    if ((*name == 'F' || *name == 'f') && n >= 2 && n <= 3 && std::strspn(name + 1, "0123456789") == n - 1) {
        const int f = std::atoi(name + 1);
        return f >= 1 && f <= 24 ? flags | (VK_F1 + f - 1) : 0;
    }
    if (_strnicmp(name, "NumPad", 6) == 0 && n == 7 && name[6] >= '0' && name[6] <= '9') return flags | (VK_NUMPAD0 + name[6] - '0');
    for (const Named& k : kKeys) if (!_stricmp(name, k.name)) return flags | k.key;
    if (n >= 3 && n <= 4 && name[0] == '0' && (name[1] | 32) == 'x' && std::strspn(name + 2, "0123456789abcdefABCDEF") == n - 2) {     // any other key, by its number
        const int k = static_cast<int>(std::strtol(name + 2, nullptr, 16));
        return k > 0 && k < 0xFF ? flags | k : 0;
    }
    return 0;
}

void KeyName(int key, char* to, int size) {
    char plain[24] = "";
    const int k = key & 0xFF;
    if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) std::snprintf(plain, sizeof plain, "%c", k);
    else if (k >= VK_F1 && k <= VK_F24) std::snprintf(plain, sizeof plain, "F%d", k - VK_F1 + 1);
    else if (k >= VK_NUMPAD0 && k <= VK_NUMPAD9) std::snprintf(plain, sizeof plain, "NumPad%d", k - VK_NUMPAD0);
    else for (const Named& n : kKeys) if (n.key == k) { std::snprintf(plain, sizeof plain, "%s", n.name); break; }
    if (!plain[0] && k > 0 && k < 0xFF) std::snprintf(plain, sizeof plain, "0x%02X", static_cast<unsigned>(k));
    if (!plain[0]) std::snprintf(to, static_cast<std::size_t>(size), "none");
    else std::snprintf(to, static_cast<std::size_t>(size), "%s%s%s%s", key & kCtrl ? "Ctrl+" : "", key & kShift ? "Shift+" : "", key & kAlt ? "Alt+" : "", plain);
}

// ---------- the block that the DLLs share ----------
// The block is larger than this version needs, so that a later version of the base finds zeros behind the fields known here.
constexpr std::size_t kSharedSize = 64 * 1024;
static_assert(sizeof(Shared) <= kSharedSize);

Shared* SharedBlock() {
    static std::atomic<Shared*> block{nullptr};
    static SRWLOCK lock = SRWLOCK_INIT;
    if (Shared* s = block.load(std::memory_order_acquire)) return s;
    AcquireSRWLockExclusive(&lock);
    Shared* result = block.load(std::memory_order_relaxed);
    if (!result) {
        char name[96];
        std::snprintf(name, sizeof name, "Local\\LoneWolfYamamoto.MHW.Shared.%lu", GetCurrentProcessId());
        // the handle and the view stay open on purpose
        static volatile LONG64* place = nullptr;
        if (!place)
            if (HANDLE section = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, name)) {
                place = static_cast<volatile LONG64*>(MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 4096));
                if (!place) CloseHandle(section);
            }
        if (place) {
            result = reinterpret_cast<Shared*>(InterlockedCompareExchange64(place, 0, 0));
            if (!result) {
                Shared* mine = static_cast<Shared*>(VirtualAlloc(nullptr, kSharedSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
                if (mine) {
                    mine->magic = kSharedMagic;
                    mine->protocol = kProtocol;
                    const LONG64 other = InterlockedCompareExchange64(place, reinterpret_cast<LONG64>(mine), 0);
                    result = other ? reinterpret_cast<Shared*>(other) : mine;
                    if (other) VirtualFree(mine, 0, MEM_RELEASE);
                }
            }
            if (result && result->magic != kSharedMagic) result = nullptr;
        }
        block.store(result, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&lock);
    return result;
}

const SharedMod* OwnRecord() { return &gRecord; }
int OwnIndex() { return gIndex; }

static const SharedMod* NativeMod(const char* name) {     // the one that works, or null
    const Shared* s = SharedBlock();
    const std::uint32_t n = s ? s->modCount.load(std::memory_order_acquire) : 0;
    for (std::uint32_t i = 0; i < n && i < 128; ++i) {
        const SharedMod* m = s->mods[i].load(std::memory_order_acquire);
        if (m && !_stricmp(m->name, name) && m->state.load(std::memory_order_relaxed) <= Working) return m;
    }
    return nullptr;
}

bool ModSwitchedOn(const char* name) {
    const SharedMod* m = NativeMod(name);
    if (!m) return ModActive(name);
    if (m->protocol != kProtocol || m->settingSize != sizeof(Setting)) return true;       // its table cannot be read from here
    for (std::uint32_t i = 0; i < m->settingCount; ++i)
        if (const Setting& s = m->settings[i]; s.kind == Kind::Bool && !std::strcmp(s.key, "Enabled")) return s.On();
    return true;
}

bool ModActive(const char* name) {
    if (NativeMod(name)) return true;
    const int n = gAskedCount.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) if (!_stricmp(gAsked[i].name, name)) return gAsked[i].spl.load(std::memory_order_relaxed);
    const bool spl = SplHas(name);          // the first time here, later by the worker
    if (n < kMaxAsked) {
        std::snprintf(gAsked[n].name, sizeof gAsked[n].name, "%s", name);
        gAsked[n].spl.store(spl, std::memory_order_relaxed);
        gAskedCount.store(n + 1, std::memory_order_release);
    }
    return spl;
}

void Offer(const char* name, void* thing) {
    Shared* s = SharedBlock();
    if (!s) return;
    bool done = false;
    AcquireSRWLockExclusive(&s->lock);
    for (SharedOffer& o : s->offers) {
        const char* n = o.name.load(std::memory_order_relaxed);
        if (n && std::strcmp(n, name) != 0) continue;
        o.thing.store(thing, std::memory_order_release);
        o.name.store(name, std::memory_order_release);
        done = true;
        break;
    }
    ReleaseSRWLockExclusive(&s->lock);
    if (!done) Log("no room to offer %s to the other mods", name);
}

void* Find(const char* name) {
    Shared* s = SharedBlock();
    if (!s) return nullptr;
    for (SharedOffer& o : s->offers) {
        const char* n = o.name.load(std::memory_order_acquire);
        if (!n) return nullptr;
        if (!std::strcmp(n, name)) return o.thing.load(std::memory_order_acquire);
    }
    return nullptr;
}

void Notice(const char* en, const char* ja, float seconds) {
    Shared* s = SharedBlock();
    if (!s) return;
    // The texts are read before the lock is taken: a crash in here can be caught (SetOverlay), and then the lock would stay taken for good.
    SharedNotice n{0, seconds, {}, {}};
    const auto copy = [](auto& to, const char* from) {
        const std::size_t length = CutLength(from, std::strlen(from), sizeof to - 1);
        std::memcpy(to, from, length);
        to[length] = 0;
    };
    copy(n.en, en ? en : "");
    copy(n.ja, ja && *ja ? ja : n.en);
    AcquireSRWLockExclusive(&s->lock);
    n.number = s->noticeCount + 1;
    s->notices[n.number % 16] = n;
    s->noticeCount = n.number;
    ReleaseSRWLockExclusive(&s->lock);
}

bool MenuIsOpen() {
    const Shared* s = SharedBlock();
    return s && s->menuOpen.load(std::memory_order_relaxed) != 0;
}
bool MenuTakesKey() {
    const Shared* s = SharedBlock();
    return s && s->takesKey.load(std::memory_order_relaxed) != 0;
}

// ---------- the language of the menu ----------
void IniValue(const wchar_t* file, const wchar_t* key, char (&to)[64]) {
    wchar_t wide[64];
    GetPrivateProfileStringW(L"Menu", key, L"", wide, 64, file);
    int n = 0;
    for (; wide[n] && wide[n] != L';' && wide[n] != L'#'; ++n) to[n] = wide[n] < 0x7F ? static_cast<char>(wide[n]) : '?';
    while (n > 0 && Blank(to[n - 1])) --n;
    to[n] = 0;
}

bool ReadLanguage(const wchar_t* file) {
    char name[64] = "";
    if (file[0]) IniValue(file, L"Language", name);
    return !_stricmp(name, "ja") || (!_stricmp(name, "auto") && PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_JAPANESE);
}

void TellLanguage(bool japanese) {
    if (Shared* s = SharedBlock()) s->language.store(japanese ? 2 : 1, std::memory_order_relaxed);
}

// The DLL that runs the menu is only chosen some frames after the start. Whoever asks before that reads the file for all.
bool MenuJapanese() {
    if (const Shared* s = SharedBlock())
        if (const std::uint32_t known = s->language.load(std::memory_order_relaxed)) return known == 2;
    static wchar_t file[MAX_PATH];
    static int own = -1;                 // game thread; only used without a block
    if (own < 0) {
        wchar_t folder[MAX_PATH];
        if (FolderOf(gModule, folder)) Join(file, folder, "LoneWolfMenu", ".ini");
        own = ReadLanguage(file);
        TellLanguage(own);
    }
    return own;
}

void Log(const char* format, ...) {
    va_list args;
    va_start(args, format);
    WriteLine(format, args);
    va_end(args);
}

void Detail(const char* format, ...) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    va_list args;
    va_start(args, format);
    WriteLine(format, args);
    va_end(args);
}

double Seconds() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart - gStart.QuadPart) / static_cast<double>(gFrequency.QuadPart);
}

}  // namespace lwy

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    using namespace lwy;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(module);
    QueryPerformanceFrequency(&gFrequency);
    QueryPerformanceCounter(&gStart);
    gModule = module;
    gExe = reinterpret_cast<std::uint64_t>(GetModuleHandleW(nullptr));
    Read(gExe + kMainPtr, gMainAtLoad);
    Read(gExe + kUnitPtr, gUnitAtLoad);
    HMODULE pinned;             // the game keeps calling into this DLL, so it must never be unloaded
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&gTable), &pinned);
    if (HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr)) CloseHandle(thread);
    return TRUE;
}
