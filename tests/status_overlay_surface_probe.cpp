#include "../src/status_overlay_surface.h"

#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iostream>
#include <limits>
#include <vector>

namespace {
using sunward::status_overlay::Surface;
using sunward::status_overlay::StatusText;

StatusText sample_text(bool detailed = false) {
    StatusText text;
    text.status = L"v0.4.15 | ABI 1 | LOADED";
    text.summary = L"Loaded 2 ASI | Tick-active 2";
    text.activity = L"Found 3 | Tasks 7/9 | Svc 4";
    if (detailed) text.detail = L"Rejected 0 | Quarantined 0 | Errors 0";
    text.hint = L"F3  HIDE / SHOW";
    return text;
}

std::uint32_t pixel(const Surface& surface, int x, int y) {
    return surface.pixels()[static_cast<std::size_t>(y) * surface.width() + x];
}

unsigned alpha(std::uint32_t value) { return value >> 24; }

#define REQUIRE(x) do { if (!(x)) { std::cerr << "FAIL surface: " #x "\n"; return false; } } while (0)
bool check_surface(UINT requested_dpi, bool summary, bool detailed) {
    Surface surface;
    auto text = sample_text(detailed);
    if (!summary) text.summary.clear();
    REQUIRE(surface.render(requested_dpi, text));
    const UINT dpi = std::clamp(requested_dpi, 96u, 384u);
    REQUIRE(surface.dc() && surface.pixels());
    REQUIRE(surface.width() == MulDiv(340, static_cast<int>(dpi), 96));
    const int logical_height = 80 + (summary ? 18 : 0) + 18 + (detailed ? 18 : 0);
    REQUIRE(surface.height() == MulDiv(logical_height, static_cast<int>(dpi), 96));
    const int right = surface.width() - 1;
    const int bottom = surface.height() - 1;
    REQUIRE(pixel(surface, 0, 0) == 0);
    REQUIRE(pixel(surface, right, 0) == 0);
    REQUIRE(pixel(surface, 0, bottom) == 0);
    REQUIRE(pixel(surface, right, bottom) == 0);

    unsigned smoothed_corner_pixels = 0;
    const int corner = MulDiv(12, static_cast<int>(dpi), 96);
    for (int y = 0; y < surface.height(); ++y) {
        for (int x = 0; x < surface.width(); ++x) {
            const auto value = pixel(surface, x, y);
            const unsigned a = alpha(value);
            // ULW_ALPHA expects premultiplied BGRA, including completely
            // transparent pixels. Straight-alpha edges create dark fringes.
            REQUIRE((value & 0xffu) <= a);
            REQUIRE(((value >> 8) & 0xffu) <= a);
            REQUIRE(((value >> 16) & 0xffu) <= a);
            if (x < corner && y < corner && a > 0 && a < 224)
                ++smoothed_corner_pixels;
        }
    }
    REQUIRE(smoothed_corner_pixels > 0);
    const int sample_y = surface.height() - MulDiv(3, static_cast<int>(dpi), 96);
    REQUIRE(alpha(pixel(surface, surface.width() / 2, sample_y)) == 224);

    const int dot_x = MulDiv(18, static_cast<int>(dpi), 96);
    const int dot_y = MulDiv(33, static_cast<int>(dpi), 96);
    const auto green = pixel(surface, dot_x, dot_y);
    text.status = L"v0.4.15 | ABI 1 | CHECK LOG";
    text.warning = true;
    if (detailed) text.detail = L"Rejected 1 | Quarantined 0 | Errors 0";
    REQUIRE(surface.render(requested_dpi, text, 128));
    REQUIRE(alpha(pixel(surface, surface.width() / 2, sample_y)) == 128);
    REQUIRE(pixel(surface, dot_x, dot_y) != green);
    REQUIRE(alpha(pixel(surface, dot_x, dot_y)) == 255);
    return true;
}

bool check_independent_rows(UINT dpi) {
    Surface surface;
    StatusText blank;
    // Spaces reserve all information rows without drawing any glyphs.
    blank.status = blank.game = blank.api = blank.health = blank.summary = blank.activity = blank.detail = blank.hint = L" ";
    REQUIRE(surface.render(dpi, blank));
    const int width = surface.width();
    const int height = surface.height();
    const std::vector<std::uint32_t> background(surface.pixels(),
        surface.pixels() + static_cast<std::size_t>(width) * height);
    struct Row {
        std::wstring StatusText::* member;
        int top, bottom;
    };
    const Row rows[] = {
        {&StatusText::status, 23, 43},
        {&StatusText::game, 46, 64},
        {&StatusText::api, 64, 82},
        {&StatusText::health, 82, 100},
        {&StatusText::summary, 100, 118},
        {&StatusText::activity, 118, 136},
        {&StatusText::detail, 136, 154},
        {&StatusText::hint, 165, 181},
    };
    for (const auto& row : rows) {
        auto text = blank;
        text.*(row.member) = row.member == &StatusText::hint
            ? L"F3  HIDE / SHOW" : std::wstring(300, L'W');
        REQUIRE(surface.render(dpi, text));
        REQUIRE(surface.width() == width && surface.height() == height);
        unsigned changed = 0;
        // Pixel differences prove each row actually renders, while long
        // values remain in their row and cannot overwrite the keyboard hint.
        const int top = row.top * static_cast<int>(dpi) / 96 - 1;
        const int bottom = (row.bottom * static_cast<int>(dpi) + 95) / 96 + 1;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const auto offset = static_cast<std::size_t>(y) * width + x;
                const auto value = surface.pixels()[offset];
                if (background[offset] == 0) REQUIRE(value == 0);
                if (value != background[offset]) {
                    ++changed;
                    REQUIRE(y >= top && y < bottom);
                }
            }
        }
        REQUIRE(changed > 0);
    }

    auto text = blank;
    text.hint = L"F3  HIDE / SHOW";
    REQUIRE(surface.render(dpi, text));
    const std::vector<std::uint32_t> with_hint(surface.pixels(),
        surface.pixels() + static_cast<std::size_t>(width) * height);
    text.status = text.game = text.api = text.health = text.summary = text.activity = text.detail = std::wstring(300, L'W');
    REQUIRE(surface.render(dpi, text));
    const int footer_top = MulDiv(159, static_cast<int>(dpi), 96);
    for (int y = footer_top; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto offset = static_cast<std::size_t>(y) * width + x;
            REQUIRE(surface.pixels()[offset] == with_hint[offset]);
        }
    }
    return true;
}

bool check_repeated_resize() {
    // Warm process-wide GDI+ font caches before comparing GDI object counts.
    {
        Surface warm;
        REQUIRE(warm.render(96, sample_text()));
    }
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    {
        Surface surface;
        for (unsigned i = 0; i < 64; ++i) {
            auto text = sample_text(i % 3 == 0);
            if (i % 2) text.summary.clear();
            if (i % 3 == 0) text.status = std::wstring(200, L'W');
            text.warning = i % 3 == 0;
            REQUIRE(surface.render(i % 2 ? 120 : 192, text));
            REQUIRE(surface.last_error() == ERROR_SUCCESS);
        }
        const DWORD during = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        REQUIRE(!before || during <= before + 4);
    }
    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    REQUIRE(!before || after <= before + 2);
    return true;
}

bool check_reveal(UINT dpi) {
    Surface full;
    Surface frame;
    REQUIRE(full.render(dpi, sample_text(true)));
    const std::vector<std::uint32_t> original(full.pixels(),
        full.pixels() + static_cast<std::size_t>(full.width()) * full.height());
    REQUIRE(frame.reveal(full, 0.0));
    const auto* storage = frame.pixels();
    const HDC dc = frame.dc();
    int previous_height = 0;
    std::vector<std::uint32_t> halfway;
    for (double progress : {0.0, 0.25, 0.5, 1.0}) {
        REQUIRE(frame.reveal(full, progress));
        REQUIRE(frame.pixels() == storage && frame.dc() == dc);
        REQUIRE(frame.width() == full.width());
        REQUIRE(frame.height() >= previous_height && frame.height() <= full.height());
        REQUIRE(frame.blend_alpha() == static_cast<BYTE>(std::lround(255.0 * progress)));
        previous_height = frame.height();
        const int right = frame.width() - 1;
        const int bottom = frame.height() - 1;
        REQUIRE(pixel(frame, 0, 0) == 0 && pixel(frame, right, 0) == 0);
        REQUIRE(pixel(frame, 0, bottom) == 0 && pixel(frame, right, bottom) == 0);
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                const auto value = pixel(frame, x, y);
                const auto a = alpha(value);
                REQUIRE((value & 0xffu) <= a);
                REQUIRE(((value >> 8) & 0xffu) <= a);
                REQUIRE(((value >> 16) & 0xffu) <= a);
                if (progress == 0.0) REQUIRE(value == 0);
            }
        }
        if (progress > 0.0) {
            // The center column and bottom edge must be the same cached
            // pixels, proving an anchored crop rather than squeezed glyphs.
            const int offset = full.height() - frame.height();
            for (int y = 0; y < frame.height(); ++y)
                REQUIRE(pixel(frame, frame.width() / 2, y)
                    == pixel(full, full.width() / 2, offset + y));
            for (int x = 0; x < frame.width(); ++x)
                REQUIRE(pixel(frame, x, bottom) == pixel(full, x, full.height() - 1));
            if (progress < 1.0) {
                const int inset = 2 * static_cast<int>(dpi) / 96;
                REQUIRE(pixel(full, inset, offset + inset) != 0);
                REQUIRE(pixel(frame, inset, inset) == 0); // New rounded top.
                unsigned antialiased = 0;
                const int corner = MulDiv(11, static_cast<int>(dpi), 96);
                for (int y = 0; y < corner; ++y) {
                    for (int x = 0; x < corner; ++x) {
                        const auto value = pixel(frame, x, y);
                        if (value != 0 && value != pixel(full, x, offset + y))
                            ++antialiased;
                    }
                }
                REQUIRE(antialiased > 0);
            }
        }
        if (progress == 0.5) {
            halfway.assign(frame.pixels(), frame.pixels()
                + static_cast<std::size_t>(frame.width()) * frame.height());
        }
        if (progress == 1.0) {
            REQUIRE(frame.height() == full.height());
            REQUIRE(std::equal(original.begin(), original.end(), frame.pixels()));
        }
    }
    REQUIRE(frame.reveal(full, 0.5)); // Reversing uses the exact same crop.
    REQUIRE(std::equal(halfway.begin(), halfway.end(), frame.pixels()));
    REQUIRE(std::equal(original.begin(), original.end(), full.pixels()));
    REQUIRE(!frame.reveal(full, std::numeric_limits<double>::quiet_NaN()));
    REQUIRE(frame.last_error() == ERROR_INVALID_PARAMETER);
    REQUIRE(frame.reveal(full, -1.0) && frame.blend_alpha() == 0);
    REQUIRE(frame.reveal(full, 2.0) && frame.blend_alpha() == 255);
    REQUIRE(frame.last_error() == ERROR_SUCCESS);
    REQUIRE(frame.pixels() == storage && frame.dc() == dc);
    return true;
}

bool check_reveal_lifetime() {
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    {
        Surface full;
        Surface frame;
        REQUIRE(full.render(192, sample_text(true)));
        REQUIRE(frame.reveal(full, 0.0));
        const auto* storage = frame.pixels();
        const HDC dc = frame.dc();
        for (unsigned i = 0; i < 128; ++i) {
            REQUIRE(frame.reveal(full, static_cast<double>(i % 33) / 32.0));
            REQUIRE(frame.pixels() == storage && frame.dc() == dc);
        }
        const DWORD during = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        REQUIRE(!before || during <= before + 6);
    }
    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    REQUIRE(!before || after <= before + 2);
    return true;
}

bool save_preview(const wchar_t* path, double progress = 1.0) {
    Surface full;
    Surface surface;
    REQUIRE(full.render(192, sample_text(true)));
    REQUIRE(surface.reveal(full, progress));
    UINT count = 0, bytes = 0;
    REQUIRE(Gdiplus::GetImageEncodersSize(&count, &bytes) == Gdiplus::Ok && bytes);
    std::vector<BYTE> storage(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(storage.data());
    REQUIRE(Gdiplus::GetImageEncoders(count, bytes, encoders) == Gdiplus::Ok);
    const CLSID* png = nullptr;
    for (UINT i = 0; i < count; ++i) {
        if (encoders[i].MimeType && std::wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            png = &encoders[i].Clsid;
            break;
        }
    }
    REQUIRE(png);
    std::vector<std::uint32_t> presented(surface.pixels(), surface.pixels()
        + static_cast<std::size_t>(surface.width()) * surface.height());
    // PNG has no SourceConstantAlpha. Bake that presentation multiplier into
    // the preview only; the production cache remains unmodified.
    for (auto& pixel : presented) {
        std::uint32_t result = 0;
        for (unsigned shift : {0u, 8u, 16u, 24u}) {
            const auto channel = (((pixel >> shift) & 0xffu)
                * surface.blend_alpha() + 127u) / 255u;
            result |= channel << shift;
        }
        pixel = result;
    }
    Gdiplus::Bitmap image(surface.width(), surface.height(), surface.width() * 4,
        PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(presented.data()));
    REQUIRE(image.GetLastStatus() == Gdiplus::Ok);
    REQUIRE(image.Save(path, png, nullptr) == Gdiplus::Ok);
    return true;
}
#undef REQUIRE
} // namespace

int wmain(int argc, wchar_t** argv) {
    for (UINT dpi : {96u, 120u, 144u, 168u, 192u, 240u, 384u, 0u, 1000u}) {
        for (bool summary : {false, true}) {
            for (bool detailed : {false, true}) {
                if (!check_surface(dpi, summary, detailed)) return 1;
            }
        }
    }
    for (UINT dpi : {96u, 120u, 144u, 168u, 192u, 384u}) {
        if (!check_independent_rows(dpi)) return 1;
    }
    if (!check_repeated_resize()) return 1;
    for (UINT dpi : {96u, 120u, 144u, 192u, 384u}) {
        if (!check_reveal(dpi)) return 1;
    }
    {
        Surface full, faded;
        if (!full.render(144, sample_text(true))) return 1;
        if (!faded.reveal(full, 0.5, sunward::sdk::RevealStyle::fade)) return 1;
        if (faded.width() != full.width() || faded.height() != full.height()
            || faded.blend_alpha() != 128) return 1;
        if (!std::equal(full.pixels(), full.pixels()
                + static_cast<std::size_t>(full.width()) * full.height(),
                faded.pixels())) return 1;
        if (!faded.reveal(full, 0, sunward::sdk::RevealStyle::fade)) return 1;
        for (int i = 0; i < faded.width() * faded.height(); ++i)
            if (faded.pixels()[i] != 0) return 1;
    }
    if (!check_reveal_lifetime()) return 1;
    if (argc == 3 && std::wcscmp(argv[1], L"--preview") == 0) {
        if (!save_preview(argv[2])) return 1;
    } else if (argc == 4 && std::wcscmp(argv[1], L"--preview-reveal") == 0) {
        wchar_t* end = nullptr;
        const double progress = std::wcstod(argv[2], &end);
        if (end == argv[2] || *end != L'\0' || !std::isfinite(progress)
            || progress < 0.0 || progress > 1.0) return 2;
        if (!save_preview(argv[3], progress)) return 1;
    } else if (argc != 1) {
        std::cerr << "usage: status_overlay_surface_probe [--preview output.png] "
                     "[--preview-reveal progress output.png]\n";
        return 2;
    }
    std::cout << "per-pixel alpha, antialiased corners, premultiplication, DPI, "
                 "independent summary/activity/detail/F3 rows, clipping, warning color "
                 "and repeated resize; cached reveal 0/25/50/100%, rounded "
                 "intermediate frames and reusable buffer lifetime PASS\n";
    return 0;
}
