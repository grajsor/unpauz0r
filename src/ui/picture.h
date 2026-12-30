#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Pictures of games from files. None of these waits for anything but the disk, and all can be used on any
// thread. An icon belongs to the caller.
namespace gz {

// From a png, jpg, gif or bmp. The upper part of one that is higher than wide, as covers have their title
// there, and the middle of a wide one. Null if it cannot be read.
HICON iconFromPicture(const std::wstring& file, int size);

// An icon of an exe or an ico, at first the first one. One that is much smaller than `size` is enlarged by whole pixels,
// so that it stays sharp. Null if there is none.
HICON iconFromProgram(const std::wstring& file, int size, int index = 0);

// How many pixels wide each of its icons is at most, in their order. Empty for any other file.
std::vector<int> iconSizes(const std::wstring& file);

// The same for what comes from the internet: only a png or jpg of a usual size.
HICON iconFromBytes(const std::string& bytes, int size);
bool saveAsPicture(const std::string& bytes, const std::wstring& to);

// Writes any of these files as a square png of at most 512 pixels. `index` is for one with icons.
bool copyAsPicture(const std::wstring& from, const std::wstring& to, int index = 0);

}  // namespace gz
