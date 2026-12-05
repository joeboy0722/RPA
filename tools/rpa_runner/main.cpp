/*
 * rpa_runner — 極簡無 UI 工作流命令列執行器
 *
 * 僅依賴 rpa_sdk 與 WorkflowEngine.dll，驗證引擎完全脫離 Studio 與 Module UI 獨立執行。
 * 用法：rpa_runner.exe <workflow.json> [--modules <dir>] [--strict]
 */

#include "rpa_engine_api.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace {

void RPA_CALL OnEngineEvent(void* /*user_data*/, const RpaEngineEvent* ev) {
    if (!ev) return;
    switch (ev->event_type) {
        case RPA_EVENT_SESSION_STARTED:
            std::printf("[SESSION] 開始執行\n");
            break;
        case RPA_EVENT_NODE_STARTED:
            std::printf("[NODE   ] -> %s\n", ev->node_id ? ev->node_id : "");
            break;
        case RPA_EVENT_NODE_FINISHED:
            std::printf("[NODE   ] <- %s (status=%d)\n", ev->node_id ? ev->node_id : "", ev->status);
            break;
        case RPA_EVENT_SESSION_FINISHED:
            std::printf("[SESSION] 結束 (state=%d, status=%d, msg=%s)\n",
                ev->state, ev->status, ev->message ? ev->message : "");
            break;
        default:
            break;
    }
}

// 啟用 Per-Monitor V2 DPI 感知，確保無 UI 執行時多螢幕座標與截圖解析度精準
void EnablePerMonitorDpi() {
    using PFN_SetProcessDpiAwarenessContext = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<PFN_SetProcessDpiAwarenessContext>(
            ::GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(reinterpret_cast<HANDLE>(-4))) {
            return;
        }
    }
    ::SetProcessDPIAware();
}

} /* namespace */

int main(int argc, char** argv) {
    EnablePerMonitorDpi();
    if (argc < 2) {
        std::fprintf(stderr, "用法: rpa_runner <workflow.json> [--modules <dir>] [--strict]\n");
        return 2;
    }

    const char* wf_path = argv[1];
    std::string modules_dir = "modules";
    bool strict = false;

    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--modules") == 0 && (i + 1) < argc) {
            modules_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--strict") == 0) {
            strict = true;
        }
    }

    RpaEngineConfig cfg{};
    cfg.struct_size          = sizeof(RpaEngineConfig);
    cfg.modules_dir_utf8     = modules_dir.c_str();
    cfg.strict_version_check = strict ? 1 : 0;

    RpaEngineHandle engine = nullptr;
    RpaStatus st = RpaEngine_Create(&cfg, &engine);
    if (st != RPA_OK || !engine) {
        std::fprintf(stderr, "[rpa_runner] 初始化引擎失敗 (status=%d)\n", st);
        return 1;
    }

    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);

    RpaWorkflowHandle wf = nullptr;
    st = RpaEngine_LoadWorkflowFile(engine, wf_path, &wf, &err);
    if (st != RPA_OK || !wf) {
        std::fprintf(stderr, "[rpa_runner] 載入工作流失敗 (status=%d, source=%s): %s\n",
            st, err.source, err.message);
        RpaEngine_Destroy(engine);
        return 1;
    }

    RpaRunOptions opts{};
    opts.struct_size = sizeof(RpaRunOptions);
    opts.run_async   = 0;
    opts.event_cb    = &OnEngineEvent;

    RpaSessionHandle session = nullptr;
    st = RpaEngine_Start(engine, wf, &opts, &session, &err);
    if (st != RPA_OK) {
        std::fprintf(stderr, "[rpa_runner] 工作流執行失敗 (status=%d, source=%s): %s\n",
            st, err.source, err.message);
    }

    if (session) RpaEngine_DestroySession(session);
    RpaEngine_UnloadWorkflow(wf);
    RpaEngine_Destroy(engine);
    return (st == RPA_OK) ? 0 : 1;
}
