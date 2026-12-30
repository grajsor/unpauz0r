#include "core/pad.h"

#include <doctest/doctest.h>

#include <array>
#include <cstring>
#include <string>

using namespace gz;
using namespace std::chrono_literals;

namespace {

std::array<BYTE, 54> steamReport(unsigned buttons) {
    std::array<BYTE, 54> report{0x42, 0x12};
    for (size_t i = 0; i < 4; ++i) {
        report[2 + i] = static_cast<BYTE>(buttons >> (8 * i));
    }
    return report;
}

struct Hand {
    PadRule rule;
    PadRule::Clock::time_point now{};
    std::vector<PadEvent> press(unsigned down, std::chrono::milliseconds after = 0ms) {
        now += after;
        return rule.next(down, now);
    }
};
using Events = std::vector<PadEvent>;

}  // namespace

TEST_CASE("pad: buttons of the Steam Controller") {
    // As recorded from a real one.
    CHECK(readSteamReport(steamReport(0)) == 0u);
    CHECK(readSteamReport(steamReport(1)) == kPadA);
    CHECK(readSteamReport(steamReport(2)) == kPadB);
    CHECK(readSteamReport(steamReport(0x2000)) == kPadUp);
    CHECK(readSteamReport(steamReport(0x400)) == kPadDown);
    CHECK(readSteamReport(steamReport(0x1000)) == kPadLeft);
    CHECK(readSteamReport(steamReport(0x800)) == kPadRight);
    CHECK(readSteamReport(steamReport(0x4040)) == (kPadStart | kPadSelect));
    CHECK(readSteamReport(steamReport(0x40)) == kPadStart);
    // Hands on the grips and the sticks, X, Y and the Steam button are nothing here.
    CHECK(readSteamReport(steamReport(0x3121000C)) == 0u);
    std::array<BYTE, 54> other = steamReport(1);
    other[0] = 0x7B;
    CHECK_FALSE(readSteamReport(other).has_value());
    CHECK_FALSE(readSteamReport(std::span(other).first(4)).has_value());
    CHECK_FALSE(readSteamReport({}).has_value());
}

TEST_CASE("pad: buttons and stick of an Xbox controller") {
    XINPUT_GAMEPAD pad{};
    CHECK(readXboxPad(pad) == 0);
    pad.wButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_X;
    CHECK(readXboxPad(pad) == (kPadA | kPadUp | kPadSelect));
    pad.wButtons = XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START;
    CHECK(readXboxPad(pad) == (kPadB | kPadStart));
    pad.wButtons = 0;
    pad.sThumbLY = -32768;
    CHECK(readXboxPad(pad) == kPadDown);
    pad.sThumbLY = 20000;
    pad.sThumbLX = 9000;  // Only the way it is pushed most.
    CHECK(readXboxPad(pad) == kPadUp);
    pad.sThumbLX = -30000;
    CHECK(readXboxPad(pad) == kPadLeft);
    pad.sThumbLY = 9000;
    pad.sThumbLX = 0;
    CHECK(readXboxPad(pad) == 0);
}

TEST_CASE("pad rule: the launcher opens with what is chosen, held alone") {
    for (const unsigned opener : {unsigned{kPadSelect}, unsigned{kPadStart}, kPadStart | kPadSelect}) {
        CAPTURE(opener);
        Hand hand;
        hand.rule.setOpener(opener);
        SUBCASE("held") {
            CHECK(hand.press(opener).empty());
            REQUIRE(hand.rule.wait().has_value());
            CHECK(*hand.rule.wait() == hand.now + PadRule::kHold);
            CHECK(hand.press(opener, PadRule::kHold - 1ms).empty());
            CHECK(hand.press(opener, 1ms) == Events{PadEvent::Toggle});
            CHECK_FALSE(hand.rule.wait().has_value());
            CHECK(hand.press(opener, 5s).empty());
            CHECK(hand.press(0, 10ms) == Events{PadEvent::Released});
            CHECK(hand.press(opener, 1s).empty());
            CHECK(hand.press(opener, PadRule::kHold) == Events{PadEvent::Toggle});
        }
        SUBCASE("with another button after it") {
            CHECK(hand.press(opener).empty());
            CHECK(hand.press(opener | kPadA, 100ms) == Events{PadEvent::A});
            CHECK_FALSE(hand.rule.wait().has_value());
            CHECK(hand.press(opener | kPadA, 5s).empty());
            CHECK(hand.press(opener, 10ms).empty());
            CHECK(hand.press(opener, 5s).empty());
        }
        SUBCASE("with another button before it") {
            CHECK(hand.press(kPadA) == Events{PadEvent::A});
            CHECK(hand.press(opener | kPadA, 100ms).empty());
            CHECK(hand.press(opener | kPadA, 5s).empty());
            CHECK(hand.press(opener, 5s).empty());
            CHECK(hand.press(opener, 5s).empty());
        }
    }
}

TEST_CASE("pad rule: only what is chosen opens the launcher") {
    constexpr unsigned kBoth = kPadStart | kPadSelect;
    for (const unsigned opener : {unsigned{kPadSelect}, unsigned{kPadStart}, kBoth}) {
        for (const unsigned held : {unsigned{kPadSelect}, unsigned{kPadStart}, kBoth}) {
            if (held == opener) {
                continue;
            }
            CAPTURE(opener);
            CAPTURE(held);
            Hand hand;
            hand.rule.setOpener(opener);
            CHECK(hand.press(held).empty());
            CHECK(hand.press(held, 5s).empty());
        }
    }
}

TEST_CASE("pad rule: two buttons are seldom pressed or let go of at once") {
    Hand hand;
    hand.rule.setOpener(kPadStart | kPadSelect);
    CHECK(hand.press(kPadSelect).empty());
    CHECK(hand.press(kPadSelect, 2s).empty());
    CHECK(hand.press(kPadStart | kPadSelect, 10ms).empty());
    CHECK(hand.press(kPadStart | kPadSelect, PadRule::kHold) == Events{PadEvent::Toggle});
    CHECK(hand.press(kPadSelect, 10ms).empty());
    CHECK(hand.press(0, 10ms) == Events{PadEvent::Released});  // Not Select alone.
}

TEST_CASE("pad rule: a new choice does not take the buttons that are down") {
    Hand hand;
    CHECK(hand.press(kPadStart).empty());
    hand.rule.setOpener(kPadStart);
    CHECK(hand.press(kPadStart, 5s).empty());
    CHECK(hand.press(kPadStart, 5s).empty());
    CHECK(hand.press(0, 10ms) == Events{PadEvent::Released});
    CHECK(hand.press(kPadStart, 10ms).empty());
    CHECK(hand.press(kPadStart, PadRule::kHold) == Events{PadEvent::Toggle});
}

TEST_CASE("pad rule: single buttons") {
    Hand hand;
    CHECK(hand.press(kPadA) == Events{PadEvent::A});
    CHECK(hand.press(kPadA, 2s).empty());  // Does not repeat.
    CHECK(hand.press(kPadA | kPadB, 10ms) == Events{PadEvent::B});
    CHECK(hand.press(kPadB, 10ms).empty());
    CHECK(hand.press(0, 10ms) == Events{PadEvent::Released});
    CHECK(hand.press(0, 10ms).empty());
    CHECK(hand.press(kPadSelect, 10ms).empty());
    CHECK(hand.press(0, 100ms) == Events{PadEvent::Select, PadEvent::Released});
    CHECK(hand.press(kPadStart, 10ms).empty());
    CHECK(hand.press(0, 100ms) == Events{PadEvent::Released});
}

TEST_CASE("pad rule: a direction repeats while it is held") {
    Hand hand;
    CHECK(hand.press(kPadDown) == Events{PadEvent::Down});
    CHECK_FALSE(hand.rule.isRepeat());
    REQUIRE(hand.rule.wait().has_value());
    CHECK(*hand.rule.wait() == hand.now + PadRule::kRepeatAfter);
    CHECK(hand.press(kPadDown, PadRule::kRepeatAfter - 1ms).empty());
    CHECK(hand.press(kPadDown, 1ms) == Events{PadEvent::Down});
    CHECK(hand.rule.isRepeat());
    CHECK(hand.press(kPadDown, PadRule::kRepeat) == Events{PadEvent::Down});
    CHECK(hand.press(kPadDown, 5s) == Events{PadEvent::Down});
    CHECK(hand.press(kPadUp, 10ms) == Events{PadEvent::Up});
    CHECK_FALSE(hand.rule.isRepeat());
    CHECK(hand.press(kPadUp, 200ms).empty());
    CHECK(hand.press(0, 10ms) == Events{PadEvent::Released});
    CHECK_FALSE(hand.rule.wait().has_value());
}

TEST_CASE("pad rule: it repeats faster and faster") {
    Hand hand;
    hand.press(kPadDown);
    const auto next = [&] {
        const auto before = hand.now;
        REQUIRE(hand.rule.wait().has_value());
        hand.now = *hand.rule.wait();
        CHECK(hand.rule.next(kPadDown, hand.now) == Events{PadEvent::Down});
        return hand.now - before;
    };
    CHECK(next() == PadRule::kRepeatAfter);
    auto last = next();
    CHECK(last == PadRule::kRepeat);
    for (int i = 0; i < 8; ++i) {
        const auto now = next();
        CHECK(now < last);
        last = now;
    }
    for (int i = 0; i < 100; ++i) {
        last = next();
    }
    CHECK(last == PadRule::kRepeatLeast);
    // From the start with a new press.
    hand.press(0, 10ms);
    hand.press(kPadDown, 10ms);
    CHECK(next() == PadRule::kRepeatAfter);
    CHECK(next() == PadRule::kRepeat);
}

TEST_CASE("pads: end at once, whatever is connected") {
    const auto start = std::chrono::steady_clock::now();
    {
        Pads pads([](PadEvent, bool, bool) {});
        pads.setOpen(true);
        pads.devicesChanged();
        Sleep(50);
        pads.setOpen(false);
    }
    CHECK(std::chrono::steady_clock::now() - start < 2s);
}

// With XInput among them, about 1 of 30 starts of these tests crashed in Windows before any code of
// ours ran. Förbannade skit.
TEST_CASE("pads: XInput is not loaded at the start of the program") {
    const auto* const base = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    const auto& header = *reinterpret_cast<const IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD table =
        header.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    REQUIRE(table != 0);
    int count = 0;
    for (auto* entry = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + table);
         entry->Name != 0; ++entry, ++count) {
        const std::string name = reinterpret_cast<const char*>(base + entry->Name);
        CAPTURE(name);
        CHECK(_strnicmp(name.c_str(), "xinput", 6) != 0);
    }
    CHECK(count > 5);
}

// As with an empty battery: the receiver is still there, but nothing comes from it any more.
TEST_CASE("pad: a controller that falls silent holds no button") {
    HeldButtons buttons;
    const auto start = PadRule::Clock::now();
    CHECK(buttons.next(start) == 0);
    CHECK_FALSE(buttons.wait());
    buttons.hear(kPadB, start);
    CHECK(buttons.next(start + 400ms) == kPadB);
    CHECK(buttons.wait() == start + HeldButtons::kSilence);
    buttons.hear(kPadB, start + 400ms);
    CHECK(buttons.next(start + 800ms) == kPadB);
    CHECK(buttons.next(start + 900ms) == 0);
    CHECK_FALSE(buttons.wait());  // Or the thread would never rest.
    buttons.hear(kPadA, start + 2s);
    CHECK(buttons.next(start + 2s) == kPadA);
}
