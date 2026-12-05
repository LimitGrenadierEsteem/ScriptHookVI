#include "status_overlay_model.h"

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace sunward::status_overlay;

#define REQUIRE(expression) do { \
    if (!(expression)) throw std::runtime_error("FAIL overlay model: " #expression); \
} while (false)

struct Fixture {
    fs::path directory;
    bool created = false;
    Fixture() {
        directory = fs::temp_directory_path() / (L"ScriptHookVI-overlay-model-"
            + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        created = fs::create_directory(directory);
        REQUIRE(created);
    }
    ~Fixture() {
        if (created) {
            std::error_code ignored;
            fs::remove_all(directory, ignored);
        }
    }
    fs::path write(const wchar_t* name, const std::string& data) const {
        auto root = directory / name;
        REQUIRE(fs::create_directory(root));
        std::ofstream out(root / L"ScriptHookVI.ini", std::ios::binary);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        REQUIRE(bool(out));
        return root;
    }
};

bool defaults(const Settings& settings) {
    return settings.enabled && settings.console_enabled && !settings.detailed
        && settings.start_visible && settings.toggle_key == VK_F3
        && settings.margin == 12 && settings.opacity == 224
        && settings.animation_duration_ms == 200
        && settings.show_activity && settings.show_health && settings.animation_mode == sunward::sdk::RevealStyle::unfold;
}

std::string read_file(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(bool(input));
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void settings_cases() {
    Fixture fixture;
    REQUIRE(defaults(load_settings(nullptr)));
    REQUIRE(defaults(load_settings(L"")));
    REQUIRE(defaults(load_settings(fixture.directory.c_str())));
    REQUIRE(!fs::exists(fixture.directory / L"ScriptHookVI.ini"));

    const auto custom = fixture.write(L"\u041d\u0430\u0441\u0442\u0440\u043e\u0439\u043a\u0438",
        "; optional configuration\r\n[Overlay]\r\nEnabled=0\r\nDetailed=1\r\nMargin=24\r\nOpacity=192\r\n");
    auto settings = load_settings(custom.c_str());
    REQUIRE(!settings.enabled && settings.detailed);
    REQUIRE(settings.margin == 24 && settings.opacity == 192);

    const auto console_off=fixture.write(L"console-off","[Console]\nEnabled=0\n");
    REQUIRE(!load_settings(console_off.c_str()).console_enabled);
    const auto lower = fixture.write(L"lower", "[Overlay]\nEnabled=1\nDetailed=0\nMargin=0\nOpacity=96\n");
    settings = load_settings(lower.c_str());
    REQUIRE(settings.enabled && !settings.detailed && settings.margin == 0 && settings.opacity == 96);
    const auto upper = fixture.write(L"upper", "[Overlay]\nMargin=96\nOpacity=255\n");
    settings = load_settings(upper.c_str());
    REQUIRE(settings.margin == 96 && settings.opacity == 255);
    const auto whitespace = fixture.write(L"whitespace", "[Overlay]\nMargin= 16 \nOpacity= 200 \n");
    settings = load_settings(whitespace.c_str());
    REQUIRE(settings.margin == 16 && settings.opacity == 200);
    const auto presentation = fixture.write(L"presentation",
        "[Overlay]\nStartVisible=0\nToggleKey= end \nAnimationDurationMs=750\n"
        "ShowActivity=0\nAnimationMode=fade\n");
    settings = load_settings(presentation.c_str());
    REQUIRE(!settings.start_visible && settings.toggle_key == VK_END
        && settings.animation_duration_ms == 750 && !settings.show_activity
        && settings.animation_mode == sunward::sdk::RevealStyle::fade);
    const auto instant = fixture.write(L"instant", "[Overlay]\nAnimationDurationMs=0\n");
    REQUIRE(load_settings(instant.c_str()).animation_duration_ms == 0);
    const auto slow = fixture.write(L"slow", "[Overlay]\nAnimationDurationMs=2000\n");
    REQUIRE(load_settings(slow.c_str()).animation_duration_ms == 2000);

    const auto invalid = fixture.write(L"invalid",
        "[Overlay]\nEnabled=yes\nDetailed=2\nMargin=97\nOpacity=95\n");
    REQUIRE(defaults(load_settings(invalid.c_str())));
    const auto invalid_high = fixture.write(L"invalid-high",
        "[Overlay]\nEnabled=-1\nDetailed=+1\nMargin=4294967296\nOpacity=256\n");
    REQUIRE(defaults(load_settings(invalid_high.c_str())));
    const auto invalid_presentation = fixture.write(L"invalid-presentation",
        "[Overlay]\nStartVisible=2\nToggleKey=CTRL+F3\nAnimationDurationMs=2001\nShowActivity=2\nAnimationMode=slide\n");
    REQUIRE(defaults(load_settings(invalid_presentation.c_str())));

    const std::vector<std::string> invalid_numbers{
        "", "-1", "+1", "12px", "1.5", "1e1", "0x10", "9 6",
        "4294967296", std::string(100, '9')
    };
    for (size_t i = 0; i < invalid_numbers.size(); ++i) {
        const auto name = L"number-" + std::to_wstring(i);
        const auto root = fixture.write(name.c_str(), "[Overlay]\nMargin=" + invalid_numbers[i] + "\n");
        REQUIRE(defaults(load_settings(root.c_str())));
    }

    const auto corrupt = fixture.write(L"corrupt", std::string("\x00\xff\x01\x80\x00\x02", 6));
    REQUIRE(defaults(load_settings(corrupt.c_str())));
    const auto oversized = fixture.write(L"oversized",
        "[Overlay]\nEnabled=0\nDetailed=1\n" + std::string(65536, 'x'));
    REQUIRE(defaults(load_settings(oversized.c_str())));
    const auto unrelated = fixture.write(L"unrelated", "[AnotherPanel]\nEnabled=0\nDetailed=1\n");
    REQUIRE(defaults(load_settings(unrelated.c_str())));

    // A caller cannot accidentally read an unrelated cwd configuration.
    const auto original_directory = fs::current_path();
    try {
        fs::current_path(fixture.directory);
        REQUIRE(defaults(load_settings(L"\u041d\u0430\u0441\u0442\u0440\u043e\u0439\u043a\u0438")));
        fs::current_path(original_directory);
    } catch (...) {
        fs::current_path(original_directory);
        throw;
    }
}

void key_cases() {
    Fixture fixture;
    for (unsigned number = 1; number <= 24; ++number) {
        const auto label = "F" + std::to_string(number);
        const auto name = L"function-" + std::to_wstring(number);
        const auto root = fixture.write(name.c_str(), "[Overlay]\nToggleKey=" + label + "\n");
        const auto settings = load_settings(root.c_str());
        REQUIRE(settings.toggle_key == VK_F1 + number - 1);
        REQUIRE(describe(nullptr, false, settings.toggle_key).hint
            == L"F" + std::to_wstring(number) + L"  HIDE / SHOW");
    }
    struct KeyCase { const char* text; unsigned value; const wchar_t* label; };
    const KeyCase cases[] = {
        {"home", VK_HOME, L"HOME"}, {"END", VK_END, L"END"},
        {"Insert", VK_INSERT, L"INSERT"}, {"delete", VK_DELETE, L"DELETE"},
        {"PageUp", VK_PRIOR, L"PAGEUP"}, {"PAGEDOWN", VK_NEXT, L"PAGEDOWN"},
        {"Pause", VK_PAUSE, L"PAUSE"}, {"Space", VK_SPACE, L"SPACE"},
        {"Escape", VK_ESCAPE, L"ESCAPE"}, {"tab", VK_TAB, L"TAB"},
        {"ScrollLock", VK_SCROLL, L"SCROLLLOCK"}, {"ins", VK_INSERT, L"INSERT"},
        {"del", VK_DELETE, L"DELETE"}, {"pgup", VK_PRIOR, L"PAGEUP"},
        {"pgdn", VK_NEXT, L"PAGEDOWN"}, {"esc", VK_ESCAPE, L"ESCAPE"},
        {"a", 'A', L"A"}, {"z", 'Z', L"Z"}, {"0", '0', L"0"}, {"9", '9', L"9"}
    };
    for (size_t i = 0; i != std::size(cases); ++i) {
        const auto name = L"named-" + std::to_wstring(i);
        const auto root = fixture.write(name.c_str(), std::string("[Overlay]\nToggleKey=") + cases[i].text + "\n");
        const auto settings = load_settings(root.c_str());
        REQUIRE(settings.toggle_key == cases[i].value);
        REQUIRE(describe(nullptr, true, settings.toggle_key).hint
            == std::wstring(cases[i].label) + L"  HIDE / SHOW");
    }
    const std::vector<std::string> invalid{
        "", "F0", "F25", "F01", "F-1", "F+1", "F1x", "F1.0", "F99999",
        "CTRL", "ALT", "SHIFT", "CTRL+F3", "MOUSE1", "0x72", "F 3", std::string(100, 'F')
    };
    for (size_t i = 0; i != invalid.size(); ++i) {
        const auto name = L"bad-key-" + std::to_wstring(i);
        const auto root = fixture.write(name.c_str(), "[Overlay]\nToggleKey=" + invalid[i] + "\n");
        REQUIRE(defaults(load_settings(root.c_str())));
    }
    REQUIRE(describe(nullptr, false, 0).hint == L"F3  HIDE / SHOW");
}

void configuration_creation_cases() {
    Fixture fixture;
    const auto module = fixture.directory / L"module";
    REQUIRE(fs::create_directory(module));
    const auto path = module / L"ScriptHookVI.ini";
    REQUIRE(defaults(prepare_settings(module.c_str(), nullptr)));
    REQUIRE(fs::is_regular_file(path));
    const auto generated = read_file(path);
    for (const auto* key : {"[Overlay]", "Enabled=1", "Detailed=0", "ToggleKey=F3",
            "StartVisible=1", "Margin=12", "Opacity=224", "AnimationDurationMs=200",
            "ShowActivity=1", "ShowHealth=1", "AnimationMode=unfold"})
        REQUIRE(generated.find(key) != std::string::npos);
    REQUIRE(defaults(load_settings(module.c_str())));
    REQUIRE(defaults(prepare_settings(module.c_str(), nullptr)));
    REQUIRE(read_file(path) == generated);

    const std::string customized = "; user comments are retained byte-for-byte\r\n"
        "[Overlay]\r\nEnabled=0\r\nDetailed=1\r\nToggleKey=Insert\r\n"
        "StartVisible=0\r\nMargin=30\r\nOpacity=180\r\nAnimationDurationMs=400\r\n"
         "ShowActivity=0\r\nShowHealth=0\r\nAnimationMode=fade\r\n"
        "[OtherSettings]\r\nKeepThis=value\r\n";
    const auto adjacent = fixture.write(L"adjacent", customized);
    const auto legacy = fixture.write(L"legacy", "[Overlay]\nToggleKey=F12\nMargin=42\n");
    auto settings = prepare_settings(adjacent.c_str(), legacy.c_str());
    REQUIRE(!settings.enabled && settings.detailed && !settings.start_visible);
    REQUIRE(settings.toggle_key == VK_INSERT && settings.margin == 30
        && settings.opacity == 180 && settings.animation_duration_ms == 400
        && !settings.show_activity && !settings.show_health && settings.animation_mode == sunward::sdk::RevealStyle::fade);
    REQUIRE(read_file(adjacent / L"ScriptHookVI.ini") == customized);

    const auto migration = fixture.directory / L"migration";
    REQUIRE(fs::create_directory(migration));
    const auto legacy_bytes = read_file(legacy / L"ScriptHookVI.ini");
    settings = prepare_settings(migration.c_str(), legacy.c_str());
    REQUIRE(settings.toggle_key == VK_F12 && settings.margin == 42);
    REQUIRE(load_settings(migration.c_str()).toggle_key == VK_F12);
    REQUIRE(read_file(migration / L"ScriptHookVI.ini").find("ToggleKey=F12") != std::string::npos);
    REQUIRE(read_file(legacy / L"ScriptHookVI.ini") == legacy_bytes);
    REQUIRE(prepare_settings(legacy.c_str(), legacy.c_str()).toggle_key == VK_F12);
    REQUIRE(read_file(legacy / L"ScriptHookVI.ini") == legacy_bytes);

    // Missing or malformed module directories cannot create cwd files/parents.
    REQUIRE(defaults(prepare_settings(nullptr, nullptr)));
    REQUIRE(defaults(prepare_settings(L"relative", nullptr)));
    const auto missing = fixture.directory / L"missing" / L"nested";
    REQUIRE(defaults(prepare_settings(missing.c_str(), nullptr)));
    settings = prepare_settings(missing.c_str(), legacy.c_str());
    REQUIRE(settings.toggle_key == VK_F12 && settings.margin == 42);
    REQUIRE(!fs::exists(missing.parent_path()));
    const auto occupied = fixture.directory / L"occupied";
    REQUIRE(fs::create_directory(occupied));
    REQUIRE(fs::create_directory(occupied / L"ScriptHookVI.ini"));
    REQUIRE(defaults(prepare_settings(occupied.c_str(), legacy.c_str())));
    REQUIRE(fs::is_directory(occupied / L"ScriptHookVI.ini"));

    // Read-only user files are usable and never rewritten to insert defaults.
    const auto existing = adjacent / L"ScriptHookVI.ini";
    REQUIRE(SetFileAttributesW(existing.c_str(), FILE_ATTRIBUTE_READONLY));
    settings = prepare_settings(adjacent.c_str(), legacy.c_str());
    REQUIRE(settings.toggle_key == VK_INSERT);
    REQUIRE(read_file(existing) == customized);
    REQUIRE(SetFileAttributesW(existing.c_str(), FILE_ATTRIBUTE_NORMAL));

    // A competing create wins atomically; all callers see one complete file.
    const auto raced = fixture.directory / L"raced";
    REQUIRE(fs::create_directory(raced));
    Settings first, second;
    std::thread a([&] { first = prepare_settings(raced.c_str(), adjacent.c_str()); });
    std::thread b([&] { second = prepare_settings(raced.c_str(), legacy.c_str()); });
    a.join(); b.join();
    settings = load_settings(raced.c_str());
    REQUIRE(settings.toggle_key == VK_INSERT || settings.toggle_key == VK_F12);
    REQUIRE(first.toggle_key == settings.toggle_key && second.toggle_key == settings.toggle_key);
    const auto raced_bytes = read_file(raced / L"ScriptHookVI.ini");
    REQUIRE(raced_bytes.find("AnimationDurationMs=") != std::string::npos);
    size_t entries = 0;
    for (const auto& entry : fs::directory_iterator(raced)) {
        REQUIRE(entry.path().filename() == L"ScriptHookVI.ini");
        ++entries;
    }
    REQUIRE(entries == 1); // No unfinished temporary file remains.
}

void status_cases() {
    SunwardHookStatsV2 stats{};
    stats.v1.size = sizeof(stats);
    stats.v1.abi = SUNWARD_SCRIPT_ABI;
    stats.v1.version = SUNWARD_HOOK_VERSION;
    stats.v1.loaded = 2;
    stats.v1.discovered = 3;
    stats.tasks_queued = 9;
    stats.tasks_executed = 7;
    stats.services_called = 4;
    stats.v1.tick_active = 1;
    SunwardHookStatsV3 health{};
    REQUIRE(describe_health(nullptr)==L"Frame / input: no telemetry");
    health.v2.v1.size=sizeof(health);health.v2.v1.abi=SUNWARD_SCRIPT_ABI;
    REQUIRE(describe_health(&health)==L"Session: inactive");
    health.session_flags=SUNWARD_SESSION_ACTIVE;
    REQUIRE(describe_health(&health)==L"Frame: WAIT | Input: WAIT");
    health.session_flags|=SUNWARD_SESSION_FRAME_OBSERVED|SUNWARD_SESSION_INPUT_OBSERVED;
    health.last_tick_age_ms=100;health.last_input_age_ms=100;
    REQUIRE(describe_health(&health)==L"Frame: LIVE | Input: UNAVAILABLE");
    health.session_flags|=SUNWARD_SESSION_INPUT_AVAILABLE;
    REQUIRE(describe_health(&health)==L"Frame: LIVE | Input: LIVE");
    health.last_tick_age_ms=2501;health.last_input_age_ms=2501;
    REQUIRE(describe_health(&health)==L"Frame: STALE | Input: STALE");
    health.v2.v1.size=sizeof(SunwardHookStatsV2);
    REQUIRE(describe_health(&health)==L"Frame / input: no telemetry");
    auto text = describe(&stats, false);
    REQUIRE(text.status == L"v0.4.15 | ABI 1 | LOADED");
    REQUIRE(text.summary == L"Loaded 2 ASI | Tick-active 1");
    REQUIRE(text.hint == L"F3  HIDE / SHOW");
    REQUIRE(text.activity == L"Found 3 | Tasks 7/9 | Svc 4");
    REQUIRE(text.detail.empty() && !text.warning);
    REQUIRE(describe(&stats, false, VK_F3, false).activity.empty());
    text = describe(&stats, true);
    REQUIRE(text.detail == L"Rejected 0 | Quarantined 0 | Errors 0");
    REQUIRE(text.summary == L"Loaded 2 ASI | Tick-active 1");
    REQUIRE(text.hint == L"F3  HIDE / SHOW");
    REQUIRE(!text.warning);

    // LOADED denotes the host/module state; initialization-only ASIs need not
    // provide a Tick handler. Neither count is a callback frequency or FPS.
    stats.v1.tick_active = 0;
    text = describe(&stats, false);
    REQUIRE(text.summary == L"Loaded 2 ASI | Tick-active 0" && !text.warning);
    stats.v1.loaded = 0;
    text = describe(&stats, false);
    REQUIRE(text.status == L"v0.4.15 | ABI 1 | LOADED");
    REQUIRE(text.summary == L"Loaded 0 ASI | Tick-active 0");
    REQUIRE(!text.warning);
    stats.v1.loaded = 2;
    stats.v1.tick_active = 1;
    stats.v1.rejected = 1;
    text = describe(&stats, false);
    REQUIRE(text.status == L"v0.4.15 | ABI 1 | CHECK LOG" && text.warning);
    REQUIRE(text.summary == L"Loaded 2 ASI | Tick-active 1");
    // A compact card must still explain an unhealthy state.
    REQUIRE(text.detail == L"Rejected 1 | Quarantined 0 | Errors 0");
    REQUIRE(text.hint == L"F3  HIDE / SHOW");
    stats.v1.rejected = 0;
    stats.v1.quarantined = 1;
    text = describe(&stats, false);
    REQUIRE(text.warning && text.detail == L"Rejected 0 | Quarantined 1 | Errors 0");
    stats.v1.quarantined = 0;
    stats.v1.callback_errors = 3;
    stats.task_errors = 2;
    text = describe(&stats, true);
    REQUIRE(text.warning && text.detail == L"Rejected 0 | Quarantined 0 | Errors 3");
    stats.v1.callback_errors = 0;
    stats.task_errors = 1;
    text = describe(&stats, true);
    REQUIRE(text.warning && text.detail == L"Rejected 0 | Quarantined 0 | Errors 1");

    stats.v1.size = sizeof(SunwardHookStatsV1);
    text = describe(&stats, false); // V1 never reads the V2 tail.
    REQUIRE(!text.warning && text.detail.empty());
    REQUIRE(text.summary == L"Loaded 2 ASI | Tick-active 1");
    REQUIRE(text.activity == L"Ticks 0 | Callbacks 0");
    stats.v1.size = sizeof(SunwardHookStatsV1) + 1;
    REQUIRE(!describe(&stats, false).warning); // An incomplete V2 tail is ignored.
    stats.v1.size = sizeof(stats);
    stats.v1.loaded = std::numeric_limits<std::uint32_t>::max();
    stats.v1.tick_active = std::numeric_limits<std::uint32_t>::max();
    stats.v1.rejected = std::numeric_limits<std::uint32_t>::max();
    stats.v1.quarantined = std::numeric_limits<std::uint32_t>::max();
    stats.v1.callback_errors = std::numeric_limits<std::uint64_t>::max();
    stats.task_errors = std::numeric_limits<std::uint64_t>::max();
    text = describe(&stats, true);
    REQUIRE(text.status == L"v0.4.15 | ABI 1 | CHECK LOG");
    REQUIRE(text.summary == L"Loaded 9999+ ASI | Tick-active 9999+");
    REQUIRE(text.detail == L"Rejected 99+ | Quarantined 99+ | Errors 99+");
    REQUIRE(text.status.size() < 48 && text.summary.size() < 48 && text.detail.size() < 48);
    REQUIRE(text.activity.size() < 48);
    REQUIRE(text.hint == L"F3  HIDE / SHOW");

    text = describe(nullptr, true);
    REQUIRE(text.warning && text.status == L"v0.4.15 | ABI 1 | STATUS UNAVAILABLE");
    REQUIRE(text.summary == L"Waiting for host statistics" && text.detail.empty()
        && text.activity.empty());
    REQUIRE(text.hint == L"F3  HIDE / SHOW");
    REQUIRE(describe(nullptr, false).summary == text.summary);
    REQUIRE(describe(nullptr, false).detail.empty());
    stats.v1.size = 0;
    REQUIRE(describe(&stats, false).status == text.status);
    stats.v1.size = sizeof(SunwardHookStatsV1) - 1;
    REQUIRE(describe(&stats, true).summary == text.summary);
    stats.v1.size = sizeof(stats);
    stats.v1.abi = SUNWARD_SCRIPT_ABI + 1;
    REQUIRE(describe(&stats, false).status == text.status);
    REQUIRE(describe(&stats, true).summary == text.summary);
    REQUIRE(describe(&stats, true).detail.empty());
}

void visibility_cases() {
    VisibilityToggle toggle;
    REQUIRE(toggle.visible());
    REQUIRE(!toggle.update(true, false));
    REQUIRE(toggle.update(true, true));
    REQUIRE(!toggle.visible());
    for (unsigned sample = 0; sample != 20; ++sample) {
        REQUIRE(!toggle.update(true, true)); // A held/auto-repeat key toggles once.
        REQUIRE(!toggle.visible());
    }
    REQUIRE(!toggle.update(true, false));
    REQUIRE(toggle.update(true, true)); // Polling continues while hidden.
    REQUIRE(toggle.visible());

    // Keystrokes in another application cannot change the panel's state.
    REQUIRE(!toggle.update(false, false));
    REQUIRE(!toggle.update(false, true));
    REQUIRE(!toggle.update(false, false));
    REQUIRE(!toggle.update(false, true));
    REQUIRE(toggle.visible());
    REQUIRE(!toggle.update(true, true)); // The key was already held on focus return.
    REQUIRE(!toggle.update(true, true));
    REQUIRE(toggle.visible());
    REQUIRE(!toggle.update(true, false));
    REQUIRE(toggle.update(true, true));
    REQUIRE(!toggle.visible());

    // Recovery can disarm input without discarding the user's hidden state.
    REQUIRE(!toggle.update(false, true));
    REQUIRE(!toggle.update(true, true));
    REQUIRE(!toggle.visible());
    REQUIRE(!toggle.update(true, false));
    REQUIRE(toggle.update(true, true));
    REQUIRE(toggle.visible());

    // Focus and a down key can first appear in the same sampling interval.
    // This is not a trusted foreground rising edge until release is observed.
    REQUIRE(!toggle.update(false, false));
    REQUIRE(!toggle.update(true, true));
    REQUIRE(toggle.visible());
    REQUIRE(!toggle.update(true, false));
    REQUIRE(toggle.update(true, true));
    REQUIRE(!toggle.visible());

    toggle.reset();
    REQUIRE(toggle.visible());
    REQUIRE(!toggle.update(true, true)); // Do not react to a key held at startup.
    REQUIRE(!toggle.update(true, true));
    REQUIRE(toggle.visible());
    REQUIRE(!toggle.update(true, false));
    REQUIRE(toggle.update(true, true));
    REQUIRE(!toggle.visible());
    toggle.reset(false);
    REQUIRE(!toggle.visible());
    REQUIRE(!toggle.update(true, true));
    REQUIRE(!toggle.visible());
    REQUIRE(!toggle.update(true, false));
    REQUIRE(toggle.update(true, true));
    REQUIRE(toggle.visible());
}

void animation_cases() {
    RevealAnimation animation;
    REQUIRE(RevealAnimation::duration_ms == 200);
    REQUIRE(animation.progress() == 0.0 && !animation.active());
    REQUIRE(animation.sample(500) == 0.0 && !animation.active());

    animation.set_target(true, 1000);
    REQUIRE(animation.progress() == 0.0 && animation.active());
    REQUIRE(animation.sample(1050) == 0.15625); // Eased quarter, not linear 0.25.
    REQUIRE(animation.sample(1100) == 0.5);
    REQUIRE(animation.sample(1150) == 0.84375);
    REQUIRE(animation.sample(1200) == 1.0 && !animation.active());
    REQUIRE(animation.sample(1200) == 1.0 && !animation.active());
    REQUIRE(animation.sample(5000) == 1.0 && !animation.active()); // Stable idle.

    animation.reset(false, 6000);
    animation.set_target(true, 6000);
    const double opening = animation.sample(6080);
    REQUIRE(opening > 0.0 && opening < 1.0 && animation.active());
    animation.set_target(false, 6080);
    REQUIRE(animation.progress() == opening && animation.active());
    const double closing = animation.sample(6120);
    REQUIRE(closing > 0.0 && closing < opening);
    animation.set_target(true, 6120); // A second F3 reverses the partial close.
    REQUIRE(animation.progress() == closing && animation.active());
    REQUIRE(animation.sample(6180) == 0.5);
    REQUIRE(animation.sample(6280) == 1.0 && !animation.active());

    // A target change samples the OLD direction up to the event timestamp.
    animation.reset(false, 7000);
    animation.set_target(true, 7000);
    REQUIRE(animation.sample(7050) == 0.15625);
    animation.set_target(false, 7100);
    REQUIRE(animation.progress() == 0.5);
    REQUIRE(animation.sample(7150) == 0.15625);
    REQUIRE(animation.sample(7200) == 0.0 && !animation.active());
    REQUIRE(animation.sample(9000) == 0.0 && !animation.active());

    // Repeated/backwards timestamps never rewind the stored clock or phase.
    animation.reset(false, 10000);
    animation.set_target(true, 10000);
    REQUIRE(animation.sample(10100) == 0.5);
    REQUIRE(animation.sample(10050) == 0.5);
    REQUIRE(animation.sample(10100) == 0.5);
    REQUIRE(animation.sample(10150) == 0.84375);
    animation.set_target(false, 10120);
    REQUIRE(animation.progress() == 0.84375);
    REQUIRE(animation.sample(10140) == 0.84375);
    REQUIRE(animation.sample(10200) == 0.5);
    REQUIRE(animation.sample(10300) == 0.0 && !animation.active());

    // Endpoints are independent of sampling cadence, without float drift.
    animation.reset(false, 11000);
    animation.set_target(true, 11000);
    double previous = 0.0;
    for (std::uint64_t elapsed = 1; elapsed < RevealAnimation::duration_ms; ++elapsed) {
        const double current = animation.sample(11000 + elapsed);
        REQUIRE(current > previous && current < 1.0);
        previous = current;
    }
    REQUIRE(animation.sample(11200) == 1.0 && !animation.active());
    animation.set_target(false, 11200);
    REQUIRE(animation.sample(11400) == 0.0 && !animation.active());

    animation.reset(true, 12000);
    REQUIRE(animation.progress() == 1.0 && !animation.active());
    REQUIRE(animation.sample(13000) == 1.0 && !animation.active());
    animation.reset();
    animation.set_target(true, 0);
    REQUIRE(animation.sample(std::numeric_limits<std::uint64_t>::max()) == 1.0);
    REQUIRE(!animation.active());

    animation.configure(800);
    animation.reset(false, 20000);
    animation.set_target(true, 20000);
    REQUIRE(animation.sample(20200) == 0.15625);
    REQUIRE(animation.sample(20400) == 0.5);
    animation.set_target(false, 20400);
    REQUIRE(animation.sample(20800) == 0.0 && !animation.active());
    animation.set_target(true, 20800);
    REQUIRE(animation.sample(21600) == 1.0 && !animation.active());

    animation.configure(0);
    animation.reset(false, 22000);
    REQUIRE(animation.progress() == 0.0 && !animation.active());
    animation.set_target(true, 22000);
    REQUIRE(animation.progress() == 1.0 && !animation.active());
    animation.set_target(false, 22000);
    REQUIRE(animation.progress() == 0.0 && !animation.active());
    animation.reset(true, 23000);
    REQUIRE(animation.progress() == 1.0 && !animation.active());
    animation.configure(2000);
    REQUIRE(animation.progress() == 1.0 && !animation.active());
    animation.set_target(false, 23000);
    REQUIRE(animation.sample(24000) == 0.5);
    REQUIRE(animation.sample(25000) == 0.0 && !animation.active());
    animation.configure(2001); // Defensive invalid API value uses default.
    animation.set_target(true, 25000);
    REQUIRE(animation.sample(25200) == 1.0 && !animation.active());
}

} // namespace

int main() {
    try {
        settings_cases();
        key_cases();
        configuration_creation_cases();
        status_cases();
        visibility_cases();
        animation_cases();
        std::cout << "overlay settings, diagnostics, visibility and reveal animation PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
