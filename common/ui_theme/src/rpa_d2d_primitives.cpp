#include "rpa_d2d_primitives.h"
#include "rpa_dpi_utils.h"

#include <cmath>
#include <cwchar>

namespace rpa::theme {
namespace {

template <typename T>
void SafeRel(T*& p) noexcept {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

void DrawPolygon(
    ID2D1Factory*         factory,
    ID2D1RenderTarget*    rt,
    ID2D1SolidColorBrush* brush,
    const D2D1_POINT_2F*  pts,
    size_t                count,
    bool                  filled,
    const D2D1_COLOR_F&   color,
    float                 stroke_w = 1.5f
) noexcept {
    if (!factory || !rt || !brush || !pts || count < 3) return;
    ID2D1PathGeometry* geom = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(factory->CreatePathGeometry(&geom)) && SUCCEEDED(geom->Open(&sink))) {
        sink->BeginFigure(pts[0], filled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
        for (size_t i = 1; i < count; ++i) {
            sink->AddLine(pts[i]);
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        brush->SetColor(color);
        if (filled) {
            rt->FillGeometry(geom, brush);
        } else {
            /* 空心時先以畫布深色填底，避免背後連線穿過 */
            ID2D1SolidColorBrush* bg_brush = nullptr;
            if (SUCCEEDED(rt->CreateSolidColorBrush(kSurfaceNode.ToD2D(), &bg_brush))) {
                rt->FillGeometry(geom, bg_brush);
                bg_brush->Release();
            }
            rt->DrawGeometry(geom, brush, stroke_w);
        }
    }
    SafeRel(sink);
    SafeRel(geom);
}

} /* namespace */

HRESULT CreateTextFormatD2D(
    IDWriteFactory*     dwrite,
    float               dip_size,
    DWRITE_FONT_WEIGHT  weight,
    bool                monospace,
    IDWriteTextFormat** out_fmt
) noexcept {
    if (!dwrite || !out_fmt) return E_INVALIDARG;
    const wchar_t* face = monospace ? L"Consolas" : L"Microsoft JhengHei UI";
    HRESULT hr = dwrite->CreateTextFormat(
        face, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, dip_size, L"zh-TW", out_fmt
    );
    if (SUCCEEDED(hr) && *out_fmt) {
        (*out_fmt)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        IDWriteInlineObject* ellipsis = nullptr;
        if (SUCCEEDED(dwrite->CreateEllipsisTrimmingSign(*out_fmt, &ellipsis))) {
            (*out_fmt)->SetTrimming(&trim, ellipsis);
            ellipsis->Release();
        }
    }
    return hr;
}

HRESULT CreateIconFormatD2D(
    IDWriteFactory*     dwrite,
    float               dip_size,
    IDWriteTextFormat** out_fmt
) noexcept {
    if (!dwrite || !out_fmt) return E_INVALIDARG;
    HRESULT hr = dwrite->CreateTextFormat(
        SelectAvailableIconFontName(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, dip_size, L"", out_fmt
    );
    if (SUCCEEDED(hr) && *out_fmt) {
        (*out_fmt)->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        (*out_fmt)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    return hr;
}

void DrawExecPortGlyph(
    ID2D1Factory*          factory,
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    D2D1_POINT_2F          center,
    float                  radius,
    bool                   filled,
    const D2D1_COLOR_F&    color
) noexcept {
    const D2D1_POINT_2F pts[5] = {
        D2D1::Point2F(center.x - radius * 0.85f, center.y - radius * 0.85f),
        D2D1::Point2F(center.x + radius * 0.15f, center.y - radius * 0.85f),
        D2D1::Point2F(center.x + radius * 1.05f, center.y),
        D2D1::Point2F(center.x + radius * 0.15f, center.y + radius * 0.85f),
        D2D1::Point2F(center.x - radius * 0.85f, center.y + radius * 0.85f)
    };
    DrawPolygon(factory, rt, brush, pts, 5, filled, color, 1.5f);
}

void DrawDataPortGlyph(
    ID2D1Factory*          factory,
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    D2D1_POINT_2F          center,
    float                  radius,
    uint32_t               data_type,
    bool                   filled,
    const D2D1_COLOR_F&    color
) noexcept {
    if (!rt || !brush) return;

    if (data_type == RPA_TYPE_LIST) {
        D2D1_RECT_F rc = D2D1::RectF(
            center.x - radius * 0.8f, center.y - radius * 0.8f,
            center.x + radius * 0.8f, center.y + radius * 0.8f
        );
        if (filled) {
            brush->SetColor(color);
            rt->FillRectangle(rc, brush);
        } else {
            brush->SetColor(kSurfaceNode.ToD2D());
            rt->FillRectangle(rc, brush);
            brush->SetColor(color);
            rt->DrawRectangle(rc, brush, 1.5f);
        }
        return;
    }

    if (data_type == RPA_TYPE_MAP) {
        const D2D1_POINT_2F pts[4] = {
            D2D1::Point2F(center.x, center.y - radius),
            D2D1::Point2F(center.x + radius, center.y),
            D2D1::Point2F(center.x, center.y + radius),
            D2D1::Point2F(center.x - radius, center.y)
        };
        DrawPolygon(factory, rt, brush, pts, 4, filled, color, 1.5f);
        return;
    }

    if (data_type == RPA_TYPE_CUSTOM) {
        D2D1_POINT_2F pts[6]{};
        for (int i = 0; i < 6; ++i) {
            float ang = static_cast<float>(i) * 1.04719755f; /* 60 deg */
            pts[i] = D2D1::Point2F(
                center.x + radius * std::cos(ang),
                center.y + radius * std::sin(ang)
            );
        }
        DrawPolygon(factory, rt, brush, pts, 6, filled, color, 1.5f);
        return;
    }

    D2D1_ELLIPSE el = D2D1::Ellipse(center, radius, radius);
    if (data_type == RPA_TYPE_ANY) {
        /* Any 型別永遠繪製為空心雙環或空心環 */
        brush->SetColor(kSurfaceNode.ToD2D());
        rt->FillEllipse(el, brush);
        brush->SetColor(color);
        rt->DrawEllipse(el, brush, filled ? 2.1f : 1.5f);
        return;
    }

    if (filled) {
        brush->SetColor(color);
        rt->FillEllipse(el, brush);
    } else {
        brush->SetColor(kSurfaceNode.ToD2D());
        rt->FillEllipse(el, brush);
        brush->SetColor(color);
        rt->DrawEllipse(el, brush, 1.5f);
    }
}

void DrawBezierWire(
    ID2D1Factory*          factory,
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    D2D1_POINT_2F          p0,
    D2D1_POINT_2F          p1,
    const D2D1_COLOR_F&    color,
    float                  stroke_width,
    ID2D1StrokeStyle*      stroke_style
) noexcept {
    if (!factory || !rt || !brush) return;
    ID2D1PathGeometry* geom = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(factory->CreatePathGeometry(&geom)) && SUCCEEDED(geom->Open(&sink))) {
        float dx = std::fabs(p1.x - p0.x) * 0.5f;
        if (dx < 45.0f) dx = 45.0f;
        sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(p0.x + dx, p0.y),
            D2D1::Point2F(p1.x - dx, p1.y),
            p1
        ));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();
        brush->SetColor(color);
        rt->DrawGeometry(geom, brush, stroke_width, stroke_style);
    }
    SafeRel(sink);
    SafeRel(geom);
}

void DrawStatusBadge(
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    IDWriteTextFormat*     font,
    const D2D1_RECT_F&     rect,
    const wchar_t*         text,
    const D2D1_COLOR_F&    bg_color,
    const D2D1_COLOR_F&    text_color
) noexcept {
    if (!rt || !brush) return;
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, kRadiusControl, kRadiusControl);
    brush->SetColor(bg_color);
    rt->FillRoundedRectangle(rr, brush);
    if (font && text && text[0] != L'\0') {
        brush->SetColor(text_color);
        D2D1_RECT_F tr = D2D1::RectF(rect.left + 4.0f, rect.top, rect.right - 4.0f, rect.bottom);
        rt->DrawTextW(text, static_cast<UINT32>(std::wcslen(text)), font, tr, brush);
    }
}

} /* namespace rpa::theme */
