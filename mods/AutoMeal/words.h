// words.h - texts of a fixed size, and the clean-up of names. Everything is UTF-8.
#pragma once
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

// ---------- letters ----------
constexpr u32 kBroken = 0xFFFD;          // stands for bytes that are no UTF-8

// The letter at p, and p moves behind it. A broken sequence gives one kBroken and ends where it stops to make sense.
inline u32 NextLetter(const char*& p, const char* end) {
    const u8 first = static_cast<u8>(*p++);
    if (first < 0x80) return first;
    const int more = first >= 0xC2 && first <= 0xDF ? 1 : (first & 0xF0) == 0xE0 ? 2 : first >= 0xF0 && first <= 0xF4 ? 3 : 0;
    if (!more) return kBroken;
    u8 low = first == 0xE0 ? 0xA0 : first == 0xF0 ? 0x90 : 0x80, high = first == 0xED ? 0x9F : first == 0xF4 ? 0x8F : 0xBF;
    u32 letter = first & (0x3Fu >> more);
    for (int i = 0; i < more; ++i, low = 0x80, high = 0xBF) {
        if (p == end || static_cast<u8>(*p) < low || static_cast<u8>(*p) > high) return kBroken;
        letter = letter << 6 | (static_cast<u8>(*p++) & 0x3F);
    }
    return letter;
}

inline int Encode(u32 letter, char (&to)[4]) {
    if (letter < 0x80) { to[0] = static_cast<char>(letter); return 1; }
    const int more = letter < 0x800 ? 1 : letter < 0x10000 ? 2 : 3;
    for (int i = more; i > 0; --i, letter >>= 6) to[i] = static_cast<char>(0x80 | (letter & 0x3F));
    to[0] = static_cast<char>((0xFF00 >> (more + 1) & 0xFF) | letter);
    return more + 1;
}

inline bool IsControl(u32 c) { return c < 0x20 || (c >= 0x7F && c <= 0x9F); }
inline bool IsBlank(u32 c) {
    return (c >= 9 && c <= 13) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 ||
           c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// how many of the first "most" bytes can be kept without cutting a letter in two
inline int WholeLetters(const char* text, int most) {
    while (most > 0 && (static_cast<u8>(text[most]) & 0xC0) == 0x80) --most;
    return most;
}
// the same for a text that was cut after these bytes already
inline int Complete(const char* text, int bytes) {
    int at = bytes;
    while (at > 0 && bytes - at < 3 && (static_cast<u8>(text[at - 1]) & 0xC0) == 0x80) --at;
    if (at == 0) return bytes;
    const u8 first = static_cast<u8>(text[at - 1]);
    const int whole = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 1;
    return bytes - (at - 1) < whole ? at - 1 : bytes;
}

// ---------- a text that grows and stops when it is full ----------
template <int N> struct Text {
    char s[N] = {};
    int n = 0;

    void Clear() { s[n = 0] = 0; }
    void Put(const char* text, int bytes) {
        if (bytes > N - 1 - n) bytes = WholeLetters(text, N - 1 - n);
        std::memcpy(s + n, text, static_cast<std::size_t>(bytes));
        s[n += bytes] = 0;
    }
    void Put(const char* text) { Put(text, static_cast<int>(std::strlen(text))); }
    void Letter(u32 c) {
        char b[4];
        const int bytes = Encode(c, b);
        if (n + bytes < N) Put(b, bytes);
    }
    void Set(const char* text) { Clear(); Put(text); }
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        const int m = std::vsnprintf(s + n, static_cast<std::size_t>(N - n), format, args);
        va_end(args);
        if (m > 0) n = m < N - n ? n + m : Complete(s, N - 1);
        s[n] = 0;
    }
    bool Is(const char* text) const { return !std::strcmp(s, text); }
};

// A short text that stays good for the next 31 calls.
__attribute__((format(printf, 1, 2))) inline const char* Say(const char* format, ...) {
    static Text<1024> text[32];
    static unsigned next;
    Text<1024>& to = text[next++ % 32];
    va_list args;
    va_start(args, format);
    const int m = std::vsnprintf(to.s, sizeof to.s, format, args);
    va_end(args);
    if (m >= static_cast<int>(sizeof to.s)) to.s[Complete(to.s, sizeof to.s - 1)] = 0;
    return to.s;
}

// ---------- names ----------
constexpr int kMostNameLetters = 40, kNameBytes = kMostNameLetters * 3 + 1;     // counted as the C# version does: a letter above 0xFFFF is two
using Name = Text<200>;                  // also a name of the game, which may be longer

inline void Trim(const u32* letters, int& from, int& to) {
    while (from < to && IsBlank(letters[from])) ++from;
    while (to > from && IsBlank(letters[to - 1])) --to;
}

// A name for the lists and the chat: one line of at most 40 letters. The chat reads < and > as style tags.
inline Name CleanName(const char* text) {
    u32 letters[1024];
    int from = 0, to = 0;
    for (const char *p = text, *end = text + std::strlen(text); p < end && to < static_cast<int>(std::size(letters));) {
        const u32 c = NextLetter(p, end);
        if (!IsControl(c) && c != '<' && c != '>') letters[to++] = c;
    }
    Trim(letters, from, to);
    int units = 0;
    for (int i = from; i < to; ++i) {
        units += letters[i] > 0xFFFF ? 2 : 1;
        if (units > kMostNameLetters) to = i;
    }
    Trim(letters, from, to);
    Name name;
    for (int i = from; i < to; ++i) name.Letter(letters[i]);
    return name;
}

// A text of the game without its style tags and line breaks.
inline Name PlainText(const char* text, int bytes) {
    u32 letters[256];
    int from = 0, to = 0;
    bool tag = false;
    for (const char *p = text, *end = text + bytes; p < end && to < static_cast<int>(std::size(letters));) {
        const u32 c = NextLetter(p, end);
        if (c == '<') tag = true;
        else if (c == '>') tag = false;
        else if (!tag && c != kBroken) letters[to++] = IsControl(c) ? ' ' : c;
    }
    Trim(letters, from, to);
    Name name;
    for (int i = from; i < to; ++i) name.Letter(letters[i]);
    return name;
}

// ---------- numbers ----------
// A whole number with blanks around it, as in "set: 12 ".
inline bool ReadNumber(const char* p, i32& value) {
    const auto blank = [](char c) { return c == ' ' || (c >= 9 && c <= 13); };
    while (blank(*p)) ++p;
    const bool minus = *p == '-';
    if (*p == '-' || *p == '+') ++p;
    if (*p < '0' || *p > '9') return false;
    i64 v = 0;
    for (; *p >= '0' && *p <= '9'; ++p) v = std::min<i64>(v * 10 + (*p - '0'), 1ll << 40);
    while (blank(*p)) ++p;
    if (minus) v = -v;
    value = static_cast<i32>(v);
    return !*p && value == v;
}

}  // namespace
