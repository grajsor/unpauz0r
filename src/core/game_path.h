#pragma once

#include <string>
#include <string_view>

namespace gz {

// Absolute form of an executable path: no `\\?\` prefix on drive and share paths, no `.` or `..`,
// backslashes only. Letter case is kept.
// Limitation: Windows drops a dot at the end of a folder name, and dots and spaces at the end of
// the path. Names that really end so are only possible through `\\?\`; a file in such a folder
// `Foo.` is taken for the one in `Foo`.
std::wstring normalizeExePath(std::wstring_view path);

// Form of an absolute path for file calls: with `\\?\` or `\\?\UNC\`, which lifts the limit of 260
// characters without a registry setting. A path that already has a prefix is left alone. Not for
// storing or showing.
std::wstring extendedPath(std::wstring_view path);

// The path under which Windows runs a file: links are followed, and letter case is as on the disk.
// `path` itself if there is no such file, or it is not on a drive.
std::wstring resolvedPath(const std::wstring& path);

// True if both paths name the same executable. Letter case is ignored.
bool sameGame(std::wstring_view a, std::wstring_view b);

// Whether a file is in a folder or somewhere below it. Letter case is ignored. Never true for a
// whole drive.
bool isInFolder(std::wstring_view file, std::wstring_view folder);

}  // namespace gz
