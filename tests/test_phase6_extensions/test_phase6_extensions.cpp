/*
 * test_phase6_extensions.cpp — Phase 6 零侵入擴充功能模塊與 UI DLL 整合測試
 */

#include "../test_framework.h"
#include "studio_catalog.h"
#include "rpa_engine_api.h"
#include "rpa_module_api.h"
#include "rpa_module_ui_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifndef RPA_MODULES_BIN_DIR
#error "必須定義 RPA_MODULES_BIN_DIR"
#endif

#ifndef RPA_MODULES_UI_BIN_DIR
#error "必須定義 RPA_MODULES_UI_BIN_DIR"
#endif

namespace {

bool LoadModuleVt(const char* dll_name, rpa::SafeLibrary& lib, RpaModuleVTable& vt) {
    std::string path = std::string(RPA_MODULES_BIN_DIR) + "/" + dll_name;
    std::string err;
    if (!lib.Load(path, &err)) return false;
    auto qfn = lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    if (!qfn) return false;
    std::memset(&vt, 0, sizeof(vt));
    vt.struct_size = sizeof(RpaModuleVTable);
    return qfn(RPA_ABI_VERSION_CURRENT, &vt) == RPA_OK;
}

struct UiCapture {
    bool        called = false;
    int32_t     result = -1;
    std::string json;
};

void RPA_CALL OnUiResult(void* user_data, int32_t res, const char* cfg, size_t len) {
    auto* c = static_cast<UiCapture*>(user_data);
    c->called = true;
    c->result = res;
    if (cfg && len > 0) c->json.assign(cfg, len);
}

struct FindThreadWnd {
    std::wstring cls;
    HWND         hwnd = nullptr;
};

BOOL CALLBACK EnumWndCb(HWND h, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindThreadWnd*>(lp);
    wchar_t buf[128]{};
    if (::GetClassNameW(h, buf, 128) > 0 && ctx->cls == buf) {
        ctx->hwnd = h;
        return FALSE;
    }
    return TRUE;
}

HWND WaitForDialog(DWORD tid, const wchar_t* cls_name) {
    auto dl = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < dl) {
        FindThreadWnd ctx{ cls_name, nullptr };
        ::EnumThreadWindows(tid, &EnumWndCb, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.hwnd && ::IsWindow(ctx.hwnd) && ::IsWindowVisible(ctx.hwnd)) return ctx.hwnd;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    return nullptr;
}

} /* namespace */

RPA_TEST_CASE(zero_intrusion_catalog_discovery) {
    rpa::studio::NodeCatalog catalog;
    RPA_EXPECT_TRUE(catalog.Load(RPA_MODULES_BIN_DIR, RPA_MODULES_UI_BIN_DIR));

    /* 確認無需修改 Studio 與 Engine 即可自動發現全部 7 個外部模塊 */
    const char* ext_ids[] = {
        "core.delay", "core.mouse.action", "core.keyboard.input",
        "core.screen.capture", "core.window.find",
        "core.vision.template_match", "core.clipboard"
    };
    for (const char* id : ext_ids) {
        const auto* sp = catalog.Find(id);
        RPA_EXPECT_TRUE(sp != nullptr && !sp->is_builtin);
    }

    /* 確認全部 7 個功能模塊皆有對應 UI DLL 自動配對 */
    for (const char* id : ext_ids) {
        RPA_EXPECT_TRUE(!catalog.Find(id)->ui_dll_path.empty());
    }
}

RPA_TEST_CASE(test_core_window_find_and_not_found) {
    HWND hwnd = ::CreateWindowExW(
        WS_EX_TOOLWINDOW, L"STATIC", L"RPA_Window_Find_Test_Unique",
        WS_POPUP | WS_VISIBLE, -300, -300, 80, 80,
        nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr
    );
    RPA_EXPECT_TRUE(hwnd != nullptr);

    rpa::SafeLibrary lib;
    RpaModuleVTable vt{};
    RPA_EXPECT_TRUE(LoadModuleVt("core.window.dll", lib, vt));

    RpaModuleHandle mod = nullptr;
    RPA_EXPECT_EQ(vt.module_init(nullptr, &mod), RPA_OK);
    RpaInstanceHandle inst = nullptr;
    RPA_EXPECT_EQ(vt.instance_create(mod, &inst), RPA_OK);

    /* 1. 應找到目標視窗并走 "found" 出口 */
    const char* cfg_hit = "{\"title_contains\":\"RPA_Window_Find_Test_Unique\",\"only_visible\":true}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, cfg_hit, std::strlen(cfg_hit)), RPA_OK);

    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult res{};
    res.struct_size = sizeof(RpaExecResult);
    RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, nullptr, &outputs, &res), RPA_OK);
    RPA_EXPECT_EQ(std::string(res.next_exec_port_id), std::string("found"));
    RPA_EXPECT_EQ(outputs.count, static_cast<size_t>(4));
    RPA_EXPECT_EQ(outputs.items[0].value.data.as_handle, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hwnd)));
    RPA_EXPECT_EQ(outputs.items[2].value.data.as_bool, static_cast<uint8_t>(1));
    vt.release_outputs(inst, &outputs);

    /* 2. 不存在的標題應走 "not_found" 出口 */
    const char* cfg_miss = "{\"title_contains\":\"__NON_EXISTENT_RPA_WND_9999__\"}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, cfg_miss, std::strlen(cfg_miss)), RPA_OK);
    RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, nullptr, &outputs, &res), RPA_OK);
    RPA_EXPECT_EQ(std::string(res.next_exec_port_id), std::string("not_found"));
    RPA_EXPECT_EQ(outputs.items[2].value.data.as_bool, static_cast<uint8_t>(0));
    vt.release_outputs(inst, &outputs);

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
    ::DestroyWindow(hwnd);
}

RPA_TEST_CASE(test_core_image_match_synthetic_bgra) {
    rpa::SafeLibrary lib;
    RpaModuleVTable vt{};
    RPA_EXPECT_TRUE(LoadModuleVt("core.image_match.dll", lib, vt));

    RpaModuleHandle mod = nullptr;
    RPA_EXPECT_EQ(vt.module_init(nullptr, &mod), RPA_OK);
    RpaInstanceHandle inst = nullptr;
    RPA_EXPECT_EQ(vt.instance_create(mod, &inst), RPA_OK);

    /* 建構 32x32 暗底來源圖，於 (12, 8) 繪製一個 8x8 獨特梯度方塊 */
    const uint32_t sw = 32, sh = 32;
    std::vector<uint8_t> src_px(sw * sh * 4, 20);
    const uint32_t tw = 8, th = 8;
    std::vector<uint8_t> tpl_px(tw * th * 4, 0);

    for (uint32_t y = 0; y < th; ++y) {
        for (uint32_t x = 0; x < tw; ++x) {
            uint8_t val = static_cast<uint8_t>(80 + x * 15 + y * 10);
            size_t tidx = (y * tw + x) * 4;
            tpl_px[tidx + 0] = val;
            tpl_px[tidx + 1] = val;
            tpl_px[tidx + 2] = val;
            tpl_px[tidx + 3] = 255;

            size_t sidx = ((8 + y) * sw + (12 + x)) * 4;
            src_px[sidx + 0] = val;
            src_px[sidx + 1] = val;
            src_px[sidx + 2] = val;
            src_px[sidx + 3] = 255;
        }
    }

    RpaPortValue in_items[2]{};
    in_items[0].port_id = "source_image";
    in_items[0].value.type_id = RPA_TYPE_IMAGE;
    in_items[0].value.data.as_image = { sw, sh, sw * 4, RPA_PIXEL_BGRA8, src_px.data(), src_px.size(), nullptr, nullptr, nullptr };

    in_items[1].port_id = "template_image";
    in_items[1].value.type_id = RPA_TYPE_IMAGE;
    in_items[1].value.data.as_image = { tw, th, tw * 4, RPA_PIXEL_BGRA8, tpl_px.data(), tpl_px.size(), nullptr, nullptr, nullptr };

    RpaPortValueList inputs{};
    inputs.struct_size = sizeof(RpaPortValueList);
    inputs.items = in_items;
    inputs.count = 2;

    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult res{};
    res.struct_size = sizeof(RpaExecResult);

    RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, &inputs, &outputs, &res), RPA_OK);
    RPA_EXPECT_EQ(std::string(res.next_exec_port_id), std::string("found"));
    RPA_EXPECT_EQ(outputs.items[0].value.data.as_bool, static_cast<uint8_t>(1));
    RPA_EXPECT_EQ(outputs.items[1].value.data.as_point.x, 12 + 4);
    RPA_EXPECT_EQ(outputs.items[1].value.data.as_point.y, 8 + 4);
    RPA_EXPECT_TRUE(outputs.items[3].value.data.as_float >= 0.99);
    vt.release_outputs(inst, &outputs);

    /* 建構全白不匹配模板，應回傳 "not_found" */
    std::vector<uint8_t> white_tpl(tw * th * 4, 255);
    in_items[1].value.data.as_image.data = white_tpl.data();
    RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, &inputs, &outputs, &res), RPA_OK);
    RPA_EXPECT_EQ(std::string(res.next_exec_port_id), std::string("not_found"));
    RPA_EXPECT_EQ(outputs.items[0].value.data.as_bool, static_cast<uint8_t>(0));
    vt.release_outputs(inst, &outputs);

    /* 2. 測試 core.image_match 新增之 template_path (BMP) 與 ROI 搜尋區域 */
    {
        /* 寫出 8x8 模板為臨時 BMP 檔 */
        const std::string bmp_path = "test_tpl_match.bmp";
        uint8_t bmp_hdr[54]{};
        uint32_t img_sz = tw * th * 4;
        uint32_t fsz = 54 + img_sz;
        bmp_hdr[0] = 'B'; bmp_hdr[1] = 'M';
        std::memcpy(bmp_hdr + 2, &fsz, 4);
        uint32_t off = 54;
        std::memcpy(bmp_hdr + 10, &off, 4);
        uint32_t bih = 40;
        std::memcpy(bmp_hdr + 14, &bih, 4);
        int32_t bw = static_cast<int32_t>(tw);
        int32_t bh = -static_cast<int32_t>(th);
        std::memcpy(bmp_hdr + 18, &bw, 4);
        std::memcpy(bmp_hdr + 22, &bh, 4);
        uint16_t planes = 1, bpp = 32;
        std::memcpy(bmp_hdr + 26, &planes, 2);
        std::memcpy(bmp_hdr + 28, &bpp, 2);
        std::memcpy(bmp_hdr + 34, &img_sz, 4);

        std::string bmp_bytes(reinterpret_cast<const char*>(bmp_hdr), 54);
        bmp_bytes.append(reinterpret_cast<const char*>(tpl_px.data()), tpl_px.size());
        RPA_EXPECT_TRUE(rpa::WriteFileUtf8(bmp_path, bmp_bytes));

        const char* roi_cfg = "{\"template_path\":\"test_tpl_match.bmp\",\"threshold\":0.99,\"roi_x\":10,\"roi_y\":6,\"roi_width\":16,\"roi_height\":16}";
        RPA_EXPECT_EQ(vt.instance_configure(inst, roi_cfg, std::strlen(roi_cfg)), RPA_OK);
        RpaPortValueList roi_in{ sizeof(RpaPortValueList), &in_items[0], 1, nullptr };
        RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, &roi_in, &outputs, &res), RPA_OK);
        RPA_EXPECT_EQ(std::string(res.next_exec_port_id), std::string("found"));
        RPA_EXPECT_EQ(outputs.items[1].value.data.as_point.x, 12 + 4);
        RPA_EXPECT_EQ(outputs.items[1].value.data.as_point.y, 8 + 4);
        vt.release_outputs(inst, &outputs);

        ::_wremove(rpa::Utf8ToWide(bmp_path).c_str());
    }

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

RPA_TEST_CASE(test_core_clipboard_get_set_with_backup) {
    rpa::SafeLibrary lib;
    RpaModuleVTable vt{};
    RPA_EXPECT_TRUE(LoadModuleVt("core.clipboard.dll", lib, vt));

    RpaModuleHandle mod = nullptr;
    RPA_EXPECT_EQ(vt.module_init(nullptr, &mod), RPA_OK);
    RpaInstanceHandle inst = nullptr;
    RPA_EXPECT_EQ(vt.instance_create(mod, &inst), RPA_OK);

    /* 驗證無效模式失敗 */
    const char* bad_cfg = "{\"mode\":\"clear\"}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, bad_cfg, std::strlen(bad_cfg)), RPA_OK);
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);
    RPA_EXPECT_EQ(vt.instance_validate(inst, &err), RPA_ERR_VALIDATION_FAILED);

    /* 備份原剪貼簿 */
    const char* get_cfg = "{\"mode\":\"get\"}";
    vt.instance_configure(inst, get_cfg, std::strlen(get_cfg));
    RpaPortValueList out_bak{};
    out_bak.struct_size = sizeof(RpaPortValueList);
    RpaExecResult res{};
    res.struct_size = sizeof(RpaExecResult);
    RpaStatus gst = vt.instance_execute(inst, nullptr, nullptr, &out_bak, &res);
    std::string backup;
    if (gst == RPA_OK && out_bak.count == 1 && out_bak.items[0].value.data.as_string.data) {
        backup.assign(out_bak.items[0].value.data.as_string.data, out_bak.items[0].value.data.as_string.length);
    }
    vt.release_outputs(inst, &out_bak);

    /* 寫入測試文字再讀回 */
    const char* set_cfg = "{\"mode\":\"set\"}";
    vt.instance_configure(inst, set_cfg, std::strlen(set_cfg));
    const std::string test_str = "RPA_剪貼簿_測試_123";
    RpaPortValue in_tv{};
    in_tv.port_id = "text";
    in_tv.value.type_id = RPA_TYPE_STRING;
    in_tv.value.data.as_string = { test_str.data(), test_str.size() };
    RpaPortValueList in_list{ sizeof(RpaPortValueList), &in_tv, 1, nullptr };
    RpaPortValueList out_set{ sizeof(RpaPortValueList), nullptr, 0, nullptr };
    if (vt.instance_execute(inst, nullptr, &in_list, &out_set, &res) == RPA_OK) {
        vt.release_outputs(inst, &out_set);

        vt.instance_configure(inst, get_cfg, std::strlen(get_cfg));
        RpaPortValueList out_get{ sizeof(RpaPortValueList), nullptr, 0, nullptr };
        RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, nullptr, &out_get, &res), RPA_OK);
        std::string got(out_get.items[0].value.data.as_string.data, out_get.items[0].value.data.as_string.length);
        RPA_EXPECT_EQ(got, test_str);
        vt.release_outputs(inst, &out_get);

        /* 還原原剪貼簿內容 */
        vt.instance_configure(inst, set_cfg, std::strlen(set_cfg));
        in_tv.value.data.as_string = { backup.data(), backup.size() };
        vt.instance_execute(inst, nullptr, &in_list, &out_set, &res);
        vt.release_outputs(inst, &out_set);
    }

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

RPA_TEST_CASE(cross_module_visual_rpa_workflow_end_to_end) {
    HWND hwnd = ::CreateWindowExW(
        WS_EX_TOOLWINDOW, L"STATIC", L"RPA_Phase6_Vision_Target",
        WS_POPUP | WS_VISIBLE, -200, -200, 64, 64,
        nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr
    );
    RPA_EXPECT_TRUE(hwnd != nullptr);

    const char* wf_json = R"({
        "metadata": { "name": "跨模塊視覺閉環" },
        "nodes": [
            { "node_id": "s",   "module_id": "core.flow.start" },
            { "node_id": "win", "module_id": "core.window.find", "config": { "title_contains": "RPA_Phase6_Vision_Target" } },
            { "node_id": "cap", "module_id": "core.screen.capture" },
            { "node_id": "mat", "module_id": "core.vision.template_match", "config": { "threshold": 0.99 } },
            { "node_id": "e",   "module_id": "core.flow.end" }
        ],
        "flow_edges": [
            { "from_node": "s",   "from_exec_port": "next",  "to_node": "win", "to_exec_port": "in" },
            { "from_node": "win", "from_exec_port": "found", "to_node": "cap", "to_exec_port": "in" },
            { "from_node": "cap", "from_exec_port": "next",  "to_node": "mat", "to_exec_port": "in" },
            { "from_node": "mat", "from_exec_port": "found", "to_node": "e",   "to_exec_port": "in" }
        ],
        "data_edges": [
            { "from_node": "win", "from_port": "window_handle", "to_node": "cap", "to_port": "target_window" },
            { "from_node": "cap", "from_port": "image",         "to_node": "mat", "to_port": "source_image" },
            { "from_node": "cap", "from_port": "image",         "to_node": "mat", "to_port": "template_image" }
        ]
    })";

    RpaEngineConfig cfg{};
    cfg.struct_size = sizeof(RpaEngineConfig);
    cfg.modules_dir_utf8 = RPA_MODULES_BIN_DIR;
    RpaEngineHandle eng = nullptr;
    RPA_EXPECT_EQ(RpaEngine_Create(&cfg, &eng), RPA_OK);

    RpaWorkflowHandle wf = nullptr;
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);
    RPA_EXPECT_EQ(RpaEngine_LoadWorkflowJson(eng, wf_json, std::strlen(wf_json), &wf, &err), RPA_OK);

    RpaRunOptions opts{};
    opts.struct_size = sizeof(RpaRunOptions);
    RpaSessionHandle sess = nullptr;
    RPA_EXPECT_EQ(RpaEngine_Start(eng, wf, &opts, &sess, &err), RPA_OK);

    int32_t st = -1;
    RpaEngine_GetSessionState(sess, &st, nullptr);
    RPA_EXPECT_EQ(st, static_cast<int32_t>(RPA_SESSION_SUCCEEDED));

    RpaEngine_DestroySession(sess);
    RpaEngine_UnloadWorkflow(wf);
    RpaEngine_Destroy(eng);
    ::DestroyWindow(hwnd);
}

RPA_TEST_CASE(test_new_module_ui_dialogs) {
    DWORD tid = ::GetCurrentThreadId();

    /* 1. core.window.ui.dll */
    {
        rpa::SafeLibrary lib;
        std::string err;
        RPA_EXPECT_TRUE(lib.Load(std::string(RPA_MODULES_UI_BIN_DIR) + "/core.window.ui.dll", &err));
        auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
        RpaModuleUiVTable vt{};
        vt.struct_size = sizeof(RpaModuleUiVTable);
        RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &vt), RPA_OK);

        std::thread drv([&]() {
            HWND dlg = WaitForDialog(tid, L"RpaCoreWindowUiDialog");
            if (dlg) {
                ::SetWindowTextW(::GetDlgItem(dlg, 3001), L"Notepad");
                ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            }
        });
        UiCapture cap;
        const char* init = "{\"title_contains\":\"Old\",\"class_name\":\"\",\"only_visible\":true,\"activate\":false}";
        RPA_EXPECT_EQ(vt.open_config_dialog(nullptr, init, std::strlen(init), nullptr, &OnUiResult, &cap), RPA_OK);
        drv.join();

        RPA_EXPECT_TRUE(cap.called && cap.result == RPA_UI_CONFIRMED);
        rpa::JsonValue jv;
        rpa::JsonError jerr;
        RPA_EXPECT_TRUE(rpa::ParseJson(cap.json, jv, jerr));
        RPA_EXPECT_EQ(jv.Find("title_contains")->AsString(), std::string("Notepad"));
    }

    /* 2. core.keyboard.ui.dll */
    {
        rpa::SafeLibrary lib;
        std::string err;
        RPA_EXPECT_TRUE(lib.Load(std::string(RPA_MODULES_UI_BIN_DIR) + "/core.keyboard.ui.dll", &err));
        auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
        RpaModuleUiVTable vt{};
        vt.struct_size = sizeof(RpaModuleUiVTable);
        RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &vt), RPA_OK);

        std::thread drv([&]() {
            HWND dlg = WaitForDialog(tid, L"RpaCoreKeyboardUiDialog");
            if (dlg) {
                ::SetWindowTextW(::GetDlgItem(dlg, 4002), L"CTRL+V");
                ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            }
        });
        UiCapture cap;
        const char* init = "{\"mode\":\"key\",\"hotkey\":\"CTRL+C\",\"interval_ms\":0}";
        RPA_EXPECT_EQ(vt.open_config_dialog(nullptr, init, std::strlen(init), nullptr, &OnUiResult, &cap), RPA_OK);
        drv.join();

        RPA_EXPECT_TRUE(cap.called && cap.result == RPA_UI_CONFIRMED);
        rpa::JsonValue jv;
        rpa::JsonError jerr;
        RPA_EXPECT_TRUE(rpa::ParseJson(cap.json, jv, jerr));
        RPA_EXPECT_EQ(jv.Find("hotkey")->AsString(), std::string("CTRL+V"));
    }

    /* 3. core.capture.ui.dll */
    {
        rpa::SafeLibrary lib;
        std::string err;
        RPA_EXPECT_TRUE(lib.Load(std::string(RPA_MODULES_UI_BIN_DIR) + "/core.capture.ui.dll", &err));
        auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
        RpaModuleUiVTable vt{};
        vt.struct_size = sizeof(RpaModuleUiVTable);
        RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &vt), RPA_OK);

        std::thread drv([&]() {
            HWND dlg = WaitForDialog(tid, L"RpaCoreCaptureUiDialog");
            if (dlg) {
                ::SetWindowTextW(::GetDlgItem(dlg, 5003), L"120");
                ::SetWindowTextW(::GetDlgItem(dlg, 5004), L"80");
                ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            }
        });
        UiCapture cap;
        const char* init = "{\"x\":10,\"y\":20,\"width\":0,\"height\":0}";
        RPA_EXPECT_EQ(vt.open_config_dialog(nullptr, init, std::strlen(init), nullptr, &OnUiResult, &cap), RPA_OK);
        drv.join();

        RPA_EXPECT_TRUE(cap.called && cap.result == RPA_UI_CONFIRMED);
        rpa::JsonValue jv;
        rpa::JsonError jerr;
        RPA_EXPECT_TRUE(rpa::ParseJson(cap.json, jv, jerr));
        RPA_EXPECT_EQ(jv.Find("width")->AsInt64(), 120);
        RPA_EXPECT_EQ(jv.Find("height")->AsInt64(), 80);
    }

    /* 4. core.image_match.ui.dll */
    {
        rpa::SafeLibrary lib;
        std::string err;
        RPA_EXPECT_TRUE(lib.Load(std::string(RPA_MODULES_UI_BIN_DIR) + "/core.image_match.ui.dll", &err));
        auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
        RpaModuleUiVTable vt{};
        vt.struct_size = sizeof(RpaModuleUiVTable);
        RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &vt), RPA_OK);

        std::thread drv([&]() {
            HWND dlg = WaitForDialog(tid, L"RpaCoreImageMatchUiDialog");
            if (dlg) {
                ::SetWindowTextW(::GetDlgItem(dlg, 6004), L"0.85");
                ::SetWindowTextW(::GetDlgItem(dlg, 6008), L"300");
                ::SetWindowTextW(::GetDlgItem(dlg, 6009), L"200");
                ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            }
        });
        UiCapture cap;
        const char* init = "{\"template_path\":\"btn.bmp\",\"threshold\":0.90,\"step\":1}";
        RPA_EXPECT_EQ(vt.open_config_dialog(nullptr, init, std::strlen(init), nullptr, &OnUiResult, &cap), RPA_OK);
        drv.join();

        RPA_EXPECT_TRUE(cap.called && cap.result == RPA_UI_CONFIRMED);
        rpa::JsonValue jv;
        rpa::JsonError jerr;
        RPA_EXPECT_TRUE(rpa::ParseJson(cap.json, jv, jerr));
        RPA_EXPECT_TRUE(std::fabs(jv.Find("threshold")->AsDouble() - 0.85) < 1e-6);
        RPA_EXPECT_EQ(jv.Find("roi_width")->AsInt64(), 300);
    }

    /* 5. core.clipboard.ui.dll */
    {
        rpa::SafeLibrary lib;
        std::string err;
        RPA_EXPECT_TRUE(lib.Load(std::string(RPA_MODULES_UI_BIN_DIR) + "/core.clipboard.ui.dll", &err));
        auto qfn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
        RpaModuleUiVTable vt{};
        vt.struct_size = sizeof(RpaModuleUiVTable);
        RPA_EXPECT_EQ(qfn(RPA_ABI_VERSION_CURRENT, &vt), RPA_OK);

        std::thread drv([&]() {
            HWND dlg = WaitForDialog(tid, L"RpaCoreClipboardUiDialog");
            if (dlg) {
                ::SendMessageW(::GetDlgItem(dlg, 7001), CB_SETCURSEL, 1, 0);
                ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            }
        });
        UiCapture cap;
        const char* init = "{\"mode\":\"get\"}";
        RPA_EXPECT_EQ(vt.open_config_dialog(nullptr, init, std::strlen(init), nullptr, &OnUiResult, &cap), RPA_OK);
        drv.join();

        RPA_EXPECT_TRUE(cap.called && cap.result == RPA_UI_CONFIRMED);
        rpa::JsonValue jv;
        rpa::JsonError jerr;
        RPA_EXPECT_TRUE(rpa::ParseJson(cap.json, jv, jerr));
        RPA_EXPECT_EQ(jv.Find("mode")->AsString(), std::string("set"));
    }
}

int main() {
    RPA_RUN_TEST(zero_intrusion_catalog_discovery);
    RPA_RUN_TEST(test_core_window_find_and_not_found);
    RPA_RUN_TEST(test_core_image_match_synthetic_bgra);
    RPA_RUN_TEST(test_core_clipboard_get_set_with_backup);
    RPA_RUN_TEST(cross_module_visual_rpa_workflow_end_to_end);
    RPA_RUN_TEST(test_new_module_ui_dialogs);
    RPA_TEST_SUMMARY();
}
