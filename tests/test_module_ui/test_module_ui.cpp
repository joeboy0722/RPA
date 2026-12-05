/*
 * test_module_ui.cpp — 脫離 Studio 的獨立宿主程式測試 Module UI DLL
 *
 * 驗證：
 * 1. core.delay.ui.manifest.json 與 core.mouse.ui.manifest.json 自動產生且格式正確。
 * 2. RpaModuleUi_QueryInterface 的 struct_size 容量保護。
 * 3. 外部宿主直接開啟 core.delay.ui.dll (parent_hwnd == nullptr)，模擬輸入、點擊「測試執行」、
 *    點擊「確定」透過 RpaUiResultCallback 收到更新後 JSON；以及「取消」回傳 RPA_UI_CANCELLED。
 * 4. 外部宿主直接開啟 core.mouse.ui.dll，模擬點擊「讀取目前座標」呼叫 core.mouse.dll，
 *    點擊「確定」收到包含座標之設定 JSON。
 */

#include "../test_framework.h"
#include "rpa_module_ui_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <chrono>
#include <cstring>
#include <string>
#include <thread>

#ifndef RPA_MODULES_BIN_DIR
#error "必須定義 RPA_MODULES_BIN_DIR"
#endif

#ifndef RPA_MODULES_UI_BIN_DIR
#error "必須定義 RPA_MODULES_UI_BIN_DIR"
#endif

namespace {

struct UiResultCapture {
    bool        called        = false;
    int32_t     dialog_result = -1;
    std::string config_json;
};

void RPA_CALL CaptureUiResult(
    void*       user_data,
    int32_t     dialog_result,
    const char* new_config_utf8,
    size_t      new_config_len
) {
    auto* cap = static_cast<UiResultCapture*>(user_data);
    if (!cap) return;
    cap->called        = true;
    cap->dialog_result = dialog_result;
    if (new_config_utf8 && new_config_len > 0) {
        cap->config_json.assign(new_config_utf8, new_config_len);
    } else {
        cap->config_json.clear();
    }
}

struct FindThreadWindowCtx {
    DWORD        target_tid = 0;
    std::wstring class_name;
    HWND         found      = nullptr;
};

BOOL CALLBACK EnumThreadWndProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<FindThreadWindowCtx*>(lParam);
    wchar_t cls[128]{};
    if (::GetClassNameW(hwnd, cls, 128) > 0 && ctx->class_name == cls) {
        ctx->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

HWND WaitForThreadDialog(DWORD tid, const wchar_t* class_name, int timeout_ms = 3000) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        FindThreadWindowCtx ctx{ tid, class_name, nullptr };
        ::EnumThreadWindows(tid, &EnumThreadWndProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.found && ::IsWindow(ctx.found)) {
            return ctx.found;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    return nullptr;
}

} /* namespace */

RPA_TEST_CASE(verify_ui_manifests_and_struct_size) {
    const char* files[] = { "core.delay.ui.manifest.json", "core.mouse.ui.manifest.json" };
    const char* targets[] = { "core.delay", "core.mouse.action" };

    for (size_t i = 0; i < 2; ++i) {
        std::string path = std::string(RPA_MODULES_UI_BIN_DIR) + "/" + files[i];
        std::string content, err;
        RPA_EXPECT_TRUE(rpa::ReadFileUtf8(path, content, &err));

        rpa::JsonValue root;
        rpa::JsonError jerr;
        RPA_EXPECT_TRUE(rpa::ParseJson(content, root, jerr));
        RPA_EXPECT_EQ(root.Find("kind")->AsString(), std::string("module_ui"));
        RPA_EXPECT_EQ(root.Find("target_module_id")->AsString(), std::string(targets[i]));
    }

    rpa::SafeLibrary lib;
    std::string err;
    std::string dll_path = std::string(RPA_MODULES_UI_BIN_DIR) + "/core.delay.ui.dll";
    RPA_EXPECT_TRUE(lib.Load(dll_path, &err));
    auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
    RPA_EXPECT_TRUE(qfn != nullptr);

    RpaModuleUiVTable tiny{};
    tiny.struct_size = static_cast<uint32_t>(offsetof(RpaModuleUiVTable, get_target_module_id));
    RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &tiny), RPA_ERR_BUFFER_TOO_SMALL);
}

RPA_TEST_CASE(test_delay_ui_independent_test_and_confirm) {
    rpa::SafeLibrary lib;
    std::string err;
    RPA_EXPECT_TRUE(lib.Load(std::string(RPA_MODULES_UI_BIN_DIR) + "/core.delay.ui.dll", &err));

    auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
    RpaModuleUiVTable vt{};
    vt.struct_size = sizeof(RpaModuleUiVTable);
    RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &vt), RPA_OK);
    RPA_EXPECT_EQ(std::string(vt.get_target_module_id()), std::string("core.delay"));

    std::string mod_path = std::string(RPA_MODULES_BIN_DIR) + "/core.delay.dll";
    RpaUiTestContext tctx{};
    tctx.struct_size     = sizeof(RpaUiTestContext);
    tctx.module_dll_path = mod_path.c_str();

    DWORD main_tid = ::GetCurrentThreadId();
    std::string result_label_text;

    std::thread driver([&]() {
        HWND dlg = WaitForThreadDialog(main_tid, L"RpaCoreDelayUiDialog");
        if (!dlg) return;

        HWND edit = ::GetDlgItem(dlg, 1001);
        ::SetWindowTextW(edit, L"25");

        /* 點擊「測試執行」按鈕並等待結果文字更新 */
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(1002, BN_CLICKED), reinterpret_cast<LPARAM>(::GetDlgItem(dlg, 1002)));

        HWND lbl = ::GetDlgItem(dlg, 1003);
        wchar_t buf[256]{};
        ::GetWindowTextW(lbl, buf, 256);
        result_label_text = rpa::WideToUtf8(buf);

        /* 點擊「確定」 */
        ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
    });

    const char* init_cfg = "{\"default_duration_ms\":500}";
    UiResultCapture cap;
    RpaStatus st = vt.open_config_dialog(
        nullptr,
        init_cfg,
        std::strlen(init_cfg),
        &tctx,
        &CaptureUiResult,
        &cap
    );
    driver.join();

    RPA_EXPECT_EQ(st, RPA_OK);
    RPA_EXPECT_TRUE(result_label_text.find("測試成功") != std::string::npos);
    RPA_EXPECT_TRUE(cap.called);
    RPA_EXPECT_EQ(cap.dialog_result, static_cast<int32_t>(RPA_UI_CONFIRMED));

    rpa::JsonValue out_json;
    rpa::JsonError jerr;
    RPA_EXPECT_TRUE(rpa::ParseJson(cap.config_json, out_json, jerr));
    RPA_EXPECT_EQ(out_json.Find("default_duration_ms")->AsInt64(), 25);

    /* 驗證取消流程 */
    std::thread cancel_driver([&]() {
        HWND dlg = WaitForThreadDialog(main_tid, L"RpaCoreDelayUiDialog");
        if (dlg) {
            ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
        }
    });
    UiResultCapture cancel_cap;
    st = vt.open_config_dialog(nullptr, init_cfg, std::strlen(init_cfg), &tctx, &CaptureUiResult, &cancel_cap);
    cancel_driver.join();

    RPA_EXPECT_EQ(st, RPA_OK);
    RPA_EXPECT_TRUE(cancel_cap.called);
    RPA_EXPECT_EQ(cancel_cap.dialog_result, static_cast<int32_t>(RPA_UI_CANCELLED));
}

RPA_TEST_CASE(test_mouse_ui_pick_pos_and_confirm) {
    rpa::SafeLibrary lib;
    std::string err;
    RPA_EXPECT_TRUE(lib.Load(std::string(RPA_MODULES_UI_BIN_DIR) + "/core.mouse.ui.dll", &err));

    auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
    RpaModuleUiVTable vt{};
    vt.struct_size = sizeof(RpaModuleUiVTable);
    RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &vt), RPA_OK);
    RPA_EXPECT_EQ(std::string(vt.get_target_module_id()), std::string("core.mouse.action"));

    std::string mod_path = std::string(RPA_MODULES_BIN_DIR) + "/core.mouse.dll";
    RpaUiTestContext tctx{};
    tctx.struct_size     = sizeof(RpaUiTestContext);
    tctx.module_dll_path = mod_path.c_str();

    DWORD main_tid = ::GetCurrentThreadId();
    std::string result_label_text;

    std::thread driver([&]() {
        HWND dlg = WaitForThreadDialog(main_tid, L"RpaCoreMouseUiDialog");
        if (!dlg) return;

        /* 觸發「讀取目前座標」呼叫 core.mouse.dll get_pos */
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(2005, BN_CLICKED), reinterpret_cast<LPARAM>(::GetDlgItem(dlg, 2005)));

        HWND lbl = ::GetDlgItem(dlg, 2007);
        wchar_t buf[256]{};
        ::GetWindowTextW(lbl, buf, 256);
        result_label_text = rpa::WideToUtf8(buf);

        ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
    });

    const char* init_cfg = "{\"action\":\"move\",\"button\":\"right\",\"x\":10,\"y\":20}";
    UiResultCapture cap;
    RpaStatus st = vt.open_config_dialog(
        nullptr,
        init_cfg,
        std::strlen(init_cfg),
        &tctx,
        &CaptureUiResult,
        &cap
    );
    driver.join();

    RPA_EXPECT_EQ(st, RPA_OK);
    RPA_EXPECT_TRUE(result_label_text.find("執行成功") != std::string::npos);
    RPA_EXPECT_TRUE(cap.called);
    RPA_EXPECT_EQ(cap.dialog_result, static_cast<int32_t>(RPA_UI_CONFIRMED));

    rpa::JsonValue out_json;
    rpa::JsonError jerr;
    RPA_EXPECT_TRUE(rpa::ParseJson(cap.config_json, out_json, jerr));
    RPA_EXPECT_EQ(out_json.Find("action")->AsString(), std::string("move"));
    RPA_EXPECT_EQ(out_json.Find("button")->AsString(), std::string("right"));
    RPA_EXPECT_TRUE(out_json.Find("x")->IsInt64());
    RPA_EXPECT_TRUE(out_json.Find("y")->IsInt64());
}

int main() {
    RPA_RUN_TEST(verify_ui_manifests_and_struct_size);
    RPA_RUN_TEST(test_delay_ui_independent_test_and_confirm);
    RPA_RUN_TEST(test_mouse_ui_pick_pos_and_confirm);
    RPA_TEST_SUMMARY();
}
