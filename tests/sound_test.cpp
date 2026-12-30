#include "core/sound.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <objbase.h>

#include <set>

using namespace gz;

namespace {

Monitor monitorOf(const char* maker, uint16_t product, uint32_t targetId) {
    return {{maker, product, 5, targetId, L"Test"}, nullptr, {}, false};
}

}  // namespace

TEST_CASE("sound: the output of a monitor") {
    const std::vector<SoundOutput> outputs{{L"tv", "GSM", 1}, {L"desk", "MSI", 7}};
    const std::vector<Monitor> monitors{monitorOf("GSM", 1, 10), monitorOf("MSI", 7, 11),
                                        monitorOf("AUS", 3, 12)};
    CHECK(findOutput(outputs, monitors, monitors[0].id).match == OutputMatch::Found);
    CHECK(findOutput(outputs, monitors, monitors[0].id).id == L"tv");
    CHECK(findOutput(outputs, monitors, monitors[1].id).id == L"desk");
    CHECK(findOutput(outputs, monitors, monitors[2].id).match == OutputMatch::None);
    CHECK(findOutput({}, monitors, monitors[0].id).match == OutputMatch::None);
    // The product alone says nothing.
    CHECK(findOutput({{L"x", "DEL", 1}}, monitors, monitors[0].id).match == OutputMatch::None);
}

TEST_CASE("sound: twins are not guessed") {
    const std::vector<Monitor> twins{monitorOf("GSM", 1, 10), monitorOf("GSM", 1, 11)};
    // Also if only one of them has an output.
    CHECK(findOutput({{L"a", "GSM", 1}}, twins, twins[0].id).match == OutputMatch::Ambiguous);
    CHECK(findOutput({{L"a", "GSM", 1}, {L"b", "GSM", 1}}, twins, twins[1].id).match ==
          OutputMatch::Ambiguous);
    CHECK(findOutput({{L"a", "GSM", 1}, {L"b", "GSM", 1}}, {twins[0]}, twins[0].id).match ==
          OutputMatch::Ambiguous);
    CHECK(findOutput({}, twins, twins[0].id).match == OutputMatch::None);
}

TEST_CASE("sound: ids are packed as Windows wants them") {
    const std::wstring id = L"{0.0.0.00000000}.{ab19a6d7-6e6b-4bf1-a613-0f663be6ef07}";
    const std::wstring packed = L"\\\\?\\SWD#MMDEVAPI#" + id +
                                L"#{e6327cad-dcec-4949-ae8a-991e976a79d2}";
    CHECK(packOutputId(id) == packed);
    CHECK(unpackOutputId(packed) == id);
    CHECK(packOutputId(L"").empty());
    CHECK(unpackOutputId(L"").empty());
    CHECK(unpackOutputId(L"something else") == L"something else");
}

// Only looks. Nothing is chosen or muted here, as Windows would remember it.
TEST_CASE("sound: what this PC has") {
    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    {
        Sound sound;
        std::set<std::wstring> ids;
        for (const SoundOutput& output : sound.outputs()) {
            CHECK(output.maker.size() == 3);
            CHECK(ids.insert(output.id).second);
        }
        MESSAGE(ids.size(), " outputs of monitors");
        CHECK(sound.outputsChanged());
        CHECK_FALSE(sound.outputsChanged());  // Nobody plugs anything in just now.
        sound.stopWatching();
        CHECK(sound.outputsChanged());
        sound.stopWatching();
        // This program has none of its own, and plays nothing.
        CHECK_FALSE(sound.chosen(GetCurrentProcessId()).has_value());
        CHECK(sound.choose(GetCurrentProcessId(), L"") == ERROR_NOT_READY);
        CHECK(sound.unmute(GetCurrentProcessId(), {L"any"}).empty());
        CHECK(sound.choose(0, L"") != 0);
    }
    CoUninitialize();
}

TEST_CASE("sound: a program that plays nothing plays nowhere") {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CHECK(gz::Sound().playsOn(GetCurrentProcessId()).empty());
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
}
