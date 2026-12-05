/*
 * core_capture_ui.cpp — core.screen.capture 功能模塊專屬 UI DLL (core.capture.ui.dll)
 *
 * 提供螢幕框選區域、全螢幕重設、手動輸入座標與即時截圖縮圖預覽。
 */

#include "rpa_module_ui_api.h"
#include "rpa_module_api.h"
#include "rpa_ui_pickers.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_EDIT_X          = 5001,
    IDC_EDIT_Y          = 5002,
    IDC_EDIT_W          = 5003,
    IDC_EDIT_H          = 5004,
    IDC_BTN_PICK_REGION = 5005,
    IDC_BTN_FULLSCREEN  = 5006,
    IDC_BTN_TEST_CAP    = 5007,
    IDC_STATIC_RESULT   = 5008,
    IDC_COMBO_MONITOR   = 5009
};

struct MonitorEntry {
    std::string label;
    RECT        rect{};
    bool        is_virtual_all = false;
};

struct CaptureDialogState {
    int64_t                 x = 0;
    int64_t                 y = 0;
    int64_t                 width  = 0;
    int64_t                 height = 0;
    const RpaUiTestContext* test_ctx = nullptr;

    HWND                    hwnd       = nullptr;
    HWND                    cmb_mon    = nullptr;
    HWND                    edit_x     = nullptr;
    HWND                    edit_y     = nullptr;
    HWND                    edit_w     = nullptr;
    HWND                    edit_h     = nullptr;
    HWND                    lbl_result = nullptr;
    HFONT                   font       = nullptr;

    std::vector<MonitorEntry> monitors;
    std::vector<uint8_t>    preview_bgra;
    uint32_t                preview_w = 0;
    uint32_t                preview_h = 0;
    bool                    closed    = false;
    bool                    confirmed = false;
};

BOOL CALLBACK EnumMonitorCallback(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(lParam);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (::GetMonitorInfoW(hMon, &mi)) {
        int idx = static_cast<int>(list->size()); // index 0 為全部螢幕，實體螢幕從 1 起算
        int mw = mi.rcMonitor.right - mi.rcMonitor.left;
        int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        char buf[160]{};
        std::snprintf(buf, sizeof(buf), "螢幕 %d (%dx%d @ %ld,%ld)%s",
            idx, mw, mh, mi.rcMonitor.left, mi.rcMonitor.top,
            (mi.dwFlags & MONITORINFOF_PRIMARY) ? " [主螢幕]" : "");
        list->push_back(MonitorEntry{ buf, mi.rcMonitor, false });
    }
    return TRUE;
}

void PopulateMonitorCombo(CaptureDialogState* st) {
    st->monitors.clear();
    ::SendMessageW(st->cmb_mon, CB_RESETCONTENT, 0, 0);

    MonitorEntry all_entry;
    all_entry.label = "全部螢幕 (虛擬桌面)";
    all_entry.is_virtual_all = true;
    st->monitors.push_back(all_entry);

    ::EnumDisplayMonitors(nullptr, nullptr, EnumMonitorCallback, reinterpret_cast<LPARAM>(&st->monitors));

    for (const auto& m : st->monitors) {
        std::wstring w = rpa::Utf8ToWide(m.label);
        ::SendMessageW(st->cmb_mon, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
    ::SendMessageW(st->cmb_mon, CB_SETCURSEL, 0, 0);
}

std::string GetTextUtf8(HWND ctrl) {
    int len = ::GetWindowTextLengthW(ctrl);
    if (len <= 0) return {};
    std::wstring wbuf(static_cast<size_t>(len + 1), L'\0');
    int got = ::GetWindowTextW(ctrl, wbuf.data(), len + 1);
    wbuf.resize(static_cast<size_t>(got > 0 ? got : 0));
    return rpa::WideToUtf8(wbuf);
}

void SetTextUtf8(HWND ctrl, const std::string& utf8) {
    std::wstring w = rpa::Utf8ToWide(utf8);
    ::SetWindowTextW(ctrl, w.c_str());
}

void RunCapturePreviewTest(CaptureDialogState* st) {
    if (!st->test_ctx || !st->test_ctx->module_dll_path || st->test_ctx->module_dll_path[0] == '\0') {
        SetTextUtf8(st->lbl_result, "未提供功能模塊 DLL 路徑");
        return;
    }

    rpa::SafeLibrary lib;
    std::string err;
    if (!lib.Load(st->test_ctx->module_dll_path, &err)) {
        SetTextUtf8(st->lbl_result, "載入失敗: " + err);
        return;
    }
    auto qfn = lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    RpaModuleVTable vt{};
    vt.struct_size = sizeof(RpaModuleVTable);
    if (!qfn || qfn(RPA_ABI_VERSION_CURRENT, &vt) != RPA_OK) return;

    RpaHostContext host{ sizeof(RpaHostContext), RPA_ABI_VERSION_CURRENT, nullptr, nullptr };
    RpaModuleHandle mod = nullptr;
    if (vt.module_init(&host, &mod) != RPA_OK) return;
    RpaInstanceHandle inst = nullptr;
    if (vt.instance_create(mod, &inst) != RPA_OK) {
        vt.module_shutdown(mod);
        return;
    }

    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
    cfg.Set("x", static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_x).c_str(), nullptr, 10)));
    cfg.Set("y", static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_y).c_str(), nullptr, 10)));
    cfg.Set("width",  static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_w).c_str(), nullptr, 10)));
    cfg.Set("height", static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_h).c_str(), nullptr, 10)));
    std::string cfg_str = rpa::SerializeJson(cfg, false);
    vt.instance_configure(inst, cfg_str.data(), cfg_str.size());

    RpaPortValueList outputs{ sizeof(RpaPortValueList), nullptr, 0, nullptr };
    RpaExecResult res{ sizeof(RpaExecResult), nullptr, { sizeof(RpaErrorInfo), 0, {}, {} } };
    if (vt.instance_execute(inst, nullptr, st->test_ctx->mock_inputs, &outputs, &res) == RPA_OK &&
        outputs.count > 0 && outputs.items[0].value.type_id == RPA_TYPE_IMAGE) {
        const RpaImageView& img = outputs.items[0].value.data.as_image;
        st->preview_w = img.width;
        st->preview_h = img.height;
        st->preview_bgra.assign(img.data, img.data + img.data_size);
        char msg[128];
        std::snprintf(msg, sizeof(msg), "截圖成功: %u x %u", img.width, img.height);
        SetTextUtf8(st->lbl_result, msg);
        ::InvalidateRect(st->hwnd, nullptr, FALSE);
    } else {
        SetTextUtf8(st->lbl_result, std::string("截圖失敗: ") + res.error_info.message);
    }

    if (vt.release_outputs && (outputs.items || outputs.internal_ctx)) vt.release_outputs(inst, &outputs);
    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

LRESULT CALLBACK CaptureDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<CaptureDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<CaptureDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));

            HWND l0 = ::CreateWindowExW(0, L"STATIC", L"選擇螢幕:", WS_CHILD | WS_VISIBLE, 16, 16, 62, 20, hwnd, nullptr, g_hInst, nullptr);
            st->cmb_mon = ::CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                82, 12, 224, 200, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_MONITOR)), g_hInst, nullptr);
            HWND btn_pick = ::CreateWindowExW(0, L"BUTTON", L"螢幕框選區域...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                316, 12, 140, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PICK_REGION)), g_hInst, nullptr);

            HWND l1 = ::CreateWindowExW(0, L"STATIC", L"X / Y:", WS_CHILD | WS_VISIBLE, 16, 50, 50, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_x = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                70, 47, 80, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_X)), g_hInst, nullptr);
            st->edit_y = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                156, 47, 80, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_Y)), g_hInst, nullptr);

            HWND l2 = ::CreateWindowExW(0, L"STATIC", L"W / H:", WS_CHILD | WS_VISIBLE, 246, 50, 50, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_w = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                300, 47, 75, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_W)), g_hInst, nullptr);
            st->edit_h = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                381, 47, 75, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_H)), g_hInst, nullptr);

            HWND btn_test = ::CreateWindowExW(0, L"BUTTON", L"測試截圖並預覽", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                16, 82, 126, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST_CAP)), g_hInst, nullptr);
            HWND btn_full = ::CreateWindowExW(0, L"BUTTON", L"全部螢幕 (虛擬桌面)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                148, 82, 146, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_FULLSCREEN)), g_hInst, nullptr);
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒", WS_CHILD | WS_VISIBLE,
                302, 86, 154, 22, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            HWND btn_ok = ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                282, 310, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);
            HWND btn_cancel = ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                374, 310, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);

            HWND ctrls[] = { l0, st->cmb_mon, btn_pick, btn_full, l1, st->edit_x, st->edit_y, l2, st->edit_w, st->edit_h,
                             btn_test, st->lbl_result, btn_ok, btn_cancel };
            for (HWND c : ctrls) if (c) ::SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            PopulateMonitorCombo(st);
            SetTextUtf8(st->edit_x, std::to_string(st->x));
            SetTextUtf8(st->edit_y, std::to_string(st->y));
            SetTextUtf8(st->edit_w, std::to_string(st->width));
            SetTextUtf8(st->edit_h, std::to_string(st->height));
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            if (st) {
                RECT prev_rc{ 16, 122, 456, 300 };
                rpa::ui::DrawBgraPreview(hdc, prev_rc,
                    st->preview_bgra.empty() ? nullptr : st->preview_bgra.data(),
                    st->preview_w, st->preview_h);
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_BTN_PICK_REGION) {
                RECT r{};
                if (rpa::ui::PickScreenRect(hwnd, r)) {
                    SetTextUtf8(st->edit_x, std::to_string(r.left));
                    SetTextUtf8(st->edit_y, std::to_string(r.top));
                    SetTextUtf8(st->edit_w, std::to_string(r.right - r.left));
                    SetTextUtf8(st->edit_h, std::to_string(r.bottom - r.top));
                    RunCapturePreviewTest(st);
                }
                return 0;
            }
            if (id == IDC_COMBO_MONITOR && HIWORD(wParam) == CBN_SELCHANGE) {
                LRESULT sel = ::SendMessageW(st->cmb_mon, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && static_cast<size_t>(sel) < st->monitors.size()) {
                    const auto& m = st->monitors[static_cast<size_t>(sel)];
                    if (m.is_virtual_all) {
                        SetTextUtf8(st->edit_x, "0");
                        SetTextUtf8(st->edit_y, "0");
                        SetTextUtf8(st->edit_w, "0");
                        SetTextUtf8(st->edit_h, "0");
                    } else {
                        SetTextUtf8(st->edit_x, std::to_string(m.rect.left));
                        SetTextUtf8(st->edit_y, std::to_string(m.rect.top));
                        SetTextUtf8(st->edit_w, std::to_string(m.rect.right - m.rect.left));
                        SetTextUtf8(st->edit_h, std::to_string(m.rect.bottom - m.rect.top));
                    }
                    RunCapturePreviewTest(st);
                }
                return 0;
            }
            if (id == IDC_BTN_FULLSCREEN) {
                ::SendMessageW(st->cmb_mon, CB_SETCURSEL, 0, 0);
                SetTextUtf8(st->edit_x, "0");
                SetTextUtf8(st->edit_y, "0");
                SetTextUtf8(st->edit_w, "0");
                SetTextUtf8(st->edit_h, "0");
                return 0;
            }
            if (id == IDC_BTN_TEST_CAP) {
                RunCapturePreviewTest(st);
                return 0;
            }
            if (id == IDOK) {
                st->x      = std::strtoll(GetTextUtf8(st->edit_x).c_str(), nullptr, 10);
                st->y      = std::strtoll(GetTextUtf8(st->edit_y).c_str(), nullptr, 10);
                st->width  = std::strtoll(GetTextUtf8(st->edit_w).c_str(), nullptr, 10);
                st->height = std::strtoll(GetTextUtf8(st->edit_h).c_str(), nullptr, 10);
                if (st->width < 0 || st->height < 0) {
                    SetTextUtf8(st->lbl_result, "width 與 height 不得為負數");
                    return 0;
                }
                st->confirmed = true;
                st->closed    = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL) {
                st->confirmed = false;
                st->closed    = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) { st->confirmed = false; st->closed = true; }
            ::DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (st) st->closed = true;
            ::PostMessageW(nullptr, WM_NULL, 0, 0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

const char* RPA_CALL CapUi_GetTargetModuleId(void) {
    return "core.screen.capture";
}

RpaStatus RPA_CALL CapUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        CaptureDialogState state{};
        state.test_ctx = test_ctx;
        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("x");      v && v->IsInt64()) state.x      = v->AsInt64();
                if (const auto* v = cfg.Find("y");      v && v->IsInt64()) state.y      = v->AsInt64();
                if (const auto* v = cfg.Find("width");  v && v->IsInt64()) state.width  = v->AsInt64();
                if (const auto* v = cfg.Find("height"); v && v->IsInt64()) state.height = v->AsInt64();
            }
        }

        const wchar_t* cls_name = L"RpaCoreCaptureUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &CaptureDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 螢幕截圖 (core.screen.capture)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, 488, 392,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        if (parent) ::EnableWindow(parent, FALSE);
        MSG msg{};
        while (!state.closed && ::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (!::IsDialogMessageW(hwnd, &msg)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
        }
        if (parent) {
            ::EnableWindow(parent, TRUE);
            ::SetForegroundWindow(parent);
        }

        if (on_result) {
            if (state.confirmed) {
                rpa::JsonValue out_cfg = rpa::JsonValue::MakeObject();
                out_cfg.Set("x", state.x);
                out_cfg.Set("y", state.y);
                out_cfg.Set("width", state.width);
                out_cfg.Set("height", state.height);
                std::string json_out = rpa::SerializeJson(out_cfg, false);
                on_result(user_data, RPA_UI_CONFIRMED, json_out.data(), json_out.size());
            } else {
                on_result(user_data, RPA_UI_CANCELLED, nullptr, 0);
            }
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

} /* namespace */

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hModule;
        ::DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" RPA_EXPORT RpaStatus RPA_CALL RpaModuleUi_QueryInterface(
    uint32_t           requested_abi_version,
    RpaModuleUiVTable* out_vtable
) {
    try {
        if (!out_vtable) return RPA_ERR_INVALID_ARG;
        if (RPA_VERSION_MAJOR(requested_abi_version) != RPA_ABI_VERSION_MAJOR) return RPA_ERR_ABI_MISMATCH;
        const uint32_t caller_size = out_vtable->struct_size;
        if (!RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) return RPA_ERR_BUFFER_TOO_SMALL;

        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, abi_version))          out_vtable->abi_version          = RPA_ABI_VERSION_CURRENT;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &CapUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &CapUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
