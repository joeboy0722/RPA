/*
 * test_studio.cpp — Studio 目錄掃描、端口顯示規則、連線驗證與 Engine 端對端測試
 */

#include "../test_framework.h"
#include "studio_catalog.h"
#include "studio_document.h"
#include "rpa_engine_api.h"

#include <cstring>
#include <string>

#ifndef RPA_MODULES_BIN_DIR
#error "必須定義 RPA_MODULES_BIN_DIR"
#endif

#ifndef RPA_MODULES_UI_BIN_DIR
#error "必須定義 RPA_MODULES_UI_BIN_DIR"
#endif

RPA_TEST_CASE(catalog_dynamic_discovery) {
    rpa::studio::NodeCatalog catalog;
    RPA_EXPECT_TRUE(catalog.Load(RPA_MODULES_BIN_DIR, RPA_MODULES_UI_BIN_DIR));

    /* 應包含內建流程節點 + 外部模塊 Manifest */
    const auto* start_spec = catalog.Find("core.flow.start");
    const auto* delay_spec = catalog.Find("core.delay");
    const auto* mouse_spec = catalog.Find("core.mouse.action");
    RPA_EXPECT_TRUE(start_spec != nullptr && start_spec->is_builtin);
    RPA_EXPECT_TRUE(delay_spec != nullptr && !delay_spec->is_builtin);
    RPA_EXPECT_TRUE(mouse_spec != nullptr && !mouse_spec->is_builtin);

    /* UI DLL 配對驗證 */
    RPA_EXPECT_TRUE(!delay_spec->ui_dll_path.empty());
    RPA_EXPECT_TRUE(!mouse_spec->ui_dll_path.empty());
}

RPA_TEST_CASE(port_visibility_rules_and_layout_persistence) {
    rpa::studio::NodeCatalog catalog;
    RPA_EXPECT_TRUE(catalog.Load(RPA_MODULES_BIN_DIR, RPA_MODULES_UI_BIN_DIR));

    const auto* delay_spec = catalog.Find("core.delay");
    RPA_EXPECT_TRUE(delay_spec != nullptr);

    rpa::studio::StudioDocument doc;
    std::string nid = doc.AddNode(*delay_spec, 200.0f, 150.0f);
    const auto* node = doc.FindNode(nid);
    RPA_EXPECT_TRUE(node != nullptr);

    /* 必須輸入預設顯示；非必須輸出 (elapsed_ms) 預設隱藏 */
    auto vis_in  = doc.GetVisibleInputPorts(*node, *delay_spec);
    auto vis_out = doc.GetVisibleOutputPorts(*node, *delay_spec);
    RPA_EXPECT_EQ(vis_in.size(), static_cast<size_t>(1));
    RPA_EXPECT_EQ(vis_out.size(), static_cast<size_t>(0));

    /* 勾選顯示非必須輸出 elapsed_ms，存檔讀檔後應保留 */
    RPA_EXPECT_TRUE(doc.ToggleOptionalOutput(nid, "elapsed_ms"));
    vis_out = doc.GetVisibleOutputPorts(*node, *delay_spec);
    RPA_EXPECT_EQ(vis_out.size(), static_cast<size_t>(1));

    std::string saved = doc.SerializeToJson(true);
    rpa::studio::StudioDocument loaded;
    std::string err;
    RPA_EXPECT_TRUE(loaded.LoadFromJson(saved, catalog, &err));
    const auto* loaded_node = loaded.FindNode(nid);
    RPA_EXPECT_TRUE(loaded_node != nullptr);
    RPA_EXPECT_EQ(loaded.GetVisibleOutputPorts(*loaded_node, *delay_spec).size(), static_cast<size_t>(1));
}

RPA_TEST_CASE(port_hide_blocked_when_connected_and_cycle_rejected) {
    rpa::studio::NodeCatalog catalog;
    RPA_EXPECT_TRUE(catalog.Load(RPA_MODULES_BIN_DIR, RPA_MODULES_UI_BIN_DIR));

    const auto* delay_spec = catalog.Find("core.delay");
    rpa::studio::StudioDocument doc;
    std::string d1 = doc.AddNode(*delay_spec, 100.0f, 100.0f);
    std::string d2 = doc.AddNode(*delay_spec, 360.0f, 100.0f);

    RPA_EXPECT_TRUE(doc.ToggleOptionalOutput(d1, "elapsed_ms"));
    std::string err;
    RPA_EXPECT_TRUE(doc.TryAddDataEdge(catalog, d1, "elapsed_ms", d2, "duration_ms", &err));

    /* 已有連線的非必須輸出端口禁止隱藏 */
    RPA_EXPECT_TRUE(!doc.ToggleOptionalOutput(d1, "elapsed_ms", &err));
    RPA_EXPECT_TRUE(!err.empty());

    /* 嘗試連回 d1 形成資料流循環依賴必須被拒絕 */
    RPA_EXPECT_TRUE(doc.ToggleOptionalOutput(d2, "elapsed_ms"));
    RPA_EXPECT_TRUE(!doc.TryAddDataEdge(catalog, d2, "elapsed_ms", d1, "duration_ms", &err));

    /* 禁止跨型態隱式轉型 (Int64 -> Bool) */
    const auto* if_spec = catalog.Find("core.flow.if");
    std::string if_id = doc.AddNode(*if_spec, 600.0f, 100.0f);
    RPA_EXPECT_TRUE(!doc.TryAddDataEdge(catalog, d1, "elapsed_ms", if_id, "condition", &err));
}

RPA_TEST_CASE(studio_document_to_engine_end_to_end) {
    rpa::studio::NodeCatalog catalog;
    RPA_EXPECT_TRUE(catalog.Load(RPA_MODULES_BIN_DIR, RPA_MODULES_UI_BIN_DIR));

    rpa::studio::StudioDocument doc;
    std::string s_id = doc.AddNode(*catalog.Find("core.flow.start"), 50.0f, 100.0f);
    std::string d_id = doc.AddNode(*catalog.Find("core.delay"), 260.0f, 100.0f);
    std::string e_id = doc.AddNode(*catalog.Find("core.flow.end"), 500.0f, 100.0f);

    doc.FindNode(d_id)->config_json = "{\"default_duration_ms\":10}";
    doc.FindNode(d_id)->input_defaults_json = "{\"duration_ms\":{\"type\":\"Int64\",\"value\":10}}";

    RPA_EXPECT_TRUE(doc.TryAddFlowEdge(catalog, s_id, "next", d_id, "in"));
    RPA_EXPECT_TRUE(doc.TryAddFlowEdge(catalog, d_id, "next", e_id, "in"));

    std::string wf_json = doc.SerializeToJson(true);

    RpaEngineConfig cfg{};
    cfg.struct_size = sizeof(RpaEngineConfig);
    cfg.modules_dir_utf8 = RPA_MODULES_BIN_DIR;
    RpaEngineHandle eng = nullptr;
    RPA_EXPECT_EQ(RpaEngine_Create(&cfg, &eng), RPA_OK);

    RpaWorkflowHandle wf = nullptr;
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);
    RPA_EXPECT_EQ(RpaEngine_LoadWorkflowJson(eng, wf_json.data(), wf_json.size(), &wf, &err), RPA_OK);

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

int main() {
    RPA_RUN_TEST(catalog_dynamic_discovery);
    RPA_RUN_TEST(port_visibility_rules_and_layout_persistence);
    RPA_RUN_TEST(port_hide_blocked_when_connected_and_cycle_rejected);
    RPA_RUN_TEST(studio_document_to_engine_end_to_end);
    RPA_TEST_SUMMARY();
}
