#include "core/covers.h"

#include "core/data_file.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace gz {
namespace {

using nlohmann::json;

// Empty if it is not the answer to a question that went well.
std::optional<json> dataOf(const std::string& answer) {
    json document = json::parse(answer, nullptr, false);
    if (!document.is_object()) {
        return std::nullopt;
    }
    // Kopieras aldrig, för det kan vara hur jävla djupt som helst.
    const auto success = document.find("success");
    if (success == document.end() || !success->is_boolean() || !success->get<bool>()) {
        return std::nullopt;
    }
    const auto data = document.find("data");
    return data != document.end() && data->is_array() ? std::optional(std::move(document))
                                                      : std::nullopt;
}

std::string textAt(const json& object, const char* key) {
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

}  // namespace

std::string coverSite(bool isTest, const std::string& wanted) {
    constexpr std::string_view kHere = "http://127.0.0.1:";
    const bool isHere = wanted.size() > kHere.size() && wanted.starts_with(kHere) &&
                        wanted.find_first_not_of("0123456789", kHere.size()) == std::string::npos;
    return isTest && isHere ? wanted : "https://www.steamgriddb.com";
}

std::string coverKeyFrom(const std::wstring& pasted) {
    constexpr wchar_t kAround[] = L" \t\r\n";
    const size_t from = pasted.find_first_not_of(kAround);
    if (from == std::wstring::npos) {
        return {};
    }
    const std::wstring key = pasted.substr(from, pasted.find_last_not_of(kAround) - from + 1);
    const bool isPlain = std::ranges::all_of(key, [](wchar_t c) { return c > L' ' && c <= L'~'; });
    return isPlain ? toUtf8(key) : std::string();
}

std::string coverGamesPath(const std::wstring& name) {
    std::string path = "/api/v2/search/autocomplete/";
    for (const char c : toUtf8(name)) {
        const bool isPlain = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                             c == '-' || c == '_' || c == '.' || c == '~';
        path += isPlain ? std::string(1, c) : std::format("%{:02X}", static_cast<unsigned char>(c));
    }
    return path;
}

std::string coversPath(int64_t game, int page) {
    return std::format("/api/v2/grids/game/{}?dimensions=512x512,1024x1024&mimes=image/png,image/jpeg"
                       "&types=static&nsfw=false&humor=false&limit={}&page={}",
                       game, kCoversAtOnce, page);
}

std::optional<std::vector<CoverGame>> coverGamesFrom(const std::string& answer) {
    const std::optional<json> document = dataOf(answer);
    if (!document) {
        return std::nullopt;
    }
    std::vector<CoverGame> games;
    for (const json& game : document->at("data")) {
        if (!game.is_object()) {
            continue;
        }
        const auto id = game.find("id");
        const std::string name = textAt(game, "name");
        if (id != game.end() && id->is_number_integer() && !name.empty()) {
            games.push_back({id->get<int64_t>(), toWide(name)});
        }
    }
    return games;
}

std::optional<CoverList> coversFrom(const std::string& answer, const std::string& site) {
    const std::optional<json> document = dataOf(answer);
    if (!document) {
        return std::nullopt;
    }
    CoverList list;
    for (const json& cover : document->at("data")) {
        if (!cover.is_object()) {
            continue;
        }
        Cover one{textAt(cover, "url"), textAt(cover, "thumb"), {}};
        if (const auto author = cover.find("author"); author != cover.end() && author->is_object()) {
            one.author = toWide(textAt(*author, "name"));
        }
        if (isCoverUrl(one.url, site) && isCoverUrl(one.thumb, site)) {
            list.covers.push_back(std::move(one));
        }
    }
    const auto total = document->find("total");
    list.total = total != document->end() && total->is_number_integer()
                     ? static_cast<int>(std::clamp<int64_t>(total->get<int64_t>(), 0, 100000))
                     : 0;
    list.total = std::max(list.total, static_cast<int>(list.covers.size()));
    return list;
}

bool isCoverUrl(std::string_view url, std::string_view site) {
    // What programs do not all read alike.
    if (std::ranges::any_of(url, [](char c) { return c <= ' ' || c > '~' || c == '\\' || c == '@'; }) ||
        url.find("/..") != std::string_view::npos) {
        return false;
    }
    if (url.starts_with(site) && url.substr(site.size()).starts_with('/')) {
        return true;
    }
    constexpr std::string_view kEncrypted = "https://";
    if (!url.starts_with(kEncrypted)) {
        return false;
    }
    const std::string_view rest = url.substr(kEncrypted.size());
    const size_t slash = rest.find('/');
    if (slash == std::string_view::npos) {
        return false;
    }
    const std::string_view host = rest.substr(0, slash);
    const bool isPlain = std::ranges::all_of(host, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
               c == '-';
    });
    if (!isPlain || host.starts_with('.')) {
        return false;
    }
    return host == "steamgriddb.com" || host.ends_with(".steamgriddb.com") ||
           (host == "s3.amazonaws.com" && rest.substr(slash).starts_with("/steamgriddb/"));
}

}  // namespace gz
