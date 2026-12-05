#ifndef RPA_D2D_PRIMITIVES_H
#define RPA_D2D_PRIMITIVES_H

/*
 * rpa_d2d_primitives.h — 共用 Direct2D / DirectWrite 繪製原語
 *
 * 提供節點卡片、控制流/資料流多形狀端口、貝茲連線、狀態徽章與文字格式建立輔助。
 */

#include "rpa_theme_tokens.h"

#include <d2d1.h>
#include <dwrite.h>

namespace rpa::theme {

/* 建立指定字體尺寸與字重的 IDWriteTextFormat */
HRESULT CreateTextFormatD2D(
    IDWriteFactory*     dwrite,
    float               dip_size,
    DWRITE_FONT_WEIGHT  weight,
    bool                monospace,
    IDWriteTextFormat** out_fmt
) noexcept;

/* 建立圖示字型格式（Segoe Fluent Icons / Segoe MDL2 Assets） */
HRESULT CreateIconFormatD2D(
    IDWriteFactory*     dwrite,
    float               dip_size,
    IDWriteTextFormat** out_fmt
) noexcept;

/* 繪製控制流箭頭端口（▶ 朝右，filled 表示已連線） */
void DrawExecPortGlyph(
    ID2D1Factory*          factory,
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    D2D1_POINT_2F          center,
    float                  radius,
    bool                   filled,
    const D2D1_COLOR_F&    color
) noexcept;

/* 依資料型態繪製資料流端口（List=方形、Map=菱形、Custom=六角形、Any=空心環、其餘=圓形） */
void DrawDataPortGlyph(
    ID2D1Factory*          factory,
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    D2D1_POINT_2F          center,
    float                  radius,
    uint32_t               data_type,
    bool                   filled,
    const D2D1_COLOR_F&    color
) noexcept;

/* 繪製水平進出之三次貝茲連線（支援可選虛線樣式，用於執行中流動效果） */
void DrawBezierWire(
    ID2D1Factory*          factory,
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    D2D1_POINT_2F          p0,
    D2D1_POINT_2F          p1,
    const D2D1_COLOR_F&    color,
    float                  stroke_width,
    ID2D1StrokeStyle*      stroke_style = nullptr
) noexcept;

/* 繪製圓角膠囊狀態徽章 */
void DrawStatusBadge(
    ID2D1RenderTarget*     rt,
    ID2D1SolidColorBrush*  brush,
    IDWriteTextFormat*     font,
    const D2D1_RECT_F&     rect,
    const wchar_t*         text,
    const D2D1_COLOR_F&    bg_color,
    const D2D1_COLOR_F&    text_color
) noexcept;

} /* namespace rpa::theme */

#endif /* RPA_D2D_PRIMITIVES_H */
