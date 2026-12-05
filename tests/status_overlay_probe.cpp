#include "../src/status_overlay.h"
#include "../src/status_overlay_anchor.h"

#include <windows.h>
#include <atomic>
#include <cwchar>
#include <iostream>
#include <initializer_list>

namespace {
using namespace sunward::status_overlay;
std::atomic<bool> reader_alive{false};
std::atomic<unsigned> reader_calls{0}, reader_after_stop{0};
int32_t __cdecl test_stats(SunwardHookStatsV1* out, uint32_t size) {
    reader_calls.fetch_add(1, std::memory_order_relaxed);
    if (!reader_alive.load(std::memory_order_acquire)) {
        reader_after_stop.fetch_add(1, std::memory_order_relaxed);
        return SUNWARD_NOT_READY;
    }
    if (!out || size < sizeof(*out)) return SUNWARD_INVALID_ARGUMENT;
    *out = {};
    out->size = sizeof(*out);
    out->abi = SUNWARD_SCRIPT_ABI;
    out->version = SUNWARD_HOOK_VERSION;
    out->loaded = 2;
    return SUNWARD_OK;
}
struct TestWindows {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    const wchar_t* classes[4] = {
        L"sgaWindowClass", L"ScarlettPort", L"SunwardDeveloperConsoleV1",
        L"SunwardIndependentMonitor"
    };
    HWND windows[8]{};
    unsigned registered = 0;
    unsigned count = 0;
    bool setup() {
        for (auto name : classes) {
            WNDCLASSW cls{};
            cls.hInstance = instance;
            cls.lpszClassName = name;
            cls.lpfnWndProc = DefWindowProcW;
            if (!RegisterClassW(&cls)) return false;
            ++registered;
        }
        return true;
    }
    HWND create(const wchar_t* name, DWORD ex, int x, int y, int w, int h) {
        if (count >= _countof(windows)) return nullptr;
        HWND hwnd = CreateWindowExW(ex, name, L"", WS_POPUP,
            x, y, w, h, nullptr, nullptr, instance, nullptr);
        if (hwnd) {
            windows[count++] = hwnd;
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        }
        return hwnd;
    }
    void destroy(HWND hwnd) {
        for (auto& item : windows) {
            if (item == hwnd) {
                DestroyWindow(item);
                item = nullptr;
                return;
            }
        }
    }
    ~TestWindows() {
        for (auto hwnd : windows) if (hwnd) DestroyWindow(hwnd);
        for (unsigned i = 0; i < registered; ++i) UnregisterClassW(classes[i], instance);
    }
};

bool same_point(POINT a, POINT b) {
    return a.x == b.x && a.y == b.y;
}

#define REQUIRE(x) do { if (!(x)) { std::cerr << "FAIL anchor: " #x "\n"; return false; } } while (0)
bool test_fixed_anchor() {
    TestWindows fixture;
    REQUIRE(fixture.setup());
    HWND game = fixture.create(L"sgaWindowClass", 0, 40, 60, 1200, 800);
    HWND console = fixture.create(L"SunwardDeveloperConsoleV1",
        WS_EX_TOOLWINDOW | WS_EX_LAYERED, 64, 84, 1000, 500);
    HWND monitor = fixture.create(L"SunwardIndependentMonitor", 0, 80, 100, 1600, 1000);
    HWND tool_with_game_class = fixture.create(L"ScarlettPort",
        WS_EX_TOOLWINDOW, 20, 20, 1400, 900);
    REQUIRE(game && console && monitor && tool_with_game_class);
    REQUIRE(anchor::is_game_window(game));
    REQUIRE(!anchor::is_game_window(console));
    REQUIRE(!anchor::is_game_window(monitor));
    REQUIRE(!anchor::is_game_window(tool_with_game_class));

    POINT initial{};
    REQUIRE(anchor::position(game, initial));
    POINT expected{12, 800 - 48 - 12};
    REQUIRE(ClientToScreen(game, &expected));
    REQUIRE(same_point(initial, expected));

    // Foreground is passed explicitly: no need to take focus from the user
    // or depend on Windows foreground-lock policy in an automated test.
    HWND selected = anchor::select(nullptr, console);
    REQUIRE(selected == game);
    for (unsigned i = 0; i < 32; ++i) {
        for (HWND focus : {console, monitor, tool_with_game_class, game}) {
            selected = anchor::select(selected, focus);
            REQUIRE(selected == game);
            POINT actual{};
            REQUIRE(anchor::position(selected, actual));
            REQUIRE(same_point(actual, initial));
        }
    }

    REQUIRE(SetWindowPos(console, nullptr, 100, 20, 700, 300,
        SWP_NOACTIVATE | SWP_NOZORDER));
    REQUIRE(anchor::select(selected, console) == game);
    POINT actual{};
    REQUIRE(anchor::position(selected, actual));
    REQUIRE(same_point(actual, initial));
    REQUIRE(anchor::select(selected, nullptr) == nullptr);

    // A real resize changes the game client bottom; moving the console does not.
    REQUIRE(SetWindowPos(game, nullptr, 50, 70, 1000, 700,
        SWP_NOACTIVATE | SWP_NOZORDER));
    REQUIRE(anchor::select(selected, console) == game);
    REQUIRE(anchor::position(selected, actual));
    expected = POINT{12, 700 - 48 - 12};
    REQUIRE(ClientToScreen(game, &expected));
    REQUIRE(same_point(actual, expected));
    REQUIRE(!same_point(actual, initial));

    ShowWindow(game, SW_HIDE);
    REQUIRE(anchor::select(selected, console) == nullptr);
    ShowWindow(game, SW_SHOWNOACTIVATE);
    REQUIRE(anchor::select(selected, console) == game);
    fixture.destroy(game);
    REQUIRE(anchor::select(selected, console) == nullptr);
    HWND replacement = fixture.create(L"ScarlettPort", 0, 20, 40, 1100, 750);
    REQUIRE(replacement);
    REQUIRE(anchor::select(selected, console) == replacement);
    REQUIRE(anchor::select(nullptr, replacement) == replacement);
    std::cout << "fixed game anchor: 128 focus changes, console move, game resize, hide and replacement PASS\n";
    return true;
}

bool test_anchor_geometry() {
    TestWindows fixture;
    REQUIRE(fixture.setup());
    HWND game = fixture.create(L"sgaWindowClass", 0, -1600, -1000, 286, 48);
    HWND console = fixture.create(L"SunwardDeveloperConsoleV1",
        WS_EX_TOOLWINDOW, 20, 20, 300, 200);
    REQUIRE(game && console);

    // Selection keeps the game identity even when the default 12-pixel gap
    // cannot fit. Only final placement applies the configured/scaled metrics.
    REQUIRE(anchor::select(nullptr, game) == game);
    REQUIRE(anchor::select(nullptr, console) == game);
    REQUIRE(anchor::select(game, console) == game);
    POINT actual{};
    REQUIRE(anchor::position(game, actual, 286, 48, 0));
    POINT expected{};
    REQUIRE(ClientToScreen(game, &expected));
    REQUIRE(same_point(actual, expected));
    REQUIRE(actual.x < 0 && actual.y < 0);
    REQUIRE(!anchor::position(game, actual));

    REQUIRE(SetWindowPos(game, nullptr, -1600, -1000, 1400, 900,
        SWP_NOACTIVATE | SWP_NOZORDER));
    for (int dpi : {96, 120, 144, 192, 384}) {
        const int panel_width = MulDiv(286, dpi, 96);
        const int panel_height = MulDiv(68, dpi, 96);
        const int gap = MulDiv(12, dpi, 96);
        REQUIRE(anchor::position(game, actual, panel_width, panel_height, gap));
        expected = POINT{gap, 900 - panel_height - gap};
        REQUIRE(ClientToScreen(game, &expected));
        REQUIRE(same_point(actual, expected));
        REQUIRE(actual.x < 0 && actual.y < 0);
    }
    REQUIRE(!anchor::position(game, actual, 0, 48, 0));
    REQUIRE(!anchor::position(game, actual, 286, -1, 0));
    REQUIRE(!anchor::position(game, actual, 286, 48, -1));
    REQUIRE(!anchor::position(game, actual, 286, 48, 385));
    REQUIRE(SetWindowPos(game, nullptr, -1600, -1000, 285, 48,
        SWP_NOACTIVATE | SWP_NOZORDER));
    REQUIRE(anchor::select(game, console) == game);
    REQUIRE(!anchor::position(game, actual, 286, 48, 0));
    REQUIRE(SetWindowPos(game, nullptr, -1600, -1000, 286, 47,
        SWP_NOACTIVATE | SWP_NOZORDER));
    REQUIRE(anchor::select(nullptr, console) == game);
    REQUIRE(!anchor::position(game, actual, 286, 48, 0));
    std::cout << "configured anchor: zero margin, negative coordinates, scaled geometry and too-small clients PASS\n";
    return true;
}

struct OverlaySearch {
    HWND window = nullptr;
    unsigned count = 0;
};

BOOL CALLBACK find_overlay(HWND window, LPARAM opaque) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    wchar_t name[128]{};
    constexpr wchar_t prefix[] = L"ScriptHookVIStatusOverlayV1_";
    if (GetClassNameW(window, name, static_cast<int>(_countof(name)))
        && std::wcsncmp(name, prefix, _countof(prefix) - 1) == 0) {
        auto& search = *reinterpret_cast<OverlaySearch*>(opaque);
        search.window = window;
        ++search.count;
    }
    return TRUE;
}

bool test_layered_window() {
    OverlaySearch search;
    REQUIRE(EnumWindows(find_overlay, reinterpret_cast<LPARAM>(&search)));
    REQUIRE(search.count == 1 && search.window);
    const LONG_PTR required = WS_EX_LAYERED | WS_EX_TRANSPARENT
        | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    REQUIRE((GetWindowLongPtrW(search.window, GWL_EXSTYLE) & required) == required);
    REQUIRE((GetWindowLongPtrW(search.window, GWL_STYLE) & WS_POPUP) != 0);
    COLORREF key = 0;
    BYTE opacity = 0;
    DWORD flags = 0;
    // This API fails for UpdateLayeredWindow surfaces, by contract. A success
    // would mean the old whole-window-alpha/color-key mode has returned.
    REQUIRE(!GetLayeredWindowAttributes(search.window, &key, &opacity, &flags));
    DWORD_PTR result = 0;
    REQUIRE(SendMessageTimeoutW(search.window, WM_NCHITTEST, 0, 0,
        SMTO_ABORTIFHUNG, 1000, &result));
    REQUIRE(static_cast<LRESULT>(result) == HTTRANSPARENT);
    REQUIRE(SendMessageTimeoutW(search.window, WM_MOUSEACTIVATE, 0, 0,
        SMTO_ABORTIFHUNG, 1000, &result));
    REQUIRE(result == MA_NOACTIVATE);
    return true;
}

bool test_overlay_stopped() {
    OverlaySearch search;
    REQUIRE(EnumWindows(find_overlay, reinterpret_cast<LPARAM>(&search)));
    REQUIRE(search.count == 0);
    return true;
}

bool test_reader_stopped() {
    const auto previous_calls = reader_calls.load(std::memory_order_acquire);
    reader_alive.store(false, std::memory_order_release);
    for (unsigned sample = 0; sample < 3; ++sample) {
        REQUIRE(ensure()); // A deliberate stop remains a healthy inactive state.
        Sleep(10);
        REQUIRE(test_overlay_stopped());
    }
    REQUIRE(reader_calls.load(std::memory_order_acquire) == previous_calls);
    REQUIRE(reader_after_stop.load(std::memory_order_acquire) == 0);
    return true;
}

bool test_worker_recovery() {
    OverlaySearch previous;
    REQUIRE(EnumWindows(find_overlay, reinterpret_cast<LPARAM>(&previous)));
    REQUIRE(previous.count == 1 && previous.window);
    const auto previous_calls = reader_calls.load(std::memory_order_acquire);
    // Close only our synthetic overlay window. Unlike stop(), this leaves the
    // overlay enabled and its statistics reader valid for automatic recovery.
    REQUIRE(PostMessageW(previous.window, WM_CLOSE, 0, 0));
    const auto close_deadline = GetTickCount64() + 2000;
    while (IsWindow(previous.window) && GetTickCount64() < close_deadline) Sleep(10);
    REQUIRE(!IsWindow(previous.window));

    const auto recovery_deadline = GetTickCount64() + 3000;
    bool recovered = false;
    do {
        const bool healthy = ensure();
        OverlaySearch current;
        REQUIRE(EnumWindows(find_overlay, reinterpret_cast<LPARAM>(&current)));
        if (healthy && current.count == 1
            && reader_calls.load(std::memory_order_acquire) > previous_calls) {
            recovered = true;
            break;
        }
        Sleep(10);
    } while (GetTickCount64() < recovery_deadline);
    REQUIRE(recovered);
    REQUIRE(test_layered_window());
    return true;
}
#undef REQUIRE
} // namespace

int main() {
    struct StopOnExit { ~StopOnExit() { sunward::status_overlay::stop(); } } stop_on_exit;
    if (!test_fixed_anchor() || !test_anchor_geometry()) return 1;
    constexpr unsigned cycles = 16;
    for (unsigned iteration = 0; iteration < cycles; ++iteration) {
        reader_alive.store(true, std::memory_order_release);
        const auto previous_calls = reader_calls.load(std::memory_order_acquire);
        if (!sunward::status_overlay::start(test_stats)) {
            std::cerr << "FAIL: overlay start, iteration=" << iteration
                      << " win32=" << sunward::status_overlay::last_error() << "\n";
            return 1;
        }
        if (!sunward::status_overlay::ensure() || !sunward::status_overlay::start(test_stats)
            || reader_calls.load(std::memory_order_acquire) <= previous_calls) {
            std::cerr << "FAIL: healthy overlay was not idempotent, iteration=" << iteration
                      << " win32=" << sunward::status_overlay::last_error() << "\n";
            return 1;
        }
        if (!test_layered_window()) return 1;

        sunward::status_overlay::stop();
        if (!test_overlay_stopped() || !test_reader_stopped()) return 1;
    }
    constexpr unsigned recovery_cycles = 4;
    for (unsigned iteration = 0; iteration < recovery_cycles; ++iteration) {
        reader_alive.store(true, std::memory_order_release);
        if (!sunward::status_overlay::start(test_stats) || !test_worker_recovery()) return 1;
        sunward::status_overlay::stop();
        if (!test_overlay_stopped() || !test_reader_stopped()) return 1;
    }
    std::cout << "overlay lifecycle cycles=" << cycles << ", recovery cycles="
              << recovery_cycles << ", reader lifetime after stop PASS\n";
    return 0;
}
