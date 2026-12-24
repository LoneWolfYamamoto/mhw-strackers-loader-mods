// meals.h - the meals of one save slot: what was eaten by hand, what was put together in the menu, and which one is ticked. One file per save
// slot (AutoMeal_meals_slot1.json ...) next to the DLL, in the same form as the file of the SharpPluginLoader version.
//
// A file that cannot be read, or that was written by another version, is never written again; the meals of that slot then last only until the game
// is closed.
#pragma once
#include "canteen.h"

namespace {

using Key = Text<64>;                    // "eaten:5", "own:3", "set:12", "myset:0"; empty = none
inline bool Starts(const Key& key, const char* with) { return !std::strncmp(key.s, with, std::strlen(with)); }
inline bool IsEaten(const Key& id) { return Starts(id, "eaten:"); }
inline bool IsOwn(const Key& id) { return Starts(id, "own:"); }

struct SavedMeal {
    Key id;
    Name name;
    bool keep = false;                   // an eaten meal that is not dropped when newer ones come in
    Foods foods;
    i32 dish = -1;                       // the line of the canteen's menu it was ordered from, -1 = unknown
    bool hasResult = false, hasEaten = false;
    Meal result;                         // only of meals that were eaten
    Text<32> eaten;                      // when it was last eaten by hand
};

constexpr int kPassing = 10, kMostMeals = 60;            // so many eaten meals that are not kept, and so many in all, stay in the list
struct MealList {
    static constexpr int kRoom = 128;    // more than kMostMeals only when nothing can be dropped
    Key ticked, lastEaten;
    i32 nextNumber = 1;
    SavedMeal of[kRoom];
    int n = 0;

    SavedMeal* Find(const Key& id) {
        for (int i = 0; id.n && i < n; ++i) if (of[i].id.Is(id.s)) return &of[i];
        return nullptr;
    }
    void Remove(int i) {
        std::move(of + i + 1, of + n, of + i);
        --n;
    }
    // the places in "of", the latest eaten one first; meals that were eaten in the same minute come in the order of the list, the last one first
    int NewestFirst(int (&to)[kRoom]) const {
        int count = 0;
        for (int i = n - 1; i >= 0; --i) {
            int at = count++;
            for (; at > 0 && std::strcmp(of[to[at - 1]].eaten.s, of[i].eaten.s) < 0; --at) to[at] = to[at - 1];
            to[at] = i;
        }
        return count;
    }
};

// ---------- reading a file ----------
// A small reader for this one kind of file. Strict: what is not JSON, or has a value of another kind than expected, makes the whole file unusable,
// so that nothing in it gets lost. Unknown names are passed over.
class MealReader {
public:
    MealReader(const char* text, std::size_t bytes) : p_(text), end_(text + bytes) {}
    // null = read, else why the file cannot be used
    const char* Read(MealList& to) {
        i32 version = 1;
        Blank();
        if (Word("null")) return AtEnd() ? "the file is empty" : "it is not a list of meals";
        const bool read = Object([&](const Key& name) {
            if (name.Is("Version")) return Number(version);
            if (name.Is("Checked")) return StringOrNull(to.ticked);
            if (name.Is("LastEaten")) return StringOrNull(to.lastEaten);
            if (name.Is("NextNumber")) return Number(to.nextNumber);
            if (name.Is("Meals")) {
                to.n = 0;
                highest_ = 0;
                return Word("null") || Array([&] { return ReadMeal(to); });
            }
            return Skip();
        });
        if (!read || !AtEnd()) return "it is not a list of meals";
        if (version != 1) return "it is of another version";
        // only complete entries with ids of their own stay
        to.nextNumber = std::max({1, to.nextNumber, highest_ + 1});
        if (!IsEaten(to.lastEaten) || !to.Find(to.lastEaten)) to.lastEaten.Clear();
        if ((IsEaten(to.ticked) || IsOwn(to.ticked)) && !to.Find(to.ticked)) to.ticked.Clear();
        return nullptr;
    }

private:
    const char *p_, *end_;
    int depth_ = 0;
    i32 highest_ = 0;                    // number of a meal

    void Blank() { while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\r' || *p_ == '\n')) ++p_; }
    bool AtEnd() {
        Blank();
        return p_ == end_;
    }
    bool Is(char c) {                    // this sign, and the blanks behind it
        if (p_ == end_ || *p_ != c) return false;
        ++p_;
        Blank();
        return true;
    }
    bool Word(const char* word) {
        const std::size_t n = std::strlen(word);
        if (static_cast<std::size_t>(end_ - p_) < n || std::memcmp(p_, word, n) != 0) return false;
        p_ += n;
        Blank();
        return true;
    }

    // calls member(name) at the value of every member
    template <class F> bool Object(F member) {
        if (!Is('{') || ++depth_ > 64) return false;
        if (!Is('}')) {
            do {
                Key name;
                if (!String(name) || !Is(':') || !member(name)) return false;
            } while (Is(','));
            if (!Is('}')) return false;
        }
        --depth_;
        return true;
    }
    template <class F> bool Array(F element) {
        if (!Is('[') || ++depth_ > 64) return false;
        if (!Is(']')) {
            do if (!element()) return false;
            while (Is(','));
            if (!Is(']')) return false;
        }
        --depth_;
        return true;
    }

    bool Hex(u32& v) {                   // the four digits of \u1234
        if (end_ - p_ < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p_++;
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) return false;
            v = v << 4 | static_cast<u32>(digit);
        }
        return true;
    }
    template <int N> bool String(Text<N>& to) {          // what does not fit is left out
        to.Clear();
        if (p_ == end_ || *p_ != '"') return false;
        ++p_;
        for (bool full = false;;) {
            if (p_ == end_ || static_cast<u8>(*p_) < 0x20) return false;
            u32 c = NextLetter(p_, end_);
            if (c == '"') break;
            if (c == '\\') {
                if (p_ == end_) return false;
                const char kind = *p_++;
                static constexpr char kNames[] = "\"\\/bfnrt", kMeans[] = "\"\\/\b\f\n\r\t";
                const char* const at = kind ? std::strchr(kNames, kind) : nullptr;
                u32 low;
                if (at) c = static_cast<u8>(kMeans[at - kNames]);
                else if (kind != 'u' || !Hex(c) || (c >= 0xDC00 && c <= 0xDFFF)) return false;
                else if (c >= 0xD800 && c <= 0xDBFF) {
                    if (end_ - p_ < 2 || *p_++ != '\\' || *p_++ != 'u' || !Hex(low) || low < 0xDC00 || low > 0xDFFF) return false;
                    c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                }
            }
            char bytes[4];
            full |= to.n + Encode(c, bytes) >= N;
            if (c && !full) to.Letter(c);
        }
        Blank();
        return true;
    }
    template <int N> bool StringOrNull(Text<N>& to) {
        to.Clear();
        return Word("null") || String(to);
    }

    bool Digits() {
        const char* const from = p_;
        while (p_ < end_ && *p_ >= '0' && *p_ <= '9') ++p_;
        return p_ > from;
    }
    // any number; "whole" is set only for a whole one without dot and exponent that fits into an int
    bool AnyNumber(i32& value, bool& whole) {
        const char* const from = p_;
        if (p_ < end_ && *p_ == '-') ++p_;
        const char* const first = p_;
        if (!Digits() || (*first == '0' && p_ > first + 1)) return false;
        i64 v = 0;
        for (const char* q = first; q < p_; ++q) v = std::min<i64>(v * 10 + (*q - '0'), 1ll << 40);
        if (*from == '-') v = -v;
        value = static_cast<i32>(v);
        whole = value == v;
        if (p_ < end_ && *p_ == '.') {
            ++p_;
            whole = false;
            if (!Digits()) return false;
        }
        if (p_ < end_ && (*p_ == 'e' || *p_ == 'E')) {
            ++p_;
            whole = false;
            if (p_ < end_ && (*p_ == '+' || *p_ == '-')) ++p_;
            if (!Digits()) return false;
        }
        Blank();
        return true;
    }
    bool Number(i32& value) {
        bool whole = false;
        return AnyNumber(value, whole) && whole;
    }

    bool Skip() {
        if (p_ == end_) return false;
        Text<8> text;
        i32 number;
        bool whole;
        switch (*p_) {
        case '{': return Object([this](const Key&) { return Skip(); });
        case '[': return Array([this] { return Skip(); });
        case '"': return String(text);
        case 't': return Word("true");
        case 'f': return Word("false");
        case 'n': return Word("null");
        default: return AnyNumber(number, whole);
        }
    }

    // up to N numbers go to "to"; n = how many there are, -1 = null
    template <int N> bool Numbers(i32 (&to)[N], int& n) {
        n = -1;
        if (Word("null")) return true;
        n = 0;
        return Array([&] {
            i32 v;
            if (!Number(v)) return false;
            if (n < N) to[n] = v;
            ++n;
            return true;
        });
    }
    bool ReadMeal(MealList& list) {
        SavedMeal m;
        Text<1024> name;
        i32 foods[6], result[8];
        int foodCount = 0, resultCount = -1;
        if (Word("null")) return true;
        const bool read = Object([&](const Key& member) {
            if (member.Is("Id")) return StringOrNull(m.id);
            if (member.Is("Name")) return StringOrNull(name);
            if (member.Is("Keep")) return (m.keep = Word("true")) || Word("false");
            if (member.Is("Ingredients")) return Numbers(foods, foodCount);
            if (member.Is("Dish")) return Number(m.dish);
            if (member.Is("Result")) return Numbers(result, resultCount);
            if (member.Is("Eaten")) {
                m.hasEaten = false;
                return Word("null") || (m.hasEaten = String(m.eaten));
            }
            return Skip();
        });
        if (!read) return false;
        const bool eaten = IsEaten(m.id);
        i32 number;
        if ((!eaten && !IsOwn(m.id)) || foodCount < 1 || foodCount > 6 || list.n >= kMostMeals) return true;
        if (!ReadNumber(std::strchr(m.id.s, ':') + 1, number) || number < 1 || number > 1000000000) return true;
        if ((eaten && resultCount != 8) || list.Find(m.id)) return true;
        m.name = CleanName(name.s);
        m.foods.n = foodCount;
        std::copy(foods, foods + foodCount, m.foods.of);
        m.hasResult = eaten;
        if (eaten) std::memcpy(&m.result, result, sizeof m.result);
        highest_ = std::max(highest_, number);
        list.of[list.n++] = m;
        return true;
    }
};

// ---------- writing a file ----------
// The same letters are written as numbers as in the C# version: what is no sign of its own, and what lies above 0xFFFF.
inline bool Plain(u32 c) {
    return !IsControl(c) && c != '"' && c != '\\' && (c == ' ' || !IsBlank(c)) && (c < 0xE000 || c > 0xF8FF) && c <= 0xFFFF && c != 0xFEFF;
}
template <int N> void PutString(Text<N>& to, const char* text) {
    to.Put("\"");
    for (const char *p = text, *end = text + std::strlen(text); p < end;) {
        const u32 c = NextLetter(p, end);
        if (c == '"' || c == '\\') to.Add("\\%c", static_cast<char>(c));
        else if (c >= '\b' && c <= '\r' && c != '\v') to.Add("\\%c", "btn?fr"[c - '\b']);
        else if (Plain(c)) to.Letter(c);
        else if (c <= 0xFFFF) to.Add("\\u%04X", c);
        else to.Add("\\u%04X\\u%04X", 0xD800 + ((c - 0x10000) >> 10), 0xDC00 + ((c - 0x10000) & 0x3FF));
    }
    to.Put("\"");
}
template <int N> void PutNumbers(Text<N>& to, const i32* of, int n) {
    if (!n) return to.Put("[]");
    for (int i = 0; i < n; ++i) to.Add("%s\r\n        %d", i ? "," : "[", of[i]);
    to.Put("\r\n      ]");
}
template <int N> void PutFile(Text<N>& to, const MealList& list) {
    to.Clear();
    to.Put("{\r\n  \"Version\": 1,\r\n  \"Checked\": ");
    PutString(to, list.ticked.s);
    to.Put(",\r\n  \"LastEaten\": ");
    PutString(to, list.lastEaten.s);
    to.Add(",\r\n  \"NextNumber\": %d,\r\n  \"Meals\": [", list.nextNumber);
    for (int i = 0; i < list.n; ++i) {
        const SavedMeal& m = list.of[i];
        to.Put(i ? ",\r\n    {\r\n      \"Id\": " : "\r\n    {\r\n      \"Id\": ");
        PutString(to, m.id.s);
        to.Put(",\r\n      \"Name\": ");
        PutString(to, m.name.s);
        to.Add(",\r\n      \"Keep\": %s,\r\n      \"Ingredients\": ", m.keep ? "true" : "false");
        PutNumbers(to, m.foods.of, m.foods.n);
        to.Add(",\r\n      \"Dish\": %d,\r\n      \"Result\": ", m.dish);
        i32 result[8];
        std::memcpy(result, &m.result, sizeof result);
        if (m.hasResult) PutNumbers(to, result, 8);
        else to.Put("null");
        to.Put(",\r\n      \"Eaten\": ");
        if (m.hasEaten) PutString(to, m.eaten.s);
        else to.Put("null");
        to.Put("\r\n    }");
    }
    to.Put(list.n ? "\r\n  ]\r\n}" : "]\r\n}");
}

// ---------- the book of one save slot ----------
constexpr int kPath = MAX_PATH + 40;
inline void NextToDll(const wchar_t* file, wchar_t (&path)[kPath]) {     // the path of a file in the folder of the DLL, empty = not known
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(&gGame), &self);
    DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (n >= MAX_PATH) n = 0;
    while (n > 0 && path[n - 1] != L'\\') --n;
    path[n] = 0;
    if (n) lstrcatW(path, file);
}

struct MealBook {
    bool open = false, dirty = false;
    int slot = -1;                       // 0-2
    wchar_t path[kPath] = {};
    Text<128> broken;                    // why the file is not written, empty = it is
    MealList list;

    void Load(int which) {               // open = true; what cannot be read leaves the list empty and "broken" says why
        open = true;
        dirty = false;
        slot = which;
        broken.Clear();
        list = MealList{};
        NextToDll(slot == 0 ? L"AutoMeal_meals_slot1.json" : slot == 1 ? L"AutoMeal_meals_slot2.json" : L"AutoMeal_meals_slot3.json", path);
        if (!path[0]) return broken.Set("the folder of the mod is not known");
        const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) broken.Add("Windows error %lu", error);
            return;
        }
        LARGE_INTEGER large;
        DWORD size = 0, got = 0;
        if (GetFileSizeEx(file, &large) && large.QuadPart <= 16 << 20) size = static_cast<DWORD>(large.QuadPart);
        else broken.Set("it is too large");
        char* const text = broken.n ? nullptr : static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, size + 1));
        if (!text) broken.Set("it is too large");
        else if (!ReadFile(file, text, size, &got, nullptr) || got != size) broken.Add("Windows error %lu", GetLastError());
        else {
            const DWORD mark = got >= 3 && !std::memcmp(text, "\xEF\xBB\xBF", 3) ? 3 : 0;
            if (const char* wrong = MealReader(text + mark, got - mark).Read(list)) broken.Set(wrong);
            if (broken.n) list = MealList{};
        }
        if (text) HeapFree(GetProcessHeap(), 0, text);
        CloseHandle(file);
    }

    // Writes the file when something changed: a new one next to it, which then takes its place, so a crash in between leaves the old one.
    // Empty = written (or not to be written, see "broken"), else why not. A write that fails is tried again at the next change.
    Text<64> Save() {
        static Text<160 << 10> text;
        Text<64> wrong;
        if (!dirty) return wrong;
        dirty = false;
        if (broken.n) return wrong;
        PutFile(text, list);
        if (text.n > static_cast<int>(sizeof text.s) - 8) {
            wrong.Set("the list is too long");
            return wrong;
        }
        wchar_t part[kPath + 4];
        lstrcpyW(part, path);
        lstrcatW(part, L".tmp");
        const HANDLE file = CreateFileW(part, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        const DWORD size = static_cast<DWORD>(text.n);
        DWORD done = 0;
        const bool written = file != INVALID_HANDLE_VALUE && WriteFile(file, text.s, size, &done, nullptr) && done == size;
        if (!written) wrong.Add("Windows error %lu", GetLastError());
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        if (written && !MoveFileExW(part, path, MOVEFILE_REPLACE_EXISTING)) wrong.Add("Windows error %lu", GetLastError());
        return wrong;
    }

    // One meal at a time: ticking one takes the tick from the others; empty = none.
    void Tick(const Key& key) {
        if (list.ticked.Is(key.s) || ((IsEaten(key) || IsOwn(key)) && !list.Find(key))) return;
        list.ticked = key;
        Trim();
        dirty = true;
    }

    // Remembers a meal that was eaten by hand. The same ingredients with the same result are one entry. null = there is no room at all.
    SavedMeal* Learn(const char* name, int dish, const Foods& foods, const Meal& result, const char* when) {
        SavedMeal* m = nullptr;
        for (int i = 0; i < list.n && !m; ++i) {
            SavedMeal& x = list.of[i];
            if (IsEaten(x.id) && x.dish == dish && x.hasResult && x.result == result && SameFoods(x.foods, foods)) m = &x;
        }
        if (!m) {
            MakeRoom();
            if (list.n >= MealList::kRoom) return nullptr;
            m = &NewMeal("eaten:", name, foods);
            m->dish = dish;
            m->result = result;
            m->hasResult = true;
        }
        m->eaten.Set(when);
        m->hasEaten = true;
        const Key id = list.lastEaten = m->id;
        Trim();
        dirty = true;
        return list.Find(id);
    }

    const SavedMeal* AddOwn(const char* name, const Foods& foods) {          // null when the list is full
        MakeRoom();
        if (list.n >= kMostMeals) return nullptr;
        dirty = true;
        return &NewMeal("own:", name, foods);
    }

    void Rename(const Key& id, const char* text) {
        SavedMeal* const m = list.Find(id);
        const Name name = CleanName(text);
        if (!m || m->name.Is(name.s)) return;
        m->name = name;
        dirty = true;
    }

    void Keep(const Key& id, bool keep) {
        SavedMeal* const m = list.Find(id);
        if (!m || m->keep == keep) return;
        m->keep = keep;
        Trim();
        dirty = true;
    }

    void Remove(const Key& id) {
        const SavedMeal* const m = list.Find(id);
        if (!m) return;
        const Key gone = id;             // "id" may be a part of the list
        list.Remove(static_cast<int>(m - list.of));
        if (list.ticked.Is(gone.s)) list.ticked.Clear();
        if (list.lastEaten.Is(gone.s)) list.lastEaten.Clear();
        dirty = true;
    }

private:
    SavedMeal& NewMeal(const char* kind, const char* name, const Foods& foods) {
        SavedMeal& m = list.of[list.n++];
        m = SavedMeal{};
        m.id.Add("%s%d", kind, list.nextNumber);
        list.nextNumber = static_cast<i32>(static_cast<u32>(list.nextNumber) + 1);
        m.name = CleanName(name);
        m.foods = foods;
        return m;
    }

    static bool SameFoods(const Foods& a, const Foods& b) {      // in any order
        return a.n == b.n && std::all_of(a.of, a.of + a.n, [&](i32 v) { return std::count(a.of, a.of + a.n, v) == std::count(b.of, b.of + b.n, v); });
    }

    bool Passes(const SavedMeal& m) const { return IsEaten(m.id) && !m.keep && !m.id.Is(list.lastEaten.s) && !m.id.Is(list.ticked.s); }
    int Oldest(int& passing) const {     // the oldest eaten meal that is not kept, ticked or the last one, -1 = there is none
        int oldest = -1;
        passing = 0;
        for (int i = 0; i < list.n; ++i) {
            if (!Passes(list.of[i])) continue;
            ++passing;
            if (oldest < 0 || std::strcmp(list.of[i].eaten.s, list.of[oldest].eaten.s) < 0) oldest = i;
        }
        return oldest;
    }
    void Trim() {                        // the oldest ones make room for newer ones
        int passing;
        for (int i = Oldest(passing); passing > kPassing; i = Oldest(passing)) list.Remove(i);
    }
    void MakeRoom() {
        int passing;
        for (int i; list.n >= kMostMeals && (i = Oldest(passing)) >= 0;) list.Remove(i);
    }
};

}  // namespace
