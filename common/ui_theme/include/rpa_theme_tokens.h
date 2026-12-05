#ifndef RPA_THEME_TOKENS_H
#define RPA_THEME_TOKENS_H

/*
 * rpa_theme_tokens.h — RPA Studio 與 Module UI 共用深色設計系統 Token
 *
 * 僅供 Studio 與 Module UI DLL 建置期靜態連結，嚴禁由功能模塊或 WorkflowEngine 引入。
 * 規範依據：docs/UI_UX_REFACTOR_PLAN.md 第 3 節
 */

#include "rpa_module_api.h"
#include "rpa_types.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1.h>

#include <cstdint>
#include <string_view>

namespace rpa::theme {

/* 統一定義的 RGBA 色彩結構（0~255） */
struct ColorRgba {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    constexpr ColorRgba() = default;
    constexpr ColorRgba(uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca = 255)
        : r(cr), g(cg), b(cb), a(ca) {}

    constexpr ColorRgba WithAlpha(uint8_t new_a) const noexcept {
        return ColorRgba(r, g, b, new_a);
    }

    constexpr COLORREF ToColorRef() const noexcept {
        return RGB(r, g, b);
    }

    D2D1_COLOR_F ToD2D() const noexcept {
        return D2D1::ColorF(
            static_cast<float>(r) / 255.0f,
            static_cast<float>(g) / 255.0f,
            static_cast<float>(b) / 255.0f,
            static_cast<float>(a) / 255.0f
        );
    }
};

/* ============================================================================
 * 1. 核心介面色彩 Token（冷灰深色系，單一強調色）
 * ============================================================================ */
inline constexpr ColorRgba kBgApp          { 0x1B, 0x1D, 0x21 }; /* #1B1D21 視窗底、命令列 */
inline constexpr ColorRgba kBgPanel        { 0x20, 0x22, 0x27 }; /* #202227 側欄、檢視器、輸出面板 */
inline constexpr ColorRgba kBgCanvas       { 0x16, 0x17, 0x1A }; /* #16171A 畫布底 */
inline constexpr ColorRgba kBgInput        { 0x15, 0x16, 0x1A }; /* #15161A 輸入框、下拉框 */
inline constexpr ColorRgba kBgElevated     { 0x24, 0x27, 0x2D }; /* #24272D 浮動面板、選單底 */

inline constexpr ColorRgba kSurfaceNode    { 0x27, 0x2A, 0x30 }; /* #272A30 節點本體、卡片 */
inline constexpr ColorRgba kSurfaceHover   { 0x2F, 0x33, 0x3A }; /* #2F333A 懸停 */
inline constexpr ColorRgba kSurfaceActive  { 0x36, 0x3B, 0x43 }; /* #363B43 按下／選中列 */

inline constexpr ColorRgba kBorderSubtle   { 0x2E, 0x32, 0x38 }; /* #2E3238 分隔線、次格線 */
inline constexpr ColorRgba kBorderDefault  { 0x3A, 0x3F, 0x47 }; /* #3A3F47 控制項邊框、主格線 */
inline constexpr ColorRgba kBorderStrong   { 0x4D, 0x54, 0x60 }; /* #4D5460 懸停邊框 */

inline constexpr ColorRgba kTextPrimary    { 0xE4, 0xE6, 0xEA }; /* #E4E6EA 主文字 */
inline constexpr ColorRgba kTextSecondary  { 0x9B, 0xA1, 0xAB }; /* #9BA1AB 次要文字、標籤 */
inline constexpr ColorRgba kTextDisabled   { 0x5E, 0x64, 0x6D }; /* #5E646D 停用文字 */

inline constexpr ColorRgba kAccent         { 0x3D, 0x8B, 0xFD }; /* #3D8BFD 焦點、選取、主要按鈕 */
inline constexpr ColorRgba kAccentHover    { 0x56, 0x9C, 0xFF }; /* #569CFF 主要按鈕懸停 */
inline constexpr ColorRgba kAccentPressed  { 0x2B, 0x73, 0xDE }; /* #2B73DE 主要按鈕按下 */
inline constexpr ColorRgba kAccentMuted    { 0x3D, 0x8B, 0xFD, 0x38 }; /* #3D8BFD @ 22% 選取底 */

inline constexpr ColorRgba kStateRunning   { 0xE8, 0xB0, 0x4A }; /* #E8B04A 執行中 */
inline constexpr ColorRgba kStateSuccess   { 0x3F, 0xB9, 0x7F }; /* #3FB97F 成功 */
inline constexpr ColorRgba kStateError     { 0xE5, 0x53, 0x4B }; /* #E5534B 失敗、危險按鈕 */
inline constexpr ColorRgba kStateWarning   { 0xD9, 0x9A, 0x2B }; /* #D99A2B 警告 */

inline constexpr ColorRgba kExecWire       { 0xE4, 0xE6, 0xEA }; /* 控制流連線與端口 */

/* 備註框調色盤（低飽和度半透明底與頂條） */
inline constexpr ColorRgba kNotePalette[] = {
    { 0x3D, 0x8B, 0xFD }, /* 藍 */
    { 0x3F, 0xB9, 0x7F }, /* 綠 */
    { 0xE8, 0xB0, 0x4A }, /* 琥珀 */
    { 0x9B, 0x87, 0xF5 }, /* 紫 */
    { 0xE5, 0x53, 0x4B }  /* 紅 */
};

/* ============================================================================
 * 2. 資料型別色（僅用於端口與資料連線）
 * ============================================================================ */
inline constexpr ColorRgba ColorForDataType(uint32_t data_type) noexcept {
    switch (data_type) {
        case RPA_TYPE_BOOL:          return { 0xE5, 0x53, 0x4B }; /* #E5534B */
        case RPA_TYPE_INT64:         return { 0x36, 0xC2, 0xC9 }; /* #36C2C9 */
        case RPA_TYPE_FLOAT64:       return { 0x8C, 0xCB, 0x4E }; /* #8CCB4E */
        case RPA_TYPE_STRING:        return { 0xE5, 0x7B, 0xC2 }; /* #E57BC2 */
        case RPA_TYPE_BYTES:         return { 0xA3, 0x94, 0x78 }; /* #A39478 */
        case RPA_TYPE_POINT:         return { 0xED, 0xB4, 0x3C }; /* #EDB43C */
        case RPA_TYPE_RECT:          return { 0xE4, 0x8A, 0x3A }; /* #E48A3A */
        case RPA_TYPE_IMAGE:         return { 0x4C, 0x9A, 0xFF }; /* #4C9AFF */
        case RPA_TYPE_WINDOW_HANDLE: return { 0xA2, 0x7C, 0xF2 }; /* #A27CF2 */
        case RPA_TYPE_LIST:
        case RPA_TYPE_MAP:           return { 0xAA, 0xB4, 0xC3 }; /* #AAB4C3 */
        case RPA_TYPE_CUSTOM:        return { 0xC0, 0xC6, 0xD0 }; /* #C0C6D0 */
        case RPA_TYPE_ANY:
        default:                     return { 0x8C, 0x93, 0x9D }; /* #8C939D */
    }
}

/* ============================================================================
 * 3. 節點分類色（依 node_kind 與頂層 category 字串做確定性雜湊，零硬編碼）
 * ============================================================================ */
inline constexpr ColorRgba kCategoryPalette[8] = {
    { 0x3D, 0x8B, 0xFD }, /* 鈷藍 */
    { 0x2F, 0xAD, 0x9F }, /* 青綠 */
    { 0xE4, 0x8A, 0x3A }, /* 琥珀橙 */
    { 0x67, 0xB8, 0x68 }, /* 苔綠 */
    { 0xD9, 0x6B, 0x9A }, /* 玫紅 */
    { 0x5C, 0x9E, 0xD6 }, /* 天藍 */
    { 0xC7, 0x9C, 0x46 }, /* 金 ochre */
    { 0x7E, 0x8E, 0xE6 }  /* 靛藍 */
};

inline constexpr ColorRgba ColorForNodeCategory(int32_t node_kind, std::string_view category) noexcept {
    if (node_kind == RPA_NODE_CONTROL_FLOW) {
        return { 0x9B, 0x87, 0xF5 }; /* #9B87F5 固定紫 */
    }
    if (node_kind == RPA_NODE_PURE) {
        return { 0x5C, 0xA8, 0x94 }; /* #5CA894 固定灰綠 */
    }
    /* 取第一層分類路徑（'/' 之前） */
    size_t slash = category.find('/');
    std::string_view top = (slash == std::string_view::npos) ? category : category.substr(0, slash);
    if (top.empty()) {
        return kCategoryPalette[0];
    }
    /* FNV-1a 32-bit 確定性雜湊 */
    uint32_t h = 2166136261u;
    for (char c : top) {
        h ^= static_cast<uint8_t>(c);
        h *= 16777619u;
    }
    return kCategoryPalette[h % 8u];
}

/* ============================================================================
 * 4. 間距、尺寸與圓角規範（DIP，4px 基準格）
 * ============================================================================ */
inline constexpr int   kSpace4  = 4;
inline constexpr int   kSpace8  = 8;
inline constexpr int   kSpace12 = 12;
inline constexpr int   kSpace16 = 16;
inline constexpr int   kSpace24 = 24;

inline constexpr float kRadiusControl = 3.0f;
inline constexpr float kRadiusNode    = 4.0f;
inline constexpr float kRadiusPanel   = 0.0f;

inline constexpr int   kCtrlHeightCompact = 24;
inline constexpr int   kCtrlHeightDialog  = 28;
inline constexpr int   kListRowHeight     = 26;
inline constexpr int   kCommandBarHeight  = 38;
inline constexpr int   kStatusBarHeight   = 24;
inline constexpr int   kPanelHeaderHeight = 28;

inline constexpr float kNodeMinWidth      = 180.0f;
inline constexpr float kNodeMaxWidth      = 320.0f;
inline constexpr float kNodeHeaderHeight  = 26.0f;
inline constexpr float kNodePortRowHeight = 20.0f;
inline constexpr float kCanvasGridMinor   = 16.0f;
inline constexpr float kCanvasGridMajor   = 128.0f;
inline constexpr float kCanvasSnapStep    = 8.0f;

/* ============================================================================
 * 5. 圖示字型碼位（Segoe Fluent Icons / Segoe MDL2 Assets 共通碼位）
 * ============================================================================ */
namespace IconGlyph {
inline constexpr wchar_t Play         = L'\uE768';
inline constexpr wchar_t Stop         = L'\uE71A';
inline constexpr wchar_t Save         = L'\uE74E';
inline constexpr wchar_t Open         = L'\uE8E5';
inline constexpr wchar_t NewDoc       = L'\uE7C3';
inline constexpr wchar_t Export       = L'\uEDE1';
inline constexpr wchar_t Undo         = L'\uE7A7';
inline constexpr wchar_t Redo         = L'\uE7A6';
inline constexpr wchar_t Search       = L'\uE721';
inline constexpr wchar_t Settings     = L'\uE713';
inline constexpr wchar_t Crosshair    = L'\uE81D';
inline constexpr wchar_t Crop         = L'\uE7A8';
inline constexpr wchar_t WindowIcon   = L'\uE737';
inline constexpr wchar_t FitView      = L'\uE9A6';
inline constexpr wchar_t ZoomIn       = L'\uE8A3';
inline constexpr wchar_t Check        = L'\uE73E';
inline constexpr wchar_t Error        = L'\uEA39';
inline constexpr wchar_t Warning      = L'\uE7BA';
inline constexpr wchar_t Info         = L'\uE946';
inline constexpr wchar_t Note         = L'\uE70B';
inline constexpr wchar_t Variable     = L'\uE943';
inline constexpr wchar_t Close        = L'\uE8BB';
inline constexpr wchar_t ChevronDown  = L'\uE70D';
inline constexpr wchar_t ChevronRight = L'\uE76C';
inline constexpr wchar_t Plus         = L'\uE710';
inline constexpr wchar_t Trash        = L'\uE74D';
inline constexpr wchar_t Copy         = L'\uE8C8';
inline constexpr wchar_t Paste        = L'\uE77F';
inline constexpr wchar_t Clear        = L'\uE894';
inline constexpr wchar_t Folder       = L'\uE8B7';
inline constexpr wchar_t Monitor      = L'\uE7F4';
inline constexpr wchar_t Keyboard     = L'\uE765';
inline constexpr wchar_t Mouse        = L'\uE962';
inline constexpr wchar_t Clock        = L'\uE823';
inline constexpr wchar_t Clipboard    = L'\uE77F';
} /* namespace IconGlyph */

} /* namespace rpa::theme */

#endif /* RPA_THEME_TOKENS_H */
