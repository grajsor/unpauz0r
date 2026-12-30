#include <winsock2.h>
#include <ws2tcpip.h>

#include "app/cover_finder.h"
#include "core/covers.h"
#include "core/secret.h"
#include "core/web.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <functional>
#include <string>
#include <thread>

using gz::Cover;
using gz::CoverGame;

namespace {

constexpr char kSite[] = "https://www.steamgriddb.com";

class Server {
public:
    explicit Server(std::string answer)
        : Server([answer = std::move(answer)](const std::string&) { return answer; }) {}
    explicit Server(std::function<std::string(const std::string& request)> answer)
        : answer_(std::move(answer)) {
        WSADATA data{};
        WSAStartup(MAKEWORD(2, 2), &data);
        listener_ = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener_, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
        int size = sizeof(address);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &size);
        url = std::format("http://127.0.0.1:{}", ntohs(address.sin_port));
        listen(listener_, 5);
        thread_ = std::thread([this] {
            while (true) {
                const SOCKET client = accept(listener_, nullptr, nullptr);
                if (client == INVALID_SOCKET) {
                    return;
                }
                std::string got;
                char part[2048];
                while (got.find("\r\n\r\n") == std::string::npos) {
                    const int count = recv(client, part, sizeof(part), 0);
                    if (count <= 0) {
                        break;
                    }
                    got.append(part, static_cast<size_t>(count));
                }
                request = got;
                ++requests;
                const std::string answer = answer_(got);
                send(client, answer.data(), static_cast<int>(answer.size()), 0);
                shutdown(client, SD_SEND);
                closesocket(client);
            }
        });
    }
    ~Server() {
        closesocket(listener_);
        thread_.join();
        WSACleanup();
    }

    std::string url;
    std::string request;  // The last one. Read it after the answer.
    std::atomic<int> requests = 0;

private:
    std::function<std::string(const std::string&)> answer_;
    SOCKET listener_ = INVALID_SOCKET;
    std::thread thread_;
};

std::string answered(const std::string& head, const std::string& body) {
    return std::format("HTTP/1.1 {}\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", head, body.size(), body);
}

}  // namespace

TEST_CASE("covers: what the site is asked") {
    CHECK(gz::coverGamesPath(L"Dome Keeper") == "/api/v2/search/autocomplete/Dome%20Keeper");
    // Nothing in a name can lead elsewhere.
    CHECK(gz::coverGamesPath(L"a/../b?c#d%&\u00e9") ==
          "/api/v2/search/autocomplete/a%2F..%2Fb%3Fc%23d%25%26%C3%A9");
    CHECK(gz::coversPath(42, 1) ==
          "/api/v2/grids/game/42?dimensions=512x512,1024x1024&mimes=image/png,image/jpeg&types=static"
          "&nsfw=false&humor=false&limit=48&page=1");
}

TEST_CASE("covers: the games that the site has found") {
    const auto games = gz::coverGamesFrom(
        R"({"success":true,"data":[{"id":7,"name":"Balatro","types":["steam"],"verified":true},
            {"id":"x","name":"No number"},{"id":8},5,{"id":9,"name":"Caf\u00e9"}]})");
    REQUIRE(games.has_value());
    CHECK(*games == std::vector<CoverGame>{{7, L"Balatro"}, {9, L"Caf\u00e9"}});
    CHECK(gz::coverGamesFrom(R"({"success":true,"data":[]})")->empty());
    for (const char* bad : {"", "<html>", "[]", R"({"success":false,"errors":["x"]})", R"({"success":true})"}) {
        CAPTURE(bad);
        CHECK_FALSE(gz::coverGamesFrom(bad).has_value());
        CHECK_FALSE(gz::coversFrom(bad, kSite).has_value());
    }
}

TEST_CASE("covers: the pictures, and only those of the site") {
    const auto list = gz::coversFrom(
        R"({"success":true,"page":0,"total":70,"limit":48,"data":[
            {"id":1,"url":"https://cdn2.steamgriddb.com/grid/a.png","thumb":"https://cdn2.steamgriddb.com/thumb/a.jpg","author":{"name":"Ann"}},
            {"id":2,"url":"https://cdn2.steamgriddb.com/grid/b.png","thumb":"https://cdn2.steamgriddb.com/thumb/b.jpg"},
            {"id":3,"url":"https://evil.example/c.png","thumb":"https://cdn2.steamgriddb.com/thumb/c.jpg"},
            {"id":4,"url":"https://cdn2.steamgriddb.com/grid/d.png"}]})",
        kSite);
    REQUIRE(list.has_value());
    CHECK(list->total == 70);
    CHECK(list->covers ==
          std::vector<Cover>{{"https://cdn2.steamgriddb.com/grid/a.png", "https://cdn2.steamgriddb.com/thumb/a.jpg", L"Ann"},
                             {"https://cdn2.steamgriddb.com/grid/b.png", "https://cdn2.steamgriddb.com/thumb/b.jpg", L""}});
}

TEST_CASE("covers: which addresses are those of the site") {
    for (const char* good : {"https://cdn2.steamgriddb.com/a.png", "https://steamgriddb.com/a.png",
                             "https://s3.amazonaws.com/steamgriddb/grid/a.png"}) {
        CAPTURE(good);
        CHECK(gz::isCoverUrl(good, kSite));
    }
    for (const char* bad :
         {"", "http://cdn2.steamgriddb.com/a.png", "https://evilsteamgriddb.com/a.png",
          "https://steamgriddb.com.evil.example/a.png", "https://steamgriddb.com@evil.example/a.png",
          "https://evil.example/steamgriddb.com/", "https://cdn2.steamgriddb.com:8080/a.png",
          "https://s3.amazonaws.com/other/a.png", "https://s3.amazonaws.com/steamgriddb/../other/a.png",
          "file:///C:/a.png", "http://127.0.0.1:80/a.png", "https://evil.example\\.steamgriddb.com/a.png"}) {
        CAPTURE(bad);
        CHECK_FALSE(gz::isCoverUrl(bad, kSite));
    }
    // Windows reads an address only up to a zero, and a host only up to these.
    using namespace std::string_view_literals;
    for (const std::string_view bad :
         {"https://evil.example\0.steamgriddb.com/a.png"sv, "https://evil.example?.steamgriddb.com/a.png"sv,
          "https://evil.example#.steamgriddb.com/a.png"sv, "https://cdn2.steamgriddb.com/a\0b"sv,
          "https://evil.example%2f.steamgriddb.com/a.png"sv, "https://.steamgriddb.com/a.png"sv}) {
        CAPTURE(bad);
        CHECK_FALSE(gz::isCoverUrl(bad, kSite));
    }
    CHECK(gz::isCoverUrl("http://127.0.0.1:81/a.png", "http://127.0.0.1:81"));
    CHECK_FALSE(gz::isCoverUrl("http://127.0.0.1:810/a.png", "http://127.0.0.1:81"));
}

TEST_CASE("secret: only this account can read it") {
    const std::string digits = gz::protect("my key");
    CHECK(digits.size() > 40);
    CHECK(digits.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(gz::unprotect(digits) == "my key");
    for (const std::string& bad : {std::string(), std::string("zz"), std::string("abc"), digits.substr(2)}) {
        CAPTURE(bad);
        CHECK(gz::unprotect(bad).value_or("").find("my key") == std::string::npos);
    }
    CHECK_FALSE(gz::unprotect(digits.substr(2)).has_value());
}

TEST_CASE("web: gets an answer, with the key") {
    Server server(answered("200 OK", "hello"));
    const gz::WebAnswer answer = gz::Web().get(server.url + "/a%20b?c=d", "secret", 1000);
    CHECK(answer.error == 0);
    CHECK(answer.status == 200);
    CHECK(answer.bytes == "hello");
    CHECK(server.request.starts_with("GET /a%20b?c=d HTTP/1.1\r\n"));
    CHECK(server.request.find("Authorization: Bearer secret\r\n") != std::string::npos);
    gz::Web().get(server.url + "/", "", 1000);
    CHECK(server.request.find("Authorization") == std::string::npos);
    // It would be a line of its own.
    CHECK(gz::Web().get(server.url + "/", "a\r\nHost: b", 1000).error != 0);
    CHECK(server.requests == 2);
}

TEST_CASE("web: what is wrong is told, and nothing leads elsewhere") {
    std::string gone;
    {
        const Server server("");
        gone = server.url;
    }
    CHECK(gz::Web().get(gone + "/", "k", 1000).error != 0);
    {
        Server server(answered("401 Unauthorized", "{}"));
        const gz::WebAnswer answer = gz::Web().get(server.url + "/", "k", 1000);
        CHECK(answer.error == 0);
        CHECK(answer.status == 401);
    }
    {
        Server other(answered("200 OK", "stolen"));
        Server server(answered("302 Found\r\nLocation: " + other.url + "/", ""));
        CHECK(gz::Web().get(server.url + "/", "k", 1000).status == 302);
        CHECK(other.requests == 0);
    }
    {
        Server server(answered("200 OK", std::string(5000, 'x')));
        const gz::WebAnswer answer = gz::Web().get(server.url + "/", "", 1000);
        CHECK(answer.error != 0);
        CHECK(answer.bytes.empty());
    }
    CHECK(gz::Web().get("http://example.invalid/", "k", 1000).error != 0);
    CHECK(gz::Web().get("ftp://127.0.0.1/", "k", 1000).error != 0);
    CHECK(gz::Web().get("nothing", "k", 1000).error != 0);
}

namespace {

using gz::CoverAnswer;
using gz::CoverProblem;

std::vector<CoverAnswer> answersOf(gz::CoverFinder& finder, size_t count) {
    std::vector<CoverAnswer> all;
    for (int i = 0; i < 500 && all.size() < count; ++i) {
        std::ranges::move(finder.take(), std::back_inserter(all));
        Sleep(10);
    }
    return all;
}

}  // namespace

TEST_CASE("cover finder: games, covers and pictures") {
    std::string site;
    Server server([&](const std::string& request) {
        if (request.starts_with("GET /api/v2/search/autocomplete/Balatro ")) {
            return answered("200 OK", R"({"success":true,"data":[{"id":7,"name":"Balatro"}]})");
        }
        if (request.starts_with("GET /api/v2/grids/game/7?")) {
            return answered("200 OK", std::format(R"({{"success":true,"total":1,"data":[{{"url":"{0}/a.png","thumb":"{0}/a.jpg"}}]}})", site));
        }
        if (request.starts_with("GET /a.png ")) {
            return answered("200 OK", request.find("Authorization") == std::string::npos ? "picture" : "has the key");
        }
        return answered("404 Not Found", R"({"success":false})");
    });
    site = server.url;
    std::atomic<int> told = 0;
    gz::CoverFinder finder(site, [&] { ++told; });
    finder.setKey("k");
    const int games = finder.findGames(L"Balatro");
    std::vector<CoverAnswer> got = answersOf(finder, 1);
    REQUIRE(got.size() == 1);
    CHECK(got[0].question == games);
    CHECK(got[0].problem == CoverProblem::None);
    CHECK(got[0].games == std::vector<CoverGame>{{7, L"Balatro"}});
    CHECK(told == 1);
    CHECK(server.request.find("Authorization: Bearer k\r\n") != std::string::npos);
    finder.findCovers(7, 0);
    got = answersOf(finder, 1);
    REQUIRE(got.size() == 1);
    REQUIRE(got[0].list.covers.size() == 1);
    // The key is for the questions only.
    finder.getPicture(got[0].list.covers[0].url);
    got = answersOf(finder, 1);
    REQUIRE(got.size() == 1);
    CHECK(got[0].bytes == "picture");
    // What the site does not know is no problem, but there is nothing.
    const int none = finder.findGames(L"Nothing");
    const int noCovers = finder.findCovers(8, 0);
    got = answersOf(finder, 2);
    REQUIRE(got.size() == 2);
    CHECK(none != noCovers);
    for (const CoverAnswer& answer : got) {
        CHECK(answer.problem == CoverProblem::None);
        CHECK(answer.games.empty());
        CHECK(answer.list.covers.empty());
    }
}

TEST_CASE("cover finder: what can go wrong") {
    const auto problemOf = [](const std::string& site, auto ask) {
        gz::CoverFinder finder(site, [] {});
        finder.setKey("k");
        ask(finder);
        const std::vector<CoverAnswer> got = answersOf(finder, 1);
        return got.empty() ? std::optional<CoverProblem>() : got[0].problem;
    };
    const auto search = [](gz::CoverFinder& finder) { finder.findGames(L"a"); };
    CHECK(problemOf(Server(answered("401 Unauthorized", "{}")).url, search) == CoverProblem::BadKey);
    CHECK(problemOf(Server(answered("500 Oops", "")).url, search) == CoverProblem::NoAnswer);
    CHECK(problemOf(Server(answered("200 OK", "<html>")).url, search) == CoverProblem::NoAnswer);
    std::string gone;
    {
        const Server server("");
        gone = server.url;
    }
    CHECK(problemOf(gone, search) == CoverProblem::Unreachable);
    Server other(answered("200 OK", "x"));
    Server site(answered("200 OK", "x"));
    CHECK(problemOf(site.url, [&](gz::CoverFinder& finder) { finder.getPicture(other.url + "/a.png"); }) ==
          CoverProblem::NoAnswer);
    CHECK(other.requests == 0);
}

TEST_CASE("cover finder: what is no longer wanted does not come") {
    Server server([](const std::string&) {
        Sleep(150);
        return answered("200 OK", R"({"success":true,"data":[]})");
    });
    gz::CoverFinder finder(server.url, [] {});
    for (int i = 0; i < 8; ++i) {
        finder.findGames(L"old");
    }
    Sleep(50);
    finder.forget();
    const int wanted = finder.findGames(L"new");
    const std::vector<CoverAnswer> got = answersOf(finder, 1);
    REQUIRE(got.size() == 1);
    CHECK(got[0].question == wanted);
    Sleep(400);
    CHECK(finder.take().empty());
    CHECK(server.requests <= 6);  // Those that had begun, and the new one.
}

TEST_CASE("covers: only a test can use another site, and only on this PC") {
    CHECK(gz::coverSite(true, "http://127.0.0.1:81") == "http://127.0.0.1:81");
    CHECK(gz::coverSite(false, "http://127.0.0.1:81") == kSite);
    for (const char* other : {"", "http://127.0.0.1:", "http://evil.example", "http://127.0.0.1:81@evil.example",
                              "http://127.0.0.1:81/x"}) {
        CAPTURE(other);
        CHECK(gz::coverSite(true, other) == kSite);
    }
}

TEST_CASE("covers: a key as it was pasted") {
    CHECK(gz::coverKeyFrom(L"  abc123\r\n") == "abc123");
    for (const wchar_t* bad : {L"", L"  ", L"a b", L"a\r\nb", L"\u00e9", L"\u2022\u2022\u2022"}) {
        CHECK(gz::coverKeyFrom(bad).empty());
    }
}

TEST_CASE("covers: an answer that is nested endlessly does no harm") {
    const size_t deep = 1000000;
    const std::string nested = std::string(deep, '[') + std::string(deep, ']');
    CHECK_FALSE(gz::coverGamesFrom("{\"success\":" + nested + ",\"data\":[]}").has_value());
    CHECK(gz::coverGamesFrom("{\"success\":true,\"data\":[" + nested + "]}").has_value());
}
