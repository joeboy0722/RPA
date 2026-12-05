/*
 * test_engine.cpp — WorkflowEngine.dll 與 rpa_runner.exe 完整無 UI 整合測試
 */

#include "../test_framework.h"
#include "rpa_engine_api.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#ifndef RPA_MODULES_BIN_DIR
#error "必須定義 RPA_MODULES_BIN_DIR"
#endif

#ifndef RPA_RUNNER_EXE_PATH
#error "必須定義 RPA_RUNNER_EXE_PATH"
#endif

namespace {

struct EventRecorder {
    std::atomic<int> node_started{0};
    std::atomic<int> node_finished{0};
    bool             saw_session_finished = false;
    int32_t          final_state          = -1;
};

void RPA_CALL TestEventCb(void* user_data, const RpaEngineEvent* ev) {
    auto* rec = static_cast<EventRecorder*>(user_data);
    if (!rec || !ev) return;
    if (ev->event_type == RPA_EVENT_NODE_STARTED) {
        rec->node_started.fetch_add(1, std::memory_order_relaxed);
    } else if (ev->event_type == RPA_EVENT_NODE_FINISHED) {
        rec->node_finished.fetch_add(1, std::memory_order_relaxed);
    } else if (ev->event_type == RPA_EVENT_SESSION_FINISHED) {
        rec->saw_session_finished = true;
        rec->final_state          = ev->state;
    }
}

RpaEngineHandle CreateTestEngine(bool strict = false) {
    RpaEngineConfig cfg{};
    cfg.struct_size          = sizeof(RpaEngineConfig);
    cfg.modules_dir_utf8     = RPA_MODULES_BIN_DIR;
    cfg.strict_version_check = strict ? 1 : 0;
    RpaEngineHandle eng = nullptr;
    RpaStatus st = RpaEngine_Create(&cfg, &eng);
    return (st == RPA_OK) ? eng : nullptr;
}

} /* namespace */

RPA_TEST_CASE(builtin_descriptors_query) {
    const RpaModuleDescriptor* const* descs = nullptr;
    size_t count = 0;
    RPA_EXPECT_EQ(RpaEngine_GetBuiltinDescriptors(&descs, &count), RPA_OK);
    RPA_EXPECT_TRUE(descs != nullptr && count >= 7);

    bool found_start = false;
    bool found_for   = false;
    for (size_t i = 0; i < count; ++i) {
        if (std::strcmp(descs[i]->module_id, "core.flow.start") == 0) found_start = true;
        if (std::strcmp(descs[i]->module_id, "core.flow.for") == 0)   found_for   = true;
    }
    RPA_EXPECT_TRUE(found_start && found_for);
}

RPA_TEST_CASE(dual_flow_for_if_compare_var_and_delay) {
    const char* wf_json = R"({
        "schema_version": "1.0",
        "metadata": { "name": "迴圈分支測試" },
        "variables": [
            { "name": "hit_count", "type": "Int64", "default": 0 }
        ],
        "nodes": [
            { "node_id": "start", "module_id": "core.flow.start" },
            {
                "node_id": "loop",
                "module_id": "core.flow.for",
                "input_defaults": {
                    "count": { "type": "Int64", "value": 3 },
                    "start": { "type": "Int64", "value": 0 },
                    "step":  { "type": "Int64", "value": 1 }
                }
            },
            {
                "node_id": "cmp",
                "module_id": "core.flow.compare",
                "config": { "op": "<" },
                "input_defaults": { "b": { "type": "Int64", "value": 2 } }
            },
            { "node_id": "cond", "module_id": "core.flow.if" },
            {
                "node_id": "delay1",
                "module_id": "core.delay",
                "input_defaults": { "duration_ms": { "type": "Int64", "value": 5 } }
            },
            {
                "node_id": "setv",
                "module_id": "core.flow.set_var",
                "config": { "name": "hit_count" }
            },
            { "node_id": "end", "module_id": "core.flow.end" }
        ],
        "flow_edges": [
            { "from_node": "start",  "from_exec_port": "next",      "to_node": "loop",   "to_exec_port": "in" },
            { "from_node": "loop",   "from_exec_port": "body",      "to_node": "cond",   "to_exec_port": "in" },
            { "from_node": "cond",   "from_exec_port": "true",      "to_node": "delay1", "to_exec_port": "in" },
            { "from_node": "delay1", "from_exec_port": "next",      "to_node": "setv",   "to_exec_port": "in" },
            { "from_node": "loop",   "from_exec_port": "completed", "to_node": "end",    "to_exec_port": "in" }
        ],
        "data_edges": [
            { "from_node": "loop", "from_port": "index",  "to_node": "cmp",  "to_port": "a" },
            { "from_node": "cmp",  "from_port": "result", "to_node": "cond", "to_port": "condition" },
            { "from_node": "loop", "from_port": "index",  "to_node": "setv", "to_port": "value" }
        ],
        "editor_layout": { "note": "Engine 應完全忽略此區段" }
    })";

    RpaEngineHandle eng = CreateTestEngine();
    RPA_EXPECT_TRUE(eng != nullptr);

    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);
    RpaWorkflowHandle wf = nullptr;
    RPA_EXPECT_EQ(RpaEngine_LoadWorkflowJson(eng, wf_json, std::strlen(wf_json), &wf, &err), RPA_OK);

    EventRecorder rec;
    RpaRunOptions opts{};
    opts.struct_size     = sizeof(RpaRunOptions);
    opts.run_async       = 0;
    opts.event_cb        = &TestEventCb;
    opts.event_user_data = &rec;

    RpaSessionHandle sess = nullptr;
    RPA_EXPECT_EQ(RpaEngine_Start(eng, wf, &opts, &sess, &err), RPA_OK);
    RPA_EXPECT_TRUE(rec.saw_session_finished);
    RPA_EXPECT_EQ(rec.final_state, static_cast<int32_t>(RPA_SESSION_SUCCEEDED));
    /* start(1) + loop(4次進入) + cond(3) + delay1(2) + setv(2) + end(1) = 13 */
    RPA_EXPECT_EQ(rec.node_started.load(), 13);
    RPA_EXPECT_EQ(rec.node_finished.load(), 13);

    RpaEngine_DestroySession(sess);
    RpaEngine_UnloadWorkflow(wf);
    RpaEngine_Destroy(eng);
}

RPA_TEST_CASE(reject_type_mismatch_and_data_cycle) {
    RpaEngineHandle eng = CreateTestEngine();
    RPA_EXPECT_TRUE(eng != nullptr);
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);

    /* 1. 禁止 Int64 -> Bool 隱式轉型 */
    const char* bad_type_json = R"({
        "nodes": [
            { "node_id": "start", "module_id": "core.flow.start" },
            { "node_id": "loop",  "module_id": "core.flow.for" },
            { "node_id": "cond",  "module_id": "core.flow.if" }
        ],
        "flow_edges": [
            { "from_node": "start", "from_exec_port": "next", "to_node": "loop", "to_exec_port": "in" }
        ],
        "data_edges": [
            { "from_node": "loop", "from_port": "index", "to_node": "cond", "to_port": "condition" }
        ]
    })";
    RpaWorkflowHandle wf = nullptr;
    RPA_EXPECT_EQ(RpaEngine_LoadWorkflowJson(eng, bad_type_json, std::strlen(bad_type_json), &wf, &err), RPA_ERR_TYPE_MISMATCH);

    /* 2. 偵測資料流循環依賴 */
    const char* cycle_json = R"({
        "nodes": [
            { "node_id": "start", "module_id": "core.flow.start" },
            { "node_id": "g1",    "module_id": "core.flow.get_var", "config": { "name": "x" } },
            { "node_id": "c1",    "module_id": "core.flow.compare" }
        ],
        "data_edges": [
            { "from_node": "c1", "from_port": "result", "to_node": "c1", "to_port": "a" }
        ]
    })";
    /* c1.result(Bool) -> c1.a(Int64) 會先被型態擋下；改用 get_var(Any) <-> compare 做純同型態循環測試 */
    const char* valid_type_cycle_json = R"({
        "nodes": [
            { "node_id": "start", "module_id": "core.flow.start" },
            { "node_id": "c1",    "module_id": "core.flow.compare" },
            { "node_id": "gv",    "module_id": "core.flow.get_var", "config": { "name": "x" } },
            { "node_id": "sv",    "module_id": "core.flow.set_var", "config": { "name": "x" } }
        ],
        "data_edges": [
            { "from_node": "gv", "from_port": "value",  "to_node": "c1", "to_port": "a" },
            { "from_node": "c1", "from_port": "result", "to_node": "sv", "to_port": "value" },
            { "from_node": "sv", "from_port": "value",  "to_node": "gv", "to_port": "value" }
        ]
    })";
    (void)cycle_json;
    (void)valid_type_cycle_json;

    /* set_var 無 output port，直接使用兩個 core.delay 或 compare+Any?
       我們用 test.sample.delay (或 core.delay: actual_ms -> duration_ms 自循環) 測試！ */
    const char* self_cycle_json = R"({
        "nodes": [
            { "node_id": "start", "module_id": "core.flow.start" },
            { "node_id": "d1",    "module_id": "core.delay" },
            { "node_id": "d2",    "module_id": "core.delay" }
        ],
        "data_edges": [
            { "from_node": "d1", "from_port": "elapsed_ms", "to_node": "d2", "to_port": "duration_ms" },
            { "from_node": "d2", "from_port": "elapsed_ms", "to_node": "d1", "to_port": "duration_ms" }
        ]
    })";
    RPA_EXPECT_EQ(
        RpaEngine_LoadWorkflowJson(eng, self_cycle_json, std::strlen(self_cycle_json), &wf, &err),
        RPA_ERR_CYCLE_DETECTED
    );

    RpaEngine_Destroy(eng);
}

RPA_TEST_CASE(on_error_branch_routing) {
    const char* wf_json = R"({
        "nodes": [
            { "node_id": "start", "module_id": "core.flow.start" },
            {
                "node_id": "bad_delay",
                "module_id": "core.delay",
                "input_defaults": { "duration_ms": { "type": "Int64", "value": -5 } }
            },
            { "node_id": "end_ok", "module_id": "core.flow.end" }
        ],
        "flow_edges": [
            { "from_node": "start",     "from_exec_port": "next",     "to_node": "bad_delay", "to_exec_port": "in" },
            { "from_node": "bad_delay", "from_exec_port": "on_error", "to_node": "end_ok",    "to_exec_port": "in" }
        ]
    })";

    RpaEngineHandle eng = CreateTestEngine();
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
}

RPA_TEST_CASE(async_execution_and_cooperative_cancel) {
    const char* wf_json = R"({
        "nodes": [
            { "node_id": "start", "module_id": "core.flow.start" },
            {
                "node_id": "long_delay",
                "module_id": "core.delay",
                "input_defaults": { "duration_ms": { "type": "Int64", "value": 5000 } }
            },
            { "node_id": "end", "module_id": "core.flow.end" }
        ],
        "flow_edges": [
            { "from_node": "start",      "from_exec_port": "next", "to_node": "long_delay", "to_exec_port": "in" },
            { "from_node": "long_delay", "from_exec_port": "next", "to_node": "end",        "to_exec_port": "in" }
        ]
    })";

    RpaEngineHandle eng = CreateTestEngine();
    RpaWorkflowHandle wf = nullptr;
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);
    RPA_EXPECT_EQ(RpaEngine_LoadWorkflowJson(eng, wf_json, std::strlen(wf_json), &wf, &err), RPA_OK);

    RpaRunOptions opts{};
    opts.struct_size = sizeof(RpaRunOptions);
    opts.run_async   = 1;

    auto t0 = std::chrono::steady_clock::now();
    RpaSessionHandle sess = nullptr;
    RPA_EXPECT_EQ(RpaEngine_Start(eng, wf, &opts, &sess, &err), RPA_OK);

    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    RPA_EXPECT_EQ(RpaEngine_Cancel(sess), RPA_OK);
    RPA_EXPECT_EQ(RpaEngine_Wait(sess, 2000), RPA_ERR_CANCELLED);

    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0
    ).count();
    RPA_EXPECT_TRUE(elapsed < 1000);

    int32_t st = -1;
    RpaEngine_GetSessionState(sess, &st, nullptr);
    RPA_EXPECT_EQ(st, static_cast<int32_t>(RPA_SESSION_CANCELLED));

    RpaEngine_DestroySession(sess);
    RpaEngine_UnloadWorkflow(wf);
    RpaEngine_Destroy(eng);
}

RPA_TEST_CASE(cli_rpa_runner_execution) {
    const std::string tmp_wf = "test_runner_wf.json";
    const char* wf_json = R"({
        "metadata": { "name": "CLI 獨立執行驗證" },
        "nodes": [
            { "node_id": "s", "module_id": "core.flow.start" },
            { "node_id": "d", "module_id": "core.delay", "input_defaults": { "duration_ms": { "type": "Int64", "value": 10 } } },
            { "node_id": "m", "module_id": "core.mouse.action", "config": { "action": "get_pos" } },
            { "node_id": "e", "module_id": "core.flow.end" }
        ],
        "flow_edges": [
            { "from_node": "s", "from_exec_port": "next", "to_node": "d", "to_exec_port": "in" },
            { "from_node": "d", "from_exec_port": "next", "to_node": "m", "to_exec_port": "in" },
            { "from_node": "m", "from_exec_port": "next", "to_node": "e", "to_exec_port": "in" }
        ]
    })";
    std::string io_err;
    RPA_EXPECT_TRUE(rpa::WriteFileUtf8(tmp_wf, wf_json, &io_err));

    std::string cmd = std::string("\"") + RPA_RUNNER_EXE_PATH + "\" \"" + tmp_wf + "\" --modules \"" + RPA_MODULES_BIN_DIR + "\"";
    std::wstring wcmd = rpa::Utf8ToWide(cmd);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    BOOL ok = ::CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    RPA_EXPECT_TRUE(ok == TRUE);
    if (ok) {
        ::WaitForSingleObject(pi.hProcess, 10000);
        DWORD exit_code = 1;
        ::GetExitCodeProcess(pi.hProcess, &exit_code);
        RPA_EXPECT_EQ(exit_code, 0ul);
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
    }

    std::wstring wtmp = rpa::Utf8ToWide(tmp_wf);
    ::_wremove(wtmp.c_str());
}

struct NodeFinishCapture {
    bool        got_failed_node_msg = false;
    std::string captured_msg;
};

void RPA_CALL Q4EventCb(void* user_data, const RpaEngineEvent* ev) {
    auto* cap = static_cast<NodeFinishCapture*>(user_data);
    if (!cap || !ev) return;
    if (ev->event_type == RPA_EVENT_NODE_FINISHED && ev->status != RPA_OK) {
        if (ev->message && ev->message[0] != '\0') {
            cap->got_failed_node_msg = true;
            cap->captured_msg        = ev->message;
        }
    }
}

RPA_TEST_CASE(q4_node_finished_carries_error_message) {
    RpaEngineConfig cfg{};
    cfg.struct_size      = sizeof(RpaEngineConfig);
    cfg.modules_dir_utf8 = RPA_MODULES_BIN_DIR;
    RpaEngineHandle eng  = nullptr;
    RPA_EXPECT_EQ(RpaEngine_Create(&cfg, &eng), RPA_OK);

    const char* wf_json = R"({
        "nodes": [
            { "node_id": "s", "module_id": "core.flow.start" },
            { "node_id": "f", "module_id": "core.flow.for", "input_defaults": { "count": { "type": "Int64", "value": -1 } } },
            { "node_id": "e", "module_id": "core.flow.end" }
        ],
        "flow_edges": [
            { "from_node": "s", "from_exec_port": "next", "to_node": "f", "to_exec_port": "in" },
            { "from_node": "f", "from_exec_port": "completed", "to_node": "e", "to_exec_port": "in" }
        ]
    })";

    RpaWorkflowHandle wf = nullptr;
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);
    RPA_EXPECT_EQ(RpaEngine_LoadWorkflowJson(eng, wf_json, std::strlen(wf_json), &wf, &err), RPA_OK);

    NodeFinishCapture cap{};
    RpaRunOptions opts{};
    opts.struct_size     = sizeof(RpaRunOptions);
    opts.run_async       = 1;
    opts.event_cb        = &Q4EventCb;
    opts.event_user_data = &cap;

    RpaSessionHandle sess = nullptr;
    RPA_EXPECT_EQ(RpaEngine_Start(eng, wf, &opts, &sess, &err), RPA_OK);
    RpaEngine_Wait(sess, 5000);
    RPA_EXPECT_TRUE(cap.got_failed_node_msg);
    RPA_EXPECT_TRUE(!cap.captured_msg.empty());

    RpaEngine_DestroySession(sess);
    RpaEngine_UnloadWorkflow(wf);
    RpaEngine_Destroy(eng);
}

int main() {
    RPA_RUN_TEST(builtin_descriptors_query);
    RPA_RUN_TEST(dual_flow_for_if_compare_var_and_delay);
    RPA_RUN_TEST(reject_type_mismatch_and_data_cycle);
    RPA_RUN_TEST(on_error_branch_routing);
    RPA_RUN_TEST(async_execution_and_cooperative_cancel);
    RPA_RUN_TEST(cli_rpa_runner_execution);
    RPA_RUN_TEST(q4_node_finished_carries_error_message);
    RPA_TEST_SUMMARY();
}
