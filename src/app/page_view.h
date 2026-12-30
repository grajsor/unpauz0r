#pragma once

#include "app/main_layout.h"
#include "app/output_picker.h"
#include "app/view_model.h"
#include "ui/controls.h"
#include "ui/scroll_bar.h"

#include <windows.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace gz {

struct PageContent {
    std::wstring name;
    HICON icon = nullptr;
    PageHead head;
    GamePage page;
    MonitorOptions monitors;
    std::wstring screenNote;
    std::vector<std::pair<std::wstring, std::wstring>> about;
    bool canRemove = false;
    std::wstring otherPicture{};
    OutputOptions outputs{};
};

// The right side of the main window. What is pressed there goes to the parent as WM_COMMAND, with
// the ids of control_ids.h. Scrolls if there is not enough room.
class PageView {
public:
    bool create(HWND parent);
    HWND window() const { return window_; }

    void show(PageContent content);
    void showNone(const EmptyPage& page);
    void refreshTips() { tips_.refresh(); }
    // When kOutput comes.
    const OutputId& chosenOutput() const { return chosenOutput_; }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    HWND add(const wchar_t* className, const wchar_t* text, DWORD style, int id);
    void updateTiles();
    void updateSound();
    void updateHead();
    void layout();
    void paint(HDC dc);
    void scrollTo(int offset);
    void bringIntoView(HWND control);
    HWND headButton() const;

    HWND window_ = nullptr;
    ScrollBar bar_;
    Tips tips_;
    bool hasGame_ = false;
    PageContent content_;
    PageLayout layout_;
    int offset_ = 0;
    int wheel_ = 0;

    OutputPicker picker_;
    OutputId chosenOutput_{};
    std::map<PageItem, HWND> items_;
    HWND state_ = nullptr;
    HWND start_ = nullptr;
    HWND mute_ = nullptr;
    HWND runAsAdmin_ = nullptr;
    HWND useMoved_ = nullptr;
    HWND chooseFile_ = nullptr;
    std::map<PageItem, HWND> titles_;
    std::vector<std::pair<HWND, HWND>> about_;
    HWND none_ = nullptr;
    HWND sentence_ = nullptr;
    HWND hint_ = nullptr;
    HWND find_ = nullptr;
    std::vector<HWND> tiles_;
};

}  // namespace gz
