#ifndef RPA_UI_KIT_H
#define RPA_UI_KIT_H

/*
 * rpa_ui_kit.h — Module UI DLL 共用深色對話框外殼、自繪元件與測試輔助
 *
 * 僅供 modules_ui/ 內部建置期靜態連結使用，不增加任何執行期 UI DLL 相依。
 * 規範依據：docs/UI_UX_REFACTOR_PLAN.md 第 7 節
 */

#include "rpa_module_api.h"
#include "rpa_module_ui_api.h"
#include "rpa_dpi_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <functional>
#include <string>

namespace rpa::ui {

enum class ButtonVariant {
    Secondary = 0,
    Primary,
    Ghost,
    Danger
};

/* 深色模態對話框主題與繪製輔助 */
class DarkDialogTheme {
public:
    DarkDialogTheme() = default;
    ~DarkDialogTheme();

    DarkDialogTheme(const DarkDialogTheme&) = delete;
    DarkDialogTheme& operator=(const DarkDialogTheme&) = delete;

    void Init(HWND hwnd);
    void UpdateDpi(HWND hwnd, UINT new_dpi);
    void Dispose();

    UINT  Dpi() const noexcept { return dpi_; }
    int   S(int dip) const noexcept;
    HFONT FontUi()    const noexcept { return font_ui_; }
    HFONT FontBold()  const noexcept { return font_bold_; }
    HFONT FontTitle() const noexcept { return font_title_; }
    HFONT FontMono()  const noexcept { return font_mono_; }
    HFONT FontIcon()  const noexcept { return font_icon_; }
    HBRUSH BgAppBrush()   const noexcept { return br_app_; }
    HBRUSH BgPanelBrush() const noexcept { return br_panel_; }
    HBRUSH BgInputBrush() const noexcept { return br_input_; }

    /* 統一處理 WM_CTLCOLOR*；若未處理回傳 0 */
    LRESULT HandleCtlColor(UINT msg, HDC hdc) const noexcept;

    /* 繪製對話框背景、頂部標頭、分區卡片與底部頁尾 */
    void FillDialogBackground(HDC hdc, const RECT& rc) const noexcept;
    void DrawHeader(HDC hdc, int client_w, const wchar_t* title, const wchar_t* subtitle) const noexcept;
    void DrawCard(HDC hdc, const RECT& card_rc, const wchar_t* title = nullptr) const noexcept;
    void DrawFooter(HDC hdc, int client_w, int client_h, int footer_dip = 48) const noexcept;

    /* 繪製 BS_OWNERDRAW 按鈕 */
    void DrawButton(const DRAWITEMSTRUCT* dis, ButtonVariant variant = ButtonVariant::Secondary) const noexcept;

    /* 對所有子視窗套用一般 UI 字型 */
    void ApplyFontToChildren(HWND hwnd) const noexcept;

private:
    UINT   dpi_        = 96;
    HFONT  font_ui_    = nullptr;
    HFONT  font_bold_  = nullptr;
    HFONT  font_title_ = nullptr;
    HFONT  font_mono_  = nullptr;
    HFONT  font_icon_  = nullptr;
    HBRUSH br_app_     = nullptr;
    HBRUSH br_panel_   = nullptr;
    HBRUSH br_input_   = nullptr;
};

/* 統一模態訊息迴圈（支援 Esc 取消、F5 觸發測試按鈕） */
void RunModalMessageLoop(HWND hwnd, HWND parent, const bool& closed_flag, UINT test_btn_id = 0);

/* 控制項 UTF-8 文字讀寫 */
std::string GetCtrlTextUtf8(HWND ctrl);
void        SetCtrlTextUtf8(HWND ctrl, const std::string& utf8);

/* 共用功能模塊單點測試輔助（免除每個 UI DLL 重複撰寫載入/釋放樣板） */
bool QuickExecuteModule(
    const RpaUiTestContext* test_ctx,
    const std::string&      config_json,
    const RpaPortValueList* inputs,
    std::string&            out_error,
    const std::function<void(const RpaPortValueList& outputs, const RpaExecResult& res)>& on_outputs
);

} /* namespace rpa::ui */

#endif /* RPA_UI_KIT_H */
