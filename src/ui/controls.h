#pragma once

#include "ui/theme.h"

#include <windows.h>

#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>

// Controls of Windows, painted as section 6 of the guide says. They keep their class, their messages
// and what a screen reader hears. Each gets its font from here, also when the DPI changes.
namespace gz {

enum class ButtonKind {
    Normal,
    Small,  // 11 px, for what is less important.
    Primary,  // What the user most likely wants now: with a line in the accent color.
};

// `surface` is what the control lies on.
void styleButton(HWND button, ButtonKind kind, Color surface);
void styleCheck(HWND button, Color surface);
// For BS_AUTORADIOBUTTON. The focus alone does not choose it.
void styleRadio(HWND button, Color surface);
// Tab gets to the chosen one of a group, or to the first that can be chosen if that one is disabled.
// Windows would skip the whole group then. After each change of what is chosen or enabled.
void keepReachable(std::span<const HWND> radios);
// `hint` shows while the field is empty, and is its name.
void styleEdit(HWND edit, const std::wstring& hint, Color surface);
// It has to have CBS_DROPDOWNLIST, CBS_OWNERDRAWFIXED and CBS_HASSTRINGS.
void styleCombo(HWND combo, Color surface);
// Shows while nothing is chosen.
void setComboHint(HWND combo, const std::wstring& hint);
// Draws a line above this row of the open list. -1 for none.
void setComboLine(HWND combo, int above);
// A button with two lines, of which one of several is chosen.
void styleTile(HWND button, Color surface);
// `dashed` is for the one that stands for none of the others. With `warn` its second line is a warning.
void setTile(HWND button, const std::wstring& name, const std::wstring& detail, bool chosen,
             bool dashed = false, bool warn = false);
// A button with a picture of `size` pixels at 96 DPI and a small line below. The icon has to stay.
void stylePicture(HWND button, HICON icon, int size, Color surface);
void setPicture(HWND button, HICON icon, const std::wstring& text);
// A button in the title bar for one of the pages. The chosen one looks like a part of its page.
void styleTab(HWND button);
void setChosen(HWND tab, bool chosen);
void styleText(HWND label, FontRole font, Color text, Color surface);
// In place of IsDialogMessage, for a window with pages in it. True if the key is done with. Windows
// would tell the window instead of the page when Enter presses a button, and take a letter alone for
// an access key.
bool dialogKey(HWND window, MSG& message);
void setTextColor(HWND label, Color text);
std::wstring textOf(HWND control);
// Nothing is painted if it has that text already.
void setText(HWND control, const std::wstring& text);

// What a screen reader calls it, if that is not its text.
void setName(HWND control, const std::wstring& name);

// Call it first for each message of a window that has such controls, as some ask their parent how to
// be painted. If there is a result, the message is done with.
std::optional<LRESULT> answerControl(UINT message, WPARAM wParam, LPARAM lParam);

// What a list box gets from answerControl() to paint one of its rows: lParam is a DRAWITEMSTRUCT. And
// what each control gets from themeChanged().
UINT reflectedDraw();
UINT changedMessage();

void themeChanged(HWND root);

// Texts that show when the pointer rests on a control, such as one that does not fit. A label needs
// SS_NOTIFY for it.
class Tips {
public:
    Tips() = default;
    ~Tips();
    Tips(const Tips&) = delete;
    Tips& operator=(const Tips&) = delete;

    void create(HWND owner);
    void set(HWND control, const std::wstring& text);
    void remove(HWND control);  // Before it is destroyed.
    // In the colors and for the DPI of now.
    void refresh();

private:
    HWND window_ = nullptr;
    std::map<HWND, std::wstring> texts_;
};

// Moves many controls of one window at once, which is much faster than one after another. They move
// when it ends.
class Mover {
public:
    explicit Mover(int count) : all_(BeginDeferWindowPos(count)) {}
    ~Mover();
    Mover(const Mover&) = delete;
    Mover& operator=(const Mover&) = delete;

    void move(HWND control, const RECT& area, UINT flags = 0);

private:
    HDWP all_;
};

}  // namespace gz
