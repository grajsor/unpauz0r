#include "app/single_instance.h"

#include <doctest/doctest.h>
#include <windows.h>
#include <aclapi.h>

#include <memory>
#include <string>
#include <thread>

using gz::SingleInstance;

namespace {

// Of its own for each test run, as runs may overlap.
std::wstring testName(const wchar_t* test) {
    return L"unpauz0r-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + test;
}

// Gives this thread fewer rights than the process, as a normal app has next to one that is run as
// administrator. Windows applies the same rule between any two of these levels.
class LowIntegrity {
public:
    LowIntegrity() {
        HANDLE process = nullptr;
        HANDLE token = nullptr;
        SID low{SID_REVISION, 1, SECURITY_MANDATORY_LABEL_AUTHORITY, {SECURITY_MANDATORY_LOW_RID}};
        TOKEN_MANDATORY_LABEL label{{&low, SE_GROUP_INTEGRITY}};
        active_ = OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE, &process) &&
                  DuplicateTokenEx(process, TOKEN_ADJUST_DEFAULT | TOKEN_IMPERSONATE | TOKEN_QUERY,
                                   nullptr, SecurityImpersonation, TokenImpersonation, &token) &&
                  SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label)) &&
                  SetThreadToken(nullptr, token);
        CloseHandle(token);
        CloseHandle(process);
    }
    ~LowIntegrity() { SetThreadToken(nullptr, nullptr); }
    LowIntegrity(const LowIntegrity&) = delete;
    LowIntegrity& operator=(const LowIntegrity&) = delete;

    bool active() const { return active_; }

private:
    bool active_ = false;
};

// Another instance is another thread here, as a mutex belongs to a thread.
struct Attempt {
    DWORD error = 0;
    bool acquired = false;
};

Attempt attemptElsewhere(const std::wstring& name, bool lowIntegrity) {
    Attempt attempt;
    bool ready = true;
    std::thread([&] {
        std::unique_ptr<LowIntegrity> low;
        if (lowIntegrity) {
            low = std::make_unique<LowIntegrity>();
            ready = low->active();
        }
        SingleInstance other(name);
        attempt.error = other.error();
        attempt.acquired = other.acquire(0);
    }).join();
    REQUIRE(ready);
    return attempt;
}

}  // namespace

TEST_CASE("single instance: held by one at a time, for each name") {
    const std::wstring name = testName(L"one");
    {
        SingleInstance first(name);
        REQUIRE(first.error() == 0);
        REQUIRE(first.acquire(0));
        CHECK_FALSE(attemptElsewhere(name, false).acquired);
        CHECK(attemptElsewhere(testName(L"two"), false).acquired);
    }
    CHECK(attemptElsewhere(name, false).acquired);
}

TEST_CASE("single instance: one with fewer rights can tell, wait and take over") {
    const std::wstring name = testName(L"rights");
    SingleInstance waiting(name);  // Keeps the mutex of the first one in existence.
    {
        SingleInstance first(name);
        REQUIRE(first.acquire(0));
        const Attempt attempt = attemptElsewhere(name, true);
        CHECK(attempt.error == 0);
        CHECK_FALSE(attempt.acquired);
    }
    const Attempt attempt = attemptElsewhere(name, true);
    CHECK(attempt.error == 0);
    CHECK(attempt.acquired);
    CHECK(waiting.acquire(0));  // It was given back, too.
}

// An instance run as administrator has another owner than a normal one, which the test above cannot
// have. What lets the normal one in is this entry.
TEST_CASE("single instance: other users may wait for it and no more") {
    const std::wstring name = testName(L"security");
    const SingleInstance single(name);
    REQUIRE(single.error() == 0);
    const HANDLE mutex = OpenMutexW(READ_CONTROL, FALSE, (L"Local\\" + name).c_str());
    REQUIRE(mutex != nullptr);
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR security = nullptr;
    const DWORD error = GetSecurityInfo(mutex, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                                        nullptr, &acl, nullptr, &security);
    CloseHandle(mutex);
    REQUIRE(error == ERROR_SUCCESS);
    REQUIRE(acl != nullptr);  // Without a list, everyone may do everything.

    ACCESS_MASK others = 0;
    for (DWORD i = 0; i < acl->AceCount; ++i) {
        void* entry = nullptr;
        REQUIRE(GetAce(acl, i, &entry));
        auto* const ace = static_cast<ACCESS_ALLOWED_ACE*>(entry);
        REQUIRE(ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE);
        if (IsWellKnownSid(&ace->SidStart, WinAuthenticatedUserSid)) {
            others |= ace->Mask;
        } else {
            CHECK((IsWellKnownSid(&ace->SidStart, WinLocalSystemSid) ||
                   IsWellKnownSid(&ace->SidStart, WinCreatorOwnerRightsSid)));
        }
    }
    LocalFree(security);
    CHECK(others == SYNCHRONIZE);
}

TEST_CASE("single instance: a failure is not taken for another instance") {
    const std::wstring name = testName(L"taken");
    const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, (L"Local\\" + name).c_str());
    REQUIRE(event != nullptr);
    SingleInstance single(name);
    CHECK(single.error() == ERROR_INVALID_HANDLE);
    CHECK_FALSE(single.acquire(0));
    CloseHandle(event);
}

TEST_CASE("single instance: tells whether one is there") {
    const std::wstring name = L"unpauz0r-test-" + std::to_wstring(GetCurrentProcessId()) + L"-there";
    CHECK_FALSE(gz::isInstanceThere(name));
    {
        const gz::SingleInstance instance(name);
        CHECK(gz::isInstanceThere(name));
    }
    CHECK_FALSE(gz::isInstanceThere(name));
}
