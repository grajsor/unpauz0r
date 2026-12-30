#include "app/output_picker.h"

#include "ui/controls.h"
#include "ui/paint.h"
#include "ui/theme.h"

#include <windowsx.h>

#include <algorithm>
#include <array>

namespace gz {

void OutputPicker::create(HWND combo) {
    window_ = combo;
    styleCombo(combo, Color::Panel);
    setName(combo, L"sound output");
}

bool OutputPicker::isOpen() const { return ComboBox_GetDroppedState(window_) != FALSE; }

bool OutputPicker::isArrowDown() {
    return std::ranges::any_of(std::array{VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT},
                               [](int arrow) { return GetKeyState(arrow) < 0; });
}

void OutputPicker::open(bool passing) {
    if (passing) {
        return;  // Den som bara går förbi ska för fan inte bli indragen i listan.
    }
    SetFocus(window_);
    ComboBox_ShowDropdown(window_, TRUE);
}

void OutputPicker::show(const OutputOptions& options) {
    next_ = options;
    if (!isOpen()) {
        fill();
    }
}

void OutputPicker::fill() {
    if (next_.options != shown_.options || ComboBox_GetCount(window_) == 0) {
        ComboBox_ResetContent(window_);
        const UINT dpi = GetDpiForWindow(window_);
        int widest = 0;
        for (const OutputOptions::Option& option : next_.options) {
            ComboBox_AddString(window_, option.label.c_str());
            widest = std::max<int>(widest,
                                   textSize(option.label, theme().font(FontRole::Body, dpi)).cx);
        }
        SendMessageW(window_, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(widest + Theme::px(40, dpi)), 0);
    }
    shown_ = next_;
    setComboLine(window_, shown_.top > 0 && shown_.top < shown_.options.size()
                              ? static_cast<int>(shown_.top)
                              : -1);
    setComboHint(window_, shown_.known ? L"pick an output" : L"looking for outputs…");
    const int selected = shown_.selected ? static_cast<int>(*shown_.selected) : -1;
    if (ComboBox_GetCurSel(window_) != selected) {
        ComboBox_SetCurSel(window_, selected);
    }
}

std::optional<OutputId> OutputPicker::answer(int code) {
    if (code == CBN_SELENDOK) {
        confirmed_ = true;  // Its CBN_CLOSEUP or CBN_SELCHANGE comes after it.
        return std::nullopt;
    }
    if (code == CBN_SELENDCANCEL) {
        confirmed_ = false;
        return std::nullopt;
    }
    if (code != CBN_CLOSEUP && (code != CBN_SELCHANGE || isOpen())) {
        return std::nullopt;
    }
    const int chosen = ComboBox_GetCurSel(window_);
    const bool isPicked =
        confirmed_ && chosen >= 0 && chosen < static_cast<int>(shown_.options.size());
    confirmed_ = false;  // So that a second message about the same choice is not another one.
    if (!isPicked) {
        // Ångrat sig. Då ska det gamla stå där igen, inte det man råkade bläddra förbi.
        if (code == CBN_CLOSEUP) {
            fill();
        }
        return std::nullopt;
    }
    // Som den stod när användaren tittade på den, vad fan som än har kopplats in sedan dess.
    return shown_.options[static_cast<size_t>(chosen)].id;
}

}  // namespace gz
