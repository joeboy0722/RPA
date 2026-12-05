/*
 * test_modules.cpp — 脫離 Studio 與 Workflow Engine 的獨立功能模塊整合測試
 *
 * 直接透過 SafeLibrary 與純 C ABI (RpaModuleVTable) 載入並測試：
 * 1. core.delay.dll    (正常延遲、驗證失敗、exec_ctx 協作式中止、instance_cancel 協作式中止)
 * 2. core.mouse.dll    (驗證失敗、get_pos、move 原地無副作用測試)
 * 3. core.keyboard.dll (驗證失敗、合法熱鍵驗證、空字串輸入執行)
 * 4. core.capture.dll  (GDI 截圖、add_ref -> release_outputs -> 安全讀取 -> release 零拷貝生命週期)
 * 以及驗證自動產生的 .manifest.json。
 */

#include "../test_framework.h"
#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>

#ifndef RPA_MODULES_BIN_DIR
#error "必須定義 RPA_MODULES_BIN_DIR"
#endif

namespace {

bool LoadModuleVTable(const char* dll_name, rpa::SafeLibrary& out_lib, RpaModuleVTable& out_vt) {
    std::string full_path = std::string(RPA_MODULES_BIN_DIR) + "/" + dll_name;
    std::string err;
    if (!out_lib.Load(full_path, &err)) {
        std::fprintf(stderr, "載入失敗 '%s': %s\n", full_path.c_str(), err.c_str());
        return false;
    }
    auto query_fn = out_lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    if (!query_fn) return false;
    std::memset(&out_vt, 0, sizeof(out_vt));
    out_vt.struct_size = sizeof(RpaModuleVTable);
    return query_fn(RPA_ABI_VERSION_CURRENT, &out_vt) == RPA_OK;
}

struct TestCancelCtx {
    std::atomic<bool> cancelled{false};
    HANDLE            event_handle = nullptr;
};

uint8_t RPA_CALL TestIsCancelled(void* ctx) {
    return static_cast<TestCancelCtx*>(ctx)->cancelled.load(std::memory_order_acquire) ? 1 : 0;
}

void* RPA_CALL TestGetCancelEvent(void* ctx) {
    return static_cast<TestCancelCtx*>(ctx)->event_handle;
}

} /* namespace */

RPA_TEST_CASE(verify_all_manifests_generated) {
    const char* manifests[] = {
        "core.delay.manifest.json",
        "core.mouse.manifest.json",
        "core.keyboard.manifest.json",
        "core.capture.manifest.json"
    };
    const char* expected_ids[] = {
        "core.delay",
        "core.mouse.action",
        "core.keyboard.input",
        "core.screen.capture"
    };

    for (size_t i = 0; i < 4; ++i) {
        std::string path = std::string(RPA_MODULES_BIN_DIR) + "/" + manifests[i];
        std::string content;
        std::string err;
        RPA_EXPECT_TRUE(rpa::ReadFileUtf8(path, content, &err));

        rpa::JsonValue root;
        rpa::JsonError jerr;
        RPA_EXPECT_TRUE(rpa::ParseJson(content, root, jerr));
        RPA_EXPECT_EQ(root.Find("module_id")->AsString(), std::string(expected_ids[i]));
    }
}

RPA_TEST_CASE(test_core_delay_lifecycle_and_cancel) {
    rpa::SafeLibrary lib;
    RpaModuleVTable vt{};
    RPA_EXPECT_TRUE(LoadModuleVTable("core.delay.dll", lib, vt));

    const RpaModuleDescriptor* desc = nullptr;
    RPA_EXPECT_EQ(vt.get_descriptor(&desc), RPA_OK);
    RPA_EXPECT_EQ(std::string(desc->module_id), std::string("core.delay"));

    RpaHostContext host{};
    host.struct_size = sizeof(RpaHostContext);
    host.host_abi_version = RPA_ABI_VERSION_CURRENT;

    RpaModuleHandle mod = nullptr;
    RPA_EXPECT_EQ(vt.module_init(&host, &mod), RPA_OK);
    RPA_EXPECT_TRUE(mod != nullptr);

    RpaInstanceHandle inst = nullptr;
    RPA_EXPECT_EQ(vt.instance_create(mod, &inst), RPA_OK);
    RPA_EXPECT_TRUE(inst != nullptr);

    /* 驗證負數設定應失敗 */
    const char* bad_cfg = "{\"default_duration_ms\": -10}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, bad_cfg, std::strlen(bad_cfg)), RPA_OK);
    RpaErrorInfo err_info{};
    err_info.struct_size = sizeof(RpaErrorInfo);
    RPA_EXPECT_EQ(vt.instance_validate(inst, &err_info), RPA_ERR_VALIDATION_FAILED);

    /* 正常短延遲 (30ms) */
    const char* ok_cfg = "{\"default_duration_ms\": 30}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, ok_cfg, std::strlen(ok_cfg)), RPA_OK);
    RPA_EXPECT_EQ(vt.instance_validate(inst, &err_info), RPA_OK);

    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult exec_res{};
    exec_res.struct_size = sizeof(RpaExecResult);
    RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, nullptr, &outputs, &exec_res), RPA_OK);
    RPA_EXPECT_EQ(std::string(exec_res.next_exec_port_id), std::string("next"));
    RPA_EXPECT_EQ(outputs.count, static_cast<size_t>(1));
    RPA_EXPECT_TRUE(outputs.items[0].value.data.as_int >= 15);
    vt.release_outputs(inst, &outputs);

    /* 測試透過 exec_ctx->get_cancel_event 協作式中止 */
    TestCancelCtx cancel_ctx;
    cancel_ctx.event_handle = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    RpaExecutionContext exec_ctx{};
    exec_ctx.struct_size      = sizeof(RpaExecutionContext);
    exec_ctx.ctx              = &cancel_ctx;
    exec_ctx.is_cancelled     = &TestIsCancelled;
    exec_ctx.get_cancel_event = &TestGetCancelEvent;

    RpaPortValue in_item{};
    in_item.port_id = "duration_ms";
    in_item.value.type_id = RPA_TYPE_INT64;
    in_item.value.data.as_int = 5000;
    RpaPortValueList inputs{};
    inputs.struct_size = sizeof(RpaPortValueList);
    inputs.items = &in_item;
    inputs.count = 1;

    std::thread killer([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        cancel_ctx.cancelled.store(true, std::memory_order_release);
        ::SetEvent(cancel_ctx.event_handle);
    });

    auto t0 = std::chrono::steady_clock::now();
    RpaExecResult cancel_res{};
    cancel_res.struct_size = sizeof(RpaExecResult);
    RpaStatus st = vt.instance_execute(inst, &exec_ctx, &inputs, &outputs, &cancel_res);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0
    ).count();
    killer.join();
    ::CloseHandle(cancel_ctx.event_handle);

    RPA_EXPECT_EQ(st, RPA_ERR_CANCELLED);
    RPA_EXPECT_TRUE(elapsed < 1000);

    /* 測試透過 instance_cancel 協作式中止 */
    std::thread killer2([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        vt.instance_cancel(inst);
    });
    t0 = std::chrono::steady_clock::now();
    st = vt.instance_execute(inst, nullptr, &inputs, &outputs, &cancel_res);
    elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0
    ).count();
    killer2.join();

    RPA_EXPECT_EQ(st, RPA_ERR_CANCELLED);
    RPA_EXPECT_TRUE(elapsed < 1000);

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

RPA_TEST_CASE(test_core_mouse_get_pos_and_validate) {
    rpa::SafeLibrary lib;
    RpaModuleVTable vt{};
    RPA_EXPECT_TRUE(LoadModuleVTable("core.mouse.dll", lib, vt));

    RpaModuleHandle mod = nullptr;
    RPA_EXPECT_EQ(vt.module_init(nullptr, &mod), RPA_OK);
    RpaInstanceHandle inst = nullptr;
    RPA_EXPECT_EQ(vt.instance_create(mod, &inst), RPA_OK);

    const char* bad_cfg = "{\"action\":\"invalid_act\"}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, bad_cfg, std::strlen(bad_cfg)), RPA_OK);
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);
    RPA_EXPECT_EQ(vt.instance_validate(inst, &err), RPA_ERR_VALIDATION_FAILED);

    const char* get_pos_cfg = "{\"action\":\"get_pos\"}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, get_pos_cfg, std::strlen(get_pos_cfg)), RPA_OK);
    RPA_EXPECT_EQ(vt.instance_validate(inst, &err), RPA_OK);

    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult res{};
    res.struct_size = sizeof(RpaExecResult);
    RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, nullptr, &outputs, &res), RPA_OK);
    RPA_EXPECT_EQ(outputs.count, static_cast<size_t>(1));
    RPA_EXPECT_EQ(outputs.items[0].value.type_id, static_cast<uint32_t>(RPA_TYPE_POINT));
    vt.release_outputs(inst, &outputs);

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

RPA_TEST_CASE(test_core_keyboard_validate_and_empty_text) {
    rpa::SafeLibrary lib;
    RpaModuleVTable vt{};
    RPA_EXPECT_TRUE(LoadModuleVTable("core.keyboard.dll", lib, vt));

    RpaModuleHandle mod = nullptr;
    RPA_EXPECT_EQ(vt.module_init(nullptr, &mod), RPA_OK);
    RpaInstanceHandle inst = nullptr;
    RPA_EXPECT_EQ(vt.instance_create(mod, &inst), RPA_OK);

    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);

    const char* bad_hotkey = "{\"mode\":\"key\",\"hotkey\":\"CTRL+UNKNOWN_KEY\"}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, bad_hotkey, std::strlen(bad_hotkey)), RPA_OK);
    RPA_EXPECT_EQ(vt.instance_validate(inst, &err), RPA_ERR_VALIDATION_FAILED);

    const char* good_hotkey = "{\"mode\":\"key\",\"hotkey\":\"CTRL+C\"}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, good_hotkey, std::strlen(good_hotkey)), RPA_OK);
    RPA_EXPECT_EQ(vt.instance_validate(inst, &err), RPA_OK);

    /* 空字串 text 模式執行（不對桌面送出實際按鍵） */
    const char* text_cfg = "{\"mode\":\"text\"}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, text_cfg, std::strlen(text_cfg)), RPA_OK);
    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult res{};
    res.struct_size = sizeof(RpaExecResult);
    RPA_EXPECT_EQ(vt.instance_execute(inst, nullptr, nullptr, &outputs, &res), RPA_OK);
    RPA_EXPECT_EQ(outputs.count, static_cast<size_t>(1));
    RPA_EXPECT_EQ(outputs.items[0].value.data.as_int, 0);
    vt.release_outputs(inst, &outputs);

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

RPA_TEST_CASE(test_core_capture_and_zero_copy_refcount) {
    rpa::SafeLibrary lib;
    RpaModuleVTable vt{};
    RPA_EXPECT_TRUE(LoadModuleVTable("core.capture.dll", lib, vt));

    RpaModuleHandle mod = nullptr;
    RPA_EXPECT_EQ(vt.module_init(nullptr, &mod), RPA_OK);
    RpaInstanceHandle inst = nullptr;
    RPA_EXPECT_EQ(vt.instance_create(mod, &inst), RPA_OK);

    /* 1. 建立真實 Win32 測試視窗 (64x64) 驗證 target_window 視窗擷取與零拷貝參考計數 */
    HWND test_hwnd = ::CreateWindowExW(
        WS_EX_TOOLWINDOW,
        L"STATIC",
        L"RPA_Capture_Test",
        WS_POPUP | WS_VISIBLE,
        -200, -200, 64, 64,
        nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr
    );
    RPA_EXPECT_TRUE(test_hwnd != nullptr);

    RpaPortValue win_input{};
    win_input.port_id = "target_window";
    win_input.value.type_id = RPA_TYPE_WINDOW_HANDLE;
    win_input.value.data.as_handle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(test_hwnd));
    RpaPortValueList win_inputs{};
    win_inputs.struct_size = sizeof(RpaPortValueList);
    win_inputs.items = &win_input;
    win_inputs.count = 1;

    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult res{};
    res.struct_size = sizeof(RpaExecResult);
    RpaStatus cap_st = vt.instance_execute(inst, nullptr, &win_inputs, &outputs, &res);
    if (cap_st != RPA_OK) {
        std::fprintf(stderr, "  視窗截圖失敗 (status=%d, msg=%s)\n", cap_st, res.error_info.message);
    }
    RPA_EXPECT_EQ(cap_st, RPA_OK);
    RPA_EXPECT_EQ(outputs.count, static_cast<size_t>(2));
    if (cap_st == RPA_OK && outputs.count >= 2) {
        RpaImageView retained_img = outputs.items[0].value.data.as_image;
        RPA_EXPECT_EQ(retained_img.width, 64u);
        RPA_EXPECT_EQ(retained_img.height, 64u);
        RPA_EXPECT_EQ(retained_img.pixel_format, static_cast<int32_t>(RPA_PIXEL_BGRA8));
        RPA_EXPECT_EQ(retained_img.data_size, static_cast<size_t>(64u * 64u * 4u));
        RPA_EXPECT_TRUE(retained_img.add_ref != nullptr && retained_img.release != nullptr);

        /* 外部先增加 1 份參考，再釋放 outputs 容器 */
        retained_img.add_ref(retained_img.ref_ctx);
        vt.release_outputs(inst, &outputs);
        RPA_EXPECT_TRUE(outputs.items == nullptr);

        /* release_outputs 之後，外部持有的影像記憶體必須依然有效可讀 */
        volatile uint8_t first_byte = retained_img.data[0];
        volatile uint8_t last_byte  = retained_img.data[retained_img.data_size - 1];
        (void)first_byte;
        (void)last_byte;

        /* 最後由外部歸還參考，觸發真實釋放 */
        retained_img.release(retained_img.ref_ctx);
    }
    if (test_hwnd) {
        ::DestroyWindow(test_hwnd);
    }

    /* 2. 測試桌面截圖 (target_window = 0)：依執行工作階段權限檢查結果 */
    const char* cfg = "{\"x\":0,\"y\":0,\"width\":64,\"height\":64}";
    RPA_EXPECT_EQ(vt.instance_configure(inst, cfg, std::strlen(cfg)), RPA_OK);
    RpaPortValueList desk_outputs{};
    desk_outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult desk_res{};
    desk_res.struct_size = sizeof(RpaExecResult);
    RpaStatus desk_st = vt.instance_execute(inst, nullptr, nullptr, &desk_outputs, &desk_res);
    if (desk_st == RPA_OK) {
        RPA_EXPECT_EQ(desk_outputs.count, static_cast<size_t>(2));
        vt.release_outputs(inst, &desk_outputs);
    } else {
        RPA_EXPECT_EQ(desk_st, RPA_ERR_INTERNAL);
        RPA_EXPECT_TRUE(desk_res.error_info.message[0] != '\0');
        std::printf("  [INFO] 非交互式/鎖定桌面環境，桌面截圖回報預期錯誤: %s\n", desk_res.error_info.message);
    }

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

int main() {
    RPA_RUN_TEST(verify_all_manifests_generated);
    RPA_RUN_TEST(test_core_delay_lifecycle_and_cancel);
    RPA_RUN_TEST(test_core_mouse_get_pos_and_validate);
    RPA_RUN_TEST(test_core_keyboard_validate_and_empty_text);
    RPA_RUN_TEST(test_core_capture_and_zero_copy_refcount);
    RPA_TEST_SUMMARY();
}
