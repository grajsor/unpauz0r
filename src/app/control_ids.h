#pragma once

namespace gz {

// Of all that can be pressed in the main window. Not 1 or 2, which IsDialogMessage
// sends for Enter and Esc.
enum ControlId {
    kStatic = 100,
    kList,
    kClearMonitor = 104,
    kBorderless,
    kKeepAbove,
    kLockMouse,
    kKeepRunning,
    kController,
    kFix,
    kUseAnyway,
    kAccept,
    kRunAsAdmin,
    kRemove,
    kSettings,
    kSoundScreen,
    kHelper,
    kStart,
    kFind,
    kMute,
    kFilter = 124,
    kPage,
    kListScroll,
    kPageScroll,
    kGames = 131,
    kOpenFolder,
    kSplitter,
    kAddPage,
    kSettingsPage,
    kUseMoved,
    kChooseGameFile,
    kChoosePicture,
    kGamePicture,
    kFindCover,
    kSoundDefault,
    kSoundFixed,
    kOutput,
    kMonitors,
    kMonitorsPage,
    kBattery,
    kTile = 200,  // The first of the screens. The last ids, as there can be any number.
};

}  // namespace gz
