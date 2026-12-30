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

TEST_CASE("sound: speakers are not the output of a screen") {
    const std::vector<Monitor> nameless{monitorOf("", 0, 10)};
    CHECK(findOutput({{L"x", "", 0, L"Speakers"}}, nameless, nameless[0].id).match ==
          OutputMatch::None);
}

namespace {

const OutputId kTv{L"old", L"LG TV", L"NVIDIA High Definition Audio", "GSM", 1};
const OutputId kIfi{L"ifi", L"Speakers", L"iFi (by AMR) HD+ USB Audio"};

SoundOutput outputOf(const OutputId& output, const wchar_t* id) {
    return {id, output.maker, output.product, output.name, output.device};
}

}  // namespace

TEST_CASE("sound: a saved output is found by its id") {
    const SoundOutput renamed{L"ifi", "", 0, L"Desk", L"Something else"};
    const OutputLookup found = findSavedOutput({outputOf(kIfi, L"other"), renamed}, kIfi);
    CHECK(found.match == OutputMatch::Found);
    CHECK(found.id == L"ifi");
}

TEST_CASE("sound: one with a new id is found by what it is") {
    // The name of a screen is that of its cable or port at times.
    const SoundOutput tv{L"new", "GSM", 1, L"LG TV SSCR2", L"NVIDIA"};
    CHECK(findSavedOutput({outputOf(kIfi, L"ifi"), tv}, kTv).id == L"new");
    CHECK(findSavedOutput({tv, outputOf(kIfi, L"new ifi")}, kIfi).id == L"new ifi");
}

TEST_CASE("sound: a saved output is not guessed") {
    const auto matchOf = [](const std::vector<SoundOutput>& outputs, const OutputId& saved) {
        const OutputLookup found = findSavedOutput(outputs, saved);
        CHECK(found.id.empty());
        return found.match;
    };
    CHECK(matchOf({}, kIfi) == OutputMatch::None);
    CHECK(matchOf({{L"x", "", 0, L"Speakers", L"Realtek(R) Audio"}}, kIfi) == OutputMatch::None);
    CHECK(matchOf({outputOf(kIfi, L"1"), outputOf(kIfi, L"2")}, kIfi) == OutputMatch::Ambiguous);
    CHECK(matchOf({outputOf(kTv, L"1"), outputOf(kTv, L"2")}, kTv) == OutputMatch::Ambiguous);
    // A screen is told by its model, never by its name alone.
    CHECK(matchOf({{L"x", "GSM", 2, kTv.name, kTv.device}}, kTv) == OutputMatch::None);
    CHECK(matchOf({{L"x", "", 0, kTv.name, kTv.device}}, kTv) == OutputMatch::None);
    CHECK(matchOf({{L"x", "GSM", 1, kIfi.name, kIfi.device}}, kIfi) == OutputMatch::None);
}

TEST_CASE("sound: labels") {
    CHECK(outputLabel(kIfi) == L"Speakers \u00B7 iFi (by AMR) HD+ USB Audio");
    CHECK(outputLabel(kTv) == L"LG TV");
    CHECK(outputLabel({L"x", L"Speakers"}) == L"Speakers");
    CHECK(outputLabel({L"x", L"", L"Realtek(R) Audio"}) == L"Realtek(R) Audio");
    CHECK(outputLabel({L"x"}) == L"unnamed output");
}

TEST_CASE("sound: what is saved of an output") {
    CHECK(outputId({L"old", "GSM", 1, kTv.name, kTv.device, true}) == kTv);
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
        // This program has none of its own, and plays nothing. Asked first, as Windows knows a
        // program from when it asks for the default output.
        CHECK_FALSE(sound.chosen(GetCurrentProcessId()).has_value());
        CHECK(sound.choose(GetCurrentProcessId(), L"") == ERROR_NOT_READY);
        std::set<std::wstring> ids;
        int defaults = 0;
        for (const SoundOutput& output : sound.outputs()) {
            CHECK((output.maker.empty() || output.maker.size() == 3));
            CHECK_FALSE(output.name.empty());
            CHECK_FALSE(output.device.empty());
            CHECK(ids.insert(output.id).second);
            defaults += output.isDefault ? 1 : 0;
        }
        CHECK(defaults <= 1);
        CHECK((ids.empty() || defaults == 1));
        MESSAGE(ids.size(), " outputs");
        CHECK(sound.outputsChanged());
        CHECK_FALSE(sound.outputsChanged());  // Nobody plugs anything in just now.
        sound.stopWatching();
        CHECK(sound.outputsChanged());
        sound.stopWatching();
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
