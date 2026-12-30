#pragma once

#include "app/monitors_layout.h"
#include "app/move_control.h"
#include "app/output_picker.h"
#include "ui/game_list.h"
#include "ui/scroll_bar.h"
#include "ui/view.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace gz {

// The page `monitors`. What it shows and does is up to the MoveControl.
class MonitorsView : public View {
public:
    // `iconOf` is asked for each game that would move.
    MonitorsView(MoveControl& control, std::function<HICON(const std::wstring& exePath)> iconOf)
        : control_(control), iconOf_(std::move(iconOf)), pane_(*this) {}

    void refresh();
    // Where the keyboard goes when the page is shown.
    HWND start() const;
    void refreshTips() override;

private:
    // The left side, which scrolls.
    class Pane : public View {
    public:
        explicit Pane(MonitorsView& page) : page_(page) {}

        void update();  // Shows what the page has now.
        void move(const RECT& area);
        HWND start() const;
        void refreshTips() override { tips_.refresh(); }

    private:
        void build() override;
        void arrange(SIZE client) override;
        void paint(HDC dc) const override;
        void command(int id, int code) override;
        void message(UINT message, WPARAM wParam, LPARAM lParam) override;

        void updateTiles(std::vector<HWND>& tiles, int firstId, HWND after,
                         const std::vector<MovePage::Tile>& wanted);
        void updateChoices();
        void scrollTo(int offset);
        void bringIntoView(HWND control);

        MonitorsView& page_;
        std::vector<HWND> from_;
        std::vector<HWND> to_;
        OutputPicker picker_;
        ScrollBar bar_;
        Tips tips_;
        int offset_ = 0;
        int wheel_ = 0;
    };

    void build() override;
    void arrange(SIZE client) override;
    void paint(HDC dc) const override;
    void command(int id, int code) override;
    void shown() override { refresh(); }
    void updateList();
    void plan(SIZE client);

    MoveControl& control_;
    std::function<HICON(const std::wstring&)> iconOf_;
    Pane pane_;
    GameList list_;
    MovePage page_;
    MonitorsLayout layout_;
    bool isShown_ = false;
};

}  // namespace gz
