#pragma once

#include "app/found_list.h"
#include "app/icons.h"
#include "app/view_model.h"
#include "core/game_path.h"
#include "core/monitors.h"
#include "core/steam.h"
#include "core/store.h"
#include "ui/controls.h"
#include "ui/table.h"
#include "ui/view.h"
#include "ui/splitter.h"

#include <windows.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

namespace gz {

struct AddActions {
    std::function<std::vector<GameProfile>()> saved;
    // Looked in at once, besides Steam, GOG and the usual folders on the drives. And the usual ones
    // that the user does not want.
    std::function<FolderList()> folders;
    std::function<const std::vector<Monitor>*()> connected;  // Null while it is not known yet.
    std::function<void(const FolderList&)> rememberFolders;
    // Shows them if they were saved, or else tells the user. Returns which.
    std::function<bool(const std::vector<GameProfile>&)> add;
    std::function<void(int x)> pullEdge;
    std::function<void()> edgePulled;
};

class AddView : public View {
public:
    explicit AddView(AddActions actions);
    ~AddView() override;

    void setRunning(const std::vector<FoundGame>& apps, const std::set<std::wstring, PathLess>& games);
    void setListWidth(int width);
    HWND start() const;
    void refresh();
    bool key(const MSG& message) override;
    void refreshTips() override;

private:
    struct Inbox;

    void build() override;
    void arrange(SIZE client) override;
    void command(int id, int code) override;
    void paint(HDC dc) const override;
    void message(UINT message, WPARAM wParam, LPARAM lParam) override;
    void shown() override;

    void selectGame(const std::wstring& exe);
    void lookEverywhere();
    void look(const std::wstring& place);
    void takeFound();
    void refreshPlaces();
    void refreshSetup();
    void refreshMonitors();
    void toggle(size_t row);
    void addGames();
    void addFolders();
    void removeFolder(size_t index);
    void pickFile();
    void chooseOtherFile();
    std::optional<size_t> selectedRow() const;

    AddActions actions_;
    std::vector<GameProfile> saved_;
    bool started_ = false;
    FoundList list_{{}};
    FolderList folders_{{}, {}};
    NewGameSetup setup_;
    MonitorOptions monitors_;
    std::vector<FoundGame> running_;
    std::set<std::wstring, PathLess> runningGames_;
    std::map<std::wstring, FoundGame, PathLess> facts_;  // Of all that have run so far.
    Steam steam_{steamFolder()};
    std::shared_ptr<Inbox> inbox_;
    std::stop_source stop_;
    std::vector<std::wstring> lookingIn_;
    std::vector<std::wstring> missing_;
    std::wstring filter_;
    std::wstring place_;         // The one that is shown. Empty for everywhere.
    std::vector<size_t> shown_;  // The rows of the table, as in list_, or kHeading.
    static constexpr size_t kHeading = SIZE_MAX;
    int listWidth_ = 0;

    std::optional<Icons> icons_;
    Table places_;
    Table folderTable_;
    Table table_;
    Splitter splitter_;
    Tips tips_;
    int side_ = 0;
    std::vector<RECT> boxes_;
    RECT box_{};
    RECT card_{};
};

}  // namespace gz
