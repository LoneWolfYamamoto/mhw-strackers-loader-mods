// lwy_menu_page.cpp - what the menu shows: the list of mods on the left, the page of one mod on the right, the notices, and what the mods
// themselves draw over the game (Canvas of lwy_base.h).
// The look and the words are those of the F5 menu of the SharpPluginLoader versions.
//
// Everything runs in the game's main thread, between two updates of the mods, so the settings can be read and written directly.
#include "lwy_menu_parts.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "imgui.h"
#include "imgui_internal.h"

ImGuiKey ImGui_ImplWin32_KeyEventToImGuiKey(WPARAM key, LPARAM about);      // imgui_impl_win32.cpp
int ImTextCharFromUtf8(unsigned* letter, const char* text, const char* end);                 // imgui.cpp: gives the number of bytes

namespace lwy::menu {
namespace {

constexpr ImVec4 kGrey(0.66f, 0.68f, 0.72f, 1), kOrange(1, 0.72f, 0.3f, 1), kRed(1, 0.45f, 0.45f, 1), kGreen(0.35f, 0.85f, 0.4f, 1);
constexpr int kTextRoom = 1024, kManyBoxes = 5;

bool gJapaneseFont, gFresh = true;               // gFresh: the menu was opened since the last frame
bool gPlace;                                     // the menu goes to the middle of the screen when it is shown next: the picture has a new size
float gUnit;                                     // 1.0 on a screen of 1080 lines
LONGLONG gLastTime;
SharedMod* gSelected;

bool Ja() { return gJapaneseFont && MenuOptions().ja; }
const char* T(const char* en, const char* ja) { return Ja() && ja && *ja ? ja : en ? en : ""; }

// ---------- values on their way to their mod ----------
// The mod is told at most five times a second while a slider moves, and once more when it rests.
SharedMod* gTouched;
double gTold;
void Tell() {
    if (!gTouched) return;
    gTouched->changed.fetch_add(1, std::memory_order_release);
    gTouched = nullptr;
    gTold = Seconds();
}
void Touch(SharedMod& m) {
    if (gTouched != &m) Tell();
    gTouched = &m;
}
void Set(SharedMod& m, Setting& s, double value) {
    if (s.value == value) return;
    s.value = value;
    Touch(m);
}

// the text field that has the cursor
SharedMod* gTextOf;
Setting* gText;
char gTyped[kTextRoom], gUntyped[kTextRoom];     // now, and before anything was typed
void FinishText() {
    if (!gText) return;
    // nothing typed, nothing written: the file or the mod itself may have changed the text meanwhile. A text that is only the beginning of the
    // one in the file is left alone, or the rest of that would be lost
    if (!gText->cut && std::strcmp(gTyped, gUntyped) != 0 && std::strcmp(gTyped, gText->text) != 0) {
        std::snprintf(gText->text, gText->textSize, "%s", gTyped);
        Touch(*gTextOf);
    }
    gText = nullptr;
}

// the key setting that waits for a key
bool gWaitingSeen;                               // the row that waits for text or a key was drawn in this frame
SharedMod* gKeyOf;
Setting* gKey;
int gModifier;
LPARAM gEaten;                                   // a key the input method took, by its place on the keyboard; -1 = none
int gTaken;                                      // the key that was chosen last, until it is let go: it must not do its work at once
double gTakenAt;
constexpr double kHeldAtMost = 2;                // seconds: not every key is reported as let go
void KeyWaits(bool now) {                        // for MenuTakesKey()
    static bool told;
    Shared* s = SharedBlock();
    if (now != told && s) s->takesKey.store(told = now, std::memory_order_relaxed);
}
void TakeKey(const Message& m) {
    int key = 0;
    const bool down = m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN;
    const LPARAM place = m.l >> 16 & 0x1FF;
    if (m.w == VK_PROCESSKEY && m.message != WM_MBUTTONDOWN && m.message != WM_XBUTTONDOWN) {       // which key it was is only said when it is let go
        if (down) gEaten = place;
        return;
    }
    if (down || m.message == WM_KEYUP || m.message == WM_SYSKEYUP) key = static_cast<int>(m.w);
    else if (m.message == WM_MBUTTONDOWN) key = VK_MBUTTON;
    else if (m.message == WM_XBUTTONDOWN) key = HIWORD(m.w) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
    if (key == VK_ESCAPE && down) { gKey = nullptr; return; }
    // The keys of the number block without NumLock come as Insert, End ...; the game calls them by their numbers all the same.
    if (((key >= VK_PRIOR && key <= VK_DELETE) || key == VK_CLEAR) && place >= 0x47 && place <= 0x53) {
        constexpr unsigned char numbers[] = {VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD9, 0, VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6, 0, VK_NUMPAD1, VK_NUMPAD2,
                                             VK_NUMPAD3, VK_NUMPAD0, VK_DECIMAL};
        if (numbers[place - 0x47]) key = numbers[place - 0x47];
    }
    const bool modifier = key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU;
    if (modifier && (gKey->flags & kOneKey)) return;
    if (modifier && down) { gModifier = key; return; }           // alone it counts when it is let go
    if (!key || (!down && !(modifier && gModifier == key) && gEaten != place && m.message != WM_MBUTTONDOWN && m.message != WM_XBUTTONDOWN)) return;
    char name[48];
    KeyName(key, name, sizeof name);
    // VK_DBE_...: Windows does not say of the keys of a Japanese keyboard for kana, half and full width when they are let go, so they cannot be used
    if (key >= 0xF0 && key <= 0xF6) return;
    if (!modifier && !(gKey->flags & kOneKey)) key |= (m.ctrl ? kCtrl : 0) | (m.shift ? kShift : 0) | (m.alt ? kAlt : 0);
    if (!std::strcmp(name, "none") || key == MenuOptions().key) return;      // a key without a name, or the one of this menu
    Set(*gKeyOf, *gKey, key);
    gTaken = key & 0xFF;
    gTakenAt = Seconds();
    gKey = nullptr;
}

// ---------- input ----------
void Feed(ImGuiIO& io, const Message& m) {
    if (gKey && m.message != WM_LBUTTONDOWN && m.message != WM_LBUTTONUP) return TakeKey(m);
    io.AddKeyEvent(ImGuiMod_Ctrl, m.ctrl);
    io.AddKeyEvent(ImGuiMod_Shift, m.shift);
    io.AddKeyEvent(ImGuiMod_Alt, m.alt);
    switch (m.message) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: {
        const ImGuiKey key = m.w == VK_PROCESSKEY ? ImGuiKey_None : ImGui_ImplWin32_KeyEventToImGuiKey(m.w, m.l);     // PROCESSKEY: the input method has it
        if (key != ImGuiKey_None) io.AddKeyEvent(key, m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN);
        break;
    }
    case WM_CHAR: if (m.w > 0 && m.w < 0x10000) io.AddInputCharacterUTF16(static_cast<ImWchar16>(m.w)); break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: io.AddMouseButtonEvent(0, true); break;
    case WM_LBUTTONUP: io.AddMouseButtonEvent(0, false); break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: io.AddMouseButtonEvent(1, true); break;
    case WM_RBUTTONUP: io.AddMouseButtonEvent(1, false); break;
    case WM_MOUSEWHEEL: io.AddMouseWheelEvent(0, static_cast<float>(GET_WHEEL_DELTA_WPARAM(m.w)) / WHEEL_DELTA); break;
    case WM_MOUSEHWHEEL: io.AddMouseWheelEvent(-static_cast<float>(GET_WHEEL_DELTA_WPARAM(m.w)) / WHEEL_DELTA, 0); break;
    default: break;
    }
}

void Input(ImGuiIO& io, float width, float height) {
    if (MessagesLost() || gFresh) {              // a key that was let go meanwhile would stay down
        if (gFresh) {                            // the field that had the cursor when the menu was closed: FinishText() has taken its text
            ImGui::ClearActiveID();
            ImGui::GetCurrentContext()->InputTextDeactivatedState.ID = 0;
        }
        gFresh = false;
        io.ClearEventsQueue();
        io.ClearInputKeys();
        io.ClearInputMouse();
    }
    static bool inFront = true;
    const bool front = WindowInFront();
    if (front != inFront) io.AddFocusEvent(inFront = front);
    const HWND window = Window();
    RECT r{};
    POINT p{};
    // the picture can be larger or smaller than the window
    if (front && GetClientRect(window, &r) && r.right > 0 && r.bottom > 0 && GetCursorPos(&p) && ScreenToClient(window, &p))
        io.AddMousePosEvent(static_cast<float>(p.x) * width / static_cast<float>(r.right), static_cast<float>(p.y) * height / static_cast<float>(r.bottom));
    Message m;
    bool any = false;
    while (NextMessage(m)) {
        any = true;
        Feed(io, m);
    }
    // a button that was let go outside the window sends no message
    auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    if (!any && (io.MouseDown[0] || io.MouseDown[1]) && !down(VK_LBUTTON) && !down(VK_RBUTTON))
        for (int b = 0; b < 2; ++b) io.AddMouseButtonEvent(b, false);
}

// ---------- building blocks ----------
void Text(const ImVec4& color, const char* s) {
    if (!s || !*s) return;
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(s);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void Tip(const char* s) {
    if (!ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24);
    ImGui::TextUnformatted(s);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

float Gap() { return ImGui::GetStyle().ItemInnerSpacing.x + 2; }
float Wide(const char* s) { return ImGui::CalcTextSize(s).x; }
const char* NextStart() { return T("from the next start", "次の起動から"); }

// the name of a row and what stands behind it: a small (?) with the help, and "from the next start". Rows of the tables and of the Panels
struct Label {
    const char *name, *help;
    bool usable = true, nextStart = false;       // not usable: grey, and it cannot be clicked. The (?) is never grey
};
Label LabelOf(const Setting& s, bool usable) { return {T(s.en, s.ja), T(s.helpEn, s.helpJa), usable, (s.flags & kNextStart) != 0}; }

float HelpWidth(const char* help) { return *help ? Gap() + Wide("(?)") : 0; }
void Help(const char* help) {
    if (!*help) return;
    ImGui::SameLine(0, Gap());
    ImGui::TextColored(kGrey, "(?)");
    if (ImGui::IsItemHovered()) Tip(help);
}

float NotesWidth(const Label& l) { return HelpWidth(l.help) + (l.nextStart ? Gap() + Wide(NextStart()) : 0); }
void Notes(const Label& l) {
    Help(l.help);
    if (!l.nextStart) return;
    ImGui::SameLine(0, Gap());
    ImGui::TextColored(kGrey, "%s", NextStart());
}

float BoxWidth(const Label& l) { return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + Wide(l.name) + NotesWidth(l); }

void SameLineIfFits(float width) {
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right) ImGui::SameLine();
}

float ColumnAt(float width) { return std::clamp(width * 0.36f, ImGui::GetFontSize() * 9, ImGui::GetFontSize() * 13); }

void Name(const Label& l) {
    ImGui::BeginDisabled(!l.usable);
    ImGui::TextUnformatted(l.name);
    ImGui::EndDisabled();
    Notes(l);
}

// label at the left; the next item starts at a common column when both fit into the line. Returns the room that is kept free at the right
float LabelColumn(const Label& l, const char* normal) {
    const float font = ImGui::GetFontSize(), gap = ImGui::GetStyle().ItemSpacing.x, x = ImGui::GetCursorPosX(), width = ImGui::GetContentRegionAvail().x;
    ImGui::AlignTextToFramePadding();
    Name(l);
    const float right = *normal ? std::max(Wide(normal), font * 5.5f) + gap : 0;
    const float column = std::max(ColumnAt(width), Wide(l.name) + NotesWidth(l) + gap);
    if (column + right + font * 6 <= width) ImGui::SameLine(x + column);
    return right;
}

void Normal(const char* s) {
    if (!*s) return;
    SameLineIfFits(Wide(s));
    ImGui::TextColored(kGrey, "%s", s);
}

// Grey now, by itself or because everything around it is
bool Locked(bool usable) { return !usable || (ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled); }

// The cursor leaves a field that has become grey. ImGui only does this while the mouse is on the field; otherwise the keys would still go into it.
void LeaveField(const char* id) {
    if (ImGui::GetActiveID() != ImGui::GetID(id)) return;
    ImGui::ClearActiveID();
    ImGui::GetCurrentContext()->InputTextDeactivatedState.ID = 0;
}

// ---------- the rows ----------
// The words belong to the box or the circle, but not to its id, so that they may contain anything. true = clicked
bool Words(const Label& l) {
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted(l.name);
    return ImGui::IsItemClicked();
}

enum BoxState : int { kNone = 0, kAll = 1, kSomeOf = 2 };
bool Tick(const char* id, const Label& l, int& state) {
    int flags = state == kSomeOf ? 1 : state == kAll ? 3 : 0;            // of two bits: one of them = the filled square
    ImGui::BeginDisabled(!l.usable);
    bool clicked = ImGui::CheckboxFlags(id, &flags, 3);
    clicked |= Words(l);
    ImGui::EndDisabled();
    Notes(l);
    if (clicked) state = state == kAll ? kNone : kAll;
    return clicked;
}

bool Circle(const char* id, const Label& l, bool picked) {
    ImGui::BeginDisabled(!l.usable);
    bool clicked = ImGui::RadioButton(id, picked);
    clicked |= Words(l);
    ImGui::EndDisabled();
    Notes(l);
    return clicked;
}

void Box(SharedMod& m, Setting& s, bool usable) {
    const bool some = (s.flags & kMenuOnly) && s.value > 0 && s.value < 1;
    int state = some ? kSomeOf : s.On() ? kAll : kNone;
    if (Tick("##box", LabelOf(s, usable), state)) Set(m, s, state);
}

// a printf text with exactly one number in it, made for a double. Anything else gives "%g". plain: a text without a number is good, too
void Format(const char* from, char (&to)[64], bool plain = false) {
    int numbers = 0, n = 0;
    bool good = true;
    for (; *from && n < 58; ++from) {
        to[n++] = *from;
        if (*from != '%') continue;
        if (from[1] == '%') { to[n++] = *++from; continue; }
        ++numbers;
        while (from[1] && std::strchr("+-0 .123456789", from[1]) && n < 58) to[n++] = *++from;
        if (from[1] && std::strchr("fge", from[1])) to[n++] = *++from;
        else if (from[1] == 'd' || from[1] == 'i') { std::memcpy(to + n, ".0f", 3); n += 3; ++from; }
        else { good = false; break; }
    }
    to[n] = 0;
    if (!good || *from || (numbers != 1 && !(plain && !numbers))) std::memcpy(to, "%g", 3);
}

// a text that ImGui shows in the place of the number
void NotNumber(const char* from, char (&to)[64]) {
    int n = 0;
    for (; *from && n < 58; ++from) {
        to[n++] = *from;
        if (*from == '%') to[n++] = '%';
    }
    while (*from && n && (static_cast<unsigned char>(*from) & 0xC0) == 0x80) {          // cut: not in the middle of a letter
        --from;
        --n;
    }
    to[n] = 0;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
void Default(const char* value, char* to, int size) { std::snprintf(to, static_cast<std::size_t>(size), T("default %s", "初めは %s"), value); }
void NumberText(const char* format, double v, char* to, int size) { std::snprintf(to, static_cast<std::size_t>(size), format, v); }
#pragma clang diagnostic pop

// Label, slider, default. Only a slider that is moved gives true, so a value outside of low..high stays as it is before that
bool Slider(const char* id, const Label& l, double& value, double low, double high, double step, const char* format, const char* normal) {
    const float right = LabelColumn(l, normal), font = ImGui::GetFontSize();
    ImGui::SetNextItemWidth(std::max(font * 5, std::min(ImGui::GetContentRegionAvail().x - right, font * 20)));
    double v = value;
    ImGui::BeginDisabled(!l.usable);
    const bool moved = ImGui::SliderScalar(id, ImGuiDataType_Double, &v, &low, &high, format, ImGuiSliderFlags_AlwaysClamp) && std::isfinite(v) && !Locked(true);
    ImGui::EndDisabled();
    if (moved) {
        if (step > 0) v = low + std::round((v - low) / step) * step;
        value = v < low ? low : v > high ? high : v;
    }
    Normal(normal);
    return moved;
}

// how the menu shows this value: as a format for ImGui (the text of an end, or the format of the setting)
void Shown(const Setting& s, double value, char (&format)[64]) {
    const char* text = value == s.low ? T(s.lowEn, s.lowJa) : value == s.high ? T(s.highEn, s.highJa) : "";
    if (*text) NotNumber(text, format);
    else Format(T(s.formatEn, s.formatJa), format);
}

void Number(SharedMod& m, Setting& s, bool usable) {
    const double times = s.menuTimes > 0 ? s.menuTimes : 1;
    char format[64], value[96], normal[128];
    Shown(s, s.standard, format);
    NumberText(format, s.standard * times, value, sizeof value);
    Default(*T(s.defaultEn, s.defaultJa) ? T(s.defaultEn, s.defaultJa) : value, normal, sizeof normal);
    Shown(s, s.value, format);
    const bool own = s.menuLow != 0 || s.menuHigh != 0;
    const double low = own ? s.menuLow : s.low, high = own ? s.menuHigh : s.high;
    double step = s.menuStep > 0 ? s.menuStep : s.step, v = s.value * times;
    if (s.kind == Kind::Int && step < 1) step = 1;
    if (!Slider("##number", LabelOf(s, usable), v, low * times, high * times, step * times, format, normal)) return;
    v = std::round(v / times * 1e6) / 1e6;
    Set(m, s, v < low ? low : v > high ? high : v);
}

void Choices(SharedMod& m, Setting& s, bool usable) {
    if (!s.choicesEn) return;
    Name(LabelOf(s, usable));
    ImGui::Indent();
    bool first = true, japanese = s.choicesJa != nullptr;
    for (int i = 0; s.choicesEn[i]; ++i) {
        japanese = japanese && s.choicesJa[i];           // the two lists have the same length, or the rest stays English
        const Label text = {T(s.choicesEn[i], japanese ? s.choicesJa[i] : nullptr), "", usable};
        if (!first) SameLineIfFits(BoxWidth(text));
        first = false;
        ImGui::PushID(i);
        ImGui::BeginGroup();
        if (Circle("##choice", text, s.I() == i)) Set(m, s, i);
        ImGui::EndGroup();
        ImGui::PopID();
    }
    ImGui::Unindent();
}

void Key(SharedMod& m, Setting& s, bool usable) {
    auto name = [](double key, char (&to)[48]) {
        if (key == 0) std::snprintf(to, sizeof to, "%s", T("none", "なし"));
        else KeyName(static_cast<int>(key), to, sizeof to);
    };
    char now[48], standard[48], normal[96];
    name(s.value, now);
    name(s.standard, standard);
    Default(standard, normal, sizeof normal);
    LabelColumn(LabelOf(s, usable), normal);
    if (Locked(usable) && gKey == &s) gKey = nullptr;
    const bool waiting = gKey == &s;
    gWaitingSeen |= waiting;
    char label[96];
    std::snprintf(label, sizeof label, "%s###key", waiting ? T("Press a key (Esc: cancel)", "キーを押してください（Esc でやめる）") : now);
    if (waiting) {
        ImGui::PushStyleColor(ImGuiCol_Text, kOrange);
        for (ImGuiCol c : {ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive}) ImGui::PushStyleColor(c, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    }
    const float least = ImGui::GetFontSize() * 7;
    ImGui::BeginDisabled(!usable);
    const bool clicked = ImGui::Button(label, ImVec2(std::max(least, Wide(waiting ? label : now) + ImGui::GetStyle().FramePadding.x * 2), 0));
    if (waiting) ImGui::PopStyleColor(4);
    if (clicked) {
        gKey = waiting ? nullptr : &s;
        if (gKey) KeyWaits(true);
        gKeyOf = &m;
        gModifier = 0;
        gEaten = -1;
    }
    if (s.value != 0 && !waiting) {
        ImGui::SameLine();
        if (ImGui::Button(T("No key###none", "キーなし###none"))) Set(m, s, 0);
    }
    ImGui::EndDisabled();
    if (!waiting) Normal(normal);
}

void TextField(SharedMod& m, Setting& s, bool usable) {
    if (!s.text || !s.textSize) return;
    const bool cut = s.cut != 0;                 // only its beginning is here: a change would take the rest out of the file
    usable = usable && !cut;
    if (Locked(usable)) {
        if (gText == &s) FinishText();
        LeaveField("##text");
    }
    Name(LabelOf(s, usable));
    const std::size_t room = s.textSize < kTextRoom ? s.textSize : kTextRoom;
    char shown[kTextRoom];
    std::snprintf(shown, room, "%s", s.text);
    // The text was changed from outside and nothing is typed yet: the cursor leaves the field, which it does when the field has another name
    // for one frame. Otherwise the next letter would bring the old text back.
    const bool leave = gText == &s && std::strcmp(gTyped, gUntyped) == 0 && std::strcmp(shown, gUntyped) != 0;
    if (leave) gText = nullptr;
    gWaitingSeen |= gText == &s;
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::BeginDisabled(!usable);
    ImGui::InputText(leave ? "##left" : "##text", gText == &s ? gTyped : shown, room);
    if (ImGui::IsItemActivated() && gText != &s) {
        FinishText();
        gText = &s;
        gTextOf = &m;
        std::memcpy(gTyped, shown, room);
        std::memcpy(gUntyped, shown, room);
    } else if (gText == &s && ImGui::IsItemDeactivated()) FinishText();
    ImGui::EndDisabled();
    if (cut) Text(kOrange, T("This text in the ini file is too long to be changed here. Change it in the file.",
                             "設定ファイルの文が長すぎるので、ここでは直せません。ini ファイルのほうを直してください。"));
}

// The mod's functions for the page are only called when start() is over, and not after stop().
bool CanAsk(const SharedMod& m) {
    const std::uint32_t state = m.state.load(std::memory_order_relaxed);
    return state == Working || state == Off;
}

// A function of the mod that crashes ends only its own row (or Panel) until the game is restarted. true = it came back
bool Asked(SharedMod& m, Setting& s, void (*ask)()) {
    std::uint32_t error;
    std::uint64_t at;
    if (Survived(ask, error, at)) return true;
    s.panelError = error;
    m.panelErrorAt = at;                         // its own DLL writes this into its log
    m.panelError.store(error, std::memory_order_release);
    return false;
}
const char* RowStopped() {
    return T("This row stopped with an error. Restart the game to use it here again.", "この行は、エラーで止まりました。ゲームを起動し直すと、また使えます。");
}

// null = the row can be used, otherwise it is grey, and why
const char* GreyOf(SharedMod& m, Setting& s) {
    if (!s.grey || s.kind > Kind::Button || !CanAsk(m)) return nullptr;
    static const char* (*grey)(bool);
    static const char* why;
    grey = s.grey;
    const auto ask = [] {
        why = grey(Ja());
        for (const volatile char* p = why; p && *p; ++p) {}          // a wrong pointer crashes here and not inside of ImGui
    };
    return !s.panelError && Asked(m, s, ask) ? why : RowStopped();
}

void StatusLine(SharedMod& m, Setting& s) {
    if (!s.status || !CanAsk(m)) return;
    static void (*status)(char*, int, bool);
    static char line[1024];                              // several sentences in Japanese, 3 bytes a letter
    status = s.status;
    line[0] = 0;
    if (s.panelError || !Asked(m, s, [] { status(line, sizeof line, Ja()); })) return Text(kOrange, RowStopped());
    char all[1200];
    line[sizeof line - 1] = 0;
    const char* label = T(s.en, s.ja);
    std::snprintf(all, sizeof all, "%.140s%s%s", label, *label && line[0] ? T(": ", "：") : "", line);
    if (!*all) return ImGui::Dummy({0, ImGui::GetTextLineHeight()});       // the rows below stay where they are
    constexpr char kMark = *LWY_WARN;
    for (char* from = all; *from;) {
        const bool warning = *from == kMark;
        from += warning;
        char* end = from + std::strcspn(from, "\n");
        while (*end && !warning && end[1] != kMark) end += 1 + std::strcspn(end + 1, "\n");       // the grey lines in one piece
        char* const next = *end ? end + 1 : end;
        *end = 0;
        Text(warning ? kOrange : kGrey, from);
        from = next;
    }
}

void DrawPanel(SharedMod& m, Setting& s);

void Row(SharedMod& m, Setting& s) {
    const char* const why = GreyOf(m, s);
    const bool usable = !why;
    if (s.flags & kSub) ImGui::Indent();
    switch (s.kind) {
    case Kind::Bool: Box(m, s, usable); break;
    case Kind::Int: case Kind::Float: Number(m, s, usable); break;
    case Kind::Choice: Choices(m, s, usable); break;
    case Kind::Key: Key(m, s, usable); break;
    case Kind::Text: TextField(m, s, usable); break;
    case Kind::Button: {
        char label[160];
        std::snprintf(label, sizeof label, "%.140s###button", T(s.en, s.ja));
        ImGui::BeginDisabled(!usable || m.state.load(std::memory_order_relaxed) != Working);
        if (ImGui::Button(label)) ++s.pressed;
        ImGui::EndDisabled();
        Notes(LabelOf(s, usable));
        break;
    }
    case Kind::Panel: DrawPanel(m, s); break;
    case Kind::Status: StatusLine(m, s); break;
    default: break;
    }
    if (why) Text(kOrange, why);
    if (s.flags & kSub) ImGui::Unindent();
}

// ---------- the page of one mod ----------
struct Rows {                                    // the mod's own table and then the base's, as one list
    SharedMod& m;
    int Count() const { return static_cast<int>(m.settingCount + m.extraCount); }
    Setting& At(int i) const { return i < static_cast<int>(m.settingCount) ? m.settings[i] : m.extra[i - static_cast<int>(m.settingCount)]; }
};

Setting* EnabledOf(SharedMod& m) {
    for (std::uint32_t i = 0; i < m.settingCount; ++i)
        if (Setting& s = m.settings[i]; s.kind == Kind::Bool && !(s.flags & kIniOnly) && !std::strcmp(s.key, "Enabled")) return &s;
    return nullptr;
}

bool Hidden(const Setting& s) { return s.flags & (kIniOnly | kInPanel); }        // no row of its own

// Many boxes under one heading: a part that can be folded, with "All" and "None". Returns the row behind them.
int ManyBoxes(const Rows& rows, const Setting& heading, int from, int to, bool advanced) {
    auto mine = [&](int i) { const Setting& s = rows.At(i); return !Hidden(s) && !!(s.flags & kAdvanced) == advanced; };
    int count = 0, on = 0;
    float cell = 0;
    for (int i = from; i < to; ++i) if (mine(i)) { ++count; on += rows.At(i).On(); cell = std::max(cell, BoxWidth(LabelOf(rows.At(i), true))); }
    cell += ImGui::GetStyle().ItemSpacing.x * 2;
    char title[200];
    std::snprintf(title, sizeof title, "%.120s: %d / %d###many", T(heading.en, heading.ja), on, count);
    ImGui::Spacing();
    if (heading.flags & kOpen) ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
    if (!ImGui::CollapsingHeader(title)) return to;
    Text(kGrey, T(heading.helpEn, heading.helpJa));
    const bool all = ImGui::Button(T("All###all", "全部###all"));
    ImGui::SameLine();
    const bool none = ImGui::Button(T("None###none", "なし###none"));
    const float x = ImGui::GetCursorPosX();
    const int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / cell));
    const char* told[8];                         // why some are grey: each text once, below all of them
    int tells = 0;
    for (int i = from, n = 0; i < to; ++i) {
        if (!mine(i)) continue;
        const char* const why = GreyOf(rows.m, rows.At(i));
        bool known = !why || !*why;
        for (int t = 0; t < tells; ++t) known = known || !std::strcmp(told[t], why);
        if (!known && tells < 8) told[tells++] = why;
        if ((all || none) && !why) Set(rows.m, rows.At(i), all);
        if (n % columns) ImGui::SameLine(x + static_cast<float>(n % columns) * cell);
        ++n;
        ImGui::PushID(i);
        ImGui::BeginGroup();
        Box(rows.m, rows.At(i), !why);
        ImGui::EndGroup();
        ImGui::PopID();
    }
    for (int t = 0; t < tells; ++t) Text(kOrange, told[t]);
    return to;
}

void Part(const Rows& rows, const Setting* enabled, bool advanced) {
    const Setting* heading = nullptr;            // shown only when a row follows it in this part
    for (int i = 0; i < rows.Count(); ++i) {
        Setting& s = rows.At(i);
        if (i == static_cast<int>(rows.m.settingCount)) heading = nullptr;       // the base's rows do not belong under the mod's last heading
        if (&s == enabled || Hidden(s)) continue;
        if (s.kind == Kind::Heading) { heading = &s; continue; }
        if (!!(s.flags & kAdvanced) != advanced) {
            if (advanced) heading = nullptr;     // it stands above, over this row
            continue;
        }
        ImGui::PushID(i);
        if (heading && !*T(heading->en, heading->ja)) {
            ImGui::Dummy(ImVec2(0, ImGui::GetTextLineHeight() * 0.3f));
            heading = nullptr;
        }
        if (heading) {
            const int own = static_cast<int>(rows.m.settingCount), stop = i < own ? own : rows.Count();
            int end = i, boxes = 0;
            for (; end < stop && rows.At(end).kind == Kind::Bool; ++end) boxes += !Hidden(rows.At(end)) && !!(rows.At(end).flags & kAdvanced) == advanced;
            if (boxes >= kManyBoxes) {
                i = ManyBoxes(rows, *heading, i, end, advanced) - 1;
                heading = nullptr;
                ImGui::PopID();
                continue;
            }
            if (heading->flags & kFold) {
                char title[200];
                std::snprintf(title, sizeof title, "%.160s###fold", T(heading->en, heading->ja));
                ImGui::Spacing();
                if (!ImGui::CollapsingHeader(title)) {
                    while (i + 1 < stop && (rows.At(i + 1).kind != Kind::Heading || (rows.At(i + 1).flags & kIniOnly))) ++i;
                    heading = nullptr;
                    ImGui::PopID();
                    continue;
                }
            } else ImGui::SeparatorText(T(heading->en, heading->ja));
            Text(kGrey, T(heading->helpEn, heading->helpJa));
            heading = nullptr;
        }
        Row(rows.m, s);
        ImGui::PopID();
    }
}

// switched on now, but it was off at the start and only counts from the next one
bool LaterOn(const SharedMod& m, const Setting* enabled) { return enabled && enabled->On() && (enabled->flags & kNextStart) && m.offAtStart; }

void StateLine(const SharedMod& m, const Setting* enabled) {
    char line[256];
    switch (m.state.load(std::memory_order_relaxed)) {
    case Working:
        if (enabled && !enabled->On() && !(enabled->flags & kNextStart)) Text(kGrey, T("Switched off.", "切ってあります。"));
        else Text(kGrey, T("Working.", "働いています。"));
        break;
    case Off:
        if (enabled && !enabled->On()) { Text(kGrey, T("Switched off.", "切ってあります。")); break; }
        if (LaterOn(m, enabled)) { Text(kGrey, T("It works from the next start of the game.", "次の起動から働きます。")); break; }
        std::snprintf(line, sizeof line, "%s%.80s%s", T("Not working in this start of the game. ", "今回の起動では働いていません。わけは "), m.name,
                      T(".log says why.", ".log に出ています。"));
        Text(kOrange, line);
        break;
    case StoppedForSpl:
        Text(kOrange, T("Stopped: the SharpPluginLoader version of this mod is installed too, and only that one is used. If it was added just now, restart the game.",
                           "止まっています。この MOD は SharpPluginLoader 版も入っているので、そちらだけを使います。いま足したときは、ゲームを起動し直してください。"));
        break;
    default: Text(kGrey, T("Starting...", "準備しています")); break;
    }
}

bool ResetCounts(const Setting& s, const Setting* enabled) {
    return &s != enabled && s.kind < Kind::Button && !(s.flags & kKeep) && (!(s.flags & kIniOnly) || (s.flags & kReset));
}

const SharedMod* gResetOf;
double gResetUntil;
void Reset(const Rows& rows, const Setting* enabled) {
    const bool ask = gResetOf == &rows.m && Seconds() < gResetUntil;
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    ImGui::PushStyleColor(ImGuiCol_Text, ask ? kOrange : kGrey);
    const bool clicked = ImGui::Button(ask ? T("Click again to reset###reset", "もう一度押すと戻ります###reset") : T("Reset to default###reset", "初めの設定に戻す###reset"));
    ImGui::PopStyleColor(2);
    if (!clicked) return;
    gResetOf = ask ? nullptr : &rows.m;
    gResetUntil = Seconds() + 4;
    if (!ask) return;
    for (int i = 0; i < rows.Count(); ++i) {
        Setting& s = rows.At(i);
        if (!ResetCounts(s, enabled)) continue;
        if (s.kind != Kind::Text) Set(rows.m, s, s.standard);
        else if (s.text && s.standardText && std::strcmp(s.text, s.standardText) != 0) {
            std::snprintf(s.text, s.textSize, "%s", s.standardText);
            Touch(rows.m);
        }
    }
}

void Page(SharedMod& m) {
    const Rows rows{m};
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.2f);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(T(m.titleEn, m.titleJa));
    ImGui::PopTextWrapPos();
    const float baseline = ImGui::GetFontSize();
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (baseline - ImGui::GetFontSize()) * 0.8f);
    ImGui::TextColored(kGrey, "%s", m.version);
    Text(kGrey, T(m.aboutEn, m.aboutJa));
    ImGui::Spacing();
    Setting* enabled = EnabledOf(m);
    const bool other = m.state.load(std::memory_order_relaxed) == StoppedForSpl;       // then nothing here has an effect
    if (enabled) {
        ImGui::BeginDisabled(other);
        Row(m, *enabled);
        ImGui::EndDisabled();
    }
    StateLine(m, enabled);

    bool plain = false, advanced = false, any = false;
    for (int i = 0; i < rows.Count(); ++i) {
        const Setting& s = rows.At(i);
        any |= ResetCounts(s, enabled);
        if (&s == enabled || s.kind == Kind::Heading) continue;
        if (!Hidden(s)) (s.flags & kAdvanced ? advanced : plain) = true;
    }
    if (plain || advanced) { ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing(); }
    ImGui::BeginDisabled(other);
    if (plain) Part(rows, enabled, false);
    if (advanced) {
        ImGui::Spacing();
        if (ImGui::CollapsingHeader(T("Advanced###advanced", "くわしい設定###advanced"))) Part(rows, enabled, true);
    }
    if (any) { ImGui::Spacing(); ImGui::Spacing(); Reset(rows, enabled); }
    ImGui::EndDisabled();
}

// ---------- the list ----------
enum class Mark { On, Off, Stopped };
Mark MarkOf(SharedMod& m) {
    const Setting* enabled = EnabledOf(m);
    const std::uint32_t state = m.state.load(std::memory_order_relaxed);
    const bool off = enabled && !enabled->On();
    if (state == Working && enabled && (enabled->flags & kNextStart)) return Mark::On;           // it goes on until the next start
    return state == StoppedForSpl || off || (state == Off && LaterOn(m, enabled)) ? Mark::Off : state == Off ? Mark::Stopped : Mark::On;
}

int FindMods(SharedMod* (&to)[128]) {            // in the order of the English titles, in every language
    int count = 0;
    const Shared* s = SharedBlock();
    const std::uint32_t n = s ? s->modCount.load(std::memory_order_acquire) : 0;
    for (std::uint32_t i = 0; i < n && i < 128; ++i) {
        SharedMod* m = s->mods[i].load(std::memory_order_acquire);
        if (!SameForm(m) || !m->titleEn) continue;
        int at = count++;
        for (; at > 0 && _stricmp(to[at - 1]->titleEn, m->titleEn) > 0; --at) to[at] = to[at - 1];
        to[at] = m;
    }
    return count;
}

void List(SharedMod* const* mods, int count, float markWidth, float stateWidth) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float line = ImGui::GetTextLineHeight();
    const ImU32 white = ImGui::GetColorU32(ImGuiCol_Text), grey = ImGui::GetColorU32(kGrey), green = ImGui::GetColorU32(kGreen), red = ImGui::GetColorU32(kRed);
    for (int i = 0; i < count; ++i) {
        SharedMod& m = *mods[i];
        ImGui::PushID(m.name);
        const Mark mark = MarkOf(m);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float right = p.x + ImGui::GetContentRegionAvail().x, end = right - stateWidth, r = line * 0.3f;
        if (ImGui::Selectable("##mod", gSelected == &m, 0, ImVec2(0, line))) gSelected = &m;
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 c(p.x + markWidth * 0.5f, p.y + line * 0.5f);
        if (mark == Mark::On) draw->AddCircleFilled(c, r, green);
        else if (mark == Mark::Off) draw->AddCircle(c, r, grey, 0, 1.5f * gUnit);
        else {
            const float a = r * 0.8f;
            draw->AddLine(ImVec2(c.x - a, c.y - a), ImVec2(c.x + a, c.y + a), red, 2 * gUnit);
            draw->AddLine(ImVec2(c.x - a, c.y + a), ImVec2(c.x + a, c.y - a), red, 2 * gUnit);
        }
        const char* title = T(m.titleEn, m.titleJa);
        const char* state = mark == Mark::On ? T("On", "入") : mark == Mark::Off ? T("Off", "切") : "";
        draw->PushClipRect(p, ImVec2(end, p.y + line + 4 * gUnit), true);
        draw->AddText(ImVec2(p.x + markWidth, p.y), mark == Mark::On ? white : grey, title);
        draw->PopClipRect();
        draw->AddText(ImVec2(right - Wide(state), p.y), mark == Mark::On ? green : grey, state);
        if (hovered && p.x + markWidth + Wide(title) > end) Tip(title);
        ImGui::PopID();
    }
}

void Top() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(Ja() ? "Language / 言語:" : "Language:");
    ImGui::SameLine();
    if (ImGui::RadioButton("English", !Ja())) ChooseLanguage(false);
    if (gJapaneseFont) {
        ImGui::SameLine();
        if (ImGui::RadioButton("日本語", Ja())) ChooseLanguage(true);
    }
    char key[48], line[128];
    KeyName(MenuOptions().key, key, sizeof key);
    std::snprintf(line, sizeof line, "%s%s", key, T(" closes this window", " でこの画面を閉じます"));
    const float width = Wide(line) + Gap() + Wide("(?)"), from = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x * 2;
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (right - width >= from) ImGui::SameLine(right - width - ImGui::GetWindowPos().x);
    ImGui::TextColored(kGrey, "%s", line);
    ImGui::SameLine(0, Gap());
    ImGui::TextColored(kGrey, "(?)");
    if (ImGui::IsItemHovered())
        Tip(T("Changes work at once and are remembered, unless the text says otherwise. Ctrl + click a slider to type a number.",
              "変えた所はすぐ効き、断りがなければ、次からも残ります。Ctrl を押しながらつまみをクリックすると、数を打てます。"));
}

bool MenuWindow(const ImGuiIO& io) {
    const ImVec2 screen = io.DisplaySize;
    if (gPlace) {
        ImGui::SetNextWindowSize(ImVec2(std::min(900 * gUnit, screen.x * 0.95f), std::min(640 * gUnit, screen.y * 0.95f)));
        ImGui::SetNextWindowPos(ImVec2(screen.x * 0.5f, screen.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        gPlace = false;
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(560 * gUnit, screen.x), std::min(340 * gUnit, screen.y)), ImVec2(FLT_MAX, FLT_MAX));
    bool open = true;
    if (ImGui::Begin("Mod Menu  (Stracker's Loader)###LoneWolfMenu", &open, ImGuiWindowFlags_NoCollapse)) {
        Top();
        char key[48];
        KeyName(MenuOptions().key, key, sizeof key);
        if (OtherMenuKey()[0] && _stricmp(OtherMenuKey(), key) != 0)
            ImGui::TextColored(kOrange, T("More mods (SharpPluginLoader version): press %s", "C# 版（SharpPluginLoader）の MOD は %s で開きます"), OtherMenuKey());
        SharedMod* mods[128];
        const int count = FindMods(mods);
        bool there = false;
        for (int i = 0; i < count; ++i) there |= mods[i] == gSelected;
        if (!there) gSelected = count ? mods[0] : nullptr;

        const ImGuiStyle& style = ImGui::GetStyle();
        const float line = ImGui::GetTextLineHeight(), mark = line + 4 * gUnit, state = std::max(Wide(T("On", "入")), Wide(T("Off", "切"))) + 10 * gUnit;
        float widest = 0;
        for (int i = 0; i < count; ++i) widest = std::max(widest, Wide(T(mods[i]->titleEn, mods[i]->titleJa)));
        const float want = mark + widest + state + style.WindowPadding.x * 2 + style.ScrollbarSize;
        const float left = std::min(std::max(want, 220 * gUnit), std::max(170 * gUnit, ImGui::GetContentRegionAvail().x * 0.42f));
        ImGui::BeginChild("##mods", ImVec2(left, 0), ImGuiChildFlags_Borders);
        List(mods, count, mark, state);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##page", ImVec2(0, 0), ImGuiChildFlags_Borders);
        if (gSelected) {
            ImGui::PushID(gSelected->name);
            Page(*gSelected);
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::End();
    return open;
}

// ---------- notices ----------
void NoticeWindow(const ImGuiIO& io) {
    const NoticeLine* lines;
    const int count = Notices(lines);
    if (!count) return;
    const double now = Seconds();
    auto alpha = [&](double until) { return static_cast<float>(std::clamp((until - now) / 0.4, 0.0, 1.0)); };      // fades at the end
    auto until = [&](const NoticeLine& line) { return line.until == 0 ? now + line.seconds : line.until; };
    double last = 0;
    for (int i = 0; i < count; ++i) last = std::max(last, until(lines[i]));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.1f), ImGuiCond_Always, ImVec2(0.5f, 0));
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(io.DisplaySize.x * 0.6f, FLT_MAX));
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha(last));
    ImGui::Begin("##notices", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                                           ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.15f);
    ImGui::PushTextWrapPos(io.DisplaySize.x * 0.58f);
    for (int i = 0; i < count; ++i) {
        ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        color.w = alpha(until(lines[i]));
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(T(lines[i].en, lines[i].ja));
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopStyleVar();
}

// ---------- what the mods draw over the game ----------
// The functions of the Canvas. What a mod hands over is first read completely and then drawn: a wrong address in it crashes before anything
// of ImGui is half done. Outside of the mod's own turn they do nothing.
ImDrawList* gInto;
DWORD gIntoThread;
bool gClipped;
ImVector<ImDrawVert> gPoints;
ImVector<ImDrawIdx> gCorners;

bool Turn() { return gInto && GetCurrentThreadId() == gIntoThread; }
bool Finite(float a, float b, float c = 0, float d = 0) { return std::isfinite(a) && std::isfinite(b) && std::isfinite(c) && std::isfinite(d); }

void CanvasMesh(const CanvasPoint* points, int pointCount, const std::uint16_t* corners, int cornerCount) {
    if (!Turn() || !points || !corners || pointCount <= 0 || pointCount > 0xFFFF) return;
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    gPoints.resize(pointCount);
    for (int i = 0; i < pointCount; ++i) gPoints[i] = {ImVec2(points[i].x, points[i].y), white, points[i].color};
    gCorners.resize(0);
    for (int i = 0; i + 2 < cornerCount; i += 3) {
        const std::uint16_t a = corners[i], b = corners[i + 1], c = corners[i + 2];
        if (a >= pointCount || b >= pointCount || c >= pointCount) continue;
        const ImVec2 &p = gPoints[a].pos, &q = gPoints[b].pos, &r = gPoints[c].pos;
        if (!Finite(p.x, p.y, q.x, q.y) || !Finite(r.x, r.y)) continue;
        gCorners.push_back(a);
        gCorners.push_back(b);
        gCorners.push_back(c);
    }
    if (gCorners.empty()) return;
    for (ImDrawVert& v : gPoints) if (!Finite(v.pos.x, v.pos.y)) v.pos = ImVec2(0, 0);
    gInto->PrimReserve(gCorners.Size, gPoints.Size);         // begins a new part of the list by itself when 65535 points are reached
    const unsigned first = gInto->_VtxCurrentIdx;
    std::memcpy(gInto->_VtxWritePtr, gPoints.Data, static_cast<std::size_t>(gPoints.size_in_bytes()));
    for (int i = 0; i < gCorners.Size; ++i) gInto->_IdxWritePtr[i] = static_cast<ImDrawIdx>(first + gCorners[i]);
    gInto->_VtxWritePtr += gPoints.Size;
    gInto->_IdxWritePtr += gCorners.Size;
    gInto->_VtxCurrentIdx += static_cast<unsigned>(gPoints.Size);
}

template <int kRoom> struct Copied {             // a copy, so that nothing of ImGui reads the mod's memory
    char s[kRoom];
    int n = 0;
    explicit Copied(const char* from) {
        while (from && n < kRoom - 1 && from[n]) { s[n] = from[n]; ++n; }
        if (from && from[n]) while (n && (static_cast<unsigned char>(from[n]) & 0xC0) == 0x80) --n;      // too long: not in the middle of a letter
        s[n] = 0;
    }
};
// Every new size makes new pictures of the letters: whole pixels only.
float Height(float height) { return std::round(std::clamp(height, 6.0f, 200.0f)); }

// The pictures of new letters are made here and not in the middle of AddText: when there is no room for more of them ImGui fails, and a text
// that is half done would end the whole menu.
void MakeLetters(const char* s, int length, float size) {
    ImFontBaked* letters = ImGui::GetFont()->GetFontBaked(size);
    unsigned letter;
    for (const char* end = s + length; s < end;) {
        s += ImTextCharFromUtf8(&letter, s, end);
        if (letter >= ' ') letters->FindGlyph(static_cast<ImWchar>(letter));
    }
}

void CanvasText(float x, float y, float height, std::uint32_t color, const char* utf8, bool shadow) {
    if (!Turn() || !Finite(x, y, height)) return;
    const Copied<2048> w(utf8);
    if (!w.n) return;
    const float size = Height(height), edge = std::max(1.0f, std::round(size / 16));
    MakeLetters(w.s, w.n, size);
    if (shadow)
        for (const ImVec2 d : {ImVec2(-1, -1), ImVec2(1, -1), ImVec2(-1, 1), ImVec2(1, 1)})
            gInto->AddText(nullptr, size, ImVec2(x + d.x * edge, y + d.y * edge), Rgba(0, 0, 0, static_cast<int>(color >> 24) * 3 / 4), w.s, w.s + w.n);
    gInto->AddText(nullptr, size, ImVec2(x, y), color, w.s, w.s + w.n);
}

void CanvasTextSize(float height, const char* utf8, float* width, float* tall) {
    ImVec2 size(0, 0);
    if (Turn() && std::isfinite(height)) {
        const Copied<2048> w(utf8);
        if (w.n) size = ImGui::GetFont()->CalcTextSizeA(Height(height), FLT_MAX, 0, w.s, w.s + w.n);
    }
    if (width) *width = size.x;
    if (tall) *tall = size.y;
}

void CanvasBox(float x0, float y0, float x1, float y1, float round, std::uint32_t color) {
    if (Turn() && Finite(x0, y0, x1, y1) && std::isfinite(round) && x1 > x0 && y1 > y0) gInto->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), color, std::max(round, 0.0f));
}

void CanvasClip(float x0, float y0, float x1, float y1) {
    if (!Turn() || !Finite(x0, y0, x1, y1)) return;
    if (gClipped) gInto->PopClipRect();
    gClipped = x0 != 0 || y0 != 0 || x1 != 0 || y1 != 0;
    if (gClipped) gInto->PushClipRect(ImVec2(x0, y0), ImVec2(std::max(x0, x1), std::max(y0, y1)), true);
}

void Overlays(float width, float height) {
    static Canvas canvas;
    static OverlayFn draw;
    const float unit = std::clamp(height / 1080, 0.6f, 4.0f);
    const Canvas fresh = {sizeof(Canvas), Ja(), width, height, unit, std::round(20 * unit), CanvasMesh, CanvasText, CanvasTextSize, CanvasBox, CanvasClip};
    Shared* s = SharedBlock();
    const std::uint32_t n = s ? s->modCount.load(std::memory_order_acquire) : 0;
    for (std::uint32_t i = 0; i < n && i < 128; ++i) {
        SharedMod* m = s->mods[i].load(std::memory_order_acquire);
        draw = SameForm(m) ? OverlayOf(*m) : nullptr;
        if (!draw) continue;
        canvas = fresh;                          // a mod could write into it
        gInto = ImGui::GetBackgroundDrawList();
        gIntoThread = GetCurrentThreadId();
        gClipped = false;
        std::uint32_t error;
        std::uint64_t at;
        const bool good = Survived([] { draw(canvas); }, error, at);
        if (gClipped) gInto->PopClipRect();
        gInto = nullptr;
        if (good) continue;
        m->overlayErrorAt = at;                  // its own DLL writes this into its log
        m->overlayError.store(error, std::memory_order_release);
    }
}

// ---------- what a mod draws into its own page (Ui of lwy_base.h) ----------
// As with the Canvas: what the mod hands over is first read completely, and what comes out is written when ImGui is done, so a wrong address
// crashes outside of ImGui. What the mod opens stands in a list of its own here; it cannot close anything else.
enum class Open : std::uint8_t { Indent, Id, Tree, Scroll, Grey };
constexpr int kMostOpen = 64;
struct {
    SharedMod* mod = nullptr;                    // whose turn it is
    DWORD thread = 0;
    Open open[kMostOpen] = {};
    int count = 0;                               // more than kMostOpen are only counted
} gPanel;

bool InPanel() { return gPanel.mod && GetCurrentThreadId() == gPanel.thread; }

template <int kRoom> struct PanelText : Copied<kRoom> {
    explicit PanelText(const char* from) : Copied<kRoom>(from) { MakeLetters(this->s, this->n, ImGui::GetFontSize()); }
};
struct PanelId {                                 // "##id", or "label###id" for what ImGui writes itself
    char s[340];
    explicit PanelId(const char* id, const char* label = "") {
        const Copied<64> i(id);
        std::snprintf(s, sizeof s, *label ? "%s###%s" : "%s##%s", label, i.s);
    }
};
struct PanelLabel {                              // the texts of a Label, kept as long as it is used
    PanelText<256> name;
    PanelText<2048> help;
    Label label;
    PanelLabel(const char* n, const char* h, bool usable) : name(n), help(h), label{name.s, help.s, usable} {}
    PanelLabel(const PanelLabel&) = delete;
    PanelLabel& operator=(const PanelLabel&) = delete;
};

void Opened(Open what) {
    if (gPanel.count < kMostOpen) gPanel.open[gPanel.count] = what;
    ++gPanel.count;
}
bool Full() { return gPanel.count >= kMostOpen; }

void UiEnd() {
    if (!InPanel() || !gPanel.count || --gPanel.count >= kMostOpen) return;
    switch (gPanel.open[gPanel.count]) {
    case Open::Indent: ImGui::Unindent(); break;
    case Open::Id: ImGui::PopID(); break;
    case Open::Tree: ImGui::TreePop(); break;
    case Open::Scroll: ImGui::EndChild(); break;
    case Open::Grey: ImGui::EndDisabled(); break;
    }
}
void UiIndent() {
    if (!InPanel()) return;
    if (!Full()) ImGui::Indent();
    Opened(Open::Indent);
}
void UiId(const char* id) {
    if (!InPanel()) return;
    const Copied<256> i(id);
    if (!Full()) ImGui::PushID(i.s, i.s + i.n);
    Opened(Open::Id);
}
void UiNumber(int number) {
    if (!InPanel()) return;
    if (!Full()) ImGui::PushID(number);
    Opened(Open::Id);
}
void UiGrey(bool locked) {
    if (!InPanel()) return;
    if (!Full()) ImGui::BeginDisabled(locked);
    Opened(Open::Grey);
}
bool UiFold(const char* id, const char* label) {
    if (!InPanel()) return false;
    const PanelText<256> name(label);
    return ImGui::CollapsingHeader(PanelId(id, name.s).s);
}
bool UiTree(const char* id, const char* label) {
    if (!InPanel() || Full()) return false;
    const PanelText<256> name(label);
    if (!ImGui::TreeNode(PanelId(id, name.s).s)) return false;
    Opened(Open::Tree);
    return true;
}
bool UiScroll(const char* id, float lines) {
    if (!InPanel() || Full()) return false;
    const PanelId name(id);
    const float height = ImGui::GetTextLineHeightWithSpacing() * (std::isfinite(lines) ? std::clamp(lines, 1.0f, 100.0f) : 18.0f);
    if (ImGui::BeginChild(name.s, ImVec2(0, height), ImGuiChildFlags_Borders)) {
        Opened(Open::Scroll);
        return true;
    }
    ImGui::EndChild();                           // it is not to be seen now
    return false;
}

void UiText(std::uint32_t color, const char* utf8) {
    if (!InPanel()) return;
    const PanelText<2048> t(utf8);
    Text(color ? ImGui::ColorConvertU32ToFloat4(color) : ImGui::GetStyleColorVec4(ImGuiCol_Text), t.s);
}
void UiNote(const char* utf8) { UiText(kUiGrey, utf8); }
void UiWarn(const char* utf8) { UiText(kUiOrange, utf8); }
void UiHelp(const char* utf8) { if (InPanel()) Help(PanelText<2048>(utf8).s); }
void UiTip(const char* utf8) {
    if (!InPanel() || !ImGui::IsItemHovered()) return;
    const PanelText<2048> t(utf8);
    if (t.n) Tip(t.s);
}
void UiHeading(const char* utf8) { if (InPanel()) ImGui::SeparatorText(PanelText<256>(utf8).s); }
void UiRule() { if (InPanel()) ImGui::Separator(); }
void UiGap() { if (InPanel()) ImGui::Spacing(); }

void UiSameLine() { if (InPanel()) ImGui::SameLine(); }
void UiSameLineIfFits(float width) { if (InPanel() && std::isfinite(width)) SameLineIfFits(width); }
float UiBoxWidth(const char* label, const char* help) { return InPanel() ? BoxWidth(PanelLabel(label, help, true).label) : 0; }
float UiTextWidth(const char* utf8) { return InPanel() ? Wide(PanelText<2048>(utf8).s) : 0; }
float UiRoom() { return InPanel() ? ImGui::GetContentRegionAvail().x : 0; }

void UiRow(Setting* s) {
    if (!InPanel()) return;
    SharedMod& m = *gPanel.mod;
    const std::size_t at = reinterpret_cast<std::size_t>(s) - reinterpret_cast<std::size_t>(m.settings);
    if (at >= m.settingCount * sizeof(Setting) || at % sizeof(Setting) || s->kind == Kind::Panel) return;       // only of its own table
    ImGui::PushID(s);
    Row(m, *s);
    ImGui::PopID();
}
bool UiCheckAll(const char* id, const char* label, int* state, const char* help, bool usable) {
    if (!InPanel()) return false;
    const PanelLabel l(label, help, usable);
    int now = *state;
    if (!Tick(PanelId(id).s, l.label, now)) return false;
    *state = now;
    return true;
}
bool UiCheck(const char* id, const char* label, bool* on, const char* help, bool usable) {
    if (!InPanel()) return false;
    int state = *on;
    if (!UiCheckAll(id, label, &state, help, usable)) return false;
    *on = state != 0;
    return true;
}
bool UiPick(const char* id, const char* label, bool picked, const char* help, bool usable) {
    if (!InPanel()) return false;
    const PanelLabel l(label, help, usable);
    return Circle(PanelId(id).s, l.label, picked);
}
bool UiChoice(const char* id, const char* label, int* index, const char* const* names, const char* help, bool usable) {
    if (!InPanel()) return false;
    constexpr int kMost = 64;
    const PanelLabel l(label, help, usable);
    char all[kMost][128];
    const int before = *index;
    int count = 0, picked = before;
    for (; names && count < kMost && names[count]; ++count) std::memcpy(all[count], PanelText<128>(names[count]).s, sizeof all[count]);
    LabelColumn(l.label, "");
    ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 5, std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 20)));
    ImGui::BeginDisabled(!usable);
    if (ImGui::BeginCombo(PanelId(id).s, "")) {
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable("##name", i == before)) picked = i;
            ImGui::SameLine(0, 0);
            ImGui::TextUnformatted(all[i]);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginComboPreview()) {            // not as BeginCombo's own text: that one ends at "##"
        if (picked >= 0 && picked < count) ImGui::TextUnformatted(all[picked]);
        ImGui::EndComboPreview();
    }
    ImGui::EndDisabled();
    if (picked == before) return false;
    *index = picked;
    return true;
}
bool Press(const char* id, const char* label, bool usable, bool small) {
    if (!InPanel()) return false;
    const PanelText<256> name(label);
    const PanelId button(id, name.s);
    ImGui::BeginDisabled(!usable);
    const bool clicked = small ? ImGui::SmallButton(button.s) : ImGui::Button(button.s);
    ImGui::EndDisabled();
    return clicked;
}
bool UiButton(const char* id, const char* label, bool usable) { return Press(id, label, usable, false); }
bool UiSmallButton(const char* id, const char* label, bool usable) { return Press(id, label, usable, true); }

bool UiSlider(const char* id, const char* label, double* value, double low, double high, double step, const char* format, const char* normal,
              const char* help, bool usable) {
    if (!InPanel()) return false;
    const PanelLabel l(label, help, usable);
    const PanelText<128> shown(format), standard(normal);
    char checked[64], text[160] = "";
    Format(shown.s, checked, true);
    if (standard.n) Default(standard.s, text, sizeof text);
    double v = *value;
    constexpr double kMost = 1e15;
    if (!(low >= -kMost && high <= kMost && low < high)) low = 0, high = 1;     // ImGui does not take every number
    if (!std::isfinite(v)) v = low;
    if (!Slider(PanelId(id).s, l.label, v, low, high, step, checked, text)) return false;
    *value = v;
    return true;
}

int UiInput(const char* id, char* text, int size, float width, bool usable) {
    if (!InPanel() || !text || size < 2 || size > kTextRoom) return 0;
    static ImGuiID active;                       // the field that has the cursor, and its text at the end of the last frame
    static char last[kTextRoom];
    char typed[kTextRoom], before[kTextRoom];
    int n = 0;
    while (n < size - 1 && text[n]) { typed[n] = text[n]; ++n; }
    typed[n] = 0;
    std::memcpy(before, typed, static_cast<std::size_t>(n) + 1);
    MakeLetters(typed, n, ImGui::GetFontSize());
    const PanelId name(id);
    const ImGuiID field = ImGui::GetID(name.s);
    if (field == active && field == ImGui::GetActiveID() && std::strcmp(typed, last) != 0)          // the mod has put another text in
        if (ImGuiInputTextState* state = ImGui::GetInputTextState(field)) state->ReloadUserBufAndMoveToEnd();
    ImGui::SetNextItemWidth(std::isfinite(width) && width > 0 ? width : -FLT_MIN);
    if (Locked(usable)) LeaveField(name.s);
    ImGui::BeginDisabled(!usable);
    const bool enter = ImGui::InputText(name.s, typed, static_cast<std::size_t>(size), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::EndDisabled();
    if (ImGui::GetActiveID() == field) {
        active = field;
        std::memcpy(last, typed, sizeof last);
    } else if (active == field) active = 0;
    const bool changed = std::strcmp(typed, before) != 0;
    if (changed) std::memcpy(text, typed, std::strlen(typed) + 1);
    return (changed ? kUiChanged : 0) | (enter ? kUiEnter : 0);
}

bool UiColorRow(const char* id, const char* label, std::uint32_t* color, const UiColor* ready, int readyCount, const char* help, bool usable) {
    if (!InPanel()) return false;
    // The color as the picker left it: going through whole numbers in every frame would let the hue wander in dark and pale colors.
    static struct { ImGuiID id; std::uint32_t color; float rgb[3]; } picked;
    constexpr int kMostReady = 32;
    struct Ready { std::uint32_t color; char name[64]; } colors[kMostReady];
    constexpr std::uint32_t kAll = 0xFFFFFF;
    const PanelLabel l(label, help, usable);
    readyCount = ready ? std::clamp(readyCount, 0, kMostReady) : 0;
    for (int i = 0; i < readyCount; ++i) {
        colors[i].color = ready[i].color;
        std::memcpy(colors[i].name, PanelText<64>(ready[i].name).s, sizeof colors[i].name);
    }
    const std::uint32_t before = *color;
    std::uint32_t now = before;
    const PanelId name(id);
    ImGui::PushID(name.s);
    if (picked.id != ImGui::GetID("") || ((picked.color ^ now) & kAll)) {
        const ImVec4 c = ImGui::ColorConvertU32ToFloat4(now);
        picked = {ImGui::GetID(""), now, {c.x, c.y, c.z}};
    }
    const auto take = [&] {
        for (float& c : picked.rgb) c = c >= 0 && c <= 1 ? c : c > 1 ? 1.0f : 0.0f;
        now = (before & ~kAll) | (ImGui::ColorConvertFloat4ToU32(ImVec4(picked.rgb[0], picked.rgb[1], picked.rgb[2], 1)) & kAll);
        picked.color = now;
    };
    const float font = ImGui::GetFontSize(), column = ImGui::GetCursorPosX() + ColumnAt(ImGui::GetContentRegionAvail().x);
    const auto next = [&] {                      // map, numbers and ready colors stand below each other in the column of the sliders
        ImGui::SetCursorPosX(column);
        ImGui::SetNextItemWidth(std::max(font * 10, std::min(ImGui::GetContentRegionAvail().x, font * 16)));
    };
    const bool locked = Locked(usable);
    const auto dim = [&](float width = FLT_MAX) {        // ImGui draws colors as bright as ever while they cannot be clicked. width: only the right end
        ImVec4 dark = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
        dark.w = 1 - ImGui::GetStyle().DisabledAlpha;
        const ImVec2 from = ImGui::GetItemRectMin(), to = ImGui::GetItemRectMax();
        if (locked) ImGui::GetWindowDrawList()->AddRectFilled({std::max(from.x, to.x - width), from.y}, to, ImGui::ColorConvertFloat4ToU32(dark));
    };
    ImGui::AlignTextToFramePadding();
    Name(l.label);
    ImGui::SameLine();
    ImGui::BeginDisabled(!usable);
    next();
    if (ImGui::ColorPicker3("##map", picked.rgb, ImGuiColorEditFlags_PickerHueBar | ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoInputs |
                                                     ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_NoAlpha)) take();
    dim();
    next();
    if (ImGui::ColorEdit3("##numbers", picked.rgb, ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_NoPicker |
                                                       ImGuiColorEditFlags_NoOptions)) take();
    dim(ImGui::GetFrameHeight());                // the color itself, behind the numbers
    for (int i = 0; i < readyCount; ++i) {
        if (i) SameLineIfFits(font * 1.5f);
        else ImGui::SetCursorPosX(column);
        ImGui::PushID(i);
        const ImVec4 c = ImGui::ColorConvertU32ToFloat4(colors[i].color | ~kAll);
        if (ImGui::ColorButton("##ready", c, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(font * 1.5f, font * 1.5f))) {
            picked.rgb[0] = c.x, picked.rgb[1] = c.y, picked.rgb[2] = c.z;
            take();
        }
        dim();
        if (*colors[i].name && ImGui::IsItemHovered()) Tip(colors[i].name);
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    ImGui::PopID();
    if (now == before || locked) return false;
    *color = now;
    return true;
}

void DrawPanel(SharedMod& m, Setting& s) {
    if (!s.panel || !CanAsk(m) || gPanel.mod) return;
    if (s.panelError)
        return Text(kOrange, T("This part of the mod's settings stopped with an error. Restart the game to see it again.",
                               "この MOD の設定のこの部分は、エラーで止まりました。ゲームを起動し直すと、また出ます。"));
    static Ui ui;
    static void (*draw)(const Ui&);
    // made anew each time: a mod could write into it
    ui = {sizeof(Ui), Ja(), ImGui::GetFontSize(), 0, UiText, UiNote, UiWarn, UiHelp, UiTip, UiHeading, UiRule, UiGap, UiSameLine, UiSameLineIfFits, UiBoxWidth,
          UiTextWidth, UiRoom, UiRow, UiCheck, UiCheckAll, UiPick, UiChoice, UiButton, UiSmallButton, UiSlider, UiInput, UiColorRow, UiFold, UiTree, UiScroll,
          UiIndent, UiId, UiNumber, UiGrey, UiEnd};
    draw = s.panel;
    ImGuiWindow* const window = ImGui::GetCurrentWindow();
    const ImVec1 offset = window->DC.GroupOffset;
    ImGui::BeginGroup();                         // gives the cursor, the line and the indent back
    window->DC.GroupOffset = offset;             // SameLine(x) counts from the edge of the page here too, so the sliders stand in one column
    ImGuiErrorRecoveryState before;
    ImGui::ErrorRecoveryStoreState(&before);
    const int wraps = window->DC.TextWrapPosStack.Size;
    gPanel.mod = &m;
    gPanel.thread = GetCurrentThreadId();
    gPanel.count = 0;
    const bool good = Asked(m, s, [] { draw(ui); });
    if (good) while (gPanel.count) UiEnd();
    gPanel.mod = nullptr;
    // after a crash ImGui closes what is open: it can have come from the middle of one of the functions above
    ImGui::ErrorRecoveryTryToRecoverState(&before);
    while (window->DC.TextWrapPosStack.Size > wraps) ImGui::PopTextWrapPos();
    ImGui::GetCurrentContext()->NextItemData.ClearFlags();
    ImGui::EndGroup();
}

// ---------- font and size ----------
// The file stays mapped: ImGui draws the letters from it when they are needed for the first time.
bool AddFont(const wchar_t* folder, const wchar_t* name, unsigned face) {
    wchar_t path[MAX_PATH];
    if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%ls\\Fonts\\%ls", folder, name) < 0) return false;
    const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    const HANDLE map = GetFileSizeEx(file, &size) && size.QuadPart > 0x10000 && size.QuadPart < 0x10000000 ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    auto* data = map ? static_cast<const unsigned char*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0)) : nullptr;
    if (map) CloseHandle(map);
    CloseHandle(file);
    if (!data) return false;
    const bool collection = !std::memcmp(data, "ttcf", 4);
    if (!collection || data[8] || data[9] || data[10] || data[11] <= face) { UnmapViewOfFile(data); return false; }
    ImFontConfig c;
    c.FontDataOwnedByAtlas = false;
    c.FontNo = face;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), static_cast<int>(size.QuadPart), 0, &c) != nullptr;
}

void SetSize(float unit) {
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    style.WindowRounding = 6;
    style.ChildRounding = style.FrameRounding = style.GrabRounding = style.PopupRounding = 4;
    style.WindowPadding = ImVec2(10, 10);
    style.FramePadding = ImVec2(6, 4);
    style.ItemSpacing = ImVec2(8, 6);
    style.DisabledAlpha = 0.45f;
    style.FrameBorderSize = 1;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.10f, 0.11f, 0.13f, 0.95f);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.13f, 0.14f, 0.17f, 0.98f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.20f, 0.22f, 0.26f, 1);
    style.Colors[ImGuiCol_Border] = ImVec4(0.38f, 0.40f, 0.45f, 0.6f);
    style.ScaleAllSizes(unit);
    style._MainScale = std::max(style._MainScale, 1.0f);       // cut to a whole number it is the width of the lines of the window's X
    for (float* line : {&style.WindowBorderSize, &style.ChildBorderSize, &style.PopupBorderSize, &style.FrameBorderSize}) *line = std::max(*line, 1.0f);
    style.FontSizeBase = std::round(20 * unit);          // line height; the letters themselves are about 15 high
    ImGui::GetStyle() = style;
}

}  // namespace

void StartPages() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.ConfigFlags = ImGuiConfigFlags_NoMouseCursorChange;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.ConfigErrorRecoveryEnableAssert = io.ConfigErrorRecoveryEnableTooltip = false;       // small mistakes are repaired silently
    io.ConfigDebugHighlightIdConflicts = false;
    io.BackendPlatformName = "lwy";
    wchar_t windows[MAX_PATH] = L"";
    const UINT n = GetWindowsDirectoryW(windows, MAX_PATH);
    if (n && n < MAX_PATH)
        gJapaneseFont = AddFont(windows, L"YuGothM.ttc", 1) || AddFont(windows, L"YuGothM.ttc", 0) || AddFont(windows, L"meiryo.ttc", 2) || AddFont(windows, L"meiryo.ttc", 0) ||
                        AddFont(windows, L"msgothic.ttc", 2) || AddFont(windows, L"msgothic.ttc", 0);
    if (!gJapaneseFont) {
        io.Fonts->AddFontDefaultVector();
        TellLanguage(false);
        Log("menu: no Japanese font of Windows was found; the menu is in English");
    }
}

void BuildFrame(float width, float height) {
    ImGuiIO& io = ImGui::GetIO();
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    const float passed = gLastTime ? static_cast<float>(now.QuadPart - gLastTime) / static_cast<float>(frequency.QuadPart) : 0;
    gLastTime = now.QuadPart;
    io.DeltaTime = passed > 0.0001f ? std::min(passed, 0.1f) : 0.0001f;
    io.DisplaySize = ImVec2(width, height);
    const bool open = MenuOpen();
    io.MouseDrawCursor = open;
    if (open) Input(io, width, height);
    static ImVec2 size;
    if (size.x != width || size.y != height) {
        size = ImVec2(width, height);
        gPlace = true;
        SetSize(gUnit = std::clamp(height / 1080, 0.6f, 4.0f) * MenuOptions().scale);
    }
    const bool typing = io.WantTextInput;
    ImGui::NewFrame();
    Overlays(width, height);
    bool close = false;
    if (open) {
        // Esc first leaves the text field or the question for a key
        gWaitingSeen = false;
        const bool waited = gText || gKey;
        // As the key of the menu it is only looked at in MenuTick: seen in two places, one press would close the menu and open it again.
        close = !MenuWindow(io) || ((MenuOptions().key & 0xFF) != VK_ESCAPE && !typing && !gKey && ImGui::IsKeyPressed(ImGuiKey_Escape, false));
        if (waited && !gWaitingSeen) {           // another page, or its part was folded
            FinishText();
            gKey = nullptr;
        }
        if (gTouched && (!ImGui::IsAnyItemActive() || Seconds() - gTold > 0.2)) Tell();
    }
    NoticeWindow(io);
    ImGui::Render();
    if (close) CloseMenu("window");
}

void MenuWasClosed() {
    FinishText();
    gKey = nullptr;
    gResetOf = nullptr;
    Tell();
    gFresh = true;
}
bool TypingText() { return gText || ImGui::GetIO().WantTextInput; }
void KeyTick() {
    if (gTaken && (!(GetAsyncKeyState(gTaken) & 0x8000) || Seconds() - gTakenAt > kHeldAtMost)) gTaken = 0;
    KeyWaits(gKey || gTaken);
}

}  // namespace lwy::menu
