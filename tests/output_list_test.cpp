#include "app/output_list.h"
#include "app/output_picker.h"
#include "ui/controls.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <windowsx.h>

#include <commctrl.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace gz;
using std::chrono::milliseconds;

namespace {

struct World {
    std::mutex mutex;
    std::vector<SoundOutput> outputs{{L"tv", "GSM", 1, L"LG TV"}};
    bool changed = true;
    std::atomic<int> looks = 0;
    std::atomic<int> told = 0;
    std::atomic<bool> stopped = false;

    void set(std::vector<SoundOutput> now) {
        const std::scoped_lock lock(mutex);
        outputs = std::move(now);
        changed = true;
    }
};

class TestSound : public Sound {
public:
    explicit TestSound(std::shared_ptr<World> world) : world_(std::move(world)) {}
    std::vector<SoundOutput> outputs() override {
        const std::scoped_lock lock(world_->mutex);
        ++world_->looks;
        return world_->outputs;
    }
    bool outputsChanged() override {
        const std::scoped_lock lock(world_->mutex);
        return std::exchange(world_->changed, false);
    }
    void stopWatching() override { world_->stopped = true; }

private:
    std::shared_ptr<World> world_;
};

template <typename Condition>
bool eventually(Condition condition) {
    for (int i = 0; i < 300; ++i) {
        if (condition()) {
            return true;
        }
        Sleep(10);
    }
    return false;
}

const OutputId kPhones{L"phones", L"Headphones", L"Arctis"};
const OutputId kTv{L"tv", L"LG TV", L"", "GSM", 1};
const OutputId kDesk{L"desk", L"Speakers", L"Realtek"};

OutputOptions three(std::optional<size_t> selected = std::nullopt) {
    return {{{L"Headphones · Arctis", kPhones}, {L"LG TV", kTv}, {L"Speakers · Realtek", kDesk}}, 1,
            selected, true};
}

// A window with a picker, and what it has answered.
struct Page {
    Page() {
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = [](HWND window, UINT message, WPARAM wParam,
                                     LPARAM lParam) -> LRESULT {
            auto* const page = reinterpret_cast<Page*>(GetWindowLongPtrW(window, GWLP_USERDATA));
            if (message == WM_COMMAND && page != nullptr) {
                if (const auto answer = page->picker.answer(HIWORD(wParam))) {
                    page->answers.push_back(*answer);
                }
            }
            if (message == WM_MOUSEWHEEL && page != nullptr) {
                ++page->wheels;
                return 0;
            }
            if (const auto result = answerControl(message, wParam, lParam)) {
                return *result;
            }
            return DefWindowProcW(window, message, wParam, lParam);
        };
        windowClass.lpszClassName = L"gz-test-picker";
        RegisterClassW(&windowClass);
        window = CreateWindowExW(0, L"gz-test-picker", L"", WS_POPUP, -20000, -20000, 500, 400,
                                 nullptr, nullptr, nullptr, nullptr);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        combo = CreateWindowExW(0, WC_COMBOBOXW, L"",
                                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED |
                                    CBS_HASSTRINGS,
                                0, 0, 300, 300, window, nullptr, nullptr, nullptr);
        picker.create(combo);
    }
    ~Page() { DestroyWindow(window); }
    void key(WPARAM key) const {
        SendMessageW(combo, WM_KEYDOWN, key, 0);
        SendMessageW(combo, WM_KEYUP, key, 0);
    }
    std::wstring rowAt(int row) const {
        std::wstring text(static_cast<size_t>(ComboBox_GetLBTextLen(combo, row)), L'\0');
        ComboBox_GetLBText(combo, row, text.data());
        return text;
    }

    HWND window = nullptr;
    HWND combo = nullptr;
    OutputPicker picker;
    std::vector<OutputId> answers;
    int wheels = 0;
};

}  // namespace

TEST_CASE("output list: tells at first, and after a change") {
    const auto world = std::make_shared<World>();
    {
        OutputList list([&] { ++world->told; }, std::make_unique<TestSound>(world), milliseconds(10),
                        milliseconds(60));
        REQUIRE(eventually([&] { return world->told == 1; }));
        REQUIRE(list.outputs());
        CHECK(list.outputs()->size() == 1);
        // It looks some more, and then no longer. Nothing new is not told.
        Sleep(150);
        const int looks = world->looks;
        CHECK(looks > 1);
        Sleep(100);
        CHECK(world->looks == looks);
        CHECK(world->told == 1);

        world->set({{L"tv", "GSM", 1, L"LG TV"}, {L"x", "", 0, L"Headphones"}});
        REQUIRE(eventually([&] { return world->told == 2; }));
        CHECK(list.outputs()->size() == 2);
    }
    CHECK(world->stopped);
    world->set({});
    Sleep(50);
    CHECK(world->told == 2);
}

TEST_CASE("output list: ends at once while it waits") {
    const auto world = std::make_shared<World>();
    const auto start = std::chrono::steady_clock::now();
    {
        const OutputList list([&] { ++world->told; }, std::make_unique<TestSound>(world),
                              std::chrono::minutes(1));
        REQUIRE(eventually([&] { return world->told == 1; }));
    }
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}

TEST_CASE("output picker: shows the outputs and the chosen one") {
    Page page;
    page.picker.show(three(1));
    CHECK(ComboBox_GetCount(page.combo) == 3);
    CHECK(page.rowAt(0) == L"Headphones · Arctis");
    CHECK(ComboBox_GetCurSel(page.combo) == 1);
    page.picker.show(three());
    CHECK(ComboBox_GetCurSel(page.combo) == -1);
    page.picker.show({{{L"LG TV", kTv}}, 0, 0, true});
    CHECK(ComboBox_GetCount(page.combo) == 1);
    CHECK(page.answers.empty());
}

TEST_CASE("output picker: a choice counts once, when it is final") {
    Page page;
    page.picker.show(three(0));
    SetFocus(page.combo);
    SUBCASE("with the keyboard while it is closed") {
        page.key(VK_DOWN);
        CHECK(page.answers == std::vector<OutputId>{kTv});
    }
    SUBCASE("in the open list with Enter") {
        page.picker.open(false);
        REQUIRE(page.picker.isOpen());
        page.key(VK_DOWN);
        page.key(VK_DOWN);
        CHECK(page.answers.empty());
        // Nothing moves while it is open.
        page.picker.show({{{L"LG TV", kTv}}, 0, 0, true});
        CHECK(ComboBox_GetCount(page.combo) == 3);
        page.key(VK_RETURN);
        CHECK_FALSE(page.picker.isOpen());
        CHECK(page.answers == std::vector<OutputId>{kDesk});
    }
    SUBCASE("not with Esc, which shows the old one again") {
        page.picker.open(false);
        page.key(VK_DOWN);
        page.key(VK_ESCAPE);
        CHECK_FALSE(page.picker.isOpen());
        CHECK(page.answers.empty());
        CHECK(ComboBox_GetCurSel(page.combo) == 0);
    }
}

TEST_CASE("output picker: the wheel is for the page, unless the list is open") {
    Page page;
    page.picker.show(three(0));
    SetFocus(page.combo);
    SendMessageW(page.combo, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
    CHECK(page.wheels == 1);
    CHECK(ComboBox_GetCurSel(page.combo) == 0);
    CHECK(page.answers.empty());
}

TEST_CASE("output picker: opens for a click, not for someone passing with the arrow keys") {
    Page page;
    page.picker.show(three());
    page.picker.open(true);
    CHECK_FALSE(page.picker.isOpen());
    CHECK(GetFocus() != page.combo);
    page.picker.open(false);
    CHECK(page.picker.isOpen());
}

TEST_CASE("output picker: what was picked counts, also if the outputs have changed meanwhile") {
    Page page;
    page.picker.show(three());
    page.picker.open(false);
    page.key(VK_DOWN);
    page.key(VK_DOWN);
    const std::wstring row = page.rowAt(ComboBox_GetCurSel(page.combo));
    REQUIRE(row == L"LG TV");
    const OutputId added{L"new", L"Bluetooth", L"Buds"};
    page.picker.show({{{L"Bluetooth · Buds", added}, {L"Headphones · Arctis", kPhones}, {L"LG TV", kTv}},
                      1, std::nullopt, true});
    page.key(VK_RETURN);
    CHECK(page.answers == std::vector<OutputId>{kTv});
}

TEST_CASE("output picker: the one that is shown already can be picked again") {
    Page page;
    page.picker.show(three(1));
    page.picker.open(false);
    page.key(VK_RETURN);
    CHECK(page.answers == std::vector<OutputId>{kTv});
}
