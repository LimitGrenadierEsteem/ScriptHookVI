#pragma once

#include "status_overlay_model.h"

#include <windows.h>
#include <cstdint>

namespace sunward::status_overlay {

// Thread-confined, premultiplied BGRA image for UpdateLayeredWindow/ULW_ALPHA.
// The rounded silhouette is part of the alpha channel, not a window region or
// color key. A caller must not mix this surface with SetLayeredWindowAttributes.
class Surface final {
public:
    Surface() noexcept = default;
    ~Surface() noexcept;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    // DPI is bounded to 96..384. Summary/detail rows are sized independently;
    // the keyboard hint keeps its own footer and cannot be displaced by them.
    // Opacity affects the card background; text remains readable and opaque.
    bool render(UINT dpi, const StatusText& text, BYTE opacity = 224) noexcept;

    // Reuse a cached full card without re-rendering fonts/statistics. Keep the
    // bottom rows, round the newly exposed top edge, and fade via ULW's global
    // alpha. The two surfaces must be distinct. Progress is clamped to 0..1;
    // zero produces a transparent frame, one preserves the full card exactly.
    bool reveal(const Surface& full, double progress,
        sunward::sdk::RevealStyle style = sunward::sdk::RevealStyle::unfold) noexcept;

    HDC dc() const noexcept { return dc_; }
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    const std::uint32_t* pixels() const noexcept { return pixels_; }
    BYTE blend_alpha() const noexcept { return blend_alpha_; }
    DWORD last_error() const noexcept { return error_; }

private:
    bool prepare(int width, int height, int reserve_height = 0) noexcept;

    ULONG_PTR gdiplus_token_ = 0;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_bitmap_ = nullptr;
    std::uint32_t* pixels_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int capacity_height_ = 0;
    UINT dpi_ = 96;
    BYTE blend_alpha_ = 255;
    DWORD error_ = ERROR_SUCCESS;
};

} // namespace sunward::status_overlay
