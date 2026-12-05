#ifndef RPA_UI_PICKERS_H
#define RPA_UI_PICKERS_H

/*
 * rpa_ui_pickers.h — Module UI 共用 Win32 互動取參與影像預覽工具
 *
 * 僅供 modules_ui/ 內部靜態連結使用，零第三方依賴，純 Win32 + GDI。
 * 提供：螢幕取點、螢幕框選區域、目標視窗紅框標示、BMP 讀寫與 BGRA 影像預覽。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rpa::ui {

/* 全螢幕半透明覆蓋層：十字準星螢幕取點（左鍵確認，右鍵或 ESC 取消） */
bool PickScreenPoint(HWND owner, POINT& out_pt);

/* 全螢幕半透明覆蓋層：左鍵拖曳框選螢幕矩形區域（放開確認，右鍵或 ESC 取消） */
bool PickScreenRect(HWND owner, RECT& out_rect);

/* 建立頂層穿透式紅框標示指定螢幕矩形，持續 duration_ms 後自動消失（非阻塞） */
void HighlightWindowRect(const RECT& rc, int duration_ms = 900);

/* 純 C++ 32-bit Top-Down BGRA BMP 檔案讀寫（支援讀取 24/32-bit BMP） */
bool SaveBgraToBmpFile(const std::string& path_utf8, const uint8_t* bgra, uint32_t w, uint32_t h, uint32_t stride);
bool LoadBgraFromBmpFile(const std::string& path_utf8, std::vector<uint8_t>& out_bgra, uint32_t& out_w, uint32_t& out_h);

/* 使用 GDI StretchDIBits 等比例繪製 BGRA 預覽圖，並可選疊加紅色比對結果框與中心十字 */
void DrawBgraPreview(
    HDC            hdc,
    const RECT&    dst_rect,
    const uint8_t* bgra,
    uint32_t       w,
    uint32_t       h,
    const RECT*    match_overlay_rect = nullptr
);

} /* namespace rpa::ui */

#endif /* RPA_UI_PICKERS_H */
