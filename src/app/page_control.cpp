#include "app/page_control.h"

#include "app/choose_file.h"
#include "app/control_ids.h"
#include "app/cover_window.h"
#include "app/game_actions.h"
#include "app/shell.h"
#include "core/data_file.h"
#include "core/game_finder.h"
#include "core/secret.h"
#include "ui/picture.h"
#include "ui/theme.h"

#include <algorithm>
#include <format>
#include <utility>
#include <vector>

namespace gz {
namespace {

// Så länge får ett spel masa sig fram innan det går att starta igen.
constexpr ULONGLONG kStartLimit = 20000;

}  // namespace

PageControl::PageControl(Store& store, const std::filesystem::path& dataDir, std::string coverSite,
                         SettingsControl& settings, PageHost host)
    : store_(store),
      pictures_(picturesIn(dataDir)),
      coverSite_(std::move(coverSite)),
      settings_(settings),
      host_(std::move(host)) {}

bool PageControl::create(HWND window) {
    window_ = window;
    return view_.create(window);
}

void PageControl::show(const GameRow& game) {
    shown_ = game;
    logSelection();
    update();
}

void PageControl::showNone(const EmptyPage& page) {
    shown_.reset();
    logSelection();
    view_.showNone(page);
}

bool PageControl::command(int id) {
    switch (id) {
        case kMute:
            if (shown_) {
                host_.toggleMute(shown_->exePath);
            }
            return true;
        case kOpenFolder:
            openFolder();
            return true;
        case kBorderless:
        case kKeepAbove:
        case kLockMouse:
        case kKeepRunning:
        case kController:
        case kHelper:
            onOption(id);
            return true;
        case kSoundScreen:
            chooseSound(SoundFrom::Screen);
            return true;
        case kSoundDefault:
            chooseSound(SoundFrom::WindowsDefault);
            return true;
        case kOutput:
            chooseSound(SoundFrom::Fixed);
            return true;
        case kFix:
            fix();
            return true;
        case kUseAnyway:
            useAnyway();
            return true;
        case kAccept:
            if (acceptAntiCheat()) {
                change(L"anti-cheat accepted",
                       [](GameProfile& game) { game.options.antiCheatAccepted = true; });
            }
            return true;
        case kRunAsAdmin:
            host_.runAsAdmin();
            return true;
        case kStart:
            startShown();
            return true;
        case kRemove:
            removeSaved();
            return true;
        case kUseMoved:
            if (shown_ && head_.button == PageButton::UseMoved) {
                moveShown(factsOf(*shown_).movedTo);
            }
            return true;
        case kChooseGameFile:
            chooseGameFile();
            return true;
        case kChoosePicture:
            chooseOwnPicture();
            return true;
        case kFindCover:
            findCover();
            return true;
        case kGamePicture:
            if (shown_) {
                // From the cover of Steam to the icon, or else back to what the game has by itself.
                onPicture(dropPicture(store_, shown_->exePath, pictures_, shown_->picture.empty()),
                          L"change");
            }
            return true;
        case kClearMonitor:
            chooseMonitor(0);
            return true;
    }
    if (id < kTile) {
        return false;
    }
    chooseMonitor(static_cast<size_t>(id - kTile) + 1);
    return true;
}

GameFacts PageControl::factsOf(const GameRow& row) const {
    const ScanResult* const scan = host_.scan();
    GameFacts facts;
    if (scan != nullptr) {
        if (const auto known = scan->facts.find(row.exePath); known != scan->facts.end()) {
            facts = known->second;
        }
    }
    facts.scaled = scaled_.contains(row.exePath);
    facts.starting = isStarting(row.exePath);
    return facts;
}

bool PageControl::isStarting(const std::wstring& exePath) const {
    const auto started = starting_.find(exePath);
    return started != starting_.end() && GetTickCount64() - started->second < kStartLimit;
}

void PageControl::scanned() {
    std::erase_if(starting_, [scan = host_.scan()](const auto& game) {
        return findRunning(scan->games, game.first) != nullptr;
    });
}

void PageControl::setScaled(const std::wstring& exePath, bool scaled) {
    if (scaled) {
        scaled_.insert(exePath);
    } else {
        scaled_.erase(exePath);
    }
}

// En fråga ger tid att hinna välja ett annat spel, och det gällde den för fan inte.
bool PageControl::isStillShown(const std::wstring& exePath) const {
    return shown_ && shown_->exePath == exePath;
}

void PageControl::update() {
    const ScanResult* const scan = host_.scan();
    if (shown_->running) {
        starting_.erase(shown_->exePath);
    }
    const GameStatus* const status = shown_->running ? host_.statusOf(shown_->exePath) : nullptr;
    const GameFacts facts = factsOf(*shown_);
    const std::vector<SoundOutput>* const outputs = host_.outputs();
    page_ = gamePage(*shown_, status, facts, defaultOutputLabel(outputs));
    // Not that of this one, so that the list stays in order while the user goes through it.
    std::vector<GameProfile> others = store_.games();
    std::erase_if(others, [&](const GameProfile& game) { return sameGame(game.exePath, shown_->exePath); });
    outputs_ = outputOptions(outputs, others, shown_->output);
    head_ = pageHead(*shown_, status, facts);
    monitors_ = monitorOptions(scan != nullptr ? &scan->monitors : nullptr, shown_->monitor);
    const bool gone = scan != nullptr && shown_->monitor && monitors_.selected != 0 &&
                      !monitors_.options[monitors_.selected].bounds;
    const int size = Theme::px(48, GetDpiForWindow(window_));
    view_.show({.name = shown_->name,
                .icon = icons_ != nullptr ? icons_->get(shown_->exePath, size, pictureOf(*shown_))
                                          : nullptr,
                .head = head_,
                .page = page_,
                .monitors = monitors_,
                .screenNote = gone ? screenLabel(*shown_->monitor) + L" is not connected"
                                   : std::wstring(),
                .about = gameDetails(*shown_, facts),
                .canRemove = shown_->saved,
                .otherPicture = otherPicture(*shown_, facts),
                .outputs = outputs_});
}

void PageControl::change(const std::wstring& what,
                        const std::function<void(GameProfile&)>& change) {
    if (!shown_) {
        return;
    }
    const std::wstring path = shown_->exePath;
    const bool done = changeGame(store_, *shown_, change);
    log::write(done ? log::Level::Info : log::Level::Error, "user", [&] {
        return std::format(L"change for \"{}\", {}: {}", path, what, done ? L"saved" : L"failed");
    });
    if (done) {
        host_.gamesChanged();
        host_.scanAgain();
    }
    host_.refresh();  // Gick det åt helvete kommer det gamla valet tillbaka.
    if (!done) {
        showError(L"The change was not saved.", path);
    }
}

void PageControl::onOption(int id) {
    if (!shown_) {
        return;
    }
    struct Choice {
        int id;
        const OptionRow GamePage::*row;
        bool GameOptions::*option;
        const wchar_t* name;
    };
    static constexpr Choice kChoices[] = {
        {kBorderless, &GamePage::borderless, &GameOptions::borderless, L"borderless"},
        {kKeepAbove, &GamePage::keepAbove, &GameOptions::keepAbove, L"keep above"},
        {kLockMouse, &GamePage::lockMouse, &GameOptions::lockMouse, L"lock mouse"},
        {kKeepRunning, &GamePage::keepRunning, &GameOptions::keepRunning, L"keep running"},
        {kController, &GamePage::controller, &GameOptions::controller, L"controller"},
        {kHelper, &GamePage::helper, &GameOptions::helper, L"helper"},
    };
    const Choice& choice = *std::ranges::find(kChoices, id, &Choice::id);
    const bool on = !(page_.*choice.row).checked;
    // Rutorna kryssar inte i sig själva, de lata jävlarna. They show what is saved.
    const bool accepted = id == kKeepRunning && on && !page_.antiCheatNote.empty() &&
                          !shown_->options.antiCheatAccepted;
    if (accepted && !acceptAntiCheat()) {
        return;
    }
    if (id == kHelper && on && !acceptHelper()) {
        return;
    }
    if (id == kBorderless && on) {
        host_.askAboutScaling(shown_->exePath);
    }
    change(std::format(L"{} {}", choice.name, on ? L"on" : L"off"), [&](GameProfile& game) {
        game.options.*choice.option = on;
        if (accepted) {
            game.options.antiCheatAccepted = true;
        }
    });
}

bool PageControl::acceptAntiCheat() {
    const std::wstring path = shown_ ? shown_->exePath : std::wstring();
    const bool yes = shown_ && host_.ask(antiCheatCard(shown_->name)) == IDYES;
    return yes && isStillShown(path);
}

bool PageControl::acceptHelper() {
    const std::wstring path = shown_ ? shown_->exePath : std::wstring();
    const ScanResult* const scan = host_.scan();
    std::optional<std::wstring> antiCheat;
    if (scan != nullptr) {
        if (const auto known = scan->facts.find(path); known != scan->facts.end()) {
            antiCheat = known->second.antiCheat;
        }
    }
    const bool yes = shown_ && host_.ask(helperCard(shown_->name, antiCheat)) == IDYES;
    return yes && isStillShown(path);
}

void PageControl::chooseMonitor(size_t option) {
    if (!shown_ || option >= monitors_.options.size() || option == monitors_.selected) {
        return;
    }
    const std::optional<MonitorId> chosen = monitors_.options[option].id;
    scaled_.erase(shown_->exePath);  // Known again once the game is on that screen.
    change(describe(chosen), [&](GameProfile& game) { game.monitor = chosen; });
}

void PageControl::chooseSound(SoundFrom from) {
    if (!shown_) {
        return;
    }
    if (from != SoundFrom::Fixed) {
        if (soundFrom(shown_->options, shown_->output) != from) {
            change(from == SoundFrom::Screen ? L"sound from its screen" : L"sound from the Windows default",
                   [from](GameProfile& game) { setSound(game, from); });
        }
        return;
    }
    const OutputId output = view_.chosenOutput();
    if (shown_->output == output) {
        return;
    }
    change(L"sound always from " + outputLabel(output),
           [&](GameProfile& game) { setSound(game, SoundFrom::Fixed, output); });
}

DWORD PageControl::start(const std::wstring& exePath) {
    const ScanResult* const scan = host_.scan();
    SteamLookup steam;
    if (scan != nullptr) {
        if (const auto known = scan->facts.find(exePath); known != scan->facts.end()) {
            steam = known->second.steam;
        }
    }
    const DWORD error = starter_.start(exePath, steam);
    log::write(error == 0 ? log::Level::Info : log::Level::Warning, "user", [&] {
        return std::format(L"start \"{}\"{}: {}", exePath,
                           steam.match == SteamMatch::Found ? L" through Steam" : L"",
                           error == 0 ? L"asked for" : log::errorText(error));
    });
    if (error == 0) {
        starting_[exePath] = GetTickCount64();
    }
    return error;
}

void PageControl::startShown() {
    if (!shown_ || head_.button != PageButton::Start) {
        return;
    }
    if (const DWORD error = start(shown_->exePath); error != 0) {
        host_.ask(startErrorCard(shown_->name, error));
        return;
    }
    host_.refresh();
}

void PageControl::openFolder() {
    if (!shown_) {
        return;
    }
    const std::wstring path = shown_->exePath;
    if (const HRESULT result = showInExplorer(path); FAILED(result)) {
        log::warning("window", [&] {
            return L"the folder of a game could not be opened: " +
                   log::errorText(static_cast<DWORD>(result));
        });
        host_.ask(messageCard(L"the folder could not be opened", L"Maybe the game is no longer there:\n" + path));
    }
}

void PageControl::fix() {
    if (!shown_) {
        return;
    }
    const std::wstring path = shown_->exePath;
    const ActionResult result = fixScaling(store_, *shown_, flags_);
    if (result == ActionResult::Done) {
        scaled_.erase(path);
    }
    host_.gamesChanged();
    host_.refresh();
    if (result == ActionResult::NotSaved) {
        showError(L"The scaling was not changed.", path);
    } else if (result == ActionResult::FlagFailed) {
        host_.ask(messageCard(L"the scaling was not changed",
                        L"Windows did not allow it. You can do it yourself: open the properties of the "
                        L"game's exe, then Compatibility, Change high DPI settings, and override the "
                        L"scaling with \"Application\"."));
    }
}

void PageControl::useAnyway() {
    change(L"scaling accepted", [](GameProfile& game) { game.options.scalingAccepted = true; });
}

void PageControl::removeSaved() {
    if (!shown_ || !shown_->saved) {
        return;
    }
    const std::wstring path = shown_->exePath;
    const std::optional<MonitorId> chosen = shown_->monitor;
    const bool done = removeGame(store_, path, flags_, pictures_) != ActionResult::NotSaved;
    log::write(done ? log::Level::Info : log::Level::Error, "user", [&] {
        return std::format(L"remove \"{}\" with {}: {}", path, describe(chosen),
                           done ? L"done" : L"failed");
    });
    if (!done) {
        showError(L"The game was not removed.", path);
        return;
    }
    host_.gamesChanged();
    host_.scanAgain();
    host_.refresh();
}

void PageControl::moveShown(const std::wstring& to) {
    if (!shown_ || !shown_->saved || to.empty()) {
        return;
    }
    const std::wstring path = shown_->exePath;
    const ActionResult result = moveGame(store_, path, to, flags_);
    const bool done = result != ActionResult::NotSaved;
    log::write(done ? log::Level::Info : log::Level::Error, "user", [&] {
        return std::format(L"\"{}\" is \"{}\" now: {}", path, to, done ? L"done" : L"failed");
    });
    if (!done) {
        const bool isListed = findGame(store_.games(), to) != nullptr;
        showError(isListed ? L"This file is that of another game in your list."
                           : L"The change was not saved.",
                  to);
        return;
    }
    host_.select(to);
    host_.gamesChanged();
    host_.scanAgain();
    host_.refresh();
}

void PageControl::chooseGameFile() {
    if (!shown_ || head_.button != PageButton::ChooseFile) {
        return;
    }
    const std::wstring path = shown_->exePath;
    const std::vector<std::wstring>& folders = store_.settings().gamesFolders;
    const std::vector<std::wstring> chosen =
        chooseFile(window_, FileKind::Program, folders.empty() ? L"" : folders.front());
    if (!chosen.empty() && isStillShown(path)) {
        moveShown(realExe(chosen.front()));
    }
}

std::wstring PageControl::pictureOf(const GameRow& game) const {
    if (const std::filesystem::path own = pictureFile(pictures_, game.picture); !own.empty()) {
        return own.native();
    }
    return game.picture == kIconOnly ? std::wstring() : factsOf(game).cover;
}

void PageControl::chooseOwnPicture() {
    if (!shown_ || !shown_->saved) {
        return;
    }
    const std::wstring path = shown_->exePath;
    const std::vector<std::wstring> chosen = chooseFile(
        window_, FileKind::Picture, std::filesystem::path(path).parent_path().native());
    if (chosen.empty()) {
        return;
    }
    if (const std::optional<int> index = chooseIcon(chosen.front())) {
        onPicture(choosePicture(store_, path, pictures_, chosen.front(), *index), L"choose");
    }
}

std::optional<int> PageControl::chooseIcon(const std::wstring& file) {
    const std::vector<int> sizes = iconSizes(file);
    if (sizes.size() < 2) {
        return 0;
    }
    constexpr int kFirst = 200;
    constexpr size_t kMost = 24;  // Fler får för fan inte plats i fönstret.
    const int size = Theme::px(48, GetDpiForWindow(window_));
    Card card = iconCard(sizes.size(), kMost);
    for (size_t i = 0; i < std::min(sizes.size(), kMost); ++i) {
        const int index = static_cast<int>(i);
        if (const HICON icon = iconFromProgram(file, size, index)) {
            card.pictures.push_back({kFirst + index, icon, std::format(L"{} × {}", sizes[i], sizes[i])});
        }
    }
    card.defaultId = card.pictures.empty() ? card.cancelId : card.pictures.front().id;
    const int answer = host_.ask(card);
    for (const CardPicture& picture : card.pictures) {
        DestroyIcon(picture.icon);
    }
    return answer >= kFirst ? std::optional(answer - kFirst) : std::nullopt;
}

void PageControl::onPicture(bool done, const wchar_t* what) {
    log::write(done ? log::Level::Info : log::Level::Warning, "user",
               [&] { return std::format(L"{} a picture: {}", what, done ? L"done" : L"failed"); });
    host_.refresh();
    if (!done) {
        host_.ask(messageCard(L"The picture was not changed",
                        L"unpauz0r can use png, jpg, bmp and gif, and the icons of ico and exe files."));
    }
}

void PageControl::findCover() {
    if (!shown_ || !shown_->saved) {
        return;
    }
    const std::wstring path = shown_->exePath;
    const std::wstring name = shown_->name;
    const int left = host_.left();
    std::optional<std::string> key = unprotect(store_.settings().coversKey);
    std::wstring note;
    while (true) {
        if (!key) {
            key = askForCoverKey(window_, left, coverSite_, note, [this] { settings_.openCoverSite(window_); });
            if (!key) {
                return;
            }
            settings_.setCoversKey(window_, toWide(*key));
        }
        const CoverChoice choice = chooseCover(window_, left, coverSite_, *key, name);
        if (choice.isKeyBad) {
            key.reset();
            note = L"the site does not accept your key any more";
            continue;
        }
        if (!choice.bytes.empty()) {
            const bool done = chooseCover(store_, path, pictures_, choice.bytes);
            log::write(done ? log::Level::Info : log::Level::Warning, "user",
                       [&] { return std::format(L"found a cover: {}", done ? L"done" : L"failed"); });
            host_.refresh();
            if (!done) {
                host_.ask(messageCard(L"The picture was not changed", L"This cover cannot be read or saved. Try another one."));
            }
        }
        return;
    }
}

void PageControl::logSelection() {
    const ScanResult* const scan = host_.scan();
    selectionLog_.write(log::Level::Info, "user", [&]() -> std::wstring {
        if (!shown_) {
            return L"nothing is selected";
        }
        const std::optional<MonitorId>& chosen = shown_->monitor;
        return std::format(L"selected \"{}\": {}, {}, engine {}, {}{}", shown_->exePath,
                           shown_->running ? L"running" : L"not running",
                           shown_->saved ? L"saved" : L"not saved", engineLabel(shown_->engine),
                           describe(chosen),
                           !chosen           ? L""
                           : scan == nullptr ? L", not known yet if connected"
                                             : L", " + describeConnection(scan->monitors, *chosen));
    });
}

void PageControl::showError(const std::wstring& what, std::wstring_view exePath) {
    host_.ask(messageCard(L"not saved", what + L"\n\n" + saveError(store_, exePath)));
}

}  // namespace gz
