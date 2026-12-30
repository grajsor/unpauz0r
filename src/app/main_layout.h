#pragma once

#include "app/view_model.h"

#include <windows.h>

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

// Where everything in the main window goes, decided without a window. Sizes are for 96 DPI and from
// our design guide; what comes out is in pixels.
namespace gz {

constexpr SIZE kInitialSize{1000, 660};
constexpr SIZE kMinimumSize{860, 560};

struct MainLayout {
    RECT header{};
    RECT filter{};
    RECT list{};
    RECT splitter{};
    RECT page{};
    RECT content{};
    RECT statusLine{};
};
// `listWidth` is what the user has chosen, at 96 DPI, or 0. What comes out is never too narrow or too
// wide for the window.
MainLayout layoutMain(SIZE client, UINT dpi, int listWidth = 0);
int listWidthAt(int x, SIZE client, UINT dpi);

enum class PageItem {
    Icon,
    Name,
    Line,
    Button,
    QuestionCard,
    QuestionHead,
    QuestionText,
    UseAnyway,
    Fix,  // In the question, or below the note of Fill.
    ScreenCard,
    Screens,
    ScreenNote,
    SoundCard,
    SoundScreen,
    SoundScreenNote,
    SoundDefault,
    SoundDefaultNote,
    SoundFixed,
    Output,
    SoundNote,
    OnCard,
    Fill,
    FillNote,
    Mouse,
    MouseNote,
    Above,
    AboveNote,
    OtherCard,
    Keep,
    KeepNote,
    AntiCheatNote,
    ReadMore,
    Controller,
    ControllerNote,
    Helper,
    HelperNote,
    AboutCard,
    ChoosePicture,
    FindCover,
    GamePicture,
    OpenFolder,
    Remove,
    About = 100,
    AboutValue = 200,
};

// What the layout needs to know besides the options. The widths are in pixels, as they depend on words.
struct PageTexts {
    std::wstring screenNote;
    int buttonWidth = 0;
    int useAnywayWidth = 0;
    int fixWidth = 0;
    int choosePictureWidth = 0;         // 0 for a game that is not in the list.
    int findCoverWidth = 0;
    int gamePictureWidth = 0;           // 0 if it has none of the user's own.
    int openFolderWidth = 0;
    int removeWidth = 0;
    std::array<int, 3> soundWidths{};   // Of the choices where the sound plays, from the top.
    std::vector<RECT> screens{};
    std::vector<std::wstring> about{};
};

struct ScreenTiles {
    std::vector<RECT> screens;
    RECT none{};
};
// From the top of that area on. The monitors get no higher than `highest`.
ScreenTiles layoutScreens(const std::vector<RECT>& bounds, const RECT& area, UINT dpi, int highest);

struct PageLayout {
    std::map<PageItem, RECT> items;
    ScreenTiles screens;
    int height = 0;
};

// The page of a game, from its own top left corner. `textHeight` is for small text that wraps at a
// width.
PageLayout layoutPage(const GamePage& page, const PageTexts& texts, int width, UINT dpi,
                      const std::function<int(const std::wstring& text, int width)>& textHeight);

// The height of the head of a card, with the line below it.
constexpr int kCardHead = 29;

}  // namespace gz
