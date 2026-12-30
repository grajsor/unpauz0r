#include "app/settings_view.h"

#include "app/control_ids.h"
#include "app/main_layout.h"
#include "app/resource.h"
#include "ui/controls.h"
#include "ui/paint.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <iterator>

namespace gz {
namespace {

struct Box {
    int id;
    const wchar_t* text;
    SettingId setting;
    bool SettingsPage::*checked;
    int note;
    const wchar_t* hint;
};
static_assert(IDC_START > kTile + 100, "a key for one page must never reach another one");
constexpr Box kBoxes[] = {
    {IDC_START, L"start with Windows", SettingId::StartWithWindows,
     &SettingsPage::startWithWindows, IDC_START_NOTE,
     L"in the tray, so your games are looked after from the start"},
    {IDC_TO_TRAY, L"close to the tray", SettingId::CloseToTray, &SettingsPage::closeToTray,
     IDC_TRAY_NOTE, L"× hides the window, and unpauz0r goes on"},
    {IDC_ADMIN, L"run as administrator", SettingId::RunAsAdmin, &SettingsPage::runAsAdmin,
     IDC_ADMIN_NOTE, L""},
};

struct Field {
    ShortcutId shortcut;
    const wchar_t* label;
    int id;
    int clear;
    std::wstring SettingsPage::*text;
};
constexpr Field kFields[] = {
    {ShortcutId::Borderless, L"borderless", IDC_SHORTCUT, IDC_CLEAR, &SettingsPage::shortcut},
    {ShortcutId::Mute, L"mute", IDC_MUTE_SHORTCUT, IDC_MUTE_CLEAR, &SettingsPage::muteShortcut},
};

constexpr std::pair<ThemeChoice, const wchar_t*> kThemes[] = {
    {ThemeChoice::Dark, L"dark"}, {ThemeChoice::Light, L"light"}, {ThemeChoice::AsWindows, L"as Windows"}};

constexpr std::pair<LauncherButtons, const wchar_t*> kLauncherButtons[] = {
    {LauncherButtons::Select, L"hold Select"},
    {LauncherButtons::Start, L"hold Start"},
    {LauncherButtons::StartAndSelect, L"hold Start + Select"}};

enum Label {
    kStartCard = IDC_SETTINGS_TEXT,
    kKeyboardCard,
    kLookCard,
    kAppCard,
    kFirstField,
    kSecondField,
    kLauncherCard,
    kLauncherLabel,
    kLauncherScreenLabel,
    kCoversCard,
    kCoversLabel,
};

constexpr wchar_t kHiddenKey[] = L"0123456789abcdef";

bool isDown(int key) {
    return (GetKeyState(key) & 0x8000) != 0;
}

UINT modifiersDown() {
    return (isDown(VK_CONTROL) ? MOD_CONTROL : 0u) | (isDown(VK_MENU) ? MOD_ALT : 0u) |
           (isDown(VK_SHIFT) ? MOD_SHIFT : 0u) |
           (isDown(VK_LWIN) || isDown(VK_RWIN) ? MOD_WIN : 0u);
}

// Keys that keep what they do everywhere: to go on, to leave the field, or to close the window.
bool isForWindow(WPARAM key, UINT modifiers) {
    return ((key == VK_TAB || key == VK_ESCAPE || key == VK_RETURN) &&
            (modifiers & ~MOD_SHIFT) == 0) ||
           (key == VK_F4 && modifiers == MOD_ALT);
}

bool isModifier(WPARAM key) {
    return key == VK_CONTROL || key == VK_MENU || key == VK_SHIFT || key == VK_LWIN ||
           key == VK_RWIN;
}

}  // namespace

void SettingsView::build() {
    const auto label = [this](int id, const wchar_t* text, Color color, Color surface) {
        add(WC_STATICW, text, SS_NOPREFIX, id);
        styleText(item(id), FontRole::Body, color, surface);
    };
    const auto note = [this](int id) {
        add(WC_STATICW, L"", SS_NOPREFIX, id);
        styleText(item(id), FontRole::Small, Color::Dim, Color::Panel);
    };
    label(kStartCard, L"start", Color::Fg, Color::Bar);
    for (const Box& box : kBoxes) {
        add(WC_BUTTONW, box.text, WS_TABSTOP | BS_CHECKBOX, box.id);
        styleCheck(item(box.id), Color::Panel);
        note(box.note);
        SetWindowTextW(item(box.note), box.hint);
    }
    label(kAppCard, L"unpauz0r", Color::Fg, Color::Bar);
    add(WC_BUTTONW, L"Open Log Folder", WS_TABSTOP | BS_PUSHBUTTON, IDC_OPEN_LOG);
    add(WC_BUTTONW, L"Quit unpauz0r", WS_TABSTOP | BS_PUSHBUTTON, IDC_QUIT);
    note(IDC_QUIT_NOTE);
    SetWindowTextW(item(IDC_QUIT_NOTE), L"quitting gives running games their window back");
    label(kCoversCard, L"covers", Color::Fg, Color::Bar);
    label(kCoversLabel, L"key", Color::Dim, Color::Panel);
    add(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, IDC_COVERS_KEY);
    styleEdit(item(IDC_COVERS_KEY), L"none", Color::Panel);
    setName(item(IDC_COVERS_KEY), L"key for steamgriddb.com");
    add(WC_BUTTONW, L"Clear", WS_TABSTOP | BS_PUSHBUTTON, IDC_COVERS_CLEAR);
    setName(item(IDC_COVERS_CLEAR), L"clear the key for steamgriddb.com");
    add(WC_BUTTONW, L"Open the Site", WS_TABSTOP | BS_PUSHBUTTON, IDC_COVERS_SITE);
    for (const int id : {IDC_OPEN_LOG, IDC_QUIT, IDC_COVERS_CLEAR, IDC_COVERS_SITE}) {
        styleButton(item(id), ButtonKind::Normal, Color::Panel);
    }
    note(IDC_COVERS_NOTE);
    SetWindowTextW(item(IDC_COVERS_NOTE), L"for Find Cover… on the page of a game · stored encrypted\n"
                                          L"only then does unpauz0r go online, to steamgriddb.com");
    label(kKeyboardCard, L"keyboard", Color::Fg, Color::Bar);
    for (size_t i = 0; i < std::size(kFields); ++i) {
        const Field& field = kFields[i];
        label(kFirstField + static_cast<int>(i), field.label, Color::Dim, Color::Panel);
        add(WC_EDITW, L"", WS_TABSTOP | ES_READONLY, field.id);
        styleEdit(item(field.id), L"", Color::Panel);
        SetWindowSubclass(item(field.id), fieldProc, static_cast<UINT_PTR>(field.shortcut),
                          reinterpret_cast<DWORD_PTR>(this));
        add(WC_BUTTONW, L"Clear", WS_TABSTOP | BS_PUSHBUTTON, field.clear);
        styleButton(item(field.clear), ButtonKind::Normal, Color::Panel);
        setName(item(field.id), std::wstring(L"keys for ") + field.label);
        setName(item(field.clear), std::wstring(L"clear the keys for ") + field.label);
    }
    note(IDC_SHORTCUT_NOTE);
    label(kLauncherCard, L"launcher", Color::Fg, Color::Bar);
    add(WC_BUTTONW, L"games on the TV, with a controller", WS_TABSTOP | BS_CHECKBOX, IDC_LAUNCHER_ON);
    styleCheck(item(IDC_LAUNCHER_ON), Color::Panel);
    label(kLauncherLabel, L"open launcher", Color::Dim, Color::Panel);
    add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
        IDC_LAUNCHER);
    styleCombo(item(IDC_LAUNCHER), Color::Panel);
    setName(item(IDC_LAUNCHER), L"open launcher");
    for (const auto& [buttons, name] : kLauncherButtons) {
        ComboBox_AddString(item(IDC_LAUNCHER), name);
    }
    label(kLauncherScreenLabel, L"screen", Color::Dim, Color::Panel);
    add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
        IDC_LAUNCHER_SCREEN);
    styleCombo(item(IDC_LAUNCHER_SCREEN), Color::Panel);
    setName(item(IDC_LAUNCHER_SCREEN), L"screen of the launcher");
    note(IDC_LAUNCHER_NOTE);
    label(kLookCard, L"appearance", Color::Fg, Color::Bar);
    for (size_t i = 0; i < std::size(kThemes); ++i) {
        const int id = IDC_THEME + static_cast<int>(i);
        add(WC_BUTTONW, kThemes[i].second, WS_TABSTOP | BS_PUSHBUTTON, id);
        styleTile(item(id), Color::Panel);
    }
}

void SettingsView::arrange(SIZE client) {
    const bool wide = client.cx >= px(1300);
    const int margin = px(wide ? 22 : 16);
    const int gap = px(wide ? 14 : 12);
    const int columns = wide ? 3 : 2;
    const int width = (client.cx - 2 * margin - (columns - 1) * gap) / columns;
    const int top = px(wide ? 20 : 14);
    int left = margin;
    int inner = 0;
    int innerRight = 0;
    int y = top;
    size_t card = 0;
    const auto column = [&](int index) {
        left = margin + index * (width + gap);
        inner = left + px(14);
        innerRight = left + width - px(14);
        y = top;
    };
    const auto begin = [&](int title) {
        cards_[card] = {left, y, left + width, y};
        place(title, {inner, y + px(6), innerRight, y + px(25)});
        y += px(1 + kCardHead + 12);
    };
    const auto end = [&] {
        y += px(12);
        cards_[card++].bottom = y;
        y += gap;
    };
    const auto note = [&](int id, int x, int leastLines) {
        const int height =
            std::max(leastLines * theme().lineHeight(FontRole::Small, dpi()),
                     textHeight(textOf(item(id)), theme().font(FontRole::Small, dpi()), innerRight - x));
        place(id, {x, y, innerRight, y + height});
        y += height;
    };

    column(0);
    begin(kStartCard);
    for (const Box& box : kBoxes) {
        place(box.id, {inner - px(3), y, innerRight, y + px(22)});
        y += px(22);
        note(box.note, inner + px(22), 1);
        y += box.note == IDC_ADMIN_NOTE ? 0 : px(10);
    }
    end();
    begin(kAppCard);
    place(IDC_OPEN_LOG, {inner, y, inner + px(148), y + px(28)});
    place(IDC_QUIT, {inner + px(156), y, inner + px(156 + 140), y + px(28)});
    y += px(28 + 8);
    note(IDC_QUIT_NOTE, inner, 1);
    end();
    begin(kCoversCard);
    const int site = px(130);
    const int clearKey = px(76);
    const int keyEdge = inner + px(53);
    const int keyWidth = std::min<int>(px(193), innerRight - keyEdge - site - clearKey - px(16));
    place(kCoversLabel, {inner, y + px(5), keyEdge - px(8), y + px(23)});
    place(IDC_COVERS_KEY, {keyEdge, y, keyEdge + keyWidth, y + px(28)});
    const int clearEdge = keyEdge + keyWidth + px(8);
    place(IDC_COVERS_CLEAR, {clearEdge, y, clearEdge + clearKey, y + px(28)});
    place(IDC_COVERS_SITE, {clearEdge + clearKey + px(8), y, clearEdge + clearKey + px(8) + site, y + px(28)});
    y += px(28 + 10);
    note(IDC_COVERS_NOTE, inner, 2);
    end();

    column(1);
    begin(kKeyboardCard);
    const int edge = inner + px(100);
    const int clear = px(76);
    const int field = std::min<int>(px(200), innerRight - edge - clear - px(8));
    for (size_t i = 0; i < std::size(kFields); ++i) {
        const Field& keys = kFields[i];
        place(kFirstField + static_cast<int>(i), {inner, y + px(5), edge - px(8), y + px(23)});
        place(keys.id, {edge, y, edge + field, y + px(28)});
        place(keys.clear, {edge + field + px(8), y, edge + field + px(8) + clear, y + px(28)});
        y += px(28 + 10);
    }
    note(IDC_SHORTCUT_NOTE, inner, 2);  // Så att inget hoppar runt som en jävla idiot medan man provar tangenter.
    end();
    begin(kLauncherCard);
    const int list = inner + px(120);
    const int listRight = std::min<int>(list + px(300), innerRight);
    place(IDC_LAUNCHER_ON, {inner - px(3), y, innerRight, y + px(22)});
    y += px(22 + 10);
    place(kLauncherLabel, {inner, y + px(5), list - px(8), y + px(23)});
    place(IDC_LAUNCHER, {list, y, listRight, y + px(240)});
    y += px(28 + 10);
    place(kLauncherScreenLabel, {inner, y + px(5), list - px(8), y + px(23)});
    place(IDC_LAUNCHER_SCREEN, {list, y, listRight, y + px(240)});
    y += px(28 + 10);
    note(IDC_LAUNCHER_NOTE, inner, 2);
    end();

    if (wide) {
        column(2);
    }
    begin(kLookCard);
    int x = inner;
    for (size_t i = 0; i < std::size(kThemes); ++i) {
        const int button = px(i == 2 ? 106 : 70);
        place(IDC_THEME + static_cast<int>(i), {x, y, x + button, y + px(28)});
        x += button + px(8);
    }
    y += px(28);
    end();
}

void SettingsView::paint(HDC dc) const {
    for (const RECT& card : cards_) {
        cardBox(dc, card, dpi());
    }
}

void SettingsView::refresh() {
    const SettingsPage page = actions_.page();
    const std::wstring notes = textOf(item(IDC_ADMIN_NOTE)) + textOf(item(IDC_SHORTCUT_NOTE)) +
                               textOf(item(IDC_LAUNCHER_NOTE));
    for (const Box& box : kBoxes) {
        CheckDlgButton(window(), box.id, page.*box.checked ? BST_CHECKED : BST_UNCHECKED);
    }
    for (const Field& field : kFields) {
        SetDlgItemTextW(window(), field.id, (page.*field.text).c_str());
    }
    SetDlgItemTextW(window(), IDC_ADMIN_NOTE, page.adminNote.c_str());
    setTextColor(item(IDC_ADMIN_NOTE), colorOf(page.adminTone));
    const bool hasProblem = !problem_.empty();
    const std::wstring note =
        hasProblem ? problem_
        : waiting_ ? L"press the new keys · if nothing happens, another program uses them"
                   : page.shortcutNote;
    SetDlgItemTextW(window(), IDC_SHORTCUT_NOTE, note.c_str());
    setTextColor(item(IDC_SHORTCUT_NOTE),
                 hasProblem ? Color::Warn : waiting_ ? Color::Dim : colorOf(page.shortcutTone));
    for (size_t i = 0; i < std::size(kThemes); ++i) {
        const auto& [choice, name] = kThemes[i];
        const HWND button = item(IDC_THEME + static_cast<int>(i));
        const bool chosen = choice == page.theme;
        setTile(button, name, L"", chosen);
        setText(button, std::wstring(name) + (chosen ? L", chosen" : L""));
    }
    const auto chosen = std::ranges::find(kLauncherButtons, page.launcherButtons,
                                          &std::pair<LauncherButtons, const wchar_t*>::first);
    ComboBox_SetCurSel(item(IDC_LAUNCHER), static_cast<int>(chosen - std::begin(kLauncherButtons)));
    SetDlgItemTextW(window(), IDC_LAUNCHER_NOTE, page.launcherNote.c_str());
    CheckDlgButton(window(), IDC_LAUNCHER_ON, page.launcher ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(item(IDC_LAUNCHER), page.launcher);
    EnableWindow(item(IDC_LAUNCHER_SCREEN), page.launcher);
    // Rör inte fältet medan någon skriver i det.
    if (GetFocus() != item(IDC_COVERS_KEY)) {
        showCoversKey(page.hasCoversKey);
    }
    EnableWindow(item(IDC_COVERS_CLEAR), page.hasCoversKey);
    refreshScreens();
    if (notes != textOf(item(IDC_ADMIN_NOTE)) + textOf(item(IDC_SHORTCUT_NOTE)) +
                     textOf(item(IDC_LAUNCHER_NOTE))) {
        layout();
    }
}

void SettingsView::refreshScreens() {
    MonitorOptions screens = actions_.launcherScreens();
    const HWND list = item(IDC_LAUNCHER_SCREEN);
    if (!std::ranges::equal(screens.options, screens_.options, {}, &MonitorOption::label,
                            &MonitorOption::label)) {
        ComboBox_ResetContent(list);
        for (const MonitorOption& option : screens.options) {
            ComboBox_AddString(list, option.label.c_str());
        }
    }
    screens_ = std::move(screens);
    if (ComboBox_GetCurSel(list) != static_cast<int>(screens_.selected)) {
        ComboBox_SetCurSel(list, static_cast<int>(screens_.selected));
    }
}

void SettingsView::setWaiting(bool waiting) {
    if (waiting_ != waiting) {
        waiting_ = waiting;
        doneKey_ = 0;
        if (waiting) {
            problem_.clear();
        }
        actions_.waitForShortcut(waiting);
        refresh();
    }
}

void SettingsView::setShortcut(ShortcutId id, const Shortcut& shortcut) {
    const ShortcutProblem problem = actions_.setShortcut(root(), id, shortcut);
    problem_ = shortcutMessage(problem, shortcut);
    refresh();
    if (problem == ShortcutProblem::None || problem == ShortcutProblem::TypesCharacter) {
        doneKey_ = shortcut.key;
    }
}

// A field for a shortcut. Shows the keys that are pressed in it instead of typing them.
LRESULT CALLBACK SettingsView::fieldProc(HWND field, UINT message, WPARAM wParam, LPARAM lParam,
                                           UINT_PTR id, DWORD_PTR data) {
    SettingsView& view = *reinterpret_cast<SettingsView*>(data);
    switch (message) {
        case WM_GETDLGCODE:
            if (lParam != 0 && isForWindow(wParam, modifiersDown())) {
                return DLGC_WANTCHARS;
            }
            return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
        case WM_SETFOCUS: {
            const LRESULT result = DefSubclassProc(field, message, wParam, lParam);
            HideCaret(field);
            view.setWaiting(true);
            return result;
        }
        case WM_KILLFOCUS:
            view.setWaiting(false);
            break;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            const UINT modifiers = modifiersDown();
            if (isForWindow(wParam, modifiers)) {
                break;
            }
            // Vad tangenten annars hade skrivit, eller vilken annan jävla kontroll den hade tryckt på.
            MSG typed;
            while (PeekMessageW(&typed, field, WM_CHAR, WM_DEADCHAR, PM_REMOVE) ||
                   PeekMessageW(&typed, field, WM_SYSCHAR, WM_SYSDEADCHAR, PM_REMOVE)) {
            }
            constexpr LPARAM kRepeated = 1 << 30;
            if (!isModifier(wParam) && (lParam & kRepeated) == 0) {
                view.setShortcut(static_cast<ShortcutId>(id), {modifiers, static_cast<UINT>(wParam)});
            }
            return 0;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP:
            // Not before: Windows repeats keys that are held, and Alt with a letter would then press
            // another control.
            if (view.doneKey_ != 0 && !isDown(static_cast<int>(view.doneKey_)) &&
                modifiersDown() == 0) {
                view.leaveField();
            }
            return 0;  // Alt ensamt öppnar fönstrets meny, och det vill ingen jävel.
        case WM_NCDESTROY:
            RemoveWindowSubclass(field, fieldProc, id);
            break;
    }
    return DefSubclassProc(field, message, wParam, lParam);
}

void SettingsView::showCoversKey(bool isThere) {
    setText(item(IDC_COVERS_KEY), isThere ? kHiddenKey : L"");
}

void SettingsView::command(int id, int code) {
    if (id == IDC_COVERS_KEY) {
        if (code == EN_SETFOCUS) {
            showCoversKey(false);  // For a new one. If there is none, the old one stays.
        } else if (code == EN_KILLFOCUS) {
            const std::wstring pasted = textOf(item(id));
            showCoversKey(false);
            if (!pasted.empty()) {
                actions_.setCoversKey(root(), pasted);
            }
            refresh();
        }
        return;
    }
    if (id == IDC_LAUNCHER_SCREEN) {
        const int chosen = ComboBox_GetCurSel(item(id));
        if (code == CBN_SELCHANGE && chosen >= 0 &&
            chosen < static_cast<int>(screens_.options.size())) {
            actions_.setLauncherScreen(root(), screens_.options[chosen].id);
            refresh();
        }
        return;
    }
    if (id == IDC_LAUNCHER) {
        const int chosen = ComboBox_GetCurSel(item(id));
        if (code == CBN_SELCHANGE && chosen >= 0 &&
            chosen < static_cast<int>(std::size(kLauncherButtons))) {
            actions_.setLauncherButtons(root(), kLauncherButtons[chosen].first);
            refresh();
        }
        return;
    }
    if (code != BN_CLICKED) {
        return;
    }
    for (const Field& field : kFields) {
        if (field.clear == id) {
            setShortcut(field.shortcut, {});
            leaveField();
            return;
        }
    }
    if (id == IDC_COVERS_CLEAR) {
        actions_.setCoversKey(root(), {});
        leaveField();
        refresh();
        return;
    }
    if (id == IDC_COVERS_SITE) {
        actions_.openCoverSite(root());
        return;
    }
    if (id == IDC_OPEN_LOG) {
        actions_.openLogFolder(root());
        return;
    }
    if (id == IDC_QUIT) {
        actions_.quit();
        return;
    }
    if (id >= IDC_THEME && id < IDC_THEME + static_cast<int>(std::size(kThemes))) {
        actions_.setTheme(root(), kThemes[id - IDC_THEME].first);
        refresh();
        return;
    }
    const auto box = std::ranges::find(kBoxes, id, &Box::id);
    if (box == std::end(kBoxes) && id != IDC_LAUNCHER_ON) {
        return;
    }
    const SettingId setting = id == IDC_LAUNCHER_ON ? SettingId::Launcher : box->setting;
    const bool on = IsDlgButtonChecked(window(), id) != BST_CHECKED;
    if (actions_.change(root(), setting, on)) {
        refresh();
    } else {
        actions_.quit();
    }
}

void SettingsView::leaveField() const { SetFocus(GetDlgItem(root(), kSettings)); }

bool SettingsView::key(const MSG& message) {
    const bool isInKey = GetFocus() == item(IDC_COVERS_KEY);
    if (isInKey && message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
        SetWindowTextW(item(IDC_COVERS_KEY), L"");
    }
    if ((waiting_ || isInKey) && message.message == WM_KEYDOWN &&
        (message.wParam == VK_ESCAPE || message.wParam == VK_RETURN) && modifiersDown() == 0) {
        leaveField();
        return true;
    }
    return false;
}

void SettingsView::shown() {
    problem_.clear();
    refresh();
}

}  // namespace gz
