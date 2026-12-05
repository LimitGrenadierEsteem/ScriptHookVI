#include "status_overlay_surface.h"

#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sunward::status_overlay {
namespace {

DWORD graphics_error(Gdiplus::Status status) noexcept {
    switch (status) {
    case Gdiplus::Ok: return ERROR_SUCCESS;
    case Gdiplus::OutOfMemory: return ERROR_NOT_ENOUGH_MEMORY;
    case Gdiplus::InvalidParameter: return ERROR_INVALID_PARAMETER;
    case Gdiplus::NotImplemented: return ERROR_CALL_NOT_IMPLEMENTED;
    case Gdiplus::Win32Error: {
        const DWORD error = GetLastError();
        return error ? error : ERROR_GEN_FAILURE;
    }
    default: return ERROR_GEN_FAILURE;
    }
}

DWORD allocation_error() noexcept {
    const DWORD error = GetLastError();
    return error ? error : ERROR_NOT_ENOUGH_MEMORY;
}

bool rounded_path(Gdiplus::GraphicsPath& path, float width, float height,
    float scale) noexcept {
    // Inset by half the stroke so the outer border stays inside the DIB.
    const float inset = 0.5f * scale;
    const float diameter = 20.0f * scale;
    const float right = width - inset;
    const float bottom = height - inset;
    return path.AddArc(inset, inset, diameter, diameter, 180, 90) == Gdiplus::Ok
        && path.AddArc(right - diameter, inset, diameter, diameter, 270, 90) == Gdiplus::Ok
        && path.AddArc(right - diameter, bottom - diameter,
            diameter, diameter, 0, 90) == Gdiplus::Ok
        && path.AddArc(inset, bottom - diameter, diameter, diameter, 90, 90) == Gdiplus::Ok
        && path.CloseFigure() == Gdiplus::Ok;
}

} // namespace

Surface::~Surface() noexcept {
    if (dc_ && original_bitmap_) SelectObject(dc_, original_bitmap_);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
    if (gdiplus_token_) Gdiplus::GdiplusShutdown(gdiplus_token_);
}

bool Surface::prepare(int width, int height, int reserve_height) noexcept {
    if (!gdiplus_token_) {
        Gdiplus::GdiplusStartupInput input;
        const auto status = Gdiplus::GdiplusStartup(&gdiplus_token_, &input, nullptr);
        if (status != Gdiplus::Ok) {
            gdiplus_token_ = 0;
            error_ = graphics_error(status);
            return false;
        }
    }
    const int capacity_height = std::max(height, reserve_height);
    if (bitmap_ && width_ == width && capacity_height_ >= capacity_height) {
        height_ = height;
        return true;
    }
    if (!dc_) {
        dc_ = CreateCompatibleDC(nullptr);
        if (!dc_) {
            error_ = allocation_error();
            return false;
        }
    }

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -capacity_height; // top-down; scan0 is the visible first row
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) {
        error_ = allocation_error();
        if (bitmap) DeleteObject(bitmap);
        return false;
    }
    HGDIOBJ previous = SelectObject(dc_, bitmap);
    if (!previous || previous == HGDI_ERROR) {
        error_ = allocation_error();
        DeleteObject(bitmap);
        return false;
    }
    if (!original_bitmap_) original_bitmap_ = previous;
    if (bitmap_) DeleteObject(bitmap_);
    bitmap_ = bitmap;
    pixels_ = static_cast<std::uint32_t*>(bits);
    width_ = width;
    height_ = height;
    capacity_height_ = capacity_height;
    return true;
}

bool Surface::render(UINT dpi, const StatusText& text, BYTE opacity) noexcept {
    error_ = ERROR_SUCCESS;
    dpi = std::clamp(dpi, 96u, 384u);
    const unsigned information_rows = static_cast<unsigned>(!text.summary.empty())
        + static_cast<unsigned>(!text.activity.empty())
        + static_cast<unsigned>(!text.detail.empty())
        + static_cast<unsigned>(!text.game.empty())
        + static_cast<unsigned>(!text.api.empty())
        + static_cast<unsigned>(!text.health.empty());
    const int content_bottom = 46 + 18 * static_cast<int>(information_rows);
    const int width = MulDiv(340, static_cast<int>(dpi), 96);
    const int height = MulDiv(content_bottom + 34, static_cast<int>(dpi), 96);
    if (!prepare(width, height)) return false;
    dpi_ = dpi;
    blend_alpha_ = 255;

    // GDI+ writes directly to the DIB's premultiplied storage. Starting from
    // transparent black makes every pixel outside the silhouette truly empty.
    std::memset(pixels_, 0, static_cast<std::size_t>(width) * height * sizeof(*pixels_));
    Gdiplus::Bitmap image(width, height, width * 4, PixelFormat32bppPARGB,
        reinterpret_cast<BYTE*>(pixels_));
    Gdiplus::Graphics graphics(&image);
    const float scale = static_cast<float>(dpi) / 96.0f;
    auto check = [this](Gdiplus::Status result) noexcept {
        if (result == Gdiplus::Ok) return true;
        error_ = graphics_error(result);
        return false;
    };
    if (!check(image.GetLastStatus()) || !check(graphics.GetLastStatus())
        || !check(graphics.SetPageUnit(Gdiplus::UnitPixel))
        || !check(graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias))
        || !check(graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality))
        || !check(graphics.SetCompositingMode(Gdiplus::CompositingModeSourceOver))
        || !check(graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit)))
        return false;

    Gdiplus::GraphicsPath outline;
    if (!rounded_path(outline, static_cast<float>(width), static_cast<float>(height), scale)) {
        error_ = ERROR_GEN_FAILURE;
        return false;
    }
    Gdiplus::SolidBrush background(Gdiplus::Color(opacity, 16, 22, 30));
    Gdiplus::Pen border(Gdiplus::Color(240, 54, 72, 91), scale);
    if (!check(background.GetLastStatus()) || !check(border.GetLastStatus())
        || !check(graphics.FillPath(&background, &outline))
        || !check(graphics.DrawPath(&border, &outline))
        // Text and footer decoration share the same silhouette. Never paint
        // an opaque child/background rectangle behind the curved corners.
        || !check(graphics.SetClip(&outline, Gdiplus::CombineModeIntersect))) return false;

    Gdiplus::FontFamily regular_family(L"Segoe UI");
    Gdiplus::FontFamily title_family(L"Segoe UI Semibold");
    const auto* regular = regular_family.GetLastStatus() == Gdiplus::Ok
        ? &regular_family : Gdiplus::FontFamily::GenericSansSerif();
    const bool semibold_available = title_family.GetLastStatus() == Gdiplus::Ok;
    const auto* heading = semibold_available ? &title_family : regular;
    if (!regular || !heading) {
        error_ = ERROR_GEN_FAILURE;
        return false;
    }
    Gdiplus::Font title_font(heading, 15.0f * scale,
        semibold_available ? Gdiplus::FontStyleRegular : Gdiplus::FontStyleBold,
        Gdiplus::UnitPixel);
    Gdiplus::Font status_font(regular, 12.0f * scale,
        Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font detail_font(regular, 11.0f * scale,
        Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush title_brush(Gdiplus::Color(255, 235, 241, 248));
    Gdiplus::SolidBrush status_brush(text.warning
        ? Gdiplus::Color(255, 244, 184, 80) : Gdiplus::Color(255, 116, 224, 153));
    Gdiplus::SolidBrush dot_brush(text.warning
        ? Gdiplus::Color(255, 244, 184, 80) : Gdiplus::Color(255, 82, 218, 132));
    Gdiplus::SolidBrush summary_brush(Gdiplus::Color(255, 210, 221, 233));
    Gdiplus::SolidBrush detail_brush(Gdiplus::Color(255, 166, 182, 199));
    Gdiplus::SolidBrush hint_brush(Gdiplus::Color(255, 176, 199, 224));
    Gdiplus::Pen divider(Gdiplus::Color(160, 54, 72, 91), scale);
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    if (!check(title_font.GetLastStatus()) || !check(status_font.GetLastStatus())
        || !check(detail_font.GetLastStatus()) || !check(title_brush.GetLastStatus())
        || !check(status_brush.GetLastStatus()) || !check(dot_brush.GetLastStatus())
        || !check(summary_brush.GetLastStatus()) || !check(detail_brush.GetLastStatus())
        || !check(hint_brush.GetLastStatus()) || !check(divider.GetLastStatus())
        || !check(format.GetLastStatus())
        || !check(format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap
            | Gdiplus::StringFormatFlagsNoFitBlackBox))
        || !check(format.SetLineAlignment(Gdiplus::StringAlignmentCenter))
        || !check(format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter))) return false;

    const Gdiplus::RectF title_rect(14.0f * scale, 4.0f * scale,
        static_cast<float>(width) - 28.0f * scale, 19.0f * scale);
    const Gdiplus::RectF status_rect(29.0f * scale, 23.0f * scale,
        static_cast<float>(width) - 43.0f * scale, 20.0f * scale);
    if (!check(graphics.DrawString(L"SCRIPT HOOK VI", -1, &title_font,
            title_rect, &format, &title_brush))
        || !check(graphics.DrawString(text.status.c_str(), -1, &status_font,
            status_rect, &format, &status_brush))
        || !check(graphics.FillEllipse(&dot_brush, 14.0f * scale, 29.0f * scale,
            8.0f * scale, 8.0f * scale))) return false;

    float row_top = 46.0f;
    if (!text.game.empty()) {
        const Gdiplus::RectF game_rect(14.0f * scale, row_top * scale,
            static_cast<float>(width) - 28.0f * scale, 18.0f * scale);
        if (!check(graphics.DrawString(text.game.c_str(), -1, &status_font,
                game_rect, &format, &summary_brush))) return false;
        row_top += 18.0f;
    }
    if (!text.api.empty()) {
        const Gdiplus::RectF api_rect(14.0f * scale, row_top * scale,
            static_cast<float>(width) - 28.0f * scale, 18.0f * scale);
        if (!check(graphics.DrawString(text.api.c_str(), -1, &detail_font,
                api_rect, &format, &detail_brush))) return false;
        row_top += 18.0f;
    }
    if (!text.health.empty()) {
        const Gdiplus::RectF health_rect(14.0f * scale, row_top * scale,
            static_cast<float>(width) - 28.0f * scale, 18.0f * scale);
        if (!check(graphics.DrawString(text.health.c_str(), -1, &detail_font,
            health_rect, &format, &detail_brush))) return false;
        row_top += 18.0f;
    }
    if (!text.summary.empty()) {
        const Gdiplus::RectF summary_rect(14.0f * scale, row_top * scale,
            static_cast<float>(width) - 28.0f * scale, 18.0f * scale);
        if (!check(graphics.DrawString(text.summary.c_str(), -1, &status_font,
            summary_rect, &format, &summary_brush))) return false;
        row_top += 18.0f;
    }
    if (!text.activity.empty()) {
        const Gdiplus::RectF activity_rect(14.0f * scale, row_top * scale,
            static_cast<float>(width) - 28.0f * scale, 18.0f * scale);
        if (!check(graphics.DrawString(text.activity.c_str(), -1, &detail_font,
            activity_rect, &format, &detail_brush))) return false;
        row_top += 18.0f;
    }
    if (!text.detail.empty()) {
        const Gdiplus::RectF detail_rect(14.0f * scale, row_top * scale,
            static_cast<float>(width) - 28.0f * scale, 18.0f * scale);
        if (!check(graphics.DrawString(text.detail.c_str(), -1, &detail_font,
            detail_rect, &format, &detail_brush))) return false;
    }
    const float divider_y = (static_cast<float>(content_bottom) + 5.0f) * scale;
    const Gdiplus::RectF hint_rect(14.0f * scale,
        (static_cast<float>(content_bottom) + 11.0f) * scale,
        static_cast<float>(width) - 28.0f * scale, 16.0f * scale);
    if (!check(graphics.DrawLine(&divider, 14.0f * scale, divider_y,
            static_cast<float>(width) - 14.0f * scale, divider_y))
        || !check(graphics.DrawString(text.hint.c_str(), -1, &detail_font,
            hint_rect, &format, &hint_brush))) return false;
    graphics.Flush(Gdiplus::FlushIntentionSync);
    return check(graphics.GetLastStatus());
}

bool Surface::reveal(const Surface& full, double progress,
    sunward::sdk::RevealStyle style) noexcept {
    error_ = ERROR_SUCCESS;
    if (this == &full || !full.pixels_ || !full.dc_ || !std::isfinite(progress)) {
        error_ = ERROR_INVALID_PARAMETER;
        return false;
    }
    progress = std::clamp(progress, 0.0, 1.0);
    if (style == sunward::sdk::RevealStyle::fade) {
        if (!prepare(full.width_, full.height_, full.height_)) return false;
        dpi_ = full.dpi_;
        blend_alpha_ = static_cast<BYTE>(std::lround(255.0 * progress));
        const auto bytes = static_cast<std::size_t>(width_) * height_ * sizeof(*pixels_);
        if (blend_alpha_ == 0) std::memset(pixels_, 0, bytes);
        else std::memcpy(pixels_, full.pixels_, bytes);
        return true;
    }
    // A very short rectangle cannot have four useful rounded corners. Start
    // from a faint capsule and unfold upward; the zero-alpha endpoint is empty.
    const int minimum_height = std::min(full.height_,
        (21 * static_cast<int>(full.dpi_) + 95) / 96);
    const int height = std::max(minimum_height,
        static_cast<int>(std::ceil(static_cast<double>(full.height_) * progress)));
    if (!prepare(full.width_, height, full.height_)) return false;
    dpi_ = full.dpi_;
    blend_alpha_ = static_cast<BYTE>(std::lround(255.0 * progress));
    const auto bytes = static_cast<std::size_t>(width_) * height_ * sizeof(*pixels_);
    if (blend_alpha_ == 0) {
        std::memset(pixels_, 0, bytes);
        return true;
    }

    const auto offset = static_cast<std::size_t>(full.height_ - height_) * width_;
    std::memcpy(pixels_, full.pixels_ + offset, bytes);
    if (height_ == full.height_) return true;

    // The bottom corners already belong to the cached card. Only the newly
    // cropped top needs another alpha mask; masking the bottom again would
    // multiply its antialiased edge twice and create a dark fringe.
    const float radius = 10.5f * static_cast<float>(dpi_) / 96.0f;
    const int corner = static_cast<int>(std::ceil(radius));
    auto apply_mask = [](std::uint32_t value, unsigned coverage) noexcept {
        if (coverage == 0) return std::uint32_t{0};
        if (coverage == 255) return value;
        std::uint32_t result = 0;
        for (unsigned shift : {0u, 8u, 16u, 24u}) {
            const auto channel = (((value >> shift) & 0xffu) * coverage + 127u) / 255u;
            result |= channel << shift;
        }
        return result;
    };
    for (int y = 0; y < corner; ++y) {
        const float dy = radius - (static_cast<float>(y) + 0.5f);
        for (int x = 0; x < corner; ++x) {
            const float dx = radius - (static_cast<float>(x) + 0.5f);
            const float coverage = std::clamp(radius + 0.5f - std::sqrt(dx * dx + dy * dy),
                0.0f, 1.0f);
            const auto mask = static_cast<unsigned>(std::lround(coverage * 255.0f));
            const auto left = static_cast<std::size_t>(y) * width_ + x;
            const auto right = static_cast<std::size_t>(y) * width_ + width_ - 1 - x;
            pixels_[left] = apply_mask(pixels_[left], mask);
            pixels_[right] = apply_mask(pixels_[right], mask);
        }
    }
    return true;
}

} // namespace sunward::status_overlay
