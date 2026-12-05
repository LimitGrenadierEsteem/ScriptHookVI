#pragma once

#include <windows.h>
#include <cwchar>
#include <cstdint>

namespace sunward::status_overlay::anchor {

inline constexpr int width = 286;
inline constexpr int height = 48;
inline constexpr int margin = 12;

// Match the Runtime's title_window_class contract. An ASI tool window may
// receive keyboard focus but is never a presentation surface.
inline bool is_game_window(HWND hwnd) noexcept {
    if (!hwnd || !IsWindow(hwnd) || GetAncestor(hwnd, GA_ROOT) != hwnd)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return false;
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
    wchar_t cls[128]{};
    if (!GetClassNameW(hwnd, cls, static_cast<int>(sizeof(cls) / sizeof(cls[0])))) return false;
    return std::wcscmp(cls, L"sgaWindowClass") == 0 ||
           std::wcscmp(cls, L"ScarlettPort") == 0;
}

// Anchor discovery must not depend on default panel metrics: a zero-margin
// compact card may fit where the defaults do not, and a high-DPI card may need
// to stay hidden until the same game client becomes large enough again.
inline bool available(HWND hwnd, RECT& client) noexcept {
    return is_game_window(hwnd) && IsWindowVisible(hwnd) && !IsIconic(hwnd)
        && GetClientRect(hwnd, &client)
        && client.right > client.left && client.bottom > client.top;
}

inline bool position(HWND hwnd, POINT& result, int panel_width = width,
    int panel_height = height, int gap = margin) noexcept {
    RECT client{};
    if (panel_width <= 0 || panel_height <= 0 || gap < 0 || gap > 384 ||
        !available(hwnd, client) ||
        panel_width > client.right - client.left - 2 * gap ||
        panel_height > client.bottom - client.top - 2 * gap) return false;
    POINT point{client.left + gap, client.bottom - panel_height - gap};
    if (!ClientToScreen(hwnd, &point)) return false;
    result = point;
    return true;
}

struct Search {
    HWND found = nullptr;
    std::uint64_t area = 0;
};

inline BOOL CALLBACK visit(HWND hwnd, LPARAM opaque) noexcept {
    auto& search = *reinterpret_cast<Search*>(opaque);
    RECT client{};
    if (!available(hwnd, client)) return TRUE;
    const auto area = static_cast<std::uint64_t>(client.right - client.left) *
                      static_cast<std::uint64_t>(client.bottom - client.top);
    if (area > search.area) {
        search.found = hwnd;
        search.area = area;
    }
    return TRUE;
}

// Foreground determines whether the game process is active, not the anchor.
// Retain a valid game HWND through console focus changes. Rediscover only
// when it becomes invalid, or the foreground is itself another game window.
inline HWND select(HWND previous, HWND foreground) noexcept {
    DWORD pid = 0;
    if (foreground) GetWindowThreadProcessId(foreground, &pid);
    if (pid != GetCurrentProcessId()) return nullptr;

    const HWND root = GetAncestor(foreground, GA_ROOT);
    RECT client{};
    if (available(root, client)) return root;
    if (available(previous, client)) return previous;
    Search search{};
    EnumWindows(visit, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

} // namespace sunward::status_overlay::anchor
