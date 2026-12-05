#include "rpa_dpi_utils.h"

#include <dwmapi.h>

namespace rpa::theme {
namespace {

int CALLBACK EnumFontCheckProc(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lParam) {
    *reinterpret_cast<bool*>(lParam) = true;
    return 0;
}

bool IsFontInstalled(const wchar_t* face_name) noexcept {
    HDC hdc = ::GetDC(nullptr);
    if (!hdc) return false;
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    ::lstrcpynW(lf.lfFaceName, face_name, LF_FACESIZE);
    bool found = false;
    ::EnumFontFamiliesExW(hdc, &lf, &EnumFontCheckProc, reinterpret_cast<LPARAM>(&found), 0);
    ::ReleaseDC(nullptr, hdc);
    return found;
}

} /* namespace */

UINT GetWindowDpi(HWND hwnd) noexcept {
    using PFN_GetDpiForWindow = UINT(WINAPI*)(HWND);
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        auto fn = reinterpret_cast<PFN_GetDpiForWindow>(
            ::GetProcAddress(user32, "GetDpiForWindow"));
        if (fn) {
            UINT d = fn(hwnd);
            if (d >= 72) return d;
        }
    }
    HDC hdc = ::GetDC(hwnd);
    if (hdc) {
        int d = ::GetDeviceCaps(hdc, LOGPIXELSX);
        ::ReleaseDC(hwnd, hdc);
        if (d >= 72) return static_cast<UINT>(d);
    }
    return 96;
}

HFONT CreateScaledUiFont(UINT dpi, float dip_size, int weight, bool monospace) noexcept {
    int px_height = -static_cast<int>(std::lround(ScaleDipF(dip_size, dpi)));
    const wchar_t* face = L"Microsoft JhengHei UI";
    if (monospace) {
        face = IsFontInstalled(L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
    }
    LOGFONTW lf{};
    lf.lfHeight         = px_height;
    lf.lfWeight         = weight;
    lf.lfCharSet        = DEFAULT_CHARSET;
    lf.lfQuality        = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = monospace ? (FIXED_PITCH | FF_MODERN) : (VARIABLE_PITCH | FF_SWISS);
    ::lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
    return ::CreateFontIndirectW(&lf);
}

const wchar_t* SelectAvailableIconFontName() noexcept {
    static const wchar_t* s_cached = nullptr;
    if (!s_cached) {
        s_cached = IsFontInstalled(L"Segoe Fluent Icons")
            ? L"Segoe Fluent Icons"
            : L"Segoe MDL2 Assets";
    }
    return s_cached;
}

HFONT CreateScaledIconFont(UINT dpi, float dip_size) noexcept {
    int px_height = -static_cast<int>(std::lround(ScaleDipF(dip_size, dpi)));
    LOGFONTW lf{};
    lf.lfHeight  = px_height;
    lf.lfWeight  = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    ::lstrcpynW(lf.lfFaceName, SelectAvailableIconFontName(), LF_FACESIZE);
    return ::CreateFontIndirectW(&lf);
}

void ApplyImmersiveDarkTitleBar(HWND hwnd) noexcept {
    if (!hwnd) return;
    BOOL use_dark = TRUE;
    /* 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Win11 / Win10 2004+)；19 為早期 Win10 1809/1903 */
    constexpr DWORD kAttrNew = 20;
    constexpr DWORD kAttrOld = 19;
    if (FAILED(::DwmSetWindowAttribute(hwnd, kAttrNew, &use_dark, sizeof(use_dark)))) {
        ::DwmSetWindowAttribute(hwnd, kAttrOld, &use_dark, sizeof(use_dark));
    }
}

} /* namespace rpa::theme */
