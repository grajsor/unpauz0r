#pragma once

// Between unpauz0r and its helper in a game. The messages are registered under these names.
namespace gz::helper {

// Posted, as the helper is loaded with it. wParam is a handle to unpauz0r, for the game to use, and
// lParam whether the game is to believe that it is in front.
inline constexpr wchar_t kStart[] = L"gamez0r.helper.start";
// Sent. wParam is whether the game is to believe that it is in front.
inline constexpr wchar_t kBelieve[] = L"gamez0r.helper.believe";
inline constexpr wchar_t kStop[] = L"gamez0r.helper.stop";

// Of the window, while the helper works. Bit 0 is always set. The others are for the functions of
// kFunctions that the game uses.
inline constexpr wchar_t kProperty[] = L"gamez0r.helper";
inline constexpr const char* kFunctions[] = {"GetForegroundWindow", "GetActiveWindow", "GetFocus",
                                             "ClipCursor", "SetCursorPos"};

}  // namespace gz::helper
