#pragma once

#include "app/game_starter.h"
#include "app/icons.h"
#include "app/page_view.h"
#include "app/scanner.h"
#include "app/settings_control.h"
#include "app/view_model.h"
#include "core/game_path.h"
#include "core/log.h"
#include "core/scaling.h"
#include "core/store.h"
#include "ui/card.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace gz {

struct PageHost {
    std::function<const ScanResult*()> scan;  // The last one, or null.
    std::function<const GameStatus*(std::wstring_view exePath)> statusOf;  // Null if there is none.
    std::function<const std::vector<SoundOutput>*()> outputs;  // Null while it is not known yet.
    std::function<int(const Card&)> ask;
    std::function<int()> left;
    std::function<void()> gamesChanged;
    std::function<void()> scanAgain;
    std::function<void()> refresh;
    std::function<void(const std::wstring& exePath)> select;
    std::function<void(const std::wstring& exePath)> askAboutScaling;
    std::function<void(const std::wstring& exePath)> toggleMute;
    std::function<void()> runAsAdmin;
};

// The game on the right side of the window, and all that the user does to it there. `store` belongs to
// the thread of the window.
class PageControl {
public:
    PageControl(Store& store, const std::filesystem::path& dataDir, std::string coverSite,
                SettingsControl& settings, PageHost host);

    bool create(HWND window);
    void setIcons(Icons* icons) { icons_ = icons; }
    HWND window() const { return view_.window(); }
    void refreshTips() { view_.refreshTips(); }

    void show(const GameRow& game);
    void showNone(const EmptyPage& page);
    const std::optional<GameRow>& shown() const { return shown_; }
    // A button of the page was pressed. False if it is not one of them.
    bool command(int id);

    GameFacts factsOf(const GameRow& game) const;
    std::wstring pictureOf(const GameRow& game) const;
    DWORD start(const std::wstring& exePath);  // Returns 0 or a Windows error.
    bool isStarting(const std::wstring& exePath) const;
    void scanned();
    void setScaled(const std::wstring& exePath, bool scaled);

    void fix();
    void useAnyway();

private:
    void update();
    // Changes the shown game and tells the keeper. `what` is for the log.
    void change(const std::wstring& what, const std::function<void(GameProfile&)>& change);
    void onOption(int id);
    bool acceptAntiCheat();
    bool acceptHelper();
    bool isStillShown(const std::wstring& exePath) const;
    void chooseMonitor(size_t option);
    void chooseSound(SoundFrom from);
    void startShown();
    void openFolder();
    void removeSaved();
    void moveShown(const std::wstring& to);
    void chooseGameFile();
    void chooseOwnPicture();
    std::optional<int> chooseIcon(const std::wstring& file);
    void findCover();
    void onPicture(bool done, const wchar_t* what);
    void logSelection();
    void showError(const std::wstring& what, std::wstring_view exePath);

    Store& store_;
    const std::filesystem::path pictures_;
    const std::string coverSite_;
    SettingsControl& settings_;
    const PageHost host_;
    HWND window_ = nullptr;
    Icons* icons_ = nullptr;
    PageView view_;
    CompatFlags flags_;
    GameStarter starter_{std::make_unique<Steam>(steamFolder())};
    std::map<std::wstring, ULONGLONG, PathLess> starting_;
    std::set<std::wstring, PathLess> scaled_;
    std::optional<GameRow> shown_;  // All actions are about it.
    GamePage page_;
    PageHead head_;
    MonitorOptions monitors_;
    OutputOptions outputs_;
    log::OnChange selectionLog_;
};

}  // namespace gz
