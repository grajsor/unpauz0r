#pragma once

#include "ui/controls.h"
#include "ui/theme.h"

#include <windows.h>

#include <optional>

namespace gz {

// One of the pages of a window, which fills the area it is given. Derive from it, make the controls in
// build() and say where they go in arrange().
class View {
public:
    virtual ~View() = default;
    View(const View&) = delete;
    View& operator=(const View&) = delete;

    // Hidden at first.
    bool create(HWND parent, int id);
    HWND window() const { return window_; }
    void show(bool visible);
    // Before Windows gets a key that was pressed in it. True if it is done with.
    virtual bool key(const MSG&) { return false; }
    // Of the tooltips: the colors or the DPI have changed.
    virtual void refreshTips() {}

protected:
    View() = default;

    UINT dpi() const { return GetDpiForWindow(window_); }
    int px(int size) const { return Theme::px(size, dpi()); }
    // For cards and the dialogs of Windows, which belong to the whole window.
    HWND root() const { return GetAncestor(window_, GA_ROOT); }
    HWND add(const wchar_t* className, const wchar_t* text, DWORD style, int id);
    HWND item(int id) const { return GetDlgItem(window_, id); }
    void place(int id, const RECT& area) const { place(item(id), area); }
    void place(HWND control, const RECT& area) const;  // In arrange(), all at once after it.
    void layout();

    virtual void build() = 0;
    virtual void arrange(SIZE client) = 0;
    // From a control. `code` is BN_CLICKED for a button.
    virtual void command(int id, int code) = 0;
    virtual void paint(HDC) const {}
    virtual void message(UINT, WPARAM, LPARAM) {}
    virtual void shown() {}

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    HWND window_ = nullptr;
    Mover* mover_ = nullptr;  // While it arranges.
};

}  // namespace gz
