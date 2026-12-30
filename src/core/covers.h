#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What unpauz0r asks steamgriddb.com, and what it makes of the answers. Its description of the API:
// https://www.steamgriddb.com/api/v2
namespace gz {

struct CoverGame {
    int64_t id = 0;
    std::wstring name;

    bool operator==(const CoverGame&) const = default;
};

struct Cover {
    std::string url;
    std::string thumb;
    std::wstring author;

    bool operator==(const Cover&) const = default;
};

struct CoverList {
    std::vector<Cover> covers;
    int total = 0;  // Of the game, also those that are not in this answer.
};

constexpr int kCoversAtOnce = 48;  // In one answer. The site gives at most 50.

// The address of the site. For a test another one on this PC, if `wanted` is such.
std::string coverSite(bool isTest, const std::string& wanted);

std::string coverGamesPath(const std::wstring& name);
std::string coversPath(int64_t game, int page);  // From 0. Only square ones that do not move.

// Without what is around it. Empty if it cannot be a key.
std::string coverKeyFrom(const std::wstring& pasted);

// Empty if it is not such an answer. What is damaged in it is left out.
std::optional<std::vector<CoverGame>> coverGamesFrom(const std::string& answer);
// Only with pictures that are where isCoverUrl() allows it.
std::optional<CoverList> coversFrom(const std::string& answer, const std::string& site);

// Whether this address is one of the site, and encrypted. An answer must not lead anywhere else.
// `site` is allowed too, for tests.
bool isCoverUrl(std::string_view url, std::string_view site);

}  // namespace gz
