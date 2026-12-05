/*
 * test_export.cpp — 最小化部署與雙模式匯出乾淨環境獨立執行測試
 */

#include "../test_framework.h"
#include "studio_exporter.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <filesystem>
#include <string>

#ifndef RPA_BIN_DIR
#error "必須定義 RPA_BIN_DIR"
#endif

#ifndef RPA_MODULES_BIN_DIR
#error "必須定義 RPA_MODULES_BIN_DIR"
#endif

#ifndef RPA_MODULES_UI_BIN_DIR
#error "必須定義 RPA_MODULES_UI_BIN_DIR"
#endif

namespace fs = std::filesystem;

namespace {

DWORD RunProcessAndWait(const std::string& exe_path, const std::string& args, const std::string& work_dir) {
    std::string cmd = "\"" + exe_path + "\"";
    if (!args.empty()) {
        cmd += " " + args;
    }
    std::wstring wcmd = rpa::Utf8ToWide(cmd);
    std::wstring wdir = rpa::Utf8ToWide(work_dir);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, FALSE, 0, nullptr, wdir.c_str(), &si, &pi)) {
        return 0xFFFFFFFFul;
    }
    ::WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 0xFFFFFFFFul;
    ::GetExitCodeProcess(pi.hProcess, &code);
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return code;
}

rpa::studio::StudioDocument BuildDelayOnlyWorkflow(const rpa::studio::NodeCatalog& catalog) {
    rpa::studio::StudioDocument doc;
    std::string s = doc.AddNode(*catalog.Find("core.flow.start"), 50.0f, 100.0f);
    std::string d = doc.AddNode(*catalog.Find("core.delay"), 240.0f, 100.0f);
    std::string e = doc.AddNode(*catalog.Find("core.flow.end"), 440.0f, 100.0f);

    doc.FindNode(d)->config_json = "{\"default_duration_ms\":10}";
    doc.FindNode(d)->input_defaults_json = "{\"duration_ms\":{\"type\":\"Int64\",\"value\":10}}";

    doc.TryAddFlowEdge(catalog, s, "next", d, "in");
    doc.TryAddFlowEdge(catalog, d, "next", e, "in");
    return doc;
}

} /* namespace */

RPA_TEST_CASE(export_directory_bundle_and_run_in_clean_env) {
    rpa::studio::NodeCatalog catalog;
    RPA_EXPECT_TRUE(catalog.Load(RPA_MODULES_BIN_DIR, RPA_MODULES_UI_BIN_DIR));
    auto doc = BuildDelayOnlyWorkflow(catalog);

    fs::path test_dir = fs::temp_directory_path() / L"rpa_test_export_dir";
    std::error_code ec;
    fs::remove_all(test_dir, ec);

    rpa::studio::ExportRuntimeConfig cfg;
    cfg.engine_dll_path = std::string(RPA_BIN_DIR) + "/WorkflowEngine.dll";
    cfg.runner_exe_path = std::string(RPA_BIN_DIR) + "/rpa_runner.exe";
    cfg.include_runner  = true;

    std::string err;
    std::string test_dir_utf8 = rpa::WideToUtf8(test_dir.wstring());
    RPA_EXPECT_TRUE(rpa::studio::ExportToDirectory(doc, catalog, cfg, test_dir_utf8, &err));

    /* 驗證必要檔案存在 */
    RPA_EXPECT_TRUE(fs::exists(test_dir / L"WorkflowEngine.dll"));
    RPA_EXPECT_TRUE(fs::exists(test_dir / L"rpa_runner.exe"));
    RPA_EXPECT_TRUE(fs::exists(test_dir / L"workflow.json"));
    RPA_EXPECT_TRUE(fs::exists(test_dir / L"modules" / L"core.delay.dll"));
    RPA_EXPECT_TRUE(fs::exists(test_dir / L"modules" / L"core.delay.manifest.json"));

    /* 嚴格驗證不得包含 Studio、UI DLL 與未使用模塊 */
    RPA_EXPECT_TRUE(!fs::exists(test_dir / L"Studio.exe"));
    RPA_EXPECT_TRUE(!fs::exists(test_dir / L"modules_ui"));
    RPA_EXPECT_TRUE(!fs::exists(test_dir / L"modules" / L"core.mouse.dll"));
    RPA_EXPECT_TRUE(!fs::exists(test_dir / L"modules" / L"core.keyboard.dll"));
    RPA_EXPECT_TRUE(!fs::exists(test_dir / L"modules" / L"core.capture.dll"));

    /* 驗證 workflow.json 已移除 editor_layout */
    std::string wf_content;
    RPA_EXPECT_TRUE(rpa::ReadFileUtf8(rpa::WideToUtf8((test_dir / L"workflow.json").wstring()), wf_content));
    RPA_EXPECT_TRUE(wf_content.find("editor_layout") == std::string::npos);

    /* 於乾淨匯出目錄獨立執行 */
    DWORD exit_code = RunProcessAndWait(
        rpa::WideToUtf8((test_dir / L"rpa_runner.exe").wstring()),
        "workflow.json --modules modules",
        test_dir_utf8
    );
    RPA_EXPECT_EQ(exit_code, 0ul);

    fs::remove_all(test_dir, ec);
}

RPA_TEST_CASE(export_single_file_package_and_run_isolated) {
    rpa::studio::NodeCatalog catalog;
    RPA_EXPECT_TRUE(catalog.Load(RPA_MODULES_BIN_DIR, RPA_MODULES_UI_BIN_DIR));
    auto doc = BuildDelayOnlyWorkflow(catalog);

    fs::path single_dir = fs::temp_directory_path() / L"rpa_test_export_single";
    std::error_code ec;
    fs::remove_all(single_dir, ec);
    fs::create_directories(single_dir, ec);

    fs::path out_exe = single_dir / L"my_bot.exe";

    rpa::studio::ExportRuntimeConfig cfg;
    cfg.engine_dll_path      = std::string(RPA_BIN_DIR) + "/WorkflowEngine.dll";
    cfg.runner_exe_path      = std::string(RPA_BIN_DIR) + "/rpa_runner.exe";
    cfg.bundle_stub_exe_path = std::string(RPA_BIN_DIR) + "/rpa_bundle_stub.exe";
    cfg.include_runner       = true;

    std::string err;
    std::string out_exe_utf8 = rpa::WideToUtf8(out_exe.wstring());
    RPA_EXPECT_TRUE(rpa::studio::ExportToSingleFile(doc, catalog, cfg, out_exe_utf8, &err));
    RPA_EXPECT_TRUE(fs::exists(out_exe));

    /* 在全空目錄下直接執行單一 .exe（身旁無任何 DLL 或 JSON） */
    DWORD exit_code = RunProcessAndWait(out_exe_utf8, "", rpa::WideToUtf8(single_dir.wstring()));
    RPA_EXPECT_EQ(exit_code, 0ul);

    fs::remove_all(single_dir, ec);
}

int main() {
    RPA_RUN_TEST(export_directory_bundle_and_run_in_clean_env);
    RPA_RUN_TEST(export_single_file_package_and_run_isolated);
    RPA_TEST_SUMMARY();
}
