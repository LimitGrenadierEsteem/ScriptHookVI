#include "status_overlay.h"
#include "status_overlay_anchor.h"
#include "status_overlay_model.h"
#include "status_overlay_surface.h"

#include <windows.h>
#include <process.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <string>
#include <utility>

namespace sunward::status_overlay {
namespace {

struct Context {
    HANDLE stop_event = nullptr;
    HANDLE ready_event = nullptr;
    std::atomic<bool> ready_signaled{false};
    std::atomic<bool> created{false};
    std::atomic<bool> redraw{false};
    std::atomic<HWND> window{nullptr};
    std::atomic<DWORD> error_code{0};
    // Immutable for the worker lifetime, changed only under lifecycle_mutex.
    SunwardGetStatsFn reader = nullptr;
    Settings settings{};
    // Worker-owned while running. Keep the user's choice through recovery;
    // only a new start() resets visibility.
    VisibilityToggle visibility;
};

Context context;
HANDLE worker = nullptr;
std::mutex lifecycle_mutex;
std::atomic<bool> enabled{false};
std::atomic<ULONGLONG> next_retry_ms{0};
std::atomic<uint64_t> class_generation{1};

void signal_ready(Context& state, bool success) noexcept {
    state.created.store(success, std::memory_order_release);
    if (!state.ready_signaled.exchange(true, std::memory_order_acq_rel)) {
        if (state.ready_event) SetEvent(state.ready_event);
    }
}

DWORD win32_error() noexcept {
    const DWORD value = GetLastError();
    return value ? value : ERROR_GEN_FAILURE;
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        // Placement belongs to the confirmed game client area, not to the
        // suggested popup rect. Rebuild the bitmap at the target's next DPI.
        context.redraw.store(true, std::memory_order_release);
        return 0;
    case WM_PAINT: {
        // UpdateLayeredWindow owns the pixels; ordinary GDI painting would
        // discard their alpha. Acknowledge paint without drawing a backdrop.
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        return 0;
    }
    default: return DefWindowProcW(window, message, wparam, lparam);
    }
}

struct WindowRegistration {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    wchar_t name[128]{};
    bool registered = false;
    HWND window = nullptr;
    ~WindowRegistration() {
        if (window && IsWindow(window)) DestroyWindow(window);
        if (registered) UnregisterClassW(name, instance);
    }
};

// Change only this worker's coordinate context. The game process' DPI policy
// remains under the runtime's control, including on mixed-DPI desktops.
void configure_worker_dpi() noexcept {
    using SetContext = DPI_AWARENESS_CONTEXT (WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto module = GetModuleHandleW(L"user32.dll");
    auto set = reinterpret_cast<SetContext>(GetProcAddress(module, "SetThreadDpiAwarenessContext"));
    if (set && !set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
}

UINT window_dpi(HWND window) noexcept {
    using GetDpi = UINT (WINAPI*)(HWND);
    static auto get = reinterpret_cast<GetDpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    const UINT dpi = get ? get(window) : 96u;
    return std::clamp(dpi, 96u, 384u);
}

StatusText read_status(const Context& state) {
    SunwardHookStatsV3 stats{};
    stats.v2.v1.size = sizeof(stats);
    const bool available = state.reader
        && state.reader(&stats.v2.v1, sizeof(stats)) == SUNWARD_OK;
    auto result=describe(available ? &stats.v2 : nullptr, state.settings.detailed,
        state.settings.toggle_key, state.settings.show_activity);
    if(state.settings.game_version[0])
        result.game=std::wstring(L"Executable PE: ")+state.settings.game_version;
    if(state.settings.api_summary[0])
        result.api=state.settings.api_summary;
    if(state.settings.show_health)
        result.health=describe_health(available?&stats:nullptr);
    return result;
}

bool present(HWND window, const Surface& surface, POINT* position) noexcept {
    POINT source{};
    SIZE size{surface.width(), surface.height()};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, surface.blend_alpha(), AC_SRC_ALPHA};
    // Do not call SetLayeredWindowAttributes: mixing the two models prevents
    // UpdateLayeredWindow from accepting the premultiplied surface.
    return UpdateLayeredWindow(window, nullptr, position, &size, surface.dc(),
        &source, 0, &blend, ULW_ALPHA) != FALSE;
}

void hide_overlay(HWND overlay) noexcept {
    if (overlay && IsWindow(overlay) && IsWindowVisible(overlay))
        ShowWindow(overlay, SW_HIDE);
}

void overlay_loop(Context& state) {
    configure_worker_dpi();
    Surface surface;
    Surface frame;
    auto text = read_status(state);
    UINT dpi = 96;
    if (!surface.render(dpi, text, static_cast<BYTE>(state.settings.opacity))) {
        state.error_code.store(surface.last_error(), std::memory_order_release);
        signal_ready(state, false);
        return;
    }
    if (!frame.reveal(surface, 0.0, state.settings.animation_mode)) {
        state.error_code.store(frame.last_error(), std::memory_order_release);
        signal_ready(state, false);
        return;
    }

    WindowRegistration registration;
    const auto generation = class_generation.fetch_add(1, std::memory_order_relaxed);
    _snwprintf_s(registration.name, _countof(registration.name), _TRUNCATE,
        L"ScriptHookVIStatusOverlayV1_%lu_%llu", GetCurrentProcessId(),
        static_cast<unsigned long long>(generation));
    WNDCLASSW cls{};
    cls.hInstance = registration.instance;
    cls.lpszClassName = registration.name;
    cls.lpfnWndProc = window_proc;
    if (!RegisterClassW(&cls)) {
        state.error_code.store(win32_error(), std::memory_order_release);
        signal_ready(state, false);
        return;
    }
    registration.registered = true;
    HWND overlay = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        registration.name, L"Script Hook VI status", WS_POPUP, 0, 0,
        frame.width(), frame.height(), nullptr, nullptr, registration.instance, nullptr);
    registration.window = overlay;
    if (!overlay || !present(overlay, frame, nullptr)) {
        state.error_code.store(win32_error(), std::memory_order_release);
        signal_ready(state, false);
        return;
    }
    state.window.store(overlay, std::memory_order_release);
    signal_ready(state, true);

    HWND last_owner = nullptr;
    HWND game_anchor = nullptr;
    POINT last_position{};
    ULONGLONG last_zorder_update = 0;
    ULONGLONG next_status_ms = 0;
    ULONGLONG next_placement_ms = 0;
    ULONGLONG next_frame_ms = 0;
    RevealAnimation animation;
    animation.configure(state.settings.animation_duration_ms);
    animation.reset(false, GetTickCount64());
    double presented_progress = -1.0;
    // Poll only the configured key's high bit: the process-global low-bit latch is shared
    // with other callers and is not a reliable press event. No global hotkey
    // registration, keyboard hook or input injection is needed.
    state.visibility.update(false,
        (GetAsyncKeyState(static_cast<int>(state.settings.toggle_key)) & 0x8000) != 0);
    // A render can precede a temporarily impossible placement (small client,
    // hidden game or owner reassignment failure). Keep the upload pending
    // until UpdateLayeredWindow has actually consumed these pixels.
    bool pixels_dirty = false;
    for (;;) {
        const DWORD wait = MsgWaitForMultipleObjects(
            1, &state.stop_event, FALSE, animation.active() ? 16 : 25, QS_ALLINPUT);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED) {
            state.error_code.store(win32_error(), std::memory_order_release);
            break;
        }
        MSG message{};
        bool quit = false;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { quit = true; break; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (quit || !IsWindow(overlay)) break;

        const HWND foreground = GetForegroundWindow();
        const bool changed = state.visibility.update(
            anchor::is_game_window(foreground),
            (GetAsyncKeyState(static_cast<int>(state.settings.toggle_key)) & 0x8000) != 0);
        const ULONGLONG now = GetTickCount64();

        // Eligibility is checked on every input/frame sample, before idle
        // placement throttling. Never animate over another application or a
        // minimized game. Same-process ASI consoles retain the game anchor.
        HWND target = anchor::select(game_anchor, foreground);
        if (!target) {
            hide_overlay(overlay);
            animation.reset(false, now);
            presented_progress = -1.0;
            next_status_ms = next_placement_ms = next_frame_ms = 0;
            last_zorder_update = 0;
            continue;
        }
        game_anchor = target;
        if (last_owner && target != last_owner) {
            hide_overlay(overlay);
            animation.reset(false, now);
            presented_progress = -1.0;
            next_status_ms = next_placement_ms = next_frame_ms = 0;
        }
        if (changed) {
            if (!animation.active() && animation.progress() == 0.0)
                next_status_ms = 0;
            next_placement_ms = 0;
            last_zorder_update = 0;
        }
        animation.set_target(state.visibility.visible(), now);
        const double progress = animation.sample(now);
        if (progress == 0.0 && !animation.active()) {
            hide_overlay(overlay);
            presented_progress = -1.0;
            last_zorder_update = 0;
            continue; // Keep sampling the configured key and focus while hidden.
        }
        const bool display_changed = state.redraw.load(std::memory_order_acquire);
        if (animation.active() && now < next_frame_ms && !changed && !display_changed)
            continue;
        // An endpoint still needs its final upload even when active() became
        // false on this sample. Settled cards return to the idle cadence.
        if (!animation.active() && progress == presented_progress
            && now < next_placement_ms && !display_changed && !changed)
            continue;
        next_frame_ms = now + 16;
        next_placement_ms = now + 150;
        const UINT target_dpi = window_dpi(target);
        bool repaint = state.redraw.exchange(false, std::memory_order_acq_rel)
            || dpi != target_dpi;
        // Keep one cached layout throughout a transition. A fresh appearance
        // may sample once at progress zero; ordinary updates resume at rest.
        if (now >= next_status_ms && (!animation.active() || next_status_ms == 0)) {
            auto updated = read_status(state);
            repaint = repaint || updated.status != text.status
                || updated.summary != text.summary || updated.activity != text.activity
                || updated.detail != text.detail
                || updated.hint != text.hint || updated.game != text.game
                || updated.api != text.api || updated.health != text.health || updated.warning != text.warning;
            text = std::move(updated);
            next_status_ms = now + 1000;
        }
        if (repaint) {
            dpi = target_dpi;
            if (!surface.render(dpi, text, static_cast<BYTE>(state.settings.opacity))) {
                state.error_code.store(surface.last_error(), std::memory_order_release);
                break; // Let the throttled health check recreate all resources.
            }
            pixels_dirty = true;
        }
        POINT full_position{};
        const int gap = MulDiv(static_cast<int>(state.settings.margin), static_cast<int>(dpi), 96);
        if (!anchor::position(target, full_position, surface.width(), surface.height(), gap)) {
            hide_overlay(overlay);
            animation.reset(false, now);
            presented_progress = -1.0;
            next_placement_ms = next_frame_ms = 0;
            last_zorder_update = 0;
            continue;
        }
        if (target != last_owner) {
            SetLastError(ERROR_SUCCESS);
            const auto previous = SetWindowLongPtrW(overlay, GWLP_HWNDPARENT,
                reinterpret_cast<LONG_PTR>(target));
            if (!previous && GetLastError() != ERROR_SUCCESS) {
                state.error_code.store(win32_error(), std::memory_order_release);
                hide_overlay(overlay);
                continue;
            }
            last_owner = target;
            last_zorder_update = 0;
        }
        const bool uploaded = pixels_dirty || progress != presented_progress;
        if (uploaded && !frame.reveal(surface, progress, state.settings.animation_mode)) {
            state.error_code.store(frame.last_error(), std::memory_order_release);
            break;
        }
        // Crop from the top: the left edge and client-relative bottom never
        // move while the panel unfolds/folds. All glyphs share the alpha mask.
        POINT position{full_position.x,
            full_position.y + surface.height() - frame.height()};
        if (uploaded) {
            if (!present(overlay, frame, &position)) {
                state.error_code.store(win32_error(), std::memory_order_release);
                break;
            }
            pixels_dirty = false;
            presented_progress = progress;
        }
        if (frame.blend_alpha() == 0) {
            hide_overlay(overlay);
            last_zorder_update = 0;
            continue;
        }
        const bool visible = IsWindowVisible(overlay) != FALSE;
        const bool moved = position.x != last_position.x || position.y != last_position.y;
        if (!visible || moved || uploaded || now - last_zorder_update >= 1000) {
            if (SetWindowPos(overlay, HWND_TOPMOST, position.x, position.y,
                frame.width(), frame.height(),
                SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW)) {
                last_position = position;
                last_zorder_update = now;
                state.error_code.store(ERROR_SUCCESS, std::memory_order_release);
            } else {
                state.error_code.store(win32_error(), std::memory_order_release);
                hide_overlay(overlay);
                last_zorder_update = 0;
            }
        }
    }
    state.window.store(nullptr, std::memory_order_release);
    state.created.store(false, std::memory_order_release);
}

unsigned __stdcall thread_entry(void* parameter) noexcept {
    auto& state = *static_cast<Context*>(parameter);
    try { overlay_loop(state); }
    catch (...) {
        state.error_code.store(ERROR_UNHANDLED_EXCEPTION, std::memory_order_release);
        signal_ready(state, false);
    }
    state.window.store(nullptr, std::memory_order_release);
    state.created.store(false, std::memory_order_release);
    return 0;
}

void close_handles_locked() noexcept {
    if (context.ready_event) {
        CloseHandle(context.ready_event);
        context.ready_event = nullptr;
    }
    if (context.stop_event) {
        CloseHandle(context.stop_event);
        context.stop_event = nullptr;
    }
}

void reap_worker_locked() noexcept {
    if (worker) {
        CloseHandle(worker);
        worker = nullptr;
    }
    close_handles_locked();
    context.window.store(nullptr, std::memory_order_release);
    context.created.store(false, std::memory_order_release);
    context.ready_signaled.store(false, std::memory_order_release);
}

bool spawn_worker_locked(bool wait_for_window) noexcept {
    context.ready_signaled.store(false, std::memory_order_relaxed);
    context.created.store(false, std::memory_order_relaxed);
    context.window.store(nullptr, std::memory_order_relaxed);
    context.error_code.store(0, std::memory_order_relaxed);
    context.stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    context.ready_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!context.stop_event || !context.ready_event) {
        context.error_code.store(GetLastError(), std::memory_order_release);
        close_handles_locked();
        next_retry_ms.store(GetTickCount64() + 1000, std::memory_order_release);
        return false;
    }

    worker = reinterpret_cast<HANDLE>(
        _beginthreadex(nullptr, 0, thread_entry, &context, 0, nullptr));
    if (!worker) {
        context.error_code.store(win32_error(), std::memory_order_release);
        close_handles_locked();
        next_retry_ms.store(GetTickCount64() + 1000, std::memory_order_release);
        return false;
    }

    next_retry_ms.store(GetTickCount64() + 1000, std::memory_order_release);
    if (!wait_for_window) return true;

    const DWORD wait = WaitForSingleObject(context.ready_event, 3000);
    const bool ready = wait == WAIT_OBJECT_0
        && context.created.load(std::memory_order_acquire);
    if (ready) return true;
    if (wait == WAIT_TIMEOUT && context.error_code.load(std::memory_order_acquire) == 0) {
        context.error_code.store(ERROR_TIMEOUT, std::memory_order_release);
    }

    SetEvent(context.stop_event);
    WaitForSingleObject(worker, INFINITE);
    reap_worker_locked();
    next_retry_ms.store(GetTickCount64() + 1000, std::memory_order_release);
    return false;
}

} // namespace

bool start(SunwardGetStatsFn reader, const wchar_t* game_directory,
    const Settings* settings) noexcept {
    std::lock_guard<std::mutex> lock(lifecycle_mutex);
    if (worker) {
        const DWORD state = WaitForSingleObject(worker, 0);
        if (state == WAIT_TIMEOUT) {
            return context.created.load(std::memory_order_acquire);
        }
        reap_worker_locked();
    }
    context.settings = settings ? *settings : load_settings(game_directory);
    context.reader = reader;
    context.visibility.reset(context.settings.start_visible);
    enabled.store(context.settings.enabled, std::memory_order_release);
    if (!context.settings.enabled) return true;
    return spawn_worker_locked(true);
}

bool ensure() noexcept {
    if (!enabled.load(std::memory_order_acquire)) return true;
    const ULONGLONG now = GetTickCount64();
    if (now < next_retry_ms.load(std::memory_order_acquire)) {
        return context.created.load(std::memory_order_acquire);
    }

    std::lock_guard<std::mutex> lock(lifecycle_mutex);
    // stop() may have completed while this health check waited for the lock.
    // A deliberate stop ends the reader lifetime; only start() may enable it.
    if (!enabled.load(std::memory_order_acquire)) return true;
    if (worker) {
        const DWORD state = WaitForSingleObject(worker, 0);
        if (state == WAIT_TIMEOUT) {
            // Healthy frames use only atomics until the next health sample.
            next_retry_ms.store(now + 1000, std::memory_order_release);
            return context.created.load(std::memory_order_acquire);
        }
        reap_worker_locked();
    }

    if (GetTickCount64() < next_retry_ms.load(std::memory_order_acquire)) {
        return false;
    }
    if (!spawn_worker_locked(false)) return false;
    return context.created.load(std::memory_order_acquire);
}

unsigned long last_error() noexcept {
    return context.error_code.load(std::memory_order_acquire);
}

void stop() noexcept {
    std::lock_guard<std::mutex> lock(lifecycle_mutex);
    enabled.store(false, std::memory_order_release);
    if (context.stop_event) SetEvent(context.stop_event);
    if (worker) {
        WaitForSingleObject(worker, INFINITE);
        reap_worker_locked();
    } else {
        close_handles_locked();
        context.window.store(nullptr, std::memory_order_release);
        context.created.store(false, std::memory_order_release);
        context.ready_signaled.store(false, std::memory_order_release);
    }
    context.reader = nullptr;
    next_retry_ms.store(0, std::memory_order_release);
}

} // namespace sunward::status_overlay
