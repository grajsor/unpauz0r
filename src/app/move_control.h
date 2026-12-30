#pragma once

#include "app/mass_move.h"
#include "app/view_model.h"
#include "core/game_path.h"
#include "core/monitors.h"
#include "core/sound.h"
#include "core/store.h"

#include <windows.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace gz {

// What the page `monitors` shows. All of its words.
struct MovePage {
    struct Tile {
        std::wstring name;
        std::wstring detail;
        bool chosen = false;
        bool dashed = false;
        bool warn = false;
        std::optional<RECT> bounds{};  // Of a connected screen.

        bool operator==(const Tile& other) const;
    };
    struct Row {
        std::wstring exePath;
        std::wstring name;
        std::wstring detail;

        bool operator==(const Row&) const = default;
    };

    std::vector<Tile> from;
    std::vector<Tile> to;

    FillChoice fill = FillChoice::Keep;
    std::wstring fillKeepNote;
    std::wstring fillNote;

    SoundChoice::Kind sound = SoundChoice::Kind::Keep;
    std::wstring soundKeepNote;
    std::wstring soundScreenNote;
    bool soundScreenWarns = false;
    bool canUseScreen = true;
    std::wstring soundDefaultNote;
    std::wstring soundNote;
    OutputOptions outputs;

    std::wstring title;
    std::vector<Row> rows;
    std::wstring empty;  // In place of the rows.
    std::wstring button;
    bool canMove = false;
    std::wstring swap;
    bool canSwap = false;
    std::wstring swapNote;
    std::wstring done;  // With Undo beside it. Empty if there is nothing to undo.

    bool operator==(const MovePage&) const = default;
};

struct MoveHost {
    std::function<const std::vector<Monitor>*()> monitors;     // Null while it is not known yet.
    std::function<const std::vector<SoundOutput>*()> outputs;  // The same.
    std::function<void(const std::vector<GameChange>&)> changed;  // They are saved.
    std::function<void(const std::wstring& heading, const std::wstring& text)> tell;
};

// Games that were moved and fill their screen wait for an answer about scaling on their own page. The
// window does not go there by itself, also not for a question from before.
void stayOnPage(const std::vector<GameChange>& changes, std::set<std::wstring, PathLess>& quiet,
                std::set<std::wstring, PathLess>& askAbout);

// The choices on the page `monitors`, and what comes of them. Without a window.
class MoveControl {
public:
    MoveControl(Store& store, MoveHost host) : store_(store), host_(std::move(host)) {}

    // From what is there now. A choice that is gone since is put right.
    MovePage page();

    void chooseSource(size_t tile);
    void chooseTarget(size_t tile);
    void chooseFill(FillChoice fill);
    void chooseSound(SoundChoice::Kind kind);
    void chooseOutput(const OutputId& output);

    void move();
    void swap();
    void undo();

private:
    // Null if Windows cannot tell which screens there are. Then nothing is called gone, and nothing moves.
    const std::vector<Monitor>* screens() const;
    void settle(const std::vector<Monitor>& screens);
    void setSource(const MoveSource& source);
    Move chosen() const;
    std::wstring labelOf(const std::optional<MonitorId>& id) const;
    // Why no game would play on the target. Empty if they would, or if it is not known.
    std::wstring silence() const;
    void writeSound(MovePage& page, const std::vector<GameProfile>& games) const;
    void writeRows(MovePage& page, const std::vector<GameChange>& changes) const;
    bool save(const std::vector<GameChange>& changes, const std::wstring& what);

    Store& store_;
    MoveHost host_;
    std::vector<MoveSource> sources_;  // Of now.
    std::optional<MoveSource> source_;
    std::optional<MonitorId> target_;
    FillChoice fill_ = FillChoice::Keep;
    bool fillIsOwn_ = false;  // Chosen by the user, so another source does not change it.
    SoundChoice sound_;
    std::vector<GameChange> done_;
    std::wstring doneText_;
};

}  // namespace gz
