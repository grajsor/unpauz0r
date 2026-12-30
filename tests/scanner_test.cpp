#include "app/scanner.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

using gz::Scanner;
using gz::ScanRequest;
using gz::ScanResult;

namespace {

// Lets a test hold a scan and count what happens.
struct Probe {
    HANDLE started = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE release = CreateSemaphoreW(nullptr, 0, 100, nullptr);
    HANDLE notified = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::atomic<int> scans = 0;
    std::atomic<int> notifications = 0;
    std::atomic<int> active = 0;
    std::atomic<bool> overlapped = false;

    ~Probe() {
        CloseHandle(started);
        CloseHandle(release);
        CloseHandle(notified);
    }
};

bool wait(HANDLE handle) {
    return WaitForSingleObject(handle, 10000) == WAIT_OBJECT_0;
}

Scanner::Scan heldScan(const std::shared_ptr<Probe>& probe) {
    return [probe](const ScanRequest& request) {
        probe->overlapped = probe->overlapped || ++probe->active > 1;
        ++probe->scans;
        SetEvent(probe->started);
        wait(probe->release);
        --probe->active;
        return ScanResult{request.generation, {}, {}};
    };
}

std::function<void()> countNotify(const std::shared_ptr<Probe>& probe) {
    return [probe] {
        ++probe->notifications;
        SetEvent(probe->notified);
    };
}

}  // namespace

TEST_CASE("scanner hands over a result once") {
    const auto probe = std::make_shared<Probe>();
    Scanner scanner(heldScan(probe), countNotify(probe));
    CHECK_FALSE(scanner.take());
    ReleaseSemaphore(probe->release, 1, nullptr);
    scanner.request({7, {}, false});
    REQUIRE(wait(probe->notified));
    const auto result = scanner.take();
    REQUIRE(result);
    CHECK(result->generation == 7);
    CHECK_FALSE(scanner.take());
}

TEST_CASE("scanner runs one scan at a time and only the newest waiting request") {
    const auto probe = std::make_shared<Probe>();
    Scanner scanner(heldScan(probe), countNotify(probe));
    scanner.request({1, {}, false});
    REQUIRE(wait(probe->started));
    scanner.request({2, {}, false});
    scanner.request({3, {}, false});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(probe->scans == 1);

    ReleaseSemaphore(probe->release, 1, nullptr);
    REQUIRE(wait(probe->notified));
    REQUIRE(wait(probe->started));
    ReleaseSemaphore(probe->release, 1, nullptr);
    REQUIRE(wait(probe->notified));
    const auto result = scanner.take();
    REQUIRE(result);
    CHECK(result->generation == 3);
    CHECK(probe->scans == 2);
    CHECK_FALSE(probe->overlapped);
}

TEST_CASE("scanner goes on after a scan that throws") {
    const auto probe = std::make_shared<Probe>();
    Scanner scanner(
        [probe](const ScanRequest& request) -> ScanResult {
            SetEvent(probe->started);
            if (request.generation == 1) {
                throw std::runtime_error("scan");
            }
            return {request.generation, {}, {}};
        },
        countNotify(probe));
    scanner.request({1, {}, false});
    REQUIRE(wait(probe->started));
    scanner.request({2, {}, false});
    REQUIRE(wait(probe->notified));
    const auto result = scanner.take();
    REQUIRE(result);
    CHECK(result->generation == 2);
    CHECK(probe->notifications == 1);
}

TEST_CASE("scanner stops at once when idle") {
    const auto probe = std::make_shared<Probe>();
    const auto before = std::chrono::steady_clock::now();
    { Scanner scanner(heldScan(probe), countNotify(probe)); }
    CHECK(std::chrono::steady_clock::now() - before < Scanner::kStopWait);
    CHECK(probe->scans == 0);
}

TEST_CASE("scanner waits for a scan that ends soon") {
    const auto probe = std::make_shared<Probe>();
    std::thread releaser;
    {
        Scanner scanner(heldScan(probe), countNotify(probe));
        scanner.request({1, {}, false});
        REQUIRE(wait(probe->started));
        scanner.request({2, {}, false});
        releaser = std::thread([probe] {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            ReleaseSemaphore(probe->release, 1, nullptr);
        });
    }
    CHECK(probe->active == 0);
    CHECK(probe->scans == 1);
    CHECK(probe->notifications == 0);
    releaser.join();
}

TEST_CASE("scanner does not hang on a stuck scan") {
    const auto probe = std::make_shared<Probe>();
    const auto before = std::chrono::steady_clock::now();
    {
        Scanner scanner(heldScan(probe), countNotify(probe));
        scanner.request({1, {}, false});
        REQUIRE(wait(probe->started));
    }
    CHECK(std::chrono::steady_clock::now() - before < Scanner::kStopWait * 3);
    CHECK(probe->active == 1);

    ReleaseSemaphore(probe->release, 1, nullptr);
    for (int i = 0; i < 1000 && probe.use_count() > 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(probe.use_count() == 1);  // The thread has ended and let go of everything.
    CHECK(probe->notifications == 0);
}

TEST_CASE("scan: a game that is no longer saved is still known while it has something to undo") {
    gz::ScanRequest request;
    gz::GameProfile saved;
    saved.exePath = L"C:\\Games\\a.exe";
    saved.name = L"A";
    request.saved = {saved};
    request.toUndo = {L"c:\\games\\A.EXE", L"C:\\Games\\B b.exe"};
    const std::vector<gz::GameProfile> known = gz::knownGames(request);
    REQUIRE(known.size() == 2);
    CHECK(known[0].name == L"A");
    CHECK(known[1].exePath == L"C:\\Games\\B b.exe");
    CHECK(known[1].name == L"B b");
}
