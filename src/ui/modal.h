#pragma once

#include "ui/theme.h"

#include <windows.h>

#include <optional>
#include <string>

namespace gz {

// A small window below the title bar of its owner, which cannot be used meanwhile. Derive from it, make
// the controls in build() and say where they go in arrange().
class Modal {
public:
    virtual ~Modal() = default;
    Modal(const Modal&) = delete;
    Modal& operator=(const Modal&) = delete;

protected:
    struct Place {
        // Where it begins in the client area of the owner, else it is in the middle.
        std::optional<int> left{};
        bool byItself = false;
    };

    Modal() = default;
    // Shows it, and waits for close(). If it cannot be made, cancel() is called at once.
    void run(HWND owner, const std::wstring& title, const Place& place);
    void close() { isClosed_ = true; }

    HWND window() const { return window_; }
    UINT dpi() const { return GetDpiForWindow(window_); }
    HWND add(const wchar_t* className, const std::wstring& text, DWORD style, int id);
    HWND item(int id) const { return GetDlgItem(window_, id); }
    void place(int id, int x, int y, int width, int height) const;
    // Also makes it the button for Enter, if it is one, which SetFocus() alone does not.
    void giveKeysTo(int id) const {
        SendMessageW(window_, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(id)), TRUE);
    }

    virtual void build() = 0;
    // Puts all in its place, and returns the size of the window.
    virtual SIZE arrange(UINT dpi) = 0;
    virtual void command(int id, int code) = 0;
    virtual void message(UINT, WPARAM, LPARAM) {}
    // Escape, or the owner goes. Has to call close().
    virtual void cancel() = 0;
    virtual int defaultButton() const = 0;  // Enter.
    virtual HWND first() const = 0;

private:
    friend void modalsThemeChanged();
    friend void closeModals(HWND owner);
    static INT_PTR CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    INT_PTR handle(UINT message, WPARAM wParam, LPARAM lParam);
    void moveIntoPlace();

    static thread_local Modal* newest_;
    HWND owner_ = nullptr;
    HWND window_ = nullptr;
    Place place_;
    bool isClosed_ = false;
    Modal* outer_ = nullptr;  // The one that was open before.
};

// For all that are open on this thread: the colors have changed.
void modalsThemeChanged();

// Cancels the one that is open for `owner`, if any.
void closeModals(HWND owner);

}  // namespace gz
