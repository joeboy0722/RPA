#ifndef RPA_DPI_UTILS_H
#define RPA_DPI_UTILS_H

/*
 * rpa_dpi_utils.h — Windows Per-Monitor DPI 換算、字型建立與深色標題列工具
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cmath>
#include <cstdint>

namespace rpa::theme {

/* 取得視窗所在顯示器 DPI（備援系統 DPI 與 96） */
UINT GetWindowDpi(HWND hwnd) noexcept;

/* DIP <-> 實體像素換算 */
inline int ScaleDip(int dip, UINT dpi) noexcept {
    return ::MulDiv(dip, static_cast<int>(dpi), 96);
}

inline float ScaleDipF(float dip, UINT dpi) noexcept {
    return dip * (static_cast<float>(dpi) / 96.0f);
}

inline int UnscaleDip(int px, UINT dpi) noexcept {
    return (dpi == 0) ? px : ::MulDiv(px, 96, static_cast<int>(dpi));
}

inline float UnscaleDipF(float px, UINT dpi) noexcept {
    return (dpi == 0) ? px : (px * 96.0f / static_cast<float>(dpi));
}

/* 建立依 DPI 縮放的 GDI UI 字型（呼叫端負責 DeleteObject） */
HFONT CreateScaledUiFont(
    UINT  dpi,
    float dip_size,
    int   weight    = FW_NORMAL,
    bool  monospace = false
) noexcept;

/* 建立依 DPI 縮放的系統圖示字型（Segoe Fluent Icons -> Segoe MDL2 Assets） */
const wchar_t* SelectAvailableIconFontName() noexcept;
HFONT          CreateScaledIconFont(UINT dpi, float dip_size) noexcept;

/* 套用 Windows 10 1809+ / Windows 11 原生深色標題列（失敗安全忽略） */
void ApplyImmersiveDarkTitleBar(HWND hwnd) noexcept;

} /* namespace rpa::theme */

#endif /* RPA_DPI_UTILS_H */
