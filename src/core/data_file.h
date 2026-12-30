#pragma once

#include <filesystem>
#include <optional>
#include <string>

// Files in the data folder: read and written whole, and never lost half-way.
namespace gz {

enum class FileStatus { Ok, Missing, Unreadable };

FileStatus readDataFile(const std::filesystem::path& path, std::string& bytes);

// Either replaces the whole file or leaves the old one as it was. With `known`, the old one must
// still hold that. Creates the folder if needed.
bool writeDataFile(const std::filesystem::path& path, const std::string& bytes,
                   const std::optional<std::string>* known = nullptr);

// Renames a damaged file to `<file>.corrupt-<UTC time>`, without replacing an earlier one.
bool setAside(const std::filesystem::path& path);

// False if the text has a surrogate without its other half. Windows allows that in file names,
// but UTF-8 cannot hold it.
bool isValidUtf16(const std::wstring& text);

// Lone surrogates become U+FFFD.
std::string toUtf8(const std::wstring& text);
std::wstring toWide(const std::string& text);

}  // namespace gz
