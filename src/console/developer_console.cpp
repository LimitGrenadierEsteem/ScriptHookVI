#include "sunward_script_hook.h"
#include "sunward/sdk/host.h"
#include "commands.h"
#include "console.h"
#include "../runtime_extensions.h"
#include <sunward/sdk/game.h>
#include <sunward/sdk/diagnostics.h>
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <deque>
#include <string>
#include <thread>
#include <cwchar>
#include <utility>
#include <cstddef>
#include <vector>
#include <string_view>

namespace {
using sunward::console::Command;

constexpr wchar_t window_class[] = L"SunwardDeveloperConsoleV1";
constexpr wchar_t output_class[] = L"SunwardConsoleOutputV1";
constexpr wchar_t console_version[] = SUNWARD_HOOK_VERSION_TEXT;
constexpr int min_width = 300, min_height = 180;
constexpr UINT submit_message = WM_APP + 1;
constexpr UINT keyboard_message = WM_APP + 2;
constexpr UINT input_char_message = WM_APP + 3;
constexpr UINT toggle_message = WM_APP + 4;
constexpr UINT mouse_capture_probe_message = WM_APP + 5;
constexpr UINT_PTR animation_timer = 1;
constexpr int max_input = 512;
constexpr int max_output = 65536;
constexpr int header_height = 48;
constexpr int footer_height = 64;
constexpr int row_height = 22;
constexpr int max_visible_history = 1024;

HANDLE stop_event = nullptr, ready_event = nullptr;
std::thread* worker = nullptr;
DWORD ready_status = SUNWARD_INTERNAL_ERROR;
SunwardScriptHostV1 diagnostic_callbacks{}; // immutable while worker is running


enum class LogTone { Normal, Command, Info, Success, Warning, Error };

struct LogEntry {
    std::wstring text;
    SYSTEMTIME time{};
    LogTone tone = LogTone::Normal;
    unsigned long long number = 0;
};

struct State {
    HWND window = nullptr;
    HWND input = nullptr;
    HWND output = nullptr;
    HWND canvas = nullptr;
    HWND game = nullptr;
    HHOOK keyboard_hook = nullptr;
    BYTE keyboard_state[256]{};
    BYTE suppressed_keys[256]{};
    HFONT font = nullptr;
    HFONT title_font = nullptr;
    HFONT small_font = nullptr;
    HBRUSH brush = nullptr;
    HBRUSH input_brush = nullptr;
    std::deque<std::wstring> history;
    std::deque<LogEntry> lines;
    size_t index = 0;
    std::wstring draft;
    std::wstring history_prefix;
    std::wstring history_current;
    std::wstring completion_last;
    std::vector<std::wstring> completion_matches;
    int completion_index = -1;
    DWORD completion_caret = 0;
    unsigned long long next_line_number = 1;
    int scroll_offset = 0;
    int wheel_remainder = 0;

    bool effects = true;
    ULONGLONG animation_started = 0;
    int text_chars = 0;
    int horizontal_offset = 0;
    bool fading = false;

    ULONGLONG started = GetTickCount64();
};

State* hook_owner = nullptr;

bool starts_with_ci(std::wstring_view value,std::wstring_view prefix);
void reset_completion(State& s);

COLORREF tone_color(LogTone tone) {
    switch (tone) {
    case LogTone::Command: return RGB(139, 202, 242);
    case LogTone::Info: return RGB(174, 193, 212);
    case LogTone::Success: return RGB(144, 212, 165);
    case LogTone::Warning: return RGB(246, 190, 96);
    case LogTone::Error: return RGB(255, 112, 124);
    default: return RGB(225, 230, 238);
    }
}

LogTone classify_line(const std::wstring& line) {
    if (line.rfind(L"> ", 0) == 0) return LogTone::Command;
    if (line.find(L"failed") != std::wstring::npos ||
        line.find(L"Failed") != std::wstring::npos ||
        line.find(L"ERROR") != std::wstring::npos) return LogTone::Error;
    if (line.find(L"Unknown") != std::wstring::npos ||
        line.find(L"warning") != std::wstring::npos) return LogTone::Warning;
    if (line.find(L"ready") != std::wstring::npos ||
        line.find(L"PASS") != std::wstring::npos) return LogTone::Success;
    if (line.find(L"Runtime") != std::wstring::npos ||
        line.find(L"Mapped") != std::wstring::npos ||
        line.find(L"Working set") != std::wstring::npos ||
        line.find(L"System RAM") != std::wstring::npos) return LogTone::Info;
    return LogTone::Normal;
}

void text_out(HDC dc, HFONT font, COLORREF color, int x, int y,
              const wchar_t* text, int length = -1) {
    if (!text || !*text) return;
    HGDIOBJ previous = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    TextOutW(dc, x, y, text, length < 0 ? lstrlenW(text) : length);
    SelectObject(dc, previous);
}

void draw_line(HDC dc, HPEN pen, int x1, int y1, int x2, int y2) {
    HGDIOBJ previous = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
    SelectObject(dc, previous);
}
void rule(HDC dc,int x1,int y1,int x2,int y2,COLORREF color) {
    HPEN pen=CreatePen(PS_SOLID,1,color);
    if(pen){draw_line(dc,pen,x1,y1,x2,y2);DeleteObject(pen);}
}

void append(State& s, const std::wstring& line) {
    LogEntry entry{};
    entry.text = line;
    entry.tone = classify_line(line);
    entry.number = s.next_line_number++;
    GetLocalTime(&entry.time);
    s.text_chars += static_cast<int>(line.size()) + 2;
    s.lines.push_back(std::move(entry));
    bool pruned = false;
    while (s.lines.size() > max_visible_history || s.text_chars > max_output) {
        pruned = true;
        s.text_chars -= static_cast<int>(s.lines.front().text.size()) + 2;
        s.lines.pop_front();
    }
    if (s.output) {
        if (pruned) {
            std::wstring transcript;
            transcript.reserve(s.text_chars);
            for (const auto& entry : s.lines) transcript += entry.text + L"\r\n";
            SetWindowTextW(s.output, transcript.c_str());
        } else {
            const int end = GetWindowTextLengthW(s.output);
            SendMessageW(s.output, EM_SETSEL, end, end);
            const std::wstring text = line + L"\r\n";
            SendMessageW(s.output, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
        }
    }
    if (s.scroll_offset > 0) ++s.scroll_offset;

    const int height = s.canvas ? [&]() {
        RECT r{};
        GetClientRect(s.canvas, &r);
        return static_cast<int>(r.bottom - r.top);
    }() : 0;
    const int visible_rows = std::max(1, (height - 38) / row_height);
    const int max_offset = std::max(0, static_cast<int>(s.lines.size()) - visible_rows);
    s.scroll_offset = std::clamp(s.scroll_offset, 0, max_offset);
    if (s.canvas) InvalidateRect(s.canvas, nullptr, FALSE);
}

std::wstring input_text(HWND input) {
    wchar_t text[max_input + 1]{};
    GetWindowTextW(input, text, max_input + 1);
    return text;
}

bool game_window(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return false;
    wchar_t cls[128]{};
    GetClassNameW(hwnd, cls, 128);
    return wcscmp(cls, L"sgaWindowClass") == 0;
}

void hide(State& s) {
    if (s.window) KillTimer(s.window, animation_timer);
    ShowWindow(s.window, SW_HIDE);
    SetLayeredWindowAttributes(s.window, 0, 255, LWA_ALPHA);
}

void show(State& s, HWND game) {
    RECT rect{};
    POINT pt{12, 12};
    if (!GetClientRect(game, &rect) || !ClientToScreen(game, &pt)) return;
    const int width = static_cast<int>(std::min<LONG>(1120, rect.right - 24));
    const int height = static_cast<int>(std::min<LONG>(520, rect.bottom - 24));
    if (width < min_width || height < min_height) return;
    s.game = game;
    BOOL animation_enabled = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animation_enabled, 0);
    s.effects = animation_enabled != FALSE;

    s.animation_started = GetTickCount64();
    s.fading = s.effects;
    SetLayeredWindowAttributes(s.window, 0, s.effects ? 160 : 255, LWA_ALPHA);
    SetWindowPos(s.window, HWND_TOPMOST, pt.x, pt.y, width, height, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    if (s.effects && !SetTimer(s.window, animation_timer, 40, nullptr)) {
        s.effects = false;
        s.fading = false;
        SetLayeredWindowAttributes(s.window, 0, 255, LWA_ALPHA);
    }
    InvalidateRect(s.window, nullptr, FALSE);
    if (s.canvas) InvalidateRect(s.canvas, nullptr, FALSE);

}

void scripts(State& s) {
    const sunward::sdk::Host host(&diagnostic_callbacks);
    const auto list=sunward::sdk::Diagnostics(host).modules();
    if(list){
        const auto& snapshot=list.value;
        const auto& stats=snapshot.counters;
        append(s,L"Managed ASI: "+std::to_wstring(stats.loaded)+L" loaded / "
            +std::to_wstring(stats.discovered)+L" discovered | rejected "+std::to_wstring(stats.rejected));
        for(const auto& m:snapshot.records){
            const auto& r=m.info.v1;
            const auto version=sunward::sdk::version_text(m.pe_file_version,
                (m.flags&SUNWARD_MODULE_PE_VERSION_KNOWN)!=0);
            std::wstring line=std::wstring(r.name)+L" | "+sunward::sdk::module_state_text(r.state)
                +L" | PE "+version;
            if(m.flags&SUNWARD_MODULE_MANIFEST_PRESENT)
                line+=L" | manifest "+std::wstring(m.declared_version);
            if(r.win32_error||r.init_status)
                line+=L" | error "+std::to_wstring(r.win32_error)+L"/"+std::to_wstring(r.init_status);
            if(r.ticks)line+=L" | ticks "+std::to_wstring(r.ticks)+L" | max "+std::to_wstring(r.tick_max_us)+L" us";
            append(s,line);
        }
        if(!snapshot.records.empty())
            append(s,L"Module sample generation: "+std::to_wstring(snapshot.generation));
        if(snapshot.truncated)append(s,L"Output limited to 64 modules.");
        return;
    }
    if(list.code!=SUNWARD_UNSUPPORTED){
        append(s,std::wstring(L"Module snapshot unavailable: ")+sunward::sdk::status_text(list.code)+L"; retry scripts.");
        return;
    }
    append(s,L"Managed diagnostics unavailable; listing mapped ASI only.");
    HANDLE snap = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) {
        append(s, L"Module enumeration failed.");
        return;
    }
    MODULEENTRY32W e{};
    e.dwSize = sizeof(e);
    unsigned count = 0;
    if (Module32FirstW(snap, &e)) do {
        std::wstring name(e.szModule);
        if (name.size() >= 4 &&
            _wcsicmp(name.c_str() + name.size() - 4, L".asi") == 0) {
            append(s, L"  " + name);
            ++count;
        }
    } while (Module32NextW(snap, &e));
    CloseHandle(snap);
    append(s, L"Mapped ASI modules: " + std::to_wstring(count));
}

void game_api(State& s,bool detailed=false) {
    const sunward::sdk::Host host(&diagnostic_callbacks);
    SunwardTitleVersionV1 title{};
    const auto title_status=host.title_version(title);
    append(s,L"Game version: "+sunward::sdk::version_text(title.package_version,
        title_status==SUNWARD_OK&&(title.flags&SUNWARD_TITLE_PACKAGE_VERSION_KNOWN)));
    SunwardGameIntegrationV1 info{};
    const bool reported=host.game_integration(info)==SUNWARD_OK;
    if(reported){
        append(s,L"Guest imports: "+std::to_wstring(info.imports_total-info.imports_missing)+L"/"
            +std::to_wstring(info.imports_total)+L" | dependencies: "
            +std::to_wstring(info.dependency_imports_total-info.dependency_imports_missing)+L"/"
            +std::to_wstring(info.dependency_imports_total));
        append(s,L"Guest build: "+std::wstring(info.build_blake3,info.build_blake3+64));
    }else append(s,L"Guest API report unavailable.");
    if(detailed){
        SunwardHookStatsV3 stats{};
        const bool sampled=host.get_stats(stats)==SUNWARD_OK;
        for(const auto& feature:sunward::sdk::game_features)
            append(s,std::wstring(feature.name)+L": "+sunward::sdk::evidence_text(feature,
                reported?&info:nullptr,sampled?&stats:nullptr));
    }
    append(s,L"Private gameplay APIs: Entity / Player / World / Script VM / Events NOT_READY");
}
void input_status(State& s) {
    SunwardInputHealthV1 health{};
    const sunward::sdk::Game game{sunward::sdk::Host(&diagnostic_callbacks)};
    if(game.input_health(health)!=SUNWARD_OK){append(s,L"Input telemetry unavailable.");return;}
    const auto age=[](uint64_t value){return value==SUNWARD_SESSION_AGE_UNKNOWN?
        std::wstring(L"WAIT"):std::to_wstring(value)+L" ms";};
    append(s,L"GameInput sample observations: "+std::to_wstring(health.source_samples)
        +L" | Hook publications: "+std::to_wstring(health.publications));
    append(s,L"Input publication age: "+age(health.publication_age_ms)
        +L" | source observed age: "+age(health.source_observed_age_ms));
    if(health.flags&SUNWARD_INPUT_HEALTH_AVAILABLE)
        append(s,L"Reported pad samples: "+std::to_wstring(health.connected_pads)
            +L" | key records: "+std::to_wstring(health.key_count));
    else append(s,L"Input source unavailable or not yet observed.");
}
void session(State& s) {
    const sunward::sdk::Host host(&diagnostic_callbacks);
    const auto sampled=sunward::sdk::Diagnostics(host).session();
    if(!sampled){append(s,L"Session telemetry unavailable.");return;}
    const auto& health=sampled.value;
    const auto& stats=health.stats;
    append(s,L"Hook completed ticks: "+std::to_wstring(stats.completed_ticks)
        +L" | input publications: "+std::to_wstring(stats.input_publications));
    const auto age=[](uint64_t value){return value==SUNWARD_SESSION_AGE_UNKNOWN?
        std::wstring(L"WAIT"):std::to_wstring(value)+L" ms";};
    append(s,L"Last Tick: "+age(stats.last_tick_age_ms)+L" | last input: "+age(stats.last_input_age_ms));
    append(s,std::wstring(L"Frame: ")+sunward::sdk::health_text(health.frame_state())
        +L" | input publication: "+sunward::sdk::health_text(health.publication_state())
        +L" | input source: "+sunward::sdk::health_text(health.source_state()));
}
void memory(State& s) {
    PROCESS_MEMORY_COUNTERS_EX p{};
    p.cb = sizeof(p);
    if (!GetProcessMemoryInfo(
            GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&p), sizeof(p))) {
        append(s, L"Process memory query failed.");
        return;
    }
    constexpr SIZE_T mib = 1024 * 1024;
    append(s, L"Working set: " + std::to_wstring(p.WorkingSetSize / mib) +
              L" MiB | Private commit: " + std::to_wstring(p.PrivateUsage / mib) + L" MiB");
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) {
        append(s, L"System RAM available: " +
                  std::to_wstring(m.ullAvailPhys / mib) + L" / " +
                  std::to_wstring(m.ullTotalPhys / mib) + L" MiB");
    }
}

void execute(State& s) {
    const auto line = input_text(s.input);
    const auto cmd = sunward::console::parse(line);
    SetWindowTextW(s.input, L"");
    if (cmd == Command::Empty) return;
    if (s.history.empty() || line.size()!=s.history.back().size() ||
        !starts_with_ci(line,s.history.back())) {
        if (s.history.size() == 128) s.history.pop_front();
        s.history.push_back(line);
    }
    s.index = s.history.size();
    s.history_prefix.clear();
    s.history_current.clear();
    reset_completion(s);
    s.draft.clear();
    s.scroll_offset = 0;
    s.horizontal_offset = 0;
    append(s, L"> " + line);

    switch (cmd) {
    case Command::Help:
        append(s, L"help | clear | status | scripts | api | input | memory | uptime | version | history | close");
        for(const auto& command:sunward::host::extensions::commands())
            append(s,command.first+L" - "+command.second);
        append(s, L"Enter: run | Tab: complete | Up/Down: history");
        append(s, L"PgUp/PgDn: scroll | Ctrl+Home/End: first/latest | Ctrl+Shift+C: copy");
        append(s, L"Mouse input passes through to the game.");
        append(s, L"Ctrl+Home/End: first/latest | Tilde / Esc: close console");
        break;
    case Command::Clear:
        SetWindowTextW(s.output, L"");
        s.lines.clear();
        s.scroll_offset = 0;
        s.next_line_number = 1;
        s.wheel_remainder = 0;
        s.text_chars = 0;
        s.horizontal_offset = 0;
        if (s.canvas) InvalidateRect(s.canvas, nullptr, FALSE);
        break;
    case Command::Status: {
        session(s);
        append(s, L"Runtime PID: " + std::to_wstring(GetCurrentProcessId()) +
                  L" | Script ABI: " + std::to_wstring(SUNWARD_SCRIPT_ABI));
        wchar_t title[512]{};
        if (IsWindow(s.game)) GetWindowTextW(s.game, title, 512);
        append(s, L"Game window: " +
                  std::wstring(*title ? title : L"not attached"));
        break;
    }
    case Command::Scripts: scripts(s); break;
    case Command::Api: game_api(s,true); break;
    case Command::Input: input_status(s); break;
    case Command::Memory: memory(s); break;
    case Command::Uptime:
        append(s, L"Console uptime: " +
                  std::to_wstring((GetTickCount64() - s.started) / 1000) + L" s");
        break;
    case Command::Version:
        append(s, std::wstring(L"Sunward Developer Console ") + console_version +
                  L" | Script Hook ABI " + std::to_wstring(SUNWARD_SCRIPT_ABI));
        game_api(s);
        break;
    case Command::History: {
        append(s, L"Recent commands:");
        const size_t first = s.history.size() > 20 ? s.history.size() - 20 : 0;
        for (size_t i = first; i < s.history.size(); ++i)
            append(s, std::to_wstring(i + 1) + L"  " + s.history[i]);
        break;
    }
    case Command::Close: hide(s); break;
    default: {
        const auto status=sunward::host::extensions::submit(line);
        if(status==SUNWARD_OK)append(s,L"Queued for next Hook Tick.");
        else if(status==SUNWARD_NOT_READY)append(s,L"Unknown command. Type help.");
        else append(s,std::wstring(L"Command queue: ")+sunward::sdk::status_text(status));
        break;
    }
    }
}

RECT scroll_thumb(const State& s,int width,int height) {
    const int page=std::max(1,(height-38)/row_height);
    const int count=static_cast<int>(s.lines.size());
    const int range=std::max(0,count-page);
    const int span=std::max(1,height-34);
    const int thumb=std::min(span,std::max(22,span*page/std::max(1,count)));
    const int top=30+(range?(span-thumb)*(range-s.scroll_offset)/range:0);
    return {width-10,top,width-3,top+thumb};
}
void paint_canvas(State& s, HWND hwnd, HDC target) {
    RECT client{};
    GetClientRect(hwnd, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) return;

    HDC buffer = CreateCompatibleDC(target);
    if (!buffer) return;
    HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
    if (!bitmap) {
        DeleteDC(buffer);
        return;
    }
    HGDIOBJ previous_bitmap = SelectObject(buffer, bitmap);
    HBRUSH background = CreateSolidBrush(RGB(18, 21, 26));
    HBRUSH top_brush = CreateSolidBrush(RGB(25, 29, 36));
    HBRUSH gutter = CreateSolidBrush(RGB(20, 23, 29));
    FillRect(buffer, &client, background);
    RECT top{0, 0, width, 30};
    FillRect(buffer, &top, top_brush);
    const bool metadata = width >= 520;
    const int text_x = metadata ? 132 : 16;
    RECT side{0, 30, metadata ? 120 : 0, height};
    FillRect(buffer, &side, gutter);

    HPEN grid_pen = CreatePen(PS_SOLID, 1, RGB(33, 38, 46));
    HPEN guide_pen = CreatePen(PS_SOLID, 1, RGB(40, 45, 54));
    HPEN accent_pen = CreatePen(PS_SOLID, 1, RGB(40, 45, 54));
    if (metadata) draw_line(buffer, guide_pen, 120, 30, 120, height);


    draw_line(buffer, accent_pen, 0, 29, width, 29);

    if (metadata) {
        text_out(buffer, s.small_font, RGB(151,164,179), 12, 6, L"LINE");
        text_out(buffer, s.small_font, RGB(151,164,179), 54, 6, L"TIME");
    }
    text_out(buffer, s.small_font, RGB(151,164,179), text_x, 6, L"OUTPUT");
    text_out(buffer, s.small_font, RGB(151,164,179),
             std::max(180, width - 122), 8, L"CONSOLE LOG");


    const int visible_rows = std::max(1, (height - 38) / row_height);
    const int count = static_cast<int>(s.lines.size());
    s.scroll_offset = std::clamp(s.scroll_offset, 0, std::max(0, count - visible_rows));
    const int end = std::max(0, count - s.scroll_offset);
    const int start = std::max(0, end - visible_rows);
    int row = 0;
    for (int i = start; i < end; ++i, ++row) {
        const auto& entry = s.lines[static_cast<size_t>(i)];
        const int y = 30 + row * row_height;
        if (entry.tone == LogTone::Command) {
            RECT band{metadata ? 121 : 0, y, width - 12, y + row_height - 1};
            HBRUSH highlight = CreateSolidBrush(RGB(25,33,43));
            FillRect(buffer,&band,highlight); DeleteObject(highlight);
        }
        if (metadata) {
        wchar_t number[24]{};
        std::swprintf(number, sizeof(number) / sizeof(number[0]),
                      L"%04llu", entry.number);
        text_out(buffer, s.small_font, RGB(141, 153, 167), 13, y + 4, number);
        wchar_t stamp[16]{};
        std::swprintf(stamp, sizeof(stamp) / sizeof(stamp[0]),
                      L"%02d:%02d:%02d",
                      static_cast<int>(entry.time.wHour),
                      static_cast<int>(entry.time.wMinute),
                      static_cast<int>(entry.time.wSecond));
        text_out(buffer, s.small_font, RGB(141, 153, 167), 54, y + 4, stamp);
        }

        HBRUSH marker = CreateSolidBrush(tone_color(entry.tone));
        RECT marker_rect{metadata ? 124 : 5, y + 5, metadata ? 127 : 8, y + row_height - 5};
        if (entry.tone != LogTone::Normal) FillRect(buffer, &marker_rect, marker);
        DeleteObject(marker);
        RECT clip{text_x, y, width - 17, y + row_height - 1};
        HGDIOBJ old_font = SelectObject(buffer, s.font);
        SetBkMode(buffer, TRANSPARENT);
        SetTextColor(buffer, tone_color(entry.tone));
        if (!entry.text.empty() && clip.right > clip.left) {
            TEXTMETRICW tm{}; GetTextMetricsW(buffer, &tm);
            ExtTextOutW(buffer, text_x - s.horizontal_offset, y + (row_height - tm.tmHeight) / 2, ETO_CLIPPED, &clip,
                        entry.text.c_str(),
                        static_cast<UINT>(entry.text.size()), nullptr);
        }
        SelectObject(buffer, old_font);
        draw_line(buffer, grid_pen, 0, y + row_height - 1, width - 12, y + row_height - 1);
    }

    if (s.lines.empty()) {
        text_out(buffer, s.font, RGB(161,173,187), text_x, 44,
                 L"Console cleared.");
        text_out(buffer, s.small_font, RGB(151,164,179), text_x, 70,
                 L"Type help to inspect available commands.");
    }
    if (s.scroll_offset > 0 || s.horizontal_offset > 0) {
        RECT indicator{std::max(0, width - 145), 0, width, 28};
        FillRect(buffer, &indicator, top_brush);
        text_out(buffer, s.small_font, RGB(246, 190, 96), std::max(0, width - 138), 8, L"SCROLLED VIEW");
    }
    if (count > visible_rows) {
        RECT track{width-12,30,width-1,height-4};
        HBRUSH track_brush=CreateSolidBrush(RGB(24,28,34));
        HBRUSH thumb_brush=CreateSolidBrush(RGB(82,96,112));
        RECT thumb=scroll_thumb(s,width,height);
        FillRect(buffer,&track,track_brush);FillRect(buffer,&thumb,thumb_brush);
        DeleteObject(track_brush);DeleteObject(thumb_brush);
    }
    BitBlt(target, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
    DeleteObject(accent_pen);
    DeleteObject(guide_pen);
    DeleteObject(grid_pen);
    DeleteObject(gutter);
    DeleteObject(top_brush);
    DeleteObject(background);
    SelectObject(buffer, previous_bitmap);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}

void paint_window(State& s, HWND hwnd, HDC dc) {
    RECT client{};
    GetClientRect(hwnd, &client);
    const int width = client.right;
    const int height = client.bottom;

    HBRUSH background = CreateSolidBrush(RGB(18, 21, 26));
    HBRUSH header = CreateSolidBrush(RGB(27, 31, 38));
    HBRUSH footer = CreateSolidBrush(RGB(24, 28, 35));
    HBRUSH border = CreateSolidBrush(RGB(52, 59, 69));
    HBRUSH input_border = CreateSolidBrush(
        s.keyboard_hook ? RGB(105,158,198) : RGB(62,71,83));

    FillRect(dc, &client, background);
    RECT header_rect{0, 0, width, header_height};
    RECT footer_rect{0, height - footer_height, width, height};
    FillRect(dc, &header_rect, header);
    FillRect(dc, &footer_rect, footer);

    RECT top_accent{0, 0, width, 2};
    HBRUSH accent = CreateSolidBrush(RGB(52,59,69));
    FillRect(dc, &top_accent, accent);

    RECT logo{16, 12, 48, 36};
    HBRUSH logo_brush = CreateSolidBrush(RGB(14,18,23));
    FillRect(dc, &logo, logo_brush);
    FrameRect(dc, &logo, accent);
    HBRUSH icon_bar = CreateSolidBrush(RGB(66,78,92));
    RECT bar{17,13,47,19}; FillRect(dc,&bar,icon_bar);
    DeleteObject(icon_bar);
    HPEN icon_pen = CreatePen(PS_SOLID,1,RGB(139,202,242));
    draw_line(dc,icon_pen,22,23,27,27);
    draw_line(dc,icon_pen,27,27,22,31);
    draw_line(dc,icon_pen,30,31,40,31);
    draw_line(dc,icon_pen,20,16,23,16);
    draw_line(dc,icon_pen,25,16,28,16);
    DeleteObject(icon_pen);
    text_out(dc, s.title_font, RGB(228, 241, 245), 60, 6, L"Developer Console");
    const std::wstring subtitle = std::wstring(L"SUNWARD  /  v") + console_version;
    text_out(dc, s.small_font, RGB(151,164,179), 60, 27, subtitle.c_str());
    if (width >= 620) {
        const std::wstring label = L"SCRIPT HOOK VI / ABI " + std::to_wstring(SUNWARD_SCRIPT_ABI);
        text_out(dc, s.small_font, RGB(151,164,179), width - 320, 20, label.c_str());
    }

    HBRUSH live_dot = CreateSolidBrush(RGB(144, 212, 165));
    if (width >= 440) {
        RECT dot{width - 148, 20, width - 139, 29};
        FillRect(dc, &dot, live_dot);
        text_out(dc, s.small_font, RGB(126, 213, 164), width - 132, 19, L"READY");
    }

    RECT close_rect{width-54,12,width-14,36};
    HBRUSH close_brush=CreateSolidBrush(RGB(34,40,49));
    FillRect(dc,&close_rect,close_brush);
    text_out(dc,s.small_font,RGB(174,185,198),width-45,19,L"ESC");
    RECT input_rect{12, height - 55, width - 12, height - 25};
    FillRect(dc, &input_rect, input_border);
    RECT input_inner{13, height - 54, width - 13, height - 26};
    HBRUSH input_fill = CreateSolidBrush(RGB(15, 18, 23));
    FillRect(dc, &input_inner, input_fill);
    text_out(dc, s.font, RGB(139,202,242), 22, height - 50, L">");
    const std::wstring command_text=input_text(s.input);
    if(command_text.empty()) {
        text_out(dc,s.small_font,RGB(110,123,139),42,height-47,L"Type a command...");
    } else {
        text_out(dc,s.font,RGB(225,230,238),42,height-50,command_text.c_str());
        HGDIOBJ old_font=SelectObject(dc,s.font);
        SIZE extent{};
        GetTextExtentPoint32W(dc,command_text.c_str(),static_cast<int>(command_text.size()),&extent);
        rule(dc,44+extent.cx,height-49,44+extent.cx,height-31,RGB(139,202,242));
        SelectObject(dc,old_font);
    }
    text_out(dc, s.small_font, RGB(151,164,179), 14, height - 19,
             width >= 850 ? L"Enter Run    Tab Complete    Up/Down History    PgUp/PgDn Scroll    Ctrl+Home/End    Esc Close" :
                            L"Enter Run  /  Tab Complete  /  Esc Close");

    HPEN edge = CreatePen(PS_SOLID, 1, RGB(52, 59, 69));
    HGDIOBJ old_pen = SelectObject(dc, edge);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(dc, 0, 0, width, height);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);

    DeleteObject(edge);
    DeleteObject(input_fill);
    DeleteObject(close_brush);
    DeleteObject(live_dot);
    DeleteObject(logo_brush);
    DeleteObject(accent);
    DeleteObject(input_border);
    DeleteObject(border);
    DeleteObject(footer);
    DeleteObject(header);
    DeleteObject(background);
}

LRESULT CALLBACK output_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto* s = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        s = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
    }
    if (!s) return DefWindowProcW(hwnd, msg, w, l);
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PRINTCLIENT:
        paint_canvas(*s, hwnd, reinterpret_cast<HDC>(w));
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        paint_canvas(*s, hwnd, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

bool starts_with_ci(std::wstring_view value,std::wstring_view prefix) {
    while(!value.empty() && (value.front()==L' ' || value.front()==L'\t'))value.remove_prefix(1);
    while(!prefix.empty() && (prefix.front()==L' ' || prefix.front()==L'\t'))prefix.remove_prefix(1);
    if(prefix.size()>value.size())return false;
    for(size_t i=0;i<prefix.size();++i){
        wchar_t a=value[i],b=prefix[i];
        if(a>=L'A'&&a<=L'Z')a+=L'a'-L'A';
        if(b>=L'A'&&b<=L'Z')b+=L'a'-L'A';
        if(a!=b)return false;
    }
    return true;
}
void reset_completion(State& s) {
    s.completion_matches.clear();
    s.completion_last.clear();
    s.completion_index=-1;
    s.completion_caret=0;
}
void set_input(State& s,const std::wstring& value,DWORD caret) {
    SetWindowTextW(s.input,value.c_str());
    SendMessageW(s.input,EM_SETSEL,caret,caret);
}
void complete_command(State& s,bool reverse) {
    const std::wstring current=input_text(s.input);
    DWORD selection_start=0,selection_end=0;
    SendMessageW(s.input,EM_GETSEL,reinterpret_cast<WPARAM>(&selection_start),
                 reinterpret_cast<LPARAM>(&selection_end));
    if(selection_start!=selection_end)return;

    const size_t token_start=current.find_first_not_of(L" \t");
    if(token_start==current.npos)return;
    size_t token_end=current.find_first_of(L" \t",token_start);
    if(token_end==current.npos)token_end=current.size();
    if(selection_start<token_start || selection_start>token_end)return;

    const bool cycling=!s.completion_matches.empty() &&
        current==s.completion_last && selection_start==s.completion_caret;
    if(!cycling){
        reset_completion(s);
        const std::wstring_view prefix(current.data()+token_start,
                                       selection_start-token_start);
        if(prefix.empty())return;
        constexpr const wchar_t* names[]={
            L"help",L"clear",L"cls",L"status",L"scripts",
            L"memory",L"mem",L"uptime",L"version",L"history",L"hist",L"close",L"exit",L"api",L"input"
        };
        for(const auto* name:names){
            if(starts_with_ci(name,prefix))s.completion_matches.emplace_back(name);
        }
        for(const auto& command:sunward::host::extensions::commands())
            if(starts_with_ci(command.first,prefix))s.completion_matches.push_back(command.first);
        if(s.completion_matches.empty())return;
        s.completion_last=current;
        s.completion_caret=selection_start;
        s.completion_index=-1;
        if(s.completion_matches.size()>1){
            std::wstring options=L"Commands:";
            for(const auto& match:s.completion_matches)options+=L"  "+match;
            append(s,options);
            s.scroll_offset=0;
            InvalidateRect(s.canvas,nullptr,FALSE);
            return;
        }
    }

    const int count=static_cast<int>(s.completion_matches.size());
    if(!count)return;
    if(s.completion_index<0)s.completion_index=reverse?count-1:0;
    else s.completion_index=(s.completion_index+(reverse?count-1:1))%count;

    const auto& candidate=s.completion_matches[static_cast<size_t>(s.completion_index)];
    std::wstring updated=current;
    updated.replace(token_start,token_end-token_start,candidate);
    const DWORD caret=static_cast<DWORD>(token_start+candidate.size());
    set_input(s,updated,caret);
    s.completion_last=updated;
    s.completion_caret=caret;
}

bool navigate_history(State& s,bool previous) {
    const std::wstring current=input_text(s.input);
    DWORD selection_start=0,selection_end=0;
    SendMessageW(s.input,EM_GETSEL,reinterpret_cast<WPARAM>(&selection_start),
                 reinterpret_cast<LPARAM>(&selection_end));
    if(selection_start!=selection_end ||
       selection_end!=GetWindowTextLengthW(s.input))return false;

    if(s.index<s.history.size() && current!=s.history_current){
        s.index=s.history.size();
        s.draft=current;
        s.history_prefix=current;
    }
    if(s.index==s.history.size()){
        if(!previous)return true;
        s.draft=current;
        s.history_prefix=current;
    }

    if(previous){
        size_t cursor=s.index;
        while(cursor>0){
            --cursor;
            if(starts_with_ci(s.history[cursor],s.history_prefix)){
                s.index=cursor;
                s.history_current=s.history[cursor];
                set_input(s,s.history_current,static_cast<DWORD>(s.history_current.size()));
                return true;
            }
        }
        return true;
    }

    size_t cursor=s.index+1;
    while(cursor<s.history.size()){
        if(starts_with_ci(s.history[cursor],s.history_prefix)){
            s.index=cursor;
            s.history_current=s.history[cursor];
            set_input(s,s.history_current,static_cast<DWORD>(s.history_current.size()));
            return true;
        }
        ++cursor;
    }
    s.index=s.history.size();
    s.history_current.clear();
    set_input(s,s.draft,static_cast<DWORD>(s.draft.size()));
    return true;
}
enum KeyModifier : unsigned {
    KeyCtrl = 1u << 0,
    KeyShift = 1u << 1,
    KeyAlt = 1u << 2,
    KeyRightAlt = 1u << 3,
    KeyCaps = 1u << 4,
    KeyUp = 1u << 15
};

void invalidate_input(State& s) {
    RECT r{};
    GetClientRect(s.window,&r);
    RECT footer{0,std::max(0,static_cast<int>(r.bottom)-footer_height),r.right,r.bottom};
    InvalidateRect(s.window,&footer,FALSE);
}
void handle_console_key(State& s, WPARAM key, LPARAM packed) {
    const UINT vk=static_cast<UINT>(key);
    const unsigned scan=LOWORD(packed);
    const unsigned mods=HIWORD(packed);
    if(mods&KeyUp) {
        SendMessageW(s.input,WM_KEYUP,vk,MAKELPARAM(scan,0));
        return;
    }
    const bool ctrl=(mods&KeyCtrl)!=0;
    const bool shift=(mods&KeyShift)!=0;
    const bool alt=(mods&KeyAlt)!=0;
    const bool right_alt=(mods&KeyRightAlt)!=0;
    if(!ctrl && (!alt || right_alt) && vk>='A' && vk<='Z') {
        const bool upper=shift ^ ((mods&KeyCaps)!=0);
        const wchar_t ch=static_cast<wchar_t>(upper?vk:vk+('a'-'A'));
        SendMessageW(s.input,WM_CHAR,ch,0);
        const int caret=GetWindowTextLengthW(s.input);
        SendMessageW(s.input,EM_SETSEL,caret,caret);
        invalidate_input(s);
        return;
    }
    if(vk==VK_ESCAPE){hide(s);return;}
    if(vk==VK_TAB){complete_command(s,shift);invalidate_input(s);return;}
    if(vk==VK_RETURN){execute(s);invalidate_input(s);return;}
    if(vk==VK_UP || vk==VK_DOWN){
        if(navigate_history(s,vk==VK_UP)){invalidate_input(s);return;}
    }
    if(vk==VK_PRIOR || vk==VK_NEXT ||
       ((vk==VK_HOME || vk==VK_END) && ctrl)){
        RECT r{};GetClientRect(s.canvas,&r);
        const int page=std::max(1,(static_cast<int>(r.bottom)-38)/row_height);
        const int limit=std::max(0,static_cast<int>(s.lines.size())-page);
        if(vk==VK_HOME)s.scroll_offset=limit;
        else if(vk==VK_END){s.scroll_offset=0;s.horizontal_offset=0;}
        else s.scroll_offset=std::clamp(s.scroll_offset+(vk==VK_PRIOR?page:-page),0,limit);
        InvalidateRect(s.canvas,nullptr,FALSE);
        return;
    }
    if(ctrl) {
        switch(vk) {
        case 'A': SendMessageW(s.input,EM_SETSEL,0,-1);invalidate_input(s);return;
        case 'C':
            if(shift){SendMessageW(s.output,EM_SETSEL,0,-1);SendMessageW(s.output,WM_COPY,0,0);}
            else SendMessageW(s.input,WM_COPY,0,0);
            return;
        case 'V': SendMessageW(s.input,WM_PASTE,0,0);invalidate_input(s);return;
        case 'X': SendMessageW(s.input,WM_CUT,0,0);invalidate_input(s);return;
        case 'Z': SendMessageW(s.input,EM_UNDO,0,0);invalidate_input(s);return;
        }
    }
    switch(vk) {
    case VK_BACK: case VK_DELETE: case VK_LEFT: case VK_RIGHT:
    case VK_HOME: case VK_END: case VK_INSERT:
        SendMessageW(s.input,WM_KEYDOWN,vk,MAKELPARAM(scan,0));
        invalidate_input(s);
        return;
    default: break;
    }
}

LRESULT CALLBACK keyboard_hook_proc(int code, WPARAM message, LPARAM data) {
    State* s=hook_owner;
    if(code!=HC_ACTION || !s || !IsWindow(s->window))
        return CallNextHookEx(s?s->keyboard_hook:nullptr,code,message,data);
    const auto* key=reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
    const UINT vk=key->vkCode;
    if(vk<256) {
        if(message==WM_KEYDOWN || message==WM_SYSKEYDOWN)
            s->keyboard_state[vk]|=0x80;
        else if(message==WM_KEYUP || message==WM_SYSKEYUP)
            s->keyboard_state[vk]&=0x7f;
        s->keyboard_state[VK_SHIFT]=(s->keyboard_state[VK_LSHIFT]|s->keyboard_state[VK_RSHIFT])&0x80;
        s->keyboard_state[VK_CONTROL]=(s->keyboard_state[VK_LCONTROL]|s->keyboard_state[VK_RCONTROL])&0x80;
        s->keyboard_state[VK_MENU]=(s->keyboard_state[VK_LMENU]|s->keyboard_state[VK_RMENU])&0x80;
        if(vk==VK_CAPITAL && (message==WM_KEYDOWN || message==WM_SYSKEYDOWN))
            s->keyboard_state[VK_CAPITAL]^=1;
        if(vk==VK_NUMLOCK && (message==WM_KEYDOWN || message==WM_SYSKEYDOWN))
            s->keyboard_state[VK_NUMLOCK]^=1;
    }
    const bool down=message==WM_KEYDOWN || message==WM_SYSKEYDOWN;
    const bool up=message==WM_KEYUP || message==WM_SYSKEYUP;
    if(!down && !up)return CallNextHookEx(s->keyboard_hook,code,message,data);

    // Consume matching key-up events even if the console was hidden meanwhile.
    if(up && vk<256 && s->suppressed_keys[vk]) {
        const unsigned mods=(s->keyboard_state[VK_CONTROL]&0x80?KeyCtrl:0)|
            (s->keyboard_state[VK_SHIFT]&0x80?KeyShift:0)|
            (s->keyboard_state[VK_MENU]&0x80?KeyAlt:0)|
            (s->keyboard_state[VK_RMENU]&0x80?KeyRightAlt:0)|
            (s->keyboard_state[VK_CAPITAL]&1?KeyCaps:0)|KeyUp;
        PostMessageW(s->window,keyboard_message,vk,
                     MAKELPARAM(key->scanCode,mods));
        s->suppressed_keys[vk]=0;
        return 1;
    }
    if(!down)return CallNextHookEx(s->keyboard_hook,code,message,data);

    const bool visible=IsWindowVisible(s->window)!=FALSE;
    const HWND foreground=GetForegroundWindow();
    if(visible && foreground!=s->game) {
        PostMessageW(s->window,toggle_message,1,0);
        return CallNextHookEx(s->keyboard_hook,code,message,data);
    }
    if(vk==VK_OEM_3 && (visible || game_window(foreground))) {
        if(vk<256)s->suppressed_keys[vk]=1;
        return PostMessageW(s->window,toggle_message,0,0)?1:
            CallNextHookEx(s->keyboard_hook,code,message,data);
    }
    if(!visible)return CallNextHookEx(s->keyboard_hook,code,message,data);

    const bool ctrl=(s->keyboard_state[VK_CONTROL]&0x80)!=0;
    const bool shift=(s->keyboard_state[VK_SHIFT]&0x80)!=0;
    const bool alt=(s->keyboard_state[VK_MENU]&0x80)!=0;
    const bool right_alt=(s->keyboard_state[VK_RMENU]&0x80)!=0;
    // Keep OS/app switching shortcuts available while the console is open.
    if(vk==VK_LWIN || vk==VK_RWIN || vk==VK_MENU || vk==VK_LMENU ||
       vk==VK_RMENU || (vk==VK_TAB && alt) || (vk==VK_F4 && alt) ||
       (vk==VK_ESCAPE && ctrl) || vk==VK_CONTROL || vk==VK_LCONTROL ||
       vk==VK_RCONTROL || vk==VK_SHIFT || vk==VK_LSHIFT || vk==VK_RSHIFT)
        return CallNextHookEx(s->keyboard_hook,code,message,data);


    const unsigned mods=(ctrl?KeyCtrl:0)|(shift?KeyShift:0)|
        (alt?KeyAlt:0)|(right_alt?KeyRightAlt:0)|
        ((s->keyboard_state[VK_CAPITAL]&1)?KeyCaps:0);
    if(!PostMessageW(s->window,keyboard_message,vk,
                     MAKELPARAM(key->scanCode,mods)))
        return CallNextHookEx(s->keyboard_hook,code,message,data);
    if(vk<256)s->suppressed_keys[vk]=1;

    // Translate printable keys using the current layout and a private key-state
    // snapshot; the game keeps foreground focus and never receives these keys.
    if((vk<'A' || vk>'Z') && (!ctrl || right_alt)) {
        if(!alt || right_alt) {
            wchar_t chars[8]{};
            const HKL layout=GetKeyboardLayout(0);
            UINT scan=key->scanCode;
            if(!scan)scan=MapVirtualKeyExW(vk,MAPVK_VK_TO_VSC,layout);
            if(key->flags&LLKHF_EXTENDED)scan|=0x100u;
            const int count=ToUnicodeEx(vk,scan,s->keyboard_state,chars,8,0,layout);
            if(count>0) {
                for(int i=0;i<count;++i)
                    if(chars[i]>=0x20 && chars[i]!=0x7f)
                        PostMessageW(s->window,input_char_message,chars[i],0);
            } else if(vk>='A' && vk<='Z') {
                const bool upper=shift ^ ((s->keyboard_state[VK_CAPITAL]&1)!=0);
                const wchar_t ch=static_cast<wchar_t>(upper?vk:vk+('a'-'A'));
                PostMessageW(s->window,input_char_message,ch,0);
            } else if(vk==VK_SPACE) {
                PostMessageW(s->window,input_char_message,L' ',0);
            }
        }
    }
    return 1;
}
LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto* s = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        s = static_cast<State*>(
            reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
    }
    if (!s) return DefWindowProcW(hwnd, msg, w, l);

    switch (msg) {
    case WM_SIZE: {
        const int width = LOWORD(l);
        const int height = HIWORD(l);
        if (s->canvas) {
            MoveWindow(s->canvas, 1, header_height,
                       std::max(1, width - 2),
                       std::max(1, height - header_height - footer_height), TRUE);
        }
        if (s->input) {
            MoveWindow(s->input, 40, height - 51,
                       std::max(1, width - 56), 23, TRUE);
        }
        return 0;
    }
    case WM_TIMER:
        if (w == animation_timer && IsWindowVisible(hwnd) && s->effects) {
            const auto elapsed = GetTickCount64() - s->animation_started;
            const BYTE alpha = static_cast<BYTE>(160 + std::min<ULONGLONG>(95, elapsed * 95 / 180));
            if (s->fading) {
                SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
                s->fading = elapsed < 180;
            }
            if (!s->fading) KillTimer(hwnd, animation_timer);
        }
        return 0;
    case WM_PRINTCLIENT:
        paint_window(*s, hwnd, reinterpret_cast<HDC>(w));
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        paint_window(*s, hwnd, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(w), RGB(220, 238, 241));
        SetBkColor(reinterpret_cast<HDC>(w), RGB(15, 18, 23));
        SetBkMode(reinterpret_cast<HDC>(w), OPAQUE);
        return reinterpret_cast<LRESULT>(s->input_brush);
    case WM_ERASEBKGND: {
        RECT r{};
        GetClientRect(hwnd, &r);
        FillRect(reinterpret_cast<HDC>(w), &r, s->brush);
        return 1;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEWHEEL:
        return 0;
    case WM_CLOSE:
        hide(*s);
        return 0;
    case keyboard_message:
        handle_console_key(*s,w,l);
        return 0;
    case input_char_message:
        SendMessageW(s->input,WM_CHAR,w,l);
        { const int caret=GetWindowTextLengthW(s->input); SendMessageW(s->input,EM_SETSEL,caret,caret); }
        invalidate_input(*s);
        return 0;
    case toggle_message:
        if(l || IsWindowVisible(hwnd)) hide(*s);
        else {
            const HWND foreground=GetForegroundWindow();
            if(game_window(foreground))show(*s,foreground);
        }
        return 0;
    case mouse_capture_probe_message:
        return GetCapture()==nullptr ? TRUE : FALSE;    case submit_message:
        try {
            execute(*s);
        } catch (...) {
            append(*s, L"Command failed.");
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

void loop() {
    State s;
    HINSTANCE inst = GetModuleHandleW(nullptr);

    WNDCLASSW output_cls{};
    output_cls.hInstance = inst;
    output_cls.lpfnWndProc = output_proc;
    output_cls.lpszClassName = output_class;
    output_cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    const bool output_registered = RegisterClassW(&output_cls) != 0;

    WNDCLASSW cls{};
    cls.hInstance = inst;
    cls.lpfnWndProc = window_proc;
    cls.lpszClassName = window_class;
    cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));

    s.brush = CreateSolidBrush(RGB(18, 21, 26));
    s.input_brush = CreateSolidBrush(RGB(15, 18, 23));
    s.font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    s.title_font = CreateFontW(-17, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                               L"Segoe UI");
    s.small_font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                               L"Segoe UI");

    const bool registered = RegisterClassW(&cls) != 0;
    if (registered && output_registered && s.brush && s.input_brush &&
        s.font && s.title_font && s.small_font) {
        s.window = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, window_class, L"Sunward Developer Console",
            WS_POPUP | WS_CLIPCHILDREN, 0, 0, 1080, 500,
            nullptr, nullptr, inst, &s);

        if (s.window) {
            const LONG_PTR overlay_style=GetWindowLongPtrW(s.window,GWL_EXSTYLE) |
                WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
            SetLastError(0);
            SetWindowLongPtrW(s.window,GWL_EXSTYLE,overlay_style);
            SetWindowPos(s.window,nullptr,0,0,0,0,
                SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
            s.output = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | ES_MULTILINE | ES_READONLY,
                -2, -2, 1, 1, s.window, nullptr, inst, nullptr);
            s.canvas = CreateWindowExW(
                0, output_class, L"",
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                1, header_height, 1078, 388,
                s.window, nullptr, inst, &s);
            s.input = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | ES_AUTOHSCROLL,
                40, 449, 1024, 23, s.window, nullptr, inst, nullptr);
        }

        if (s.input && s.output && s.canvas) {
            SendMessageW(s.output, EM_SETLIMITTEXT, max_output, 0);
            SendMessageW(s.input, EM_SETLIMITTEXT, max_input, 0);
            SetLayeredWindowAttributes(s.window, 0, 255, LWA_ALPHA);
            SendMessageW(s.input, WM_SETFONT,
                         reinterpret_cast<WPARAM>(s.font), TRUE);
            hook_owner=&s;
            for(unsigned vk=0;vk<256;++vk)
                if(GetAsyncKeyState(static_cast<int>(vk))&0x8000)s.keyboard_state[vk]|=0x80;
            s.keyboard_state[VK_CAPITAL]=(GetKeyState(VK_CAPITAL)&1)?1:0;
            s.keyboard_state[VK_NUMLOCK]=(GetKeyState(VK_NUMLOCK)&1)?1:0;
            HMODULE hook_module=nullptr;
            const BOOL module_found=GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&keyboard_hook_proc),&hook_module);
            if(module_found && hook_module)
                s.keyboard_hook=SetWindowsHookExW(WH_KEYBOARD_LL,keyboard_hook_proc,hook_module,0);
            if(s.keyboard_hook) {
                append(s, std::wstring(L"SUNWARD / DEVELOPER CONSOLE ") + console_version);
                append(s, L"Keyboard-only input | mouse passthrough | Script Hook VI ABI " +
                          std::to_wstring(SUNWARD_SCRIPT_ABI));
                append(s, L"Type help to inspect commands. Tab completes; Up/Down recalls history.");
                ready_status = SUNWARD_OK;
            } else {
                hook_owner=nullptr;
            }        }
    }

    SetEvent(ready_event);
    if (ready_status == SUNWARD_OK) {
        for (;;) {
            const DWORD wait = MsgWaitForMultipleObjects(
                1, &stop_event, FALSE, 25, QS_ALLINPUT);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED) break;
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    SetEvent(stop_event);
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            for(const auto& result:sunward::host::extensions::take_replies())append(s,result);
            if (IsWindowVisible(s.window) && GetForegroundWindow() != s.game)
                hide(s);
        }
    }

    if (s.keyboard_hook) {
        UnhookWindowsHookEx(s.keyboard_hook);
        s.keyboard_hook=nullptr;
    }
    hook_owner=nullptr;
    if (s.window) DestroyWindow(s.window);
    if (registered) UnregisterClassW(window_class, inst);
    if (output_registered) UnregisterClassW(output_class, inst);
    if (s.font) DeleteObject(s.font);
    if (s.title_font) DeleteObject(s.title_font);
    if (s.small_font) DeleteObject(s.small_font);
    if (s.input_brush) DeleteObject(s.input_brush);
    if (s.brush) DeleteObject(s.brush);
}

void shutdown() {
    if (stop_event) SetEvent(stop_event);
    if (worker) {
        if (worker->joinable()) worker->join();
        delete worker;
        worker = nullptr;
    }
    diagnostic_callbacks={};
    if (ready_event) {
        CloseHandle(ready_event);
        ready_event = nullptr;
    }
    if (stop_event) {
        CloseHandle(stop_event);
        stop_event = nullptr;
    }
}
} // namespace

namespace sunward::console {
int32_t start(const SunwardScriptHostV1* api) {
    const sunward::sdk::Host sdk_host(api);
    const auto checked = sdk_host.require_size(
        offsetof(SunwardScriptHostV1, log) + sizeof(api->log));
    if (checked != SUNWARD_OK) return checked;
    if (worker) return SUNWARD_BUSY;
    (void)sdk_host.copy_diagnostics(diagnostic_callbacks);
    ready_status = SUNWARD_INTERNAL_ERROR;
    stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ready_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop_event || !ready_event) {
        shutdown();
        return SUNWARD_IO_ERROR;
    }
    try {
        worker = new std::thread(loop);
    } catch (...) {
        shutdown();
        return SUNWARD_INTERNAL_ERROR;
    }
    if (WaitForSingleObject(ready_event, 3000) != WAIT_OBJECT_0 ||
        ready_status != SUNWARD_OK) {
        shutdown();
        return SUNWARD_INTERNAL_ERROR;
    }
    sdk_host.log_startup(L"Developer console");
    (void)sdk_host.log(L"Built-in Developer Console " SUNWARD_HOOK_VERSION_TEXT L" ready: tilde");
    return SUNWARD_OK;
}

void stop() {
    shutdown();
}
} // namespace sunward::console
